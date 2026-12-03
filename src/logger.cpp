#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <data_store.hpp>
#include <logger.hpp>
#include <log_policy.hpp>

#include <deque>
#include <cstdarg>

static constexpr size_t MAX_HISTORY   = 40;
static constexpr uint16_t SYSLOG_PORT = 514;

static std::deque<LogEntry> logHistory;
static uint32_t             logNextSeq = 1; // seq 0 is reserved as "nothing seen yet"
static SemaphoreHandle_t   logMutex   = nullptr;
static WiFiUDP             udp;
static String              syslogServer;
// Syslog bookkeeping. The destination is resolved once and cached: a
// gethostbyname() per line blocks for seconds when the DNS server is away,
// and logPrintf runs from the watchdog supervisor, which must feed the TWDT.
static SemaphoreHandle_t   syslogMutex       = nullptr;
static IPAddress           syslogAddr;              // 0.0.0.0 until resolved
static uint32_t            syslogResolveMs    = 0;
static bool                syslogResolveTried = false;
static constexpr uint32_t  kSyslogResolveRetryMs = 60000;

// ── helpers ──────────────────────────────────────────────────────────────────

static void getTimestamp(char *buf, size_t len)
{
    time_t now = time(nullptr);
    struct tm tmBuf;
    struct tm *t = localtime_r(&now, &tmBuf);   // reentrant: called from every task
    snprintf(buf, len, "%04d-%02d-%02dT%02d:%02d:%02d",
             t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
             t->tm_hour, t->tm_min, t->tm_sec);
}

// Destination address of the syslog server, or false when it has none (yet).
// A literal IP needs no lookup at all; a hostname is resolved at most once a
// minute, so a broken DNS server costs one slow log line per minute instead of
// one per line. Caller must hold syslogMutex.
static bool syslogAddress(IPAddress& out)
{
    IPAddress literal;
    if (literal.fromString(syslogServer.c_str()))
    {
        out = literal;
        return true;
    }
    if (syslogAddr != IPAddress())
    {
        out = syslogAddr;
        return true;
    }
    if (WiFi.status() != WL_CONNECTED) return false;
    if (syslogResolveTried && millis() - syslogResolveMs < kSyslogResolveRetryMs) return false;
    syslogResolveTried = true;
    syslogResolveMs = millis();
    if (!WiFi.hostByName(syslogServer.c_str(), syslogAddr)) return false;
    out = syslogAddr;
    return true;
}

static void sendSyslog(const char *tag, const char *msg)
{
    if (syslogServer.isEmpty() || !syslogMutex) return;
    if (WiFi.status() != WL_CONNECTED) return;

    // One sender at a time: WiFiUDP keeps the remote address, the tx buffer and
    // the socket in the object, so two tasks interleaving beginPacket/write
    // would merge or split datagrams. Bounded wait: a stuck peer must not block
    // a display hold.
    if (xSemaphoreTake(syslogMutex, pdMS_TO_TICKS(50)) != pdTRUE) return;
    IPAddress dest;
    if (syslogAddress(dest) && udp.beginPacket(dest, SYSLOG_PORT))
    {
        char ts[24];
        getTimestamp(ts, sizeof(ts));

        // RFC 3164 — facility 1 (user), severity 6 (info) → priority 14
        udp.printf("<14>1 %s %s %s - - - %s", ts, WiFi.getHostname(), tag, msg);
        udp.endPacket();
    }
    xSemaphoreGive(syslogMutex);
}

// ── public API ────────────────────────────────────────────────────────────────

void logger_init()
{
    logMutex = xSemaphoreCreateMutex();
    syslogMutex = xSemaphoreCreateMutex();
    syslogServer = DataStore::getInstance().get_value("syslog_server", "").c_str();
    if (!syslogServer.isEmpty())
        Serial.printf("Logger: syslog → %s:%d\n", syslogServer.c_str(), SYSLOG_PORT);
}

void logPrintf(const char *tag, const char *format, ...)
{
    char msgBuf[512];
    va_list args;
    va_start(args, format);
    vsnprintf(msgBuf, sizeof(msgBuf), format, args);
    va_end(args);

    char ts[24];
    getTimestamp(ts, sizeof(ts));

    // Full line: "YYYY-MM-DDTHH:MM:SS [TAG] message"
    char line[256];
    snprintf(line, sizeof(line), "%s [%s] %s", ts, tag, msgBuf);

    Serial.println(line);

    // Display lines (one per frame) would flush /log within minutes: Serial
    // only, unless log_display=1 (see log_policy.hpp).
    const bool displayOn = isDisplayLogTag(tag) &&
                           DataStore::getInstance().get_value<int>("log_display", 0) != 0;
    if (!logLineKept(tag, displayOn))
        return;

    sendSyslog(tag, msgBuf);

    if (logMutex && xSemaphoreTake(logMutex, pdMS_TO_TICKS(50)) == pdTRUE)
    {
        logHistory.push_back({logNextSeq++, String(line)});
        while (logHistory.size() > MAX_HISTORY)
            logHistory.pop_front();
        xSemaphoreGive(logMutex);
    }
}

size_t copyLogHistory(std::vector<LogEntry>& out, size_t maxEntries)
{
    if (!logMutex) return 0;
    if (xSemaphoreTake(logMutex, pdMS_TO_TICKS(100)) != pdTRUE) return 0;
    for (auto it = logHistory.rbegin(); it != logHistory.rend() && out.size() < maxEntries; ++it)
        out.push_back(*it);
    const size_t copied = out.size();
    xSemaphoreGive(logMutex);
    return copied;
}

uint32_t getLogSeq()
{
    if (!logMutex) return logHistory.empty() ? 0 : logHistory.back().seq;
    uint32_t seq = 0;
    if (xSemaphoreTake(logMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        seq = logHistory.empty() ? 0 : logHistory.back().seq;
        xSemaphoreGive(logMutex);
    }
    return seq;
}

uint32_t copyLogEntriesSince(uint32_t since, std::vector<LogEntry>& out)
{
    if (!logMutex) return 0;
    uint32_t seq = 0;
    if (xSemaphoreTake(logMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        seq = logHistory.empty() ? 0 : logHistory.back().seq;
        // Iterate newest-first; seq is monotonically increasing so break early.
        for (auto it = logHistory.rbegin(); it != logHistory.rend(); ++it) {
            if (it->seq <= since) break;
            out.push_back(*it);
        }
        xSemaphoreGive(logMutex);
    }
    return seq;
}
