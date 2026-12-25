// The ray tracer: scene, camera and adaptive renderer. No system calls, so any thread can run it.
#pragma once
#include <stdint.h>
#ifdef EMBER
#include "skin.h"
#endif

struct V { float x, y, z; };
static inline V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline V operator*(V a, float s) { return {a.x * s, a.y * s, a.z * s}; }
static inline V operator*(V a, V b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
static inline float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

constexpr int kWidth = 400, kHeight = 240;
constexpr int kChunkWidth = 16; // screen columns in one unit of work
constexpr int kChunksPerEye = kWidth / kChunkWidth;
constexpr int kMaxSpheres = 10;
constexpr int kSceneCount = 6;
constexpr int kQualityCount = 5; // the last one traces every pixel

struct Sphere {
    V center, color;
    float radius;
    float mirror;  // 0 = matte, 1 = perfect mirror
    float opacity; // of its shadow
    bool glass;
    // Filled by buildScene:
    float radius2, invRadius;
    uint8_t blockers[kMaxSpheres]; // spheres that can cast a shadow on this one
    int blockerCount;
    float glow; // light of its own
};

enum class Ground { Checker, Water, None };

struct Room; // see room.h

struct Scene {
    const Room* room = nullptr; // when set, draw this instead of everything below
    const char* name;
    Sphere spheres[kMaxSpheres];
    int count;
    uint8_t all[kMaxSpheres]; // 0, 1, 2...
    V sun, sunColor, skyLow, skyHigh, floorA, floorB;
    float floorMirror;
    Ground ground; // for water, floorA is its color
    V mist;        // colored clouds, when there is no floor
    float time;
};

struct Camera {
    V eye, right, up, forward;
    float shift; // off-axis shift, so that both eyes meet at the focus distance
};

struct Settings {
    int quality;   // 0..kQualityCount-1
    int bounces;   // 0..3
    bool showRays; // darken the pixels that were interpolated
};

using Sample = uint32_t; // what was hit in the top byte, then RRGGBB; 0 = not traced yet

// Points on the edges between chunks, shared by all threads so that they are traced once.
// Two threads may trace the same point at the same moment: they write the same value.
struct Borders { Sample points[kChunksPerEye + 1][kHeight + 1]; };

// Each thread owns one.
struct Worker {
    Sample grid[kChunkWidth * (kHeight + 1)];
#ifdef EMBER
    Skin skins[kChunkWidth * (kHeight + 1)]; // of the same points
#endif
    uint32_t rays, pixels; // rays shot, screen points traced
};

void buildScene(Scene& scene, int index, float time, float heroX, float heroZ);
// eyeSide: -1 left, +1 right, 0 no 3D. depth: 0..1 from the 3D slider.
Camera makeCamera(V target, float yaw, float pitch, float distance, float eyeSide, float depth);
// To call for each view before its chunks.
void clearBorders(Borders& b, const Settings& set);
// Draws kChunkWidth columns into a rotated RGBA8 framebuffer.
void renderChunk(Worker& w, Borders& b, const Scene& s, const Camera& c, const Settings& set, int chunk, uint32_t* fb);
