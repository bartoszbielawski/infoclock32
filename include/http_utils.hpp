#ifndef HTTP_UTILS_HPP
#define HTTP_UTILS_HPP

#include <Arduino.h>
#include <vector>
#include <utility>
#include <functional>

namespace HttpUtils
{

// ── Time and size bounds of one request ──────────────────────────────────────
// The task watchdog supervises the fetching tasks, so every blocking step here
// is bounded and the bounds are published: a caller that issues N requests in
// a row must announce at least N * kRequestWorstCaseMs of grace (doGet() does
// that for the current request itself, via task_heartbeat_grace()).
static constexpr uint32_t kRequestWaitMs = 45000;  // waiting for the shared line
static constexpr uint32_t kConnectMs     = 8000;   // TCP connect
static constexpr uint32_t kHandshakeMs   = 15000;  // TLS handshake (= setHandshakeTimeout)
static constexpr uint32_t kBodyIdleMs    = 10000;  // pause in the body before giving up
static constexpr uint32_t kBodyBudgetMs  = 30000;  // whole body, however slow
// Worst case for a single request: lock wait, then connect + handshake + body.
static constexpr uint32_t kRequestWorstCaseMs =
    kRequestWaitMs + kConnectMs + kHandshakeMs + kBodyBudgetMs;

// A body larger than this is refused: an unbounded body grows the JSON document
// (or the buffered String) until the heap runs out.
static constexpr size_t kMaxBodyBytes = 96 * 1024;

int httpGet(const String &url, String &outBody, bool insecure = true,
            const std::vector<std::pair<String, String>> &headers = {});

// Like httpGet, but a 200 body is handed to `onBody` as a stream instead of
// being buffered in one String. Use it for large responses: getString() needs
// the whole body in one contiguous heap block and silently returns "" when the
// heap is too fragmented for it (seen with the ~21 KB Novae menu). The
// request uses HTTP/1.0, so the stream is the plain body (never chunked).
int httpGetStream(const String &url, const std::function<void(Stream &)> &onBody,
                  bool insecure = true,
                  const std::vector<std::pair<String, String>> &headers = {});

}
#endif // HTTP_UTILS_HPP
