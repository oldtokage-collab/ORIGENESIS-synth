#include "http_server.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
using SockFd = SOCKET;
static constexpr SockFd kInvalidSock = INVALID_SOCKET;
static inline void closeSock(SockFd fd) {
  if (fd != kInvalidSock) closesocket(fd);
}
static inline void shutdownSock(SockFd fd) {
  if (fd != kInvalidSock) shutdown(fd, SD_BOTH);
}
static inline void shutdownSend(SockFd fd) {
  if (fd != kInvalidSock) shutdown(fd, SD_SEND);
}
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
using SockFd = int;
static constexpr SockFd kInvalidSock = -1;
static inline void closeSock(SockFd fd) {
  if (fd >= 0) ::close(fd);
}
static inline void shutdownSock(SockFd fd) {
  if (fd >= 0) ::shutdown(fd, SHUT_RDWR);
}
static inline void shutdownSend(SockFd fd) {
  if (fd >= 0) ::shutdown(fd, SHUT_WR);
}
#endif

namespace og::platform {
namespace {

#ifdef _WIN32
struct WsaGuard {
  WsaGuard() {
    WSADATA d{};
    WSAStartup(MAKEWORD(2, 2), &d);
  }
  ~WsaGuard() { WSACleanup(); }
};
void ensureWsa() {
  static WsaGuard guard;
  (void)guard;
}
#else
void ensureWsa() {}
#endif

std::string lowerAscii(std::string s) {
  for (char& c : s) {
    if (static_cast<unsigned char>(c) < 0x80u) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

std::string trimOws(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
  return s.substr(a, b - a);
}

int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

bool isValidUtf8Bytes(const std::string& s) {
  const size_t n = s.size();
  size_t i = 0;
  while (i < n) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80u) {
      ++i;
    } else if (c >= 0xC2u && c <= 0xDFu) {
      if (i + 1 >= n || (static_cast<unsigned char>(s[i + 1]) & 0xC0u) != 0x80u) return false;
      i += 2;
    } else if (c == 0xE0u) {
      if (i + 2 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      if (c1 < 0xA0u || c1 > 0xBFu || (c2 & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if ((c >= 0xE1u && c <= 0xECu) || (c >= 0xEEu && c <= 0xEFu)) {
      if (i + 2 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if (c == 0xEDu) {
      if (i + 2 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      if (c1 < 0x80u || c1 > 0x9Fu || (c2 & 0xC0u) != 0x80u) return false;
      i += 3;
    } else if (c == 0xF0u) {
      if (i + 3 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      const unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
      if (c1 < 0x90u || c1 > 0xBFu || (c2 & 0xC0u) != 0x80u || (c3 & 0xC0u) != 0x80u) return false;
      i += 4;
    } else if (c >= 0xF1u && c <= 0xF3u) {
      if (i + 3 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      const unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
      if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u || (c3 & 0xC0u) != 0x80u) return false;
      i += 4;
    } else if (c == 0xF4u) {
      if (i + 3 >= n) return false;
      const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
      const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
      const unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
      if (c1 < 0x80u || c1 > 0x8Fu || (c2 & 0xC0u) != 0x80u || (c3 & 0xC0u) != 0x80u) return false;
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

const char* statusReason(int code) {
  switch (code) {
    case 200: return "OK";
    case 201: return "Created";
    case 204: return "No Content";
    case 206: return "Partial Content";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 414: return "URI Too Long";
    case 416: return "Range Not Satisfiable";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    case 507: return "Insufficient Storage";
    default: return "OK";
  }
}

void setSocketTimeouts(SockFd fd, int readMs, int writeMs) {
#ifdef _WIN32
  const DWORD r = static_cast<DWORD>(std::max(100, readMs));
  const DWORD w = static_cast<DWORD>(std::max(100, writeMs));
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&r), sizeof r);
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&w), sizeof w);
#else
  timeval r{};
  r.tv_sec = std::max(100, readMs) / 1000;
  r.tv_usec = (std::max(100, readMs) % 1000) * 1000;
  timeval w{};
  w.tv_sec = std::max(100, writeMs) / 1000;
  w.tv_usec = (std::max(100, writeMs) % 1000) * 1000;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &r, sizeof r);
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &w, sizeof w);
#endif
}

bool sendAll(SockFd fd, const char* data, size_t len) {
  size_t off = 0;
  while (off < len) {
    const size_t chunk = std::min<size_t>(len - off, 32768);
#ifdef _WIN32
    const int n = send(fd, data + off, static_cast<int>(chunk), 0);
#else
    const ssize_t n = ::send(fd, data + off, chunk, MSG_NOSIGNAL);
#endif
    if (n <= 0) return false;
    off += static_cast<size_t>(n);
  }
  return true;
}

bool sendAllStr(SockFd fd, const std::string& s) {
  return sendAll(fd, s.data(), s.size());
}

// Wait until socket is readable, deadline expires, or stopFlag is set.
// Returns 1 if readable, 0 on timeout, -1 on error or stopFlag.
int waitReadableUntil(SockFd fd, std::chrono::steady_clock::time_point deadline,
                      const std::atomic<bool>& stopFlag) {
  while (!stopFlag.load(std::memory_order_acquire)) {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) return 0;
    const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    const int sliceMs = static_cast<int>(std::clamp<long long>(rem, 1, 250));
#ifdef _WIN32
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    timeval tv{sliceMs / 1000, (sliceMs % 1000) * 1000};
    const int sel = select(0, &rfds, nullptr, nullptr, &tv);
    if (sel > 0) return 1;
    if (sel < 0) return -1;
#else
    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = POLLIN;
    const int sel = ::poll(&pfd, 1, sliceMs);
    if (sel > 0) return 1;
    if (sel < 0 && errno != EINTR) return -1;
#endif
  }
  return -1;
}

bool isSocketWritable(SockFd fd, int timeoutMs = 0) {
#ifdef _WIN32
  fd_set wfds, efds;
  FD_ZERO(&wfds);
  FD_ZERO(&efds);
  FD_SET(fd, &wfds);
  FD_SET(fd, &efds);
  timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
  const int sel = select(0, nullptr, &wfds, &efds, &tv);
  return sel > 0 && FD_ISSET(fd, &wfds) && !FD_ISSET(fd, &efds);
#else
  pollfd pfd{};
  pfd.fd = fd;
  pfd.events = POLLOUT;
  const int sel = ::poll(&pfd, 1, timeoutMs);
  return sel > 0 && (pfd.revents & POLLOUT) != 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) == 0;
#endif
}

// Send an SSE frame without stalling the caller (UI thread). If the peer's
// send buffer is full or the socket is not immediately writable, returns false
// so the slow/dead SSE client can be dropped and left to auto-reconnect.
bool sendSseNonBlocking(SockFd fd, const char* data, size_t len) {
  size_t off = 0;
  while (off < len) {
    if (!isSocketWritable(fd, 0)) return false;
    const size_t chunk = std::min<size_t>(len - off, 32768);
#ifdef _WIN32
    const int n = send(fd, data + off, static_cast<int>(chunk), 0);
#else
    const ssize_t n = ::send(fd, data + off, chunk, MSG_NOSIGNAL | MSG_DONTWAIT);
#endif
    if (n <= 0) return false;
    off += static_cast<size_t>(n);
  }
  return true;
}

void sendSimpleError(SockFd fd, int status, const std::string& msg) {
  std::string body = "{\"ok\":false,\"error\":\"";
  for (char c : msg) {
    if (c == '"' || c == '\\') body.push_back('\\');
    if (static_cast<unsigned char>(c) >= 0x20u) body.push_back(c);
  }
  body += "\"}";
  char head[256];
  std::snprintf(head, sizeof head,
                "HTTP/1.1 %d %s\r\n"
                "Content-Type: application/json; charset=utf-8\r\n"
                "Content-Length: %zu\r\n"
                "X-Content-Type-Options: nosniff\r\n"
                "Connection: close\r\n\r\n",
                status, statusReason(status), body.size());
  sendAll(fd, head, std::strlen(head));
  sendAllStr(fd, body);
}

void configureWorkerThread(int avoidAudioCpu) {
#ifndef _WIN32
  // Keep web worker threads off the audio core (core 3 on Cardputer Zero) and
  // run at lowered scheduling priority (SCHED_OTHER + nice 5).
  if (avoidAudioCpu >= 0) {
    const long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    if (ncpu > 1) {
      cpu_set_t set;
      CPU_ZERO(&set);
      for (long c = 0; c < ncpu && c < CPU_SETSIZE; ++c) {
        if (c != avoidAudioCpu) CPU_SET(static_cast<int>(c), &set);
      }
      pthread_setaffinity_np(pthread_self(), sizeof set, &set);
    }
  }
  sched_param sp{};
  sp.sched_priority = 0;
  pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp);
  // Best-effort nice adjustment for this thread (on Linux, tid-scoped).
  (void)setpriority(PRIO_PROCESS, 0, 5);
#else
  (void)avoidAudioCpu;
#endif
}

#ifndef _WIN32
// Unprivileged Linux ICMP gateway keepalive (Q7, Store-compliant: no root, no
// sudo, no setcap; relies on stock ping_group_range 0..2147483647).
class LinuxWifiKeepalive {
 public:
  void open() {
    close();
    if (!readDefaultGateway(gwIp_)) return;
    fd_ = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    if (fd_ < 0) return;
    const int flags = fcntl(fd_, F_GETFL, 0);
    if (flags >= 0) fcntl(fd_, F_SETFL, flags | O_NONBLOCK);
    seq_ = 1;
  }

  void tick() {
    if (fd_ < 0) return;
    // Drain any previous replies so socket receive buffer never fills.
    uint8_t sink[128];
    while (::recv(fd_, sink, sizeof sink, MSG_DONTWAIT) > 0) {}

    // 16-byte ICMP Echo Request (type 8, code 0).
    uint8_t pkt[16]{};
    pkt[0] = 8;
    pkt[1] = 0;
    pkt[6] = static_cast<uint8_t>((seq_ >> 8) & 0xFFu);
    pkt[7] = static_cast<uint8_t>(seq_ & 0xFFu);
    ++seq_;
    pkt[8] = 'O';
    pkt[9] = 'G';
    pkt[10] = 'W';
    pkt[11] = 'E';
    pkt[12] = 'B';
    uint32_t sum = 0;
    for (size_t i = 0; i < sizeof pkt; i += 2) {
      sum += (static_cast<uint32_t>(pkt[i]) << 8) | pkt[i + 1];
    }
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    const uint16_t csum = static_cast<uint16_t>(~sum);
    pkt[2] = static_cast<uint8_t>((csum >> 8) & 0xFFu);
    pkt[3] = static_cast<uint8_t>(csum & 0xFFu);

    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = gwIp_;
    (void)::sendto(fd_, pkt, sizeof pkt, MSG_DONTWAIT, reinterpret_cast<const sockaddr*>(&dst), sizeof dst);
  }

  void close() {
    if (fd_ >= 0) {
      ::close(fd_);
      fd_ = -1;
    }
  }

 private:
  static bool readDefaultGateway(uint32_t& outAddr) {
    std::ifstream in("/proc/net/route");
    if (!in) return false;
    std::string line;
    std::getline(in, line);  // header
    while (std::getline(in, line)) {
      char iface[32]{};
      unsigned long dest = 0, gw = 0, flags = 0;
      if (std::sscanf(line.c_str(), "%31s %lx %lx %lx", iface, &dest, &gw, &flags) == 4) {
        if (dest == 0 && gw != 0 && (flags & 0x3u) == 0x3u) {  // RTF_UP | RTF_GATEWAY
          outAddr = static_cast<uint32_t>(gw);
          return true;
        }
      }
    }
    return false;
  }

  int fd_ = -1;
  uint32_t gwIp_ = 0;
  uint16_t seq_ = 1;
};
#endif

}  // namespace

bool urlDecode(const std::string& in, std::string& out, bool plusAsSpace) {
  out.clear();
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    const char c = in[i];
    if (c == '%') {
      if (i + 2 >= in.size()) return false;
      const int hi = hexDigit(in[i + 1]);
      const int lo = hexDigit(in[i + 2]);
      if (hi < 0 || lo < 0) return false;
      const unsigned char byte = static_cast<unsigned char>((hi << 4) | lo);
      if (byte == 0) return false;
      out.push_back(static_cast<char>(byte));
      i += 2;
    } else if (plusAsSpace && c == '+') {
      out.push_back(' ');
    } else {
      if (c == '\0') return false;
      out.push_back(c);
    }
  }
  if (!isValidUtf8Bytes(out)) {
    out.clear();
    return false;
  }
  return true;
}

std::string HttpRequest::header(const std::string& lowerName) const {
  auto it = headers.find(lowerName);
  return it == headers.end() ? std::string() : it->second;
}

std::string HttpRequest::cookie(const std::string& name) const {
  const std::string raw = header("cookie");
  if (raw.empty() || name.empty()) return "";
  size_t pos = 0;
  while (pos < raw.size()) {
    while (pos < raw.size() && (raw[pos] == ' ' || raw[pos] == ';')) ++pos;
    const size_t eq = raw.find('=', pos);
    const size_t semi = raw.find(';', pos);
    const size_t end = semi == std::string::npos ? raw.size() : semi;
    if (eq != std::string::npos && eq < end) {
      const std::string k = trimOws(raw.substr(pos, eq - pos));
      if (k == name) return trimOws(raw.substr(eq + 1, end - eq - 1));
    }
    if (semi == std::string::npos) break;
    pos = semi + 1;
  }
  return "";
}

std::string HttpRequest::queryParam(const std::string& name) const {
  if (query.empty() || name.empty()) return "";
  size_t pos = 0;
  while (pos < query.size()) {
    const size_t amp = query.find('&', pos);
    const size_t end = amp == std::string::npos ? query.size() : amp;
    const size_t eq = query.find('=', pos);
    std::string kRaw, vRaw;
    if (eq != std::string::npos && eq < end) {
      kRaw = query.substr(pos, eq - pos);
      vRaw = query.substr(eq + 1, end - eq - 1);
    } else {
      kRaw = query.substr(pos, end - pos);
    }
    std::string k, v;
    if (urlDecode(kRaw, k, true) && k == name) {
      if (urlDecode(vRaw, v, true)) return v;
      return "";
    }
    if (amp == std::string::npos) break;
    pos = amp + 1;
  }
  return "";
}

ParseResult parseHttpHeaderBlock(const std::string& rawHeaders, const HttpLimits& limits, HttpRequest& out,
                                 uint64_t maxBodyOverride) {
  ParseResult r;
  out.method.clear();
  out.rawTarget.clear();
  out.path.clear();
  out.query.clear();
  out.headers.clear();

  if (rawHeaders.size() > limits.maxHeaderTotalBytes) {
    r.errorStatus = 431;
    r.errorMessage = "headers too large";
    return r;
  }
  if (rawHeaders.find('\0') != std::string::npos) {
    r.errorStatus = 400;
    r.errorMessage = "NUL byte in HTTP headers";
    return r;
  }
  const size_t firstEnd = rawHeaders.find("\r\n");
  if (firstEnd == std::string::npos) {
    r.errorStatus = 400;
    r.errorMessage = "malformed request line";
    return r;
  }
  if (firstEnd > limits.maxRequestLineBytes) {
    r.errorStatus = 414;
    r.errorMessage = "request line too long";
    return r;
  }

  const std::string reqLine = rawHeaders.substr(0, firstEnd);
  const size_t sp1 = reqLine.find(' ');
  const size_t sp2 = (sp1 == std::string::npos) ? std::string::npos : reqLine.find(' ', sp1 + 1);
  if (sp1 == std::string::npos || sp2 == std::string::npos || reqLine.find(' ', sp2 + 1) != std::string::npos) {
    r.errorStatus = 400;
    r.errorMessage = "invalid HTTP request line";
    return r;
  }
  out.method = reqLine.substr(0, sp1);
  out.rawTarget = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);
  const std::string ver = reqLine.substr(sp2 + 1);
  if (out.method.empty() || out.method.size() > 16 || out.rawTarget.empty() || out.rawTarget[0] != '/') {
    r.errorStatus = 400;
    r.errorMessage = "invalid method or target";
    return r;
  }
  for (char c : out.method) {
    if (c < 'A' || c > 'Z') {
      r.errorStatus = 400;
      r.errorMessage = "invalid method characters";
      return r;
    }
  }
  if (ver != "HTTP/1.1" && ver != "HTTP/1.0") {
    r.errorStatus = 400;
    r.errorMessage = "unsupported HTTP version";
    return r;
  }

  const size_t qpos = out.rawTarget.find('?');
  const std::string rawPath = (qpos == std::string::npos) ? out.rawTarget : out.rawTarget.substr(0, qpos);
  if (qpos != std::string::npos) out.query = out.rawTarget.substr(qpos + 1);
  if (!urlDecode(rawPath, out.path, false) || out.path.empty() || out.path[0] != '/') {
    r.errorStatus = 400;
    r.errorMessage = "invalid percent-encoding or UTF-8 in URL";
    return r;
  }
  if (!out.query.empty()) {
    size_t q = 0;
    while (q <= out.query.size()) {
      const size_t amp = out.query.find('&', q);
      const size_t end = (amp == std::string::npos) ? out.query.size() : amp;
      const size_t eq = out.query.find('=', q);
      std::string decoded;
      if (eq != std::string::npos && eq < end) {
        if (!urlDecode(out.query.substr(q, eq - q), decoded, true) ||
            !urlDecode(out.query.substr(eq + 1, end - eq - 1), decoded, true)) {
          r.errorStatus = 400;
          r.errorMessage = "invalid percent-encoding or UTF-8 in query";
          return r;
        }
      } else if (end > q) {
        if (!urlDecode(out.query.substr(q, end - q), decoded, true)) {
          r.errorStatus = 400;
          r.errorMessage = "invalid percent-encoding or UTF-8 in query";
          return r;
        }
      }
      if (amp == std::string::npos) break;
      q = amp + 1;
    }
  }

  size_t pos = firstEnd + 2;
  size_t headerCount = 0;
  bool hasContentLength = false;
  uint64_t contentLen = 0;

  while (pos < rawHeaders.size()) {
    const size_t eol = rawHeaders.find("\r\n", pos);
    if (eol == std::string::npos) {
      r.errorStatus = 400;
      r.errorMessage = "unterminated header line";
      return r;
    }
    if (eol == pos) {
      r.headerEndOffset = eol + 2;
      break;
    }
    if (++headerCount > limits.maxHeaderCount) {
      r.errorStatus = 431;
      r.errorMessage = "too many headers";
      return r;
    }
    const std::string line = rawHeaders.substr(pos, eol - pos);
    const size_t colon = line.find(':');
    if (colon == std::string::npos || colon == 0) {
      r.errorStatus = 400;
      r.errorMessage = "malformed header";
      return r;
    }
    for (size_t i = 0; i < colon; ++i) {
      const unsigned char c = static_cast<unsigned char>(line[i]);
      if (c <= 0x20u || c >= 0x7Fu) {
        r.errorStatus = 400;
        r.errorMessage = "invalid header name";
        return r;
      }
    }
    const std::string key = lowerAscii(line.substr(0, colon));
    const std::string val = trimOws(line.substr(colon + 1));

    if (key == "content-length") {
      if (val.empty() || val.size() > 16) {
        r.errorStatus = 400;
        r.errorMessage = "invalid Content-Length";
        return r;
      }
      uint64_t parsed = 0;
      for (char c : val) {
        if (c < '0' || c > '9') {
          r.errorStatus = 400;
          r.errorMessage = "non-numeric Content-Length";
          return r;
        }
        parsed = parsed * 10ULL + static_cast<uint64_t>(c - '0');
      }
      if (hasContentLength && parsed != contentLen) {
        r.errorStatus = 400;
        r.errorMessage = "conflicting Content-Length";
        return r;
      }
      hasContentLength = true;
      contentLen = parsed;
    } else if (key == "transfer-encoding") {
      r.errorStatus = 501;
      r.errorMessage = "Transfer-Encoding is not supported";
      return r;
    }

    auto existing = out.headers.find(key);
    if (existing == out.headers.end()) {
      out.headers.emplace(key, val);
    } else if (key == "cookie") {
      existing->second += "; " + val;
    } else {
      existing->second += ", " + val;
    }
    pos = eol + 2;
  }

  if (r.headerEndOffset == 0) {
    r.errorStatus = 400;
    r.errorMessage = "incomplete HTTP headers";
    return r;
  }
  const uint64_t bodyCap = maxBodyOverride > 0 ? maxBodyOverride : static_cast<uint64_t>(limits.maxBodyBytes);
  r.declaredLength = contentLen;
  if (contentLen > bodyCap) {
    r.errorStatus = 413;
    r.errorMessage = "request body too large";
    return r;
  }
  r.contentLength = contentLen;
  return r;
}

namespace {

// Parses a single HTTP "Range: bytes=start-end" header against `fileSize`.
// Returns: 0 = no Range header, 1 = valid single range [start, end], -1 = unsatisfiable/invalid.
int parseByteRange(const std::string& rangeHdr, uint64_t fileSize, uint64_t& outStart, uint64_t& outEnd) {
  if (rangeHdr.empty()) return 0;
  std::string s = trimOws(rangeHdr);
  if (s.size() < 6 || lowerAscii(s.substr(0, 6)) != "bytes=") return 0;
  std::string spec = trimOws(s.substr(6));
  if (spec.empty() || spec.find(',') != std::string::npos) return 0;  // multi-range -> fall back to full 200
  const size_t dash = spec.find('-');
  if (dash == std::string::npos) return -1;
  const std::string a = trimOws(spec.substr(0, dash));
  const std::string b = trimOws(spec.substr(dash + 1));
  if (fileSize == 0) return -1;

  auto parseU64 = [](const std::string& str, uint64_t& val) -> bool {
    if (str.empty()) return false;
    uint64_t v = 0;
    for (char c : str) {
      if (c < '0' || c > '9') return false;
      if (v > (UINT64_MAX - 9ULL) / 10ULL) return false;
      v = v * 10ULL + static_cast<uint64_t>(c - '0');
    }
    val = v;
    return true;
  };

  if (a.empty()) {
    // Suffix byte range: "-N" (last N bytes).
    uint64_t suffix = 0;
    if (!parseU64(b, suffix) || suffix == 0) return -1;
    outEnd = fileSize - 1;
    outStart = (suffix >= fileSize) ? 0 : (fileSize - suffix);
    return 1;
  }
  uint64_t start = 0;
  if (!parseU64(a, start) || start >= fileSize) return -1;
  uint64_t end = fileSize - 1;
  if (!b.empty()) {
    if (!parseU64(b, end) || end < start) return -1;
    if (end >= fileSize) end = fileSize - 1;
  }
  outStart = start;
  outEnd = end;
  return 1;
}

class SocketBodyReader final : public HttpBodyReader {
 public:
  SocketBodyReader(SockFd fd, const char* preData, size_t preLen, uint64_t contentLength, bool expectContinue,
                   const std::atomic<bool>& stopFlag, int streamTimeoutMs, int writeTimeoutMs)
      : fd_(fd),
        preData_(preData),
        preLen_(preLen),
        remaining_(contentLength),
        expectContinue_(expectContinue),
        stopFlag_(stopFlag),
        streamTimeoutMs_(streamTimeoutMs),
        writeTimeoutMs_(writeTimeoutMs) {}

  bool sendContinueIfExpected() override {
    if (!timeoutUpgraded_) {
      timeoutUpgraded_ = true;
      setSocketTimeouts(fd_, streamTimeoutMs_, writeTimeoutMs_);
    }
    if (!expectContinue_ || continueSent_) return true;
    continueSent_ = true;
    return sendAll(fd_, "HTTP/1.1 100 Continue\r\n\r\n", 25);
  }

  int64_t read(char* dst, size_t maxBytes) override {
    if (remaining_ == 0) return 0;
    if (!sendContinueIfExpected()) return -1;
    if (maxBytes == 0) return 0;
    if (prePos_ < preLen_) {
      const size_t avail = std::min<size_t>(
          maxBytes, static_cast<size_t>(std::min<uint64_t>(preLen_ - prePos_, remaining_)));
      std::memcpy(dst, preData_ + prePos_, avail);
      prePos_ += avail;
      remaining_ -= avail;
      return static_cast<int64_t>(avail);
    }
    if (stopFlag_.load(std::memory_order_acquire)) return -1;
    const auto chunkDeadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(100, streamTimeoutMs_));
    const int wr = waitReadableUntil(fd_, chunkDeadline, stopFlag_);
    if (wr == 0) {
      timedOut_ = true;
      return -1;
    }
    if (wr < 0) return -1;
    const size_t want = static_cast<size_t>(std::min<uint64_t>(maxBytes, remaining_));
    const int n = static_cast<int>(recv(fd_, dst, static_cast<int>(want), 0));
    if (n < 0) {
#ifdef _WIN32
      if (WSAGetLastError() == WSAETIMEDOUT) timedOut_ = true;
#else
      if (errno == EAGAIN || errno == EWOULDBLOCK) timedOut_ = true;
#endif
      return -1;
    }
    if (n == 0) return -1;  // premature EOF before Content-Length satisfied
    remaining_ -= static_cast<uint64_t>(n);
    return static_cast<int64_t>(n);
  }

  uint64_t remaining() const override { return remaining_; }
  bool timedOut() const override { return timedOut_; }
  // v0.99.9.2: the body bytes the client has yet to send (not counting those
  // that came with the headers and were never taken).
  uint64_t unreadOnSocket() const {
    const uint64_t pre = static_cast<uint64_t>(preLen_ - prePos_);
    return remaining_ > pre ? remaining_ - pre : 0;
  }

 private:
  SockFd fd_;
  const char* preData_;
  size_t preLen_;
  size_t prePos_ = 0;
  uint64_t remaining_;
  bool expectContinue_ = false;
  bool continueSent_ = false;
  bool timeoutUpgraded_ = false;
  bool timedOut_ = false;
  const std::atomic<bool>& stopFlag_;
  int streamTimeoutMs_;
  int writeTimeoutMs_;
};

}  // namespace

// --- HttpServer::Impl -------------------------------------------------------

struct HttpServer::Impl {
  HttpLimits limits;
  Handler handler;
  StreamHandler streamHandler;
  SockFd listenFd = kInvalidSock;
  std::atomic<bool> stopFlag{false};

  std::thread acceptThread;
  std::mutex connMu;
  std::vector<SockFd> activeSockets;

  struct SseClient {
    SockFd fd = kInvalidSock;
    std::mutex sendMu;
    std::atomic<bool> dead{false};
  };
  std::mutex sseMu;
  std::vector<std::shared_ptr<SseClient>> sseClients;

  std::mutex liveMu;
  std::condition_variable liveCv;
  int liveThreads = 0;

  std::atomic<int>* activeWorkersPtr = nullptr;

  // v0.99.9.2 (lingerClose): a body of unknown size, or one refused before
  // the client was known (401 / 403), is read at most kLingerUnknownBytes; one
  // refused for its headers or over the API's 1 MiB at most kLingerRefusedBytes
  // (the page checks a file's size before it sends it). Only an upload the
  // handler refused after the checks (409, 413, 507 ...) is read in full. The
  // wait for more data and the whole drain are bounded too.
  static constexpr uint64_t kLingerUnknownBytes = 1024 * 1024;
  static constexpr uint64_t kLingerRefusedBytes = 4 * 1024 * 1024;
  static constexpr int kLingerIdleMs = 2000;
  static constexpr int kLingerTotalMs = 60000;

  void trackSocket(SockFd fd) {
    std::lock_guard<std::mutex> lk(connMu);
    activeSockets.push_back(fd);
  }

  void untrackSocket(SockFd fd) {
    std::lock_guard<std::mutex> lk(connMu);
    activeSockets.erase(std::remove(activeSockets.begin(), activeSockets.end(), fd), activeSockets.end());
  }

  void shutdownAllSockets() {
    std::vector<SockFd> copy;
    {
      std::lock_guard<std::mutex> lk(connMu);
      copy = activeSockets;
    }
    for (SockFd fd : copy) shutdownSock(fd);
  }

  bool addSseClient(const std::shared_ptr<SseClient>& c) {
    std::lock_guard<std::mutex> lk(sseMu);
    if (static_cast<int>(sseClients.size()) >= limits.maxSseClients) return false;
    sseClients.push_back(c);
    return true;
  }

  void removeSseClient(const std::shared_ptr<SseClient>& c) {
    std::lock_guard<std::mutex> lk(sseMu);
    sseClients.erase(std::remove(sseClients.begin(), sseClients.end(), c), sseClients.end());
  }

  void handleConnection(SockFd fd, std::string remoteIp) {
    configureWorkerThread(limits.avoidAudioCpu);
    trackSocket(fd);
    setSocketTimeouts(fd, limits.readTimeoutMs, limits.writeTimeoutMs);

    bool handedToSse = false;
    // v0.99.9.2: request body bytes the client is still sending when the reply
    // has gone (an early error: 409 exists, 413, 401 ... before the body was
    // read). Closing with them unread makes TCP reset the connection, and the
    // client may lose the reply; they are read and dropped first (lingerClose).
    uint64_t lingerBytes = 0;
    {
      std::string buf;
      buf.reserve(2048);
      size_t headerEnd = std::string::npos;
      bool timedOut = false;
      bool tooLarge = false;

      char tmp[2048];
      const auto hdrDeadline =
          std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(100, limits.headerDeadlineMs));
      while (!stopFlag.load(std::memory_order_acquire)) {
        const size_t pos = buf.find("\r\n\r\n");
        if (pos != std::string::npos) {
          headerEnd = pos + 4;
          break;
        }
        if (buf.size() > limits.maxHeaderTotalBytes) {
          tooLarge = true;
          break;
        }
        const auto stepDeadline = std::min(
            hdrDeadline, std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(100, limits.readTimeoutMs)));
        const int wr = waitReadableUntil(fd, stepDeadline, stopFlag);
        if (wr == 0) {
          timedOut = true;
          break;
        }
        if (wr < 0) break;
        const int n = static_cast<int>(recv(fd, tmp, sizeof tmp, 0));
        if (n < 0) {
#ifdef _WIN32
          const int e = WSAGetLastError();
          if (e == WSAETIMEDOUT) timedOut = true;
#else
          if (errno == EAGAIN || errno == EWOULDBLOCK) timedOut = true;
#endif
          break;
        }
        if (n == 0) break;
        buf.append(tmp, static_cast<size_t>(n));
        if (buf.size() > limits.maxHeaderTotalBytes + 4) {
          tooLarge = true;
          break;
        }
      }

      if (tooLarge) {
        sendSimpleError(fd, 431, "headers too large");
        lingerBytes = kLingerUnknownBytes;
      } else if (timedOut) {
        sendSimpleError(fd, 408, "request timeout");
      } else if (headerEnd != std::string::npos && !stopFlag.load(std::memory_order_acquire)) {
        HttpRequest req;
        req.remoteIp = std::move(remoteIp);
        const std::string headerPart = buf.substr(0, headerEnd);
        const uint64_t parseCap = streamHandler ? std::max<uint64_t>(limits.maxBodyBytes, limits.maxStreamBodyBytes) : 0;
        const ParseResult pr = parseHttpHeaderBlock(headerPart, limits, req, parseCap);
        const uint64_t withHeaders = buf.size() > headerEnd ? static_cast<uint64_t>(buf.size() - headerEnd) : 0;
        if (pr.errorStatus != 0) {
          sendSimpleError(fd, pr.errorStatus, pr.errorMessage);
          lingerBytes = pr.declaredLength > withHeaders ? pr.declaredLength - withHeaders : 0;
          lingerBytes = std::min(lingerBytes, kLingerRefusedBytes);
          if (pr.declaredLength == 0) lingerBytes = kLingerUnknownBytes;  // a body we cannot size
        } else {
          HttpResponse resp;
          bool handled = false;
          if (streamHandler) {
            const bool expectCont = lowerAscii(req.header("expect")).find("100-continue") != std::string::npos;
            const char* prePtr = buf.size() > headerEnd ? (buf.data() + headerEnd) : nullptr;
            const size_t preLen = buf.size() > headerEnd ? (buf.size() - headerEnd) : 0;
            SocketBodyReader reader(fd, prePtr, preLen, pr.contentLength, expectCont, stopFlag,
                                    limits.streamReadTimeoutMs, limits.writeTimeoutMs);
            try {
              handled = streamHandler(req, pr.contentLength, reader, resp);
            } catch (const std::exception&) {
              handled = true;
              resp = HttpResponse{};
              resp.status = 500;
              resp.body = "{\"ok\":false,\"error\":\"internal server error\"}";
            } catch (...) {
              handled = true;
              resp = HttpResponse{};
              resp.status = 500;
              resp.body = "{\"ok\":false,\"error\":\"internal server error\"}";
            }
            if (handled && !reader.timedOut()) {
              lingerBytes = reader.unreadOnSocket();
              if (resp.status == 401 || resp.status == 403) lingerBytes = std::min(lingerBytes, kLingerUnknownBytes);
            }
          }

          bool readyToSend = handled;
          if (!handled) {
            if (pr.contentLength > limits.maxBodyBytes) {
              sendSimpleError(fd, 413, "request body too large");
              lingerBytes = std::min(pr.contentLength > withHeaders ? pr.contentLength - withHeaders : 0, kLingerRefusedBytes);
            } else {
              // Read remaining request body up to pr.contentLength.
              bool bodyOk = true;
              if (pr.contentLength > 0) {
                const bool expectCont = lowerAscii(req.header("expect")).find("100-continue") != std::string::npos;
                if (expectCont) sendAll(fd, "HTTP/1.1 100 Continue\r\n\r\n", 25);
                req.body.reserve(static_cast<size_t>(pr.contentLength));
                if (buf.size() > headerEnd) {
                  const size_t avail = static_cast<size_t>(
                      std::min<uint64_t>(pr.contentLength, static_cast<uint64_t>(buf.size() - headerEnd)));
                  req.body.append(buf.data() + headerEnd, avail);
                }
                const auto bodyDeadline =
                    std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(100, limits.bodyDeadlineMs));
                while (req.body.size() < pr.contentLength && !stopFlag.load(std::memory_order_acquire)) {
                  const auto stepDeadline = std::min(
                      bodyDeadline,
                      std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(100, limits.readTimeoutMs)));
                  const int wr = waitReadableUntil(fd, stepDeadline, stopFlag);
                  if (wr <= 0) {
                    bodyOk = false;
                    break;
                  }
                  const size_t want = static_cast<size_t>(
                      std::min<uint64_t>(sizeof tmp, pr.contentLength - req.body.size()));
                  const int n = static_cast<int>(recv(fd, tmp, static_cast<int>(want), 0));
                  if (n <= 0) {
                    bodyOk = false;
                    break;
                  }
                  req.body.append(tmp, static_cast<size_t>(n));
                }
              }

              if (!bodyOk) {
                sendSimpleError(fd, 408, "incomplete request body");
              } else if (!stopFlag.load(std::memory_order_acquire)) {
                try {
                  handler(req, resp);
                } catch (const std::exception&) {
                  resp = HttpResponse{};
                  resp.status = 500;
                  resp.body = "{\"ok\":false,\"error\":\"internal server error\"}";
                } catch (...) {
                  resp = HttpResponse{};
                  resp.status = 500;
                  resp.body = "{\"ok\":false,\"error\":\"internal server error\"}";
                }
                readyToSend = true;
              }
            }
          }

          if (readyToSend && !stopFlag.load(std::memory_order_acquire)) {
            if (resp.upgradeToSse) {
              auto client = std::make_shared<SseClient>();
              client->fd = fd;
              if (!addSseClient(client)) {
                std::fprintf(stderr, "og_web: 503 too many SSE clients (limit %d)\n", limits.maxSseClients);
                sendSimpleError(fd, 503, "too many live event streams");
              } else {
                handedToSse = true;
                setSocketTimeouts(fd, limits.readTimeoutMs, 200);
                std::string head =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/event-stream; charset=utf-8\r\n"
                    "Cache-Control: no-cache, no-store\r\n"
                    "X-Content-Type-Options: nosniff\r\n"
                    "Connection: keep-alive\r\n";
                for (const auto& kv : resp.headers) {
                  head += kv.first + ": " + kv.second + "\r\n";
                }
                head += "\r\n";
                bool alive = sendAllStr(fd, head);
                if (alive && !resp.sseInitialEvent.empty()) {
                  std::string frame = "event: " + resp.sseInitialEvent + "\ndata: " + resp.sseInitialData + "\n\n";
                  std::lock_guard<std::mutex> slk(client->sendMu);
                  alive = sendAllStr(fd, frame);
                }
                // Keep SSE open until client disconnects or server stops.
                // Release worker slot while waiting in SSE loop so normal HTTP
                // requests are never starved by open SSE streams.
                if (activeWorkersPtr) activeWorkersPtr->fetch_sub(1, std::memory_order_relaxed);
                auto lastBeat = std::chrono::steady_clock::now();
                while (alive && !client->dead.load(std::memory_order_acquire) &&
                       !stopFlag.load(std::memory_order_acquire)) {
#ifdef _WIN32
                  fd_set rfds;
                  FD_ZERO(&rfds);
                  FD_SET(fd, &rfds);
                  timeval tv{0, 250000};
                  const int sel = select(0, &rfds, nullptr, nullptr, &tv);
                  if (sel > 0) {
                    char c = 0;
                    if (recv(fd, &c, 1, 0) <= 0) break;
                  } else if (sel < 0) {
                    break;
                  }
#else
                  pollfd pfd{};
                  pfd.fd = fd;
                  pfd.events = POLLIN | POLLERR | POLLHUP;
                  const int sel = ::poll(&pfd, 1, 250);
                  if (sel > 0) {
                    if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) break;
                    char c = 0;
                    if (::recv(fd, &c, 1, MSG_DONTWAIT) <= 0) break;
                  } else if (sel < 0 && errno != EINTR) {
                    break;
                  }
#endif
                  if (client->dead.load(std::memory_order_acquire)) break;
                  const auto now = std::chrono::steady_clock::now();
                  if (std::chrono::duration_cast<std::chrono::seconds>(now - lastBeat).count() >= 15) {
                    lastBeat = now;
                    std::lock_guard<std::mutex> slk(client->sendMu);
                    if (client->dead.load(std::memory_order_acquire) ||
                        !sendSseNonBlocking(fd, ": keepalive\n\n", 13)) {
                      client->dead.store(true, std::memory_order_release);
                      break;
                    }
                  }
                }
                client->dead.store(true, std::memory_order_release);
                removeSseClient(client);
              }
            } else if (!resp.filePath.empty()) {
              // Stream file directly in 32 KiB chunks without loading into RAM.
              // Supports HTTP Range (206 Partial Content) for iOS Safari <audio> playback.
              std::error_code ec;
              const uint64_t fsize = std::filesystem::file_size(resp.filePath, ec);
              std::ifstream in(std::filesystem::path(resp.filePath), std::ios::binary);
              if (ec || !in) {
                sendSimpleError(fd, 404, "file not found");
              } else {
                uint64_t rangeStart = 0;
                uint64_t rangeEnd = fsize > 0 ? (fsize - 1) : 0;
                int rangeKind = 0;
                if (resp.status == 200) {
                  rangeKind = parseByteRange(req.header("range"), fsize, rangeStart, rangeEnd);
                }
                if (rangeKind < 0) {
                  std::string head = "HTTP/1.1 416 Range Not Satisfiable\r\n"
                                     "Content-Type: application/json; charset=utf-8\r\n"
                                     "Content-Range: bytes */" +
                                     std::to_string(fsize) +
                                     "\r\nContent-Length: 36\r\n"
                                     "X-Content-Type-Options: nosniff\r\n"
                                     "Connection: close\r\n\r\n";
                  sendAllStr(fd, head);
                  if (req.method != "HEAD") sendAll(fd, "{\"ok\":false,\"error\":\"invalid range\"}", 36);
                } else {
                  const int sendStatus = (rangeKind == 1) ? 206 : resp.status;
                  const uint64_t sendLen = (fsize == 0) ? 0 : (rangeEnd - rangeStart + 1);
                  if (rangeKind == 1 && rangeStart > 0) {
                    in.seekg(static_cast<std::streamoff>(rangeStart), std::ios::beg);
                  }
                  std::string head =
                      "HTTP/1.1 " + std::to_string(sendStatus) + " " + statusReason(sendStatus) + "\r\n";
                  head += "Content-Type: " + resp.contentType + "\r\n";
                  head += "Accept-Ranges: bytes\r\n";
                  if (rangeKind == 1) {
                    head += "Content-Range: bytes " + std::to_string(rangeStart) + "-" + std::to_string(rangeEnd) +
                            "/" + std::to_string(fsize) + "\r\n";
                  }
                  head += "Content-Length: " + std::to_string(sendLen) + "\r\n";
                  head += "X-Content-Type-Options: nosniff\r\n";
                  head += "Connection: close\r\n";
                  for (const auto& kv : resp.headers) head += kv.first + ": " + kv.second + "\r\n";
                  head += "\r\n";
                  if (sendAllStr(fd, head) && req.method != "HEAD") {
                    std::vector<char> chunk(32768);
                    uint64_t remaining = sendLen;
                    while (remaining > 0 && !stopFlag.load(std::memory_order_acquire)) {
                      const size_t want = static_cast<size_t>(std::min<uint64_t>(chunk.size(), remaining));
                      in.read(chunk.data(), static_cast<std::streamsize>(want));
                      const std::streamsize got = in.gcount();
                      if (got <= 0) break;
                      if (!sendAll(fd, chunk.data(), static_cast<size_t>(got))) break;
                      remaining -= static_cast<uint64_t>(got);
                    }
                  }
                }
              }
            } else {
              const uint64_t contentLen =
                  (resp.headContentLength >= 0 && resp.body.empty()) ? static_cast<uint64_t>(resp.headContentLength)
                                                                     : static_cast<uint64_t>(resp.body.size());
              std::string head = "HTTP/1.1 " + std::to_string(resp.status) + " " + statusReason(resp.status) + "\r\n";
              head += "Content-Type: " + resp.contentType + "\r\n";
              head += "Content-Length: " + std::to_string(contentLen) + "\r\n";
              head += "X-Content-Type-Options: nosniff\r\n";
              head += "Connection: close\r\n";
              for (const auto& kv : resp.headers) head += kv.first + ": " + kv.second + "\r\n";
              head += "\r\n";
              if (sendAllStr(fd, head) && req.method != "HEAD" && !resp.body.empty()) {
                sendAllStr(fd, resp.body);
              }
            }
          }
        }
      }
    }

    if (!handedToSse && lingerBytes > 0) lingerClose(fd, lingerBytes);
    untrackSocket(fd);
    closeSock(fd);
    if (!handedToSse && activeWorkersPtr) {
      activeWorkersPtr->fetch_sub(1, std::memory_order_relaxed);
    }
  }

  // v0.99.9.2: after an early reply, end our side (FIN after the reply) and
  // read and drop what the client still sends (up to `bytes`, until it closes,
  // 2 s without data or 60 s in all), so closing does not reset the
  // connection and lose the reply.
  void lingerClose(SockFd fd, uint64_t bytes) {
    shutdownSend(fd);
    setSocketTimeouts(fd, kLingerIdleMs, limits.writeTimeoutMs);
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(kLingerTotalMs);
    std::vector<char> tmp(16384);
    while (bytes > 0 && !stopFlag.load(std::memory_order_acquire)) {
      const auto now = std::chrono::steady_clock::now();
      if (now >= until) break;
      const auto idleUntil = std::min(until, now + std::chrono::milliseconds(kLingerIdleMs));
      if (waitReadableUntil(fd, idleUntil, stopFlag) <= 0) break;
      const int n = static_cast<int>(recv(fd, tmp.data(), static_cast<int>(std::min<uint64_t>(tmp.size(), bytes)), 0));
      if (n <= 0) break;
      bytes -= static_cast<uint64_t>(n);
    }
  }

  void releaseLiveThread() {
    std::lock_guard<std::mutex> lk(liveMu);
    if (liveThreads > 0) --liveThreads;
    if (liveThreads == 0) liveCv.notify_all();
  }

  void spawnConnectionThread(SockFd clientFd, std::string remoteIp) {
    {
      std::lock_guard<std::mutex> lk(liveMu);
      ++liveThreads;
    }
    struct LiveGuard {
      Impl* self;
      ~LiveGuard() { self->releaseLiveThread(); }
    };
    // v0.99.21: use an explicit 512 KiB stack on both POSIX and Windows so
    // concurrent workers stay lean on Cardputer Zero while PC tests exercise
    // the exact same stack limit as the device.
    constexpr size_t kWorkerStackBytes = 512 * 1024;
    struct Args {
      Impl* self;
      SockFd fd;
      std::string ip;
    };
    auto* args = new Args{this, clientFd, std::move(remoteIp)};
#ifndef _WIN32
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, kWorkerStackBytes);
    pthread_t tid{};
    const int rc = pthread_create(
        &tid, &attr,
        [](void* p) -> void* {
          std::unique_ptr<Args> a(static_cast<Args*>(p));
          Impl* self = a->self;
          LiveGuard guard{self};
          self->handleConnection(a->fd, std::move(a->ip));
          return nullptr;
        },
        args);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
      delete args;
      releaseLiveThread();
      if (activeWorkersPtr) activeWorkersPtr->fetch_sub(1, std::memory_order_relaxed);
      std::fprintf(stderr, "og_web: 503 pthread_create failed (rc=%d)\n", rc);
      setSocketTimeouts(clientFd, 200, 200);
      sendSimpleError(clientFd, 503, "server busy");
      closeSock(clientFd);
    }
#else
    auto workerProc = [](void* p) -> unsigned {
      std::unique_ptr<Args> a(static_cast<Args*>(p));
      Impl* self = a->self;
      LiveGuard guard{self};
      self->handleConnection(a->fd, std::move(a->ip));
      return 0;
    };
    const uintptr_t h = _beginthreadex(
        nullptr, static_cast<unsigned>(kWorkerStackBytes), +workerProc, args,
        STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (h != 0) {
      CloseHandle(reinterpret_cast<HANDLE>(h));
    } else {
      delete args;
      releaseLiveThread();
      if (activeWorkersPtr) activeWorkersPtr->fetch_sub(1, std::memory_order_relaxed);
      std::fprintf(stderr, "og_web: 503 _beginthreadex failed\n");
      setSocketTimeouts(clientFd, 200, 200);
      sendSimpleError(clientFd, 503, "server busy");
      closeSock(clientFd);
    }
#endif
  }
};

HttpServer::HttpServer() : impl_(std::make_unique<Impl>()) {
  impl_->activeWorkersPtr = &activeWorkers_;
}

HttpServer::~HttpServer() { stop(); }

bool HttpServer::start(const std::string& bindAddr, int port, Handler handler, const HttpLimits& limits,
                       std::string* error, StreamHandler streamHandler) {
  stop();
  ensureWsa();

  if (port < 0 || port > 65535 || (port > 0 && port <= 1024)) {
    if (error) *error = "port must be > 1024";
    return false;
  }

  SockFd fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd == kInvalidSock) {
    if (error) *error = "cannot create socket";
    return false;
  }

  int optVal = 1;
#ifdef _WIN32
  // On Windows, SO_REUSEADDR permits port hijacking over an active LISTEN
  // socket; SO_EXCLUSIVEADDRUSE ensures EADDRINUSE is reported accurately.
  setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&optVal), sizeof optVal);
#else
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&optVal), sizeof optVal);
#endif

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  if (bindAddr.empty() || bindAddr == "0.0.0.0") {
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
  } else if (inet_pton(AF_INET, bindAddr.c_str(), &addr.sin_addr) != 1) {
    closeSock(fd);
    if (error) *error = "invalid bind address: " + bindAddr;
    return false;
  }

  if (bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) != 0) {
#ifdef _WIN32
    const int e = WSAGetLastError();
    const bool inUse = (e == WSAEADDRINUSE);
#else
    const int e = errno;
    const bool inUse = (e == EADDRINUSE);
#endif
    closeSock(fd);
    if (error) {
      *error = inUse ? ("Port " + std::to_string(port) + " is already in use")
                     : ("Cannot bind port " + std::to_string(port) + " (errno " + std::to_string(e) + ")");
    }
    return false;
  }

  if (listen(fd, 16) != 0) {
    closeSock(fd);
    if (error) *error = "listen() failed on port " + std::to_string(port);
    return false;
  }

  sockaddr_in bound{};
  socklen_t blen = sizeof bound;
  int actualPort = port;
  if (getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
    actualPort = static_cast<int>(ntohs(bound.sin_port));
  }

  impl_->limits = limits;
  impl_->handler = std::move(handler);
  impl_->streamHandler = std::move(streamHandler);
  impl_->listenFd = fd;
  impl_->stopFlag.store(false, std::memory_order_release);
  boundPort_.store(actualPort, std::memory_order_release);
  running_.store(true, std::memory_order_release);

  impl_->acceptThread = std::thread([this]() {
    configureWorkerThread(impl_->limits.avoidAudioCpu);
#ifndef _WIN32
    LinuxWifiKeepalive keepalive;
    if (impl_->limits.wifiKeepalive) keepalive.open();
    auto lastPing = std::chrono::steady_clock::now() - std::chrono::milliseconds(impl_->limits.keepaliveIntervalMs);
#endif
    while (!impl_->stopFlag.load(std::memory_order_acquire)) {
#ifdef _WIN32
      fd_set rfds;
      FD_ZERO(&rfds);
      FD_SET(impl_->listenFd, &rfds);
      timeval tv{0, 50000};  // stop() waits for it (shutdown() does not end a select() here)
      const int ready = select(0, &rfds, nullptr, nullptr, &tv);
#else
      const int pollMs = impl_->limits.wifiKeepalive ? std::clamp(impl_->limits.keepaliveIntervalMs, 100, 1000) : 250;
      pollfd pfd{};
      pfd.fd = impl_->listenFd;
      pfd.events = POLLIN;
      const int ready = ::poll(&pfd, 1, pollMs);
      if (impl_->limits.wifiKeepalive) {
        const auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastPing).count() >=
            impl_->limits.keepaliveIntervalMs) {
          lastPing = now;
          keepalive.tick();
        }
      }
#endif
      if (ready <= 0) continue;
      if (impl_->stopFlag.load(std::memory_order_acquire)) break;

      sockaddr_in peer{};
      socklen_t plen = sizeof peer;
      SockFd clientFd = accept(impl_->listenFd, reinterpret_cast<sockaddr*>(&peer), &plen);
      if (clientFd == kInvalidSock) continue;

      char ipBuf[INET_ADDRSTRLEN]{};
      inet_ntop(AF_INET, &peer.sin_addr, ipBuf, sizeof ipBuf);

      // Strictly cap concurrent worker threads so bursts never exhaust memory.
      // When briefly saturated, wait up to workerWaitMs (in 10 ms slices) before
      // rejecting with 503 so normal browser parallel bursts succeed cleanly.
      auto tryAcquireWorker = [&]() -> bool {
        int cur = activeWorkers_.load(std::memory_order_relaxed);
        while (cur < impl_->limits.maxWorkers) {
          if (activeWorkers_.compare_exchange_weak(cur, cur + 1, std::memory_order_acq_rel)) {
            return true;
          }
        }
        return false;
      };
      bool acquired = tryAcquireWorker();
      if (!acquired && impl_->limits.workerWaitMs > 0) {
        const auto waitEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(impl_->limits.workerWaitMs);
        while (!acquired && !impl_->stopFlag.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < waitEnd) {
          std::this_thread::sleep_for(std::chrono::milliseconds(10));
          acquired = tryAcquireWorker();
        }
      }
      if (!acquired) {
        std::fprintf(stderr, "og_web: 503 server busy (activeWorkers=%d/%d, waited=%dms, peer=%s)\n",
                     activeWorkers_.load(std::memory_order_relaxed), impl_->limits.maxWorkers,
                     impl_->limits.workerWaitMs, ipBuf);
        setSocketTimeouts(clientFd, 200, 200);
        sendSimpleError(clientFd, 503, "server busy (max connections reached)");
        closeSock(clientFd);
        continue;
      }
      impl_->spawnConnectionThread(clientFd, std::string(ipBuf));
    }
#ifndef _WIN32
    keepalive.close();
#endif
  });
  return true;
}

void HttpServer::stop() {
  if (!running_.exchange(false, std::memory_order_acq_rel)) return;
  impl_->stopFlag.store(true, std::memory_order_release);
  // v0.99.30: woken here (poll() ends at once), closed only when the thread
  // that waits on it is over: it reads listenFd, and the number of a closed
  // socket may be given to another file.
  shutdownSock(impl_->listenFd);
  impl_->shutdownAllSockets();
  if (impl_->acceptThread.joinable()) impl_->acceptThread.join();
  if (impl_->listenFd != kInvalidSock) {
    closeSock(impl_->listenFd);
    impl_->listenFd = kInvalidSock;
  }
  // Shut down any socket accepted just before acceptThread exited, then wait
  // until every worker and SSE thread has finished touching `impl_`.
  impl_->shutdownAllSockets();
  {
    std::unique_lock<std::mutex> lk(impl_->liveMu);
    impl_->liveCv.wait(lk, [&] { return impl_->liveThreads == 0; });
  }
  boundPort_.store(0, std::memory_order_release);
}

int HttpServer::sseClientCount() const {
  std::lock_guard<std::mutex> lk(impl_->sseMu);
  return static_cast<int>(impl_->sseClients.size());
}

void HttpServer::broadcastSse(const std::string& eventName, const std::string& jsonData) {
  std::vector<std::shared_ptr<Impl::SseClient>> targets;
  {
    std::lock_guard<std::mutex> lk(impl_->sseMu);
    targets = impl_->sseClients;
  }
  if (targets.empty()) return;
  const std::string frame = "event: " + eventName + "\ndata: " + jsonData + "\n\n";
  for (const auto& c : targets) {
    if (c->dead.load(std::memory_order_acquire)) continue;
    std::lock_guard<std::mutex> slk(c->sendMu);
    if (c->dead.load(std::memory_order_acquire)) continue;
    if (!sendSseNonBlocking(c->fd, frame.data(), frame.size())) {
      c->dead.store(true, std::memory_order_release);
      shutdownSock(c->fd);
    }
  }
}

void HttpServer::closeAllSse() {
  std::vector<std::shared_ptr<Impl::SseClient>> targets;
  {
    std::lock_guard<std::mutex> lk(impl_->sseMu);
    targets = impl_->sseClients;
  }
  for (const auto& c : targets) {
    c->dead.store(true, std::memory_order_release);
    shutdownSock(c->fd);
  }
}

}  // namespace og::platform
