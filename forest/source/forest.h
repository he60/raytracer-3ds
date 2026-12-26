// An endless forest: a square of trees that repeats in every direction, a river, and the weather.
#pragma once
#include "tracer.h"

constexpr float kTile = 64;       // the forest repeats after this many meters
constexpr int kGrid = 32;         // cells along the side of the square
constexpr float kCell = kTile / kGrid;
constexpr int kMaxThings = 480;
constexpr int kMaxCones = 5, kMaxBlobs = 5;
constexpr int kCellThings = 30;
constexpr float kWater = -0.25f;  // height of the river
constexpr int kShaft = 128;       // points along the side of the map of sunbeams

enum class Kind : uint8_t { Pine, Birch, Bush, Rock, Mushroom, Orb };

// Upright cone, cut at low and top. The first one of a tree is its trunk.
struct Cone { float apex, slope, slope2, low, top, notch; };
struct Blob { V center; float radius, radius2, invRadius, low; };

struct Thing {
    float x, z;
    float reach;          // everything is this close to the vertical line through (x, z)
    float height;
    float leanX, leanZ;   // sideways per meter of height; the wind changes it
    float restX, restZ;
    float tint;           // 0..1, a bit different for each
    float solid;          // radius that stops a walker
    Kind kind;
    uint8_t coneCount, blobCount;
    Cone cones[kMaxCones];
    Blob blobs[kMaxBlobs];
};

// For each cell, the things that a ray through it can meet.
struct Entry { uint16_t thing; int8_t shiftX, shiftZ; }; // shifts are in squares of kTile
struct Grid {
    uint8_t counts[kGrid * kGrid];
    Entry entries[kGrid * kGrid][kCellThings];
};

struct Season {
    const char* name;
    V pineDark, pineLight, leafA, leafB, moss, earth, litter;
    float litterAmount, snow;
};
constexpr int kSeasonCount = 3;

struct Light {
    V sun;                // direction to the sun or the moon, length 1
    V sunColor, skyLow, skyHigh, ambient, beam;
    float haze, mist;     // everywhere, and close to the ground
    float night;          // 0..1
};

struct Lamp { V position, color; }; // a firefly close enough to light things

struct Forest {
    Thing things[kMaxThings];
    int count = 0;
    int orb = -1;
    Grid around;          // things standing in each cell
    Grid towardSun;       // things whose shadow touches the ground of each cell
    V gridSun = {0, 0, 0};
    int dropped = 0;      // entries that did not fit in the grids
#ifdef EMBER
    uint8_t shafts[3][kShaft * kShaft]; // the one shown, the one before it, and the one being traced
#else
    uint8_t shafts[2][kShaft * kShaft]; // up to which height the sun is blocked, along its direction
#endif
    int shaftShown = 0;
    int shaftNext = 0, shaftLimit = 0;  // rows being traced for the map that is not shown
    V shaftSun = {0, 0, 0};
#ifdef EMBER
    // Each map is traced for one moment, a little ahead. While the sun moves its shadows slide along: each by the
    // height of what casts it, which "lift" holds for the ground of now. A new map fades in over the one before.
    struct Slide { V sun = {0, 1, 0}; float slipX = 0, slipZ = 0; uint8_t lift[kShaft * kShaft]; } slides[3];
    Grid mapGrid;       // the things on the way to the sun of the map being traced
    V lastSun = {0, 0, 0};
    float arrived = 1;  // how much of the shown map is there
#ifdef AUTOTEST
    int smooth = 7;     // 1 slides, 2 fades, 4 looks ahead
#else
    static constexpr int smooth = 7;
#endif
#endif
    float saturation = 1.3f;            // 1 = natural colors
#ifdef EMBER
    float fade = 1;                     // brightness of the whole picture
    int dim = 256;                      // the same for finished colors, 256 = all
    float exact = 4;                    // moon shadows are traced exactly up to this distance
    float fireflies = 1;                // how many of them are awake
#endif
    Season season;
    Light light;
    float time = 0;
    Lamp lamps[4];
    int lampCount = 0;
};
extern Forest forest;

extern const Season kSeasons[kSeasonCount];

void growForest();
// clock: 0 dawn, 1 noon, 2 sunset, 3 night, 4 dawn again.
void setLight(float clock);
void moveForest(float time);             // wind, and the sunlight that depends on it
void planShafts(int rows);               // allows the next frame to trace part of the map of sunbeams
void traceShafts();                      // one planned row, if any is left; any thread can call it
void traceAllShafts();
float riverDistance(float x, float z);   // to the bank; negative in the water
float riverCenter(float x);
constexpr float kPathOffset = 4.9f;      // the path follows the river
float pathDistance(float x, float z);    // to the middle of the path
void walk(float& x, float& z);           // pushes a walker out of the trees

// 0..1, smooth, repeats every 128 units and so with the forest for even numbers of units per meter.
extern uint8_t noiseMap[128 * 128];
inline float noise(float x, float z) {
    int ix = (int)((x + 4096) * 256), iz = (int)((z + 4096) * 256);
    int fx = ix & 255, fz = iz & 255;
    ix = ix >> 8 & 127; iz = iz >> 8 & 127;
    int jx = (ix + 1) & 127;
    const uint8_t *a = noiseMap + iz * 128, *b = noiseMap + ((iz + 1) & 127) * 128;
    int u = a[ix] * 256 + (a[jx] - a[ix]) * fx, v = b[ix] * 256 + (b[jx] - b[ix]) * fx;
    return (float)(u * 256 + (v - u) * fz) * (1.0f / (255 * 65536));
}

// render.cpp
void prepareView(int eye, const Camera& camera); // to call for each view before drawing it
bool visible(int eye, V from, V d, float t); // true when nothing is on the way before t
float shadowTop(float x, float z);       // height up to which the sun ray landing there is blocked
void prepareTones();
Camera lookFrom(V eye, float yaw, float pitch, float eyeSide, float depth);
// sparks.cpp: fireflies, leaves, snow and stars. They are smaller than the renderer's squares, so
// they are drawn on top, each with its own ray to see whether something hides it.
void moveSparks(V head, V forward);
void drawSparks(int eye, const Camera& camera, uint32_t* fb);

