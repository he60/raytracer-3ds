// Paints the patterns once, when the program starts. All of them repeat at their edges.
#include "skin.h"
#include <math.h>
#include <algorithm>

const uint16_t* skinLevels[kSkinKinds][kSkinLevels + 2];

namespace {

constexpr int kTexels = kSkinSize * kSkinSize;
constexpr int kAllLevels = kTexels + kTexels / 4 + kTexels / 16 + kTexels / 64;
uint16_t texels[kSkinKinds][kAllLevels];
uint16_t nothing[(kSkinSize >> kSkinLevels) * (kSkinSize >> kSkinLevels)];
float light[kTexels], warm[kTexels]; // of the pattern being painted; warm: more red, less green

uint32_t seed;
float random(float a, float b) {
    seed = seed * 1664525 + 1013904223;
    return a + (b - a) * (float)(seed >> 8) * (1.0f / 16777216);
}
float dot(int x, int y, int salt) { // a fixed random number for each point of a grid
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)salt * 1274126177u;
    h = (h ^ h >> 13) * 1103515245;
    return (float)((h ^ h >> 16) & 0xFFFF) * (1.0f / 65535);
}
// Smooth noise with acrossX by acrossY cells in the whole pattern.
float cloud(int x, int y, int acrossX, int acrossY, int salt) {
    float fx = (float)(x * acrossX) / kSkinSize, fy = (float)(y * acrossY) / kSkinSize;
    int ix = (int)fx, iy = (int)fy, jx = (ix + 1) % acrossX, jy = (iy + 1) % acrossY;
    fx -= ix; fy -= iy;
    fx *= fx * (3 - 2 * fx); fy *= fy * (3 - 2 * fy);
    float a = dot(ix, iy, salt), b = dot(jx, iy, salt), c = dot(ix, jy, salt), d = dot(jx, jy, salt);
    a += (b - a) * fx; c += (d - c) * fx;
    return a + (c - a) * fy;
}
template <class F> void each(F f) {
    for (int y = 0; y < kSkinSize; y++) for (int x = 0; x < kSkinSize; x++) f(x, y, light[y * kSkinSize + x], warm[y * kSkinSize + x]);
}

// One leaf, needle or twig over what is there: pointed at both ends, with a darker rim below it.
void blade(float cx, float cy, float angle, float length, float width, float shade, float tint, bool rib) {
    float c = cosf(angle), s = sinf(angle);
    int r = (int)(length + 2);
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++) {
            float a = (i * c + j * s) / length, b = -i * s + j * c;
            if (a <= -1 || a >= 1) continue;
            float half = width * (1 - a * a), off = fabsf(b);
            if (off > half + 1.2f) continue;
            int at = (((int)cy + j) & (kSkinSize - 1)) * kSkinSize + (((int)cx + i) & (kSkinSize - 1));
            if (off > half) { light[at] *= 0.72f; continue; } // its shadow
            light[at] = shade * (1 + 0.18f * b / (half + 0.5f)) * (rib && off < 0.6f ? 0.75f : 1);
            warm[at] = tint;
        }
}

// Average brightness 1, then the smaller levels.
void finish(int kind) {
    double sum = 0, sumWarm = 0;
    for (int i = 0; i < kTexels; i++) { sum += light[i]; sumWarm += warm[i]; }
    float scale = (float)(kTexels / sum) * 128, middle = (float)(sumWarm / kTexels);
    uint16_t* out = texels[kind];
    for (int i = 0; i < kTexels; i++) {
        int turned = (i & (kSkinSize - 1)) << kSkinLog | i >> kSkinLog;
        float v = light[i] * scale, w = warm[i] - middle;
        int rb = (int)(v * (1 + w)), g = (int)(v * (1 - w));
        out[turned] = (uint16_t)(std::min(std::max(rb, 0), 255) | std::min(std::max(g, 0), 255) << 8);
    }
    for (int level = 0, size = kSkinSize; level < kSkinLevels; level++, size /= 2) {
        skinLevels[kind][level] = out;
        uint16_t* next = out + size * size;
        if (level + 1 < kSkinLevels)
            for (int y = 0; y < size; y += 2)
                for (int x = 0; x < size; x += 2) {
                    const uint16_t *a = out + y * size + x, *b = a + size;
                    int rb = (a[0] & 255) + (a[1] & 255) + (b[0] & 255) + (b[1] & 255), g = (a[0] >> 8) + (a[1] >> 8) + (b[0] >> 8) + (b[1] >> 8);
                    next[(y / 2) * (size / 2) + x / 2] = (uint16_t)((rb + 2) / 4 | (g + 2) / 4 << 8);
                }
        out = next;
    }
    // The last levels fade away, or single dark points would show far off.
    int size = kSkinSize >> 2;
    for (int level = 2; level < kSkinLevels; level++, size /= 2) {
        uint16_t* t = const_cast<uint16_t*>(skinLevels[kind][level]);
        int keep = level == 2 ? 200 : 90; // of 256
        for (int i = 0; i < size * size; i++) {
            int rb = 128 + ((t[i] & 255) - 128) * keep / 256, g = 128 + ((t[i] >> 8) - 128) * keep / 256;
            t[i] = (uint16_t)(rb | g << 8);
        }
    }
    skinLevels[kind][kSkinLevels] = skinLevels[kind][kSkinLevels + 1] = nothing;
}

} // namespace

void paintSkins() {
    seed = 7;
    for (uint16_t& t : nothing) t = 0x8080;

    // Earth, then needles and twigs, then fallen leaves.
    each([](int x, int y, float& l, float& w) {
        l = 0.55f + 0.35f * cloud(x, y, 40, 40, 1) + 0.35f * dot(x, y, 2) * cloud(x, y, 16, 16, 3);
        w = 0;
    });
    for (int i = 0; i < 1500; i++) blade(random(0, 256), random(0, 256), random(0, 6.3f), random(4, 9), 0.7f, random(0.6f, 1.35f), random(-0.05f, 0.1f), false);
    for (int i = 0; i < 420; i++) {
        float size = random(4, 7.5f);
        blade(random(0, 256), random(0, 256), random(0, 6.3f), size, size * random(0.35f, 0.5f), random(0.7f, 1.4f), random(-0.1f, 0.16f), true);
    }
    for (int i = 0; i < 300; i++) blade(random(0, 256), random(0, 256), random(0, 6.3f), random(4, 8), 0.7f, random(0.7f, 1.5f), 0.03f, false);
    finish(kSkinFloor);

    each([](int x, int y, float& l, float& w) {
        l = 0.86f + 0.12f * cloud(x, y, 24, 24, 11) + 0.1f * cloud(x, y, 70, 70, 12) + 0.06f * dot(x, y, 13);
        if (dot(x, y, 14) > 0.996f) l += 0.25f; // crystals
        w = 0;
    });
    finish(kSkinSnow);

    // Plates of bark between deep cracks that run up the trunk.
    each([](int x, int y, float& l, float& w) {
        int bent = (x + (int)(14 * cloud(x, y, 6, 8, 21))) & (kSkinSize - 1);
        float crack = fabsf(cloud(bent, y, 22, 5, 22) - 0.5f) * 2, across = fabsf(cloud(x, y, 12, 26, 23) - 0.5f) * 2;
        float deep = std::min(crack * 3.2f, std::min(across * 5 + 0.35f, 1.0f));
        l = 0.3f + 0.75f * deep + 0.3f * (cloud(x, y, 90, 14, 24) - 0.5f) + 0.22f * (dot(x, y, 25) - 0.5f);
        w = 0.05f * (cloud(x, y, 9, 9, 26) - 0.5f);
    });
    finish(kSkinBark);

    // Birch: thin lines around the trunk.
    each([](int x, int y, float& l, float& w) {
        float line = cloud(x, y, 9, 85, 31), gate = cloud(x, y, 14, 30, 32);
        l = 0.95f + 0.16f * (cloud(x, y, 20, 60, 33) - 0.5f) + 0.1f * (dot(x, y, 34) - 0.5f);
        if (line > 0.66f && gate > 0.45f) l *= 0.62f;
        w = 0;
    });
    finish(kSkinBirch);

    // Needles hang along the branch, the later ones in front and brighter.
    each([](int, int, float& l, float& w) { l = 0.35f; w = 0; });
    for (int i = 0; i < 5200; i++) {
        float front = i / 5200.0f;
        blade(random(0, 256), random(0, 256), 1.571f + random(-0.75f, 0.75f), random(5, 10), 0.8f, (0.45f + 0.75f * front) * random(0.75f, 1.3f), random(-0.04f, 0.06f), false);
    }
    finish(kSkinNeedles);

    each([](int, int, float& l, float& w) { l = 0.3f; w = 0; });
    for (int i = 0; i < 1500; i++) {
        float front = i / 1500.0f, size = random(5, 8);
        blade(random(0, 256), random(0, 256), random(0, 6.3f), size, size * 0.5f, (0.45f + 0.75f * front) * random(0.75f, 1.3f), random(-0.07f, 0.07f), true);
    }
    finish(kSkinLeaves);

    each([](int x, int y, float& l, float& w) {
        float crack = fabsf(cloud(x, y, 7, 7, 41) + 0.4f * cloud(x, y, 19, 19, 42) - 0.7f);
        l = 0.7f + 0.3f * cloud(x, y, 30, 30, 43) + 0.25f * cloud(x, y, 75, 75, 44) + 0.25f * (dot(x, y, 45) - 0.5f);
        if (crack < 0.025f) l *= 0.6f;
        if (cloud(x, y, 34, 34, 46) > 0.8f) l *= 1.25f; // lichen
        w = 0;
    });
    finish(kSkinRock);
}
