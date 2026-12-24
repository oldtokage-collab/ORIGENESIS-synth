#include "wav.h"

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#if defined(__linux__)
#include <fcntl.h>
#endif

#include "disk_writer.h"
#include "file_util.h"

namespace og {
namespace {

void put16(std::vector<uint8_t>& b, uint16_t v) {
  b.push_back(static_cast<uint8_t>(v & 0xFF));
  b.push_back(static_cast<uint8_t>(v >> 8));
}
void put32(std::vector<uint8_t>& b, uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
}
void putTag(std::vector<uint8_t>& b, const char* t) { b.insert(b.end(), t, t + 4); }

uint32_t rd32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint16_t rd16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

}  // namespace

namespace {

// One channel (right == nullptr) or two, as the bytes of a WAV file.
std::vector<uint8_t> encodeWav(const std::vector<float>& left, const std::vector<float>* right, int sampleRate, WavFormat fmt) {
  const uint16_t nch = right ? 2 : 1;
  const size_t frames = right ? std::min(left.size(), right->size()) : left.size();
  const int bytesPer = fmt == WavFormat::Pcm16 ? 2 : (fmt == WavFormat::Pcm24 ? 3 : 4);
  const uint16_t formatTag = fmt == WavFormat::Float32 ? 3 : 1;
  const uint32_t dataBytes = static_cast<uint32_t>(frames * nch * bytesPer);

  std::vector<uint8_t> b;
  b.reserve(44 + dataBytes);
  putTag(b, "RIFF");
  put32(b, 36 + dataBytes);
  putTag(b, "WAVE");
  putTag(b, "fmt ");
  put32(b, 16);
  put16(b, formatTag);
  put16(b, nch);
  put32(b, static_cast<uint32_t>(sampleRate));
  put32(b, static_cast<uint32_t>(sampleRate * nch * bytesPer));
  put16(b, static_cast<uint16_t>(nch * bytesPer));
  put16(b, static_cast<uint16_t>(bytesPer * 8));
  putTag(b, "data");
  put32(b, dataBytes);

  uint32_t rng = 0x2545F491u;
  auto rnd = [&rng]() {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return static_cast<float>(rng >> 8) / 16777216.0f;  // 0..1
  };
  for (size_t i = 0; i < frames; ++i) {
    for (int c = 0; c < nch; ++c) {
      float x = c == 0 ? left[i] : (*right)[i];
      if (!std::isfinite(x)) x = 0.0f;
      if (fmt == WavFormat::Float32) {
        uint32_t u;
        std::memcpy(&u, &x, 4);
        put32(b, u);
      } else if (fmt == WavFormat::Pcm16) {
        const float d = (rnd() - rnd());  // TPDF, +-1 LSB
        long v = std::lround(x * 32767.0f + d);
        v = v < -32768 ? -32768 : (v > 32767 ? 32767 : v);
        put16(b, static_cast<uint16_t>(static_cast<int16_t>(v)));
      } else {
        long v = std::lround(static_cast<double>(x) * 8388607.0);
        v = v < -8388608 ? -8388608 : (v > 8388607 ? 8388607 : v);
        const uint32_t u = static_cast<uint32_t>(v);
        b.push_back(static_cast<uint8_t>(u & 0xFF));
        b.push_back(static_cast<uint8_t>((u >> 8) & 0xFF));
        b.push_back(static_cast<uint8_t>((u >> 16) & 0xFF));
      }
    }
  }
  return b;
}

bool writeWavChannels(const std::string& path, const std::vector<float>& left, const std::vector<float>* right,
                      int sampleRate, WavFormat fmt, std::string* error) {
  const std::vector<uint8_t> b = encodeWav(left, right, sampleRate, fmt);
  errno = 0;
  std::ofstream f(std::filesystem::path(path), std::ios::binary);
  if (f) {
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    f.close();
  }
  if (f) return true;
  noteWriteFault(errno);
  if (error) *error = "cannot write " + path;
  return false;
}

}  // namespace

bool writeWavStereo(const std::string& path, const std::vector<float>& left,
                    const std::vector<float>& right, int sampleRate, WavFormat fmt,
                    std::string* error) {
  return writeWavChannels(path, left, &right, sampleRate, fmt, error);
}

bool writeWavMono(const std::string& path, const std::vector<float>& samples, int sampleRate, WavFormat fmt,
                  std::string* error) {
  return writeWavChannels(path, samples, nullptr, sampleRate, fmt, error);
}

std::vector<uint8_t> wavBytes(const WavData& d, WavFormat fmt) {
  static const std::vector<float> kNone;
  if (d.samples.empty()) return encodeWav(kNone, nullptr, d.sampleRate > 0 ? d.sampleRate : 48000, fmt);
  return encodeWav(d.samples[0], d.samples.size() > 1 ? &d.samples[1] : nullptr, d.sampleRate, fmt);
}

namespace {

// An open file, closed when it goes. On Linux the file's pages are dropped
// from the page cache when it is closed (v0.98.1.1): a sample is read once
// and kept as floats, so its file in the cache only takes memory the audio
// thread may need (SPEC 19 #107).
struct ReadFile {
  std::FILE* f = nullptr;
  explicit ReadFile(const std::string& path) : f(openFileUtf8(path, "rb")) {}
  ~ReadFile() {
    if (!f) return;
#if defined(__linux__)
    posix_fadvise(fileno(f), 0, 0, POSIX_FADV_DONTNEED);
#endif
    std::fclose(f);
  }
  ReadFile(const ReadFile&) = delete;
  ReadFile& operator=(const ReadFile&) = delete;
  bool read(void* p, size_t n) { return std::fread(p, 1, n, f) == n; }
  bool seek(long long at) { return std::fseek(f, static_cast<long>(at), SEEK_SET) == 0; }
};

}  // namespace

namespace {

struct Header {
  uint16_t tag = 0, ch = 0, bits = 0;  // bits: the bits each sample takes in the file (8 / 16 / 24 / 32)
  uint32_t sr = 0;
  long long dataAt = -1;
  uint32_t dataLen = 0;
  bool bigEndian = false;  // v0.99.9: AIFF (not sowt)
  bool signed8 = false;    // v0.99.9: AIFF's 8-bit samples are signed
  bool aiff = false;
  AudioLoop loop;
};

uint32_t be32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
         static_cast<uint32_t>(p[3]);
}
uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }

// The 80-bit IEEE extended number of an AIFF's COMM (its sample rate).
double extended80(const uint8_t* p) {
  const int expo = ((p[0] & 0x7F) << 8) | p[1];
  uint64_t mant = 0;
  for (int i = 0; i < 8; ++i) mant = (mant << 8) | p[2 + i];
  if (expo == 0 && mant == 0) return 0.0;
  if (expo == 0x7FFF) return 0.0;  // infinity / NaN: refused as a rate
  const double v = std::ldexp(static_cast<double>(mant), expo - 16383 - 63);
  return (p[0] & 0x80) ? -v : v;
}

// v0.99.9: the chunks of an AIFF / AIFF-C file (FORM ... AIFF / AIFC).
bool readAiffHeader(ReadFile& f, long long size, bool aifc, Header& h, std::string* error) {
  auto fail = [error](const std::string& why) {
    if (error) *error = why;
    return false;
  };
  h.aiff = true;
  h.bigEndian = true;
  h.signed8 = true;
  h.tag = 1;
  uint32_t frames = 0;
  int sampleSize = 0;
  bool comm = false;
  struct Marker {
    uint16_t id;
    uint32_t pos;
  };
  std::vector<Marker> markers;
  int loopMode = 0, loopBegin = -1, loopEnd = -1;
  long long p = 12;
  while (p + 8 <= size) {
    uint8_t c[8];
    if (!f.seek(p) || !f.read(c, 8)) break;
    const uint32_t len = be32(c + 4);
    const long long avail = size - (p + 8);
    const size_t take = static_cast<size_t>(std::min<long long>(std::min<uint32_t>(len, 4096), std::max<long long>(0, avail)));
    if (!std::memcmp(c, "COMM", 4)) {
      uint8_t b[64] = {};
      const size_t n = std::min<size_t>(take, sizeof b);
      if (n < 18 || !f.read(b, n)) return fail("broken AIFF (COMM)");
      h.ch = be16(b);
      frames = be32(b + 2);
      sampleSize = be16(b + 6);
      const double rate = extended80(b + 8);
      h.sr = rate > 0.0 && rate < 1.0e7 ? static_cast<uint32_t>(std::lround(rate)) : 0;
      if (aifc) {
        if (n < 22) return fail("broken AIFF-C (COMM)");
        const std::string comp(reinterpret_cast<const char*>(b + 18), 4);
        if (comp == "NONE" || comp == "twos") {
          // big-endian integers, as AIFF
        } else if (comp == "sowt") {
          h.bigEndian = false;
        } else if (comp == "fl32" || comp == "FL32") {
          h.tag = 3;
        } else {
          return fail("unsupported AIFF-C compression '" + comp + "'");
        }
      }
      comm = true;
    } else if (!std::memcmp(c, "SSND", 4)) {
      uint8_t b[8];
      if (len < 8 || avail < 8 || !f.read(b, 8)) return fail("broken AIFF (SSND)");
      const uint32_t offset = be32(b);
      const long long at = p + 8 + 8 + offset;
      const long long have = std::min<long long>(static_cast<long long>(len) - 8 - offset, size - at);
      if (have < 0) return fail("broken AIFF (SSND)");
      h.dataAt = at;
      h.dataLen = static_cast<uint32_t>(std::min<long long>(have, 0xFFFFFFFFLL));
    } else if (!std::memcmp(c, "MARK", 4)) {
      std::vector<uint8_t> b(take);
      if (take >= 2 && f.read(b.data(), take)) {
        const int count = be16(b.data());
        size_t q = 2;
        for (int i = 0; i < count && q + 7 <= take; ++i) {
          markers.push_back({be16(&b[q]), be32(&b[q + 2])});
          const size_t nameLen = b[q + 6];
          q += 6 + 1 + nameLen;
          if (((1 + nameLen) & 1) != 0) ++q;  // the name (count byte included) is padded to an even length
        }
      }
    } else if (!std::memcmp(c, "INST", 4)) {
      uint8_t b[20];
      if (take >= 14 && f.read(b, std::min<size_t>(take, sizeof b))) {
        loopMode = be16(b + 8);  // sustain loop: play mode, begin marker, end marker
        loopBegin = be16(b + 10);
        loopEnd = be16(b + 12);
      }
    }
    p += 8 + static_cast<long long>(len) + (len & 1);
  }
  if (!comm) return fail("broken AIFF (no COMM)");
  if (h.dataAt < 0 && frames > 0) return fail("broken AIFF (no SSND)");
  if (h.ch == 0) return fail("unsupported AIFF layout");
  if (h.tag == 3) {
    if (sampleSize != 32) return fail("unsupported sample format");
    h.bits = 32;
  } else {
    if (sampleSize < 1 || sampleSize > 32) return fail("unsupported sample format");
    h.bits = static_cast<uint16_t>(((sampleSize + 7) / 8) * 8);  // e.g. 12-bit samples take 16 bits, left-justified
  }
  if (h.dataAt < 0) {  // no frames at all
    h.dataAt = 0;
    h.dataLen = 0;
  }
  const uint64_t want = static_cast<uint64_t>(frames) * (h.bits / 8) * h.ch;
  if (want < h.dataLen) h.dataLen = static_cast<uint32_t>(want);
  // The sustain loop, when both markers exist and make a range.
  if (loopMode == 1 || loopMode == 2) {
    int64_t a = -1, b = -1;
    for (const Marker& m : markers) {
      if (m.id == loopBegin) a = m.pos;
      if (m.id == loopEnd) b = m.pos;
    }
    const int64_t all = static_cast<int64_t>(h.dataLen / ((h.bits / 8) * h.ch));
    if (a >= 0 && b > a && a < all) {
      h.loop.mode = loopMode;
      h.loop.start = a;
      h.loop.end = std::min<int64_t>(b, all);
    }
  }
  return true;
}

// The chunks of an open file (v0.98.8: shared by readWav() and readWavInfo()).
bool readHeader(ReadFile& f, const std::string& path, Header& h, std::string* error) {
  std::fseek(f.f, 0, SEEK_END);
  const long long size = std::ftell(f.f);
  uint8_t head[12];
  if (size < 12 || !f.seek(0) || !f.read(head, 12)) {
    if (error) *error = "not a WAV or AIFF file";
    return false;
  }
  if (!std::memcmp(head, "FORM", 4) && (!std::memcmp(head + 8, "AIFF", 4) || !std::memcmp(head + 8, "AIFC", 4))) {
    if (!readAiffHeader(f, size, !std::memcmp(head + 8, "AIFC", 4), h, error)) return false;
    if (h.sr < 8000 || h.sr > 192000) {
      if (error) *error = "unsupported sample rate";
      return false;
    }
    return true;
  }
  if (std::memcmp(head, "RIFF", 4) || std::memcmp(head + 8, "WAVE", 4)) {
    if (error) *error = "not a WAV or AIFF file";
    return false;
  }
  long long p = 12;
  while (p + 8 <= size) {
    uint8_t c[8];
    if (!f.seek(p) || !f.read(c, 8)) break;
    const uint32_t len = rd32(c + 4);
    const long long avail = size - (p + 8);
    if (!std::memcmp(c, "fmt ", 4) && len >= 16 && avail >= 16) {
      uint8_t body[26] = {};
      const size_t n = static_cast<size_t>(std::min<long long>(std::min<uint32_t>(len, 26), avail));
      if (!f.read(body, n)) break;
      h.tag = rd16(body);
      h.ch = rd16(body + 2);
      h.sr = rd32(body + 4);
      h.bits = rd16(body + 14);
      if (h.tag == 0xFFFE && n >= 26) h.tag = rd16(body + 24);  // extensible
    } else if (!std::memcmp(c, "data", 4)) {
      h.dataAt = p + 8;
      h.dataLen = static_cast<uint32_t>(std::min<long long>(len, avail));
    }
    p += 8 + static_cast<long long>(len) + (len & 1);
  }
  if (h.dataAt < 0 || h.ch == 0 || (h.tag != 1 && h.tag != 3)) {
    if (error) *error = "unsupported WAV layout";
    return false;
  }
  if (h.sr < 8000 || h.sr > 192000) {  // v0.98.8.5.1 (review #3): a broken header is not converted into huge buffers
    if (error) *error = "unsupported sample rate";
    return false;
  }
  if (!((h.tag == 1 && (h.bits == 8 || h.bits == 16 || h.bits == 24 || h.bits == 32)) || (h.tag == 3 && h.bits == 32))) {
    if (error) *error = "unsupported sample format";
    return false;
  }
  (void)path;
  return true;
}

}  // namespace

bool isAiffExt(const std::string& e) { return e == ".aif" || e == ".aiff"; }
bool isAudioExt(const std::string& e) { return e == ".wav" || isAiffExt(e); }
bool isAudioFileName(const std::string& name) {
  const size_t dot = name.find_last_of('.');
  const size_t slash = name.find_last_of('/');
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return false;
  std::string e = name.substr(dot);
  for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return isAudioExt(e);
}

bool readWavInfo(const std::string& path, WavInfo& out, std::string* error) {
  ReadFile f(path);
  if (!f.f) {
    if (error) *error = "cannot open " + path;
    return false;
  }
#if defined(__linux__)
  // v0.98.11.2: only the chunk heads are read: no 128 KB read ahead of each
  // (1818 files on the device: 3.0 s -> 0.1 - 0.9 s).
  posix_fadvise(fileno(f.f), 0, 0, POSIX_FADV_RANDOM);
#endif
  Header h;
  if (!readHeader(f, path, h, error)) return false;
  out.sampleRate = static_cast<int>(h.sr);
  out.channels = h.ch;
  out.bits = h.bits;
  out.isFloat = h.tag == 3;
  out.frames = static_cast<int64_t>(h.dataLen / (static_cast<uint32_t>(h.bits / 8) * h.ch));
  out.aiff = h.aiff;
  out.loop = h.loop;
  return true;
}

// v0.98.1.1: the chunks are found first, the floats allocated once, and the
// samples read 64 KB at a time straight into them. Before, the whole file
// was read into a growing byte array first (about twice the file at its
// highest) and then converted (SPEC 19 #107).
namespace {

// v0.98.8.5.1: the samples of frames [first, first + count) read 64 KB at a
// time and handed to `fn(frame0, n, chans)` (chans[c]: n floats of channel c,
// c < keep). Nothing of the whole file is held.
template <class F>
bool streamWav(ReadFile& f, const Header& h, const std::string& path, size_t first, size_t count, int keep, std::string* error,
               F&& fn) {
  const uint16_t tag = h.tag, ch = h.ch, bits = h.bits;
  const int bytes = bits / 8;
  const size_t frameBytes = static_cast<size_t>(bytes) * ch;
  if (!f.seek(h.dataAt + static_cast<long long>(first * frameBytes))) {
    if (error) *error = "cannot read " + path;
    return false;
  }
  const size_t chunkFrames = std::max<size_t>(1, 65536 / frameBytes);
  std::vector<uint8_t> buf(chunkFrames * frameBytes);
  std::vector<std::vector<float>> conv(static_cast<size_t>(keep), std::vector<float>(chunkFrames));
  std::vector<const float*> ptrs(static_cast<size_t>(keep));
  for (size_t i0 = 0; i0 < count; i0 += chunkFrames) {
    const size_t n = std::min(chunkFrames, count - i0);
    if (!f.read(buf.data(), n * frameBytes)) {
      if (error) *error = "cannot read " + path;
      return false;
    }
    for (size_t i = 0; i < n; ++i) {
      for (int c = 0; c < keep; ++c) {
        const uint8_t* sp = buf.data() + (i * ch + static_cast<size_t>(c)) * static_cast<size_t>(bytes);
        float v = 0.0f;
        if (h.bigEndian) {  // v0.99.9: AIFF
          if (tag == 3) {
            const uint32_t u = be32(sp);
            std::memcpy(&v, &u, 4);
          } else if (bits == 8) {
            v = static_cast<int8_t>(sp[0]) / 128.0f;
          } else if (bits == 16) {
            v = static_cast<int16_t>(be16(sp)) / 32768.0f;
          } else if (bits == 24) {
            int32_t x = static_cast<int32_t>((sp[0] << 16) | (sp[1] << 8) | sp[2]);
            if (x & 0x800000) x |= ~0xFFFFFF;
            v = static_cast<float>(x / 8388608.0);
          } else {
            v = static_cast<float>(static_cast<int32_t>(be32(sp)) / 2147483648.0);
          }
        } else if (tag == 3) {
          std::memcpy(&v, sp, 4);
        } else if (bits == 8) {  // v0.99.9: sowt's 8-bit samples are signed too
          v = h.signed8 ? static_cast<int8_t>(sp[0]) / 128.0f : (static_cast<int>(sp[0]) - 128) / 128.0f;
        } else if (bits == 16) {
          v = static_cast<int16_t>(rd16(sp)) / 32768.0f;
        } else if (bits == 24) {
          int32_t x = static_cast<int32_t>(sp[0] | (sp[1] << 8) | (sp[2] << 16));
          if (x & 0x800000) x |= ~0xFFFFFF;
          v = static_cast<float>(x / 8388608.0);
        } else {
          v = static_cast<float>(static_cast<int32_t>(rd32(sp)) / 2147483648.0);
        }
        conv[static_cast<size_t>(c)][i] = v;
      }
    }
    for (int c = 0; c < keep; ++c) ptrs[static_cast<size_t>(c)] = conv[static_cast<size_t>(c)].data();
    fn(first + i0, n, ptrs.data());
  }
  return true;
}

}  // namespace

bool readWav(const std::string& path, WavData& out, std::string* error) {
  return readWavPart(path, out, 0, SIZE_MAX, error);
}

bool readWavPart(const std::string& path, WavData& out, size_t first, size_t maxFrames, std::string* error) {
  ReadFile f(path);
  if (!f.f) {
    if (error) *error = "cannot open " + path;
    return false;
  }
  Header h;
  if (!readHeader(f, path, h, error)) return false;
  const size_t frameBytes = static_cast<size_t>(h.bits / 8) * h.ch;
  const size_t all = h.dataLen / frameBytes;
  first = std::min(first, all);
  const size_t frames = std::min(maxFrames, all - first);
  // v0.98.8.5.1 (review #3): the first two channels only (the engine keeps two).
  const int keep = std::min<int>(h.ch, 2);
  out.sampleRate = static_cast<int>(h.sr);
  out.channels = keep;
  // v0.98.8.1: each channel allocated in place (assign(ch, vector(frames))
  // made a temporary of a whole channel and copied it: twice the memory of a
  // mono file for a moment, SPEC 19 #124).
  out.samples.clear();
  out.samples.resize(static_cast<size_t>(keep));
  for (std::vector<float>& c : out.samples) c.resize(frames);
  return streamWav(f, h, path, first, frames, keep, error, [&out, first, keep](size_t at, size_t n, const float* const* chans) {
    for (int c = 0; c < keep; ++c) std::copy_n(chans[c], n, out.samples[static_cast<size_t>(c)].begin() + static_cast<std::ptrdiff_t>(at - first));
  });
}

bool readWavPeaks(const std::string& path, int columns, std::vector<float>& peaks, std::string* error) {
  ReadFile f(path);
  if (!f.f) {
    if (error) *error = "cannot open " + path;
    return false;
  }
  Header h;
  if (!readHeader(f, path, h, error)) return false;
  const size_t frames = h.dataLen / (static_cast<size_t>(h.bits / 8) * h.ch);
  columns = std::max(1, columns);
  peaks.assign(static_cast<size_t>(columns), 0.0f);
  if (frames == 0) return true;
  const int keep = std::min<int>(h.ch, 2);
  return streamWav(f, h, path, 0, frames, keep, error, [&](size_t at, size_t n, const float* const* chans) {
    for (size_t i = 0; i < n; ++i) {
      const size_t col = std::min(static_cast<size_t>(columns) - 1, (at + i) * static_cast<size_t>(columns) / frames);
      float m = peaks[col];
      for (int c = 0; c < keep; ++c) m = std::max(m, std::fabs(chans[c][i]));
      peaks[col] = std::min(1.0f, m);
    }
  });
}

bool commitWavFile(const std::string& tmpPath, const std::string& path, bool ok, std::string* error) {
  std::error_code ec;
  if (ok) {
    if (commitFile(tmpPath, path, error)) return true;  // v0.99.29 (S1): with fsync
  }
  std::filesystem::remove(tmpPath, ec);
  return false;
}

// --- v0.98.8: WavStreamWriter -------------------------------------------------

WavStreamWriter::~WavStreamWriter() {
  if (f_) close();
}

bool WavStreamWriter::open(const std::string& path, int channels, int sampleRate, std::string* error) {
  if (f_) close();
  channels_ = channels == 2 ? 2 : 1;
  frames_ = 0;
  path_ = path;
  f_ = openFileUtf8(path, "wb");
  if (!f_) {
    noteWriteFault(errno);
    if (error) *error = "cannot write " + path;
    return false;
  }
  // The 44-byte header with the sizes left at 0 (close() fills them in).
  std::vector<uint8_t> b;
  putTag(b, "RIFF");
  put32(b, 36);
  putTag(b, "WAVE");
  putTag(b, "fmt ");
  put32(b, 16);
  put16(b, 1);
  put16(b, static_cast<uint16_t>(channels_));
  put32(b, static_cast<uint32_t>(sampleRate));
  put32(b, static_cast<uint32_t>(sampleRate * channels_ * 3));
  put16(b, static_cast<uint16_t>(channels_ * 3));
  put16(b, 24);
  putTag(b, "data");
  put32(b, 0);
  if (std::fwrite(b.data(), 1, b.size(), f_) != b.size()) {
    noteWriteFault(errno);
    if (error) *error = "cannot write " + path;
    std::fclose(f_);
    f_ = nullptr;
    return false;
  }
  return true;
}

bool WavStreamWriter::write(const float* in, size_t frames) {
  if (!f_) return false;
  const size_t n = frames * static_cast<size_t>(channels_);
  buf_.resize(n * 3);
  for (size_t i = 0; i < n; ++i) {
    float x = in[i];
    if (!std::isfinite(x)) x = 0.0f;
    long v = std::lround(static_cast<double>(x) * 8388607.0);
    v = v < -8388608 ? -8388608 : (v > 8388607 ? 8388607 : v);
    const uint32_t u = static_cast<uint32_t>(v);
    buf_[3 * i] = static_cast<uint8_t>(u & 0xFF);
    buf_[3 * i + 1] = static_cast<uint8_t>((u >> 8) & 0xFF);
    buf_[3 * i + 2] = static_cast<uint8_t>((u >> 16) & 0xFF);
  }
  if (std::fwrite(buf_.data(), 1, buf_.size(), f_) != buf_.size()) {
    noteWriteFault(errno);
    return false;
  }
  frames_ += static_cast<int64_t>(frames);
  return true;
}

bool WavStreamWriter::close(int64_t keepFrames) {
  if (!f_) return false;
  if (keepFrames >= 0 && keepFrames < frames_) frames_ = keepFrames;
  const uint32_t dataBytes = static_cast<uint32_t>(frames_ * channels_ * 3);
  std::vector<uint8_t> b;
  put32(b, 36 + dataBytes);
  errno = 0;
  bool ok = std::fseek(f_, 4, SEEK_SET) == 0 && std::fwrite(b.data(), 1, 4, f_) == 4;
  b.clear();
  put32(b, dataBytes);
  ok = ok && std::fseek(f_, 40, SEEK_SET) == 0 && std::fwrite(b.data(), 1, 4, f_) == 4;
  ok = std::fclose(f_) == 0 && ok;
  if (!ok) noteWriteFault(errno);
  f_ = nullptr;
  // Cut what is past the kept frames (the trailing silence of a take).
  std::error_code ec;
  const uintmax_t size = 44 + static_cast<uintmax_t>(dataBytes);
  if (std::filesystem::file_size(path_, ec) > size && !ec) std::filesystem::resize_file(path_, size, ec);
  return ok && !ec;
}

}  // namespace og
