#include "camera.h"

#include "disk_writer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <system_error>

#include "core/resources.h"
#include "resource_loader.h"

namespace og::ui {

CameraStats analyseFrame(const CameraFrame& f, const CameraFrame* prev) {
  CameraStats st;
  if (f.empty() || f.rgb.size() < static_cast<size_t>(f.width) * f.height * 3) return st;
  // Every second pixel each way is plenty for a mean (160 x 120: 4800 pixels).
  double sl = 0.0, hx = 0.0, hy = 0.0, sat = 0.0, motion = 0.0;
  int n = 0, nm = 0;
  const bool withPrev = prev && prev->width == f.width && prev->height == f.height && prev->rgb.size() == f.rgb.size();
  for (int y = 0; y < f.height; y += 2)
    for (int x = 0; x < f.width; x += 2) {
      const size_t i = (static_cast<size_t>(y) * f.width + x) * 3;
      const float r = f.rgb[i] / 255.0f, g = f.rgb[i + 1] / 255.0f, b = f.rgb[i + 2] / 255.0f;
      const float l = 0.299f * r + 0.587f * g + 0.114f * b;
      sl += l;
      // The hue as a direction, weighted by the colour's strength (the mean
      // of red 0.0 and red 0.99 is red, not cyan): the chroma plane's vector,
      // red at 0, green at 1/3, blue at 2/3 of the circle. No trigonometry
      // per pixel (v0.98.10.1: the finder analyses 25 frames a second).
      const float cx = r - 0.5f * (g + b), cy = 0.8660254f * (g - b);
      hx += cx;
      hy += cy;
      sat += std::max({r, g, b}) - std::min({r, g, b});
      if (withPrev) {
        const float pl = 0.299f * prev->rgb[i] / 255.0f + 0.587f * prev->rgb[i + 1] / 255.0f + 0.114f * prev->rgb[i + 2] / 255.0f;
        motion += std::fabs(l - pl);
        ++nm;
      }
      ++n;
    }
  st.brightness = static_cast<float>(sl / n);
  st.saturation = static_cast<float>(sat / n);
  const double len = std::hypot(hx, hy) / n;
  st.hueValid = len > 0.02;  // a nearly grey picture has no hue to speak of
  if (st.hueValid) {
    double h = std::atan2(hy, hx) / 6.283185307;
    if (h < 0.0) h += 1.0;
    st.hue = static_cast<float>(h);
  }
  // A mean change of 0.25 (a quarter of the brightness range) is full motion.
  if (nm > 0) st.motion = std::clamp(static_cast<float>(motion / nm) * 4.0f, 0.0f, 1.0f);
  return st;
}

void CameraSmoother::reset() {
  out_ = CameraStats{};
  hx_ = 1.0f;
  hy_ = 0.0f;
  started_ = false;
  hasHue_ = false;
  lastMs_ = 0.0;
}

CameraStats CameraSmoother::update(const CameraStats& raw, double ms) {
  constexpr float kTwoPi = 6.283185307179586f;
  if (!started_) {
    started_ = true;
    lastMs_ = ms;
    out_.brightness = std::clamp(raw.brightness, 0.0f, 1.0f);
    out_.saturation = std::clamp(raw.saturation, 0.0f, 1.0f);
    out_.motion = 0.0f;
    out_.hueValid = raw.hueValid;
    if (raw.hueValid) {
      const float a = raw.hue * kTwoPi;
      hx_ = std::cos(a);
      hy_ = std::sin(a);
      hasHue_ = true;
      out_.hue = raw.hue;
    } else {
      out_.hue = 0.0f;
    }
    return out_;
  }
  const double dt = std::clamp((ms - lastMs_) / 1000.0, 0.001, 0.2);
  lastMs_ = ms;
  const float alpha = static_cast<float>(1.0 - std::exp(-dt / kTauSec));
  out_.brightness = std::clamp(out_.brightness + alpha * (raw.brightness - out_.brightness), 0.0f, 1.0f);
  out_.saturation = std::clamp(out_.saturation + alpha * (raw.saturation - out_.saturation), 0.0f, 1.0f);
  out_.motion = std::clamp(out_.motion + alpha * (raw.motion - out_.motion), 0.0f, 1.0f);
  out_.hueValid = raw.hueValid;
  if (raw.hueValid) {
    const float a = raw.hue * kTwoPi;
    const float cx = std::cos(a), cy = std::sin(a);
    if (!hasHue_) {
      hx_ = cx;
      hy_ = cy;
      hasHue_ = true;
    } else {
      hx_ += alpha * (cx - hx_);
      hy_ += alpha * (cy - hy_);
      const float len = std::hypot(hx_, hy_);
      if (len > 1e-4f) {
        hx_ /= len;
        hy_ /= len;
      } else {
        hx_ = cx;
        hy_ = cy;
      }
    }
    float h = std::atan2(hy_, hx_) / kTwoPi;
    if (h < 0.0f) h += 1.0f;
    out_.hue = h;
  }
  return out_;
}

std::string nextCameraName(const std::string& dir) {
  namespace fs = std::filesystem;
  long highest = 0;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::string n = it->path().filename().string();
    for (char& c : n) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (n.size() < 9 || n.rfind("CAM_", 0) != 0 || n.compare(n.size() - 4, 4, ".JPG") != 0) continue;
    const std::string digits = n.substr(4, n.size() - 8);
    if (digits.empty() || digits.size() > 9 || !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
      continue;
    highest = std::max(highest, std::stol(digits));
  }
  char buf[32];
  std::snprintf(buf, sizeof buf, "CAM_%03ld.jpg", highest + 1);
  return buf;
}

// --- StillCamera -------------------------------------------------------------

void StillCamera::start() {
  ++starts;
  if (still_.empty()) {
    og::ImageData img;
    std::string err;
    if (og::loadImageFile(file_, img, err) && img.width > 0 && img.height > 0) {
      // The picture's middle at 4:3, 160 x 120 (as the device's preview).
      const int w = 160, h = 120;
      still_.width = w;
      still_.height = h;
      still_.rgb.resize(static_cast<size_t>(w) * h * 3);
      float cw = static_cast<float>(img.width), ch = cw * 3.0f / 4.0f;
      if (ch > static_cast<float>(img.height)) {
        ch = static_cast<float>(img.height);
        cw = ch * 4.0f / 3.0f;
      }
      const float x0 = (static_cast<float>(img.width) - cw) * 0.5f, y0 = (static_cast<float>(img.height) - ch) * 0.5f;
      for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
          const int sx = std::clamp(static_cast<int>(x0 + (x + 0.5f) * cw / w), 0, img.width - 1);
          const int sy = std::clamp(static_cast<int>(y0 + (y + 0.5f) * ch / h), 0, img.height - 1);
          for (int c = 0; c < 3; ++c) {
            const float v = img.channel(sx, sy, img.channels == 3 ? c : 0);
            still_.rgb[(static_cast<size_t>(y) * w + x) * 3 + c] = static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
          }
        }
    }
  }
  state_ = still_.empty() ? State::Error : State::Live;
}

bool StillCamera::frame(CameraFrame& f) {
  if (state_ != State::Live) return false;
  ++serial_;
  if (f.serial == serial_) return false;
  f.width = still_.width;
  f.height = still_.height;
  f.rgb = still_.rgb;
  f.serial = serial_;
  return true;
}

void StillCamera::shoot(const std::string& path) {
  shot_ = Shot{};
  shot_.path = path;
  pending_ = true;
  if (failShots) {
    shot_.error = "the test camera fails";
    return;
  }
  // v0.99.29 (S1): as og_camera saves its photos: a temporary file, fsync, then
  // its place.
  og::clearWriteFault();
  std::error_code ec;
  const std::string tmp = path + ".tmp";
  std::filesystem::copy_file(file_, tmp, std::filesystem::copy_options::overwrite_existing, ec);
  if (ec) {
    og::noteWriteFault(ec);
    shot_.fault = og::writeFault();
    shot_.error = ec.message();
    return;
  }
  if (!og::commitFile(tmp, path, &shot_.error)) {
    shot_.fault = og::writeFault();
    std::filesystem::remove(tmp, ec);
    if (shot_.error.empty()) shot_.error = "cannot save the photo";
    return;
  }
  shot_.ok = true;
  shot_.width = 1640;
  shot_.height = 1232;
  shot_.bytes = static_cast<long>(std::filesystem::file_size(path, ec));
}

bool StillCamera::takeShot(Shot& s) {
  if (!pending_ || holdShots) return false;
  pending_ = false;
  shot_.done = true;
  s = shot_;
  return true;
}

}  // namespace og::ui
