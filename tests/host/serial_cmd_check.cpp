// Host-side tests for include/serial_cmd.hpp.
#include <serial_cmd.hpp>
#include <cstdio>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); \
    printf("  [%s:%d]\n", __FILE__, __LINE__); failures++; } } while (0)

int main()
{
    auto c = parseSerialCommand("set wifi_ssid=fake_wifi\r\n");
    CHECK(c.cmd == SerialCmd::Set && c.key == "wifi_ssid" && c.value == "fake_wifi", "basic set");

    c = parseSerialCommand("set msg1_text=Wi-Fi {ssid} = ok");
    CHECK(c.cmd == SerialCmd::Set && c.key == "msg1_text" && c.value == "Wi-Fi {ssid} = ok", "value keeps spaces and '='");

    c = parseSerialCommand("set wifi_password=");
    CHECK(c.cmd == SerialCmd::Set && c.value.empty(), "empty value allowed");

    CHECK(parseSerialCommand("set =x").cmd == SerialCmd::Unknown, "empty key rejected");
    CHECK(parseSerialCommand("set novalue").cmd == SerialCmd::Unknown, "set without '=' rejected");

    c = parseSerialCommand("  get   hostname ");
    CHECK(c.cmd == SerialCmd::Get && c.key == "hostname", "get trims");
    CHECK(parseSerialCommand("get").cmd == SerialCmd::Unknown, "get without key");

    CHECK(parseSerialCommand("reboot").cmd == SerialCmd::Reboot, "reboot");
    CHECK(parseSerialCommand("wifi_forget").cmd == SerialCmd::WifiForget, "wifi_forget");
    CHECK(parseSerialCommand("wifi_scan").cmd == SerialCmd::WifiScan, "wifi_scan");
    c = parseSerialCommand("wifi_cache my net=pw");
    CHECK(c.cmd == SerialCmd::WifiCache && c.key == "my net" && c.value == "pw", "wifi_cache");
    CHECK(parseSerialCommand("wifi_cache nopass").cmd == SerialCmd::Unknown, "wifi_cache needs '='");
    CHECK(parseSerialCommand("help").cmd == SerialCmd::Help, "help");
    CHECK(parseSerialCommand("").cmd == SerialCmd::None, "empty line");
    CHECK(parseSerialCommand("   \r\n").cmd == SerialCmd::None, "blank line");
    CHECK(parseSerialCommand("rm -rf").cmd == SerialCmd::Unknown, "unknown verb");

    // line buffer: complete lines, CR ignored, over-long lines dropped whole
    {
        SerialLineBuffer b(8);
        std::string out;
        auto feedAll = [&](const std::string& s) {
            SerialLineBuffer::Result last = SerialLineBuffer::Result::None;
            for (char ch : s) { auto r = b.feed(ch, out); if (r != SerialLineBuffer::Result::None) last = r; }
            return last;
        };
        CHECK(feedAll("get a\r\n") == SerialLineBuffer::Result::Line && out == "get a", "CRLF line");
        CHECK(feedAll("12345678\n") == SerialLineBuffer::Result::Line && out == "12345678", "exactly max");
        CHECK(feedAll("set k=123456789\n") == SerialLineBuffer::Result::Overflow, "over-long line reported");
        CHECK(feedAll("reboot\n") == SerialLineBuffer::Result::Line && out == "reboot",
              "next line after overflow is clean (got '%s')", out.c_str());
        CHECK(feedAll("\n") == SerialLineBuffer::Result::Line && out.empty(), "empty line");
    }

    // Per-tick budget: the console must never monopolise the housekeeping
    // iteration (each `set` line rewrites /config.txt, so an endless stream
    // would starve the heartbeat and the watchdog would reboot the device).
    {
        SerialPollBudget fresh;
        CHECK(!fresh.exhausted(), "a fresh budget allows work");

        SerialPollBudget bytes;
        for (int i = 0; i < SerialPollBudget::kMaxBytes - 1; i++) bytes.tookByte();
        CHECK(!bytes.exhausted(), "one byte below the byte cap still runs");
        bytes.tookByte();
        CHECK(bytes.exhausted(), "byte cap ends the tick");
        CHECK(bytes.bytes() == SerialPollBudget::kMaxBytes, "byte count kept");

        SerialPollBudget lines;
        for (int i = 0; i < SerialPollBudget::kMaxLines; i++) lines.tookLine();
        CHECK(lines.exhausted(), "line cap ends the tick even with bytes left");
        CHECK(!lines.exhausted() == false && lines.lines() == SerialPollBudget::kMaxLines,
              "line count kept");

        // A stream of `set` lines is the case that used to reboot the clock.
        SerialPollBudget streamed;
        int executed = 0;
        while (!streamed.exhausted() && executed < 1000) { streamed.tookByte(); streamed.tookLine(); executed++; }
        CHECK(executed == SerialPollBudget::kMaxLines, "a set-line flood runs %d lines, not more", executed);
    }

    if (failures) { printf("%d serial cmd check(s) FAILED\n", failures); return 1; }
    printf("all serial cmd checks passed\n");
    return 0;
}
