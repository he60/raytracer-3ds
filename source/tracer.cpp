#include "tracer.h"
#include <math.h>
#include <string.h>

namespace {

constexpr float kTanX = 0.62f; // half of the horizontal field of view
constexpr float kPixel = kTanX / (kWidth / 2);
constexpr float kFar = 1e9f;
constexpr float kSquares = 0.8f; // floor squares per unit of length
constexpr float kSoftness = 0.07f; // growth of shadow edges with distance

const struct { int first, min; } kSteps[kQualityCount] = {{8, 4}, {8, 2}, {4, 2}, {4, 1}, {1, 1}};

inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
inline V mix(V a, V b, float t) { return a + (b - a) * t; }
inline V normalize(V v) { return v * (1.0f / sqrtf(dot(v, v))); }

// Whole part, for the range used here. floorf is a slow library call on this processor.
inline float whole(float v) { return (float)((int)(v + 8192.0f) - 8192); }

// One axis of a checkerboard averaged over a width, times that width. Its edges are smooth and
// far squares blend together.
inline float stripes(float p, float width) {
    float a = (p - width * 0.5f) * 0.5f, b = (p + width * 0.5f) * 0.5f;
    return 2 * (fabsf(a - whole(a) - 0.5f) - fabsf(b - whole(b) - 0.5f));
}

// A smooth wave with period 1, close to a sine and much cheaper.
inline float wave(float v) {
    float a = v - whole(v) - 0.5f;
    return a * (8 - 16 * fabsf(a));
}

struct List {
    int count = 0;
    uint8_t items[kMaxSpheres];
};

// A sphere seen from the eye, with the part of the intersection that is the same for all rays.
struct Target {
    V center;
    float rest; // squared distance minus squared radius
    int index;
};
struct Targets {
    int count = 0;
    Target items[kMaxSpheres];
};

struct Context {
    const Scene& s;
    Worker& w;
    float footprint; // floor covered by one traced point, at distance 1
    // What the rays of this chunk can meet:
    Targets direct, mirrored; // through the screen, and by reflection in the floor
    List casters, near;       // spheres that shade the visible floor, or darken it by being close
};

V sky(const Scene& s, V d) {
    float h = clamp01(d.y);
    if (s.ground == Ground::None) h = 0.5f + 0.5f * d.y; // the sky is all around
    V c = mix(s.skyLow, s.skyHigh, h * (2 - h));
    if (s.ground == Ground::None) {
        float m = wave(d.x * 0.5f + d.y * 0.3f + 0.2f * wave(d.z * 0.6f + 0.1f)) + wave(d.z * 0.45f - d.y * 0.55f);
        if (m > 0) c = c + s.mist * (m * m * 0.25f);
    }
    float g = dot(d, s.sun);
    if (g > 0.6f) { // too faint to see below
        float g2 = g * g, g4 = g2 * g2, g8 = g4 * g4, g16 = g8 * g8, g32 = g16 * g16, g64 = g32 * g32;
        float g128 = g64 * g64, g256 = g128 * g128, g512 = g256 * g256, g1024 = g512 * g512;
        c = c + s.sunColor * (g8 * 0.18f + g1024 * 1.2f);
    }
    return c;
}

// How much sun reaches p. The penumbra comes from how close the ray passes to each sphere,
// which gives soft shadows for the price of a single ray.
float sunlight(const Context& k, V p, const uint8_t* list, int count) {
    k.w.rays++;
    float light = 1;
    for (int i = 0; i < count; i++) {
        const Sphere& o = k.s.spheres[list[i]];
        V oc = o.center - p;
        float b = dot(oc, k.s.sun);
        if (b <= 0) continue;
        float d2 = dot(oc, oc) - b * b, soft = b * kSoftness, outer = o.radius + soft;
        if (d2 >= outer * outer) continue;
        float inner = o.radius - soft;
        if (inner > 0 && d2 <= inner * inner) { light *= 1 - o.opacity; continue; }
        float x = clamp01((sqrtf(d2) - inner) / (2 * soft));
        light *= 1 - (1 - x * x * (3 - 2 * x)) * o.opacity;
    }
    return light;
}

// Color of the floor before reflections and fog.
V floorColor(const Context& k, V p, V d, float t, float invDown, const uint8_t* casters, int casterCount,
             const uint8_t* near, int nearCount) {
    const Scene& s = k.s;
    float size = t * k.footprint * kSquares, board = 0.5f;
    if (size < 2) { // beyond that, it is an even grey
        float wx = size * (1 + fabsf(d.x) * invDown), wz = size * (1 + fabsf(d.z) * invDown);
        board -= 0.5f * stripes(p.x * kSquares, wx) * stripes(p.z * kSquares, wz) / (wx * wz);
    }
    float open = 1; // sky seen from here: darker close to the spheres
    for (int i = 0; i < nearCount; i++) {
        const Sphere& o = s.spheres[near[i]];
        V oc = o.center - p;
        float d2 = dot(oc, oc);
        if (d2 > 9 * o.radius2) continue;
        float a = o.radius2 / d2;
        open -= a * a * 0.6f * o.opacity;
    }
    if (open < 0.1f) open = 0.1f;
    float sun = 0.75f * s.sun.y * sunlight(k, p, casters, casterCount);
    return mix(s.floorB, s.floorA, board) * (s.skyHigh * (0.45f * open) + s.sunColor * sun);
}

inline float fogAt(float t) { return t * t / (t * t + 900.0f); }

V trace(const Context& k, V o, V d, int self, int depth, uint32_t& id);

V sphereColor(const Context& k, V p, V d, int hit, int depth, uint32_t& id) {
    const Scene& s = k.s;
    const Sphere& ball = s.spheres[hit];
    V n = (p - ball.center) * ball.invRadius;
    float facing = -dot(d, n);
    V r = d + n * (2 * facing);
    float f = clamp01(1 - facing), f2 = f * f;
    f *= f2 * f2;
    uint32_t child = 0;
    id = 4 + hit;

    if (ball.glass) {
        constexpr float in = 1 / 1.5f, out = 1.5f;
        float k1 = 1 - in * in * (1 - facing * facing);
        V d1 = d * in + n * (in * facing - sqrtf(k1));
        V p2 = p + d1 * (-2 * ball.radius * dot(d1, n));
        V n2 = (p2 - ball.center) * ball.invRadius;
        float cos2 = dot(d1, n2), k2 = 1 - out * out * (1 - cos2 * cos2);
        V d2 = d1 * out + n2 * (sqrtf(k2 > 0 ? k2 : 0) - out * cos2);
        V through = depth > 0 ? trace(k, p2, d2, hit, depth - 1, child) : sky(s, d2);
        id += child % 15 * 16;
        return mix(through * ball.color, sky(s, r), 0.05f + 0.95f * f);
    }

    float ndl = dot(n, s.sun), sun = 0;
    if (ndl > 0) sun = ball.blockerCount ? sunlight(k, p, ball.blockers, ball.blockerCount) : 1;
    V c = ball.color * (s.skyHigh * (0.3f + 0.2f * n.y) + s.sunColor * (0.8f * sun * (ndl > 0 ? ndl : 0)));
    if (ball.glow > 0) c = c + ball.color * (ball.glow * (0.35f + 0.65f * facing));
    float amount = ball.mirror + (1 - ball.mirror) * f * 0.7f;
    if (amount > 0.03f) {
        V seen = depth > 0 ? trace(k, p, r, hit, depth - 1, child) : sky(s, r);
        if (amount > 0.4f) id += child % 15 * 16; // strong reflections need sharp edges
        c = mix(c, seen * mix(ball.color, {1, 1, 1}, f), amount);
    }
    float h = dot(r, s.sun);
    if (h > 0.8f && sun > 0) {
        h *= h; h *= h; h *= h; h *= h; h *= h; // ^32
        c = c + s.sunColor * (h * sun * 0.7f);
    }
    return c;
}

inline float floorMirror(const Scene& s, V d) {
    float f = 1 + d.y; // more mirror-like at low angles
    f *= f;
    return s.floorMirror + (1 - s.floorMirror) * f * f * 0.5f;
}

// Rippling water: mostly the reflection, bent by the slope of the waves.
V waterColor(const Context& k, V p, V d, float t, int depth) {
    const Scene& s = k.s;
    float x = p.x, z = p.z, now = s.time;
    float height = 0.07f / (1 + t * t * 0.004f); // calmer far away, where waves get smaller than pixels
    float a = wave(x * 0.31f + z * 0.17f + now * 0.23f), b = wave(z * 0.43f - x * 0.13f - now * 0.29f);
    float c = wave(x * 0.83f - z * 0.61f + now * 0.47f) * 0.5f;
    float nx = (a + c) * height, nz = (b - c) * height;
    float towards = 2 * (d.x * nx + d.y + d.z * nz) / (1 + nx * nx + nz * nz);
    V r = {d.x - towards * nx, d.y - towards, d.z - towards * nz};
    if (r.y < 0.01f) r.y = 0.01f;
    r = normalize(r);
    uint32_t unused;
    V seen = depth > 0 ? trace(k, p, r, -1, depth - 1, unused) : sky(s, r);
    V color = mix(s.floorA, seen, floorMirror(s, d));
    float g = dot(r, s.sun);
    if (g > 0.9f) { // glitter
        g *= g; g *= g; g *= g; g *= g; g *= g; g *= g; // ^64
        color = color + s.sunColor * (g * 0.6f);
    }
    return color;
}

// A ray that starts on sphere "self". Spheres never cross the floor, so when one is hit,
// the floor is always behind it.
V trace(const Context& k, V o, V d, int self, int depth, uint32_t& id) {
    const Scene& s = k.s;
    k.w.rays++;
    float t = kFar;
    int hit = -1;
    for (int i = 0; i < s.count; i++) {
        if (i == self) continue;
        const Sphere& ball = s.spheres[i];
        V oc = ball.center - o;
        float b = dot(oc, d);
        if (b <= 0) continue;
        float disc = ball.radius2 - dot(oc, oc) + b * b;
        if (disc <= 0) continue;
        float at = b - sqrtf(disc);
        if (at > 1e-3f && at < t) { t = at; hit = i; }
    }
    if (hit >= 0) return sphereColor(k, o + d * t, d, hit, depth, id);
    if (d.y > -1e-3f || s.ground == Ground::None) { id = 1; return sky(s, d); }
    id = 2;
    float invDown = -1 / d.y;
    t = o.y * invDown;
    float fog = fogAt(t);
    if (fog > 0.97f) return s.skyLow;
    V p = {o.x + d.x * t, 0, o.z + d.z * t};
    if (s.ground == Ground::Water) return mix(waterColor(k, p, d, t, depth), s.skyLow, fog);
    V c = floorColor(k, p, d, t, invDown, s.all, s.count, s.all, s.count);
    if (depth > 0) {
        uint32_t unused;
        c = mix(c, trace(k, p, {d.x, -d.y, d.z}, -1, depth - 1, unused), floorMirror(s, d));
    }
    return mix(c, s.skyLow, fog);
}

inline int closest(const Targets& list, V d, float& t) {
    int hit = -1;
    for (int i = 0; i < list.count; i++) {
        const Target& o = list.items[i];
        float b = dot(o.center, d);
        if (b <= 0) continue;
        float disc = b * b - o.rest;
        if (disc <= 0) continue;
        float at = b - sqrtf(disc);
        if (at > 1e-3f && at < t) { t = at; hit = o.index; }
    }
    return hit;
}

// A ray from the eye: same result as trace(), using the lists prepared for the chunk.
V tracePrimary(const Context& k, V eye, V d, int depth, uint32_t& id) {
    const Scene& s = k.s;
    k.w.rays++;
    float t = kFar;
    int hit = closest(k.direct, d, t);
    if (hit >= 0) return sphereColor(k, eye + d * t, d, hit, depth, id);
    if (d.y > -1e-3f || s.ground == Ground::None) { id = 1; return sky(s, d); }
    id = 2;
    float invDown = -1 / d.y;
    t = eye.y * invDown;
    float fog = fogAt(t);
    if (fog > 0.97f) return s.skyLow;
    V p = {eye.x + d.x * t, 0, eye.z + d.z * t};
    if (s.ground == Ground::Water) return mix(waterColor(k, p, d, t, depth), s.skyLow, fog);
    V c = floorColor(k, p, d, t, invDown, k.casters.items, k.casters.count, k.near.items, k.near.count);
    if (depth > 0) {
        // The reflection is what the same ray would see below the floor in a mirrored world.
        k.w.rays++;
        float t2 = kFar;
        V r = {d.x, -d.y, d.z}, seen;
        hit = closest(k.mirrored, d, t2);
        if (hit < 0) {
            seen = sky(s, r);
        } else {
            uint32_t unused;
            V q = eye + d * t2;
            q.y = -q.y;
            seen = sphereColor(k, q, r, hit, depth - 1, unused);
        }
        c = mix(c, seen, floorMirror(s, d));
    }
    return mix(c, s.skyLow, fog);
}

inline uint32_t byteOf(float v) { return v <= 0 ? 0 : v >= 1 ? 255 : (uint32_t)(v * 255.0f); }

// Saturating subtraction of four bytes at once (ARMv6).
inline uint32_t subBytes(uint32_t a, uint32_t b) {
    uint32_t r;
    asm("uqsub8 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));
    return r;
}
inline uint32_t difference(uint32_t a, uint32_t b) { return subBytes(a, b) | subBytes(b, a); }

// The part of the world seen through a few screen columns.
struct Wedge {
    V eye, forward, left, right; // inward normals of both sides
    float leftSize, rightSize;
    Wedge(const Camera& c, float s0, float s1)
        : eye(c.eye), forward(c.forward), left(c.right - c.forward * s0), right(c.forward * s1 - c.right),
          leftSize(sqrtf(1 + s0 * s0)), rightSize(sqrtf(1 + s1 * s1)) {}
    bool touches(V center, float radius) const {
        V oc = center - eye;
        return dot(oc, forward) > -radius && dot(oc, left) > -radius * leftSize &&
               dot(oc, right) > -radius * rightSize;
    }
};

inline float columnAngle(const Camera& c, float x) { return (x - kWidth / 2) * kPixel - c.shift; }

void prepare(Context& k, const Camera& cam, int x0) {
    const Scene& s = k.s;
    Wedge view(cam, columnAngle(cam, x0), columnAngle(cam, x0 + kChunkWidth + 1));
    auto addTarget = [&](Targets& list, V center, int i) {
        if (!view.touches(center, s.spheres[i].radius)) return;
        V oc = center - cam.eye;
        list.items[list.count++] = {oc, dot(oc, oc) - s.spheres[i].radius2, i};
    };
    float invUp = 1 / s.sun.y, invUpSoft = 1 / (s.sun.y - kSoftness);
    for (int i = 0; i < s.count; i++) {
        const Sphere& o = s.spheres[i];
        V c = o.center;
        addTarget(k.direct, c, i);
        if (s.ground != Ground::Checker) continue; // the other lists are for that floor
        addTarget(k.mirrored, {c.x, -c.y, c.z}, i);
        // The shadow is an ellipse; this circle contains it with its soft edge.
        float reach = (o.radius + kSoftness * (c.y + o.radius) * invUpSoft) * invUp;
        if (view.touches(c - s.sun * (c.y * invUp), reach)) k.casters.items[k.casters.count++] = i;
        if (view.touches(c, 3 * o.radius)) k.near.items[k.near.count++] = i;
    }
}

struct Drawer {
    Context& k;
    const Camera& cam;
    const Settings& set;
    int minStep, shift, rows; // grid points are minStep = 1 << shift pixels apart
    Sample *leftBorder, *rightBorder;
    uint32_t* fb; // first column of the chunk
    V columns[kChunkWidth + 1];
    float columnSize[kChunkWidth + 1];

    Sample at(int x, int y) {
        Sample* column = x == 0 ? leftBorder : x == kChunkWidth ? rightBorder : k.w.grid + (x >> shift) * rows;
        Sample& p = column[y >> shift];
        Sample v = p;
        if (!v) {
            float sy = (y + 0.5f - kHeight / 2) * kPixel;
            V d = (columns[x] + cam.up * sy) * (1 / sqrtf(columnSize[x] + sy * sy));
            uint32_t id;
            V c = tracePrimary(k, cam.eye, d, set.bounces, id);
            p = v = id << 24 | byteOf(c.x) << 16 | byteOf(c.y) << 8 | byteOf(c.z);
            k.w.pixels++;
        }
        return v;
    }

    // Fills a square from its corners when they agree, or splits it in four.
    void cell(int x, int y, int step) {
        Sample a = at(x, y);
        uint32_t* out = fb + x * kHeight + y;
        if (step == 1) { *out = a << 8 | 0xFF; return; }
        Sample b = at(x + step, y), c = at(x, y + step), d = at(x + step, y + step);
        if (step > minStep) {
            bool same = !(((a ^ b) | (a ^ c) | (a ^ d)) >> 24) &&
                        !((difference(a, b) | difference(a, c) | difference(a, d) | difference(b, c)) & 0xF0F0F0);
            if (!same) {
                int h = step / 2;
                cell(x, y, h); cell(x, y + h, h); cell(x + h, y, h); cell(x + h, y + h, h);
                return;
            }
        }
        // Red and blue share one number, green has its own; each step adds a constant.
        constexpr uint32_t M = 0xFF00FF;
        int bits = step == 8 ? 6 : step == 4 ? 4 : 2;
        uint32_t rbA = (a & M) * step, rbC = (c & M) * step, gA = (a >> 8 & 0xFF) * step, gC = (c >> 8 & 0xFF) * step;
        uint32_t rbAB = (b & M) - (a & M), rbCD = (d & M) - (c & M);
        uint32_t gAB = (b >> 8 & 0xFF) - (a >> 8 & 0xFF), gCD = (d >> 8 & 0xFF) - (c >> 8 & 0xFF);
        for (int i = 0; i < step; i++, out += kHeight) {
            uint32_t rb = rbA * step, rbStep = rbC - rbA, g = gA * step, gStep = gC - gA;
            for (int j = 0; j < step; j++) {
                uint32_t v = (rb >> bits & M) | (g >> bits) << 8;
                if (set.showRays) v = (i | j) ? v >> 2 & 0x3F3F3F : 0xFFFF00;
                out[j] = v << 8 | 0xFF;
                rb += rbStep; g += gStep;
            }
            rbA += rbAB; rbC += rbCD; gA += gAB; gC += gCD;
        }
    }
};

} // namespace

void clearBorders(Borders& b, const Settings& set) {
    int rows = kHeight / kSteps[set.quality].min + 1;
    for (auto& column : b.points) memset(column, 0, rows * sizeof(Sample));
}

void renderChunk(Worker& w, Borders& b, const Scene& s, const Camera& c, const Settings& set, int chunk, uint32_t* fb) {
    int x0 = chunk * kChunkWidth, first = kSteps[set.quality].first, least = kSteps[set.quality].min;
    Context k{s, w, kPixel * least, {}, {}, {}, {}};
    prepare(k, c, x0);
    int rows = kHeight / least + 1;
    memset(w.grid, 0, kChunkWidth / least * rows * sizeof(Sample));
    Drawer d{k, c, set, least, least >> 1, rows, b.points[chunk], b.points[chunk + 1], fb + x0 * kHeight, {}, {}};
    for (int x = 0; x <= kChunkWidth; x += least) {
        float sx = columnAngle(c, x0 + x + 0.5f);
        d.columns[x] = c.forward + c.right * sx;
        d.columnSize[x] = 1 + sx * sx;
    }
    for (int x = 0; x < kChunkWidth; x += first)
        for (int y = 0; y < kHeight; y += first) d.cell(x, y, first);
}

Camera makeCamera(float yaw, float pitch, float distance, float eyeSide, float depth) {
    Camera c;
    float cp = cosf(pitch), sp = sinf(pitch), cy = cosf(yaw), sy = sinf(yaw);
    c.forward = {-sy * cp, -sp, -cy * cp};
    c.right = {cy, 0, -sy};
    c.up = {-sy * sp, cp, -cy * sp};
    // At full depth, far things sit 7 pixels away from the screen plane in each eye.
    c.shift = eyeSide * depth * 7 * kPixel;
    c.eye = V{0, 1.0f, 0} - c.forward * distance + c.right * (c.shift * distance);
    return c;
}

void buildScene(Scene& s, int index, float t, float hx, float hz) {
    s.count = 0;
    s.time = t;
    s.ground = Ground::Checker;
    auto add = [&](V center, float r, V color, float mirror, bool glass = false) {
        s.spheres[s.count++] = {center, color, r, mirror, glass ? 0.45f : 1.0f, glass, r * r, 1 / r, {}, 0, 0};
    };
    if (index == 0) {
        s.name = "Orbit";
        s.sun = normalize({0.6f, 0.75f, 0.45f});
        s.sunColor = {1.0f, 0.93f, 0.8f};
        s.skyLow = {0.72f, 0.83f, 0.95f}; s.skyHigh = {0.22f, 0.45f, 0.85f};
        s.floorA = {0.95f, 0.95f, 0.95f}; s.floorB = {0.25f, 0.28f, 0.36f};
        s.floorMirror = 0.12f;
        add({hx, 1.2f, hz}, 1.2f, {0.95f, 0.95f, 0.97f}, 0.9f);
        static const V colors[4] = {{1, 0.22f, 0.18f}, {1, 0.75f, 0.1f}, {0.2f, 0.85f, 0.35f}, {0.3f, 0.45f, 1}};
        for (int i = 0; i < 4; i++) {
            float a = t * 0.7f + i * 1.5708f;
            add({cosf(a) * 2.4f, 0.45f + fabsf(sinf(t * 2 + i * 0.8f)) * 0.8f, sinf(a) * 2.4f}, 0.45f, colors[i], 0.15f);
        }
        add({cosf(-t * 0.5f) * 3.5f, 0.7f, sinf(-t * 0.5f) * 3.5f}, 0.7f, {0.95f, 1, 0.97f}, 0, true);
    } else if (index == 1) {
        s.name = "Metal wave";
        s.sun = normalize({-0.7f, 0.55f, 0.5f});
        s.sunColor = {1.0f, 0.85f, 0.65f};
        s.skyLow = {0.55f, 0.6f, 0.72f}; s.skyHigh = {0.12f, 0.16f, 0.35f};
        s.floorA = {0.75f, 0.2f, 0.22f}; s.floorB = {0.9f, 0.87f, 0.8f};
        s.floorMirror = 0.1f;
        static const V metal[3] = {{1, 0.78f, 0.35f}, {0.95f, 0.95f, 0.97f}, {0.95f, 0.55f, 0.4f}};
        for (int i = 0; i < 9; i++) {
            int gx = i % 3 - 1, gz = i / 3 - 1;
            add({hx + gx * 1.7f, 0.75f + 0.6f * (1 + sinf(t * 1.8f + gx * 1.1f + gz * 1.7f)), hz + gz * 1.7f},
                0.7f, metal[(i + i / 3) % 3], 0.75f);
        }
    } else if (index == 2) {
        s.name = "Sunset glass";
        s.sun = normalize({0.35f, 0.28f, -0.9f});
        s.sunColor = {1.0f, 0.62f, 0.3f};
        s.skyLow = {0.98f, 0.55f, 0.35f}; s.skyHigh = {0.28f, 0.2f, 0.5f};
        s.floorA = {0.85f, 0.8f, 0.9f}; s.floorB = {0.2f, 0.16f, 0.32f};
        s.floorMirror = 0.25f;
        add({hx, 1.3f, hz}, 1.3f, {1, 0.97f, 0.95f}, 0, true);
        for (int i = 0; i < 5; i++) {
            float a = t * 0.4f + i * 1.2566f;
            V color = {0.55f + 0.45f * cosf(i * 1.2566f), 0.55f + 0.45f * cosf(i * 1.2566f + 2.1f),
                       0.55f + 0.45f * cosf(i * 1.2566f + 4.2f)};
            add({cosf(a) * 3.0f, 0.55f + 0.25f * (1 + sinf(t * 1.5f + i)), sinf(a) * 3.0f}, 0.5f, color, i & 1 ? 0.6f : 0.1f);
        }
    }
 else if (index == 3) {
        s.name = "Newton's cradle";
        s.sun = normalize({-0.45f, 0.8f, 0.55f});
        s.sunColor = {1.0f, 0.95f, 0.88f};
        s.skyLow = {0.5f, 0.56f, 0.62f}; s.skyHigh = {0.1f, 0.13f, 0.2f};
        s.floorA = {0.42f, 0.24f, 0.13f}; s.floorB = {0.16f, 0.09f, 0.06f};
        s.floorMirror = 0.3f;
        // The end balls take turns: each swings out and back for half of the time.
        constexpr float length = 3.2f;
        float swing = sinf(t * 3) * 0.75f;
        for (int i = 0; i < 5; i++) {
            float a = i == 0 && swing < 0 ? swing : i == 4 && swing > 0 ? swing : 0;
            add({hx + (i - 2) * 1.11f + length * sinf(a), 0.85f + length * (1 - cosf(a)), hz}, 0.55f,
                i == 2 ? V{1, 0.78f, 0.35f} : V{0.93f, 0.94f, 0.97f}, 0.85f);
        }
    } else if (index == 4) {
        s.name = "Moonlit water";
        s.ground = Ground::Water;
        s.sun = normalize({-0.25f, 0.32f, -0.9f});
        s.sunColor = {0.85f, 0.9f, 1.0f};
        s.skyLow = {0.2f, 0.27f, 0.42f}; s.skyHigh = {0.03f, 0.05f, 0.14f};
        s.floorA = {0.01f, 0.05f, 0.09f};
        s.floorMirror = 0.25f;
        add({hx, 1.7f + 0.15f * sinf(t), hz}, 1.2f, {0.95f, 0.96f, 1}, 0.9f);
        static const V lamps[4] = {{1, 0.35f, 0.2f}, {1, 0.8f, 0.3f}, {0.3f, 0.9f, 0.7f}, {0.8f, 0.4f, 1}};
        for (int i = 0; i < 4; i++) {
            float a = t * 0.35f + i * 1.5708f;
            add({cosf(a) * 2.9f, 0.8f + 0.25f * sinf(t * 1.3f + i * 1.7f), sinf(a) * 2.9f}, 0.45f, lamps[i], 0.1f);
            s.spheres[s.count - 1].glow = 0.85f + 0.15f * sinf(t * 2.3f + i * 2);
        }
    } else {
        s.name = "Zero gravity";
        s.ground = Ground::None;
        s.sun = normalize({0.7f, 0.4f, 0.6f});
        s.sunColor = {1.0f, 0.92f, 0.85f};
        s.skyLow = {0.02f, 0.03f, 0.1f}; s.skyHigh = {0.1f, 0.04f, 0.2f};
        s.mist = {0.32f, 0.16f, 0.42f};
        // A double helix: one strand of metal, one of glass and color.
        for (int i = 0; i < 10; i++) {
            int step = i / 2;
            float a = t * 0.8f + step * 0.75f + (i & 1) * 3.1416f;
            V center = {hx + cosf(a) * 1.15f, 1 + (step - 2) * 0.92f, hz + sinf(a) * 1.15f};
            if (i & 1) {
                bool glass = step % 2 == 0;
                add(center, 0.45f, glass ? V{0.85f, 0.97f, 1} : V{0.1f, 0.65f, 0.95f}, glass ? 0 : 0.25f, glass);
            }
            else add(center, 0.45f, step % 2 ? V{0.95f, 0.95f, 0.97f} : V{1, 0.75f, 0.4f}, 0.8f);
        }
    }

    for (int i = 0; i < s.count; i++) {
        s.all[i] = i;
        Sphere& a = s.spheres[i];
        for (int j = 0; j < s.count; j++) {
            const Sphere& o = s.spheres[j];
            V oc = o.center - a.center;
            float b = dot(oc, s.sun), far = b + a.radius;
            if (i == j || far <= 0) continue;
            float reach = a.radius + o.radius + far * kSoftness;
            if (dot(oc, oc) - b * b < reach * reach) a.blockers[a.blockerCount++] = j;
        }
    }
}
