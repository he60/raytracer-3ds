// The ray tracer of the forest. Every ray, shadow and reflection is computed by the processor.
#include <3ds.h>
#include "forest.h"
#include <string.h>
#include <algorithm>
#include "shading.h"
#ifdef EMBER // the game in ../ember, which has a campfire
#include "fire.h"
#include "stones.h"
#include "winter.h"
#endif

#ifdef AUTOTEST
int skip; // leaves out work, to time the rest: 1 all rays, 2 shadows
#endif

#ifdef EMBER
#ifdef AUTOTEST
uint32_t splitAt = 0x303030;
#else
constexpr uint32_t splitAt = 0x303030; // corners of a square may differ by this much before it is split
#endif
#endif

namespace {

#ifdef EMBER
constexpr float kViewDistance = 46; // the night hides the rest
#else
constexpr float kViewDistance = 54;
#endif
constexpr int kMaxSeen = 340, kMaxStrip = 90, kMaxTile = 40;
constexpr int kTileHeight = 16, kTiles = kHeight / kTileHeight;
constexpr int kSlices = 10;                       // steps of the air along a ray
constexpr int kNodeWidth = 8, kNodeHeight = 16;   // pixels between two such rays
#ifdef EMBER
#define kExactShadows forest.exact // the moon is weak; the fire gets these rays
#else
constexpr float kExactShadows = 9;                // farther, the map of sunbeams is good enough
#endif
#ifdef EMBER
#define MELTS(now, before) now // in Ember the snow can melt: season.snow between 0 and 1
#else
#define MELTS(now, before) before
#endif
constexpr float kSliceScale = 0.55f;   // slice k ends at k * k * kSliceScale meters

const struct { int first, min; } kSteps[kQualityCount] = {{8, 4}, {8, 2}, {4, 2}, {4, 1}, {1, 1}};

// A thing in front of the camera. Its position is in the same square as the eye, or next to it.
struct Box { int16_t x0, x1, y0, y1; }; // pixels
struct Seen {
    float x, z, reach, reach2, height, nearest;
    const Thing* thing;
    Box parts[kMaxCones + kMaxBlobs]; // where its cones and blobs can appear
};
struct View {
    Seen seen[kMaxSeen];
    int count;
    const Camera* camera;
    uint8_t order[kChunksPerEye]; // strips by the time they took in the last frame, longest first, so
    uint32_t cost[kChunksPerEye]; // that the cores finish together
} views[2];

// The world between two screen columns. Trees are tall, so their foot and their top are tested.
struct Slice {
    V eye, left, right;
    float size0, size1;
    Slice(const Camera& c, float x0, float x1) : eye(c.eye) {
        float s0 = columnAngle(c, x0), s1 = columnAngle(c, x1);
        left = c.right - c.forward * s0;
        right = c.forward * s1 - c.right;
        size0 = -sqrtf(1 + s0 * s0); size1 = -sqrtf(1 + s1 * s1);
    }
    bool touches(const Seen& s) const {
        float x = s.x - eye.x, z = s.z - eye.z;
        float below = -eye.y - 1 - s.height, above = s.height - eye.y; // "below" is the reflection in the river
        float l = x * left.x + z * left.z, r = x * right.x + z * right.z;
        return l + fmaxf(below * left.y, above * left.y) > s.reach * size0 &&
               r + fmaxf(below * right.y, above * right.y) > s.reach * size1;
    }
};

struct Hit {
    float t = kFar;
    const Thing* thing = nullptr;
    int part = 0;         // cones first, then blobs
    bool back = false;    // the far side of leaves, seen through a gap
    V n = {0, 1, 0}, local = {0, 0, 0};
    float ridge = 0;      // pines: 1 in the middle of a branch
};

// Where a ray meets a thing. p is relative to the foot of the thing. The ray only passes it between
// the heights "from" and "to", which usually leaves one or two levels of branches to test.
void meet(const Thing& o, V p, V d, Hit& hit, bool fine, float from, float to, uint32_t parts = ~0u) {
    // Straightening a leaning tree keeps rays straight, so only the ray has to change.
    p.x -= o.leanX * p.y; p.z -= o.leanZ * p.y;
    d.x -= o.leanX * d.y; d.z -= o.leanZ * d.y;
    if (o.coneCount) {
        float a = d.x * d.x + d.z * d.z, b = p.x * d.x + p.z * d.z, c = p.x * p.x + p.z * p.z;
        for (int i = 0; i < o.coneCount; i++) {
            const Cone& k = o.cones[i];
            if (!(parts >> i & 1) || k.low > to || k.top < from) continue;
            float h = k.apex - p.y, down = k.slope2 * d.y;
            float A = a - down * d.y, B = b + down * h, C = c - k.slope2 * h * h, disc = B * B - A * C;
            if (disc <= 0) continue;
            float s = sqrtf(disc), inv = 1 / A, t = (-B - s) * inv, t2 = (-B + s) * inv;
            if (t > t2) { float swap = t; t = t2; t2 = swap; }
            for (int side = 0; side < 2; side++, t = t2) {
                if (t >= hit.t) break;
                if (t < 0.02f) continue;
                float y = p.y + d.y * t;
                if (y < k.low || y > k.top) continue;
                float x = p.x + d.x * t, z = p.z + d.z * t, r = 1 / (k.slope * (k.apex - y));
                float cx = x * r, cz = z * r, ridge = 0;
                if (i > 0) { // branches: the lower edge is a star with 8 points, turned at each level
                    float c2 = cx * cx - cz * cz, s2 = 2 * cx * cz, c4 = c2 * c2 - s2 * s2, s4 = 2 * c2 * s2;
                    float c8 = c4 * c4 - s4 * s4;
                    if (i & 1) c8 = -c8;
                    ridge = 0.35f + 0.33f * c8 + 0.32f * c8 * c8; // 0..1, long and short points in turn
                    if (fine) ridge += (noise((x - z) * 17, (x + z) * 17 + i * 31) - 0.5f) * 0.9f;
                    if (y < k.low + k.notch * (1 - ridge)) continue;
                }
                hit.t = t; hit.thing = &o; hit.part = i; hit.back = side; hit.ridge = ridge;
                hit.n = {cx, k.slope, cz};
                hit.local = {x, y, z};
                break;
            }
        }
    }
    float length2 = o.blobCount ? dot(d, d) : 1; // straightening changed it a little
#ifndef EMBER
    bool frost = forest.season.snow > 0 && o.kind == Kind::Birch; // only twigs are left
#endif
    for (int i = 0; i < o.blobCount; i++) {
        const Blob& ball = o.blobs[i];
        if (!(parts >> (o.coneCount + i) & 1) || ball.center.y - ball.radius > to || ball.center.y + ball.radius < from) continue;
        V oc = ball.center - p;
        float b = dot(oc, d), disc = b * b - length2 * (dot(oc, oc) - ball.radius2);
        if (disc <= 0) continue;
        float s = sqrtf(disc), inv = 1 / length2, t = (b - s) * inv;
        for (int side = 0; side < 2; side++, t = (b + s) * inv) {
            if (t >= hit.t) break;
            if (t < 0.02f) continue;
            V q = p + d * t;
            if (q.y < ball.low) continue;
            V n = (q - ball.center) * ball.invRadius;
            if (o.kind == Kind::Birch || o.kind == Kind::Bush) { // gaps between leaves
                float size = !fine ? 15 : o.kind == Kind::Birch ? 30 : 20;
                float leaf = noise((n.x + n.y * 0.6f) * size + i * 37, (n.z - n.y * 0.7f) * size) * 2.2f - 0.6f;
                float edge = fabsf(dot(d, n));
                if (leaf + edge * MELTS(0.95f - (o.kind == Kind::Birch ? 0.45f * forest.season.snow : 0), (frost ? 0.5f : 0.95f)) < (side ? 0.5f : 0.8f)) continue;
            }
            hit.t = t; hit.thing = &o; hit.part = o.coneCount + i; hit.back = side;
            hit.n = n; hit.local = q;
            break;
        }
    }
}

// Quick test against the upright cylinder around a thing. ox, oz: from the thing to the ray's start.
inline bool nearThing(float ox, float oy, float oz, V d, float flat2, float invFlat2, float reach, float reach2, float height,
                      float& from, float& to) {
    float cross = ox * d.z - oz * d.x;
    float gap = reach2 * flat2 - cross * cross;
    if (gap < 0) return false;
    float along = -(ox * d.x + oz * d.z);
    if (along < 0 && ox * ox + oz * oz > reach2) return false;
    float middle = oy + d.y * along * invFlat2; // height where the ray is closest
    float spread = fabsf(d.y) * reach * invFlat2; // the ray is nearly level, so this is a bit too much
    from = middle - spread; to = middle + spread;
    return from < height && to > -0.5f;
}

// Light left after the trees between p and the sun. Leaves take away more light the longer the
// way through them, which gives soft edges with a single ray. Also finds the highest obstacle.
template <bool findTop> float throughTrees(V p, float* top) {
    const Forest& f = forest;
#ifdef EMBER
    V sun = findTop ? f.slides[(f.shaftShown + 1) % 3].sun : f.light.sun;
    const Grid& towardSun = findTop ? f.mapGrid : f.towardSun;
#else
    V sun = f.light.sun;
    const Grid& towardSun = f.towardSun;
#endif
    float invUp = 1 / sun.y, drop = p.y * invUp;
    float qx = p.x - sun.x * drop, qz = p.z - sun.z * drop; // where this ray would reach the ground
    float moveX = whole(qx * (1 / kTile)) * kTile, moveZ = whole(qz * (1 / kTile)) * kTile;
    qx -= moveX; qz -= moveZ;
    p.x -= moveX; p.z -= moveZ;
    int cell = ((int)(qz * (1 / kCell)) & (kGrid - 1)) * kGrid + ((int)(qx * (1 / kCell)) & (kGrid - 1));
    const Entry* entry = towardSun.entries[cell];
    float flat2 = sun.x * sun.x + sun.z * sun.z, light = 1, density = -1;
    float perFlat2 = 1 / flat2, rise = sun.y * sqrtf(perFlat2); // height gained per meter on the ground
    for (int left = towardSun.counts[cell]; left > 0; left--, entry++) {
        const Thing& o = f.things[entry->thing];
        if (p.y >= o.height) continue;
        V l = {p.x - o.x - entry->shiftX * kTile, p.y, p.z - o.z - entry->shiftZ * kTile};
        float cross = l.x * sun.z - l.z * sun.x;
        if (cross * cross > o.reach * o.reach * flat2) continue;
        float middle = l.y - (l.x * sun.x + l.z * sun.z) * perFlat2 * sun.y, spread = rise * o.reach;
        float from = middle - spread, to = middle + spread;
        if (to < l.y || from > o.height) continue;
        l.x -= o.leanX * l.y; l.z -= o.leanZ * l.y;
        V d = {sun.x - o.leanX * sun.y, sun.y, sun.z - o.leanZ * sun.y};
        if (density < 0) density = findTop ? 1 : 0.15f + 2.6f * noise(qx * 6, qz * 6 + f.time * 0.12f);
        auto block = [&](float from, float to, float thickness) {
            if (from < 0.03f) from = 0.03f;
            if (to <= from) return;
#ifdef EMBER
            if (isIce(&o)) { if (!findTop) light *= 0.72f; return; }
#endif
            if (findTop) { if (to - from > 0.3f && to * sun.y + p.y > *top) *top = to * sun.y + p.y; }
            else light *= 1 - clamp01((to - from) * thickness);
        };
        if (o.coneCount) {
            float a = d.x * d.x + d.z * d.z, b = l.x * d.x + l.z * d.z, c = l.x * l.x + l.z * l.z;
            for (int i = 0; i < o.coneCount; i++) {
                const Cone& k = o.cones[i];
                if (l.y >= k.top || k.low > to || k.top < from) continue;
                float h = k.apex - l.y, down = k.slope2 * d.y;
                float A = a - down * d.y, B = b + down * h, C = c - k.slope2 * h * h, disc = B * B - A * C;
                if (disc <= 0) continue;
                float s = sqrtf(disc), inv = 1 / A, t0 = (-B - s) * inv, t1 = (-B + s) * inv;
                if (A < 0) { t1 = t0 < t1 ? t0 : t1; t0 = 0; } // steeper than the cone: comes from inside
                float low = (k.low + k.notch * 0.5f - l.y) * invUp, high = (k.top - l.y) * invUp;
                block(t0 > low ? t0 : low, t1 < high ? t1 : high, i ? density : 7);
            }
        }
        float length2 = o.blobCount ? dot(d, d) : 1;
        for (int i = 0; i < o.blobCount; i++) {
            const Blob& ball = o.blobs[i];
            if (ball.center.y - ball.radius > to || ball.center.y + ball.radius < from) continue;
            V oc = ball.center - l;
            float b = dot(oc, d), disc = b * b - length2 * (dot(oc, oc) - ball.radius2);
            if (disc <= 0) continue;
            float s = sqrtf(disc), inv = 1 / length2;
            block((b - s) * inv, (b + s) * inv, o.kind <= Kind::Bush ? density : 5);
        }
        if (!findTop && light < 0.02f) return 0;
    }
    return light;
}

// Light scattered by the air between the eye and each slice, and how much gets through.
struct Air {
    float ambient, sun, through;
#ifdef EMBER
    float fire;
#endif
};

// The part of the sunbeam map around a point, 0..1.
#ifdef EMBER
inline float beamIn(int which, float x, float y, float z, float slideX, float slideZ) {
    const uint8_t* map = forest.shafts[which];
    const Forest::Slide& slide = forest.slides[which];
#else
inline float beamAt(const uint8_t* map, float x, float y, float z, float slideX, float slideZ) {
#endif
    constexpr float scale = kShaft / kTile;
#ifdef EMBER
    float mx = (x - slideX * y) * scale + 1024, mz = (z - slideZ * y) * scale + 1024;
    if (slide.slipX != 0 || slide.slipZ != 0) {
        int tall = slide.lift[((int)(mz + 0.5f) & (kShaft - 1)) * kShaft + ((int)(mx + 0.5f) & (kShaft - 1))];
        mx += slide.slipX * tall; mz += slide.slipZ * tall;
    }
    int ix = (int)(mx * 16), iz = (int)(mz * 16);
#else
    int ix = (int)(((x - slideX * y) * scale + 1024) * 16), iz = (int)(((z - slideZ * y) * scale + 1024) * 16);
#endif
    int fx = ix & 15, fz = iz & 15, h = (int)(y * 16);
    ix = ix >> 4 & (kShaft - 1); iz = iz >> 4 & (kShaft - 1);
    int jx = (ix + 1) & (kShaft - 1);
    const uint8_t *a = map + iz * kShaft, *b = map + ((iz + 1) & (kShaft - 1)) * kShaft;
    int sum = 0;
#ifdef EMBER // soft, or near trunks show the steps of the map
    auto lit = [&](int top) { int v = h - top + 6; return v < 0 ? 0 : v > 12 ? 12 : v; };
    sum = lit(a[ix]) * (16 - fx) * (16 - fz) + lit(a[jx]) * fx * (16 - fz) + lit(b[ix]) * (16 - fx) * fz + lit(b[jx]) * fx * fz;
    return sum * (1.0f / (256 * 12));
#endif
    if (a[ix] <= h) sum += (16 - fx) * (16 - fz);
    if (a[jx] <= h) sum += fx * (16 - fz);
    if (b[ix] <= h) sum += (16 - fx) * fz;
    if (b[jx] <= h) sum += fx * fz;
    return sum * (1.0f / 256);
}

#ifdef EMBER
inline float beamAt(const uint8_t*, float x, float y, float z, float slideX, float slideZ) {
    float lit = beamIn(forest.shaftShown, x, y, z, slideX, slideZ);
    if (forest.arrived < 1) lit = lit * forest.arrived + (1 - forest.arrived) * beamIn((forest.shaftShown + 2) % 3, x, y, z, slideX, slideZ);
    return lit;
}
#endif

#ifdef EMBER
// Twice a base-2 logarithm with 7 bits after the point, straight between powers of 2.
inline int level2(float v) {
    int32_t bits;
    memcpy(&bits, &v, 4);
    return (bits >> 16) - (127 << 7);
}
inline Skin skinAt(SkinKind kind, float u, float v, int level) {
    return {(uint16_t)(int)(v * 256), (uint16_t)(int)(u * 256), (uint16_t)(level < 0 ? 0 : level > kSkinNone ? kSkinNone : level), kind};
}
constexpr Skin kPlain = {0, 0, kSkinNone, 0};
Skin borderSkins[2][kChunksPerEye + 1][kHeight + 1];
#endif

struct Tracer {
    Worker& w;
    V eye;
    float footprint;      // size of a traced point at distance 1
    bool fullReflections; // with their own shadows
#ifdef EMBER
    mutable bool reflected = false; // the point being lit is seen in the river
#endif
    int count = 0;
    const Seen* strip[kMaxStrip]; // for reflections in the river
    struct Item { const Seen* seen; uint32_t parts; };
    uint8_t tileCounts[kTiles];
    Item tiles[kTiles][kMaxTile]; // what can be seen in each piece of the strip, nearest first
    Air air[kChunkWidth / kNodeWidth + 1][kHeight / kNodeHeight + 1][kSlices + 1];

    void prepare(const View& view, const Camera& c, int x0) {
        memset(tileCounts, 0, sizeof tileCounts);
        Slice slice(c, x0, x0 + kChunkWidth + 1);
        for (int i = 0; i < view.count; i++) {
            if (!slice.touches(view.seen[i])) continue;
            if (count == kMaxStrip) { __atomic_fetch_add(&forest.dropped, 1, __ATOMIC_RELAXED); break; }
            const Seen& s = view.seen[i];
            strip[count++] = &s;
            int parts = s.thing->coneCount + s.thing->blobCount;
            uint32_t masks[kTiles] = {};
            int lowest = kTiles, highest = -1;
            for (int j = 0; j < parts; j++) {
                const Box& b = s.parts[j];
                if (b.x1 < x0 || b.x0 > x0 + kChunkWidth || b.y1 < 0 || b.y0 > kHeight) continue;
                int from = b.y0 <= 0 ? 0 : b.y0 / kTileHeight, to = b.y1 / kTileHeight;
                if (from > 0 && b.y0 % kTileHeight == 0) from--; // tiles share their edges
                if (to >= kTiles) to = kTiles - 1;
                for (int k = from; k <= to; k++) masks[k] |= 1u << j;
                if (from < lowest) lowest = from;
                if (to > highest) highest = to;
            }
            for (int k = lowest; k <= highest; k++) {
                if (!masks[k]) continue;
                if (tileCounts[k] == kMaxTile) { __atomic_fetch_add(&forest.dropped, 1, __ATOMIC_RELAXED); continue; }
                tiles[k][tileCounts[k]++] = {&s, masks[k]};
            }
        }
        const Light& light = forest.light;
        const uint8_t* map = forest.shafts[forest.shaftShown];
        float slideX = light.sun.x / light.sun.y, slideZ = light.sun.z / light.sun.y;
        for (int i = 0; i <= kChunkWidth / kNodeWidth; i++) {
            float sx = columnAngle(c, x0 + i * kNodeWidth);
            V column = c.forward + c.right * sx;
            for (int j = 0; j <= kHeight / kNodeHeight; j++) {
                float sy = (j * kNodeHeight - kHeight / 2) * kPixel;
                V d = (column + c.up * sy) * (1 / sqrtf(1 + sx * sx + sy * sy));
                float g = 0.5f + 0.5f * dot(d, light.sun), g2 = g * g, g4 = g2 * g2;
                float glow = 0.25f + 0.55f * g4 + 1.9f * g4 * g4 * g4 * g4; // haze shines towards the sun
                Air* out = air[i][j];
                Air sum = {0, 0, 1}; // the rest is 0
#ifdef EMBER
                FireGlow burning(eye, d);
#endif
                out[0] = sum;
                float t = 0;
                for (int k = 1; k <= kSlices; k++) {
                    int parts = k < 6 ? 1 : 2;
                    float step = (2 * k - 1) * kSliceScale / parts;
                    for (int i = 0; i < parts; i++) {
                        float at = t + step * 0.5f, y = eye.y + d.y * at;
#ifdef EMBER
                        float shine = fire.power * fire.direct > 0 ? burning.step(t, t + step) : 0;
#endif
                        t += step;
                        if (y < 0) y = -y; // the rest of the way after the river's mirror
                        if (y > 15) continue; // clear air
                        float m = y < 5 ? 1 - y * 0.2f : 0;
                        float amount = (light.haze * (1 - y * (1 / 15.0f)) + light.mist * m * m) * step;
                        float lost = sum.through * amount / (1 + amount);
                        sum.through -= lost;
#ifdef EMBER
                        sum.fire += lost * shine;
#endif
                        sum.ambient += lost;
                        sum.sun += lost * glow * beamAt(map, eye.x + d.x * at, y, eye.z + d.z * at, slideX, slideZ);
                    }
                    out[k] = sum;
                }
            }
        }
    }

    Air airAt(int x, int y, float t) const {
        float at = sqrtf(t * (1 / kSliceScale));
        int k = (int)at;
        float f = at - k;
        if (t > kSlices * kSlices * kSliceScale - 0.01f) { k = kSlices - 1; f = 1; }
        int i = x / kNodeWidth, j = y / kNodeHeight;
        if (i == kChunkWidth / kNodeWidth) i--;
        if (j == kHeight / kNodeHeight) j--;
        float fx = (x - i * kNodeWidth) * (1.0f / kNodeWidth), fy = (y - j * kNodeHeight) * (1.0f / kNodeHeight);
        const Air *a = &air[i][j][k], *b = &air[i + 1][j][k], *c = &air[i][j + 1][k], *d = &air[i + 1][j + 1][k];
        float wb = fx * (1 - fy), wa = 1 - fx - fy + fx * fy, wc = fy * (1 - fx), wd = fx * fy, g = 1 - f;
        auto blend = [&](float Air::*v) {
            return (a[0].*v * wa + b[0].*v * wb + c[0].*v * wc + d[0].*v * wd) * g +
                   (a[1].*v * wa + b[1].*v * wb + c[1].*v * wc + d[1].*v * wd) * f;
        };
        return {blend(&Air::ambient), blend(&Air::sun), blend(&Air::through)
#ifdef EMBER
                , blend(&Air::fire)
#endif
        };
    }
    V veil(const Air& a) const {
        V c = forest.light.skyLow * (a.ambient * 0.5f) + forest.light.beam * a.sun;
#ifdef EMBER
        c = c + fire.color * (a.fire * 0.11f * fire.direct);
#endif
        return c;
    }

    V sky(V d) const {
        const Light& l = forest.light;
        float h = clamp01(d.y * 1.3f);
        V c = mix(l.skyLow, l.skyHigh, h * (2 - h));
        if (d.y > 0.08f) { // clouds
            float scale = 5 / (d.y + 0.12f), n = noise(d.x * scale + forest.time * 0.1f, d.z * scale) - 0.52f;
            if (n > 0) c = c + (l.skyLow + l.sunColor * 0.12f) * (n * 1.5f * (d.y < 0.3f ? (d.y - 0.08f) * 4.5f : 1));
        }
        float g = dot(d, l.sun);
        if (g > 0.7f) {
            float g2 = g * g, g4 = g2 * g2, g8 = g4 * g4, g16 = g8 * g8, g64 = g16 * g16 * g16 * g16;
            float g256 = g64 * g64 * g64 * g64;
            c = c + l.sunColor * (g16 * 0.1f + g256 * 0.5f + (g > 0.9985f ? 4.0f : 0));
        }
        return c;
    }

    // Beyond the last traced trees: a ragged line of tree tops.
    V distance(V d, uint32_t& id) const {
        id = 1;
        if (d.y > 0.24f || d.y < -0.4f) return sky(d);
        float side = d.x / (fabsf(d.x) + fabsf(d.z)); // changes steadily with the direction
        float tops = 0.09f + 0.13f * noise(side * 60 + (d.z > 0 ? 40 : 0), 9);
        float cover = clamp01((tops - d.y) * 40);
        if (cover <= 0) return sky(d);
        if (cover >= 1) id = 4;
        return mix(sky(d), forest.season.pineDark * forest.light.ambient, cover);
    }

#ifdef EMBER
    // Squared distance to the middle of the ashes between the stones.
    static float ashAway2(V p) {
        float x = p.x - fire.place.x, z = p.z - fire.place.z;
        x -= kTile * floorf(x * (1 / kTile) + 0.5f); z -= kTile * floorf(z * (1 / kTile) + 0.5f);
        return x * x + z * z;
    }
#endif
    V smallLights(V p, V n, V d, float wrap, float glow, float bump) const { // and the fire
#ifdef EMBER
        V sum = {0, 0, 0};
        float share = reflected ? fire.mirrored : fire.direct;
        if (share > 0) sum = fireLight(fire, p + n * 0.04f, n, d, wrap, glow, bump, w.rays) * share;
        if (torch.power > 0) sum = sum + fireLight(torch, p + n * 0.04f, n, d, wrap, glow, bump, w.rays);
#else
        V sum = {0, 0, 0};
#endif
        for (int i = 0; i < forest.lampCount; i++) {
            V to = forest.lamps[i].position - p;
            float d2 = dot(to, to);
            if (d2 > 9) continue;
            float facing = dot(to, n) + 0.3f;
            if (facing > 0) sum = sum + forest.lamps[i].color * (facing * (1 - d2 * (1 / 9.0f)) / (0.15f + d2 * 2.5f));
        }
        return sum;
    }

    // Color of the ground and of the river bed, without the air in front.
    V groundColor(V p, float t, float bank, bool shadows) const {
        const Season& s = forest.season;
        const Light& l = forest.light;
        float broad = noise(p.x * 2, p.z * 2), detail = 0.5f, size = t * footprint * 14;
        float keep = clamp01(1.6f - size * 0.6f); // details smaller than a traced point fade out
        if (keep > 0) detail += (noise(p.x * 14, p.z * 14) - 0.5f) * keep;
        float path = clamp01(1.5f - pathDistance(p.x, p.z) - (broad - 0.5f) * 1.6f);
        V c = mix(s.moss, s.earth, clamp01(fmaxf(path, broad * 2.4f - 1)));
        float litter = clamp01((detail - 0.53f) * 7) * s.litterAmount * (1 - path * 0.6f);
        c = mix(c, s.litter, litter);
        c = c * (0.45f + 1.1f * detail);
#ifdef EMBER
        float ash2 = ashAway2(p);
        if (ash2 < 0.36f) c = mix(V{0.1f, 0.095f, 0.09f} * (0.5f + detail), c, clamp01(ash2 * 9 - 2.2f));
#endif
        if (s.snow > 0) c = mix(c, {0.55f, 0.61f, 0.7f}, clamp01(1.15f - path * 0.35f + (detail - broad) * 0.8f MELTS(- (1 - s.snow) * 1.9f, )));
        if (bank < 0.35f) c = c * (0.45f + 1.57f * fmaxf(bank, 0)); // wet
        V n = {0, 1, 0};
#ifdef EMBER
        if (s.snow > 0) {
            if (t < 16) {
                c = c * (1 - 0.55f * s.snow * printAt(p, n));
                if (s.snow < 1) n = normalize(mix({0, 1, 0}, n, s.snow));
            }
            float x = p.x - winter.ice.x, z = p.z - winter.ice.z;
            if (winter.level < 1 && winter.thawed && t < 20) { // the snow around the ice is gone too
                x -= kTile * floorf(x * (1 / kTile) + 0.5f); z -= kTile * floorf(z * (1 / kTile) + 0.5f);
                float away = sqrtf(x * x + z * z) + (noise(p.x * 3, p.z * 3 + 40) - 0.5f) * 1.5f + (detail - 0.5f) * 0.5f, wide = 1.05f * (1 - winter.level);
                if (away < wide + 0.5f) c = mix(V{0.05f, 0.055f, 0.05f} * (0.5f + detail), c, clamp01((away - wide) * 2.5f + (1 - s.snow) * 3));
            }
        }
        float sun = fmaxf(dot(n, l.sun), 0) * shine(p, t, shadows, 0);
#else
        float sun = l.sun.y * shine(p, t, shadows, 0);
#endif
        float bump = 0;
        return c * (l.ambient * (0.75f + 0.25f * sun) + l.sunColor * sun + smallLights(p, n, n, 0.32f, 0, bump));
    }

    // How much sun reaches p. "bias": meters that the map may be wrong by, inside a tree.
    float shine(V p, float t, bool shadows, float bias) const {
        auto fromMap = [&] {
            const V& sun = forest.light.sun;
            float invUp = 1 / sun.y;
            return beamAt(forest.shafts[forest.shaftShown], p.x, p.y + bias, p.z, sun.x * invUp, sun.z * invUp);
        };
        if (!shadows || t >= kExactShadows) return fromMap();
#ifdef AUTOTEST
        if (skip & 2) return 1;
#endif
        w.rays++;
#ifdef EMBER // one kind fades into the other, or a circle would follow the walker
        if (t > kExactShadows - 1) return throughTrees<false>(p, nullptr) * (kExactShadows - t) + fromMap() * (1 - kExactShadows + t);
#endif
        return throughTrees<false>(p, nullptr);
    }

#ifdef EMBER
    // Ice: flat sides that mirror the sky, and a look into it, bent towards the middle, where the ember is.
    V iceColor(const Hit& h, V p, V d, float t, bool shadows) const {
        const Light& l = forest.light;
        float side = (floorf(turnOf(h.n.x, h.n.z) * 1.5f + h.thing->tint) + 0.5f - h.thing->tint) * (1 / 1.5f);
        float ridge = (turnOf(h.n.x, h.n.z) * 1.5f + h.thing->tint), corner = ridge - floorf(ridge);
        corner = clamp01(1 - fminf(corner, 1 - corner) * 9);
        if (side < 0) side += 4;
        float z = side < 2 ? side - 1 : 3 - side, x = (1 - fabsf(z)) * (side < 2 ? 1 : -1);
        V n = normalize({x, 0.2f * sqrtf(x * x + z * z), z}), into = normalize(d - n * 0.5f);
        float depth = 0.5f + 0.5f * clamp01(-dot(d, n));
        float veins = noise((h.local.x + into.x * 0.2f) * 11 + h.local.y * 5, (h.local.z + into.z * 0.2f) * 11 - h.local.y * 8 + h.thing->tint * 90);
        float crack = clamp01(1 - fabsf(veins - 0.5f) * 14), cloudy = clamp01(veins * 2.6f - 0.8f);
        float moon = shine(p + n * 0.05f, t, shadows, 0.5f), facing = fmaxf(dot(n, l.sun), 0);
        V light = l.ambient * 1.2f + l.sunColor * (moon * (0.3f + 0.7f * facing)) + smallLights(p, n, d, 0.3f, 0.3f, 0) * V{0.22f, 0.36f, 0.6f};
        V c = mix(V{0.03f, 0.14f, 0.24f}, V{0.3f, 0.55f, 0.68f}, clamp01(cloudy * depth * 0.5f + crack * 0.6f + corner * 0.7f)) * light + V{0.004f, 0.014f, 0.024f};
        V mirrored = d - n * (2 * dot(d, n));
        float edge = clamp01(1 + dot(d, n)), shining = fmaxf(dot(mirrored, l.sun), 0);
        shining *= shining; shining *= shining; shining *= shining;
        c = c + sky({mirrored.x, fabsf(mirrored.y), mirrored.z}) * (0.05f + 0.7f * edge * edge * edge) + l.sunColor * (moon * shining * shining * 0.6f);
        if (coal.light > 0) {
            V to = {coal.at.x - p.x, coal.at.y - p.y, coal.at.z - p.z};
            to.x -= kTile * floorf(to.x * (1 / kTile) + 0.5f); to.z -= kTile * floorf(to.z * (1 / kTile) + 0.5f);
            V off = to - into * fmaxf(dot(to, into), 0);
            c = c + coal.color * (coal.light * (0.013f / (dot(off, off) + 0.006f)) * (0.3f + 0.8f * cloudy + 0.8f * crack + 0.5f * corner));
        }
        return h.local.y < 0.09f ? mix(V{0.55f, 0.61f, 0.7f} * light, c, clamp01(h.local.y * 11 + (veins - 0.5f))) : c;
    }
#endif

    V thingColor(const Hit& h, V p, V d, float t, bool shadows, bool mirrors) const {
        const Thing& o = *h.thing;
#ifdef EMBER
        if (isIce(&o)) return iceColor(h, p, d, t, shadows);
#endif
        const Season& s = forest.season;
        const Light& l = forest.light;
        V n = h.n, c;
        float glow = 0, wrap = 0, open = 1; // light through leaves, around corners, and from the sky
        bool trunk = h.part < o.coneCount && (h.part == 0 || o.kind != Kind::Pine);
#ifdef EMBER
        trunk = trunk && o.kind != Kind::Rock; // standing stones
#endif
        float keep = clamp01(1.5f - t * footprint * 9);
        if (o.kind == Kind::Orb) {
            V r = d - n * (2 * dot(d, n));
            float f = clamp01(1 + dot(d, n));
            V seen = mirrors ? traceAnywhere(p + n * 0.01f, r) : sky(r);
            return seen * mix({0.86f, 0.88f, 0.92f}, {1, 1, 1}, f * f * f);
        }
        if (trunk) {
#ifdef EMBER
            if (o.kind != Kind::Birch) keep = 0; // the pattern does this now
#endif
            float bark = keep > 0 ? noise((h.local.x + h.local.z) * 40 + o.tint * 99, h.local.y * (o.kind == Kind::Birch ? 26 : 5)) : 0.5f;
            bark = 0.5f + (bark - 0.5f) * keep;
            if (o.kind == Kind::Birch) c = mix({0.5f, 0.47f, 0.4f}, {0.035f, 0.03f, 0.03f}, clamp01((0.42f - bark) * 9));
            else if (o.kind == Kind::Mushroom) c = {0.6f, 0.52f, 0.4f};
            else c = mix({0.05f, 0.032f, 0.022f}, {0.2f, 0.125f, 0.075f}, bark);
            open = 0.55f + 0.45f * clamp01(h.local.y * 1.5f);
#ifdef EMBER
            noteAt(&o, h.local, c);
#endif
            if (s.snow > 0 && bark > 0.55f && n.x < -0.2f) c = mix(c, {0.7f, 0.75f, 0.82f}, 0.7f MELTS(* s.snow, )); // blown on one side
        } else if (o.kind == Kind::Pine) {
            const Cone& k = o.cones[h.part];
            float out = (k.apex - h.local.y) / (k.apex - k.low); // 1 at the tips
            float needles = 0.5f;
            if (keep > 0) needles += (noise((h.local.x - h.local.z) * 11, h.local.y * 11 + o.tint * 99) - 0.5f) * keep;
            float bright = clamp01(out * 0.55f + h.ridge * 0.35f + (needles - 0.5f) * 2.2f - 0.1f);
            c = mix(s.pineDark, s.pineLight, bright) * (0.75f + 0.5f * o.tint);
            open = 0.25f + 0.75f * out * (0.4f + 0.6f * h.ridge);
            if (s.snow > 0) {
                float snow = clamp01((out * 0.6f + h.ridge * 0.5f + needles * 0.9f - 0.98f MELTS(- (1 - s.snow) * 1.6f, )) * 4);
                if (!h.back) c = mix(c, {0.55f, 0.61f, 0.7f}, snow);
            }
            n = V{n.x, n.y + 0.45f, n.z} * 0.8f;
            wrap = 0.3f; glow = 0.5f;
        } else if (o.kind == Kind::Rock) {
            float grain = 0.5f;
            if (keep > 0) grain += (noise(h.local.x * 16 + h.local.y * 9, h.local.z * 16 + o.tint * 99) - 0.5f) * keep;
            c = V{0.16f, 0.155f, 0.15f} * (0.5f + grain);
            float moss = clamp01((n.y + grain - 1.05f) * 4);
#ifdef EMBER
            c = mix(mix(c, s.moss, moss * (1 - s.snow)), {0.55f, 0.61f, 0.7f}, clamp01((n.y + grain - 0.9f - (1 - s.snow) * 1.6f) * 5));
#else
            c = s.snow > 0 ? mix(c, {0.55f, 0.61f, 0.7f}, clamp01((n.y + grain - 0.9f) * 5)) : mix(c, s.moss, moss);
#endif
#ifdef EMBER
            noteAt(&o, h.local, c);
#endif
        } else if (o.kind == Kind::Mushroom) {
            float spots = noise(n.x * 9 + o.tint * 99, n.z * 9);
            c = h.back ? V{0.4f, 0.32f, 0.22f} : spots > 0.6f ? V{0.75f, 0.7f, 0.6f} : V{0.55f, 0.03f, 0.015f};
        } else { // leaves of birches and bushes
            float leaves = 0.5f + 0.8f * (noise(h.local.x * 4 + o.tint * 99, h.local.z * 4 - h.local.y * 5) - 0.5f);
#ifdef EMBER
            keep = 0;
#endif
            if (keep > 0) leaves += (noise(h.local.x * 26 + h.local.y * 15 + o.tint * 99, h.local.z * 26 - h.local.y * 19) - 0.5f) * 1.5f * keep;
            leaves = clamp01(leaves);
            c = mix(s.leafA, s.leafB, clamp01(o.tint * 1.6f - 0.4f + (leaves - 0.5f)));
            if (o.kind == Kind::Bush) c = mix(c, s.pineLight, MELTS(0.65f * (1 - s.snow), (s.snow > 0 ? 0 : 0.65f)));
            c = c * (0.1f + 1.8f * leaves);
            open = 0.45f + 0.55f * clamp01(0.5f + 0.5f * n.y + (leaves - 0.5f));
            wrap = 0.35f; glow = 0.9f;
        }
        if (h.back) { n = n * -1; open *= 0.45f; }
        float facing = dot(n, l.sun), direct = facing * (1 - wrap) + wrap;
        if (direct < 0) direct = 0;
        if (glow > 0) {
            float g = dot(d, l.sun);
            if (g > 0) direct += glow * g * g; // leaves light up in front of the sun
        }
        if (direct > 0) direct *= shine(p + n * 0.04f, t, shadows, 0.5f);
        return c * (l.ambient * (open * (0.7f + 0.3f * n.y)) + l.sunColor * direct + smallLights(p, n, d, wrap * 0.4f, glow * 0.7f, 0));
    }

    // Any ray, walking from cell to cell. Only the mirror ball needs it.
    V traceAnywhere(V o, V d) const {
        w.rays++;
        Hit hit;
        float ground = d.y < -1e-3f ? -o.y / d.y : kFar, limit = ground < 32 ? ground : 32;
        hit.t = limit;
        float from, to;
        float flat2 = d.x * d.x + d.z * d.z + 1e-9f, invFlat2 = 1 / flat2;
        int cx = (int)floorf(o.x * (1 / kCell)), cz = (int)floorf(o.z * (1 / kCell));
        int stepX = d.x > 0 ? 1 : -1, stepZ = d.z > 0 ? 1 : -1;
        float perX = kCell / (fabsf(d.x) + 1e-9f), perZ = kCell / (fabsf(d.z) + 1e-9f);
        float nextX = ((d.x > 0 ? cx + 1 : cx) * kCell - o.x) / (fabsf(d.x) + 1e-9f) * stepX;
        float nextZ = ((d.z > 0 ? cz + 1 : cz) * kCell - o.z) / (fabsf(d.z) + 1e-9f) * stepZ;
        for (int i = 0; i < 40; i++) {
            int cell = (cz & (kGrid - 1)) * kGrid + (cx & (kGrid - 1));
            float baseX = (cx >> 5) * kTile, baseZ = (cz >> 5) * kTile;
            const Entry* e = forest.around.entries[cell];
            for (int left = forest.around.counts[cell]; left > 0; left--, e++) {
                const Thing& thing = forest.things[e->thing];
                if (thing.kind == Kind::Orb) continue;
                V l = {o.x - baseX - thing.x - e->shiftX * kTile, o.y, o.z - baseZ - thing.z - e->shiftZ * kTile};
                if (nearThing(l.x, l.y, l.z, d, flat2, invFlat2, thing.reach, thing.reach * thing.reach, thing.height, from, to))
                    meet(thing, l, d, hit, false, from, to);
            }
            float next = nextX < nextZ ? nextX : nextZ;
            if (hit.t <= next || o.y + d.y * next > 13) break;
            if (nextX < nextZ) { nextX += perX; cx += stepX; } else { nextZ += perZ; cz += stepZ; }
        }
        V c;
        uint32_t unused;
        float t = hit.t;
        if (hit.thing) c = thingColor(hit, o + d * t, d, t, fullReflections, false);
        else if (ground >= 32) { c = distance(d, unused); t = 32; if (d.y > 0.2f) return c; }
        else {
            V p = o + d * t;
            float bank = riverDistance(p.x, p.z);
            c = bank < 0 ? sky({d.x, -d.y, d.z}) * 0.4f : groundColor(p, t, bank, fullReflections);
        }
        float fog = t * 0.018f;
        return mix(c, forest.light.skyLow, fog / (1 + fog) * 0.8f);
    }

    // Nearest thing in this strip. "before": distance from the eye to o, for reflections.
    void closest(V o, V d, float before, Hit& hit) const {
        w.rays++;
        float flat2 = d.x * d.x + d.z * d.z, invFlat2 = 1 / flat2;
        for (int i = 0; i < count; i++) {
            const Seen& s = *strip[i];
            if (s.nearest > before + hit.t) break; // sorted: the others are farther
            float x = o.x - s.x, z = o.z - s.z, from, to;
            if (nearThing(x, o.y, z, d, flat2, invFlat2, s.reach, s.reach2, s.height, from, to))
                meet(*s.thing, {x, o.y, z}, d, hit, s.nearest * footprint < 0.05f, from, to);
        }
    }

    // Same for a ray from the eye through a point of the screen.
    __attribute__((flatten)) void closestSeen(V d, int y, Hit& hit) const {
        w.rays++;
        int tile = y / kTileHeight;
        if (tile == kTiles) tile--;
        float flat2 = d.x * d.x + d.z * d.z, invFlat2 = 1 / flat2;
        const Item* item = tiles[tile];
        for (int left = tileCounts[tile]; left > 0; left--, item++) {
            const Seen& s = *item->seen;
            if (s.nearest > hit.t) break;
            float x = eye.x - s.x, z = eye.z - s.z, from, to;
            if (nearThing(x, eye.y, z, d, flat2, invFlat2, s.reach, s.reach2, s.height, from, to))
                meet(*s.thing, {x, eye.y, z}, d, hit, s.nearest * footprint < 0.05f, from, to, item->parts);
        }
    }

#ifdef EMBER
    // The flames are drawn over what is behind them.
    V trace(int x, int y, V d, uint32_t& id, Skin& skin) const {
        float t;
        skin = kPlain;
        V c = traceForest(x, y, d, id, t, skin), f = flames(eye, d, t);
        if (f.x > 0.02f) { id = 6; skin = kPlain; c = c * (1 - (0.3f + 0.6f * forest.season.snow) * clamp01(f.x)) + f; }
        return c;
    }
#else
    V trace(int x, int y, V d, uint32_t& id) const { float t; return traceForest(x, y, d, id, t); }
#endif

#ifdef EMBER
    // The pattern on a thing. Returns which side of the square around it is used, as each has its own.
    int skinOf(const Hit& h, V d, float through, Skin& skin) const {
        const Thing& o = *h.thing;
        if (o.kind == Kind::Mushroom || isIce(&o)) return 0;
        float facing = fabsf(dot(h.n, d)), size = h.t * kPixel * kSkinScale;
        int level = level2(size * size / (facing + 0.1f)) + (int)((1 - through) * 700), face = 0;
        if (level >= kSkinNone) return 0;
        float u, v;
        SkinKind kind;
        if (h.part < o.coneCount) {
            V paper;
            if (h.part == 0 && noteAt(&o, h.local, paper)) return 5;
            bool trunk = h.part == 0 || o.kind != Kind::Pine;
            kind = !trunk ? kSkinNeedles : o.kind == Kind::Birch ? kSkinBirch : o.kind == Kind::Rock ? kSkinRock : kSkinBark;
            u = turnOf(h.n.x, h.n.z) * (trunk ? 64 : 64 * 6);
            v = h.local.y * (trunk ? kSkinScale : kSkinScale * 1.4f);
        } else {
            kind = o.kind == Kind::Rock ? kSkinRock : kSkinLeaves;
            float ax = fabsf(h.n.x), ay = fabsf(h.n.y), az = fabsf(h.n.z);
            face = ay >= ax && ay >= az ? 0 : ax > az ? 1 : 2;
            u = (face == 1 ? h.local.z : h.local.x) * kSkinScale;
            v = (face == 0 ? h.local.z : h.local.y) * kSkinScale;
        }
        if (forest.season.snow > 0 && (kind == kSkinNeedles || kind == kSkinLeaves)) { level += (int)(150 * forest.season.snow); if (level > kSkinNone) level = kSkinNone; } // covered
        skin = skinAt(kind, u, v, level);
        return face;
    }
#endif

#ifdef EMBER
    V traceForest(int x, int y, V d, uint32_t& id, float& reached, Skin& skin) const {
#else
    V traceForest(int x, int y, V d, uint32_t& id, float& reached) const {
#endif
        reached = kFar;
#ifdef AUTOTEST
        if (skip & 1) { id = 1; return {0, 0, 0}; }
#endif
        Hit hit;
        float ground = d.y < -1e-3f ? -eye.y / d.y : kFar;
        if (ground < kViewDistance) hit.t = ground;
        closestSeen(d, y, hit);
        if (hit.thing) {
            reached = hit.t;
            const Hit& h = hit;
            Air a = airAt(x, y, h.t);
            // Far things need no exact outline in thick air.
            id = a.through < 0.45f ? 4 : 8 + ((h.thing - forest.things) * 7 + (h.t < 10 ? h.part * 3 : 0)) % 240;
#ifdef EMBER
            int face = skinOf(h, d, a.through, skin);
            if (face && a.through >= 0.45f && h.t < 10) id = 8 + (id - 8 + face * 79) % 240;
#endif
            return thingColor(h, eye + d * h.t, d, h.t, true, true) * a.through + veil(a);
        }
        if (ground >= kViewDistance) {
            V c = distance(d, id);
            Air a = airAt(x, y, kFar);
            return c * a.through + veil(a);
        }
        V p = eye + d * ground;
        float bank = riverDistance(p.x, p.z);
        id = 2;
        if (bank < 0) {
            float t = (kWater - eye.y) / d.y;
            V q = eye + d * t;
            float edge = riverDistance(q.x, q.z);
            if (edge < 0) { id = 3; reached = t; return river(x, y, d, q, t, edge, id); }
            ground = t; p = q; bank = 0; // the side of the bank
            id = 5;
        }
        reached = ground;
        Air a = airAt(x, y, ground);
#ifdef EMBER
        float size = ground * kPixel * kSkinScale; // the ground is seen at a low angle: longer than wide
#ifdef EMBER
        bool fine = forest.season.snow > 0.5f || ashAway2(p) < 0.3f; // ash is as fine as snow
#else
        bool fine = forest.season.snow > 0;
#endif
        skin = skinAt(fine ? kSkinSnow : kSkinFloor, p.x * kSkinScale, p.z * kSkinScale,
                      level2(size * size * (0.6f + ground * 0.6f)) + (int)((1 - a.through) * 700));
#endif
        return groundColor(p, ground, bank, true) * a.through + veil(a);
    }

    V river(int x, int y, V d, V p, float t, float edge, uint32_t& id) const {
        const Light& l = forest.light;
        // Ripples only tilt the reflection up and down, as they mostly seem to do at low angles.
        // The reflected ray then stays in this strip and can use its list.
        float now = forest.time, calm = 1 / (1 + t * t * 0.006f);
        float wave = noise(p.x * 6 - now * 2.6f, p.z * 10) + noise(p.x * 8 - now * 3.7f, p.z * 14 + now * 1.1f) - 1;
        V r = {d.x, -d.y + wave * 0.16f * calm, d.z};
        if (r.y < 0.02f) r.y = 0.02f;
        r = normalize(r);
        Hit hit;
        closest(p, r, t, hit);
        Air near = airAt(x, y, t), far = airAt(x, y, hit.thing ? t + hit.t : kFar);
        V seen;
#ifdef EMBER
        reflected = true;
#endif
        if (hit.thing) seen = thingColor(hit, p + r * hit.t, r, t + hit.t, fullReflections, false);
        else { uint32_t unused; seen = distance(r, unused); }
#ifdef EMBER
        reflected = false;
        V burning = flames(p, r, hit.t);
        if (burning.x > 0.02f) { id = 7; seen = seen + burning; }
#endif
        float f = clamp01(1 + d.y); // more like a mirror at low angles
        f *= f;
        f = 0.1f + 0.9f * f * f;
        // Shallow water shows the bed.
        float depth = clamp01(-edge * 0.9f), light = shine(p, t, true, 0);
        V bed = mix(V{0.12f, 0.09f, 0.045f}, V{0.008f, 0.03f, 0.03f}, depth) * (0.55f + 0.9f * noise(p.x * 12, p.z * 12 + wave * 2));
        bed = bed * (l.ambient + l.sunColor * (0.6f * light));
        V c = bed * (near.through * (1 - f)) + veil(near) + (seen * far.through + veil(far) - veil(near)) * f;
        float foam = clamp01((edge + 0.16f) * 7) * clamp01(wave * 4 + 0.3f);
        return c + (l.ambient + l.sunColor * (0.5f * light)) * (foam * 0.35f * near.through);
    }
};

// Turns light into screen brightness: bright parts fade to white instead of being cut off.
// The table is indexed by the top bits of the number, which needs no conversion.
constexpr int kToneBase = (127 - 11) << 7, kToneCount = 15 << 7;
uint8_t tones[kToneCount];
inline uint32_t tone(float v) {
    int32_t bits;
    memcpy(&bits, &v, 4);
    int i = (bits >> 16) - kToneBase;
    return tones[i < 0 ? 0 : i >= kToneCount ? kToneCount - 1 : i];
}

inline uint32_t subBytes(uint32_t a, uint32_t b) { // saturating, four bytes at once
    uint32_t r;
    asm("uqsub8 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}
inline uint32_t difference(uint32_t a, uint32_t b) { return subBytes(a, b) | subBytes(b, a); }

// Same method as the demo's renderer: squares whose corners agree are interpolated.
struct Drawer {
    const Tracer& tracer;
    const Camera& cam;
    const Settings& set;
    int minStep, shift, rows;
    Sample *leftBorder, *rightBorder;
    uint32_t* fb;
    V columns[kChunkWidth + 1];
    float columnSize[kChunkWidth + 1];

#ifdef EMBER
    Skin* skinBorders; // of the left border; those of the right one follow
    Skin& skinSlot(int x, int y) {
        Skin* column = x == 0 ? skinBorders : x == kChunkWidth ? skinBorders + kHeight + 1 : tracer.w.skins + (x >> shift) * rows;
        return column[y >> shift];
    }
    static Skin halfway(Skin a, Skin b) {
        return {(uint16_t)(a.u + (int16_t)(b.u - a.u) / 2), (uint16_t)(a.v + (int16_t)(b.v - a.v) / 2), (uint16_t)((a.level + b.level) / 2), a.kind};
    }
    // Another thread can own the point on a border: its pattern must be there before its color.
    static void publish(Sample& p, Sample v) { __atomic_store_n(&p, v, __ATOMIC_RELEASE); }
    static Sample look(Sample& p) { return __atomic_load_n(&p, __ATOMIC_ACQUIRE); }
#endif

    Sample& slot(int x, int y) {
        Sample* column = x == 0 ? leftBorder : x == kChunkWidth ? rightBorder : tracer.w.grid + (x >> shift) * rows;
        return column[y >> shift];
    }
    Sample at(int x, int y) {
        Sample& p = slot(x, y);
#ifdef EMBER
        bool shared = !(x & (kChunkWidth - 1));
        Sample v = shared ? look(p) : p;
#else
        Sample v = p;
#endif
        if (!v) {
            float sy = (y + 0.5f - kHeight / 2) * kPixel;
            V d = (columns[x] + cam.up * sy) * (1 / sqrtf(columnSize[x] + sy * sy));
            uint32_t id;
#ifdef EMBER
            V c = tracer.trace(x, y, d, id, skinSlot(x, y));
#else
            V c = tracer.trace(x, y, d, id);
#endif
            float grey = c.x * 0.25f + c.y * 0.65f + c.z * 0.1f;
            c = V{grey, grey, grey} + (c - V{grey, grey, grey}) * forest.saturation;
#ifdef EMBER
            int dim = forest.dim; // after the tones, or white flames would turn transparent
            v = id << 24 | (tone(c.x) * dim >> 8) << 16 | (tone(c.y) * dim >> 8) << 8 | (tone(c.z) * dim >> 8);
#else
            v = id << 24 | tone(c.x) << 16 | tone(c.y) << 8 | tone(c.z);
#endif
#ifdef EMBER
            if (shared) publish(p, v); else
#endif
            p = v;
            tracer.w.pixels++;
        }
        return v;
    }

#ifdef EMBER
    static bool agree(Sample a, Sample b) { return !((a ^ b) >> 24) && !(subBytes(difference(a, b), splitAt) & 0xFFFFFF); }
#else
    static bool agree(Sample a, Sample b) { return !((a ^ b) >> 24) && !(difference(a, b) & 0xF0F0F0); }
#endif

    // The point halfway between two others: traced only when they differ. Both squares that share
    // this edge decide the same way, so they still fit together.
#ifdef EMBER
    Sample between(int x, int y, Sample a, Sample b, const Skin& from, const Skin& to) {
#else
    Sample between(int x, int y, Sample a, Sample b) {
#endif
        if (!agree(a, b)) return at(x, y);
        Sample& p = slot(x, y);
        Sample v = p;
#ifdef EMBER
        if (!v) {
            v = (a & b) + ((a ^ b) >> 1 & 0x7F7F7F);
            skinSlot(x, y) = halfway(from, to);
            publish(p, v);
        }
#else
        if (!v) p = v = (a & b) + ((a ^ b) >> 1 & 0x7F7F7F);
#endif
        return v;
    }

    // Fills a square from its corners when they agree, or splits it in four.
    void cell(int x, int y, int step, Sample a, Sample b, Sample c, Sample d) {
        if (step > minStep && !(agree(a, b) && agree(a, c) && agree(a, d) && agree(b, c))) {
            int h = step / 2;
#ifdef EMBER
            const Skin &sa = skinSlot(x, y), &sb = skinSlot(x + step, y), &sc = skinSlot(x, y + step), &sd = skinSlot(x + step, y + step);
            Sample left = between(x, y + h, a, c, sa, sc), right = between(x + step, y + h, b, d, sb, sd);
            Sample low = between(x + h, y, a, b, sa, sb), high = between(x + h, y + step, c, d, sc, sd), middle = at(x + h, y + h);
            if (h == 1) {
                uint32_t* out = fb + x * kHeight + y;
                out[0] = paint(a, sa); out[1] = paint(left, skinSlot(x, y + 1));
                out[kHeight] = paint(low, skinSlot(x + 1, y)); out[kHeight + 1] = paint(middle, skinSlot(x + 1, y + 1));
                return;
            }
#else
            Sample left = between(x, y + h, a, c), right = between(x + step, y + h, b, d);
            Sample low = between(x + h, y, a, b), high = between(x + h, y + step, c, d), middle = at(x + h, y + h);
            if (h == 1) { // pixels: only their first corner is shown
                uint32_t* out = fb + x * kHeight + y;
                out[0] = a << 8 | 0xFF; out[1] = left << 8 | 0xFF;
                out[kHeight] = low << 8 | 0xFF; out[kHeight + 1] = middle << 8 | 0xFF;
                return;
            }
#endif
            cell(x, y, h, a, low, left, middle);
            cell(x, y + h, h, left, middle, c, high);
            cell(x + h, y, h, low, b, middle, right);
            cell(x + h, y + h, h, middle, right, high, d);
            return;
        }
        uint32_t* out = fb + x * kHeight + y;
#ifdef EMBER
        if (step == 1) { *out = paint(a, skinSlot(x, y)); return; }
#ifdef AUTOTEST
        if (skip & 4) {} else
#endif
        if (!set.showRays && !(((a ^ b) | (a ^ c) | (a ^ d)) >> 24)) {
            const Skin &sa = skinSlot(x, y), &sb = skinSlot(x + step, y), &sc = skinSlot(x, y + step), &sd = skinSlot(x + step, y + step);
            if ((sa.level < kSkinNone || sb.level < kSkinNone || sc.level < kSkinNone || sd.level < kSkinNone) &&
                sa.kind == sb.kind && sa.kind == sc.kind && sa.kind == sd.kind) {
                if (step == 2) cover<1>(out, a, b, c, d, sa, sb, sc, sd);
                else if (step == 4) cover<2>(out, a, b, c, d, sa, sb, sc, sd);
                else cover<3>(out, a, b, c, d, sa, sb, sc, sd);
                return;
            }
        } else if (step == 2 && !set.showRays) { // an edge: the pattern goes on from the first corner
            const Skin& sa = skinSlot(x, y);
            if (sa.level < kSkinNone) {
                Skin sb = sa, sc = sa, sd = sa;
                int far = 512 << (sa.level >> 8);
                sb.v += far; sc.u += far; sd.u += far; sd.v += far;
                cover<1>(out, a, b, c, d, sa, sb, sc, sd);
                return;
            }
        }
#endif
        if (step == 1) { *out = a << 8 | 0xFF; return; }
        if (set.showRays) {
            for (int i = 0; i < step; i++)
                for (int j = 0; j < step; j++) out[i * kHeight + j] = ((i | j) ? a >> 2 & 0x3F3F3F : 0xFFFF00) << 8 | 0xFF;
        }
        else if (step == 2) fill<1>(out, a, b, c, d);
        else if (step == 4) fill<2>(out, a, b, c, d);
        else fill<3>(out, a, b, c, d);
    }

#ifdef EMBER
    // The pattern at a point, between two of its levels: brightness for red and blue in the low half, for green in the high one.
    static inline uint32_t pattern(const uint16_t* a, const uint16_t* b, uint32_t uv, int l, uint32_t part) {
        uint32_t p = a[(uv & 0xFFFF) >> (8 + l) << (8 - l) | uv >> (24 + l)], q = b[(uv & 0xFFFF) >> (9 + l) << (7 - l) | uv >> (25 + l)];
        p = (p | p << 8) & 0xFF00FF; q = (q | q << 8) & 0xFF00FF;
        return (p * (256 - part) + q * part) >> 8;
    }
    static inline uint32_t apply(uint32_t rb, uint32_t g, uint32_t m) {
        rb = rb * (m & 0xFF) >> 7 & 0x1FF01FF; g = g * (m >> 16) >> 7;
        asm("usat16 %0, #8, %1" : "=r"(rb) : "r"(rb));
        if (g > 255) g = 255;
        return rb << 8 | g << 16 | 0xFF;
    }
    static uint32_t paint(Sample a, const Skin& s) {
        if (s.level >= kSkinNone) return a << 8 | 0xFF;
        return apply(a & 0xFF00FF, a >> 8 & 0xFF, pattern(skinLevels[s.kind][s.level >> 8], skinLevels[s.kind][(s.level >> 8) + 1], (uint32_t)s.u << 16 | s.v, s.level >> 8, s.level & 255));
    }
    // Like "fill", with the pattern over it.
    template <int log> static void cover(uint32_t* out, Sample a, Sample b, Sample c, Sample d, const Skin& sa, const Skin& sb, const Skin& sc, const Skin& sd) {
        constexpr uint32_t M = 0xFF00FF;
        constexpr int size = 1 << log;
        const uint16_t* const* levels = skinLevels[sa.kind];
        uint32_t rbA = (a & M) << log, rbC = (c & M) << log, gA = (a >> 8 & 0xFF) << log, gC = (c >> 8 & 0xFF) << log;
        uint32_t rbAB = (b & M) - (a & M), rbCD = (d & M) - (c & M);
        uint32_t gAB = (b >> 8 & 0xFF) - (a >> 8 & 0xFF), gCD = (d >> 8 & 0xFF) - (c >> 8 & 0xFF);
        // Patterns repeat, so the short way from one corner to the next is the right one. u and v share one
        // number: what one spills into the other is far smaller than a texel.
        auto edge = [](uint16_t p, uint16_t q) { return (int)(int16_t)(q - p); };
        auto both = [](int u, int v) { return ((uint32_t)u << 16) + (uint32_t)v; };
        uint32_t uv = both(sa.u, sa.v), uvAB = both(edge(sa.u, sb.u) >> log, edge(sa.v, sb.v) >> log);
        uint32_t uvStep = both(edge(sa.u, sc.u) >> log, edge(sa.v, sc.v) >> log);
        uint32_t bend = both((edge(sb.u, sd.u) - edge(sa.u, sc.u)) >> 2 * log, (edge(sb.v, sd.v) - edge(sa.v, sc.v)) >> 2 * log);
        int level = (sa.level + sb.level + sc.level + sd.level) >> 2;
        const int l = level >> 8, part = level & 255;
        const uint16_t *near = levels[l], *far = levels[l + 1];
        for (int i = 0; i < size; i++, out += kHeight) {
            uint32_t rb = rbA << log, rbStep = rbC - rbA, g = gA << log, gStep = gC - gA, at = uv;
#pragma GCC unroll 8
            for (int j = 0; j < size; j++) {
                out[j] = apply(rb >> 2 * log & M, g >> 2 * log, pattern(near, far, at, l, part));
                rb += rbStep; g += gStep; at += uvStep;
            }
            rbA += rbAB; rbC += rbCD; gA += gAB; gC += gCD; uv += uvAB; uvStep += bend;
        }
    }
#endif


    // Red and blue share one number, green has its own; each step adds a constant.
    template <int log> static void fill(uint32_t* out, Sample a, Sample b, Sample c, Sample d) {
        constexpr uint32_t M = 0xFF00FF;
        constexpr int size = 1 << log;
        if (a == b && a == c && a == d) {
            for (int i = 0; i < size; i++, out += kHeight)
                for (int j = 0; j < size; j++) out[j] = a << 8 | 0xFF;
            return;
        }
        uint32_t rbA = (a & M) << log, rbC = (c & M) << log, gA = (a >> 8 & 0xFF) << log, gC = (c >> 8 & 0xFF) << log;
        uint32_t rbAB = (b & M) - (a & M), rbCD = (d & M) - (c & M);
        uint32_t gAB = (b >> 8 & 0xFF) - (a >> 8 & 0xFF), gCD = (d >> 8 & 0xFF) - (c >> 8 & 0xFF);
        for (int i = 0; i < size; i++, out += kHeight) {
            uint32_t rb = rbA << log, rbStep = rbC - rbA, g = gA << log, gStep = gC - gA;
#pragma GCC unroll 8
            for (int j = 0; j < size; j++) {
                out[j] = (rb >> 2 * log & M) << 8 | (g >> 2 * log) << 16 | 0xFF;
                rb += rbStep; g += gStep;
            }
            rbA += rbAB; rbC += rbCD; gA += gAB; gC += gCD;
        }
    }
};

} // namespace

#ifdef EMBER
float moonReaches(V p) { return throughTrees<false>(p, nullptr); }
#endif

float shadowTop(float x, float z) {
    float top = 0;
    throughTrees<true>({x, 0, z}, &top);
    return top;
}

void prepareTones() {
    for (int i = 0; i < kToneCount; i++) {
        int32_t bits = (i + kToneBase) << 16 | 0x8000;
        float v;
        memcpy(&v, &bits, 4);
        v *= 0.95f;
        v = v * (2.51f * v + 0.03f) / (v * (2.43f * v + 0.59f) + 0.14f);
        tones[i] = (uint8_t)(powf(clamp01(v), 1 / 2.2f) * 255 + 0.5f);
    }
}

Camera lookFrom(V eye, float yaw, float pitch, float eyeSide, float depth) {
    Camera c;
    float cp = cosf(pitch), sp = sinf(pitch), cy = cosf(yaw), sy = sinf(yaw);
    c.forward = {-sy * cp, -sp, -cy * cp};
    c.right = {cy, 0, -sy};
    c.up = {-sy * sp, cp, -cy * sp};
    constexpr float focus = 4; // meters to what appears at the depth of the screen
    c.shift = eyeSide * depth * 7 * kPixel;
    c.eye = eye + c.right * (c.shift * focus);
    return c;
}

// Where a part of a thing can appear: an upright cylinder around it, a little too large.
static Box boxOf(const Camera& c, V middle, float radius, float half) {
    float ahead = dot(middle, c.forward), side = dot(middle, c.right), up = dot(middle, c.up);
    float flat = sqrtf(c.forward.x * c.forward.x + c.forward.z * c.forward.z), tilt = fabsf(c.forward.y);
    float depth = radius * flat + half * tilt, tall = radius * tilt + half * flat;
    float near = ahead - depth, far = ahead + depth;
    if (far < 0) return {1, 0, -9, -9};
    if (near < 0.15f) return {-9, kWidth + 9, -9, kHeight + 9};
    near = 1 / (near * kPixel); far = 1 / (far * kPixel);
    auto pixel = [](float v) { return (int16_t)(v < -9 ? -9 : v > 999 ? 999 : v); };
    float l = side - radius, r = side + radius, b = up - tall, t = up + tall;
    float x = kWidth / 2 + c.shift / kPixel, y = kHeight / 2;
    return {pixel(x + l * (l < 0 ? near : far) - 2), pixel(x + r * (r > 0 ? near : far) + 2),
            pixel(y + b * (b < 0 ? near : far) - 2), pixel(y + t * (t > 0 ? near : far) + 2)};
}

void prepareView(int eye, const Camera& c) {
#ifdef EMBER
    forest.dim = (int)(powf(clamp01(forest.fade), 1 / 2.2f) * 256 + 0.5f);
#endif
    View& view = views[eye];
    view.count = 0;
    view.camera = &c;
    for (int i = 0; i < kChunksPerEye; i++) view.order[i] = i;
    std::sort(view.order, view.order + kChunksPerEye, [&](uint8_t a, uint8_t b) { return view.cost[a] > view.cost[b]; });
    Slice slice(c, 0, kWidth);
    // Sorted by distance; moving small keys is much cheaper than moving the whole records.
    struct Key { float nearest; uint16_t thing; int8_t shiftX, shiftZ; };
    static Key keys[kMaxSeen];
    for (int i = 0; i < forest.count; i++) {
        const Thing& o = forest.things[i];
        #ifdef EMBER
        constexpr float tiny = 20; // their shadows in the light of the fire can be seen from far
#else
        constexpr float tiny = 9;
#endif
        float limit = (o.kind == Kind::Mushroom ? tiny : o.height < 1.5f ? 28 : kViewDistance) + o.reach;
        for (int sx = -1; sx <= 1; sx++) {
            float x = o.x + sx * kTile - c.eye.x;
            if (fabsf(x) > limit) continue;
            for (int sz = -1; sz <= 1; sz++) {
                float z = o.z + sz * kTile - c.eye.z, d2 = x * x + z * z;
                if (d2 > limit * limit) continue;
                Seen s;
                s.x = x + c.eye.x; s.z = z + c.eye.z; s.reach = o.reach; s.height = o.height;
                if (!slice.touches(s)) continue;
                if (view.count == kMaxSeen) { forest.dropped++; continue; }
                keys[view.count++] = {sqrtf(d2) - o.reach, (uint16_t)i, (int8_t)sx, (int8_t)sz};
            }
        }
    }
    std::sort(keys, keys + view.count, [](const Key& a, const Key& b) { return a.nearest < b.nearest; });
    for (int i = 0; i < view.count; i++) {
        const Key& key = keys[i];
        const Thing& o = forest.things[key.thing];
        Seen& s = view.seen[i];
        s.x = o.x + key.shiftX * kTile; s.z = o.z + key.shiftZ * kTile;
        s.reach = o.reach; s.reach2 = o.reach * o.reach; s.height = o.height;
        s.nearest = key.nearest; s.thing = &o;
        float lean = fabsf(o.leanX) + fabsf(o.leanZ);
        auto box = [&](float x, float z, float low, float high, float radius) {
            float y = (low + high) * 0.5f, half = (high - low) * 0.5f;
            V middle = {s.x + x + o.leanX * y - c.eye.x, y - c.eye.y, s.z + z + o.leanZ * y - c.eye.z};
            return boxOf(c, middle, radius + lean * half, half);
        };
        for (int j = 0; j < o.coneCount; j++) {
            const Cone& k = o.cones[j];
            s.parts[j] = box(0, 0, k.low, k.top, k.slope * (k.apex - k.low));
        }
        for (int j = 0; j < o.blobCount; j++) {
            const Blob& b = o.blobs[j];
            s.parts[o.coneCount + j] = box(b.center.x, b.center.z, b.center.y - b.radius, b.center.y + b.radius, b.radius);
        }
    }
}

bool visible(int eye, V from, V d, float t) {
    const View& view = views[eye];
    if (d.y < 0 && -from.y / d.y < t) return false;
    Hit hit;
    hit.t = t;
    float flat2 = d.x * d.x + d.z * d.z + 1e-9f, invFlat2 = 1 / flat2;
    for (int i = 0; i < view.count && !hit.thing; i++) {
        const Seen& s = view.seen[i];
        if (s.nearest > t) break;
        float x = from.x - s.x, z = from.z - s.z, low, high;
        if (nearThing(x, from.y, z, d, flat2, invFlat2, s.reach, s.reach2, s.height, low, high))
            meet(*s.thing, {x, from.y, z}, d, hit, true, low, high);
    }
    return !hit.thing;
}

void clearBorders(Borders& b, const Settings& set) {
    int rows = kHeight / kSteps[set.quality].min + 1;
    for (auto& column : b.points) memset(column, 0, rows * sizeof(Sample));
}

void renderChunk(Worker& w, Borders& b, const Scene&, const Camera& c, const Settings& set, int chunk, uint32_t* fb) {
    View& view = views[&c == views[1].camera];
    chunk = view.order[chunk];
    u64 begin = svcGetSystemTick();
    traceShafts();
    int x0 = chunk * kChunkWidth, first = kSteps[set.quality].first, least = kSteps[set.quality].min;
    Tracer tracer{w, c.eye, kPixel * least, set.bounces > 1};
    tracer.prepare(view, c, x0);
    int rows = kHeight / least + 1;
    memset(w.grid, 0, kChunkWidth / least * rows * sizeof(Sample));
    Drawer d{tracer, c, set, least, least >> 1, rows, b.points[chunk], b.points[chunk + 1], fb + x0 * kHeight, {}, {}};
#ifdef EMBER
    d.skinBorders = borderSkins[&c == views[1].camera][chunk];
#endif
    for (int x = 0; x <= kChunkWidth; x += least) {
        float sx = columnAngle(c, x0 + x + 0.5f);
        d.columns[x] = c.forward + c.right * sx;
        d.columnSize[x] = 1 + sx * sx;
    }
    for (int x = 0; x < kChunkWidth; x += first)
        for (int y = 0; y < kHeight; y += first)
            d.cell(x, y, first, d.at(x, y), d.at(x + first, y), d.at(x, y + first), d.at(x + first, y + first));
    view.cost[chunk] = (uint32_t)(svcGetSystemTick() - begin);
}
