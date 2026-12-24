# VOICE: consonants, lyrics and how to tune them

The VOICE mode (SPEC 6.10) sings Japanese syllables written in romaji, one
syllable per note-on. This page explains where the sounds are defined and how
to adjust them by ear.

## Files

| file | what |
|---|---|
| `engine/modes/voice_phonemes.cpp` | **The phoneme table**: one row per consonant. Tune the consonants here. |
| `engine/modes/voice.cpp` | The voice: source, formants, the segment sequence of a syllable, the level follower. Vowel formants (`kVowelTable`), the nasal / voice-bar bandwidths (`kNasalBw`, `kBarBw`). |
| `engine/core/lyrics.cpp` | Romaji -> syllables, and syllables -> hiragana for display. |
| `app/lyrics_en.cpp`, `app/lyrics_en_table.inc` | English words -> romaji: the reading rules, and the table of the words the rules cannot read. |
| `ui/lyrics_entry.cpp` | The lyrics entry of the device: ROMAJI and ENGLISH. |
| `engine/core/engine.cpp` | The lyrics cursor (`advanceSyllable`, `lyricsReset`): one advance per note-on, chords within 30 ms (`config::kLyricsChordMs`). |

## Writing lyrics

- In a patch: `"lyrics": {"text": "ko n ni chi wa", "end": "loop"}` (`end`: `loop` or `stop`).
- In a score (og_render): `lyrics ko n ni chi wa` at the head replaces the
  patch's lyrics; `lyrics_end stop`; `<time> lyrics_reset` goes back to the
  first syllable. See [score_format.md](score_format.md).
- Romaji: Hepburn (`shi chi tsu fu ji sha`) and Kunrei (`si ti tu hu zi sya`).
  Spaces (or `,` `.` `/`) separate words; a word without spaces is split into
  syllables (`konnichiwa`). `n` before a consonant or at the end, `nn` and
  `n'` are ん; a doubled consonant is っ (`kitte`, `matcha`); `-` is ー (the
  previous vowel held). v0.95.1: the Japanese IME spellings for the sounds
  the two systems cannot write: `thi` てぃ, `dhi` でぃ, `twu` とぅ, `dwu` どぅ,
  `swi` すぃ, `zwi` ずぃ, `thu` てゅ, `dhu` でゅ (sung like きゅ: the y glide),
  `fya fyu fyo` ふゃ ふゅ ふょ (`hyu` is ひゅ: human `hyu ma n`, future `fyu cha`),
  e.g. `dhuetto`, `pa-thi-`; `ti` stays ち. A word of one syllable plus ん (`kon`) moves to the ん
  when the key is released. At most 64 syllables.
- **English:** type it as it is under ENGLISH (next section). To write English
  words in ROMAJI yourself: VOICE sings Japanese syllables, so bare English
  spellings skip vowel-less consonants (trailing `t`/`d`/`m`/`r`/`s`/`k`,
  `x`/`q`, `y`, `th` -> `sky` and `rhythm` yield 0 syllables). Write English
  words phonetically as romaji syllables, and **omit extra long vowels (`u`,
  `a`, `-`) — hold the key longer instead** for a more natural result (e.g.
  `hello world` -> `ha ro wa ru do`, not `he ro u wa a ru do`).

| English | Romaji | English | Romaji | English | Romaji |
|---|---|---|---|---|---|
| hello world | `ha ro wa ru do` | robot | `ro bo tto` | music | `myu ji kku` |
| synthesizer | `shi n se sa i za` | computer | `ko n pyu ta` | cyber | `sa i ba` |
| digital | `de ji ta ru` | electric | `e re ku to ri kku` | dream | `do ri mu` |
| star | `su ta` | night | `na i to` | light | `ra i to` |
| love | `ra bu` | heart | `ha to` | voice | `bo i su` |
| sound | `sa u n do` | rhythm | `ri zu mu` | melody | `me ro dhi` |
| harmony | `ha mo ni` | groove | `gu ru bu` | space | `su pe su` |
| sky | `su ka i` | world | `wa ru do` | time | `ta i mu` |
| party | `pa thi` | thank you | `sa n kyu` | good night | `gu ddo na i to` |
| welcome | `we ru ka mu` | origin | `o ri ji n` | genesis | `je ne shi su` |

## English lyrics

ENGLISH in the lyrics entry (the device: LYRICS, then TAB; the Web Editor: the
ROMAJI | ENGLISH switch) reads English words into romaji. The result goes into
the ROMAJI field, where it can be corrected, and is sung only when it is
confirmed there. A patch, a score and the engine know the romaji only.

| device | Web Editor | what |
|---|---|---|
| TAB | ROMAJI \| ENGLISH | the other field; what was typed stays |
| ENTER (ENGLISH) | TO ROMAJI | the reading into ROMAJI; the lyrics do not change yet |
| ENTER (ROMAJI) | APPLY, Enter | these are the lyrics, from the next note |
| ESC after TO ROMAJI | BACK TO ENGLISH | the English again |
| fn + DEL, then ENTER | UNDO | the lyrics before the last confirmation; again: forward |

How it reads:

- No long vowels (hold the key instead), `l` as `r`, `v` as `b`, `th` as `s` / `z`,
  a small っ before a short final stop (`stop` -> `su to ppu`), a final `n` as ん
  (`sun` -> `sa n`), `tr` as `twu` (`tree` -> `twu ri`), `str` as `su to r-`.
- `ay` / `ai` are two syllables (`day` -> `de i`), `a` + consonant + `e` is one
  (`name` -> `ne mu`).
- Endings (`-ing -ed -s -er -est -ly -ness -able ...`), `un-`, contractions
  (`I'm don't you're`), `lovin'` and common compounds (`sunlight`) are read from
  the word inside. Upper case and punctuation do not matter.
- Numbers are read digit by digit, a word without a vowel letter by letter (`DJ`).
- Other scripts and symbols are skipped, and shown as such.
- Rules read most words, the table (at most 1000 words) the exceptions. Names and
  rare words can come out wrong: correct them in ROMAJI.
- 64 syllables and 383 characters at most. The words that do not fit are struck
  through; only whole words are taken.

To see readings or check a list: `og_lyrics_en "dance with me tonight"`,
`og_lyrics_en --list words.tsv` (word, romaji). A word that is read wrong gets a
line in `app/lyrics_en_table.inc` (its notation is explained at the head of
`app/lyrics_en.cpp`) or, when it helps other words too, a rule. The readings of
2700 common words are kept in `tests/fixtures/lyrics_en_words.tsv`.

## A syllable, step by step

Each note builds a short list of segments from the consonant's row, then the
vowel:

```
[っ gap] -> closure -> burst -> frication / murmur / hold / aspiration -> transition -> vowel
```

| kind | segments |
|---|---|
| Plosive (k g t d p b) | closure, burst, [VOT: breath only, k t p], transition |
| Affricate (ts ch z j) | closure, burst, frication, [VOT, ts ch], transition |
| Fricative (s sh) | frication, transition |
| Aspirate (h f) | aspiration (breath through the formants: h the vowel, f rounded lips at its locus), transition |
| Nasal (m n) | murmur (with an anti-resonance, `zeroHz`), transition from its own place (v0.83: not halfway, so n and m differ) |
| Flap (r) | flap (a short, shallow dip of the voice), transition from its own place, the voice back over 15 ms; on a fresh note: a weak closure (15 ms) and a very soft release instead of the dip (v0.83) |
| Semivowel (y w) | hold (the i / u mouth), transition |

- Palatal syllables (`kya`, `nyo`, ...) start the transition from the "i"
  mouth (the y glide), at least 70 ms long; so do sh / ch / j before a / u / o
  (v0.82: sha, chu, jo). v0.83: the glide is 40 ms for sh / ch / j and 45 ms for ry.
- Legato (another key held): closure, frication, murmur and hold x 0.5;
  burst and transition x 0.7. A fresh note (from silence) shortens an
  unvoiced closure to x 0.3; a voiced closure (the voice bar of g d b z j)
  keeps its length (v0.82).
- Level: during every segment before the vowel the level follower is off and
  the gain of the previous vowel is kept (for a fresh note: this vowel's
  estimate). The levels in the table are relative to that vowel level
  (-12 dBFS per voice before the amp envelope). The transition moves the gain
  to the new vowel's estimate; on the vowel the follower runs again. The
  estimates use the real harmonic spectrum of the glottal tables
  (`WaveLibrary::glottalHarmonics`, v0.81).
- Transition (v0.81): it starts halfway between the vowel and the locus
  (`kLocusPart` in voice.cpp); the voice comes in within `kOnsetSec` (6 ms)
  (after r: `kFlapOnsetSec`, 15 ms) and the breath of h / VOT fades out over
  `kAspFadeSec` (10 ms). r starts from its own place, not halfway. k and g take
  their locus from the vowel (front i / e: F2 2300 Hz; a / u / o: just above
  the vowel's F2, with F3 close to it), so the table's k / g locus F2 / F3 is
  not used.
- Burst (v0.82): mainly noise through the formants at the locus (`noiseDb` +
  `kBurstFormantDb`, decaying), plus the band noise at the `burstBand` share
  of the table (v0.83, per consonant). Both rise from zero over 3 ms
  (`kBurstAttackSec`, v0.84) before they decay; the band part decays quickly
  (`kBurstBandDecaySec`, 1.5 ms, v0.84: a band part held to the end of the
  burst was heard as "chi" after t / d). The band part keeps the place colour, the formant part fuses
  the burst with the voice (a bare band-noise burst sounded like a click).
- z / j (v0.82): the frication noise pulses with the glottal cycle
  (`kFricAmDepth`), so it fuses with the voice into one buzzy sound.
- Frication noise goes through a 4th-order band-pass (two 2-pole
  stages), so little hiss leaks outside `noiseHz` +- `noiseBw`. The burst's
  band part stops within 1.5 ms (`kBurstReleaseSec`); the frication fades out
  over 3 ms (`kFricReleaseSec`, v0.84: 8 ms left a "su" on top of the vowel
  onset). After the band-pass a 4th-order Butterworth low-pass
  (`noiseLpHz`, v0.85, moves with SHIFT) takes off the top of the noise: the
  part above 4-5 kHz, where the vowel has almost nothing and the ear is most
  sensitive, was heard as a piercing "su" / "chi" at the onset. `noiseDb` is
  the level after the low-pass; the noise through the formants (burst, VOT)
  keeps the band level before it.

## The columns of the phoneme table

| column | unit | meaning | turn it ... |
|---|---|---|---|
| `kind` | | how the consonant is made (above) | |
| `voiced` | | the vocal folds sound during closure / frication (g d b z j: voice bar, buzz) | |
| `closureMs` | ms | silence before the burst (stops); for `r`, the length of the dip | longer: a stronger, more separated stop |
| `burstMs` | ms | the noise burst after the closure | longer / louder: a harder "k" / "t" |
| `fricMs` | ms | frication, nasal murmur, semivowel hold or aspiration | longer: "sss", "mmm" |
| `transMs` | ms | formant transition into the vowel | longer: softer, more "gliding" |
| `votMs` | ms | k t p ts ch: breath through the formants after the burst, before the voice | longer: more breathy, more clearly unvoiced |
| `noiseHz` | Hz | centre of the burst / frication noise band (moves with SHIFT) | s ~6 kHz, sh ~3.5 kHz, f ~1.6 kHz: lower = darker |
| `noiseBw` | Hz | width of that band | wider: more hiss, less colour |
| `noiseDb` | dB | noise level against the vowel (after the low-pass, v0.85) (the transition of unvoiced stops adds aspiration 6 dB lower) | |
| `voiceDb` | dB | voiced part: voice bar (stops), voice in z / j, nasal murmur, semivowel hold, flap dip | |
| `zeroHz` | Hz | nasals: the anti-resonance ("valley") during the murmur; it fades out over the 12 ms nasal release (`kNasalReleaseSec`) | m ~1000, n ~1800: the m / n difference |
| `burstBand` | 0..1 | share of band noise (at `noiseHz` / `noiseBw`) in the burst; the rest of the burst goes through the formants | higher: a brighter, more "t / d"-like burst; lower: softer, more fused (p / b) |
| `noiseLpHz` | Hz | low-pass on the noise band (moves with SHIFT), 0 = none. s sh t ts ch 5600, z j d 3900 (v0.85) | lower: softer, less piercing; too low: s turns into "h" or "sh" |
| `locus` | Hz | F1..F3 where the transition starts (nasals: the murmur's resonances). 0 = the vowel's own formants | F2 decides the place: k ~2000, t ~1700, p / b ~900 |

`kNasalNFormants` and `kNasalNZero` (same file) are the formants and the
anti-resonance of ん (syllabic and final).

## Tuning by ear

1. Render the rows: `bash scripts/render_v0.85.sh` writes one WAV per kana row
   to `devdocs/renders/v0.85/` (`01_row_a` .. `17_row_special`).
2. Change one row of the table, rebuild (`cmake --build build`), render again.
3. Typical fixes:
   - "k" sounds like "t": lower the locus F2 of `k` or the burst's `noiseHz`.
   - "s" too sharp / lispy: lower `noiseHz` a little or `noiseDb`.
   - "m" and "n" sound alike: move their locus F2 apart (m low, n higher).
   - consonants too long in fast passages: they are already halved in legato;
     shorten `fricMs` / `transMs`.
4. Changing the table changes how existing lyrics patches sound (the table
   is not stored in patches or patch cards).
