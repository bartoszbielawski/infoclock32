#pragma once

// What the Wi-Fi log records about connects and disconnects (pure,
// host-tested in tests/host/wifi_events_check.cpp; hardware_init.cpp feeds
// it from the driver's events and does the logging).
//
// Issue #11: on a mesh (one SSID, several access points) the clock kept
// dropping, and its log only said "link lost". Each connect now names the
// access point (BSSID), channel and signal, and each disconnect gives the
// driver's reason code, so a report shows which AP it was on and why it left.
//
// While offline the driver fails the same way on every attempt (e.g. 201,
// no AP found) - those repeats are counted, not logged one by one.

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace wifi_events {

enum class Kind : uint8_t { Connected, Disconnected };

// Plain data, so it can be copied through a FreeRTOS queue.
struct Event
{
    Kind    kind;
    uint8_t reason;     // Disconnected: wifi_err_reason_t (fits in a byte)
    int8_t  rssi;       // dBm; 0 when unknown
    uint8_t channel;    // Connected only; 0 when unknown
    uint8_t bssid[6];
};

// "aa:bb:cc:dd:ee:ff" into out (at least 18 bytes).
inline void formatBssid(const uint8_t* b, char* out, size_t n)
{
    snprintf(out, n, "%02x:%02x:%02x:%02x:%02x:%02x",
             b[0], b[1], b[2], b[3], b[4], b[5]);
}

// What to do with one event.
enum class Action
{
    LogConnected,       // joined an AP
    LogLinkLost,        // first disconnect after being connected
    LogAttemptFailed,   // a connect attempt failed, for a new reason or AP
    Suppress,           // same failure as last time: only counted
};

struct Decision
{
    Action   action;
    unsigned repeatsBefore;   // suppressed repeats to report before this line
};

class Deduper
{
public:
    Decision accept(const Event& e)
    {
        Decision d{Action::Suppress, 0};
        if (e.kind == Kind::Connected)
        {
            d = {Action::LogConnected, takeRepeats()};
            m_connected = true;
            m_haveLast = false;
            return d;
        }

        const bool same = m_haveLast && e.reason == m_lastReason &&
                          memcmp(e.bssid, m_lastBssid, 6) == 0;
        if (!m_connected && same)
        {
            m_repeats++;
            return d;   // Suppress
        }
        d = {m_connected ? Action::LogLinkLost : Action::LogAttemptFailed, takeRepeats()};
        m_connected = false;
        m_haveLast = true;
        m_lastReason = e.reason;
        memcpy(m_lastBssid, e.bssid, 6);
        return d;
    }

    // Repeats counted since the last logged line (for a periodic summary).
    unsigned takeRepeats()
    {
        unsigned r = m_repeats;
        m_repeats = 0;
        return r;
    }

private:
    bool     m_connected = false;
    bool     m_haveLast = false;
    uint8_t  m_lastReason = 0;
    uint8_t  m_lastBssid[6] = {};
    unsigned m_repeats = 0;
};

} // namespace wifi_events
