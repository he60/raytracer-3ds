#include "stones.h"
#include "fire.h"
#include "shading.h"
#include "winter.h"

Stones stones;
Moon moon;
Shade shade;
Note notes[2];
Coal coal;

namespace {
float near(float v) { return v - kTile * floorf(v * (1 / kTile) + 0.5f); }
Thing upright(float x, float z) {
    Thing o = {};
    o.x = x; o.z = z;
    o.kind = Kind::Rock;
    return o;
}
void cone(Thing& o, float apex, float slope, float low, float top) { o.cones[o.coneCount++] = {apex, slope, slope * slope, low, top, 0}; }
void blob(Thing& o, V center, float radius) { o.blobs[o.blobCount++] = {center, radius, radius * radius, 1 / radius, -100}; }
}

V moonAt(float hour) {
    float side = 0.588f + hour * 1.745f, up = 0.524f + 0.157f * sinf(3.1416f * clamp01(hour));
    return {cosf(side) * cosf(up), sinf(up), -sinf(side) * cosf(up)};
}

void moveMoon() {
    setLight(3);
    Light& l = forest.light;
    l.sun = moonAt(moon.hour);
    l.ambient = l.ambient * 0.5f; l.sunColor = l.sunColor * moon.light; l.beam = l.beam * (moon.light * 0.86f); // darker than in Ray Forest, so that the fire counts
    l.skyLow = l.skyLow * 0.5f; l.skyHigh = l.skyHigh * 0.6f;
    if (moon.dark > 0) {
        float left = 1 - 0.5f * moon.dark;
        l.ambient = l.ambient * left; l.skyLow = l.skyLow * (left * left); l.skyHigh = l.skyHigh * (left * left);
        l.mist *= 1 - 0.5f * moon.dark;
    }
    forest.saturation = 1.15f;
}

V shadePlace(float way) {
    float x = firePlace().x + (way > 0 ? 23 : -17);
    return {x, 0, riverCenter(x) + kPathOffset - 0.7f};
}

// Removes what keeps the moon from the ground where the Shadow falls at first.
static void openStage(V place) {
    V sun = moonAt(0);
    float flat = sqrtf(sun.x * sun.x + sun.z * sun.z), rise = sun.y / flat, dx = sun.x / flat, dz = sun.z / flat;
    int left = 0;
    for (int i = 0; i < forest.count; i++) {
        const Thing& o = forest.things[i];
        bool inWay = false;
        for (float back = 0; back <= kShadeTall / rise + 0.3f && !inWay; back += 0.4f) {
            float ox = near(o.x - place.x + dx * back), oz = near(o.z - place.z + dz * back), along = ox * dx + oz * dz, across = fabsf(ox * dz - oz * dx);
            inWay = across < o.reach + 0.55f && along > -o.reach - 0.3f && (along - o.reach) * rise < o.height;
        }
        if (!inWay) forest.things[left++] = o;
    }
    forest.count = left;
}

void placeStones() {
    openStage(shadePlace(1));
    openStage(shadePlace(-1));
    clearGrove();
    V sun = moonAt(kMoonAim);
    float flat = sqrtf(sun.x * sun.x + sun.z * sun.z), rise = sun.y / flat, dx = sun.x / flat, dz = sun.z / flat;
    float x = firePlace().x + kTile / 2;
    x -= kTile * floorf(x / kTile);
    stones.x = x;
    stones.end = {x, 0, riverCenter(x) + kPathOffset + 7.8f};
    V middle = stones.end + V{dx, 0, dz} * 1.8f;
    // A glade, open to the side where the moon has to stand.
    int left = 0;
    for (int i = 0; i < forest.count; i++) {
        const Thing& o = forest.things[i];
        float ox = near(o.x - middle.x), oz = near(o.z - middle.z), along = ox * dx + oz * dz, across = fabsf(ox * dz - oz * dx) - o.reach;
        bool close = sqrtf(ox * ox + oz * oz) - o.reach < 4.4f, inWay = along > 0 && across < 3.6f && (along - o.reach) * rise < o.height + 0.5f && o.height > 1;
        if (close || inWay) continue;
        forest.things[left++] = o;
    }
    forest.count = left;
    const float tall[3] = {1.05f, 1.85f, 2.75f}, wide[3] = {0.24f, 0.3f, 0.36f};
    for (int i = 0; i < 3; i++) {
        // The shadow of the top ends where the ray over it comes down: all three at the same point.
        float back = tall[i] / rise;
        Thing o = upright(stones.end.x + dx * back, stones.end.z + dz * back);
        float slope = wide[i] * 0.45f / tall[i], apex = wide[i] / slope, cap = slope * (apex - tall[i]);
        cone(o, apex, slope, 0, tall[i] - cap * 0.9f);
        blob(o, {0, tall[i] - cap, 0}, cap * 1.02f);
        o.height = tall[i] + 0.02f; o.reach = wide[i]; o.solid = wide[i] + 0.3f; o.tint = 0.3f * i;
        stones.stones[i] = &(forest.things[forest.count++] = o);
    }

    plantGrove();

    Thing& s = forest.things[kShadeThing] = upright(0, 0); // a person in a long coat
    cone(s, 20, 0.1f / 20, 0, 1.85f);
    cone(s, 3.6f, 0.103f, 0.1f, 1.62f);
    for (int i = 0; i < 4; i++) blob(s, {0, 0, 0}, i < 2 ? 0.17f : 0.1f); // shoulders and hands
    blob(s, {0, 1.95f, 0}, 0.165f);
    s.height = kShadeTall; s.reach = 0.46f;
}

bool moveShade() {
    static bool was = false;
    static V before = {0, 0, 0};
    static float turned = 0;
    Thing& s = forest.things[kShadeThing];
    s.x = shade.at.x - kTile * floorf(shade.at.x / kTile); s.z = shade.at.z - kTile * floorf(shade.at.z / kTile);
    V side = {cosf(shade.turn), 0, -sinf(shade.turn)};
    for (int i = 0; i < 4; i++) s.blobs[i].center = side * ((i & 1 ? -1 : 1) * (i < 2 ? 0.13f : 0.29f)) + V{0, i < 2 ? 1.55f : 0.95f, 0};
    V moved = shade.at - before;
    bool changed = shade.there != was || (shade.there && (dot(moved, moved) > 0 || turned != shade.turn));
    was = shade.there; before = shade.at; turned = shade.turn;
    return changed;
}
