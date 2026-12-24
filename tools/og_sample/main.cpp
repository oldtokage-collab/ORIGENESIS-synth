// og_sample: sample processing (SPEC 8.2) on a WAV file, non-destructive.
//
//   og_sample --in in.wav --out out.wav [operations, applied in order]
//     --trim <start s> <end s>   (end 0 = to the end)
//     --normalize <peak dB>
//     --fade <in ms> <out ms>
//     --reverse
//     --gain <dB>
//     --pitch <semitones>        (resample, length changes)
//     --stretch <factor> [ms]    (granular time stretch, pitch kept)
//     --crush <bits> <downsample>
//     --dc-block                 (removes DC: a one-pole high pass at 5 Hz)
//     --mono                     (average of the channels)
//   Output: --bits 16|24 (default 24). Stereo unless --mono.
// The result is written as a new WAV; the input is never changed.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "sample_edit.h"
#include "wav.h"

int main(int argc, char** argv) {
  std::string in, out;
  for (int i = 1; i + 1 < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--in") in = argv[++i];
    if (a == "--out") out = argv[++i];
  }
  if (in.empty() || out.empty() || in == out) {
    std::fprintf(stderr, "usage: og_sample --in in.wav --out out.wav [--trim s e] [--normalize dB] [--fade in out]\n"
                         "       [--reverse] [--gain dB] [--pitch st] [--stretch f [ms]] [--crush bits ds]\n"
                         "       [--mono] [--bits 16|24]\n"
                         "       (out must differ from in)\n");
    return 2;
  }
  og::WavData w;
  std::string err;
  if (!og::readWav(in, w, &err)) {
    std::fprintf(stderr, "%s: %s\n", in.c_str(), err.c_str());
    return 1;
  }
  og::AudioData a;
  a.channels = w.channels;
  a.sampleRate = w.sampleRate;
  a.samples = w.samples;
  int bits = 24;
  bool mono = false;  // without --mono a mono file is written as stereo, as before
  auto num = [&](int& i) { return i + 1 < argc ? std::atof(argv[++i]) : 0.0; };
  for (int i = 1; i < argc; ++i) {
    const std::string op = argv[i];
    if (op == "--in" || op == "--out") {
      ++i;
    } else if (op == "--bits") {
      bits = static_cast<int>(num(i));
      if (bits != 16 && bits != 24) {
        std::fprintf(stderr, "--bits: 16 or 24\n");
        return 2;
      }
    } else if (op == "--dc-block") {
      // v0.96.7: a DC blocker (one pole, about 5 Hz), forwards in time.
      const float c = static_cast<float>(1.0 - 2.0 * 3.141592653589793 * 5.0 / a.sampleRate);
      for (auto& ch : a.samples) {
        float x1 = 0.0f, y1 = 0.0f;
        for (float& v : ch) {
          const float y = v - x1 + c * y1;
          x1 = v;
          y1 = y;
          v = y;
        }
      }
    } else if (op == "--mono") {
      mono = true;
      if (a.channels > 1) {
        std::vector<float> m(a.frames(), 0.0f);
        for (const auto& ch : a.samples)
          for (size_t k = 0; k < m.size(); ++k) m[k] += ch[k] / static_cast<float>(a.channels);
        a.samples.assign(1, m);
        a.channels = 1;
      }
    } else if (op == "--trim") {
      const double s = num(i), e = num(i);
      a = og::trimSample(a, s, e);
    } else if (op == "--normalize") {
      a = og::normalizeSample(a, num(i));
    } else if (op == "--fade") {
      const double fi = num(i), fo = num(i);
      a = og::fadeSample(a, fi, fo);
    } else if (op == "--reverse") {
      a = og::reverseSample(a);
    } else if (op == "--gain") {
      a = og::gainSample(a, num(i));
    } else if (op == "--pitch") {
      a = og::pitchSample(a, num(i));
    } else if (op == "--stretch") {
      const double f = num(i);
      double ms = 60.0;
      if (i + 1 < argc && argv[i + 1][0] != '-') ms = num(i);
      a = og::stretchSample(a, f, ms);
    } else if (op == "--crush") {
      const int b = static_cast<int>(num(i)), d = static_cast<int>(num(i));
      a = og::crushSample(a, b, d);
    } else {
      std::fprintf(stderr, "unknown option %s\n", op.c_str());
      return 2;
    }
  }
  const og::WavFormat fmt = bits == 16 ? og::WavFormat::Pcm16 : og::WavFormat::Pcm24;
  const int rate = static_cast<int>(std::lround(a.sampleRate));
  const bool ok = mono ? og::writeWavMono(out, a.samples[0], rate, fmt, &err)
                       : og::writeWavStereo(out, a.samples[0], a.samples[a.channels > 1 ? 1 : 0], rate, fmt, &err);
  if (!ok) {
    std::fprintf(stderr, "%s: %s\n", out.c_str(), err.c_str());
    return 1;
  }
  std::printf("%s: %.3f s, %d ch\n", out.c_str(), a.frames() / a.sampleRate, a.channels);
  return 0;
}
