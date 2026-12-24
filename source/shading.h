// Small helpers shared by the parts of the ray tracer.
#pragma once
#include <math.h>
#include "tracer.h"

constexpr float kTanX = 0.62f; // half of the horizontal field of view
constexpr float kPixel = kTanX / (kWidth / 2);
constexpr float kFar = 1e9f;

inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
inline V mix(V a, V b, float t) { return a + (b - a) * t; }
inline V normalize(V v) { return v * (1.0f / sqrtf(dot(v, v))); }

// Whole part, for the range used here. floorf is a slow library call on this processor.
inline float whole(float v) { return (float)((int)(v + 8192.0f) - 8192); }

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
