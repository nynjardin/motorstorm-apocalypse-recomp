// clang++ -std=c++17 -I port port/tests/wheel_force_test.cpp -o <somewhere>/t.exe && t.exe
// The commands are the ones the title sent (docs: volants.md), then hostile ones: whatever comes, the forces that move the
// wheel stay under the strength the player chose.
#include "wheel_force.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

static int failed;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); failed++; } } while (0)
static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

static bool send(WheelForceModel& m, uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint8_t e, uint8_t f, uint8_t g, bool* unknown = nullptr)
{
    const uint8_t v[16] = { a, b, c, d, e, f, g };
    return m.command(v, sizeof v, unknown);
}

int main()
{
    WheelForceModel m;
    CHECK(near(m.render(0, 1).level, 0));
    send(m, 0x11, 0x08, 0x88, 0x80, 0, 0, 0);                 // engine: a little to the left, then to the right
    CHECK(near(m.render(0, 1).level, 8 / 127.0f));
    CHECK(near(m.render(0, 0.3f).level, 0.3f * 8 / 127.0f));
    CHECK(near(m.render(0, 0).level, 0));
    send(m, 0x11, 0x08, 0x78, 0x80, 0, 0, 0);
    CHECK(near(m.render(0, 1).level, -7 / 127.0f));
    send(m, 0x13, 0x08, 0x78, 0x80, 0, 0, 0);                 // stop
    CHECK(near(m.render(0, 1).level, 0));

    send(m, 0x21, 0x0B, 0x73, 0x8B, 0xFF, 0x00, 0xFF);        // the title's end-stop spring
    WheelForces f = m.render(0, 1);
    CHECK(f.slot[1].kind == WheelCondition::SPRING && near(f.slot[1].centre, 0) && near(f.slot[1].dead, 0.094f));
    CHECK(near(f.slot[1].left, 1) && near(f.slot[1].right, 1) && near(f.slot[1].limit, 1));
    CHECK(WheelForceModel::spring(f.slot[1], 0.05f) == 0);
    CHECK(WheelForceModel::spring(f.slot[1], 0.8f) > 0.5f);   // wheel on the right: pushed left
    CHECK(WheelForceModel::spring(f.slot[1], -0.8f) < -0.5f);
    send(m, 0x41, 0x0B, 0x7F, 0x7F, 0x77, 0x00, 0xFF);        // and its centring one
    f = m.render(0, 1);
    CHECK(near(f.slot[2].left, 0.5f * 7 / 15) && near(f.slot[1].limit + f.slot[2].limit, 1));   // together: no more than all
    send(m, 0x81, 0x0C, 3, 0, 3, 0, 0xFF);
    f = m.render(0, 0.5f);
    CHECK(f.slot[3].kind == WheelCondition::DAMPER && near(f.slot[3].left, 0.1f) && near(f.slot[3].right, 0.1f) && near(f.slot[3].limit, 0.5f));
    send(m, 0x43, 0x0B, 0x7F, 0x7F, 0x77, 0, 0xFF);
    CHECK(m.render(0, 1).slot[2].kind == WheelCondition::NONE);
    CHECK(!send(m, 0xF8, 0x12, 0x1F, 0, 0, 0, 0) && !send(m, 0xF5, 0, 0, 0, 0, 0, 0));   // lights, own centring: no force
    CHECK(m.render(0, 1).slot[1].kind == WheelCondition::SPRING);
    send(m, 0xF3, 0x75, 0x67, 0x67, 0x79, 0, 0);              // stop everything
    f = m.render(0, 1);
    for (const WheelCondition& c : f.slot) CHECK(c.kind == WheelCondition::NONE);

    bool unknown = false;                                     // a force unknown here leaves nothing behind
    send(m, 0x11, 0x08, 0xFF, 0x80, 0, 0, 0);
    send(m, 0x11, 0x05, 0xFF, 0x80, 0, 0, 0, &unknown);
    CHECK(unknown && m.render(0, 1).level == 0);
    const uint8_t few[3] = { 0x11, 0x08, 0xFF };
    CHECK(!m.command(few, 3) && m.render(0, 1).level == 0);

    std::srand(1);
    for (int n = 0; n < 2000000; n++) {
        uint8_t v[7];
        for (uint8_t& x : v) x = (uint8_t)(std::rand() >> 3);
        if (n & 1) { static const uint8_t kinds[] = { 0, 1, 2, 8, 0x0B, 0x0C }; v[1] = kinds[v[1] % 6]; v[0] = (uint8_t)(v[0] & 0xF0) | 1; }
        m.command(v, 7);
        const float at = (float)(std::rand() % 2001 - 1000) / 1000, s = (float)(std::rand() % 101) / 100;
        f = m.render(at, s);
        float total = f.level, springs = 0;
        for (const WheelCondition& c : f.slot) {
            if (c.kind == WheelCondition::SPRING) { total += WheelForceModel::spring(c, at); springs += c.limit; }
            if (!(c.limit <= s + 1e-4f && std::fabs(c.left) <= s + 1e-4f && std::fabs(c.right) <= s + 1e-4f)) { CHECK(!"condition over the strength"); break; }
        }
        if (!(std::fabs(f.level) <= s + 1e-4f && std::fabs(total) <= s + 1e-3f && springs <= s + 1e-3f)) { CHECK(!"total over the strength"); break; }
    }
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
