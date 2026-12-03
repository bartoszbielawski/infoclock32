// Host checks for include/parse_utils.hpp — numeric config values.
//
// "nan" and "inf" parse with %f, and a non-finite value then reaches offsets,
// averages and float -> int casts downstream (UB for inf/NaN). parse_value()
// must treat them as unparsable so the default is kept.
#include <cmath>
#include <cstdio>
#include <string>

#include <parse_utils.hpp>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); \
    printf("  [%s:%d]\n", __FILE__, __LINE__); failures++; } } while (0)

int main()
{
    // Plain numbers still parse.
    CHECK(parse_value(std::string("21.5"), 0.0f) == 21.5f, "float parsed");
    CHECK(parse_value(std::string("-3"), 0.0f) == -3.0f, "negative float parsed");
    CHECK(parse_value(std::string("0"), 7.0f) == 0.0f, "zero is a value, not a failure");

    // Non-finite input keeps the default instead of poisoning the pipeline.
    const float def = 1.0f;
    CHECK(parse_value(std::string("nan"), def) == def, "nan rejected");
    CHECK(parse_value(std::string("NaN"), def) == def, "NaN rejected");
    CHECK(parse_value(std::string("inf"), def) == def, "inf rejected");
    CHECK(parse_value(std::string("-inf"), def) == def, "-inf rejected");
    CHECK(parse_value(std::string("infinity"), def) == def, "infinity rejected");
    CHECK(parse_value(std::string("1e40"), def) == def, "overflow to inf rejected");

    // The default itself may be NaN (weather lat/lon use that on purpose).
    CHECK(std::isnan(parse_value(std::string(""), NAN)), "empty keeps a NaN default");
    CHECK(std::isnan(parse_value(std::string("nan"), NAN)), "nan keeps a NaN default");

    // Text that is not a number at all.
    CHECK(parse_value(std::string("abc"), def) == def, "text keeps the default");
    CHECK(parse_value(std::string("12abc"), 0.0f) == 12.0f, "trailing text ignored, like sscanf");

    // Integer overloads are unaffected.
    CHECK(parse_value(std::string("42"), 0) == 42, "int parsed");
    CHECK(parse_value(std::string("x"), 5) == 5, "int default kept");
    CHECK(parse_value(std::string("9000000000"), (long)0) == 9000000000L, "long parsed");

    if (failures) { printf("%d parse util check(s) FAILED\n", failures); return 1; }
    printf("all parse util checks passed\n");
    return 0;
}
