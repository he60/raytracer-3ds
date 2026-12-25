// Fine patterns of leaves, bark, needles, stone and snow. The tracer finds light and shadow for some points
// of the screen; these patterns are then laid over every pixel, so surfaces stay sharp.
#pragma once
#include <stdint.h>

constexpr int kSkinLog = 8, kSkinSize = 1 << kSkinLog;
constexpr int kSkinLevels = 4;              // each half the size of the one before; after them, nothing is left
constexpr int kSkinNone = kSkinLevels << 8; // level of surfaces without a pattern
constexpr float kSkinScale = 160;           // texels per meter; kTile * kSkinScale must be a multiple of kSkinSize

enum SkinKind : uint8_t { kSkinFloor, kSkinSnow, kSkinBark, kSkinBirch, kSkinNeedles, kSkinLeaves, kSkinRock, kSkinKinds };

// Where a point of the screen lies on a pattern: texels and level, all with 8 bits after the point.
struct Skin { uint16_t u, v, level; uint8_t kind; };

// Texels that follow each other go up the thing, as the pixels of the screen do: this spares the memory.
// Brightness for red and blue in the low byte, for green in the high one. 128 changes nothing.
extern const uint16_t* skinLevels[kSkinKinds][kSkinLevels + 2];
void paintSkins();
