// og_camera: the camera of the Cardputer Zero (IMX219, libcamera) for og_zero
// (v0.98.10.1, SPEC 11, 19 #139).
//
//   og_camera --probe [--warmup] [--lean]
//       prints "camera <model>" and exits 0, or "none" and exits 1; with
//       --warmup (v0.98.10.1) it then streams 8 frames and stops, so the
//       kernel makes room for the camera's buffers (CMA) at that moment, not
//       when the finder opens
//   og_camera --shm-fd N [--preview WxH] [--avoid-cpu C] [--rotate 0|180]
//       (v0.98.10.1: the picture the sensor gives, see the orientation below;
//       --rotate 180 turns it)
//       --lean: fewer buffers (2 raw buffers instead of 4, through
//       og_camera_vc4.yaml next to og_camera; the photo's buffer in YUV420,
//       3 MB instead of 6 MB of RGB)
//       streams the preview (default 160x120, 30 fps) into the shared memory
//       og_zero passed as descriptor N (platform/common/camera_shm.h) and
//       takes commands on stdin, one per line:
//         shoot <path>   a photo (1640x1232, the whole sensor binned 2x2) as
//                        JPEG to <path> (written to <path>.tmp, brought to the
//                        disk, then renamed)
//         quit           (or the end of stdin) stops, after a photo being saved
//       and answers on stdout, one per line:
//         ready <w> <h>                       the first preview frame is there
//         shot <path> <w> <h> <bytes>         the photo is saved
//         shot-error <message>
//         error <message>                     it stops
//
// A program of its own, not part of og_zero: libcamera's C++ interface passes
// std::string / std::vector / std::shared_ptr, and og_zero links its C++
// runtime statically (one runtime per process is the safe way); the camera's
// memory (libcamera, its ~30 libraries, the buffers) exists only while the
// finder is open; a camera that hangs or crashes never stops the sound. It
// stays off the audio thread's core (--avoid-cpu) at a lower priority.
#include <libcamera/libcamera.h>

#include <poll.h>
#include <sched.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "camera_shm.h"
#include "disk_writer.h"
#include "file_util.h"

// og_camera_jpeg.cpp (stb_image_write, compiled without the project's warnings).
bool ogWriteJpeg(const char* path, int w, int h, const unsigned char* rgb, int quality);

using namespace libcamera;

namespace {

constexpr int kStillW = 1640, kStillH = 1232;
constexpr int kJpegQuality = 90;

void say(const char* fmt, const std::string& a = {}, int x = 0, int y = 0, long z = 0) {
  char line[1200];
  std::snprintf(line, sizeof line, fmt, a.c_str(), x, y, z);
  std::fputs(line, stdout);
  std::fputc('\n', stdout);
  std::fflush(stdout);
}

std::string oneLine(std::string s) {
  for (char& c : s)
    if (c == '\n' || c == '\r') c = ' ';
  return s;
}

std::string modelOf(const std::shared_ptr<Camera>& cam) {
  const auto m = cam->properties().get(properties::Model);
  return m ? oneLine(std::string(*m)) : oneLine(cam->id());
}

// The pixel layouts og_camera takes (the ISP's small output gives YUV only).
enum class Fmt { Rgb, Bgr, Yuyv, Yuv420 };

bool fmtOf(const PixelFormat& f, Fmt& out) {
  if (f == formats::BGR888) out = Fmt::Rgb;  // R, G, B bytes (DRM order)
  else if (f == formats::RGB888) out = Fmt::Bgr;
  else if (f == formats::YUYV) out = Fmt::Yuyv;
  else if (f == formats::YUV420) out = Fmt::Yuv420;
  else return false;
  return true;
}

// A mapped frame: its planes (one for RGB / YUYV, Y U V for YUV420).
struct Mapped {
  const uint8_t* plane[3] = {nullptr, nullptr, nullptr};
  size_t stride = 0;
};

inline uint8_t clamp8(int v) { return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); }
// Full-range BT.601 (sYCC, what the ISP gives for JPEG-like output), fixed point.
inline void yuvToRgb(int y, int u, int v, uint8_t* d) {
  u -= 128;
  v -= 128;
  d[0] = clamp8(y + ((91881 * v) >> 16));
  d[1] = clamp8(y - ((22554 * u + 46802 * v) >> 16));
  d[2] = clamp8(y + ((116130 * u) >> 16));
}

struct App {
  std::unique_ptr<CameraManager> cm;
  std::shared_ptr<Camera> cam;
  std::unique_ptr<CameraConfiguration> cfg;
  std::unique_ptr<FrameBufferAllocator> alloc;
  Stream* vf = nullptr;
  Stream* still = nullptr;
  Fmt vfFmt = Fmt::Rgb, stillFmt = Fmt::Rgb;
  std::vector<std::unique_ptr<Request>> requests;
  Request* stillRequest = nullptr;
  bool stillBusy = false;
  std::string stillPath;
  std::map<const FrameBuffer*, Mapped> maps;
  std::vector<std::pair<void*, size_t>> mmaps;
  og::camera::Shm* shm = nullptr;
  std::vector<uint8_t> rgb;  // the preview, packed
  bool ready = false;
  int warmFrames = -1;  // --warmup: frames left before it stops (-1: not warming up)
  int evfd = -1;
  std::mutex m;
  std::deque<Request*> done;

  void completed(Request* r) {
    if (r->status() == Request::RequestCancelled) return;
    {
      std::lock_guard<std::mutex> l(m);
      done.push_back(r);
    }
    const uint64_t one = 1;
    if (write(evfd, &one, sizeof one) < 0) {
    }
  }

  // Maps every plane; planes sharing a dmabuf share one mapping.
  bool map(FrameBuffer* b, size_t stride) {
    const auto& planes = b->planes();
    if (planes.empty() || planes.size() > 3) return false;
    Mapped mp;
    mp.stride = stride;
    std::map<int, const uint8_t*> bases;
    for (size_t i = 0; i < planes.size(); ++i) {
      const int fd = planes[i].fd.get();
      if (!bases.count(fd)) {
        size_t len = 0;
        for (const FrameBuffer::Plane& q : planes)
          if (q.fd.get() == fd) len = std::max(len, static_cast<size_t>(q.offset + q.length));
        void* base = mmap(nullptr, len, PROT_READ, MAP_SHARED, fd, 0);
        if (base == MAP_FAILED) return false;
        mmaps.emplace_back(base, len);
        bases[fd] = static_cast<const uint8_t*>(base);
      }
      mp.plane[i] = bases[fd] + planes[i].offset;
    }
    maps[b] = mp;
    return true;
  }

  // Copies a frame to packed R G B. The camera's buffers are uncached memory
  // (measured: reading the 160 x 120 preview byte by byte took 22 % of a
  // core), so every row is first copied out in one memcpy and converted
  // from the copy.
  static void pack(const Mapped& mp, int w, int h, Fmt f, uint8_t* out) {
    const size_t st = mp.stride;
    const size_t rowBytes = f == Fmt::Yuyv ? static_cast<size_t>(w) * 2 : f == Fmt::Yuv420 ? static_cast<size_t>(w) : static_cast<size_t>(w) * 3;
    static thread_local std::vector<uint8_t> row, urow, vrow;
    row.resize(rowBytes);
    urow.resize(static_cast<size_t>(w + 1) / 2);
    vrow.resize(static_cast<size_t>(w + 1) / 2);
    for (int y = 0; y < h; ++y) {
      uint8_t* d = out + static_cast<size_t>(y) * w * 3;
      std::memcpy(row.data(), mp.plane[0] + static_cast<size_t>(y) * st, rowBytes);
      const uint8_t* s = row.data();
      switch (f) {
        case Fmt::Rgb:
          std::memcpy(d, s, static_cast<size_t>(w) * 3);
          break;
        case Fmt::Bgr:
          for (int x = 0; x < w; ++x, s += 3, d += 3) {
            d[0] = s[2];
            d[1] = s[1];
            d[2] = s[0];
          }
          break;
        case Fmt::Yuyv:
          for (int x = 0; x + 1 < w; x += 2, s += 4, d += 6) {
            yuvToRgb(s[0], s[1], s[3], d);
            yuvToRgb(s[2], s[1], s[3], d + 3);
          }
          break;
        case Fmt::Yuv420: {
          // U and V: half the size each way, half the stride, after Y (or their own planes).
          const size_t cst = st / 2;
          if ((y & 1) == 0) {
            const uint8_t* u = (mp.plane[1] ? mp.plane[1] : mp.plane[0] + st * static_cast<size_t>(h)) + static_cast<size_t>(y / 2) * cst;
            const uint8_t* v = (mp.plane[2] ? mp.plane[2] : mp.plane[0] + st * static_cast<size_t>(h) + cst * static_cast<size_t>((h + 1) / 2)) +
                               static_cast<size_t>(y / 2) * cst;
            std::memcpy(urow.data(), u, urow.size());
            std::memcpy(vrow.data(), v, vrow.size());
          }
          for (int x = 0; x < w; ++x, d += 3) yuvToRgb(s[x], urow[static_cast<size_t>(x / 2)], vrow[static_cast<size_t>(x / 2)], d);
          break;
        }
      }
    }
  }

  void handle(Request* r) {
    if (r == stillRequest) {
      const FrameBuffer* b = r->findBuffer(still);
      const StreamConfiguration& sc = still->configuration();
      const int w = static_cast<int>(sc.size.width), h = static_cast<int>(sc.size.height);
      if (!b || r->status() != Request::RequestComplete || !maps.count(b)) {
        say("shot-error - %s", "the camera did not deliver the photo");
      } else {
        std::vector<uint8_t> pix(static_cast<size_t>(w) * h * 3);
        pack(maps[b], w, h, stillFmt, pix.data());
        const std::string tmp = stillPath + ".tmp";
        og::clearWriteFault();
        errno = 0;
        const auto why = [] {  // the reason first (camera_process.cpp)
          const std::string n = og::writeFaultName(og::writeFault());
          return (n.empty() ? std::string("-") : n) + " ";
        };
        if (!ogWriteJpeg(tmp.c_str(), w, h, pix.data(), kJpegQuality)) {
          og::noteWriteFault(errno);
          std::remove(tmp.c_str());
          say("shot-error %s", why() + "cannot write " + stillPath);
        } else if (std::string err; !og::commitFile(tmp, stillPath, &err)) {
          // v0.99.29: fsync, then its place, then the folder's fsync (as every file)
          std::remove(tmp.c_str());
          say("shot-error %s", why() + oneLine(err));
        } else {
          FILE* f = std::fopen(stillPath.c_str(), "rb");
          long bytes = 0;
          if (f) {
            std::fseek(f, 0, SEEK_END);
            bytes = std::ftell(f);
            std::fclose(f);
          }
          say("shot %s %d %d %ld", stillPath, w, h, bytes);
        }
      }
      stillBusy = false;
      r->reuse(Request::ReuseBuffers);
      return;
    }
    const FrameBuffer* b = r->findBuffer(vf);
    if (b && r->status() == Request::RequestComplete && maps.count(b)) {
      const StreamConfiguration& sc = vf->configuration();
      const int w = static_cast<int>(sc.size.width), h = static_cast<int>(sc.size.height);
      pack(maps[b], w, h, vfFmt, rgb.data());
      og::camera::writeFrame(*shm, rgb.data(), static_cast<uint32_t>(w), static_cast<uint32_t>(h));
      if (!ready) {
        ready = true;
        if (warmFrames < 0) say("ready %s%d %d", "", w, h);
      }
      if (warmFrames > 0) --warmFrames;
    }
    r->reuse(Request::ReuseBuffers);
    if (warmFrames != 0) cam->queueRequest(r);
  }

  void shoot(const std::string& path) {
    if (stillBusy) {
      say("shot-error %s", "a photo is being saved");
      return;
    }
    stillPath = path;
    stillBusy = true;
    if (cam->queueRequest(stillRequest) < 0) {
      stillBusy = false;
      say("shot-error %s", "the camera did not take the request");
    }
  }
};

void avoidCpu(int cpu) {
  const long n = sysconf(_SC_NPROCESSORS_ONLN);
  if (cpu < 0 || n < 2) return;
  cpu_set_t set;
  CPU_ZERO(&set);
  for (int i = 0; i < n; ++i)
    if (i != cpu) CPU_SET(i, &set);
  sched_setaffinity(0, sizeof set, &set);  // inherited by libcamera's threads
}

}  // namespace

int main(int argc, char** argv) {
  bool probe = false, warmup = false, lean = false;
  int shmFd = -1, avoid = -1, rotate = 0;  // --rotate: on top of the mounting rotation
  int pw = og::camera::kPreviewWidth, ph = og::camera::kPreviewHeight;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
    if (a == "--probe") probe = true;
    else if (a == "--warmup") warmup = true;
    else if (a == "--lean") lean = true;
    else if (a == "--shm-fd") shmFd = std::atoi(next().c_str());
    else if (a == "--avoid-cpu") avoid = std::atoi(next().c_str());
    else if (a == "--rotate") rotate = std::atoi(next().c_str());
    else if (a == "--preview") std::sscanf(next().c_str(), "%dx%d", &pw, &ph);
    else {
      std::fprintf(stderr, "usage: og_camera --probe [--warmup] [--lean] | --shm-fd N [--preview WxH] [--avoid-cpu C] [--rotate 0|180] [--lean]\n");
      return 2;
    }
  }
  setenv("LIBCAMERA_LOG_LEVELS", "*:ERROR", 0);  // libcamera's INFO lines would fill og_zero's log
  if (lean) {  // the Pi pipeline's settings for this program only (no system file changes)
    char exe[4096];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
      exe[n] = '\0';
      std::string yaml(exe);
      yaml = yaml.substr(0, yaml.find_last_of('/')) + "/og_camera_vc4.yaml";
      if (access(yaml.c_str(), R_OK) == 0) setenv("LIBCAMERA_RPI_CONFIG_FILE", yaml.c_str(), 1);
    }
  }
  // v0.99.29: the end of og_zero's service signals this program too: it ends when
  // og_zero closes the pipe, after a photo being saved.
  if (!probe)
    for (int s : {SIGTERM, SIGINT, SIGHUP}) std::signal(s, SIG_IGN);
  avoidCpu(avoid);
  setpriority(PRIO_PROCESS, 0, 5);

  App app;
  app.cm = std::make_unique<CameraManager>();
  if (app.cm->start() != 0) {
    say(probe ? "none" : "error %s", "libcamera did not start");
    return 1;
  }
  if (app.cm->cameras().empty()) {
    say(probe ? "none" : "error %s", "no camera");
    app.cm->stop();
    return 1;
  }
  app.cam = app.cm->cameras()[0];
  if (probe) {
    say("camera %s", modelOf(app.cam));
    if (!warmup) {
      app.cam.reset();
      app.cm->stop();
      return 0;
    }
  }
  if (pw <= 0 || ph <= 0 || pw > og::camera::kMaxWidth || ph > og::camera::kMaxHeight) {
    say("error %s", "bad preview size");
    return 2;
  }
  void* sm = shmFd >= 0 ? mmap(nullptr, sizeof(og::camera::Shm), PROT_READ | PROT_WRITE, MAP_SHARED, shmFd, 0) : MAP_FAILED;
  std::unique_ptr<og::camera::Shm> ownShm;
  if (warmup) {  // the frames go nowhere
    ownShm = std::make_unique<og::camera::Shm>();
    ownShm->magic = og::camera::kShmMagic;
    sm = ownShm.get();
    app.warmFrames = 8;
  }
  if (sm == MAP_FAILED) {
    say("error %s", "no shared memory (--shm-fd)");
    return 2;
  }
  app.shm = static_cast<og::camera::Shm*>(sm);
  if (app.shm->magic != og::camera::kShmMagic) {
    say("error %s", "the shared memory is not og_zero's");
    return 2;
  }

  int rc = 1;
  if (app.cam->acquire() != 0) {
    say("error %s", "the camera is in use (another program?)");
    app.cam.reset();
    app.cm->stop();
    return 1;
  }
  do {
    app.cfg = app.cam->generateConfiguration({StreamRole::Viewfinder, StreamRole::StillCapture});
    if (!app.cfg || app.cfg->size() != 2) {
      say("error %s", "the camera cannot give a preview and a photo together");
      break;
    }
    StreamConfiguration& v = app.cfg->at(0);
    v.size = Size(static_cast<unsigned>(pw), static_cast<unsigned>(ph));
    v.pixelFormat = formats::BGR888;
    v.bufferCount = 4;
    StreamConfiguration& s = app.cfg->at(1);
    s.size = Size(kStillW, kStillH);
    s.pixelFormat = lean ? formats::YUV420 : formats::BGR888;
    s.bufferCount = 1;
    // The orientation. libcamera turns the picture by the mounting rotation
    // the device tree gives (properties::Rotation: 180 on the Cardputer Zero:
    // with the default Rotate0 it turns on the sensor's two flips), and on
    // this device that picture is upside down (the author's check with
    // text, v0.98.10.1; M5's camera app shows it upright). So og_camera asks
    // for that rotation back: the sensor's own picture, the flips off (read
    // back with v4l2-ctl: horizontal_flip 0, vertical_flip 0). The flips do
    // the turning (no CPU). --rotate 180 turns it once more.
    {
      const auto mount = app.cam->properties().get(properties::Rotation);
      const std::optional<Orientation> o = orientationFromRotation(mount ? *mount : 0);
      Orientation want = o ? *o : Orientation::Rotate0;
      if (rotate == 180) want = want * Transform::Rot180;
      app.cfg->orientation = want;
    }
    const Orientation asked = app.cfg->orientation;
    if (app.cfg->validate() == CameraConfiguration::Invalid) {
      say("error %s", "the camera refused the configuration");
      break;
    }
    if (app.cfg->orientation != asked) std::fprintf(stderr, "og_camera: the camera cannot turn the picture as asked (upside down?)\n");
    if (!fmtOf(v.pixelFormat, app.vfFmt)) {
      say("error %s", "the preview's pixels are not RGB or YUV (" + v.pixelFormat.toString() + ")");
      break;
    }
    if (!fmtOf(s.pixelFormat, app.stillFmt)) {
      say("error %s", "the photo's pixels are not RGB or YUV (" + s.pixelFormat.toString() + ")");
      break;
    }
    if (v.size.width > static_cast<unsigned>(og::camera::kMaxWidth) || v.size.height > static_cast<unsigned>(og::camera::kMaxHeight)) {
      say("error %s", "the preview came out too big (" + v.size.toString() + ")");
      break;
    }
    if (app.cam->configure(app.cfg.get()) != 0) {
      say("error %s", "the camera could not be configured");
      break;
    }
    app.vf = v.stream();
    app.still = s.stream();
    app.alloc = std::make_unique<FrameBufferAllocator>(app.cam);
    if (app.alloc->allocate(app.vf) <= 0 || app.alloc->allocate(app.still) <= 0) {
      say("error %s", "no memory for the camera's buffers");
      break;
    }
    bool ok = true;
    for (const std::unique_ptr<FrameBuffer>& b : app.alloc->buffers(app.vf)) {
      std::unique_ptr<Request> r = app.cam->createRequest();
      if (!r || r->addBuffer(app.vf, b.get()) != 0 || !app.map(b.get(), v.stride)) ok = false;
      app.requests.push_back(std::move(r));
    }
    {
      FrameBuffer* b = app.alloc->buffers(app.still)[0].get();
      std::unique_ptr<Request> r = app.cam->createRequest();
      if (!r || r->addBuffer(app.still, b) != 0 || !app.map(b, s.stride)) ok = false;
      app.stillRequest = r.get();
      app.requests.push_back(std::move(r));
    }
    if (!ok) {
      say("error %s", "cannot set up the camera's buffers");
      break;
    }
    app.rgb.resize(static_cast<size_t>(v.size.width) * v.size.height * 3);
    app.evfd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    app.cam->requestCompleted.connect(&app, &App::completed);
    ControlList controls(app.cam->controls());
    controls.set(controls::FrameDurationLimits, {static_cast<int64_t>(33333), static_cast<int64_t>(33333)});  // 30 fps
    if (app.cam->start(&controls) != 0) {
      say("error %s", "the camera did not start");
      break;
    }
    for (const std::unique_ptr<Request>& r : app.requests)
      if (r.get() != app.stillRequest) app.cam->queueRequest(r.get());

    // The loop: commands on stdin, finished requests from libcamera's thread.
    std::string in;
    bool quit = false;
    std::chrono::steady_clock::time_point quitAt{};
    auto askQuit = [&] {
      if (!quit) quitAt = std::chrono::steady_clock::now();
      quit = true;
    };
    for (;;) {
      if (app.warmFrames == 0) break;  // --warmup: done
      // v0.99.29: a photo asked for is saved first (unless the camera does not deliver it).
      if (quit && (!app.stillBusy || std::chrono::steady_clock::now() - quitAt > std::chrono::seconds(3))) break;
      pollfd p[2] = {{quit ? -1 : 0, POLLIN, 0}, {app.evfd, POLLIN, 0}};
      if (poll(p, 2, quit ? 50 : 1000) < 0 && errno != EINTR) break;
      if (p[1].revents & POLLIN) {
        uint64_t n = 0;
        if (read(app.evfd, &n, sizeof n) < 0) {
        }
        for (;;) {
          Request* r = nullptr;
          {
            std::lock_guard<std::mutex> l(app.m);
            if (app.done.empty()) break;
            r = app.done.front();
            app.done.pop_front();
          }
          app.handle(r);
        }
      }
      if (!warmup && !quit && (p[0].revents & (POLLIN | POLLHUP | POLLERR))) {
        char buf[512];
        const ssize_t got = read(0, buf, sizeof buf);
        if (got <= 0) {  // og_zero has gone or closed the pipe
          askQuit();
          continue;
        }
        in.append(buf, static_cast<size_t>(got));
        size_t nl;
        while ((nl = in.find('\n')) != std::string::npos) {
          const std::string line = in.substr(0, nl);
          in.erase(0, nl + 1);
          if (line == "quit") askQuit();
          else if (line.rfind("shoot ", 0) == 0) app.shoot(line.substr(6));
        }
      }
    }
    app.cam->stop();
    rc = 0;
  } while (false);

  app.cam->requestCompleted.disconnect(&app);
  app.requests.clear();
  for (auto& mm : app.mmaps) munmap(mm.first, mm.second);
  app.alloc.reset();
  app.cam->release();
  app.cam.reset();
  app.cfg.reset();
  app.cm->stop();
  if (app.evfd >= 0) close(app.evfd);
  return rc;
}
