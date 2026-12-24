// og_compare (v0.93): a design mockup and a screenshot side by side in one
// PNG (left: the mockup, right: the screen at 3x) for checking a screen
// against its design (devdocs/screens/vX.Y/compare_<screen>.png).
//
//   og_compare LEFT.png RIGHT.png OUT.png
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <stb/stb_image.h>

#include "image_write.h"

// v0.98.2: `og_compare --stack OUT.png H IN.png ...`: the top H pixels of
// every input, one under the other (a sheet of header mockups).
int stack(int argc, char** argv) {
  const std::string outPath = argv[2];
  const int cropH = std::atoi(argv[3]);
  constexpr int kGap = 6;
  std::vector<std::vector<unsigned char>> rows;
  int W = 0;
  std::vector<int> ws, hs;
  for (int i = 4; i < argc; ++i) {
    int w, h, n;
    unsigned char* px = stbi_load(argv[i], &w, &h, &n, 3);
    if (!px) {
      std::fprintf(stderr, "og_compare: cannot read %s\n", argv[i]);
      return 1;
    }
    const int ch = std::min(cropH, h);
    rows.emplace_back(px, px + static_cast<size_t>(w) * ch * 3);
    ws.push_back(w);
    hs.push_back(ch);
    W = std::max(W, w);
    stbi_image_free(px);
  }
  int H = 0;
  for (int h : hs) H += h + kGap;
  std::vector<uint8_t> out(static_cast<size_t>(W) * H * 3, 0x30);
  int y0 = 0;
  for (size_t k = 0; k < rows.size(); ++k) {
    for (int y = 0; y < hs[k]; ++y)
      std::copy(rows[k].begin() + static_cast<long>(y) * ws[k] * 3, rows[k].begin() + static_cast<long>(y + 1) * ws[k] * 3,
                out.begin() + static_cast<long>((y0 + y) * W) * 3);
    y0 += hs[k] + kGap;
  }
  std::string err;
  if (!og::writePngRgb(outPath, W, H, out, &err)) {
    std::fprintf(stderr, "og_compare: %s\n", err.c_str());
    return 1;
  }
  return 0;
}

int main(int argc, char** argv) {
  if (argc >= 5 && std::string(argv[1]) == "--stack") return stack(argc, argv);
  if (argc != 4) {
    std::fprintf(stderr, "usage: og_compare LEFT.png RIGHT.png OUT.png\n");
    return 2;
  }
  int w[2], h[2], n;
  unsigned char* px[2];
  for (int i = 0; i < 2; ++i) {
    px[i] = stbi_load(argv[1 + i], &w[i], &h[i], &n, 3);
    if (!px[i]) {
      std::fprintf(stderr, "og_compare: cannot read %s\n", argv[1 + i]);
      return 1;
    }
  }
  constexpr int kGap = 12;
  const int W = w[0] + kGap + w[1], H = std::max(h[0], h[1]);
  std::vector<uint8_t> out(static_cast<size_t>(W) * H * 3, 0x30);
  for (int i = 0; i < 2; ++i) {
    const int ox = i == 0 ? 0 : w[0] + kGap;
    for (int y = 0; y < h[i]; ++y)
      std::copy(px[i] + static_cast<size_t>(y) * w[i] * 3, px[i] + static_cast<size_t>(y + 1) * w[i] * 3,
                out.begin() + (static_cast<size_t>(y) * W + ox) * 3);
    stbi_image_free(px[i]);
  }
  std::string err;
  if (!og::writePngRgb(argv[3], W, H, out, &err)) {
    std::fprintf(stderr, "og_compare: %s\n", err.c_str());
    return 1;
  }
  return 0;
}
