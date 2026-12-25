#include "fire.h"
#include "stones.h"
#include <algorithm>
#include <string.h>

Fire fire, torch;
Wisp wisp;
Lantern lantern;

namespace {
struct Around { float x, z, trunk; bool tall; const Thing* thing; }; // trunk: its radius near the ground
struct Nearby { Around around[kMaxThings]; int count = 0; V home; }; // the nearest first
Nearby atFire, atTorch;
float near(float v) { return v - kTile * floorf(v * (1 / kTile) + 0.5f); }
constexpr float kSoft = 0.14f, kMoves = 0.65f; // the light has a size, and moves this far at most
}

V firePlace() {
    constexpr float x = 27;
    return {x, 0, riverCenter(x) + kPathOffset + 2.2f};
}

// Everything that can stand in the light around a place on the ground, the nearest first.
static void gather(Fire& fire, Nearby& l, V place, bool atFire) {
    V home = l.home = fire.base = place;
    Around* around = l.around;
    int& aroundCount = l.count;
    aroundCount = fire.ownCount = 0;
    for (int i = 0; i < forest.count; i++) {
        const Thing& o = forest.things[i];
        float x = near(o.x - home.x), z = near(o.z - home.z), away = sqrtf(x * x + z * z);
        if (away - o.reach > fire.range || (o.kind == Kind::Mushroom && away > 6)) continue;
        if (atFire && away < 1.3f) {
            if (fire.ownCount < 16) fire.own[fire.ownCount++] = entryFor(o, x, z, 0, o.reach + kSoft, false);
            continue;
        }
        float lowest = 100; // of its branches
        for (int k = 1; k < o.coneCount; k++) lowest = fminf(lowest, o.cones[k].low);
        for (int k = 0; k < o.blobCount; k++) lowest = fminf(lowest, o.blobs[k].center.y - o.blobs[k].radius);
        around[aroundCount++] = {x, z, o.coneCount ? o.cones[0].slope * o.cones[0].apex : 0, o.kind <= Kind::Birch && lowest > (atFire ? 1.3f : 1.7f), &o};
    }
    auto distance = [](const Around& a) { return sqrtf(a.x * a.x + a.z * a.z) - a.thing->reach; };
    std::sort(around, around + aroundCount, [&](const Around& a, const Around& b) { return distance(a) < distance(b); });
}

float throughThings(const Fire& f, V p, const Fire::Entry* e, int left) {
    V start = f.light - f.base, d = p - f.light;
    if (fabsf(d.y) < 1e-3f) d.y = 1e-3f;
    float flat2 = d.x * d.x + d.z * d.z + 1e-6f, flat = sqrtf(flat2), inv = 1 / flat, invY = 1 / d.y;
    float length = sqrtf(flat2 + d.y * d.y), light = 1, density = -1;
    for (; left > 0; left--, e++) {
        if (e->nearest >= flat) break;
        V l = {start.x - e->x, start.y, start.z - e->z};
        float wide = e->wide;
        if (fabsf(l.x * d.z - l.z * d.x) > wide * flat) continue;
        float middle = -(l.x * d.x + l.z * d.z) * inv * inv, spread = wide * inv;
        if (middle - spread >= 1) continue;
        float y = l.y + d.y * middle, ySpread = fabsf(d.y) * spread, from = y - ySpread, to = y + ySpread;
        if (from > e->height) continue;
        l.x -= e->leanX * l.y; l.z -= e->leanZ * l.y;
        V r = {d.x - e->leanX * d.y, d.y, d.z - e->leanZ * d.y};
        if (e->top > 0) { // a trunk. The flames are wide, so the edge of its shadow gets softer with the distance
            float t = -(l.x * r.x + l.z * r.z) / (r.x * r.x + r.z * r.z + 1e-6f), y = l.y + r.y * t;
            if (t > 0 && t < 1 && y >= 0 && y < e->top) {
                float radius = e->slope * (e->apex - y), gap = fabsf(l.x * r.z - l.z * r.x) * inv, soft = 0.12f * (1 - t) + 0.008f;
                if (gap < radius + soft) light *= clamp01((gap - radius + soft) / (2 * soft));
            }
        }
        if (light < 0.02f) return 0;
        if (e->trunkOnly) continue;
        const Thing& o = *e->thing;
        auto block = [&](float t0, float t1) {
            if (t0 < 0) t0 = 0;
            if (t1 > 1) t1 = 1;
            if (t1 <= t0) return;
            float thick = 5;
            if (o.kind <= Kind::Bush) { // leaves let some light through
                if (density < 0) density = 0.3f + 2.6f * noise(p.x * 6 + p.y * 4, p.z * 6 - p.y * 5);
                thick = density;
            }
            light *= 1 - clamp01((t1 - t0) * length * thick);
        };
        if (o.coneCount) {
            float a = r.x * r.x + r.z * r.z + 1e-6f, b = l.x * r.x + l.z * r.z, c = l.x * l.x + l.z * l.z;
            for (int i = 1; i < o.coneCount; i++) {
                const Cone& k = o.cones[i];
                if (k.low > to || k.top < from) continue;
                float h = k.apex - l.y, down = k.slope2 * r.y;
                float A = a - down * r.y, B = b + down * h, C = c - k.slope2 * h * h, disc = B * B - A * C;
                if (disc <= 0) continue;
                float s = sqrtf(disc), per = 1 / A, t0 = (-B - s) * per, t1 = (-B + s) * per;
                if (A < 0) { // steeper than the cone
                    if (r.y > 0) { t1 = fminf(t0, t1); t0 = 0; }
                    else { t0 = fmaxf(t0, t1); t1 = 1; }
                }
                float low = (k.low + k.notch * 0.5f - l.y) * invY, high = (k.top - l.y) * invY;
                if (low > high) { float swap = low; low = high; high = swap; }
                block(t0 > low ? t0 : low, t1 < high ? t1 : high);
            }
        }
        float length2 = o.blobCount ? dot(r, r) : 1;
        for (int i = 0; i < o.blobCount; i++) {
            const Blob& ball = o.blobs[i];
            if (ball.center.y - ball.radius > to || ball.center.y + ball.radius < from) continue;
            V oc = ball.center - l;
            float b = dot(oc, r), disc = b * b - length2 * (dot(oc, oc) - ball.radius2);
            if (disc <= 0) continue;
            float s = sqrtf(disc), per = 1 / length2;
            block((b - s) * per, (b + s) * per);
        }
        if (light < 0.02f) return 0;
    }
    return light;
}

V fireLight(const Fire& fire, V p, V n, V d, float wrap, float glow, float bump, uint32_t& rays) {
    V to = fire.light - p;
    float d2 = dot(to, to);
    if (d2 > fire.range * fire.range || fire.power <= 0) return {0, 0, 0};
    float away = sqrtf(d2), inv = 1 / away, facing = (dot(to, n) * inv + bump) * (1 - wrap) + wrap;
    if (facing < 0) facing = 0;
    if (glow > 0) {
        float g = dot(to, d) * inv;
        if (g > 0) facing += glow * g * g;
    }
    // No step where the light ends: on snow it would show as a circle.
    float fade = 1 - d2 / (fire.range * fire.range), power = facing * fade * fade / (0.4f + 1.3f * away + 0.4f * d2) - 0.0007f;
    if (power <= 0) return {0, 0, 0};
    if (fire.shadows) { rays++; power *= throughToFire(fire, p); }
    return fire.color * power;
}

Fire::Entry entryFor(const Thing& o, float x, float z, float nearest, float wide, bool trunkOnly) {
    const Cone& k = o.cones[0];
    return {x, z, nearest, wide, o.height, trunkOnly, &o, o.leanX, o.leanZ, k.apex, k.slope, o.coneCount ? k.top : 0};
}

void buildFire() { fire.place = firePlace(); gather(fire, atFire, fire.place, true); }

// Lists every thing in the directions where its shadow can fall.
static void listDirections(Fire& fire, const Nearby& l) {
    memset(fire.counts, 0, sizeof fire.counts);
    V start = fire.light - fire.base;
    if (shade.there) { // the Shadow is in the way of the light, but nobody sees what casts it
        const Thing& o = forest.things[kShadeThing];
        float sx = near(o.x - fire.base.x), sz = near(o.z - fire.base.z), x = sx - start.x, z = sz - start.z, away = sqrtf(x * x + z * z), wide = o.reach + kSoft;
        if (away < fire.range && away > wide) {
            float s = wide / away, c = sqrtf(1 - s * s);
            int first = (int)(turnOf(x * c + z * s, z * c - x * s) * (kFireSectors / 4)) & (kFireSectors - 1);
            int last = (int)(turnOf(x * c - z * s, z * c + x * s) * (kFireSectors / 4)) & (kFireSectors - 1);
            for (int k = first; ; k = (k + 1) & (kFireSectors - 1)) {
                for (int high = 0; high < 2; high++) fire.entries[high][k][fire.counts[high][k]++] = entryFor(o, sx, sz, 0, wide, false);
                if (k == last) break;
            }
        }
    }
    for (int i = 0; i < fire.ownCount; i++) { // the wind moves even the logs a little
        Fire::Entry& e = fire.own[i];
        e = entryFor(*e.thing, e.x, e.z, 0, e.wide, false);
    }
    for (int i = 0; i < l.count; i++) {
        const Around& a = l.around[i];
        const Thing& o = *a.thing;
        float x = a.x - start.x, z = a.z - start.z, away = sqrtf(x * x + z * z), nearest = sqrtf(a.x * a.x + a.z * a.z) - o.reach - kSoft - kMoves;
        for (int high = 0; high < 2; high++) {
            bool trunkOnly = !high && a.tall;
            if (high && o.height < 0.4f) continue; // cannot be on the way
            float wide = trunkOnly ? a.trunk + kSoft + 0.12f : o.reach + kSoft;
            Fire::Entry entry = entryFor(o, a.x, a.z, nearest, wide, trunkOnly);
            int first = 0, last = kFireSectors - 1;
            if (away > wide) { // the two directions that touch its circle
                float s = wide / away, c = sqrtf(1 - s * s);
                first = (int)(turnOf(x * c + z * s, z * c - x * s) * (kFireSectors / 4)) & (kFireSectors - 1);
                last = (int)(turnOf(x * c - z * s, z * c + x * s) * (kFireSectors / 4)) & (kFireSectors - 1);
            }
            for (int k = first; ; k = (k + 1) & (kFireSectors - 1)) {
                uint8_t& count = fire.counts[high][k];
                if (count < kFireEntries) fire.entries[high][k][count++] = entry;
                else forest.dropped++;
                if (k == last) break;
            }
        }
    }
}

static void findBeams();
void moveFire(float time, V eye) {
    time = fmodf(time, 640); // the noise repeats after this
    fire.time = time;
    static bool gathered = true;
    const V& home = atFire.home;
    if (wisp.traced) {
        gather(fire, atFire, {eye.x + near(wisp.at.x - eye.x), 0, eye.z + near(wisp.at.z - eye.z)}, false);
        gathered = false;
        float strongest = fmaxf(wisp.real, wisp.mirrored);
        fire.light = {fire.base.x, fmaxf(wisp.at.y, 0.12f), fire.base.z};
        fire.power = strongest;
        fire.color = V{1, 0.66f, 0.36f} * (12 * strongest * (0.9f + 0.2f * noise(time * 3, 33)));
        fire.direct = strongest > 0 ? wisp.real / strongest : 0;
        fire.mirrored = strongest > 0 ? wisp.mirrored / strongest : 0;
        if (strongest > 0) listDirections(fire, atFire);
        findBeams();
        return;
    }
    if (!gathered) { buildFire(); gathered = true; }
    fire.power = fire.level;
    fire.direct = fire.mirrored = 1;
    fire.base = {eye.x + near(home.x - eye.x), 0, eye.z + near(home.z - eye.z)};
    // The light wanders a little inside the flames and flickers. Noise never swings like a pendulum.
    auto shake = [&](float row) { return (noise(time * 1.4f, row) - 0.5f) * 1.4f + (noise(time * 4.2f, row + 20) - 0.5f) * 0.6f; };
    fire.light = fire.base + V{0.45f * shake(3), 0.9f + 0.2f * shake(43), 0.45f * shake(83)};
    fire.color = V{1, 0.46f, 0.17f} * (28 * fire.level * (1 + 0.5f * shake(13) + 0.2f * (noise(time * 8, 63) - 0.5f)));
    const float places[4][3] = {{0.02f, 0.03f, 1.25f}, {0.19f, -0.07f, 0.85f}, {-0.16f, 0.13f, 0.95f}, {-0.09f, -0.19f, 0.75f}};
    for (int i = 0; i < 4; i++)
        fire.tongues[i] = {places[i][0], places[i][1], places[i][2] * (0.4f + 0.6f * fire.level) * (0.7f + 0.6f * noise(time * 2.6f, 90 + i * 8))};
    listDirections(fire, atFire);
    findBeams();
}

void moveTorch(float time, V eye, float yaw) {
    torch.power = torch.level;
    if (torch.level <= 0) return;
    time = fmodf(time, 640);
    torch.range = 13;
    if (lantern.on) {
        torch.range = lantern.range;
        float x = lantern.at.x, z = lantern.at.z;
        if (lantern.at.y < 2.2f) walk(x, z);
        gather(torch, atTorch, {eye.x + near(x - eye.x), 0, eye.z + near(z - eye.z)}, false);
        torch.light = torch.base + V{0, fmaxf(lantern.at.y, 0.12f), 0};
        torch.color = V{1, 0.68f, 0.38f} * (12 * torch.level * (0.92f + 0.16f * noise(time * 3, 33)));
        listDirections(torch, atTorch);
        return;
    }
    // Held up to the right of the head, but never inside a tree.
    float x = eye.x + cosf(yaw) * 0.5f - sinf(yaw) * 0.35f, z = eye.z - sinf(yaw) * 0.5f - cosf(yaw) * 0.35f;
    walk(x, z);
    gather(torch, atTorch, {eye.x + near(x - eye.x), 0, eye.z + near(z - eye.z)}, false);
    auto shake = [&](float row) { return (noise(time * 1.7f, row) - 0.5f) * 1.4f + (noise(time * 5, row + 20) - 0.5f) * 0.6f; };
    torch.light = torch.base + V{0.05f * shake(5), eye.y + 0.15f + 0.05f * shake(45), 0.05f * shake(85)};
    torch.color = V{1, 0.5f, 0.2f} * (11 * torch.level * (1 + 0.4f * shake(15)));
    listDirections(torch, atTorch);
}

// How far the light gets between the trunks.
static void findBeams() {
    for (float& r : fire.reach) r = kFireRange * 4;
    V start = fire.light - fire.base;
    for (int i = 0; i < atFire.count; i++) {
        const Around& t = atFire.around[i];
        if (t.thing->kind > Kind::Birch) continue;
        const Cone& k = t.thing->cones[0];
        float x = t.x - start.x, z = t.z - start.z, away = sqrtf(x * x + z * z), size = k.slope * (k.apex - 1) / away;
        int a = (int)(turnOf(x + z * size, z - x * size) * (kFireRays / 4)), b = (int)(turnOf(x - z * size, z + x * size) * (kFireRays / 4));
        for (int s = a; ; s = (s + 1) & (kFireRays - 1)) {
            s &= kFireRays - 1;
            fire.reach[s] = fminf(fire.reach[s], away);
            if (s == (b & (kFireRays - 1)) || ((s - a) & (kFireRays - 1)) > 60) break;
        }
    }
    fire.reach[kFireRays] = fire.reach[0];
}
