#pragma once
#ifndef INFOCLOCK32_INCLUDE_DATA_STORE_HPP
#define INFOCLOCK32_INCLUDE_DATA_STORE_HPP

#include <map>
#include <mutex>
#include <string>
#include <vector>
#include <type_traits>
#include <parse_utils.hpp>
#include <LittleFS.h>
#include <secret_keys.hpp>
#include <config_utils.hpp>
#include <config_parse.hpp>
#include <config_view.hpp>
#include <logger.hpp>
#include <Arduino.h>

class DataStore
{
public:
    static DataStore& getInstance()
    {
        static DataStore instance;
        return instance;
    }

    // Delete copy constructor and assignment operator to prevent copies
    DataStore(const DataStore&) = delete;
    DataStore& operator=(const DataStore&) = delete;

    // Replaces the whole in-memory config with the file's content, so keys
    // removed from the file disappear too. The file is read and parsed first;
    // if it cannot be opened or read completely the current config is kept
    // and false is returned.
    bool load_from_file(const std::string& filename)
    {
        File file = LittleFS.open(filename.c_str(), "r");
        if (!file) {
            Serial.println("Failed to open file for reading");
            return false;
        }

        const size_t size = file.size();
        if (size > MAX_CONFIG_BYTES) {
            Serial.printf("Config file too large (%u bytes), keeping current settings\n", (unsigned)size);
            file.close();
            return false;
        }
        std::string text;
        text.reserve(size);
        while (text.size() < size && file.available())
            text.push_back((char)file.read());
        file.close();
        if (text.size() != size) {
            Serial.println("Config read incomplete, keeping current settings");
            return false;
        }

        std::vector<std::string> tooLong;
        std::map<std::string, std::string> parsed = parseConfigText(text, &tooLong);
        for (const auto& l : tooLong)
            Serial.printf("Config line too long (>%u chars), ignored: %.24s...\n",
                          (unsigned)CONFIG_MAX_LINE, l.c_str());
        for (const auto& kv : parsed)
            Serial.printf("Loaded key: %s, value: %s\n", kv.first.c_str(),
                          loggableValue(kv.first, kv.second));

        std::lock_guard<std::mutex> lock(data_mutex_);
        data.swap(parsed);
        return true;
    }

    // Store one key. False when the key or the value is unusable: keys that
    // cannot round-trip through config.txt are refused, line breaks in values
    // are folded to spaces (see config_utils.hpp), and a value that would make
    // the line longer than CONFIG_MAX_LINE is rejected instead of being kept
    // until the next reboot quietly drops it.
    bool set_value(const std::string& key, const std::string& value)
    {
        if (!isValidConfigKey(key)) return false;
        std::string clean = sanitizeConfigValue(value);
        if (!configLineFits(key, clean)) {
            logPrintf("CFG", "'%s' not stored: %u-char value does not fit a %u-char config line",
                      key.c_str(), (unsigned)clean.size(), (unsigned)CONFIG_MAX_LINE);
            return false;
        }
        std::lock_guard<std::mutex> lock(data_mutex_);
        data[key] = clean;
        return true;
    }

    void remove_value(const std::string& key)
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        data.erase(key);
    }

    std::vector<std::string> get_keys_with_prefix(const std::string& prefix) const
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        std::vector<std::string> keys;
        for (const auto& kv : data)
            if (kv.first.size() >= prefix.size() &&
                kv.first.compare(0, prefix.size(), prefix) == 0)
                keys.push_back(kv.first);
        return keys;
    }

    // Rewrite the file from the in-memory config, keeping comments and blank
    // lines of the existing file. False when nothing was written: the previous
    // file is then intact (a truncated or half-renamed config would take the
    // Wi-Fi and MQTT credentials with it).
    bool save_to_file(const std::string& filename)
    {
        // Snapshot under data_mutex_, then do the filesystem work without it
        // so get_value() readers never block on flash I/O. save_mutex_
        // serializes concurrent saves (WebServerTask and the MQTT task can
        // both end up here, and they share the same temp file).
        std::map<std::string, std::string> snap;
        {
            std::lock_guard<std::mutex> lock(data_mutex_);
            snap = data;
        }

        std::lock_guard<std::mutex> saveLock(save_mutex_);

        // Read existing lines so comments and blank lines are preserved.
        std::vector<std::string> lines;
        File rf = LittleFS.open(filename.c_str(), "r");
        if (rf) {
            while (rf.available()) {
                String s = rf.readStringUntil('\n');
                while (s.length() > 0 &&
                       (s[s.length()-1] == '\r' || s[s.length()-1] == '\n'))
                    s.remove(s.length()-1);
                lines.push_back(std::string(s.c_str()));
            }
            rf.close();
        }

        // Track which keys still need to be appended after the existing lines.
        std::map<std::string, bool> emitted;
        for (const auto& kv : snap)
            emitted[kv.first] = false;

        // Build the whole file first: one write with a checked length is the
        // only way to notice a short write on a full filesystem.
        std::string payload;
        payload.reserve(lines.size() * 32 + snap.size() * 32);
        auto append = [&payload](const std::string& k, const std::string& v) {
            payload += k;
            payload += '=';
            payload += v;
            payload += '\n';
        };

        for (const auto& line : lines) {
            // Preserve blank lines and comments verbatim.
            if (line.empty() || line[0] == '#') {
                payload += line;
                payload += '\n';
                continue;
            }
            auto eq = line.find('=');
            if (eq == std::string::npos) {
                payload += line;
                payload += '\n';
                continue;
            }
            std::string key = line.substr(0, eq);
            auto it = snap.find(key);
            if (it != snap.end()) {
                append(key, it->second);
                emitted[key] = true;
            }
            // Key removed from DataStore — omit the line.
        }

        // Append any keys that were not present in the original file.
        for (const auto& kv : snap)
            if (!emitted[kv.first])
                append(kv.first, kv.second);

        return write_file_atomic(filename, payload);
    }

    // Replace the whole file (the /edit form) and load it back, all under the
    // save lock: otherwise a concurrent save_to_file() interleaves into the
    // same temp file, and either the older snapshot wins the rename or /edit
    // loads settings the user did not save. False when the file was not
    // written (the previous one is then kept); `*reloaded` says whether the new
    // content was parsed and applied.
    bool replace_config(const std::string& filename, const std::string& text,
                        bool* reloaded = nullptr)
    {
        bool wrote;
        {
            std::lock_guard<std::mutex> saveLock(save_mutex_);
            wrote = write_file_atomic(filename, text);
        }
        const bool loaded = wrote && load_from_file(filename);
        if (reloaded) *reloaded = loaded;
        return wrote;
    }

    // Typed overload: delegates to parse_value(). Supported: int, long, float.
    // Returns default_value on missing key or parse failure.
    // enable_if prevents ambiguity with the string overload when called with string literals.
    template<typename T, typename std::enable_if<
        std::is_same<T, int>::value || std::is_same<T, long>::value || std::is_same<T, float>::value,
        int>::type = 0>
    T get_value(const std::string& key, T default_value) const
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        auto it = data.find(key);
        if (it == data.end()) return default_value;
        return parse_value(it->second, default_value);
    }

    std::string get_value(const std::string& key, const std::string& default_value = "")
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        auto it = data.find(key);
        if (it != data.end())
        {
            return it->second;
        }
        return default_value;
    }

    bool has_key(const std::string& key)
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        return data.find(key) != data.end();
    }

    void clear()
    {
        std::lock_guard<std::mutex> lock(data_mutex_);
        data.clear();
    }

private:
    static constexpr size_t MAX_CONFIG_BYTES = 32768;

    DataStore()
    {
        // load data from persistent storage if needed
        // from SPIFFS   
    }
    ~DataStore() = default;

    // Replace the file with `payload` through a temp file, never leaving a
    // truncated or deleted config behind. Caller holds save_mutex_.
    bool write_file_atomic(const std::string& filename, const std::string& payload)
    {
        if (payload.size() > MAX_CONFIG_BYTES) {
            logPrintf("CFG", "config not saved: %u bytes over the %u-byte limit",
                      (unsigned)payload.size(), (unsigned)MAX_CONFIG_BYTES);
            return false;
        }

        const std::string tmp = filename + ".tmp";
        File wf = LittleFS.open(tmp.c_str(), "w");
        if (!wf) {
            logPrintf("CFG", "config not saved: cannot open %s for writing", tmp.c_str());
            return false;
        }
        const size_t written = wf.write(reinterpret_cast<const uint8_t*>(payload.data()),
                                        payload.size());
        wf.close();
        if (written != payload.size()) {
            // A partial file must never be renamed over the real one.
            LittleFS.remove(tmp.c_str());
            logPrintf("CFG", "config not saved: %u of %u bytes written, %s kept",
                      (unsigned)written, (unsigned)payload.size(), filename.c_str());
            return false;
        }

        if (LittleFS.rename(tmp.c_str(), filename.c_str()))
            return true;

        // Rename over an existing file can be refused. Move the current file
        // aside (never delete it) and put it back if the retry fails too.
        const std::string bak = filename + ".bak";
        LittleFS.remove(bak.c_str());
        const bool moved = LittleFS.rename(filename.c_str(), bak.c_str());
        if (moved && LittleFS.rename(tmp.c_str(), filename.c_str())) {
            LittleFS.remove(bak.c_str());
            return true;
        }
        if (moved) LittleFS.rename(bak.c_str(), filename.c_str());
        LittleFS.remove(tmp.c_str());
        logPrintf("CFG", "config not saved: rename failed, %s left unchanged",
                  filename.c_str());
        return false;
    }

    mutable std::mutex data_mutex_;   // guards `data`
    std::mutex save_mutex_;           // serializes config file writes
    std::map<std::string, std::string> data;
};

// Read-only view for the pure config helpers (weather_locations.hpp, ...).
inline ConfigView dataStoreView()
{
    ConfigView v;
    v.get = [](const std::string& key) { return DataStore::getInstance().get_value(key, ""); };
    v.keysWithPrefix = [](const std::string& prefix) {
        return DataStore::getInstance().get_keys_with_prefix(prefix);
    };
    return v;
}
#endif // INFOCLOCK32_INCLUDE_DATA_STORE_HPP