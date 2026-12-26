// What stands in the forest for the story: three stones, notes, the moon that can be moved, and the Shadow.
#pragma once
#include <math.h>
#include "forest.h"

// Three stones in a row, each taller than the one before. Only for one place of the moon do their shadows end at the same point.
struct Stones { V end; const Thing* stones[3]; float x; };
extern Stones stones;
void placeStones();              // clears the forest around them; before the grids are filled

struct Moon { float hour = 0, light = 0.7f, dark = 0, clock = 3, glare = 0; }; // hour: 0 when the story begins. dark: 1 without a moon, even the sky is black.
// clock: as for setLight, 3 is the night and 4 the morning. glare: 1 when the light is all that can be seen
extern Moon moon;
constexpr float kMoonAim = 0.62f; // the hour of the three stones
V moonAt(float hour);
void moveMoon();                 // sets the light of the night

// A person who is not there: only light sees them.
struct Shade { bool there = false; V at = {0, 0, 0}; float turn = 0, tall = 1; };
extern Shade shade;
constexpr float kShadeTall = 2.12f;
V shadePlace(float way);         // where it is met first: on the path, in the light of the moon
constexpr int kShadeThing = kMaxThings - 1; // its shape, behind all things of the forest
bool moveShade();                // true when its shadow in the moonlight has to be listed again

// Sheets of paper on trunks and stones.
struct Note { const Thing* on = nullptr; V to = {0, 0, 1}; };
extern Note notes[2];
inline bool noteAt(const Thing* o, V local, V& color) {
    for (const Note& n : notes) {
        if (n.on != o || local.y < 1.22f || local.y > 1.52f || local.x * n.to.x + local.z * n.to.z < 0) continue;
        float side = local.x * n.to.z - local.z * n.to.x;
        if (fabsf(side) > 0.105f) continue;
        color = {0.72f, 0.66f, 0.5f};
        float line = (local.y - 1.25f) * 26, row = floorf(line);
        if (row >= 0 && row < 6 && line - row < 0.4f && fabsf(side) < 0.08f && noise(side * 90 + row * 7, row * 3) > 0.36f) color = {0.1f, 0.08f, 0.08f};
        return true;
    }
    return false;
}

struct Coal { V at = {0, 0, 0}; float light = 0; V color = {0.6f, 0.95f, 1.5f}; }; // the second ember, later the third
extern Coal coal;
