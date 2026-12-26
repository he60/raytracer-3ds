// What happens in the game, step by step. It moves the Wisp and the fire, and says what to show.
#pragma once
#include "forest.h"

enum Step {
    kAsleep, kAshes, kDark, kSeen, kCalls, kWaits, kRises, kLeads, kAsks, kDives, kBurns, kSits, kEnd, kStays,
    kCarries, kReads, kFigure, kFollows, kStones, kHours, kDigs, kFound, kReturns, kFeeds, kSnows, kEnd2, kWinter,
    kPrintsGo, kGrove, kTurns, kBlocked, kYields, kMelts, kBrings, kWarms, kGlows, kEnd3, kThaw,
    kRefuses, kListens, kFinds, kHolds, kKnows, kHomeward, kStands, kComes, kWhole, kEnd4, kDawn,
    kBreaks, kMorning, kGone, kKeeps, kEnd5, kStepCount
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
    int finished = 0;             // the part that is done, to be saved
    float turn = 0;               // set by the program: 1 while R is held, -1 for L
    float moved = 0;              // meters that the player was led in this moment
    float title = 0;              // brightness of the name at the very end
    float sparks = 1;             // how many fireflies are awake
};
extern Story story;

void storyBegin(Player& p, int part); // part: how many are done, from the saved fire
void storyUpdate(float dt, float time, Player& p, bool act);
V storyGoal(const Player& p);      // where to go now; the test plays with it
