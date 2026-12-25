// What happens in the game, step by step. It moves the Wisp and the fire, and says what to show.
#pragma once
#include "forest.h"

enum Step {
    kAsleep, kAshes, kDark, kSeen, kCalls, kWaits, kRises, kLeads, kAsks, kDives, kBurns, kSits, kEnd, kStays, kStepCount
};
extern const char* const kStepNames[kStepCount];

struct Player { float x, z, yaw, pitch; };

struct Story {
    Step step = kAsleep;
    float since = 0;              // seconds in this step
    const char* text = nullptr;   // to show below
    float textLeft = 0, textAge = 0;
    const char* prompt = nullptr; // what A does now
    float fade = 0, eye = 1.6f;   // brightness of the picture, height of the head
    bool free = false;            // the player can walk and look
    bool finished = false;        // part 1, to be saved
};
extern Story story;

void storyBegin(Player& p, bool burning); // burning: from the saved fire
void storyUpdate(float dt, float time, Player& p, bool act);
V storyGoal(const Player& p);      // where to go now; the test plays with it
