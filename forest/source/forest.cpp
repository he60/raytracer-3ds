#include "forest.h"
#ifdef EMBER
#include "stones.h"
#endif
#ifdef EMBER
#include "fire.h"
#endif
#include <string.h>
#include "shading.h"

Forest forest;
uint8_t noiseMap[128 * 128];

const Season kSeasons[kSeasonCount] = {
    {"Autumn", {0.012f, 0.04f, 0.014f}, {0.07f, 0.15f, 0.035f}, {0.62f, 0.23f, 0.02f}, {0.5f, 0.07f, 0.015f},
     {0.07f, 0.1f, 0.02f}, {0.1f, 0.055f, 0.026f}, {0.48f, 0.17f, 0.025f}, 0.75f, 0},
    {"Summer", {0.008f, 0.042f, 0.018f}, {0.055f, 0.18f, 0.045f}, {0.15f, 0.34f, 0.035f}, {0.08f, 0.24f, 0.03f},
     {0.06f, 0.16f, 0.022f}, {0.1f, 0.07f, 0.035f}, {0.16f, 0.24f, 0.04f}, 0.45f, 0},
    {"Winter", {0.012f, 0.035f, 0.025f}, {0.05f, 0.1f, 0.07f}, {0.5f, 0.56f, 0.62f}, {0.4f, 0.47f, 0.56f},
     {0.1f, 0.1f, 0.07f}, {0.09f, 0.07f, 0.055f}, {0.2f, 0.16f, 0.1f}, 0.2f, 1},
};

namespace {

uint32_t seed;
float random01() {
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return (seed >> 8) * (1.0f / 16777216);
}
float between(float a, float b) { return a + (b - a) * random01(); }

inline float wrapTile(float v) { return v - kTile * floorf(v * (1 / kTile)); }
inline float wrapSigned(float v) { return v - kTile * floorf(v * (1 / kTile) + 0.5f); }

struct Bend { float center, half, straight; }; // straight: turns a distance along z into a real one
Bend river[257];

Bend riverAt(float x) {
    float v = (x * (1 / kTile) + 64) * 256;
    int i = (int)v;
    float f = v - i;
    const Bend &a = river[i & 255], &b = river[(i & 255) + 1];
    return {a.center + (b.center - a.center) * f, a.half + (b.half - a.half) * f, a.straight + (b.straight - a.straight) * f};
}
inline float acrossTile(float dz) { // shortest way in a world that repeats
    float v = dz * (1 / kTile) + 64.5f;
    return fabsf(v - (int)v - 0.5f) * kTile;
}

void makeNoise() {
    static float sum[128 * 128];
    memset(sum, 0, sizeof sum);
    float strength = 1;
    for (int cells = 8; cells <= 128; cells *= 2, strength *= 0.62f) {
        static float knots[128 * 128];
        for (int i = 0; i < cells * cells; i++) knots[i] = random01();
        int size = 128 / cells;
        for (int y = 0; y < 128; y++)
            for (int x = 0; x < 128; x++) {
                int cx = x / size, cy = y / size, nx = (cx + 1) % cells, ny = (cy + 1) % cells;
                float fx = (x % size) / (float)size, fy = (y % size) / (float)size;
                fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
                float a = knots[cy * cells + cx] + (knots[cy * cells + nx] - knots[cy * cells + cx]) * fx;
                float b = knots[ny * cells + cx] + (knots[ny * cells + nx] - knots[ny * cells + cx]) * fx;
                sum[y * 128 + x] += (a + (b - a) * fy) * strength;
            }
    }
    float low = 1e9f, high = -1e9f;
    for (float v : sum) { low = fminf(low, v); high = fmaxf(high, v); }
    for (int i = 0; i < 128 * 128; i++) noiseMap[i] = (uint8_t)((sum[i] - low) / (high - low) * 255);
}

void addCone(Thing& o, float apex, float slope, float low, float top, float notch) {
    o.cones[o.coneCount++] = {apex, slope, slope * slope, low, top, notch};
}
void addBlob(Thing& o, V center, float radius, float low = -100) {
    o.blobs[o.blobCount++] = {center, radius, radius * radius, 1 / radius, low};
}

// Builds the shape of a thing, and works out how far it reaches.
void shape(Thing& o, Kind kind) {
    o.kind = kind;
    o.coneCount = o.blobCount = 0;
    o.tint = random01();
    float lean = kind == Kind::Pine ? 0.025f : kind == Kind::Birch ? 0.07f : 0;
    o.restX = between(-lean, lean); o.restZ = between(-lean, lean);
    if (kind == Kind::Pine) {
        bool young = random01() < 0.22f;
        float h = young ? between(2.2f, 3.6f) : between(7.5f, 12), wide = young ? h * 0.3f : h * between(0.17f, 0.21f);
        float bottom = young ? 0.25f : between(1.9f, 3.0f), trunk = 0.02f * h + 0.02f;
        addCone(o, h * 1.05f, trunk / h, 0, h * 0.9f, 0);
        int tiers = 4;
        float part = (h - bottom) / (tiers + 0.6f);
        for (int i = 0; i < tiers; i++) {
            float low = bottom + part * i, apex = i == tiers - 1 ? h : low + part * 2.1f;
            float radius = wide * (1 - 0.72f * i / tiers) * between(0.92f, 1.08f);
            addCone(o, apex, radius / (apex - low), low, apex, part * 0.42f);
        }
        o.height = h;
        o.solid = young ? wide * 0.8f : trunk + 0.3f;
    } else if (kind == Kind::Birch) {
        float h = between(5.5f, 8.5f), trunk = between(0.09f, 0.14f);
        addCone(o, h * 1.3f, trunk / h, 0, h * 0.85f, 0);
        float r = h * 0.135f, turn = between(0, 6.28f);
        for (int i = 0; i < 4; i++) { // a spiral, narrower towards the top
            float a = turn + i * 2.2f, out = r * (1.05f - 0.17f * i);
            addBlob(o, {cosf(a) * out, h * (0.5f + 0.105f * i), sinf(a) * out}, r * between(0.85f, 1.1f));
        }
        addBlob(o, {0, h - r * 0.8f, 0}, r * 0.8f);
        o.height = h;
        o.solid = trunk + 0.3f;
    } else if (kind == Kind::Bush) {
        float r = between(0.3f, 0.55f);
        for (int i = 0; i < 3; i++)
            addBlob(o, {between(-r, r), r * between(0.3f, 0.8f), between(-r, r)}, r * between(0.7f, 1));
        o.solid = r * 1.6f;
    } else if (kind == Kind::Rock) {
        float r = between(0.25f, 0.8f);
        addBlob(o, {0, -r * 0.35f, 0}, r);
        addBlob(o, {r * between(-0.8f, 0.8f), -r * 0.3f, r * between(-0.8f, 0.8f)}, r * 0.75f);
        o.solid = r + 0.25f;
    } else if (kind == Kind::Mushroom) {
        float h = between(0.1f, 0.24f);
        addCone(o, h * 4, 0.05f, 0, h * 1.1f, 0);
        addBlob(o, {0, h * 0.75f, 0}, h * 0.72f, h * 0.85f);
        o.solid = 0;
    } else {
        addBlob(o, {0, 1.35f, 0}, 0.6f);
        o.solid = 0;
    }
    o.reach = 0;
    if (kind != Kind::Pine && kind != Kind::Birch) o.height = 0;
    for (int i = 0; i < o.coneCount; i++) {
        const Cone& c = o.cones[i];
        o.reach = fmaxf(o.reach, c.slope * (c.apex - c.low));
        if (o.height < c.top) o.height = c.top;
    }
    for (int i = 0; i < o.blobCount; i++) {
        const Blob& b = o.blobs[i];
        float r = b.radius;
        o.reach = fmaxf(o.reach, sqrtf(b.center.x * b.center.x + b.center.z * b.center.z) + r);
        if (o.height < b.center.y + r) o.height = b.center.y + r;
    }
    // Leaning and the wind move the top.
    if (lean > 0) o.reach += o.height * (fmaxf(fabsf(o.restX), fabsf(o.restZ)) * 1.42f + 0.012f);
}

// Lists each thing in the cells touched by its shadow on the ground, for a sun that moves shadows
// by (slideX, slideZ) per meter of height. Without a slide, this is where the things stand.
void fillGrid(Grid& grid, float slideX, float slideZ) {
    memset(grid.counts, 0, sizeof grid.counts);
#ifdef EMBER
    for (int k = 0; k < forest.count + (shade.there ? 1 : 0); k++) {
        int i = k < forest.count ? k : kShadeThing;
#else
    for (int i = 0; i < forest.count; i++) {
#endif
        const Thing& o = forest.things[i];
        float ex = -slideX * o.height, ez = -slideZ * o.height, length2 = ex * ex + ez * ez;
        float margin = o.reach + kCell * 0.7072f;
        int x0 = (int)floorf((o.x + fminf(ex, 0) - o.reach) / kCell), x1 = (int)floorf((o.x + fmaxf(ex, 0) + o.reach) / kCell);
        int z0 = (int)floorf((o.z + fminf(ez, 0) - o.reach) / kCell), z1 = (int)floorf((o.z + fmaxf(ez, 0) + o.reach) / kCell);
        for (int z = z0; z <= z1; z++)
            for (int x = x0; x <= x1; x++) {
                float px = (x + 0.5f) * kCell - o.x, pz = (z + 0.5f) * kCell - o.z;
                float along = length2 > 0 ? clamp01((px * ex + pz * ez) / length2) : 0;
                px -= ex * along; pz -= ez * along;
                if (px * px + pz * pz > margin * margin) continue;
                int cell = (z & (kGrid - 1)) * kGrid + (x & (kGrid - 1));
                if (grid.counts[cell] == kCellThings) { forest.dropped++; continue; }
                // The cell is brought back into the square, and the thing moves with it.
                grid.entries[cell][grid.counts[cell]++] = {(uint16_t)i, (int8_t)-(x >> 5), (int8_t)-(z >> 5)};
            }
    }
}
static_assert(kGrid == 32, "fillGrid shifts by 5");

} // namespace

float riverCenter(float x) { return riverAt(x).center; }

float riverDistance(float x, float z) {
    Bend b = riverAt(x);
    return acrossTile(z - b.center) * b.straight - b.half + (noise(x * 4, z * 4) - 0.5f) * 1.1f;
}

float pathDistance(float x, float z) {
    Bend b = riverAt(x);
    return acrossTile(z - b.center - kPathOffset) * b.straight;
}

void growForest() {
    seed = 20261224;
    makeNoise();
    constexpr float turn = 6.2831853f / kTile;
    for (int i = 0; i <= 256; i++) {
        float x = i * kTile / 256;
        float slope = 5 * turn * cosf(x * turn) + 2 * 2 * turn * cosf(x * 2 * turn + 1);
        river[i] = {kTile / 2 + 5 * sinf(x * turn) + 2 * sinf(x * 2 * turn + 1),
                    2.1f + 0.7f * sinf(x * 2 * turn + 2.5f), 1 / sqrtf(1 + slope * slope)};
    }
    forest.count = 0;
#ifdef EMBER
    // A ring of stones, and logs that lean on each other.
    V place = firePlace();
    for (int i = 0; i < 14; i++) {
        Thing& o = forest.things[forest.count++];
        bool stone = i < 9;
        float a = i * (stone ? 6.2832f / 9 : 6.2832f / 5) + between(-0.1f, 0.1f), out = stone ? between(0.62f, 0.7f) : 0.4f;
        o.x = place.x + cosf(a) * out; o.z = place.z + sinf(a) * out;
        shape(o, Kind::Rock);
        if (stone) {
            float r = between(0.13f, 0.18f);
            o.blobCount = 0;
            addBlob(o, {0, r * 0.4f, 0}, r);
            o.solid = 0; o.reach = r; o.height = r * 1.4f;
        } else {
            float high = between(0.5f, 0.62f);
            o.kind = Kind::Pine;
            o.blobCount = 0;
            addCone(o, 4, 0.05f / 4, 0, high, 0);
            o.restX = -cosf(a) * out * 1.1f / high; o.restZ = -sinf(a) * out * 1.1f / high;
            o.solid = i == 9 ? 1.1f : 0; o.height = high; o.reach = 0.06f + out * 1.3f;
        }
    }
#else
    // The mirror ball floats above the river.
    Thing& orb = forest.things[forest.orb = forest.count++];
    orb.x = 20;
    orb.z = riverCenter(orb.x);
    shape(orb, Kind::Orb);
#endif

    const struct { Kind kind; int wanted; float apart, bank; } plan[] = {
        {Kind::Pine, 165, 2.7f, 0.9f}, {Kind::Birch, 95, 2.3f, 0.5f}, {Kind::Rock, 45, 1.2f, -0.4f},
        {Kind::Bush, 80, 1.1f, 0.4f}, {Kind::Mushroom, 60, 0.35f, 0.4f}};
    for (const auto& p : plan)
        for (int made = 0, tries = 0; made < p.wanted && tries < 6000 && forest.count < kMaxThings; tries++) {
            Thing& o = forest.things[forest.count];
            o.x = random01() * kTile;
            o.z = random01() * kTile;
            shape(o, p.kind);
            float bank = riverDistance(o.x, o.z), path = pathDistance(o.x, o.z);
            if (bank < p.bank + (p.kind == Kind::Bush ? o.reach * 0.6f : 0)) continue;
            if (p.kind == Kind::Rock && bank > 1.5f && random01() < 0.75f) continue; // mostly along the river
            if (p.kind == Kind::Mushroom && path > 5) continue; // where they can be seen
#ifdef EMBER
            float fromFire = sqrtf((o.x - place.x) * (o.x - place.x) + (o.z - place.z) * (o.z - place.z));
            if (fromFire < 1.6f + fmaxf(o.solid, p.kind <= Kind::Birch ? 1.1f : o.reach)) continue;
#endif
            // Nothing low hangs over the path.
            if (path < 0.75f + (o.height < 4 ? o.reach : o.solid)) continue;
            bool free = true;
            for (int i = 0; i < forest.count && free; i++) {
                const Thing& other = forest.things[i];
                float dx = wrapSigned(other.x - o.x), dz = wrapSigned(other.z - o.z);
                bool bothTrees = other.kind <= Kind::Birch && p.kind <= Kind::Birch;
                float apart = bothTrees ? p.apart : p.apart * 0.5f + other.solid;
                free = dx * dx + dz * dz > apart * apart;
            }
            if (!free) continue;
            forest.count++;
            made++;
        }
#ifdef EMBER
    placeStones();
#endif
    fillGrid(forest.around, 0, 0);
    forest.season = kSeasons[0];
    prepareTones();
#ifdef EMBER
    buildFire();
#endif
}

void setLight(float clock) {
    struct Key {
        float at;
        V sun, sunColor, skyLow, skyHigh, ambient, beam;
        float haze, mist, night;
    };
    static const Key keys[] = {
        {0, {0.80f, 0.42f, -0.42f}, {3.6f, 2.3f, 1.15f}, {0.75f, 0.47f, 0.29f}, {0.2f, 0.36f, 0.68f}, {0.34f, 0.42f, 0.55f}, {2.0f, 1.1f, 0.48f}, 0.008f, 0.019f, 0},
        {1, {0.42f, 0.80f, 0.42f}, {3.7f, 3.3f, 2.7f}, {0.62f, 0.78f, 0.95f}, {0.12f, 0.3f, 0.75f}, {0.46f, 0.58f, 0.75f}, {0.75f, 0.72f, 0.6f}, 0.010f, 0.006f, 0},
        {2, {0.84f, 0.36f, 0.40f}, {4.2f, 1.7f, 0.55f}, {1.25f, 0.5f, 0.2f}, {0.2f, 0.2f, 0.48f}, {0.34f, 0.3f, 0.42f}, {2.6f, 0.95f, 0.28f}, 0.009f, 0.012f, 0},
        {2.45f, {0.86f, 0.33f, 0.40f}, {0, 0, 0}, {0.3f, 0.18f, 0.24f}, {0.05f, 0.07f, 0.2f}, {0.11f, 0.12f, 0.22f}, {0, 0, 0}, 0.013f, 0.02f, 0.6f},
        {2.45f, {0.72f, 0.50f, -0.48f}, {0, 0, 0}, {0.3f, 0.18f, 0.24f}, {0.05f, 0.07f, 0.2f}, {0.11f, 0.12f, 0.22f}, {0, 0, 0}, 0.013f, 0.02f, 0.6f},
        {3, {0.72f, 0.50f, -0.48f}, {0.6f, 0.78f, 1.15f}, {0.05f, 0.085f, 0.16f}, {0.008f, 0.016f, 0.05f}, {0.045f, 0.065f, 0.12f}, {0.16f, 0.24f, 0.4f}, 0.012f, 0.026f, 1},
        {3.55f, {0.76f, 0.46f, -0.46f}, {0, 0, 0}, {0.2f, 0.18f, 0.24f}, {0.04f, 0.07f, 0.2f}, {0.09f, 0.11f, 0.19f}, {0, 0, 0}, 0.013f, 0.03f, 0.5f},
        {4, {0.80f, 0.42f, -0.42f}, {3.6f, 2.3f, 1.15f}, {0.75f, 0.47f, 0.29f}, {0.2f, 0.36f, 0.68f}, {0.34f, 0.42f, 0.55f}, {2.0f, 1.1f, 0.48f}, 0.008f, 0.019f, 0},
    };
    clock -= 4 * floorf(clock / 4);
    int i = 0;
    while (clock >= keys[i + 1].at) i++;
    const Key &a = keys[i], &b = keys[i + 1];
    float f = (clock - a.at) / (b.at - a.at);
    Light& l = forest.light;
    l.sun = normalize(mix(a.sun, b.sun, f));
    l.sunColor = mix(a.sunColor, b.sunColor, f);
    l.skyLow = mix(a.skyLow, b.skyLow, f);
    l.skyHigh = mix(a.skyHigh, b.skyHigh, f);
    l.ambient = mix(a.ambient, b.ambient, f);
    l.beam = mix(a.beam, b.beam, f);
    l.haze = a.haze + (b.haze - a.haze) * f;
    l.mist = a.mist + (b.mist - a.mist) * f;
    l.night = a.night + (b.night - a.night) * f;
}

void moveForest(float time) {
    forest.time = time;
    for (int i = 0; i < forest.count; i++) {
        Thing& o = forest.things[i];
        o.leanX = o.restX; o.leanZ = o.restZ;
        if (o.kind <= Kind::Birch) {
            float phase = time * 1.1f - o.x * 0.25f + o.tint * 2;
            o.leanX += 0.008f * sinf(phase);
            o.leanZ += 0.006f * sinf(phase * 0.77f + o.tint * 6);
        }
    }
    if (forest.orb >= 0) {
        Thing& orb = forest.things[forest.orb];
        orb.blobs[0].center.y = 1.35f + 0.12f * sinf(time * 0.9f);
        orb.height = 2.1f;
    }
    V moved = forest.light.sun - forest.gridSun;
#ifdef EMBER
    if (moveShade() || dot(moved, moved) > 0) {
#else
    if (dot(moved, moved) > 0) {
#endif
        V sun = forest.light.sun;
        forest.gridSun = sun;
        fillGrid(forest.towardSun, sun.x / sun.y, sun.z / sun.y);
    }
}

#ifdef EMBER
static void slideShafts(int which) {
    Forest::Slide& f = forest.slides[which];
    V now = forest.light.sun, then = f.sun, moved = now - then;
    if (dot(moved, moved) == 0 || !(forest.smooth & 1)) { f.slipX = f.slipZ = 0; return; }
    constexpr float scale = kShaft / kTile / 16;
    f.slipX = (now.x / now.y - then.x / then.y) * scale; f.slipZ = (now.z / now.y - then.z / then.y) * scale;
    const uint8_t* map = forest.shafts[which];
    static uint8_t moving[kShaft * kShaft];
    memset(moving, 0, sizeof moving);
    int stepX[256], stepZ[256];
    for (int h = 0; h < 256; h++) { stepX[h] = (int)floorf(0.5f - f.slipX * h); stepZ[h] = (int)floorf(0.5f - f.slipZ * h); }
    for (int z = 0; z < kShaft; z++)
        for (int x = 0; x < kShaft; x++) {
            int h = map[z * kShaft + x];
            if (!h) continue;
            uint8_t& to = moving[((z + stepZ[h]) & (kShaft - 1)) * kShaft + ((x + stepX[h]) & (kShaft - 1))];
            if (h > to) to = (uint8_t)h;
        }
    // Next to a shadow its height is needed too, for its edge.
    for (int pass = 0; pass < 2; pass++) {
        const uint8_t* from = pass ? f.lift : moving;
        static uint8_t wider[kShaft * kShaft];
        uint8_t* out = pass ? wider : f.lift;
        for (int z = 0; z < kShaft; z++) {
            const uint8_t *row = from + z * kShaft, *up = from + ((z - 1) & (kShaft - 1)) * kShaft, *down = from + ((z + 1) & (kShaft - 1)) * kShaft;
            for (int x = 0; x < kShaft; x++) {
                int h = row[x];
                if (!h) {
                    int a = row[(x - 1) & (kShaft - 1)], b = row[(x + 1) & (kShaft - 1)], c = up[x], d = down[x];
                    if (b > a) a = b;
                    if (d > c) c = d;
                    h = a > c ? a : c;
                }
                out[z * kShaft + x] = (uint8_t)h;
            }
        }
        if (pass) memcpy(f.lift, wider, sizeof wider);
    }
}
#endif

void planShafts(int rows) {
#ifdef EMBER
    Forest& f = forest;
    V sun = f.light.sun, speed = sun - f.lastSun;
    f.lastSun = sun;
    f.arrived = fminf(f.arrived + (float)rows / kShaft, 1);
    if (f.shaftNext >= kShaft) { // the last row was traced during the previous frame
        f.shaftShown = (f.shaftShown + 1) % 3;
        f.shaftNext = 0;
        f.arrived = f.smooth & 2 ? 0 : 1;
    }
    if (f.shaftNext == 0) {
        V moved = sun - f.slides[f.shaftShown].sun;
        if (dot(moved, moved) == 0) rows = 0; // nothing to do until the sun moves
        if (rows) {
            float fast = dot(speed, speed);
            if (fast > 0 && fast < 0.03f * 0.03f && f.smooth & 4) sun = normalize(sun + speed * (1.5f * kShaft / rows));
            f.slides[(f.shaftShown + 1) % 3].sun = sun;
            fillGrid(f.mapGrid, sun.x / sun.y, sun.z / sun.y);
        }
    }
    slideShafts(f.shaftShown);
    if (f.arrived < 1) slideShafts((f.shaftShown + 2) % 3);
#else
    if (forest.shaftNext >= kShaft) { // the last row was traced during the previous frame
        forest.shaftShown ^= 1;
        forest.shaftNext = 0;
    }
    if (forest.shaftNext == 0) {
        V moved = forest.light.sun - forest.shaftSun;
        if (dot(moved, moved) == 0) rows = 0; // nothing to do until the sun moves
        forest.shaftSun = forest.light.sun;
    }
#endif
    forest.shaftLimit = forest.shaftNext + rows < kShaft ? forest.shaftNext + rows : kShaft;
}

void traceShafts() {
    if (__atomic_load_n(&forest.shaftNext, __ATOMIC_RELAXED) >= forest.shaftLimit) return;
    int row = __atomic_fetch_add(&forest.shaftNext, 1, __ATOMIC_RELAXED);
    if (row >= forest.shaftLimit) { __atomic_fetch_sub(&forest.shaftNext, 1, __ATOMIC_RELAXED); return; }
#ifdef EMBER
    uint8_t* line = forest.shafts[(forest.shaftShown + 1) % 3] + row * kShaft;
#else
    uint8_t* line = forest.shafts[forest.shaftShown ^ 1] + row * kShaft;
#endif
    for (int x = 0; x < kShaft; x++) line[x] = (uint8_t)fminf(shadowTop(x * (kTile / kShaft), row * (kTile / kShaft)) * 16, 255);
}

void traceAllShafts() {
#ifdef EMBER
    V sun = forest.lastSun = forest.light.sun;
    Forest::Slide& slide = forest.slides[(forest.shaftShown + 1) % 3];
    slide.sun = sun;
    slide.slipX = slide.slipZ = 0;
    forest.arrived = 1;
    fillGrid(forest.mapGrid, sun.x / sun.y, sun.z / sun.y);
#endif
    forest.shaftNext = 0;
    forest.shaftLimit = kShaft;
    while (forest.shaftNext < kShaft) traceShafts();
    forest.shaftSun = forest.light.sun;
#ifdef EMBER
    forest.shaftShown = (forest.shaftShown + 1) % 3;
#else
    forest.shaftShown ^= 1;
#endif
    forest.shaftNext = forest.shaftLimit = 0;
}

void walk(float& x, float& z) {
    for (int i = 0; i < forest.count; i++) {
        const Thing& o = forest.things[i];
        float dx = wrapSigned(x - o.x), dz = wrapSigned(z - o.z), d2 = dx * dx + dz * dz;
        if (d2 >= o.solid * o.solid || d2 < 1e-6f) continue;
        float push = o.solid / sqrtf(d2) - 1;
        x += dx * push; z += dz * push;
    }
    x = wrapTile(x); z = wrapTile(z);
}
