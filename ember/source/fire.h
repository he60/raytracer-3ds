// The campfire: a light that moves, with real shadows, and its flames.
#pragma once
#include "forest.h"
#include "shading.h"

constexpr float kFireRange = 29;  // meters that it lights
constexpr int kFireSectors = 256; // directions around it, each with a list of what stands there
constexpr float kFireOwn = 2.4f; // how far the shadows of its own stones and logs get
constexpr float kFireLow = 1;     // height up to which points use the first lists
constexpr int kFireEntries = 32, kFireRays = 256;

struct Fire {
    V place = {0, 0, 0};          // the ashes, always
    V base = {0, 0, 0};           // on the ground, in the copy of the forest next to the eye
    V light = {0, 0, 0};          // where the light comes from now
    V color = {0, 0, 0};
    float level = 1;              // 0 = out
    float power = 1;              // of the light: the level, or that of the Wisp
    float direct = 1, mirrored = 1; // share of the light on what is seen directly, and on what is seen in the river
    float time = 0;
    float range = kFireRange;     // meters that it lights
    bool shadows = true;
    struct { float x, z, tall; } tongues[4]; // of the flames: where they stand, and how high they reach now
    // Things by direction, the nearest first. Positions are relative to the base.
    struct Entry { float x, z, nearest, wide, height; bool trunkOnly; const Thing* thing; float leanX, leanZ, apex, slope, top; }; // the rest: its trunk, copied to be close in memory
    // The first lists are for points close to the ground: the branches of tall trees are above all rays there.
    uint8_t counts[2][kFireSectors];
    Entry entries[2][kFireSectors][kFireEntries];
    Entry own[16];                // its stones and logs: they only shade what is next to them
    int ownCount = 0;
    float reach[kFireRays + 1];   // how far the light gets between the trunks, for the glow in the air
};
extern Fire fire;
extern Fire torch;                // in the hand of the player, a second light with its own shadows
struct Lantern { bool on = false; V at = {0, 0, 0}; float range = 18; }; // the second light is somewhere else: the Wisp has it
extern Lantern lantern;

// The last spark of the fire. Until the fire burns, its light is the one that is traced, with all shadows.
struct Wisp {
    V at = {0, 0, 0};
    float real = 0, mirrored = 0; // brightness, and that of its image in the river: at first it has only an image
    bool traced = false;
};
extern Wisp wisp;

V firePlace();                    // chosen by the shape of the river
void buildFire();                 // after the forest has grown
void moveFire(float time, V eye);
void moveTorch(float time, V eye, float yaw); // uses torch.level

// 0..4, grows with the angle. Much faster than a real angle.
inline float turnOf(float x, float z) {
    float a = z / (fabsf(x) + fabsf(z) + 1e-9f);
    return x >= 0 ? 1 + a : 3 - a;
}

// Light left on the way from the fire to p, after the things in a list. One copy: the processor's memory for code is small.
float throughThings(const Fire& f, V p, const Fire::Entry* e, int left);

Fire::Entry entryFor(const Thing& thing, float x, float z, float nearest, float wide, bool trunkOnly);
inline float throughToFire(const Fire& fire, V p) {
    float x = p.x - fire.light.x, z = p.z - fire.light.z;
    int sector = (int)(turnOf(x, z) * (kFireSectors / 4)) & (kFireSectors - 1);
    int high = p.y > kFireLow;
    float light = throughThings(fire, p, fire.entries[high][sector], fire.counts[high][sector]);
    if (x * x + z * z < kFireOwn * kFireOwn && p.y < 0.8f) light *= throughThings(fire, p, fire.own, fire.ownCount);
    return light;
}

// Light of the flames on a surface seen along d. wrap: 0 for hard things, more for leaves, which also let
// light through (glow). bump: how much the surface rises towards the fire.
V fireLight(const Fire& f, V p, V n, V d, float wrap, float glow, float bump, uint32_t& rays);

// The flames themselves, for a ray that is free until "limit".
inline V flames(V o, V d, float limit) {
    float x = fire.base.x - o.x, z = fire.base.z - o.z, flat2 = d.x * d.x + d.z * d.z + 1e-9f;
    float along = x * d.x + z * d.z, side = x * d.z - z * d.x;
    if (along <= 0 || side * side > 0.36f * flat2 || fire.level <= 0 || wisp.traced) return {0, 0, 0};
    float t = along / flat2, y = o.y + d.y * t;
    if (y < 0 || y > 1.6f || t > limit + 0.2f) return {0, 0, 0};
    side /= sqrtf(flat2);
    float size = 0.4f + 0.6f * fire.level, now = fire.time;
    float h = y / (1.35f * size), rise = 0.3f + 1.4f * h;
    // Standing on the logs, the flames lean to where their light is, more towards the tip.
    float lean = ((fire.light.x - fire.base.x) * d.z - (fire.light.z - fire.base.z) * d.x) / sqrtf(flat2);
    side += lean * y * 0.7f + (noise(y * 2.4f - now * 3, 7) - 0.5f) * 0.4f * y;
    // Several drops side by side, torn by noise that moves up. The upper part is torn more.
    float heat = -9, inv = 1 / sqrtf(flat2);
    for (const auto& a : fire.tongues) {
        float k = y / a.tall;
        if (k > 1.08f) continue;
        float s = (side + (a.x * d.z - a.z * d.x) * inv * (1 - 0.35f * k)) / (0.42f * size * sqrtf(k + 0.1f) * (1.08f - k) + 0.02f);
        heat = fmaxf(heat, 0.8f - s * s - k * 0.4f);
    }
    if (heat < -1.5f) return {0, 0, 0};
    heat += (noise(side * 8 + 30, y * 2.6f - now * 3.4f) - 0.5f) * 1.9f * rise;
    if (heat > 0)
 heat += (noise(side * 17 + 60, y * 6 - now * 5) - 0.5f) * 1.1f * rise;
    heat = clamp01(heat * 1.3f) * clamp01((1.12f - h) * 5);
    float heat2 = heat * heat;
    return {2.8f * heat, 0.95f * heat2, 0.3f * heat2 * heat2};
}

// Light that the air sends to the eye along a ray, step by step.
struct FireGlow {
    V o, d;
    float along, inv, angle;
    FireGlow(V o, V d) : o(o), d(d) {
        V to = fire.light - o;
        along = dot(to, d);
        inv = 1 / sqrtf(dot(to, to) - along * along + 0.5f);
        angle = angleOf(-along * inv);
    }
    static float angleOf(float v) { // atan, good to half a degree
        float a = fabsf(v), r = a < 1 ? a / (1 + 0.28f * a * a) : 1.5708f - a / (a * a + 0.28f);
        return v < 0 ? -r : r;
    }
    float step(float t0, float t1) { // t0 is the end of the step before
        float next = angleOf((t1 - along) * inv), sum = (next - angle) * inv / (t1 - t0);
        angle = next;
        if (sum < 0.002f) return 0;
        if (!fire.shadows) return sum;
        float at = (t0 + t1) * 0.5f, x = o.x + d.x * at - fire.light.x, z = o.z + d.z * at - fire.light.z;
        float far2 = x * x + z * z, turn = turnOf(x, z) * (kFireRays / 4) + kFireRays - 0.5f;
        int i = (int)turn;
        float f = turn - i, lit = 0;
        i &= kFireRays - 1;
        if (far2 < fire.reach[i] * fire.reach[i]) lit += 1 - f;
        if (far2 < fire.reach[i + 1] * fire.reach[i + 1]) lit += f;
        return sum * lit;
    }
};
