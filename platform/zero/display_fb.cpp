// fbdev display: /dev/fb0, mapped; the changed rows are written as RGB565.
#include "display.h"

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace og::zero {

namespace {

class FbDisplay : public platform::Display {
 public:
  ~FbDisplay() override {
    if (map_ != MAP_FAILED) ::munmap(map_, len_);
    if (fd_ >= 0) ::close(fd_);
  }
  bool open(const std::string& path, int w, int h, std::string* error) {
    const std::string p = path.empty() ? "/dev/fb0" : path;
    auto fail = [&](const std::string& what) {
      if (error) *error = p + ": " + what;
      return false;
    };
    fd_ = ::open(p.c_str(), O_RDWR | O_CLOEXEC);
    if (fd_ < 0) return fail(std::strerror(errno));
    fb_var_screeninfo var{};
    fb_fix_screeninfo fix{};
    if (::ioctl(fd_, FBIOGET_VSCREENINFO, &var) != 0 || ::ioctl(fd_, FBIOGET_FSCREENINFO, &fix) != 0)
      return fail(std::string("screen info: ") + std::strerror(errno));
    if (static_cast<int>(var.xres) != w || static_cast<int>(var.yres) != h)
      return fail("not " + std::to_string(w) + " x " + std::to_string(h) + " (" + std::to_string(var.xres) + " x " +
                  std::to_string(var.yres) + ")");
    if (var.bits_per_pixel != 16 || var.red.offset != 11 || var.green.offset != 5 || var.blue.offset != 0)
      return fail("not RGB565 (" + std::to_string(var.bits_per_pixel) + " bits per pixel)");
    w_ = w;
    stride_ = static_cast<int>(fix.line_length);
    len_ = static_cast<size_t>(stride_) * static_cast<size_t>(h);
    map_ = ::mmap(nullptr, len_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (map_ == MAP_FAILED) return fail(std::string("mmap: ") + std::strerror(errno));
    return true;
  }
  const char* name() const override { return "fbdev (/dev/fb0)"; }
  bool synchronous() const override { return false; }
  bool present(const uint32_t* px, const platform::ScreenRect& r) override {
    if (r.empty()) return true;
    platform::toRgb565(px, w_, r, static_cast<uint8_t*>(map_), stride_);
    return true;
  }

 private:
  int fd_ = -1;
  void* map_ = MAP_FAILED;
  size_t len_ = 0;
  int w_ = 0, stride_ = 0;
};

}  // namespace

std::unique_ptr<platform::Display> openFbDisplay(const std::string& path, int w, int h, std::string* error) {
  auto d = std::make_unique<FbDisplay>();
  if (!d->open(path, w, h, error)) return nullptr;
  return d;
}

}  // namespace og::zero
