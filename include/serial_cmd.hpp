#pragma once
// Pure parser for the serial console (src/serial_console_task.cpp).
// Lines look like "set key=value", "get key", "reboot", "wifi_forget", "help".
#include <string>

enum class SerialCmd { None, Set, Get, Reboot, WifiForget, WifiScan, WifiCache, Help, Unknown };

struct SerialCommand {
    SerialCmd   cmd = SerialCmd::None;
    std::string key;
    std::string value;
};

// Work allowed in one housekeeping tick (src/serial_console_task.cpp polls the
// console every ~20 ms). Both limits matter: consuming bytes bounds the time
// spent in the tick, and executing at most a couple of lines bounds the flash
// writes, because every `set` line rewrites /config.txt. Without a cap a
// continuous stream keeps the loop inside one iteration, the heartbeat never
// comes, and the task watchdog reboots the device.
class SerialPollBudget
{
public:
    static constexpr int kMaxBytes = 256;
    static constexpr int kMaxLines = 2;

    void tookByte() { ++bytes_; }
    void tookLine() { ++lines_; }
    bool exhausted() const { return bytes_ >= kMaxBytes || lines_ >= kMaxLines; }
    int bytes() const { return bytes_; }
    int lines() const { return lines_; }

private:
    int bytes_ = 0;
    int lines_ = 0;
};

// Accumulates console characters into lines. A line longer than `maxLen` is
// dropped whole (reported as overflow) instead of being cut and executed:
// a truncated "set key=value" would otherwise save a cut-off value.
class SerialLineBuffer
{
public:
    enum class Result { None, Line, Overflow };

    explicit SerialLineBuffer(size_t maxLen = 256) : max_(maxLen) {}

    // Feed one character; on Line, `out` holds the completed line.
    Result feed(char ch, std::string& out)
    {
        if (ch == '\n')
        {
            bool over = overflow_;
            overflow_ = false;
            if (over) { line_.clear(); return Result::Overflow; }
            out.swap(line_);
            line_.clear();
            return Result::Line;
        }
        if (ch == '\r' || overflow_) return Result::None;
        if (line_.size() >= max_) { overflow_ = true; line_.clear(); return Result::None; }
        line_ += ch;
        return Result::None;
    }

private:
    size_t      max_;
    std::string line_;
    bool        overflow_ = false;
};

inline std::string serialTrim(const std::string& s)
{
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

inline SerialCommand parseSerialCommand(const std::string& rawLine)
{
    SerialCommand c;
    std::string line = serialTrim(rawLine);
    if (line.empty()) return c;

    size_t sp = line.find_first_of(" \t");
    std::string verb = line.substr(0, sp);
    std::string rest = sp == std::string::npos ? "" : serialTrim(line.substr(sp + 1));

    if (verb == "set") {
        size_t eq = rest.find('=');
        if (eq == std::string::npos || eq == 0) { c.cmd = SerialCmd::Unknown; return c; }
        c.cmd   = SerialCmd::Set;
        c.key   = serialTrim(rest.substr(0, eq));
        c.value = rest.substr(eq + 1);   // value kept verbatim (may contain spaces)
        if (c.key.empty()) c.cmd = SerialCmd::Unknown;
    } else if (verb == "wifi_cache") {      // wifi_cache ssid=password (test hook)
        size_t eq = rest.find('=');
        if (eq == std::string::npos || eq == 0) { c.cmd = SerialCmd::Unknown; return c; }
        c.cmd   = SerialCmd::WifiCache;
        c.key   = rest.substr(0, eq);
        c.value = rest.substr(eq + 1);
    } else if (verb == "get") {
        if (rest.empty()) { c.cmd = SerialCmd::Unknown; return c; }
        c.cmd = SerialCmd::Get;
        c.key = rest;
    } else if (verb == "reboot")           c.cmd = SerialCmd::Reboot;
    else if (verb == "wifi_forget")        c.cmd = SerialCmd::WifiForget;
    else if (verb == "wifi_scan")          c.cmd = SerialCmd::WifiScan;
    else if (verb == "help")               c.cmd = SerialCmd::Help;
    else                                   c.cmd = SerialCmd::Unknown;
    return c;
}
