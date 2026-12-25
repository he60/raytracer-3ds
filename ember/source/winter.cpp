#include "shading.h"
#include "winter.h"
#include "stones.h"
#include "fire.h"

Print prints[kPrints];
uint8_t printCells[(int)kTile][(int)kTile][4];
Winter winter;

namespace {
int nextPrint[2];
float near(float v) { return v - kTile * floorf(v * (1 / kTile) + 0.5f); }

constexpr int kRing = 13;
struct Place { float x, z; } ring[kRing];
int ringCount;
const float kTall[kShards] = {1.2f, 0.78f, 0.62f, 0.7f, 0.5f}, kWide[kShards] = {0.33f, 0.2f, 0.17f, 0.19f, 0.15f};
}

void clearPrints() {
    memset(printCells, 0, sizeof printCells);
    nextPrint[0] = nextPrint[1] = 0;
}

static void everyCell(const Print& o, uint8_t number, bool add) {
    int cells[4], count = 0;
    for (int i = 0; i < 4; i++) {
        int x = (int)(o.x + (i & 1 ? 0.2f : -0.2f) + 4096) & ((int)kTile - 1), z = (int)(o.z + (i & 2 ? 0.2f : -0.2f) + 4096) & ((int)kTile - 1), c = z * (int)kTile + x;
        bool done = false;
        for (int k = 0; k < count; k++) done |= cells[k] == c;
        if (!done) cells[count++] = c;
    }
    for (int i = 0; i < count; i++) {
        uint8_t* cell = printCells[0][0] + cells[i] * 4;
        int at = -1;
        for (int k = 0; k < 4; k++) if (cell[k] == (add ? 0 : number)) at = k;
        if (add && at < 0) at = number & 3; // full: the new one is on top of an old one
        if (at >= 0) cell[at] = add ? number : 0;
    }
}

void addPrint(int who, float x, float z, float dx, float dz) {
    if (riverDistance(x, z) < 0.15f) return;
    int i = who * (kPrints / 2) + nextPrint[who];
    nextPrint[who] = (nextPrint[who] + 1) % (kPrints / 2);
    everyCell(prints[i], (uint8_t)(i + 1), false);
    prints[i] = {x - kTile * floorf(x / kTile), z - kTile * floorf(z / kTile), dx, dz};
    everyCell(prints[i], (uint8_t)(i + 1), true);
}

void clearGrove() {
    V sun = moonAt(kIceAim);
    float flat = sqrtf(sun.x * sun.x + sun.z * sun.z), rise = sun.y / flat;
    winter.toMoon = {sun.x / flat, 0, sun.z / flat};
    float dx = winter.toMoon.x, dz = winter.toMoon.z, x = firePlace().x + 21;
    winter.ice = {x, 0, riverCenter(x) + kPathOffset + 10.5f};
    winter.watch = winter.ice - winter.toMoon * 2.5f + V{dz, 0, -dx} * 3.1f; // a little from the side
    // Two rows of pines on the side of the moon, with a gap between them.
    ringCount = 0;
    for (int row = 0; row < 2; row++)
        for (int side = -1; side <= 1; side += 2)
            for (int i = 0; i < 4; i++) {
                float out = row ? 8.1f : 6.1f, turn = side * ((row ? 1.95f : 1.7f) + i * (row ? 1.9f : 1.65f)) / out, c = cosf(turn), s = sinf(turn);
                Place p = {winter.ice.x + (dx * c - dz * s) * out, winter.ice.z + (dz * c + dx * s) * out};
                if (pathDistance(p.x, p.z) < 2.1f || riverDistance(p.x, p.z) < 1 || ringCount == kRing) continue;
                ring[ringCount++] = p;
            }
    int left = 0;
    for (int i = 0; i < forest.count; i++) {
        const Thing& o = forest.things[i];
        float ox = near(o.x - winter.ice.x), oz = near(o.z - winter.ice.z), along = ox * dx + oz * dz, across = fabsf(ox * dz - oz * dx) - o.reach;
        bool close = sqrtf(ox * ox + oz * oz) - fminf(o.reach, 1.2f) < 4.3f, inWay = along > 0 && across < 0.4f && (along - o.reach) * rise < o.height + 0.4f && o.height > 1;
        for (int k = 0; k < ringCount; k++) {
            float rx = near(o.x - ring[k].x), rz = near(o.z - ring[k].z), apart = o.kind <= Kind::Birch ? 1.3f : 0.4f + o.solid;
            close |= rx * rx + rz * rz < apart * apart;
        }
        if (!close && !inWay) forest.things[left++] = o;
    }
    forest.count = left;
}

void plantGrove() {
    int from = 0;
    float best = -1;
    for (int k = 0; k < ringCount && forest.count < kShadeThing - kShards; k++) {
        const Thing* model = nullptr;
        for (int n = 0; n < forest.count && !model; n++, from = (from + 1) % forest.count) {
            const Thing& o = forest.things[from];
            if (o.kind == Kind::Pine && o.coneCount > 2 && o.height > 8.6f && o.height < 11 && fabsf(o.restX) + fabsf(o.restZ) < 0.025f) model = &o;
        }
        if (!model) break;
        Thing o = *model;
        o.x = ring[k].x - kTile * floorf(ring[k].x / kTile); o.z = ring[k].z - kTile * floorf(ring[k].z / kTile);
        forest.things[forest.count] = o;
        // The note hangs on a trunk of the first row, next to the gap.
        float score = -fabsf(near(o.x - winter.watch.x)) - fabsf(near(o.z - winter.watch.z));
        if (best < 0 || score > -best) { best = -score; winter.noteTree = &forest.things[forest.count]; }
        forest.count++;
    }
    winter.first = forest.count;
    const float turns[kShards] = {0, 0.4f, 1.9f, 3.3f, 4.8f};
    for (int k = 0; k < kShards; k++) {
        Thing o = {};
        float out = k ? 0.36f + 0.05f * (k & 1) : 0, x = winter.ice.x + cosf(turns[k]) * out, z = winter.ice.z + sinf(turns[k]) * out;
        o.x = x - kTile * floorf(x / kTile); o.z = z - kTile * floorf(z / kTile);
        o.kind = Kind::Rock;
        o.coneCount = 1;
        o.restX = k ? cosf(turns[k]) * 0.32f : 0.05f; o.restZ = k ? sinf(turns[k]) * 0.32f : -0.04f;
        o.reach = kWide[k] + kTall[k] * 0.34f;
        o.tint = 0.17f * k;
        forest.things[forest.count++] = o;
    }
    setIce(0);
}

void setIce(float level) {
    winter.level = level;
    for (int k = 0; k < kShards; k++) {
        Thing& o = forest.things[winter.first + k];
        float own = clamp01(level * (1.25f - 0.05f * k) - 0.05f * k), tall = kTall[k] * own;
        float apex = tall * 1.02f + 1e-3f, slope = kWide[k] * (0.55f + 0.45f * own) / apex;
        o.coneCount = own > 0.03f ? 1 : 0;
        o.cones[0] = {apex, slope, slope * slope, 0, tall, 0};
        o.height = tall;
        o.solid = k == 0 && own > 0.1f ? 0.85f : 0;
    }
}
