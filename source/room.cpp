#include "room.h"
#include "shading.h"

namespace {

constexpr float kBeamGlow = 0.13f, kBeamCore = 0.04f; // radii
constexpr float kSoftness = 0.05f; // growth of shadow edges with distance
constexpr float kDoorFrame = 0.14f;

inline float inverseOf(float v) { return 1 / (fabsf(v) > 1e-5f ? v : v < 0 ? -1e-5f : 1e-5f); }

// Darkness of the seams between panels. They widen and fade with distance, instead of flickering.
inline float seam(float v, float period, float pixel) {
    float width = 3 * pixel;
    if (width < 0.03f) width = 0.03f;
    if (width > 0.4f) return 0;
    float u = v / period;
    u = fabsf(u - whole(u) - 0.5f);
    float d = (0.5f - u) * period;
    return d < width ? (1 - d / width) * (0.03f / width) : 0;
}

// Into the space of a turned box, where its front is -z.
inline V turnIn(const RoomBox& b, V v) {
    return {v.x * b.turnCos - v.z * b.turnSin, v.y, v.x * b.turnSin + v.z * b.turnCos};
}
inline V turnOut(const RoomBox& b, V v) {
    return {v.x * b.turnCos + v.z * b.turnSin, v.y, -v.x * b.turnSin + v.z * b.turnCos};
}

inline float corner(float distance) { // darkness near the edges of the room
    if (distance > 0.8f) return 0;
    float x = 1 - distance * 1.25f;
    return x * x * 0.3f;
}

// Metal bars that hold the glass roof
inline float bar(float v, float blur) {
    float u = v * 0.5f + 0.25f;
    u = fabsf(u - whole(u) - 0.5f) * 2; // distance to the bar
    return clamp01((0.07f + blur - u) / (2 * blur)) * fminf(1, 0.07f / blur);
}

V skyAt(const Room& r, V d) {
    float h = clamp01(d.y);
    V c = mix(r.skyLow, r.skyHigh, h * (2 - h));
    float g = dot(d, r.sun);
    if (g > 0.6f) {
        float g2 = g * g, g4 = g2 * g2, g8 = g4 * g4, g16 = g8 * g8, g32 = g16 * g16, g64 = g32 * g32;
        float g128 = g64 * g64, g256 = g128 * g128, g512 = g256 * g256;
        c = c + r.sunColor * (g8 * 0.18f + g512 * 1.3f);
    }
    return c;
}

} // namespace

void finishRoom(Room& r) {
    r.all.boxCount = r.boxCount; r.all.ballCount = r.ballCount; r.all.beamCount = r.beamCount;
    for (int i = 0; i < r.boxCount; i++) { r.all.boxes[i] = i; r.boxes[i].reach = sqrtf(dot(r.boxes[i].half, r.boxes[i].half)); }
    for (int i = 0; i < r.ballCount; i++) r.all.balls[i] = i;
    for (int i = 0; i < r.beamCount; i++) r.all.beams[i] = i;
    r.casters = RoomList();
    for (int i = 0; i < r.boxCount; i++) if (r.boxes[i].shadow) r.casters.boxes[r.casters.boxCount++] = i;
    for (int i = 0; i < r.ballCount; i++) if (r.balls[i].glow < 0.35f) r.casters.balls[r.casters.ballCount++] = i;
}

void RoomView::prepare(const Room& r, Worker& w, const Camera& c, int x0, int step, int widest) {
    room = &r; worker = &w; eye = c.eye; pixel = kPixel * (step < 2 ? 2 : step); // thinner lines would break up between traced points
    coarse = kPixel * widest * 0.6f;
    float s0 = columnAngle(c, x0), s1 = columnAngle(c, x0 + kChunkWidth + 1);
    // The floor shows what would be seen from below it, in the same room.
    Camera below = c;
    below.eye.y = -below.eye.y; below.forward.y = -below.forward.y;
    Wedge view(c, s0, s1), mirror(below, s0, s1);
    float margin = fmaxf(kBeamGlow, 12 * coarse); // rooms are smaller than 12
    auto crosses = [&](const Wedge& g, const RoomBeam& b) {
        V a = b.from - g.eye, e = a + b.direction * b.length;
        auto outside = [&](V n, float size) { return dot(a, n) < -margin * size && dot(e, n) < -margin * size; };
        return !outside(g.forward, 1) && !outside(g.left, g.leftSize) && !outside(g.right, g.rightSize);
    };
    direct = mirrored = RoomList();
    auto fill = [&](RoomList& list, const Wedge& g) {
        for (int i = 0; i < r.boxCount; i++)
            if (g.touches(r.boxes[i].center, r.boxes[i].reach)) list.boxes[list.boxCount++] = i;
        for (int i = 0; i < r.ballCount; i++)
            if (g.touches(r.balls[i].center, r.balls[i].radius)) list.balls[list.ballCount++] = i;
        for (int i = 0; i < r.beamCount; i++)
            if (crosses(g, r.beams[i])) list.beams[list.beamCount++] = i;
    };
    fill(direct, view);
    fill(mirrored, mirror);
}

V RoomView::trace(V d, int bounces, uint32_t& id) const { return look(eye, d, direct, bounces, true, id); }

// Not detailed: only the walls count. Used for what is seen in a mirror inside a mirror.
float RoomView::sunlight(V p, int skipBall, bool detailed) const {
    const Room& r = *room;
    V s = r.sun;
    worker->rays++;
    // Through the roof, or stopped by a wall?
    float up = (r.high.y - p.y) / s.y, soft = 0.02f + up * kSoftness;
    float x = p.x + s.x * up, z = p.z + s.z * up;
    float inside = fminf(fminf(x - r.low.x, r.high.x - x), fminf(z - r.low.z, r.high.z - z));
    float light = clamp01(0.5f + inside / (2 * soft));
    if (light <= 0) return 0;
    if (!detailed) return light;
    light *= (1 - 0.45f * bar(x, soft)) * (1 - 0.45f * bar(z, soft));
    for (int i = 0; i < r.casters.boxCount; i++) {
        const RoomBox& b = r.boxes[r.casters.boxes[i]];
        V m = b.center - p;
        float along = dot(m, s);
        if (along < -b.reach || dot(m, m) - along * along > b.reach * b.reach) continue;
        V e = turnIn(b, s);
        m = turnIn(b, m);
        V k = {inverseOf(e.x), inverseOf(e.y), inverseOf(e.z)};
        float hx = b.half.x * fabsf(k.x), hy = b.half.y * fabsf(k.y), hz = b.half.z * fabsf(k.z);
        float in = fmaxf(m.x * k.x - hx, fmaxf(m.y * k.y - hy, m.z * k.z - hz));
        float out = fminf(m.x * k.x + hx, fminf(m.y * k.y + hy, m.z * k.z + hz));
        if (out < 0.01f || in >= out) continue;
        if (in < 0) in = 0;
        // A ray that only clips an edge is partly lit: the farther the box, the softer.
        light *= 1 - clamp01((out - in) / (0.02f + in * 0.25f));
        if (light < 0.01f) return 0;
    }
    for (int i = 0; i < r.casters.ballCount; i++) {
        const RoomBall& b = r.balls[r.casters.balls[i]];
        if (r.casters.balls[i] == skipBall) continue;
        V m = b.center - p;
        float along = dot(m, s);
        if (along <= 0) continue;
        float d2 = dot(m, m) - along * along, edge = along * kSoftness + 0.01f, outer = b.radius + edge;
        if (d2 >= outer * outer) continue;
        float v = clamp01((sqrtf(d2 > 0 ? d2 : 0) - b.radius + edge) / (2 * edge));
        light *= 1 - (1 - v * v * (3 - 2 * v)) * (b.glass ? 0.45f : 1);
    }
    return light;
}

V RoomView::light(V p, V n, float open, int skipBall, bool detailed) const {
    const Room& r = *room;
    V sum = mix(V{0.34f, 0.36f, 0.4f}, V{0.46f, 0.54f, 0.68f}, 0.5f + 0.5f * n.y) * open;
    float facing = dot(n, r.sun);
    if (facing > 0) sum = sum + r.sunColor * (0.85f * facing * sunlight(p, skipBall, detailed));
    for (int i = 0; i < r.lightCount; i++) {
        V gap = r.lights[i].position - p;
        float d2 = dot(gap, gap);
        if (d2 > 4) continue;
        float f = 1 - d2 * 0.25f;
        sum = sum + r.lights[i].color * (f * f);
    }
    // The beams light what they pass, from their closest point.
    for (int i = 0; i < r.beamCount; i++) {
        const RoomBeam& b = r.beams[i];
        V w = p - b.from;
        float u = dot(w, b.direction);
        u = u < 0 ? 0 : u > b.length ? b.length : u;
        V gap = w - b.direction * u;
        float d2 = dot(gap, gap);
        if (d2 > 1.2f) continue;
        float f = 1 - d2 * (1 / 1.2f);
        sum = sum + b.color * (f * f * f * 0.9f);
    }
    return sum;
}

V RoomView::roof(V p, V d, float t) const {
    float blur = 0.01f + t * pixel * 1.5f;
    float metal = fmaxf(bar(p.x, blur), bar(p.z, blur));
    return mix(skyAt(*room, d), V{0.3f, 0.33f, 0.38f}, metal);
}

V RoomView::wall(V p, V d, V inverse, float t, int axis, bool detailed, float& shine) const {
    const Room& r = *room;
    float along = axis == 0 ? p.z : p.x;
    float low = axis == 0 ? r.low.z : r.low.x, high = axis == 0 ? r.high.z : r.high.x;
    float size = t * pixel * fminf(fabsf(axis == 0 ? inverse.x : inverse.z), 4);
    V n = axis == 0 ? V{d.x > 0 ? -1.0f : 1.0f, 0, 0} : V{0, 0, d.z > 0 ? -1.0f : 1.0f};

    if (axis == 2 && d.z < 0) { // the door
        const RoomDoor& door = r.door;
        float side = fabsf(p.x - door.x) - door.width * 0.5f, top = p.y - door.height;
        float out = side > top ? side : top;
        if (out < kDoorFrame) {
            if (out > 0) return door.color;
            if (p.y < door.open * door.height) return V{0.72f, 0.88f, 1} * (0.8f + 0.12f * p.y); // light behind it
            shine = 0.55f; // polished steel
            float line = fabsf(p.x - door.x) < 0.03f + size ? 0.4f : 1;
            return V{0.5f, 0.55f, 0.62f} * light(p, n, line, -1, detailed);
        }
    }
    float open = 1 - corner(p.y) - corner(along - low) - corner(high - along);
    float paint = 0.86f * (1 - 0.45f * clamp01(seam(along, 1.6f, size) + seam(p.y, 1.5f, t * pixel)));
    if (p.y < 0.14f) paint = 0.3f; // skirting
    return V{0.97f, 0.99f, 1} * light(p, n, open, -1, detailed) * paint;
}

V RoomView::floor(V p, V d, float t, float down, int depth, bool primary) const {
    const Room& r = *room;
    // Polished tiles in two greys, averaged where they get smaller than the traced points
    float blur = 0.01f + t * pixel * fminf(down, 5);
    auto tile = [&](float v) { // -1..1, period 2
        float u = v * 0.5f;
        u = fabsf(u - whole(u) - 0.5f) * 4 - 1; // 2 units per unit of length
        return clamp01(0.5f + u / (4 * blur)) * 2 - 1;
    };
    float board = 0.5f + 0.5f * tile(p.x + 0.5f) * tile(p.z + 0.5f);
    float open = 1 - corner(p.x - r.low.x) - corner(r.high.x - p.x) - corner(p.z - r.low.z) - corner(r.high.z - p.z);
    V c = mix(V{0.3f, 0.33f, 0.39f}, V{0.78f, 0.8f, 0.82f}, board) * light(p, {0, 1, 0}, open, -1, depth > 0);
    if (depth <= 0) return c;
    float f = 1 + d.y;
    f = 0.24f + 0.6f * f * f * f * f;
    uint32_t unused;
    V up = {d.x, -d.y, d.z};
    V seen = primary ? look({eye.x, -eye.y, eye.z}, up, mirrored, depth - 1, false, unused)
                     : look(p, up, r.all, depth - 1, false, unused);
    return mix(c, seen, f);
}

V RoomView::box(const RoomBox& b, V p, V d, int axis, int depth, bool detailed, uint32_t& id) const {
    V q = turnIn(b, p - b.center);
    V n = {0, 0, 0};
    if (axis == 0) n.x = q.x > 0 ? 1 : -1;
    else if (axis == 1) n.y = q.y > 0 ? 1 : -1;
    else n.z = q.z > 0 ? 1 : -1;
    id = id * 6 + axis * 2 + (n.x + n.y + n.z > 0);
    bool front = axis == 2 && n.z < 0;
    n = turnOut(b, n);
    V outside = p + n * 2e-3f; // so that shadow and mirror rays do not start in the box
    float into = dot(d, n), f = clamp01(1 + into);
    f = f * f * f * f * f;
    V back = d - n * (2 * into);
    uint32_t child = 0;

    if (b.kind == RoomBox::Plain) {
        V c = b.color * (light(outside, n, 1, -1, detailed) + V{1, 1, 1} * b.glow);
        if (b.shine <= 0 || depth <= 0) return c;
        return mix(c, look(outside, back, room->all, depth - 1, false, child), b.shine + (1 - b.shine) * f);
    }

    // A chrome cube. Position on the face, -1..1
    float u = axis == 0 ? q.z / b.half.z : q.x / b.half.x, v = axis == 1 ? q.z / b.half.z : q.y / b.half.y;
    float rim = fmaxf(fabsf(u), fabsf(v));
    if (rim > 0.87f) return V{0.35f, 0.38f, 0.44f} * light(outside, n, 1, -1, detailed) + V{0.2f, 0.75f, 1} * b.glow;
    if (axis == 1) { // on top, an arrow to the front
        float along = -v, side = fabsf(u);
        if (along < 0.62f && along > -0.5f && side < (along > 0 ? 0.62f - along : 0.2f)) return b.color;
    }
    if (front) { // the lens
        float r2 = u * u + v * v;
        if (r2 < 0.1f) return mix(V{1, 1, 1}, b.color, r2 * 10);
        if (r2 < 0.2f) return b.color * 0.8f;
    }
    V seen = depth > 0 ? look(outside, back, room->all, depth - 1, false, child) : skyAt(*room, back);
    id = id * 31 + child;
    return seen * mix(V{0.62f, 0.76f, 0.9f}, V{1, 1, 1}, f) + V{0.03f, 0.04f, 0.06f};
}

V RoomView::ball(int index, V p, V d, int depth, bool detailed, uint32_t& id) const {
    const RoomBall& b = room->balls[index];
    V n = (p - b.center) * (1 / b.radius);
    float facing = -dot(d, n), f = clamp01(1 - facing);
    f = f * f * f * f * f;
    V back = d + n * (2 * facing);
    uint32_t child = 0;
    if (b.glass) { // bent on the way in and on the way out
        constexpr float in = 1 / 1.5f, out = 1.5f;
        V d1 = d * in + n * (in * facing - sqrtf(1 - in * in * (1 - facing * facing)));
        V p2 = p + d1 * (-2 * b.radius * dot(d1, n)), n2 = (p2 - b.center) * (1 / b.radius);
        float cos2 = dot(d1, n2), k = 1 - out * out * (1 - cos2 * cos2);
        V d2 = d1 * out + n2 * (sqrtf(k > 0 ? k : 0) - out * cos2);
        V through = depth > 0 ? look(p2, d2, room->all, depth - 1, false, child) : skyAt(*room, d2);
        id = id * 31 + child;
        return mix(through * b.color + b.color * b.glow, skyAt(*room, back), 0.05f + 0.9f * f);
    }
    V c = b.color * (light(p, n, 1, index, detailed) + V{1, 1, 1} * b.glow);
    float amount = b.mirror + (1 - b.mirror) * f * 0.7f;
    if (amount > 0.03f && b.glow < 1) {
        V seen = depth > 0 ? look(p, back, room->all, depth - 1, false, child) : skyAt(*room, back);
        if (amount > 0.4f) id = id * 31 + child;
        c = mix(c, seen * mix(b.color, V{1, 1, 1}, 0.4f + 0.6f * f), amount);
    }
    float h = dot(back, room->sun);
    if (h > 0.8f && facing > 0) { // glint of the sun
        h *= h; h *= h; h *= h; h *= h; h *= h;
        c = c + room->sunColor * (h * 0.7f);
    }
    return c;
}

V RoomView::look(V o, V d, const RoomList& list, int depth, bool primary, uint32_t& id) const {
    const Room& r = *room;
    worker->rays++;
    V inverse = {inverseOf(d.x), inverseOf(d.y), inverseOf(d.z)};
    // The walls: the first one on the way out of the room
    float t = ((d.x > 0 ? r.high.x : r.low.x) - o.x) * inverse.x;
    int axis = 0;
    float ty = ((d.y > 0 ? r.high.y : r.low.y) - o.y) * inverse.y, tz = ((d.z > 0 ? r.high.z : r.low.z) - o.z) * inverse.z;
    if (ty < t) { t = ty; axis = 1; }
    if (tz < t) { t = tz; axis = 2; }

    int hitBox = -1, hitBall = -1;
    for (int i = 0; i < list.boxCount; i++) {
        const RoomBox& b = r.boxes[list.boxes[i]];
        V m = b.center - o;
        // Skip most boxes with a cheap test on the sphere around them
        float along = dot(m, d), reach2 = b.reach * b.reach;
        if (along < -b.reach || dot(m, m) - along * along > reach2) continue;
        V k = inverse;
        if (b.turnSin != 0) {
            V e = turnIn(b, d);
            m = turnIn(b, m);
            k = {inverseOf(e.x), inverse.y, inverseOf(e.z)};
        }
        float mx = m.x * k.x, my = m.y * k.y, mz = m.z * k.z;
        float hx = b.half.x * fabsf(k.x), hy = b.half.y * fabsf(k.y), hz = b.half.z * fabsf(k.z);
        float in = mx - hx, out = fminf(mx + hx, fminf(my + hy, mz + hz));
        int side = 0;
        if (my - hy > in) { in = my - hy; side = 1; }
        if (mz - hz > in) { in = mz - hz; side = 2; }
        if (in < 1e-3f || in >= out || in >= t) continue;
        t = in; hitBox = list.boxes[i]; axis = side;
    }
    for (int i = 0; i < list.ballCount; i++) {
        const RoomBall& b = r.balls[list.balls[i]];
        V m = b.center - o;
        float along = dot(m, d);
        if (along <= 0) continue;
        float disc = b.radius * b.radius - dot(m, m) + along * along;
        if (disc <= 0) continue;
        float in = along - sqrtf(disc);
        if (in > 1e-3f && in < t) { t = in; hitBall = list.balls[i]; }
    }

    V p = o + d * t, c;
    bool detailed = depth > 0 && &list != &mirrored; // shadows are too faint to see in the floor
    if (hitBall >= 0) {
        id = 100 + hitBall;
        c = ball(hitBall, p, d, depth, detailed, id);
    } else if (hitBox >= 0) {
        id = 20 + hitBox;
        c = box(r.boxes[hitBox], p, d, axis, depth, detailed, id);
    } else if (axis == 1 && d.y < 0) {
        id = 1;
        c = floor(p, d, t, -inverse.y, depth, primary);
    } else if (axis == 1) {
        id = 2;
        c = roof(p, d, t);
    } else {
        id = 3 + axis * 2 + (axis == 0 ? d.x > 0 : d.z > 0);
        float shine = 0;
        c = wall(p, d, inverse, t, axis, detailed, shine);
        if (shine > 0) {
            id += 10; // the door
            if (depth > 0) {
                V back = axis == 0 ? V{-d.x, d.y, d.z} : V{d.x, d.y, -d.z};
                uint32_t child;
                c = mix(c, look(p, back, r.all, depth - 1, false, child), shine);
            }
        }
    }
    id = (id & 0xFF) ? id & 0xFF : 255; // it has one byte, and 0 is taken

    // Beams: closest approach between two lines. They cover what is behind, to show on white walls.
    // They never look thinner than the traced points can catch.
    float glow = fmaxf(kBeamGlow, t * coarse), core = fmaxf(kBeamCore, t * pixel * 0.5f);
    float glow2 = glow * glow, core2 = core * core;
    for (int i = 0; i < list.beamCount; i++) {
        const RoomBeam& b = r.beams[list.beams[i]];
        V w = o - b.from, s = b.direction;
        float ds = dot(d, s), apart = 1 - ds * ds;
        V m = {s.y * w.z - s.z * w.y, s.z * w.x - s.x * w.z, s.x * w.y - s.y * w.x};
        float q = dot(d, m);
        if (q * q > glow2 * apart && apart > 0.01f) continue;
        float dw = dot(d, w), sw = dot(s, w);
        float along = apart > 0.01f ? (sw - ds * dw) / apart : sw;
        along = along < 0 ? 0 : along > b.length ? b.length : along;
        float at = along * ds - dw; // distance on the ray
        if (at <= 0.05f || at > t + core) continue;
        V gap = w + d * at - s * along;
        float d2 = dot(gap, gap);
        if (d2 >= glow2) continue;
        float halo = 1 - d2 / glow2, middle = clamp01(1 - d2 / core2);
        c = mix(c, b.color, halo * halo * 0.8f);
        c = mix(c, V{1, 1, 1}, middle * 0.8f);
    }
    return c;
}
