#pragma once

// Restaurant ids of the Novae lunch-menu API, plus the parse of the
// `resto_restaurants` config key ("2,3"). Pure C++, host-tested in
// tests/host/resto_ids_check.cpp.
//
// Every entry costs one TLS fetch (~55 KB) on a device-wide, one-at-a-time HTTP
// line, so the list is deduplicated, restricted to known restaurants and capped
// at the number of restaurants that exist: a typo like "3,3,3,..." would
// otherwise serialise dozens of sessions, starve weather/LHC and fragment the
// heap.

#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

struct RestoId
{
    int         code;
    const char* id;
};

inline constexpr RestoId kRestoIds[] = {
    {1, "13-restaurant-r1"},
    {2, "21-restaurant-r2"},
    {3, "33-restaurant-r3"},
};
inline constexpr size_t kRestoIdCount = sizeof(kRestoIds) / sizeof(kRestoIds[0]);

// API id of a restaurant number, or nullptr when the API has no such one.
inline const char* restoIdFor(int code)
{
    for (size_t i = 0; i < kRestoIdCount; ++i)
        if (kRestoIds[i].code == code) return kRestoIds[i].id;
    return nullptr;
}

// Restaurants to fetch, in the order the config lists them: unknown numbers are
// dropped (they would silently fetch restaurant 1) and duplicates collapse.
// An empty result means "nothing valid configured".
inline std::vector<int> restoParseIds(const std::string& s)
{
    std::vector<int> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t end = s.find(',', start);
        if (end == std::string::npos) end = s.size();
        const int v = std::atoi(s.substr(start, end - start).c_str());
        if (restoIdFor(v)) {
            bool seen = false;
            for (int have : out)
                if (have == v) { seen = true; break; }
            if (!seen && out.size() < kRestoIdCount) out.push_back(v);
        }
        if (end == s.size()) break;
        start = end + 1;
    }
    return out;
}
