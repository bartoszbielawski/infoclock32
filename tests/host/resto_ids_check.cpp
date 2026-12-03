// Host checks for include/resto_ids.hpp — the `resto_restaurants` parse.
//
// Every listed restaurant costs one ~55 KB TLS fetch on a device-wide,
// one-at-a-time HTTP line, so unknown numbers are dropped (they used to be
// fetched as restaurant 1 without a word) and duplicates collapse.
#include <cstdio>

#include <resto_ids.hpp>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); \
    printf("  [%s:%d]\n", __FILE__, __LINE__); failures++; } } while (0)

static void expect(const char* cfg, const std::vector<int>& want, const char* what)
{
    const std::vector<int> got = restoParseIds(cfg);
    bool same = got.size() == want.size();
    for (size_t i = 0; same && i < got.size(); i++) same = got[i] == want[i];
    if (same) { printf("ok   %s\n", what); return; }
    printf("FAIL %s (got %zu ids:", what, got.size());
    for (int v : got) printf(" %d", v);
    printf(")\n");
    failures++;
}

int main()
{
    expect("3", {3}, "single restaurant");
    expect("2,3", {2, 3}, "two restaurants keep their order");
    expect("3,2", {3, 2}, "order is the config order");
    expect("2,2,3", {2, 3}, "duplicates collapse");
    expect("0,4,99", {}, "unknown numbers are dropped");
    expect("garbage", {}, "unparsable list is empty");
    expect("", {}, "empty list is empty");
    expect("1,2,3", {1, 2, 3}, "every known restaurant accepted");
    expect("2, ,3", {2, 3}, "blank entry skipped");
    expect("2,2,2,2,2,2,2,2", {2}, "one id whatever the repetition");

    // The cap is the number of restaurants that exist: a 127-char line can hold
    // far more entries than that.
    std::string many;
    for (int i = 0; i < 30; i++) many += (i ? ",3" : "3");
    CHECK(restoParseIds(many).size() == 1, "capped and deduplicated");

    // Ids are the API paths, not the numbers.
    CHECK(restoIdFor(3) && std::string(restoIdFor(3)) == "33-restaurant-r3", "id of 3");
    CHECK(restoIdFor(1) && std::string(restoIdFor(1)) == "13-restaurant-r1", "id of 1");
    CHECK(restoIdFor(7) == nullptr, "unknown number has no id");
    CHECK(kRestoIdCount == 3, "three restaurants in the table");

    if (failures) { printf("%d resto id check(s) FAILED\n", failures); return 1; }
    printf("all resto id checks passed\n");
    return 0;
}
