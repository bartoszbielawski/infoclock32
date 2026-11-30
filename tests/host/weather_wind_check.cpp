// Host-side tests for include/weather_wind.hpp.
#include <weather_wind.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); \
    printf("  [%s:%d]\n", __FILE__, __LINE__); failures++; } } while (0)

static void check_dir(float deg, const char* want)
{
    const char* got = compass16(deg);
    CHECK(strcmp(got, want) == 0, "compass16(%.2f) = %s, want %s", deg, got, want);
}

int main()
{
    // the 16 points, exactly on their centres
    const char* pts[16] = {"N","NNE","NE","ENE","E","ESE","SE","SSE",
                           "S","SSW","SW","WSW","W","WNW","NW","NNW"};
    for (int i = 0; i < 16; i++)
        check_dir(i * 22.5f, pts[i]);

    // sector edges: each point covers +-11.25 degrees
    check_dir(11.2f, "N");
    check_dir(11.3f, "NNE");
    check_dir(348.8f, "N");
    check_dir(348.7f, "NNW");
    check_dir(359.9f, "N");

    // out of range values wrap
    check_dir(360.0f, "N");
    check_dir(382.5f, "NNE");
    check_dir(-90.0f, "W");
    check_dir(-22.5f, "NNW");

    // scroll text
    std::string s = wind_suffix("wind", 9.0f, 22.5f);
    CHECK(s == " wind: 9.0m/s NNE", "suffix: '%s'", s.c_str());
    s = wind_suffix("vent", 12.34f, 270.0f);
    CHECK(s == " vent: 12.3m/s W", "localized label: '%s'", s.c_str());
    s = wind_suffix("wind", 3.0f, NAN);
    CHECK(s == " wind: 3.0m/s", "no direction: '%s'", s.c_str());
    s = wind_suffix("wind", 0.1f, 200.0f);
    CHECK(s == " wind: 0.1m/s", "calm drops direction: '%s'", s.c_str());
    CHECK(wind_suffix("wind", NAN, 90.0f).empty(), "missing speed -> nothing");
    CHECK(wind_suffix("wind", -1.0f, 90.0f).empty(), "negative speed -> nothing");

    if (failures) { printf("%d weather wind check(s) FAILED\n", failures); return 1; }
    printf("all weather wind checks passed\n");
    return 0;
}
