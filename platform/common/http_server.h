// Lightweight self-contained HTTP/1.1 + SSE server (v0.99.0, SPEC 13, 19).
// - Zero <regex>, zero third-party dependencies (~30-40 KB code size to keep
//   og_zero inside the stock 8 MiB RLIMIT_MEMLOCK budget on Cardputer Zero).
// - Strictly bounded resources:
//     * Max concurrent HTTP workers, max SSE clients, 256 KiB thread stack on Linux
//     * Strict request line, header count, header byte, body byte, and I/O timeout limits
//     * Streaming file responses in 32 KiB chunks (never buffers full files in RAM)
//     * Worker threads avoid audio core 3 and run at lowered priority on Linux
//     * Zero threads, sockets, or buffers while stopped
// - Optional unprivileged Linux ICMP gateway keepalive while running (no root,
//   no sudo, no setcap; uses stock ping_group_range to keep wlan0 responsive).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace og::platform {

struct HttpLimits {
  size_t maxRequestLineBytes = 4096;
  size_t maxHeaderCount = 48;
  size_t maxHeaderTotalBytes = 8192;
  size_t maxBodyBytes = 1024 * 1024;                  // 1 MiB JSON/API limit
  uint64_t maxStreamBodyBytes = 64ULL * 1024 * 1024;  // 64 MiB streaming upload cap
  int maxWorkers = 8;
  int workerWaitMs = 100;             // briefly wait for a free worker slot before returning 503
  int maxSseClients = 4;
  int readTimeoutMs = 5000;
  int headerDeadlineMs = 5000;        // overall deadline to receive full request headers (Slowloris guard)
  int bodyDeadlineMs = 15000;         // overall deadline to receive full buffered request body
  int streamReadTimeoutMs = 15000;    // per-chunk recv timeout while streaming large uploads
  int writeTimeoutMs = 10000;
  int avoidAudioCpu = 3;              // Linux: keep off audio core 3 (-1 = don't pin)
  bool wifiKeepalive = false;         // Linux: unprivileged ICMP ping to default gateway while ON
  int keepaliveIntervalMs = 500;
};

struct HttpRequest {
  std::string method;       // "GET", "POST", "DELETE", "HEAD", "OPTIONS"
  std::string rawTarget;    // "/api/patches?cat=PAD"
  std::string path;         // "/api/patches" (decoded path portion only)
  std::string query;        // "cat=PAD" (raw query string)
  std::string remoteIp;     // peer IPv4/IPv6 string
  std::map<std::string, std::string> headers;  // lower-cased header names
  std::string body;

  std::string header(const std::string& lowerName) const;
  std::string cookie(const std::string& name) const;
  std::string queryParam(const std::string& name) const;
};

struct HttpResponse {
  int status = 200;
  std::string contentType = "application/json; charset=utf-8";
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  int64_t headContentLength = -1;  // for HEAD responses with empty body: report this Content-Length
  std::string filePath;     // when non-empty, streams this file in 32 KiB chunks
  bool upgradeToSse = false;
  std::string sseInitialEvent;
  std::string sseInitialData;

  void setHeader(const std::string& name, const std::string& value) {
    if (name.empty()) return;
    for (char c : name) {
      if (c == '\r' || c == '\n' || c == '\0' || c == ':') return;
    }
    for (char c : value) {
      if (c == '\r' || c == '\n' || c == '\0') return;
    }
    headers.emplace_back(name, value);
  }
};

// Pure URL percent-decoding helper (returns false on malformed %xx or NUL).
bool urlDecode(const std::string& in, std::string& out, bool plusAsSpace = false);

// Pure HTTP/1.1 request parser test helper (used by both the socket reader and
// unit tests for malformed/oversized request handling).
struct ParseResult {
  int errorStatus = 0;  // 0 = ok, else 400 / 413 / 414 / 431 / 501
  std::string errorMessage;
  uint64_t contentLength = 0;
  size_t headerEndOffset = 0;
  // v0.99.9.2: the Content-Length the request declared, also when it was
  // refused (413): what the client is still sending after the reply.
  uint64_t declaredLength = 0;
};
ParseResult parseHttpHeaderBlock(const std::string& rawHeaders, const HttpLimits& limits, HttpRequest& out,
                                 uint64_t maxBodyOverride = 0);

// Chunked request body reader passed to StreamHandler so large uploads can be
// written directly to a temporary .part file without buffering in RAM.
class HttpBodyReader {
 public:
  virtual ~HttpBodyReader() = default;
  // Sends "100 Continue" if the client sent "Expect: 100-continue" and it has
  // not been sent yet. Call only after pre-flight auth/path/space checks pass.
  virtual bool sendContinueIfExpected() = 0;
  // Reads up to `maxBytes` into `dst`. Returns bytes read (> 0), 0 on clean EOF
  // (all declared Content-Length bytes consumed), or -1 on timeout/error/stop.
  virtual int64_t read(char* dst, size_t maxBytes) = 0;
  virtual uint64_t remaining() const = 0;
  virtual bool timedOut() const = 0;
};

class HttpServer {
 public:
  using Handler = std::function<void(const HttpRequest&, HttpResponse&)>;
  // Invoked after headers are parsed, before reading the request body.
  // Return true if the request was handled (either by streaming the body or by
  // rejecting it early before reading the body); return false to fall back to
  // the standard buffered Handler (subject to HttpLimits::maxBodyBytes).
  using StreamHandler = std::function<bool(const HttpRequest&, uint64_t contentLength, HttpBodyReader&, HttpResponse&)>;

  HttpServer();
  ~HttpServer();
  HttpServer(const HttpServer&) = delete;
  HttpServer& operator=(const HttpServer&) = delete;

  // Starts listening on `bindAddr` (e.g. "0.0.0.0" or "127.0.0.1") and `port`
  // (0 = OS ephemeral port for tests). Returns false with a clear human error
  // on failure (e.g. EADDRINUSE).
  bool start(const std::string& bindAddr, int port, Handler handler, const HttpLimits& limits,
             std::string* error = nullptr, StreamHandler streamHandler = nullptr);
  void stop();

  bool running() const { return running_.load(std::memory_order_acquire); }
  int boundPort() const { return boundPort_.load(std::memory_order_acquire); }
  int activeWorkers() const { return activeWorkers_.load(std::memory_order_relaxed); }
  int sseClientCount() const;

  // Sends an SSE event to all currently connected SSE clients. Safe from any thread.
  void broadcastSse(const std::string& eventName, const std::string& jsonData);
  // Disconnects all active SSE clients (e.g. after REVOKE ALL).
  void closeAllSse();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::atomic<bool> running_{false};
  std::atomic<int> boundPort_{0};
  std::atomic<int> activeWorkers_{0};
};

}  // namespace og::platform
