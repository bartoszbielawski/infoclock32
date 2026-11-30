// Host-side tests for include/wifi_events.hpp.
#include <wifi_events.hpp>
#include <cstdio>
#include <cstring>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); \
    printf("  [%s:%d]\n", __FILE__, __LINE__); failures++; } } while (0)

using namespace wifi_events;

static const uint8_t HUB[6]  = {0xd4, 0x86, 0x60, 0x0b, 0x47, 0xc2};
static const uint8_t EXT[6]  = {0xf0, 0x86, 0x20, 0x90, 0x9f, 0xf5};
static const uint8_t NONE[6] = {0, 0, 0, 0, 0, 0};

static Event conn(const uint8_t* b)
{
    Event e{Kind::Connected, 0, -50, 1, {}};
    memcpy(e.bssid, b, 6);
    return e;
}
static Event disc(uint8_t reason, const uint8_t* b)
{
    Event e{Kind::Disconnected, reason, 0, 0, {}};
    memcpy(e.bssid, b, 6);
    return e;
}

int main()
{
    char buf[18];
    formatBssid(HUB, buf, sizeof(buf));
    CHECK(strcmp(buf, "d4:86:60:0b:47:c2") == 0, "bssid format: %s", buf);

    Deduper d;

    // boot: router not up yet - first failure logged, repeats counted
    Decision r = d.accept(disc(201, NONE));
    CHECK(r.action == Action::LogAttemptFailed && r.repeatsBefore == 0, "first failure logged");
    for (int i = 0; i < 4; i++)
        CHECK(d.accept(disc(201, NONE)).action == Action::Suppress, "repeat %d suppressed", i);

    // a different reason is news; the count of the old one comes with it
    r = d.accept(disc(15, HUB));
    CHECK(r.action == Action::LogAttemptFailed && r.repeatsBefore == 4,
          "new reason logged with 4 repeats (got %u)", r.repeatsBefore);

    // same reason on another AP is news too (the mesh case in issue #11)
    r = d.accept(disc(15, EXT));
    CHECK(r.action == Action::LogAttemptFailed && r.repeatsBefore == 0, "other AP logged");
    CHECK(d.accept(disc(15, EXT)).action == Action::Suppress, "same AP + reason suppressed");

    // connect: always logged, carries the pending count
    r = d.accept(conn(HUB));
    CHECK(r.action == Action::LogConnected && r.repeatsBefore == 1, "connect logged, 1 repeat");

    // after a connect the same disconnect is a link loss, never suppressed
    r = d.accept(disc(15, EXT));
    CHECK(r.action == Action::LogLinkLost && r.repeatsBefore == 0, "link loss logged");
    CHECK(d.accept(disc(15, EXT)).action == Action::Suppress, "retry after loss suppressed");
    d.accept(conn(EXT));
    r = d.accept(disc(8, EXT));
    CHECK(r.action == Action::LogLinkLost, "second link loss logged");

    // periodic summary drains the counter
    d.accept(disc(8, EXT));
    d.accept(disc(8, EXT));
    CHECK(d.takeRepeats() == 2 && d.takeRepeats() == 0, "takeRepeats drains");

    if (failures) { printf("%d wifi events check(s) FAILED\n", failures); return 1; }
    printf("all wifi events checks passed\n");
    return 0;
}
