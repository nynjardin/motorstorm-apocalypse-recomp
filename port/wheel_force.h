/* wheel_force.h -- the forces the title asks its G27 for, as numbers any wheel can be given. No SDL, no Windows: tested
 * alone by tests/wheel_force_test.cpp. wheel_haptic.cpp plays them on the player's wheel.
 *
 * The title writes 7-byte commands (Logitech's force feedback protocol). Low half of byte 0: 0 load, 1 load and play,
 * 2 play, 3 stop, C change; high half: which of the four slots. F8 .. and 4, 5 (the wheel's own centring) are the wheel's
 * settings, not forces. Byte 1 = the kind of force:
 *   00 constant     one level a slot, bytes 2-5
 *   08 variable     level in byte 2 (slots 0, 1) or 3 (slots 2, 3); the title never uses its slope
 *   01 / 0B spring  dead zone from D1 (byte 2) to D2 (byte 3), slopes K1 | K2 << 4 (byte 4), byte 5: bit 0 / 4 = that side
 *                   pushes away instead of back, clip in byte 6; 0B: K on 4 bits, three more bits of D1, D2 in byte 5
 *   02 / 0C damper  K1, S1, K2, S2, clip (0C)
 * A level of 0 pushes right as hard as the wheel can, 127-128 not at all, 255 left. The title of 1.06 uses 08 (engine, road,
 * shocks), 0B and 0C. */
#pragma once

#include <cstdint>

struct WheelCondition {
    enum Kind { NONE, SPRING, DAMPER } kind = NONE;
    float centre = 0, dead = 0;                    /* wheel position, -1 full left .. 1; half width of the dead zone */
    float left = 0, right = 0;                     /* slopes, -1..1; positive = back towards the centre / against the motion */
    float limit = 0;                               /* 0..1 */
};

struct WheelForces {
    float level = 0;                               /* -1 right .. 1 left */
    WheelCondition slot[4];
};

class WheelForceModel {
public:
    void reset() { for (Slot& s : slots_) s = Slot(); }

    /* true: something changed; false: not a force command, or one unknown here (`unknown`). */
    bool command(const uint8_t* b, unsigned length, bool* unknown = nullptr)
    {
        if (unknown) *unknown = false;
        if (length < 7 || b[0] == 0xF8) return false;
        const unsigned op = b[0] & 15, mask = b[0] >> 4;
        if (op != 0 && op != 1 && op != 2 && op != 3 && op != 0xC) return false;
        for (int i = 0; i < 4; i++) {
            if (!(mask >> i & 1)) continue;
            Slot& s = slots_[i];
            if (op == 3) { s.playing = false; continue; }
            if (op == 2) { s.playing = true; continue; }
            if (!load(s, i, b)) {
                s = Slot();                        /* never keep the force that was there before */
                if (unknown) *unknown = true;
                continue;
            }
            if (op == 1) s.playing = true;
            if (op == 0) s.playing = false;
        }
        return true;
    }

    /* What to play with the wheel at `position` (-1..1). strength 0..1 = the most the forces that move the wheel can reach
     * together, whatever the title asks. */
    WheelForces render(float position, float strength) const
    {
        WheelForces f;
        if (!(strength > 0)) return f;
        if (strength > 1) strength = 1;
        float springs = 0;
        for (const Slot& s : slots_) if (s.playing && s.c.kind == WheelCondition::SPRING) springs += s.c.limit;
        const float share = springs > 1 ? 1 / springs : 1;
        float pull = 0;
        for (int i = 0; i < 4; i++) {
            const Slot& s = slots_[i];
            if (!s.playing) continue;
            if (s.c.kind == WheelCondition::NONE) { f.level += s.level * strength; continue; }
            WheelCondition& c = f.slot[i];
            c = s.c;
            const float k = s.c.kind == WheelCondition::SPRING ? strength * share : strength;
            c.left *= k; c.right *= k; c.limit *= k;
            if (c.kind == WheelCondition::SPRING) pull += spring(c, position);
        }
        f.level = clamp(clamp(f.level, strength) + pull, strength) - pull;
        f.level = clamp(f.level, strength);
        return f;
    }

    /* The push of a spring there, -1 right .. 1 left. */
    static float spring(const WheelCondition& c, float position)
    {
        const float d = position - c.centre;
        if (d > c.dead) return clamp((d - c.dead) * c.right, c.limit);
        if (d < -c.dead) return clamp((d + c.dead) * c.left, c.limit);
        return 0;
    }

private:
    struct Slot { bool playing = false; float level = 0; WheelCondition c; };
    Slot slots_[4];

    static float clamp(float v, float most) { return v > most ? most : v < -most ? -most : v; }
    static float level_of(uint8_t v) { return v == 127 || v == 128 ? 0.0f : v > 128 ? (v - 128) / 127.0f : (v - 127) / 127.0f; }

    static bool load(Slot& s, int slot, const uint8_t* b)
    {
        WheelCondition c;
        float level = 0;
        switch (b[1]) {
        case 0x00: level = level_of(b[2 + slot]); break;
        case 0x08: level = level_of(b[slot < 2 ? 2 : 3]); break;
        case 0x01:
        case 0x0B: {
            const bool fine = b[1] == 0x0B;
            const float most = fine ? 15.0f : 7.0f, span = fine ? 2047.0f : 255.0f;
            const int d1 = fine ? b[2] << 3 | (b[5] >> 1 & 7) : b[2], d2 = fine ? b[3] << 3 | b[5] >> 5 : b[3];
            c.kind = WheelCondition::SPRING;
            c.centre = (float)(d1 + d2) / span - 1;
            c.dead = d2 > d1 ? (float)(d2 - d1) / span : 0;
            c.left = (float)(b[4] & (int)most) / most * (b[5] & 1 ? -1 : 1);
            c.right = (float)(b[4] >> 4 & (int)most) / most * (b[5] & 0x10 ? -1 : 1);
            c.limit = b[6] / 255.0f;
            break;
        }
        case 0x02:
        case 0x0C: {
            const int most = b[1] == 0x0C ? 15 : 7;
            c.kind = WheelCondition::DAMPER;
            c.left = (float)(b[2] & most) / (float)most * (b[3] & 1 ? -1 : 1);
            c.right = (float)(b[4] & most) / (float)most * (b[5] & 1 ? -1 : 1);
            c.limit = b[1] == 0x0C ? b[6] / 255.0f : 1.0f;
            break;
        }
        default: return false;
        }
        s.level = level;
        s.c = c;
        return true;
    }
};
