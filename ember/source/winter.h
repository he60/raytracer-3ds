// The third part: footprints in the snow, and an ember locked in ice that only the moon can open.
#pragma once
#include <string.h>
#include "forest.h"

// Footprints. Those of the player and those of nobody each have half of the list; the oldest disappear.
constexpr int kPrints = 96;
struct Print { float x, z, dx, dz; };
extern Print prints[kPrints];
extern uint8_t printCells[(int)kTile][(int)kTile][4]; // for each square meter, the prints that touch it, counted from 1
void clearPrints();
void addPrint(int who, float x, float z, float dx, float dz); // who: 0 the player, 1 the other. dx, dz: length 1

// How deep the snow is pressed down at p, 0..1. Tilts n on the walls of the print.
inline float printAt(V p, V& n) {
    const uint8_t* cell = printCells[(int)(p.z + 4096) & ((int)kTile - 1)][(int)(p.x + 4096) & ((int)kTile - 1)];
    uint32_t any;
    memcpy(&any, cell, 4);
    if (!any) return 0;
    for (int k = 0; k < 4; k++) {
        if (!cell[k]) continue;
        const Print& o = prints[cell[k] - 1];
        float x = p.x - o.x, z = p.z - o.z;
        x -= kTile * floorf(x * (1 / kTile) + 0.5f); z -= kTile * floorf(z * (1 / kTile) + 0.5f);
        float along = x * o.dx + z * o.dz, side = x * o.dz - z * o.dx;
        if (fabsf(along) > 0.21f || fabsf(side) > 0.085f) continue;
        bool heel = along < -0.055f; // two ovals, the sole and the heel
        float u = heel ? (along + 0.115f) * (1 / 0.065f) : (along - 0.055f) * (1 / 0.12f), v = side * (heel ? 1 / 0.054f : 1 / 0.068f);
        float q = u * u + v * v;
        if (q > 1.25f) continue;
        float wall = clamp01(1 - fabsf(q - 0.85f) * 2.5f) * 1.1f;
        float gu = u * (heel ? 0.054f : 0.068f), gv = v * (heel ? 0.065f : 0.12f), size = wall / sqrtf(gu * gu + gv * gv + 1e-6f);
        n = normalize(V{-(gu * o.dx + gv * o.dz) * size, 1, -(gu * o.dz - gv * o.dx) * size});
        return clamp01((1.25f - q) * 3);
    }
    return 0;
}

// Ice in a ring of dark pines. The moon only gets there through one gap.
constexpr int kShards = 5;
struct Winter {
    V ice = {0, 0, 0};    // on the ground
    V watch = {0, 0, 0};  // from here the moon stands behind the ice
    V toMoon = {0, 0, 1}; // along the ground, when it shines through the gap
    int first = -1;       // of the pieces of ice
    float level = 0;      // 1 frozen, 0 melted
    bool thawed = false;  // it was there, and the snow around it has melted too
    const Thing* noteTree = nullptr;
};
extern Winter winter;
constexpr float kIceAim = 0.45f;  // the hour when the moon reaches the ice
void clearGrove();                // before the stones are placed
void plantGrove();                // after them
void setIce(float level);
inline bool isIce(const Thing* o) { return winter.first >= 0 && o >= forest.things + winter.first && o < forest.things + winter.first + kShards; }
float moonReaches(V p);           // render.cpp: 0..1 of the moonlight, with the grid of now
