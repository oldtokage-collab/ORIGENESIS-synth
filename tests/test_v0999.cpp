// v0.99.9 AIFF material.
// - AIFF and AIFF-C (NONE / twos, sowt, fl32), 8 / 16 / 24 / 32 bit (and a
//   12-bit file), mono and stereo, several rates: read as the WAV of the same
//   samples is (the same floats, the same rate, so the same 48 kHz samples)
// - the sustain loop (INST + MARK) is read, and a Sampler playing the file
//   alone takes it (PLAY MODE, LOOP START / END)
// - compressed AIFF-C and broken files are refused with a reason, never read
//   past their end (random files too)
// - the material lists, tape folders, MISSING's search, RENAME and EDIT's
//   new name take AIFF; Tables do not list it
// - the Web editor: upload (refused when compressed or of the other kind),
//   listing, peaks, playing as WAV, a zone added with its loop, a sample edit
//   saved as a new WAV beside the AIFF
#include "test.h"
#include "disk_writer.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "core/engine.h"
#include "material.h"
#include "modes/mode.h"
#include "patch_json.h"
#include "patch_meta.h"
#include "resource_loader.h"
#include "smp.h"
#include "synth.h"
#include "tapeset.h"
#include "wav.h"
#include "web_server.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

using namespace og;

// --- writing test files ----------------------------------------------------------

void be16(std::string& b, uint32_t v) {
  b += static_cast<char>((v >> 8) & 0xFF);
  b += static_cast<char>(v & 0xFF);
}
void be32(std::string& b, uint32_t v) {
  for (int i = 3; i >= 0; --i) b += static_cast<char>((v >> (8 * i)) & 0xFF);
}
void le16(std::string& b, uint32_t v) {
  b += static_cast<char>(v & 0xFF);
  b += static_cast<char>((v >> 8) & 0xFF);
}
void le32(std::string& b, uint32_t v) {
  for (int i = 0; i < 4; ++i) b += static_cast<char>((v >> (8 * i)) & 0xFF);
}

// The 80-bit extended number of a whole rate.
void extended(std::string& b, uint32_t rate) {
  int e = 0;
  while ((rate >> (e + 1)) != 0) ++e;
  const uint64_t mant = static_cast<uint64_t>(rate) << (63 - e);
  be16(b, static_cast<uint32_t>(16383 + e));
  for (int i = 7; i >= 0; --i) b += static_cast<char>((mant >> (8 * i)) & 0xFF);
}

std::string chunk(const char* id, const std::string& body) {
  std::string c(id, 4);
  be32(c, static_cast<uint32_t>(body.size()));
  c += body;
  if (body.size() & 1) c += '\0';
  return c;
}

struct AiffSpec {
  int bits = 16;       // the COMM sample size (12 is stored in 16)
  int channels = 1;
  uint32_t rate = 44100;
  std::string comp;    // "" (AIFF), "NONE", "twos", "sowt", "fl32", "ima4"
  int loopMode = 0;    // INST sustain loop: 0 none, 1 forward, 2 forward / backward
  uint32_t loopStart = 0, loopEnd = 0;
  bool markFirst = false;  // MARK / INST before COMM
};

// Integer samples (interleaved, in the range of `bits`) or floats (fl32).
std::string aiffBytes(const AiffSpec& s, const std::vector<int32_t>& ints, const std::vector<float>& floats = {}) {
  const bool fl = s.comp == "fl32";
  const size_t n = fl ? floats.size() : ints.size();
  const uint32_t frames = static_cast<uint32_t>(n / static_cast<size_t>(s.channels));
  const int bytes = fl ? 4 : (s.bits + 7) / 8;
  std::string comm;
  be16(comm, static_cast<uint32_t>(s.channels));
  be32(comm, frames);
  be16(comm, static_cast<uint32_t>(fl ? 32 : s.bits));
  extended(comm, s.rate);
  if (!s.comp.empty()) {
    comm += s.comp;
    comm += static_cast<char>(4);
    comm += "none";
    comm += '\0';  // pad: count byte + 4
  }
  std::string data;
  be32(data, 0);  // offset
  be32(data, 0);  // block size
  for (size_t i = 0; i < n; ++i) {
    if (fl) {
      uint32_t u;
      std::memcpy(&u, &floats[i], 4);
      be32(data, u);
      continue;
    }
    const uint32_t v = static_cast<uint32_t>(ints[i]) << (bytes * 8 - s.bits);  // left-justified
    if (s.comp == "sowt") {
      for (int k = 0; k < bytes; ++k) data += static_cast<char>((v >> (8 * k)) & 0xFF);
    } else {
      for (int k = bytes - 1; k >= 0; --k) data += static_cast<char>((v >> (8 * k)) & 0xFF);
    }
  }
  std::string extra;
  if (s.loopMode != 0) {
    std::string mark;
    be16(mark, 2);
    be16(mark, 1);
    be32(mark, s.loopStart);
    mark += static_cast<char>(3);
    mark += "beg";  // count byte + 3: even, no pad
    be16(mark, 2);
    be32(mark, s.loopEnd);
    mark += static_cast<char>(4);
    mark += "end1";
    mark += '\0';  // count byte + 4: odd, a pad byte
    std::string inst;
    inst += static_cast<char>(60);   // base note
    inst += static_cast<char>(0);    // detune
    inst += static_cast<char>(0);    // low note
    inst += static_cast<char>(127);  // high note
    inst += static_cast<char>(1);    // low velocity
    inst += static_cast<char>(127);  // high velocity
    be16(inst, 0);                   // gain
    be16(inst, static_cast<uint32_t>(s.loopMode));  // sustain loop
    be16(inst, 1);
    be16(inst, 2);
    be16(inst, 0);  // release loop: none
    be16(inst, 0);
    be16(inst, 0);
    extra = chunk("MARK", mark) + chunk("INST", inst);
  }
  std::string body = s.comp.empty() ? "AIFF" : "AIFC";
  if (!s.comp.empty()) {
    std::string fver;
    be32(fver, 0xA2805140u);
    body += chunk("FVER", fver);
  }
  if (s.markFirst) body += extra;
  body += chunk("COMM", comm);
  body += chunk("NAME", "test");  // a chunk to skip (odd length: padded)
  body += chunk("SSND", data);
  if (!s.markFirst) body += extra;
  std::string f = "FORM";
  be32(f, static_cast<uint32_t>(body.size()));
  return f + body;
}

// A PCM WAV of the same integers (8 bit: unsigned, as WAV has it).
std::string wavBytesOf(int bits, int channels, uint32_t rate, const std::vector<int32_t>& ints) {
  const int bytes = bits / 8;
  std::string data;
  for (int32_t x : ints) {
    if (bits == 8) {
      data += static_cast<char>(static_cast<uint8_t>(x + 128));
      continue;
    }
    for (int k = 0; k < bytes; ++k) data += static_cast<char>((static_cast<uint32_t>(x) >> (8 * k)) & 0xFF);
  }
  std::string fmt;
  le16(fmt, 1);
  le16(fmt, static_cast<uint32_t>(channels));
  le32(fmt, rate);
  le32(fmt, rate * static_cast<uint32_t>(channels * bytes));
  le16(fmt, static_cast<uint32_t>(channels * bytes));
  le16(fmt, static_cast<uint32_t>(bits));
  std::string body = "WAVE";
  body += "fmt ";
  le32(body, static_cast<uint32_t>(fmt.size()));
  body += fmt;
  body += "data";
  le32(body, static_cast<uint32_t>(data.size()));
  body += data;
  std::string f = "RIFF";
  le32(f, static_cast<uint32_t>(body.size()));
  return f + body;
}

void put(const fs::path& p, const std::string& bytes) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary);
  f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string fileBytes(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

// A decaying two-tone signal with full-scale peaks, as integers of `bits`.
std::vector<int32_t> signal(int bits, int channels, int frames, uint32_t seed) {
  std::mt19937 rng(seed);
  std::uniform_int_distribution<int> noise(-3, 3);
  const double top = std::ldexp(1.0, bits - 1);
  std::vector<int32_t> v;
  for (int i = 0; i < frames; ++i)
    for (int c = 0; c < channels; ++c) {
      double x = 0.7 * std::sin(i * (0.031 + 0.01 * c)) + 0.29 * std::sin(i * 0.173);
      if (i == 3) x = c == 0 ? 1.0 : -1.0;  // the extremes
      long long q = std::llround(x * top) + noise(rng);
      q = std::max<long long>(static_cast<long long>(-top), std::min<long long>(static_cast<long long>(top) - 1, q));
      v.push_back(static_cast<int32_t>(q));
    }
  return v;
}

fs::path freshDir(const char* name) {
  const fs::path r = fs::path(OG_TEST_TMP_DIR) / name;
  std::error_code ec;
  fs::remove_all(r, ec);
  fs::create_directories(r);
  return r;
}

bool sameAudio(const WavData& a, const WavData& b) {
  if (a.sampleRate != b.sampleRate || a.channels != b.channels || a.samples.size() != b.samples.size()) return false;
  for (size_t c = 0; c < a.samples.size(); ++c)
    if (a.samples[c] != b.samples[c]) return false;
  return true;
}

}  // namespace

TEST(aiff, reads_as_the_wav_of_the_same_samples) {
  const fs::path root = freshDir("og_v0999_read");
  int cases = 0;
  for (int bits : {8, 16, 24, 32})
    for (int ch : {1, 2})
      for (uint32_t rate : {22050u, 44100u, 48000u, 96000u})
        for (const char* comp : {"", "NONE", "twos", "sowt"}) {
          const std::vector<int32_t> ints = signal(bits, ch, 1500, static_cast<uint32_t>(bits * 7 + ch * 3 + rate));
          AiffSpec s;
          s.bits = bits;
          s.channels = ch;
          s.rate = rate;
          s.comp = comp;
          const fs::path a = root / ("t" + std::to_string(cases) + ".aif"), w = root / ("t" + std::to_string(cases) + ".wav");
          put(a, aiffBytes(s, ints));
          put(w, wavBytesOf(bits, ch, rate, ints));
          WavData da, dw;
          std::string ea, ew;
          const bool okA = readWav(a.string(), da, &ea), okW = readWav(w.string(), dw, &ew);
          CHECK(okA);
          CHECK(okW);
          if (!okA || !okW) std::printf("    %d bit %d ch %u Hz '%s': %s / %s\n", bits, ch, rate, comp, ea.c_str(), ew.c_str());
          CHECK(sameAudio(da, dw));
          WavInfo ia, iw;
          REQUIRE(readWavInfo(a.string(), ia));
          REQUIRE(readWavInfo(w.string(), iw));
          CHECK(ia.aiff);
          CHECK(!iw.aiff);
          CHECK_EQ(ia.frames, iw.frames);
          CHECK_EQ(ia.bits, bits);
          CHECK_EQ(ia.sampleRate, static_cast<int>(rate));
          // The engine's way in (the same data, so the same 48 kHz samples).
          AudioData xa, xw;
          std::string e1, e2;
          REQUIRE(loadAudioFile(a.string(), xa, e1));
          REQUIRE(loadAudioFile(w.string(), xw, e2));
          CHECK(xa.sampleRate == xw.sampleRate);
          CHECK(xa.samples == xw.samples);
          ++cases;
        }
  CHECK_EQ(cases, 128);

  // 12-bit samples (left-justified in 16): read as 16-bit values.
  {
    const std::vector<int32_t> ints = signal(12, 1, 800, 12);
    AiffSpec s;
    s.bits = 12;
    put(root / "b12.aiff", aiffBytes(s, ints));
    std::vector<int32_t> as16;
    for (int32_t x : ints) as16.push_back(x * 16);
    put(root / "b12.wav", wavBytesOf(16, 1, 44100, as16));
    WavData da, dw;
    REQUIRE(readWav((root / "b12.aiff").string(), da));
    REQUIRE(readWav((root / "b12.wav").string(), dw));
    CHECK(sameAudio(da, dw));
  }
  // fl32 (big-endian floats): the floats themselves.
  for (int ch : {1, 2}) {
    std::vector<float> fl;
    for (int i = 0; i < 1000 * ch; ++i) fl.push_back(static_cast<float>(0.9 * std::sin(i * 0.05)) + (i == 7 ? 0.5f : 0.0f));
    AiffSpec s;
    s.comp = "fl32";
    s.channels = ch;
    s.rate = 32000;
    put(root / "f.aifc", aiffBytes(s, {}, fl));
    fs::copy_file(root / "f.aifc", root / "f.aif", fs::copy_options::overwrite_existing);
    WavData d;
    REQUIRE(readWav((root / "f.aif").string(), d));
    CHECK_EQ(d.channels, ch);
    CHECK_EQ(d.sampleRate, 32000);
    REQUIRE(d.samples[0].size() == 1000u);
    bool same = true;
    for (int i = 0; i < 1000; ++i)
      for (int c = 0; c < ch; ++c)
        if (d.samples[static_cast<size_t>(c)][static_cast<size_t>(i)] != fl[static_cast<size_t>(i * ch + c)]) same = false;
    CHECK(same);
    WavInfo info;
    REQUIRE(readWavInfo((root / "f.aif").string(), info));
    CHECK(info.isFloat);
  }
  // Part of a file, and its peaks, as with a WAV.
  {
    WavData part;
    REQUIRE(readWavPart((root / "t5.aif").string(), part, 100, 200));
    WavData whole;
    REQUIRE(readWav((root / "t5.aif").string(), whole));
    REQUIRE(part.samples[0].size() == 200u);
    CHECK(std::equal(part.samples[0].begin(), part.samples[0].end(), whole.samples[0].begin() + 100));
    std::vector<float> pa, pw;
    REQUIRE(readWavPeaks((root / "t5.aif").string(), 64, pa));
    REQUIRE(readWavPeaks((root / "t5.wav").string(), 64, pw));
    CHECK(pa == pw);
  }
  std::error_code ec;
  fs::remove_all(root, ec);
}

TEST(aiff, sustain_loop_read) {
  const fs::path root = freshDir("og_v0999_loop");
  const std::vector<int32_t> ints = signal(16, 2, 4000, 5);
  for (int mode : {1, 2})
    for (bool first : {false, true}) {
      AiffSpec s;
      s.channels = 2;
      s.loopMode = mode;
      s.loopStart = 1000;
      s.loopEnd = 3000;
      s.markFirst = first;
      put(root / "l.aif", aiffBytes(s, ints));
      WavInfo info;
      REQUIRE(readWavInfo((root / "l.aif").string(), info));
      CHECK_EQ(info.loop.mode, mode);
      CHECK_EQ(info.loop.start, 1000);
      CHECK_EQ(info.loop.end, 3000);
    }
  // No INST, a loop mode of 0, markers backwards or past the end: no loop.
  AiffSpec s;
  put(root / "n.aif", aiffBytes(s, signal(16, 1, 500, 1)));
  WavInfo info;
  REQUIRE(readWavInfo((root / "n.aif").string(), info));
  CHECK_EQ(info.loop.mode, 0);
  s.loopMode = 1;
  s.loopStart = 400;
  s.loopEnd = 100;
  put(root / "b.aif", aiffBytes(s, signal(16, 1, 500, 1)));
  REQUIRE(readWavInfo((root / "b.aif").string(), info));
  CHECK_EQ(info.loop.mode, 0);
  s.loopStart = 100;
  s.loopEnd = 9000;  // past the end: cut to it
  put(root / "c.aif", aiffBytes(s, signal(16, 1, 500, 1)));
  REQUIRE(readWavInfo((root / "c.aif").string(), info));
  CHECK_EQ(info.loop.mode, 1);
  CHECK_EQ(info.loop.end, 500);
  std::error_code ec;
  fs::remove_all(root, ec);
}

TEST(aiff, compressed_and_broken_files_refused) {
  const fs::path root = freshDir("og_v0999_broken");
  const std::vector<int32_t> ints = signal(16, 1, 300, 2);
  auto refused = [&](const std::string& bytes, const char* want) {
    put(root / "x.aif", bytes);
    WavData d;
    WavInfo info;
    std::string e1, e2;
    const bool r1 = readWav((root / "x.aif").string(), d, &e1);
    const bool r2 = readWavInfo((root / "x.aif").string(), info, &e2);
    CHECK(!r1);
    CHECK(!r2);
    if (want) {
      CHECK(e1.find(want) != std::string::npos);
      if (e1.find(want) == std::string::npos) std::printf("    error: %s (want %s)\n", e1.c_str(), want);
    }
    AudioData a;
    std::string e3;
    CHECK(!loadAudioFile((root / "x.aif").string(), a, e3));
    CHECK(!e3.empty());
  };
  AiffSpec s;
  s.comp = "ima4";
  refused(aiffBytes(s, ints), "unsupported AIFF-C compression 'ima4'");
  s.comp = "ulaw";
  refused(aiffBytes(s, ints), "unsupported AIFF-C compression");
  s.comp = "";
  const std::string good = aiffBytes(s, ints);
  refused(good.substr(0, 11), "not a WAV or AIFF file");
  refused(good.substr(0, 30), "broken AIFF");  // COMM cut short
  {
    std::string b = "FORM";
    be32(b, 4);
    b += "AIFF";
    refused(b, "no COMM");
  }
  {  // no channels
    std::string b = good;
    const size_t at = b.find("COMM") + 8;
    b[at] = 0;
    b[at + 1] = 0;
    refused(b, "unsupported AIFF layout");
  }
  {  // a rate of 0
    std::string b = good;
    const size_t at = b.find("COMM") + 8 + 8;
    for (int i = 0; i < 10; ++i) b[at + static_cast<size_t>(i)] = 0;
    refused(b, "unsupported sample rate");
  }
  {  // a sample size of 0, and of 40
    std::string b = good;
    const size_t at = b.find("COMM") + 8 + 6;
    b[at] = 0;
    b[at + 1] = 0;
    refused(b, "unsupported sample format");
    b[at + 1] = 40;
    refused(b, "unsupported sample format");
  }
  {  // frames but no SSND
    std::string b = good.substr(0, good.find("NAME"));
    refused(b, "no SSND");
  }
  // SSND shorter than COMM says: the frames that are there.
  {
    put(root / "short.aif", good.substr(0, good.size() - 100));
    WavData d;
    REQUIRE(readWav((root / "short.aif").string(), d));
    CHECK_EQ(d.samples[0].size(), 250u);
  }
  // A WAV named .aif is read as the WAV it is (the reader looks at the bytes).
  put(root / "w.aif", wavBytesOf(16, 1, 44100, ints));
  {
    WavData d;
    CHECK(readWav((root / "w.aif").string(), d));
  }
  // Random bytes after a FORM AIFF head: refused or read, never past the end.
  std::mt19937 rng(99);
  int read = 0;
  for (int k = 0; k < 400; ++k) {
    std::string b = good;
    const int flips = 1 + static_cast<int>(rng() % 12);
    for (int i = 0; i < flips; ++i) b[12 + rng() % (b.size() - 12)] = static_cast<char>(rng() & 0xFF);
    if (k % 3 == 0) b.resize(12 + rng() % (b.size() - 12));
    put(root / "r.aif", b);
    WavData d;
    WavInfo info;
    if (readWavInfo((root / "r.aif").string(), info)) {
      CHECK(info.frames >= 0);
      CHECK(info.frames <= 300);
      if (readWav((root / "r.aif").string(), d)) ++read;
    }
  }
  CHECK(read > 0);
  std::error_code ec;
  fs::remove_all(root, ec);
}

TEST(aiff, lists_tapes_missing_rename_and_edit_names) {
  const fs::path root = freshDir("og_v0999_lists");
  for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images"}) fs::create_directories(root / d);
  AiffSpec s;
  const std::string aif = aiffBytes(s, signal(16, 1, 4410, 3));
  put(root / "Samples/Pads/warm.aif", aif);
  put(root / "Samples/Pads/cold.AIFF", aif);
  put(root / "Samples/kick.aif", aif);
  put(root / "Tables/t.aif", aif);
  put(root / "Tapes/Flute/C4.aif", aif);
  put(root / "Tapes/Flute/C5.aiff", aif);
  forgetMaterialIndex();
  MaterialDir d = listMaterialDir(root.string(), MaterialFolder::Samples, "Pads");
  REQUIRE(d.files.size() == 2u);
  for (const MaterialFile& f : d.files) {
    CHECK(f.readable);
    CHECK_EQ(f.frames, 4410);
    CHECK_EQ(f.sampleRate, 44100);
  }
  d = listMaterialDir(root.string(), MaterialFolder::Samples, "");
  CHECK_EQ(d.files.size(), 1u);
  CHECK_EQ(d.folders.size(), 1u);
  d = listMaterialDir(root.string(), MaterialFolder::Tables, "");
  CHECK(d.files.empty());  // tables: WAV frames only
  // Tapes: a folder of AIFF is a set.
  bool flute = false;
  for (const TapeFolder& t : autoTapeFolders(root.string()))
    if (t.name == "Flute") flute = t.tapes.size() == 2;
  CHECK(flute);
  // MISSING: "kick.wav" found again as "kick.aif" (after files of its own name).
  MaterialFound found = findMaterialByName(root.string(), "Samples", "kick.wav");
  REQUIRE(found.rels.size() == 1u);
  CHECK(found.rels[0] == "Samples/kick.aif");
  put(root / "Samples/Old/kick.wav", wavBytesOf(16, 1, 44100, signal(16, 1, 100, 1)));
  found = findMaterialByName(root.string(), "Samples", "kick.wav");
  REQUIRE(found.rels.size() == 2u);
  CHECK(found.rels[0] == "Samples/Old/kick.wav");
  CHECK(found.rels[1] == "Samples/kick.aif");
  // RENAME keeps the extension.
  const MaterialUse use = scanMaterialUse((root / "Patches").string(), root.string());
  std::string newRel, err;
  REQUIRE(renameMaterial(root.string(), "Samples/Pads/warm.aif", "warmer", use, newRel, nullptr, &err));
  CHECK(newRel == "Samples/Pads/warmer.aif");
  CHECK(fs::exists(root / "Samples/Pads/warmer.aif"));
  // EDIT's SAVE: a new WAV beside the AIFF.
  CHECK(ui::nextEditRel(root.string(), "Samples/Pads/warmer.aif") == "Samples/Pads/warmer_e1.wav");
  // Names.
  CHECK(isAudioFileName("a/b.AIF"));
  CHECK(isAudioFileName("b.aiff"));
  CHECK(isAudioFileName("b.wav"));
  CHECK(!isAudioFileName("b.aifc"));
  CHECK(!isAudioFileName("dir.aif/b"));
  std::error_code ec;
  fs::remove_all(root, ec);
}

namespace {

#ifdef _WIN32
using TestSock = SOCKET;
void closeTestSock(TestSock s) { closesocket(s); }
#else
using TestSock = int;
void closeTestSock(TestSock s) { close(s); }
#endif

struct Resp {
  int status = 0;
  std::string head, body, cookie;
  json j() const { return json::parse(body, nullptr, false); }
};

Resp httpCall(int port, const std::string& method, const std::string& path, const std::string& body = "",
              const std::string& cookie = "") {
  Resp r;
  TestSock s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == static_cast<TestSock>(-1)) return r;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
    closeTestSock(s);
    return r;
  }
  std::string req = method + " " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\nConnection: close\r\n";
  if (!cookie.empty()) req += "Cookie: " + cookie + "\r\n";
  if (method == "POST")
    req += "X-OG-Web: 1\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
  req += "\r\n" + body;
  size_t off = 0;
  while (off < req.size()) {
    const int n = send(s, req.data() + off, static_cast<int>(req.size() - off), 0);
    if (n <= 0) break;
    off += static_cast<size_t>(n);
  }
  std::string raw;
  char buf[8192];
  for (;;) {
    const int n = recv(s, buf, sizeof buf, 0);
    if (n <= 0) break;
    raw.append(buf, static_cast<size_t>(n));
  }
  closeTestSock(s);
  const size_t sep = raw.find("\r\n\r\n");
  if (sep == std::string::npos) return r;
  r.head = raw.substr(0, sep);
  r.body = raw.substr(sep + 4);
  const size_t sp1 = r.head.find(' ');
  if (sp1 != std::string::npos) r.status = std::atoi(r.head.c_str() + sp1 + 1);
  const size_t ck = r.head.find("Set-Cookie: ");
  if (ck != std::string::npos) {
    const size_t end = r.head.find(';', ck + 12), eol = r.head.find("\r\n", ck + 12);
    const size_t cut = std::min(end, eol);
    if (cut != std::string::npos) r.cookie = r.head.substr(ck + 12, cut - (ck + 12));
  }
  return r;
}

std::string enc(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '/') o += "%2F";
    else if (c == ' ') o += "%20";
    else o += c;
  }
  return o;
}

// A data folder whose patch has an empty Sampler on A, and the Web editor.
struct AiffHarness {
  std::string root;
  Engine engine;
  ui::Synth synth;
  platform::WebServer server;
  std::atomic<bool> runUi{true};
  std::mutex uiMu;
  std::thread uiThread;
  int port = 0;
  std::string cookie;

  // background: edits prepared on the worker thread, as in og_sim / og_zero.
  explicit AiffHarness(const char* name, bool background = false) : synth(engine) {
    const fs::path r = fs::path(OG_TEST_TMP_DIR) / ("og_v0999_" + std::string(name));
    std::error_code ec;
    fs::remove_all(r, ec);
    root = r.string();
    for (const char* d : {"Patches", "Samples", "Tapes", "Tables", "Images"}) fs::create_directories(r / d);
    forgetMaterialIndex();
    Patch p = makeInitPatch();
    p.setName("Aiff");
    p.channels[0].enabled = true;
    p.channels[0].mode = SynthMode::Sampler;
    for (int i = 0; i < modeOps(SynthMode::Sampler).layout->count; ++i)
      p.channels[0].params[static_cast<size_t>(i)] = modeOps(SynthMode::Sampler).layout->params[i].def;
    REQUIRE(savePatchFileWithMeta((r / "Patches/01_aiff.json").string(), p, PatchMeta{}));
    engine.prepare(48000.0, 256);
    synth.setBackgroundEdits(background);
    synth.setSettingsDir(root);
    synth.scanData(root);
    synth.selectPatch(0);
    for (int i = 0; i < 400 && synth.loading(); ++i) {
      float l[256]{}, rr[256]{};
      engine.process(l, rr, 256);
      synth.pollLoad();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    platform::WebServerConfig cfg;
    cfg.paths.dataDir = root;
    cfg.paths.factoryDir = (r / "factory").string();
    cfg.paths.webDir = (fs::path(OG_SOURCE_DIR) / "assets" / "web").string();
    cfg.langDir = (fs::path(OG_SOURCE_DIR) / "lang").string();
    cfg.port = 0;
    cfg.bindAddr = "127.0.0.1";
    cfg.fixedPinForTest = "123456";
    std::string err;
    REQUIRE(server.start(cfg, &err));
    port = server.boundPort();
    REQUIRE(port > 0);
    server.pumpUi(synth, 100.0, 5, 0.0f, 0.0f);
    uiThread = std::thread([this]() {
      const auto t0 = std::chrono::steady_clock::now();
      float l[256]{}, rr[256]{};
      while (runUi.load()) {
        {
          std::lock_guard<std::mutex> lk(uiMu);
          engine.process(l, rr, 256);
          synth.pollLoad();
          const double ms = 110.0 + std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
          server.pumpUi(synth, ms, 5, 0.0f, 0.0f);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    const Resp login = httpCall(port, "POST", "/api/auth/login", "{\"pin\":\"123456\"}");
    REQUIRE(login.status == 200);
    cookie = login.cookie;
  }

  ~AiffHarness() {
    runUi.store(false);
    if (uiThread.joinable()) uiThread.join();
    synth.flushSaves();  // v0.99.29: the disk thread may still write settings.json there
    server.stop();
    std::error_code ec;
    og::waitForDiskWrites();  // v0.99.30: the disk thread may still write web_sessions.json there
    fs::remove_all(root, ec);
  }

  Resp get(const std::string& path) { return httpCall(port, "GET", path, "", cookie); }
  Resp post(const std::string& path, const std::string& body) { return httpCall(port, "POST", path, body, cookie); }
  float param(int ch, const char* key) {
    std::lock_guard<std::mutex> lk(uiMu);
    const ChannelPatch& cp = synth.patch().channels[static_cast<size_t>(ch)];
    return cp.params[static_cast<size_t>(modeOps(cp.mode).layout->find(key))];
  }
};

}  // namespace

TEST(aiff, sampler_takes_the_file_loop) {
  AiffHarness h("synth");
  AiffSpec s;
  s.loopMode = 2;
  s.loopStart = 1100;
  s.loopEnd = 3300;
  put(fs::path(h.root) / "Samples/pad.aif", aiffBytes(s, signal(16, 1, 4400, 4)));
  s.loopMode = 0;
  put(fs::path(h.root) / "Samples/plain.aif", aiffBytes(s, signal(16, 1, 4400, 4)));
  {
    std::lock_guard<std::mutex> lk(h.uiMu);
    // Without a zone of its own the loop is not taken (the group has none yet).
    CHECK(!h.synth.applyFileLoop(0, "Samples/pad.aif"));
    SampleSlot z;
    REQUIRE(z.set("Samples/pad.aif"));
    h.synth.setSampleSlots({{0, z}});
    CHECK(h.synth.applyFileLoop(0, "Samples/pad.aif"));
  }
  CHECK_EQ(std::lround(h.param(0, "play_mode")), 2);  // pingpong
  CHECK(std::fabs(h.param(0, "loop_start") - 0.25f) < 1e-6f);
  CHECK(std::fabs(h.param(0, "loop_end") - 0.75f) < 1e-6f);
  {
    std::lock_guard<std::mutex> lk(h.uiMu);
    // No loop in the file: nothing changes.
    CHECK(!h.synth.applyFileLoop(0, "Samples/plain.aif"));
  }
  CHECK_EQ(std::lround(h.param(0, "play_mode")), 2);
  {
    std::lock_guard<std::mutex> lk(h.uiMu);
    // Two zones in the group: the loop is one for both, so not taken.
    SampleSlot z2;
    REQUIRE(z2.set("Samples/plain.aif"));
    h.synth.setSampleSlots({{1, z2}});
    CHECK(!h.synth.applyFileLoop(0, "Samples/pad.aif"));
    // Another mode: not taken.
    CHECK(!h.synth.applyFileLoop(1, "Samples/pad.aif"));
  }
}

TEST(aiff, web_upload_list_play_loop_and_edit) {
  AiffHarness h("web");
  AiffSpec s;
  s.channels = 2;
  s.rate = 44100;
  s.loopMode = 1;
  s.loopStart = 2205;
  s.loopEnd = 6615;
  const std::string aif = aiffBytes(s, signal(16, 2, 8820, 8));
  // Upload into a folder.
  Resp r = h.post("/api/files/upload?folder=Samples&sub=Synth&name=pad.aif", aif);
  REQUIRE(r.status == 200);
  json j = r.j();
  CHECK(j["path"] == "Samples/Synth/pad.aif");
  CHECK_EQ(j["sampleRate"].get<int>(), 44100);
  CHECK_EQ(j["channels"].get<int>(), 2);
  CHECK_EQ(j["frames"].get<int>(), 8820);
  CHECK(fileBytes(fs::path(h.root) / "Samples/Synth/pad.aif") == aif);
  // .aiff into Tapes; refused in Tables.
  CHECK_EQ(h.post("/api/files/upload?folder=Tapes&name=C4.aiff", aif).status, 200);
  CHECK_EQ(h.post("/api/files/upload?folder=Tables&name=t.aif", aif).status, 400);
  // Compressed, broken, and of the other kind: refused, "unsupported", nothing left.
  AiffSpec c;
  c.comp = "ima4";
  r = h.post("/api/files/upload?folder=Samples&name=packed.aif", aiffBytes(c, signal(16, 1, 300, 1)));
  CHECK_EQ(r.status, 400);
  CHECK(r.j().value("unsupported", false));
  CHECK(r.j().value("error", std::string()).find("ima4") != std::string::npos);
  r = h.post("/api/files/upload?folder=Samples&name=cut.aif", aif.substr(0, 40));
  CHECK_EQ(r.status, 400);
  CHECK(r.j().value("unsupported", false));
  r = h.post("/api/files/upload?folder=Samples&name=wave.aif", wavBytesOf(16, 1, 44100, signal(16, 1, 300, 1)));
  CHECK_EQ(r.status, 400);
  CHECK(r.j().value("error", std::string()) == "not an AIFF file");
  r = h.post("/api/files/upload?folder=Samples&name=fake.wav", aif);
  CHECK_EQ(r.status, 400);
  CHECK(!fs::exists(fs::path(h.root) / "Samples/packed.aif"));
  CHECK(!fs::exists(fs::path(h.root) / "Samples/cut.aif"));
  CHECK(!fs::exists(fs::path(h.root) / "Samples/fake.wav"));
  // Listed in its folder, readable, with its length.
  r = h.get("/api/files?folder=Samples&nav=1&dir=Synth");
  REQUIRE(r.status == 200);
  j = r.j();
  REQUIRE(j["files"].size() == 1u);
  CHECK(j["files"][0]["kind"] == "wav");
  CHECK(j["files"][0]["readable"].get<bool>());
  CHECK(std::fabs(j["files"][0]["seconds"].get<double>() - 0.2) < 1e-6);
  // The waveform, and playing as a WAV (any browser).
  r = h.get("/api/files/peaks?path=" + enc("Samples/Synth/pad.aif") + "&cols=64");
  CHECK_EQ(r.status, 200);
  r = h.get("/api/files/download?path=" + enc("Samples/Synth/pad.aif") + "&inline=1");
  REQUIRE(r.status == 200);
  CHECK(r.head.find("audio/wav") != std::string::npos);
  CHECK(r.body.compare(0, 4, "RIFF") == 0);
  {
    put(fs::path(h.root) / "played.wav", r.body);
    WavData played, src;
    REQUIRE(readWav((fs::path(h.root) / "played.wav").string(), played));
    REQUIRE(readWav((fs::path(h.root) / "Samples/Synth/pad.aif").string(), src));
    CHECK_EQ(played.sampleRate, 44100);
    REQUIRE(played.samples.size() == 2u);
    REQUIRE(played.samples[0].size() == src.samples[0].size());
    float worst = 0.0f;
    for (size_t c = 0; c < 2; ++c)
      for (size_t i = 0; i < src.samples[c].size(); ++i) worst = std::max(worst, std::fabs(played.samples[c][i] - src.samples[c][i]));
    CHECK(worst < 3.0f / 32768.0f);  // 16 bit with dither
  }
  r = h.get("/api/files/download?path=" + enc("Samples/Synth/pad.aif"));  // the file itself, to save
  CHECK(r.body == aif);
  // A zone added from the Web: the Sampler takes the file's loop.
  r = h.post("/api/panel/structure", R"({"action":"zone_add","ch":0,"paths":["Samples/Synth/pad.aif"]})");
  REQUIRE(r.status == 200);
  CHECK(r.j().value("fileLoop", false));
  bool took = false;
  const auto loopEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(4000);
  while (!took && std::chrono::steady_clock::now() < loopEnd) {
    took = std::lround(h.param(0, "play_mode")) == 1 && std::fabs(h.param(0, "loop_start") - 0.25f) < 1e-6f &&
           std::fabs(h.param(0, "loop_end") - 0.75f) < 1e-6f;
    if (!took) std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  CHECK(took);
  // A sample edit of the AIFF: a new WAV beside it, the AIFF as it was.
  r = h.post("/api/waves/sample_edit", R"({"action":"process","kind":"reverse","path":"Samples/Synth/pad.aif"})");
  REQUIRE(r.status == 200);
  const std::string out = r.j().value("path", std::string());
  CHECK(out == "Samples/Synth/pad_e1.wav");
  WavInfo info;
  REQUIRE(readWavInfo((fs::path(h.root) / "Samples/Synth/pad_e1.wav").string(), info));
  CHECK(!info.aiff);
  CHECK(fileBytes(fs::path(h.root) / "Samples/Synth/pad.aif") == aif);
  // Rename and move keep it an AIFF.
  r = h.post("/api/files/rename", R"({"path":"Samples/Synth/pad.aif","newName":"pad2"})");
  CHECK_EQ(r.status, 200);
  CHECK(fs::exists(fs::path(h.root) / "Samples/Synth/pad2.aif"));
  r = h.post("/api/files/move", R"({"path":"Samples/Synth/pad2.aif","toDir":""})");
  CHECK_EQ(r.status, 200);
  CHECK(fs::exists(fs::path(h.root) / "Samples/pad2.aif"));
}

// v0.99.9.1: the Web panel's picture of a Sampler gets the waveform once the
// sample has loaded. With edits prepared in the background (as on the device)
// the picture was built before the sample was there and never again
// ("NO MATERIAL"): it waited for resources() to change its address, which it
// never does.
TEST(aiff, web_viz_draws_the_sample_once_loaded) {
  AiffHarness h("viz", true);
  AiffSpec s;
  s.loopMode = 1;
  s.loopStart = 1000;
  s.loopEnd = 3000;
  put(fs::path(h.root) / "Samples/pad.aif", aiffBytes(s, signal(16, 1, 4400, 4)));
  put(fs::path(h.root) / "Samples/two.aif", aiffBytes(s, signal(16, 1, 2200, 4)));
  Resp r = h.post("/api/panel/structure", R"({"action":"zone_add","ch":0,"paths":["Samples/pad.aif"]})");
  REQUIRE(r.status == 200);
  auto drawnAs = [&h](const char* name) {
    for (int i = 0; i < 300; ++i) {
      const Resp v = h.get("/api/panel/viz");
      const json vj = json::parse(v.body, nullptr, false);
      if (!vj.is_discarded() && vj.contains("channels") && !vj["channels"].empty()) {
        const json& src = vj["channels"][0]["src"];
        if (src.value("name", std::string()) == name && src.contains("peaks") && src["peaks"].size() == 96) return true;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
  };
  CHECK(drawnAs("pad.aif"));
  // Its file replaced: the new picture (FILE on zone 1).
  r = h.post("/api/panel/structure", R"({"action":"assign_material","kind":"sample","ch":-1,"slot":0,"path":"Samples/two.aif"})");
  REQUIRE(r.status == 200);
  CHECK(drawnAs("two.aif"));
}
