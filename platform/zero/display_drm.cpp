// DRM display: a dumb buffer on the SPI panel's DRM device, shown with
// SETCRTC; DIRTYFB sends the changed rectangle. Plain ioctls on the kernel's
// headers (no libdrm).
//
// The program is the DRM master of the panel's device while it runs (nobody
// else is: the desktop drives the HDMI card, M5's apps use /dev/fb0). When it
// ends the kernel shows its fbdev emulation again.
#include "display.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <vector>

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace og::zero {

namespace {

int xioctl(int fd, unsigned long req, void* arg) {
  int r;
  do {
    r = ::ioctl(fd, req, arg);
  } while (r == -1 && (errno == EINTR || errno == EAGAIN));
  return r;
}

class DrmDisplay : public platform::Display {
 public:
  ~DrmDisplay() override { close(); }

  bool open(const std::string& path, int w, int h, std::string* error) {
    std::vector<std::string> paths;
    if (!path.empty()) {
      paths.push_back(path);
    } else {
      paths = {"/dev/dri/cardputer-zero-internal", "/dev/dri/card0", "/dev/dri/card1", "/dev/dri/card2"};
    }
    std::string why = "no DRM device";
    for (const std::string& p : paths) {
      std::string e;
      if (openCard(p, w, h, &e)) {
        path_ = p;
        label_ = "DRM (" + p + ", " + (bpp_ == 16 ? "RGB565" : "XRGB8888") + ")";
        return true;
      }
      close();
      why = p + ": " + e;
      if (!path.empty()) break;
    }
    if (error) *error = why;
    return false;
  }

  const char* name() const override { return label_.c_str(); }
  bool synchronous() const override { return true; }

  bool present(const uint32_t* px, const platform::ScreenRect& r) override {
    if (r.empty()) return true;
    if (bpp_ == 16) {
      platform::toRgb565(px, w_, r, static_cast<uint8_t*>(map_), static_cast<int>(pitch_));
    } else {
      for (int y = r.y0; y < r.y1; ++y)
        std::memcpy(static_cast<uint8_t*>(map_) + static_cast<size_t>(y) * pitch_ + static_cast<size_t>(r.x0) * 4,
                    px + static_cast<size_t>(y) * w_ + r.x0, static_cast<size_t>(r.x1 - r.x0) * 4);
    }
    drm_clip_rect clip{};
    clip.x1 = static_cast<unsigned short>(r.x0);
    clip.y1 = static_cast<unsigned short>(r.y0);
    clip.x2 = static_cast<unsigned short>(r.x1);
    clip.y2 = static_cast<unsigned short>(r.y1);
    drm_mode_fb_dirty_cmd dirty{};
    dirty.fb_id = fb_;
    dirty.num_clips = 1;
    dirty.clips_ptr = reinterpret_cast<uintptr_t>(&clip);
    if (xioctl(fd_, DRM_IOCTL_MODE_DIRTYFB, &dirty) != 0) {
      if (!warned_) std::fprintf(stderr, "og_zero: DRM DIRTYFB: %s\n", std::strerror(errno));
      warned_ = true;
      return false;
    }
    return true;
  }

 private:
  bool openCard(const std::string& p, int w, int h, std::string* e) {
    auto fail = [&](const char* what) {
      *e = std::string(what) + ": " + std::strerror(errno);
      return false;
    };
    fd_ = ::open(p.c_str(), O_RDWR | O_CLOEXEC);
    if (fd_ < 0) return fail("open");
    xioctl(fd_, DRM_IOCTL_SET_MASTER, nullptr);  // already master when nobody else is; an error shows at SETCRTC

    drm_mode_card_res res{};
    if (xioctl(fd_, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0) return fail("resources");
    std::vector<uint32_t> conns(res.count_connectors), crtcs(res.count_crtcs);
    const uint32_t nConn = res.count_connectors, nCrtc = res.count_crtcs;
    res = drm_mode_card_res{};
    res.count_connectors = nConn;
    res.connector_id_ptr = reinterpret_cast<uintptr_t>(conns.data());
    res.count_crtcs = nCrtc;
    res.crtc_id_ptr = reinterpret_cast<uintptr_t>(crtcs.data());
    if (xioctl(fd_, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0) return fail("resources");
    if (nCrtc == 0) {
      *e = "no CRTC";
      return false;
    }

    // A connected output with a w x h mode.
    drm_mode_modeinfo mode{};
    uint32_t connId = 0, encId = 0;
    for (uint32_t id : conns) {
      drm_mode_get_connector c{};
      c.connector_id = id;
      if (xioctl(fd_, DRM_IOCTL_MODE_GETCONNECTOR, &c) != 0) continue;  // probes; counts only
      if (c.connection != 1 || c.count_modes == 0) continue;
      std::vector<drm_mode_modeinfo> modes(c.count_modes);
      std::vector<uint32_t> encs(c.count_encoders);
      drm_mode_get_connector c2{};
      c2.connector_id = id;
      c2.count_modes = c.count_modes;
      c2.modes_ptr = reinterpret_cast<uintptr_t>(modes.data());
      c2.count_encoders = c.count_encoders;
      c2.encoders_ptr = reinterpret_cast<uintptr_t>(encs.data());
      if (xioctl(fd_, DRM_IOCTL_MODE_GETCONNECTOR, &c2) != 0) continue;
      for (const drm_mode_modeinfo& m : modes) {
        if (m.hdisplay == w && m.vdisplay == h) {
          mode = m;
          connId = id;
          encId = c2.encoder_id ? c2.encoder_id : (encs.empty() ? 0 : encs[0]);
          break;
        }
      }
      if (connId) break;
    }
    if (!connId) {
      *e = "no connected " + std::to_string(w) + " x " + std::to_string(h) + " output";
      return false;
    }
    crtc_ = crtcs[0];
    if (encId) {
      drm_mode_get_encoder enc{};
      enc.encoder_id = encId;
      if (xioctl(fd_, DRM_IOCTL_MODE_GETENCODER, &enc) == 0) {
        if (enc.crtc_id) {
          crtc_ = enc.crtc_id;
        } else {
          for (uint32_t i = 0; i < nCrtc; ++i)
            if (enc.possible_crtcs & (1u << i)) {
              crtc_ = crtcs[i];
              break;
            }
        }
      }
    }
    conn_ = connId;
    w_ = w;
    h_ = h;

    // RGB565 (the panel's own format) first, else XRGB8888 (converted by the driver).
    if (!makeBuffer(16, DRM_FORMAT_RGB565) && !makeBuffer(32, DRM_FORMAT_XRGB8888)) return fail("framebuffer");

    drm_mode_crtc crtc{};
    crtc.crtc_id = crtc_;
    crtc.fb_id = fb_;
    crtc.set_connectors_ptr = reinterpret_cast<uintptr_t>(&conn_);
    crtc.count_connectors = 1;
    crtc.mode = mode;
    crtc.mode_valid = 1;
    if (xioctl(fd_, DRM_IOCTL_MODE_SETCRTC, &crtc) != 0) return fail("SETCRTC (is another program the DRM master?)");
    return true;
  }

  bool makeBuffer(int bpp, uint32_t format) {
    drm_mode_create_dumb cd{};
    cd.width = static_cast<uint32_t>(w_);
    cd.height = static_cast<uint32_t>(h_);
    cd.bpp = static_cast<uint32_t>(bpp);
    if (xioctl(fd_, DRM_IOCTL_MODE_CREATE_DUMB, &cd) != 0) return false;
    drm_mode_fb_cmd2 fb{};
    fb.width = cd.width;
    fb.height = cd.height;
    fb.pixel_format = format;
    fb.handles[0] = cd.handle;
    fb.pitches[0] = cd.pitch;
    drm_mode_map_dumb md{};
    md.handle = cd.handle;
    void* map = MAP_FAILED;
    if (xioctl(fd_, DRM_IOCTL_MODE_ADDFB2, &fb) == 0 && xioctl(fd_, DRM_IOCTL_MODE_MAP_DUMB, &md) == 0)
      map = ::mmap(nullptr, cd.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, static_cast<off_t>(md.offset));
    if (map == MAP_FAILED) {
      const int err = errno;
      if (fb.fb_id) xioctl(fd_, DRM_IOCTL_MODE_RMFB, &fb.fb_id);
      drm_mode_destroy_dumb dd{};
      dd.handle = cd.handle;
      xioctl(fd_, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
      errno = err;
      return false;
    }
    std::memset(map, 0, cd.size);
    handle_ = cd.handle;
    pitch_ = cd.pitch;
    size_ = cd.size;
    fb_ = fb.fb_id;
    map_ = map;
    bpp_ = bpp;
    return true;
  }

  void close() {
    if (map_ != MAP_FAILED) ::munmap(map_, size_);
    map_ = MAP_FAILED;
    if (fd_ >= 0) {
      if (fb_) xioctl(fd_, DRM_IOCTL_MODE_RMFB, &fb_);
      if (handle_) {
        drm_mode_destroy_dumb dd{};
        dd.handle = handle_;
        xioctl(fd_, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
      }
      ::close(fd_);  // the last close: the kernel puts its fbdev picture back
    }
    fd_ = -1;
    fb_ = 0;
    handle_ = 0;
  }

  int fd_ = -1;
  uint32_t crtc_ = 0, conn_ = 0, fb_ = 0, handle_ = 0, pitch_ = 0;
  uint64_t size_ = 0;
  void* map_ = MAP_FAILED;
  int w_ = 0, h_ = 0, bpp_ = 16;
  bool warned_ = false;
  std::string path_, label_;
};

}  // namespace

std::unique_ptr<platform::Display> openDrmDisplay(const std::string& path, int w, int h, std::string* error) {
  auto d = std::make_unique<DrmDisplay>();
  if (!d->open(path, w, h, error)) return nullptr;
  return d;
}

}  // namespace og::zero
