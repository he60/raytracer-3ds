#include "forest.h"
#include "shading.h"
#ifdef EMBER
#include "fire.h"
#include "stones.h"
#endif

namespace {

#ifdef EMBER
constexpr int kFlakes = 120; // more snow, behind the other sparks
constexpr int kSparks = 46; // the last one is the Wisp, before it the second ember
V trail[24];                // where the Wisp was, each a twenty-fifth of a second apart
float trailTime;
#else
constexpr int kSparks = 44;
#endif
constexpr int kStars = 60;
constexpr float kBox = 16; // sparks fill a box around the head; the forest repeats after 4 of them

struct Spark { V position, color; float radius; bool light; };
Spark sparks[kSparks];
#ifdef EMBER
Spark flakes[kFlakes];
V lit(V at) { // snow in the light of the fire and of the torch
    V to = fire.light - at, to2 = torch.light - at;
    return V{0.3f, 0.36f, 0.48f} * ((0.5f + 0.6f * moon.light) * (1 - 0.35f * moon.dark) + 2 * (1 - forest.light.night)) + fire.color * (fire.power * 0.3f / (1 + dot(to, to))) + torch.color * (torch.power * (lantern.on ? 0.5f : 0.2f) / (1 + dot(to2, to2)));
}
#endif

float hash(int i) {
    uint32_t v = (uint32_t)i * 2654435761u;
    v = (v ^ v >> 15) * 2246822519u;
    return ((v ^ v >> 13) >> 8) * (1.0f / 16777216);
}
// Offset from the head, always inside the box.
float around(float v) { return v - kBox * floorf(v * (1 / kBox) + 0.5f); }

void dot2d(uint32_t* fb, float x, float y, float radius, V color, bool light) {
#ifdef EMBER
    color = color * (forest.dim * (1 / 256.0f));
#endif
    int x0 = (int)(x - radius), x1 = (int)(x + radius), y0 = (int)(y - radius), y1 = (int)(y + radius);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > kWidth - 1) x1 = kWidth - 1;
    if (y1 > kHeight - 1) y1 = kHeight - 1;
    float inv = 1 / (radius * radius);
    const float to[3] = {color.x * 255, color.y * 255, color.z * 255};
    for (int i = x0; i <= x1; i++)
        for (int j = y0; j <= y1; j++) {
            float dx = i + 0.5f - x, dy = j + 0.5f - y, a = 1 - (dx * dx + dy * dy) * inv;
            if (a <= 0) continue;
            a = light ? a * a * a : a > 0.4f ? 1 : a * 2.5f;
            uint32_t& pixel = fb[i * kHeight + j];
            uint32_t c = pixel, out = 0xFF;
            for (int k = 0; k < 3; k++) {
                int bits = 24 - 8 * k, old = c >> bits & 255;
                int v = (int)(light ? old + to[k] * a : old + (to[k] - old) * a);
                out |= (uint32_t)(v > 255 ? 255 : v) << bits;
            }
            pixel = out;
        }
}

} // namespace

void moveSparks(V head, V forward) {
    const Light& l = forest.light;
    float t = forest.time;
#ifdef EMBER
    bool snow = forest.season.snow > 0.85f; // the last flakes fall before it melts
    float falling = clamp01((forest.season.snow - 0.85f) * 8);
#else
    bool snow = forest.season.snow > 0;
#endif
    float fireflies = snow ? 0 : clamp01(l.night * 2 - 0.8f), day = 0.15f + 0.85f * (1 - l.night);
#ifdef EMBER
    fireflies *= forest.fireflies;
    auto beside = [&](V v) { // the copy of it next to the head
        v.x -= kTile * floorf((v.x - head.x) / kTile + 0.5f); v.z -= kTile * floorf((v.z - head.z) / kTile + 0.5f);
        return v;
    };
    if (t < trailTime || t > trailTime + 1) trailTime = t - 1;
    for (; trailTime + 0.04f <= t; trailTime += 0.04f) {
        for (int i = 23; i > 0; i--) trail[i] = trail[i - 1];
        trail[0] = wisp.at;
    }
#endif
#ifdef EMBER
    if (snow)
        for (int i = 0; i < kFlakes; i++) {
            float a = hash(i * 3 + 7000) * kBox, b = hash(i * 3 + 7001), c = hash(i * 3 + 7002) * kBox, e = b * 60, down = b * 40 + t * (0.5f + 0.4f * hash(i + 7900));
            float dx = around(a + 0.4f * sinf(t * 0.9f + e) + t * 0.3f - head.x) * 0.7f, dz = around(c + 0.4f * cosf(t * 0.7f + e) - head.z) * 0.7f;
            Spark& s = flakes[i];
            s.position = {head.x + dx, 5 - fmodf(down, 5), head.z + dz};
            s.color = lit(s.position);
            s.radius = 0.026f * falling * clamp01((kBox * 0.35f - fmaxf(fabsf(dx), fabsf(dz))) * 0.7f);
            s.light = false;
        }
#endif
    forest.lampCount = 0;
    float distances[4];
    for (int i = 0; i < kSparks; i++) {
        float a = hash(i * 5) * kBox, b = hash(i * 5 + 1), c = hash(i * 5 + 2) * kBox, e = hash(i * 5 + 3) * 6.28f;
        Spark& s = sparks[i];
        V p;
#ifdef EMBER
        if (i == kSparks - 1) {
            s.position = beside(wisp.at);
            s.color = V{1.5f, 1.15f, 0.75f} * wisp.real;
            s.radius = 0.075f;
            s.light = true;
            if (!wisp.traced && wisp.real > 0 && forest.lampCount < 4) forest.lamps[forest.lampCount++] = {s.position, V{0.9f, 0.6f, 0.35f} * wisp.real};
            continue;
        }
        if (i == kSparks - 2) {
            float beat = 0.8f + 0.2f * sinf(t * 2.1f);
            s.position = beside(coal.at);
            s.color = coal.color * (coal.light * beat);
            s.radius = 0.055f;
            s.light = true;
            if (coal.light > 0 && forest.lampCount < 4) forest.lamps[forest.lampCount++] = {s.position + V{0, 0.12f, 0}, coal.color * (0.58f * coal.light * beat)};
            continue;
        }
        if (i < 18 && wisp.real > 0 && (wisp.traced || i % 3 == 0)) { // what the Wisp leaves behind
            float life = t * (0.9f + 0.5f * b) + e, up = life - floorf(life), spin = e * 7 + floorf(life) * 2.4f;
            s.position = beside(trail[(int)(up * 23)]) + V{cosf(spin) * 0.16f * up, 0.05f * sinf(spin * 3) - 0.3f * up * up, sinf(spin) * 0.16f * up};
            s.color = V{1.3f, 0.75f, 0.35f} * ((1 - up) * wisp.real);
            s.radius = 0.014f;
            s.light = true;
            continue;
        }
        if (i < 18) { // glowing bits that rise from the fire
            float life = t * (0.28f + 0.25f * b) + e, up = life - floorf(life), spin = e * 7 + floorf(life) * 2.4f + up * 3;
            s.position = fire.base + V{cosf(spin) * (0.12f + 0.45f * up), 0.5f + up * (1.6f + b * 1.8f), sinf(spin) * (0.12f + 0.45f * up)};
            s.color = V{1.6f, 0.6f, 0.12f} * ((1 - up) * (wisp.traced ? 0 : fire.level));
            s.radius = 0.013f;
            s.light = true;
            continue;
        }
#endif
        if (fireflies > 0) {
            p = {a + 0.9f * sinf(t * 0.4f + e), 0.35f + b * 1.7f + 0.25f * sinf(t * 0.7f + e * 3), c + 0.9f * cosf(t * 0.33f + e * 2)};
            float blink = clamp01(0.75f + sinf(t * 1.3f + e * 5));
            s.color = V{0.75f, 1, 0.25f} * (blink * fireflies);
            s.radius = 0.055f;
            s.light = true;
        } else if (snow || forest.season.litterAmount > 0.6f) { // snow or leaves
            float fall = snow ? 0.55f + 0.4f * b : 0.45f + 0.35f * b, height = snow ? 6 : 7;
            float down = b * 40 + t * fall;
            p = {a + 0.35f * sinf(t * 1.1f + e) + t * 0.25f, height - fmodf(down, height), c + 0.35f * cosf(t * 0.9f + e)};
            s.color = snow ? V{0.9f, 0.94f, 1} * (0.35f + 0.65f * day) : (i & 1 ? V{0.95f, 0.55f, 0.12f} : V{0.85f, 0.3f, 0.1f}) * day;
#ifdef EMBER
            float glow = clamp01(0.12f + 0.88f * (1 - l.night) + 0.6f * fire.power * fire.direct); // in the light of the fire, not black in front of it
            if (snow) s.color = lit({head.x + around(p.x - head.x), p.y, head.z + around(p.z - head.z)});
            if (!snow) s.color = (i & 1 ? V{0.95f, 0.5f, 0.12f} : V{0.8f, 0.3f, 0.1f}) * glow;
#endif
            s.radius = snow ? 0.018f : 0.035f;
#ifdef EMBER
            if (snow) s.radius *= falling;
            if (!snow) s.radius *= clamp01(glow * 6 - 0.9f); // unlit leaves would be black dots
#endif
            s.light = false;
        } else { // pollen
            p = {a + 0.5f * sinf(t * 0.3f + e), 0.4f + b * 2.6f + 0.2f * sinf(t * 0.5f + e), c + t * 0.12f};
            s.color = V{0.5f, 0.45f, 0.28f} * (1 - l.night);
            s.radius = 0.014f;
            s.light = true;
        }
        float dx = around(p.x - head.x), dz = around(p.z - head.z);
        float edge = clamp01((kBox / 2 - fmaxf(fabsf(dx), fabsf(dz))) * 0.7f); // nothing pops up
        if (s.light) s.color = s.color * edge; else s.radius *= edge;
        s.position = {head.x + dx, p.y, head.z + dz};
        if (fireflies <= 0) continue;
        // The closest ones to what is ahead light up their surroundings.
        float ax = dx - forward.x * 3, az = dz - forward.z * 3, d2 = ax * ax + az * az;
        int at = forest.lampCount;
        while (at > 0 && distances[at - 1] > d2) at--;
        if (at == 4) continue;
        if (forest.lampCount < 4) forest.lampCount++;
        for (int j = forest.lampCount - 1; j > at; j--) { forest.lamps[j] = forest.lamps[j - 1]; distances[j] = distances[j - 1]; }
        forest.lamps[at] = {s.position, V{0.22f, 0.3f, 0.06f} * s.color.y};
        distances[at] = d2;
    }
}

void drawSparks(int eye, const Camera& c, uint32_t* fb) {
    auto project = [&](V v, float& x, float& y, float& ahead) {
        ahead = dot(v, c.forward);
        if (ahead < 0.25f) return false;
        x = (dot(v, c.right) / ahead + c.shift) / kPixel + kWidth / 2;
        y = dot(v, c.up) / ahead / kPixel + kHeight / 2;
        return x > -20 && x < kWidth + 20 && y > -20 && y < kHeight + 20;
    };
    float x, y, ahead;
    if (forest.light.night > 0.5f)
        for (int i = 0; i < kStars; i++) {
            float turn = hash(i + 1000) * 6.2832f, up = 0.12f + 0.8f * hash(i + 2000), flat = sqrtf(1 - up * up);
            V d = {cosf(turn) * flat, up, sinf(turn) * flat};
            if (!project(d * 1000, x, y, ahead) || !visible(eye, c.eye, d, 1000)) continue;
            float shine = (0.3f + 0.7f * hash(i + 3000)) * (forest.light.night - 0.5f) * 2 * clamp01(up * 3 - 0.3f);
            dot2d(fb, x, y, 1.3f, V{0.8f, 0.88f, 1} * shine, true);
        }
    for (const Spark& s : sparks) {
        if (s.radius <= 0) continue;
#ifdef EMBER
        bool isWisp = &s == &sparks[kSparks - 1];
        if (isWisp && wisp.mirrored <= 0) continue;
        if (&s == &sparks[kSparks - 2] && coal.light <= 0) continue;
        if (!isWisp && s.light && s.color.x <= 0 && s.color.y <= 0) continue;
#endif
        V v = s.position - c.eye;
        float far = sqrtf(dot(v, v)), least = s.light ? 1.2f : 0.8f;
#ifdef EMBER
        if (!isWisp || wisp.real > 0)
#endif
        if (project(v, x, y, ahead) && visible(eye, c.eye, v * (1 / far), far)) {
            float r = s.radius / (ahead * kPixel);
            dot2d(fb, x, y, fminf(fmaxf(r, least), 14), s.color, s.light);
            if (s.light && forest.light.night > 0.5f) dot2d(fb, x, y, fminf(r * 4, 40), s.color * 0.3f, true); // halo
        }
        if (forest.light.night < 0.5f || !s.light) continue;
        // Its reflection, where the ray to its mirror image crosses the river.
        v.y = 2 * kWater - s.position.y - c.eye.y;
        if (!project(v, x, y, ahead)) continue;
        float part = (kWater - c.eye.y) / v.y;
        V p = c.eye + v * part;
        if (riverDistance(p.x, p.z) > -0.1f) continue;
        far = sqrtf(dot(v, v));
        if (!visible(eye, c.eye, v * (1 / far), far * part * 0.86f)) continue;
        float r = fminf(fmaxf(s.radius / (ahead * kPixel), 1.2f), 10);
#ifdef EMBER
        if (isWisp) { // much brighter than the others, with a halo on the ripples
            V glow = V{1.5f, 1.15f, 0.75f} * wisp.mirrored;
            for (int i = -2; i <= 2; i++) dot2d(fb, x + sinf(forest.time * 3 + i * 2) * r * 0.5f, y + i * r * 0.9f, r * 1.2f, glow * (i ? 0.45f : 1), true);
            dot2d(fb, x, y, fminf(r * 5, 40), glow * 0.35f, true);
            continue;
        }
#endif
        for (int i = -1; i <= 1; i++) dot2d(fb, x + sinf(forest.time * 3 + i * 2) * r * 0.4f, y + i * r, r, s.color * 0.35f, true);
    }
#ifdef EMBER
    if (forest.season.snow > 0.85f)
        for (const Spark& s : flakes) {
            V v = s.position - c.eye;
            if (s.radius <= 0 || !project(v, x, y, ahead)) continue;
            float far = sqrtf(dot(v, v));
            if (visible(eye, c.eye, v * (1 / far), far)) dot2d(fb, x, y, fminf(fmaxf(s.radius / (ahead * kPixel), 0.8f), 5), s.color, false);
        }
    if (torch.level > 0.01f && !lantern.on) { // the burning branch in the hand
        float now = forest.time, out = -c.shift * 0.8f / kPixel;
        float px = kWidth * 0.83f + out + 1.5f * sinf(now * 1.3f), py = kHeight * 0.27f + 1.5f * sinf(now * 1.9f);
        for (int i = 0; i < 34; i++) dot2d(fb, px + i * 0.55f, py - 2 - i * 2.2f, 3.4f + i * 0.05f, V{0.3f, 0.16f, 0.07f} * ((1.1f - i * 0.022f) * (0.3f + 0.7f * torch.level)), false);
        for (int i = 0; i < 8; i++) {
            float sway = (noise(now * 2.4f - i * 0.35f, 140) - 0.5f) * 3.2f * i, size = (13 - i * 1.15f) * (0.5f + 0.5f * torch.level);
            dot2d(fb, px + sway, py + i * 4.0f * (0.45f + 0.55f * torch.level) * (0.85f + 0.3f * noise(now * 3, 150)), size, V{1.5f, 0.75f - i * 0.05f, 0.28f - i * 0.03f} * torch.level, true);
        }
        dot2d(fb, px, py + 10, 40, V{0.5f, 0.22f, 0.07f} * torch.level, true);
    }
#endif
}
