// v0.80: VOICE consonants and lyrics (SPEC 6.10): the romaji parser, the
// lyrics cursor (one syllable per note-on, chords, loop / stop, reset, ARP),
// the consonant sounds, NORMALIZE, the follower held during consonants, and
// the score / patch / card formats.
#include <cmath>
#include <string>
#include <vector>

#include "core/dsp_util.h"
#include "core/engine.h"
#include "core/lyrics.h"
#include "core/patch.h"
#include "modes/mode_render.h"
#include "modes/voice_phonemes.h"
#include "offline_render.h"
#include "patch_card.h"
#include "patch_json.h"
#include "score.h"
#include "test.h"

using namespace og;

namespace {

constexpr double kSr = 48000.0;

std::vector<Syllable> parse(const char* text, std::vector<std::string>* errors = nullptr) {
  std::array<Syllable, kMaxSyllables> a{};
  const int n = parseLyrics(text, a, errors);
  return std::vector<Syllable>(a.begin(), a.begin() + n);
}

std::string kana(const char* text) {
  Lyrics l;
  l.setText(text);
  updateLyrics(l);
  return lyricsKana(l);
}

Patch voicePatch(const char* lyrics, int voices = 4) {
  Patch p = makeInitPatch();
  p.channels[0].setMode(SynthMode::Voice);
  p.channels[0].amp.velSens = 0.0f;
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 30.0f);
  p.voice.voices = voices;
  p.lyrics.setText(lyrics);
  sanitize(p);
  return p;
}

// Engine driven note by note; reports the syllable after each note-on.
struct Rig {
  Engine e;
  std::vector<float> l = std::vector<float>(128), r = std::vector<float>(128);
  explicit Rig(const Patch& p) {
    e.prepare(kSr, 128);
    e.setPatch(p);
    run(0.01);
  }
  void run(double sec) {
    for (int i = 0; i < static_cast<int>(sec * kSr / 128) + 1; ++i) e.process(l.data(), r.data(), 128);
  }
  int note(int n, double hold = 0.1, double after = 0.05) {
    e.postEvent(Event::noteOn(n, 0.8f));
    run(hold);
    const int s = e.stats().lyricSyllable;
    e.postEvent(Event::noteOff(n));
    run(after);
    return s;
  }
};

RenderResult renderScore(const Patch& p, const char* text, double maxLength = 6.0) {
  Score s;
  std::string err;
  if (!parseScore(text, s, err)) std::printf("score error: %s\n", err.c_str());
  RenderOptions o;
  o.sampleRate = kSr;
  o.blockSize = 128;
  o.maxLength = maxLength;
  RenderResult r;
  renderOffline(p, s, o, r, err);
  return r;
}

// RMS (dB) of [a, b) seconds, and the share of energy above ~3 kHz.
double rmsDb(const std::vector<float>& x, double a, double b) {
  const size_t s = static_cast<size_t>(a * kSr), e = std::min(x.size(), static_cast<size_t>(b * kSr));
  double sum = 0.0;
  for (size_t i = s; i < e; ++i) sum += static_cast<double>(x[i]) * x[i];
  return 10.0 * std::log10(sum / static_cast<double>(std::max<size_t>(1, e - s)) + 1e-30);
}
double hiShare(const std::vector<float>& x, double a, double b) {
  const size_t s = static_cast<size_t>(a * kSr), e = std::min(x.size(), static_cast<size_t>(b * kSr));
  const double k = std::exp(-2.0 * 3.14159265358979 * 3000.0 / kSr);
  double lp = 0.0, all = 0.0, hi = 0.0;
  for (size_t i = s; i < e; ++i) {
    lp = (1.0 - k) * x[i] + k * lp;
    const double h = x[i] - lp;
    all += static_cast<double>(x[i]) * x[i];
    hi += h * h;
  }
  return all > 0.0 ? hi / all : 0.0;
}

}  // namespace

TEST(voice, lyrics_romaji_parser) {
  // Hepburn and Kunrei give the same syllables.
  CHECK(parse("shi chi tsu fu ji") == parse("si ti tu hu zi"));
  CHECK(parse("sha shu sho") == parse("sya syu syo"));
  CHECK(parse("cha ja") == parse("tya zya"));
  // A word without spaces is split; n / nn / n' are ん.
  CHECK(parse("konnichiwa") == parse("ko n ni chi wa"));
  CHECK_EQ(parse("ko n ni chi wa").size(), 5u);
  CHECK(parse("kan'i") == parse("ka n i"));
  CHECK(parse("onna") == parse("o n na"));
  // A word of one syllable plus ん keeps it as its ending.
  const std::vector<Syllable> kon = parse("kon");
  REQUIRE(kon.size() == 1);
  CHECK(kon[0].consonant == Consonant::K && kon[0].vowel == 4 && (kon[0].flags & kCodaN));
  // っ = doubled consonant; ー = '-' (the previous vowel).
  const std::vector<Syllable> kitte = parse("kitte");
  REQUIRE(kitte.size() == 2);
  CHECK(kitte[1].consonant == Consonant::T && (kitte[1].flags & kGeminate));
  CHECK(parse("matcha") == parse("ma ccha"));
  const std::vector<Syllable> ka_ = parse("ka-");
  REQUIRE(ka_.size() == 2);
  CHECK(ka_[1].consonant == Consonant::None && ka_[1].vowel == 0 && (ka_[1].flags & kLong));
  // Palatal syllables.
  const std::vector<Syllable> kya = parse("kya");
  REQUIRE(kya.size() == 1);
  CHECK(kya[0].consonant == Consonant::K && kya[0].vowel == 0 && (kya[0].flags & kPalatal));
  // Hiragana for display.
  CHECK(kana("ko n ni chi wa") == "こ ん に ち わ");
  CHECK(kana("kitte") == "き って");
  CHECK(kana("kyo-") == "きょ ー");
  CHECK(kana("kon") == "こん");
  CHECK(kana("o ri je ne shi su") == "お り じぇ ね し す");
  // Errors; at most 64 syllables.
  std::vector<std::string> errs;
  parse("ka q ki", &errs);
  CHECK(!errs.empty());
  std::string many;
  for (int i = 0; i < 70; ++i) many += "ka ";
  CHECK_EQ(parse(many.c_str()).size(), static_cast<size_t>(kMaxSyllables));
}

TEST(voice, lyrics_cursor_per_note_loop_stop_reset) {
  Rig rig(voicePatch("ka ki ku"));
  CHECK_EQ(rig.note(60), 0);
  CHECK_EQ(rig.note(62), 1);
  CHECK_EQ(rig.note(64), 2);
  CHECK_EQ(rig.note(65), 0);  // loop (default)
  rig.e.postEvent(Event::make(EventType::LyricsReset, 0.0f));
  rig.run(0.01);
  CHECK_EQ(rig.e.stats().lyricSyllable, -1);
  CHECK_EQ(rig.note(60), 0);  // back to the start
  CHECK_EQ(rig.note(60), 1);

  Patch stop = voicePatch("ka ki ku");
  stop.lyrics.end = LyricsEnd::Stop;
  Rig rs(stop);
  for (int i = 0; i < 3; ++i) rs.note(60);
  CHECK_EQ(rs.note(60), 2);  // stays on the last syllable
  CHECK_EQ(rs.note(60), 2);

  // No lyrics: the cursor never moves.
  Rig none(voicePatch(""));
  CHECK_EQ(none.note(60), -1);
  CHECK_EQ(none.e.stats().lyricAdvances, 0u);
}

TEST(voice, lyrics_chord_window_and_arp) {
  Rig rig(voicePatch("a i u e o"));
  // Three notes within the chord window (60 ms since v0.96.8, 30 before): one
  // syllable for the chord.
  rig.e.postEvent(Event::noteOn(60, 0.8f));
  rig.e.postEvent(Event::noteOn(64, 0.8f, 600));   // 12.5 ms later
  rig.e.postEvent(Event::noteOn(67, 0.8f, 1200));  // 25 ms
  rig.run(0.2);
  CHECK_EQ(rig.e.stats().lyricAdvances, 1u);
  CHECK_EQ(rig.e.stats().lyricSyllable, 0);
  for (int n : {60, 64, 67}) rig.e.postEvent(Event::noteOff(n));
  rig.run(0.1);
  // 80 ms apart (v0.96.8: the window is 60 ms; 40 ms before): two syllables.
  rig.e.postEvent(Event::noteOn(60, 0.8f));
  rig.run(0.08);
  rig.e.postEvent(Event::noteOn(64, 0.8f));
  rig.run(0.05);
  CHECK_EQ(rig.e.stats().lyricAdvances, 3u);
  CHECK_EQ(rig.e.stats().lyricSyllable, 2);

  // ARP: every ARP note advances.
  Rig arp(voicePatch("ta ka ta ka"));
  ArpSettings s;
  s.on = true;
  arp.e.setArpSettings(s);
  arp.e.postEvent(Event::noteOn(60, 0.8f));
  arp.e.postEvent(Event::noteOn(64, 0.8f));
  arp.run(1.0);
  const EngineStats st = arp.e.stats();
  CHECK(st.arpNotes >= 4);
  CHECK_EQ(st.lyricAdvances, st.arpNotes);
}

TEST(voice, lyrics_patch_change_resets_the_cursor) {
  Rig rig(voicePatch("ka ki ku"));
  rig.note(60);
  rig.note(60);
  rig.e.setPatch(voicePatch("ka ki ku"));  // same lyrics: the cursor stays
  rig.run(0.2);
  CHECK_EQ(rig.note(60), 2);
  rig.e.setPatch(voicePatch("sa shi su"));  // other lyrics: from the start
  rig.run(0.2);
  CHECK_EQ(rig.note(60), 0);
}

TEST(voice, consonants_sound) {
  // Detached notes, 0.5 s each: ka, sa, ma.
  const Patch p = voicePatch("ka sa ma", 1);
  const RenderResult r = renderScore(p, "0 note C3 100 0.5\n1 note C3 100 0.5\n2 note C3 100 0.5\n3 end\n");
  REQUIRE(r.left.size() > static_cast<size_t>(2.6 * kSr));
  const std::vector<float>& x = r.left;
  const double vowel = rmsDb(x, 0.25, 0.45);
  // ka: the closure is silent, the burst comes before the vowel.
  CHECK(rmsDb(x, 0.0, 0.012) < vowel - 40.0);
  CHECK(rmsDb(x, 0.018, 0.03) > vowel - 25.0);
  // sa: frication noise, mostly above 3 kHz, at about the table's level.
  const double fric = rmsDb(x, 1.01, 1.07);
  CHECK(hiShare(x, 1.01, 1.07) > 0.35);
  CHECK(hiShare(x, 1.3, 1.45) < 0.1);
  CHECK(std::fabs((fric - rmsDb(x, 1.3, 1.45)) - phonemeDef(Consonant::S).noiseDb) < 3.0);
  // ma: the nasal murmur is quieter and darker than the vowel.
  CHECK(std::fabs((rmsDb(x, 2.005, 2.06) - rmsDb(x, 2.3, 2.45)) - phonemeDef(Consonant::M).voiceDb) < 3.0);
  CHECK(hiShare(x, 2.0, 2.05) < 0.05);
  CHECK(r.stats.nonFiniteSamples == 0);
}

TEST(voice, consonant_holds_the_vowel_gain) {
  // Mono legato: "a sa". The follower would raise a quiet consonant to the
  // vowel's level; it is held, so the frication stays at the table's level.
  Patch p = voicePatch("a sa", 1);
  p.voice.monoMode = MonoMode::Legato;
  const RenderResult r = renderScore(p, "0 note C3 100 1.0\n0.6 note D3 100 0.6\n1.6 end\n");
  const std::vector<float>& x = r.left;
  const double vowelA = rmsDb(x, 0.35, 0.55);
  // The legato "s" lasts 45 ms from 0.6 s.
  const double fric = rmsDb(x, 0.61, 0.64);
  // v0.85: the s noise is quieter (low-passed), so the share is taken
  // after the vowel's 10-15 ms tail.
  CHECK(hiShare(x, 0.615, 0.64) > 0.35);

  CHECK(std::fabs((fric - vowelA) - phonemeDef(Consonant::S).noiseDb) < 3.0);
  // Back on the vowel the level follows again.
  CHECK(std::fabs(rmsDb(x, 0.95, 1.15) - vowelA) < 2.0);
}

TEST(voice, legato_shortens_the_consonant) {
  // Closure of "ka": detached (fresh voice) vs. mono legato after "a".
  Patch p = voicePatch("a ka", 1);
  p.voice.monoMode = MonoMode::Legato;
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 5.0f);
  const RenderResult r = renderScore(p, "0 note C3 100 1.0\n0.5 note D3 100 0.5\n1.2 end\n");
  // Count the silent frames (5 ms below -50 dB) after 0.5 s.
  auto silent = [](const std::vector<float>& x, double from) {
    int n = 0;
    for (double t = from; t < from + 0.2; t += 0.0025) n += rmsDb(x, t, t + 0.0025) < -50.0 + kModeTrimDb[static_cast<int>(SynthMode::Voice)];  // v0.98.11.8: VOICE trim
    return n * 2.5;
  };
  const double legatoMs = silent(r.left, 0.5);
  CHECK(legatoMs > 10.0 && legatoMs < 35.0);  // 55 ms x 0.5 (less the fade-down)
}

TEST(voice, normalize_keeps_natural_level_differences) {
  initDspTables();
  const ParamLayout& l = *modeOps(SynthMode::Voice).layout;
  auto level = [&](float vowel, float norm) {
    auto p = defaultModeParams(SynthMode::Voice);
    p[static_cast<size_t>(l.find("vowel"))] = vowel;
    p[static_cast<size_t>(l.find("normalize"))] = norm;
    PatchResources res;
    AudioData a;
    renderModeNote(SynthMode::Voice, p.data(), res, 72.0, 1.0, kSr, a);
    return rmsDb(a.samples[0], 0.3, 1.0);
  };
  CHECK(l.find("normalize") == 11);  // appended (stored parameters)
  CHECK(l.params[l.find("normalize")].def == 1.0f);
  // NORMALIZE 1: a and i at C5 at the same level; 0: a is much louder.
  CHECK(std::fabs(level(0, 1.0f) - level(1, 1.0f)) < 1.0);
  CHECK(level(0, 0.0f) - level(1, 0.0f) > 10.0);
  const double half = level(0, 0.5f) - level(1, 0.5f);
  CHECK(half > 4.0 && half < level(0, 0.0f) - level(1, 0.0f) - 3.0);
}

TEST(voice, final_n_and_syllabic_n) {
  // "kon": ん after the key is released; "n" alone: a hum 6 dB below a vowel.
  Patch p = voicePatch("kon a n", 1);
  p.channels[0].amp.env = envAdsr(2.0f, 10.0f, 1.0f, 400.0f);
  const RenderResult r = renderScore(p, "0 note C3 100 0.5\n1.5 note C3 100 0.5\n2.5 note C3 100 0.5\n3.5 end\n");
  const std::vector<float>& x = r.left;
  // After the release (0.5 s) the vowel o turns into ん: far fewer highs.
  auto band2k = [&](double a, double b) {  // share of the energy above ~1.2 kHz
    const size_t s = static_cast<size_t>(a * kSr), e = static_cast<size_t>(b * kSr);
    const double k = std::exp(-2.0 * 3.14159265358979 * 1200.0 / kSr);
    double lp = 0.0, all = 0.0, hi = 0.0;
    for (size_t i = s; i < e; ++i) {
      lp = (1.0 - k) * x[i] + k * lp;
      all += static_cast<double>(x[i]) * x[i];
      hi += (x[i] - lp) * (x[i] - lp);
    }
    return hi / all;
  };
  CHECK(band2k(0.6, 0.75) < 0.5 * band2k(0.3, 0.45));
  // Syllabic ん about 6 dB below the vowel a.
  const double d = rmsDb(x, 2.7, 2.95) - rmsDb(x, 1.7, 1.95);
  CHECK(d < -3.0 && d > -10.0);
}

TEST(voice, lyrics_in_patch_json_cards_and_score) {
  Patch p = voicePatch("ko n ni chi wa");
  p.lyrics.end = LyricsEnd::Stop;
  sanitize(p);
  Patch q;
  REQUIRE(patchFromJson(patchToJson(p), q).ok);
  CHECK(std::string(q.lyrics.text.data()) == "ko n ni chi wa");
  CHECK(q.lyrics.end == LyricsEnd::Stop && q.lyrics.count == 5);
  // Patch card (compact JSON against the defaults).
  Patch c;
  REQUIRE(patchFromCompactJson(patchToCompactJson(p), kCardFormat, c).ok);
  CHECK(c.lyrics.sameSyllables(p.lyrics));
  CHECK(patchToCompactJson(makeInitPatch()).find("lyrics") == std::string::npos);
  // Bad lyrics in a patch file: a warning, the readable syllables kept.
  PatchIoResult pr = patchFromJson(R"({"format":3,"lyrics":{"text":"ka q ki"}})", q);
  CHECK(pr.ok && !pr.warnings.empty());

  // Score: 'lyrics' / 'lyrics_end' at the head, timed 'lyrics_reset'.
  Score s;
  std::string err;
  REQUIRE(parseScore("lyrics o ri je ne shi su\nlyrics_end stop\n0 note C4 100 1\n2 lyrics_reset\n", s, err));
  CHECK(s.hasLyrics && s.lyrics == "o ri je ne shi su" && s.lyricsEnd == 1);
  bool reset = false;
  for (const ScoreEvent& e : s.events) reset = reset || e.event.type == EventType::LyricsReset;
  CHECK(reset);
  CHECK(!parseScore("0 note C4 100 1\nlyrics ka\n", s, err));  // must come first
  CHECK(!parseScore("lyrics ka q\n", s, err));
  CHECK(!parseScore("lyrics_end forever\n", s, err));
}

TEST(voice, lyrics_render_is_deterministic) {
  const Patch p = voicePatch("ha hi fu he ho tsu ryo n");
  const char* sc = "0 note C3 100 0.3\n0.4 note D3 100 0.3\n0.8 note E3,G3 100 0.3\n1.2 note C3 100 0.3\n"
                   "1.6 note C3 100 0.3\n2.0 note C3 100 0.3\n2.4 note C3 100 0.3\n2.8 note C3 100 0.3\n3.4 end\n";
  const RenderResult a = renderScore(p, sc), b = renderScore(p, sc);
  CHECK(a.left == b.left);
  float peak = 0.0f;
  for (float v : a.left) peak = std::max(peak, std::fabs(v));
  CHECK(peak < 1.0f && peak > 0.05f);
  CHECK(a.stats.nonFiniteSamples == 0);
}
