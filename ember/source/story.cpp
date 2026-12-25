#include "story.h"
#include <math.h>
#include <string.h>
#include "fire.h"
#include "shading.h"
#include "sound.h"

const char* const kStepNames[kStepCount] = {"asleep", "ashes", "dark", "seen", "calls", "waits", "rises", "leads", "asks", "dives", "burns", "sits", "end", "stays"};
Story story;

namespace {

constexpr float kStanding = 1.6f;
V home;              // the fire
float way = 1;       // along the river: the way the player set out, 1 or -1
int spot;            // where the Wisp is, of the places along the river
V target;            // where it flies to
float speed = 1;     // how fast
float ring = 0;      // seconds to its next sound
float told = 0;      // since the last hint
float walked = 0;    // along the river since waking; the forest is 64 m long
float beforeX = 0;
bool saidHint;

float near(float v) { return v - kTile * floorf(v * (1 / kTile) + 0.5f); }
float smooth(float v) { v = clamp01(v); return v * v * (3 - 2 * v); }
float flatDistance(const Player& p, V to) { float x = near(to.x - p.x), z = near(to.z - p.z); return sqrtf(x * x + z * z); }
float facing(const Player& p, V to) { // 1 straight ahead
    float x = near(to.x - p.x), z = near(to.z - p.z);
    return (-sinf(p.yaw) * x - cosf(p.yaw) * z) / (sqrtf(x * x + z * z) + 1e-3f);
}
V onRiver(float x, float y) { return {x, y, riverCenter(x)}; }
V onPath(float x, float y) { return {x, y, riverCenter(x) + kPathOffset}; }

void go(Step s) { story.step = s; story.since = 0; told = 0; saidHint = false; }
void say(const char* text) {
    story.text = text;
    story.textAge = 0;
    story.textLeft = 3 + strlen(text) * 0.06f;
}
void hint(float after, const char* text) { if (!saidHint && told > after) { saidHint = true; say(text); soundWisp(kWispRings); } }

// A place on the river that can be seen well from the path before it.
V openSpot(float x) {
    float best = -1, bestX = x;
    for (float shift = -4; shift <= 4; shift += 0.5f) {
        V to = onRiver(x + shift, 0), from = onPath(x + shift - way * 5, 0), d = to - from;
        float open = 2, inv = 1 / dot(d, d);
        for (int i = 0; i < forest.count; i++) {
            const Thing& o = forest.things[i];
            if (o.height < 0.6f) continue;
            float ox = near(o.x - from.x), oz = near(o.z - from.z), t = clamp01((ox * d.x + oz * d.z) * inv);
            ox -= d.x * t; oz -= d.z * t;
            open = fminf(open, sqrtf(ox * ox + oz * oz) - (o.kind == Kind::Birch ? 0.3f : o.reach));
        }
        if (open > best) { best = open; bestX = x + shift; }
    }
    return onRiver(bestX, 0.55f);
}
constexpr float kSpots[3] = {14, 30, 45}; // meters from the fire

// Turns the head towards a place.
void lookAt(Player& p, V to, float soon) {
    float dx = near(to.x - p.x), dz = near(to.z - p.z), turn = atan2f(-dx, -dz) - p.yaw;
    soon = fminf(1, soon);
    p.yaw += (turn - 6.2831853f * floorf(turn / 6.2831853f + 0.5f)) * soon;
    p.pitch += (atan2f(story.eye - to.y, sqrtf(dx * dx + dz * dz)) - p.pitch) * soon;
}

void fly(float dt) {
    V to = {near(target.x - wisp.at.x), target.y - wisp.at.y, near(target.z - wisp.at.z)};
    float left = sqrtf(dot(to, to)), step = fminf(left * (1 - expf(-dt * 3)), speed * dt);
    if (left > 1e-3f) wisp.at = wisp.at + to * (step / left);
}

} // namespace

void storyBegin(Player& p, bool burning) {
    home = firePlace();
    story = Story();
    wisp = Wisp();
    wisp.at = home + V{0, 1.2f, 0};
    walked = 0; way = 1; spot = 0; ring = 2;
    p = {home.x - 2.6f, home.z - 1.1f, 0, 0};
    walk(p.x, p.z);
    p.yaw = atan2f(-near(home.x - p.x), -near(home.z - p.z));
    beforeX = p.x;
    fire.level = burning ? 1 : 0;
    soundMusic = burning ? 2 : -1;
    go(burning ? kStays : kAsleep);
    if (burning) { wisp.real = wisp.mirrored = 0.6f; story.free = true; story.eye = kStanding; p.pitch = 0.05f; }
}

void storyUpdate(float dt, float time, Player& p, bool act) {
    Story& s = story;
    s.since += dt; told += dt; s.textAge += dt; s.textLeft -= dt;
    if (s.textLeft < 0) s.text = nullptr;
    s.prompt = nullptr;
    walked += near(p.x - beforeX);
    beforeX = p.x;
    float t = s.since, toFire = flatDistance(p, home), toWisp = flatDistance(p, wisp.at);
    // Once it is awake, the picture and the head go back to normal in every step.
    if (s.step != kAsleep && s.step != kSits && s.step != kEnd) {
        s.fade = fminf(1, s.fade + dt * 0.5f);
        s.eye += (kStanding - s.eye) * fminf(1, dt * 1.5f);
    }
    auto offer = [&](float far, V to, const char* text) { // something that A does
        if (flatDistance(p, to) > far || facing(p, to) < 0.5f) return false;
        s.prompt = text;
        return act;
    };
    V hover = {0.25f * sinf(time * 1.7f), 0.12f * sinf(time * 2.3f), 0.25f * cosf(time * 1.3f)};

    switch (s.step) {
    case kAsleep: // lying on the ground, then getting up
        s.fade = smooth((t - 1) / 5);
        s.eye = 0.4f + (kStanding - 0.4f) * smooth((t - 6) / 3);
        p.pitch = -0.75f + 1.0f * smooth((t - 4.5f) / 4);
        if (t - dt < 2.5f && t >= 2.5f) say("You wake up. It is still night.");
        if (t > 9.5f) { s.free = true; go(kAshes); }
        break;
    case kAshes:
        if (offer(2.6f, home, "A  Look at the ashes")) { say("Cold ashes. Nobody has kept\nthis fire for a very long time."); go(kDark); }
        else if (toFire > 6) go(kDark);
        break;
    case kDark:
        if (t > 5 && (toFire > 3.5f || t > 16)) {
            float moved = near(p.x - home.x);
            way = fabsf(moved) > 1.5f ? (moved > 0 ? 1 : -1) : -sinf(p.yaw) >= 0 ? 1 : -1;
            spot = 0;
            wisp.at = target = openSpot(home.x + way * kSpots[0]);
            wisp.traced = true;
            soundWisp(kWispRings);
            go(kSeen);
        }
        break;
    case kSeen: // it is only in the water
        wisp.mirrored = smooth(t / 3);
        if (t > 2 && toWisp < 13 && facing(p, wisp.at) > 0.75f) { say("A light, down in the river.\nThere is no light above it."); go(kCalls); }
        hint(18, "Something rings, along the river.");
        break;
    case kCalls:
        wisp.mirrored = 1;
        speed = 7;
        if (toWisp < 7 && t > 2.5f) {
            spot++;
            target = openSpot(home.x + way * kSpots[spot]);
            soundWisp(kWispLaughs);
            t = s.since = told = 0;
            if (spot == 1) say("It slips away under the water.\nIt looks back at you.");
            else go(kWaits);
        } else hint(20, "It is waiting, further along the river.");
        // It never leaves the player behind for good.
        if (toWisp > 24 && t > 12) { wisp.at = target = openSpot(p.x + way * 12); s.since = 0; }
        break;
    case kWaits:
        if (toWisp < 9 && !saidHint) { saidHint = true; say("This time it stays.\nIt is close to the bank."); }
        if (toWisp > 24 && t > 12) { wisp.at = target = openSpot(p.x + way * 12); s.since = 0; }
        if (offer(4.9f, wisp.at, "A  Reach out")) { soundWisp(kWispRises); go(kRises); }
        break;
    case kRises: { // its image comes up to the water, and it comes out where they meet
        float x = wisp.at.x;
        if (t < 2.6f) wisp.at.y = 0.55f + (kWater - 0.55f) * smooth(t / 2.6f);
        else {
            if (wisp.real == 0) { target = wisp.at; say("Its image and the light touch.\nIt is out of the water."); }
            wisp.real = fminf(1, wisp.real + dt * 1.2f);
            float up = smooth((t - 2.6f) / 2.5f);
            wisp.at.y = kWater + (1.3f - kWater) * up;
            wisp.at.z = riverCenter(x) + 2.4f * up;
        }
        target = wisp.at;
        // The head follows by itself: first the image in the water, then the light.
        s.free = t > 5.2f;
        if (!s.free) lookAt(p, {x, t < 2.6f ? 2 * kWater - wisp.at.y : wisp.at.y, wisp.at.z}, dt * 2.2f);
        if (t > 6) go(kLeads);
        break;
    }
    case kLeads: { // to the fire, never far ahead
        float left = near(home.x - wisp.at.x);
        // Onwards, unless that is the long way around.
        if (left * way < 0 && fabsf(left) > 20) left += way * kTile;
        speed = 4.2f;
        if (toWisp < 5.5f) {
            float ahead = fminf(fabsf(left), 2.5f) * (left > 0 ? 1 : -1), x = wisp.at.x + ahead, join = smooth((fabsf(left) - 1.5f) / 5);
            V path = onPath(x, 1.25f);
            target = {x, 1.25f, path.z * join + home.z * (1 - join)};
            float wx = target.x, wz = target.z;
            if (join > 0.9f) { walk(wx, wz); target.x = wx; target.z = wz; }
        }
        if (told > 14 && toWisp > 8) { saidHint = false; hint(14, "It is waiting for you."); told = 0; }
        if (flatDistance({wisp.at.x, wisp.at.z, 0, 0}, home) < 1.2f) target = home + V{0.5f * sinf(time * 1.4f), 1.2f, 0.5f * cosf(time * 1.4f)};
        if (toFire < 6) {
            say(fabsf(walked) > 45 ? "The same ashes.\nYou never turned back." : "It circles above the dead wood.");
            go(kAsks);
        }
        break;
    }
    case kAsks:
        speed = 3;
        target = home + V{0.5f * sinf(time * 1.4f), 1.2f + hover.y, 0.5f * cosf(time * 1.4f)};
        if (offer(2.8f, home, "A  Let it into the ashes")) { soundWisp(kWispRises); go(kDives); }
        hint(15, "It cannot do it alone.");
        break;
    case kDives:
        s.free = t > 6;
        if (!s.free) lookAt(p, home + V{0, t < 3 ? 0.35f : 0.75f, 0}, dt * 1.6f);
        speed = 3;
        if (t < 1.4f) target = home + V{0, 0.25f, 0};
        else if (t < 1.7f) wisp.real = wisp.mirrored = fmaxf(0, wisp.real - dt * 5);
        else if (t < 3) { wisp.real = wisp.mirrored = 0; wisp.traced = false; } // dark
        else {
            if (t - dt < 3) { soundWisp(kFireCatches); soundMusic = 2; }
            float up = (t - 3) / 3.5f;
            fire.level = up < 0.25f ? 1.4f * up : 0.35f + 0.65f * smooth((up - 0.25f) / 0.75f);
            if (t > 6.5f) { fire.level = 1; wisp.at = home + V{0, 1.3f, 0}; say("Every tree has its shadow again."); go(kBurns); }
        }
        break;
    case kBurns: case kStays:
        fire.level = 1;
        speed = 2.5f;
        wisp.real = wisp.mirrored = fminf(0.6f, wisp.real + dt * 0.3f);
        // It flies around the fire and visits the player.
        target = home + V{1.7f * sinf(time * 0.5f), 1.5f, 1.7f * cosf(time * 0.5f)} + hover;
        if (toFire > 5) { V side = {p.x - sinf(p.yaw + 0.5f) * 2, 1.4f, p.z - cosf(p.yaw + 0.5f) * 2}; target = side + hover; }
        if (s.step == kStays) break;
        if (t > 8 && offer(3.2f, home, "A  Sit by the fire")) { s.free = false; go(kSits); }
        hint(22, "The fire is warm.\nYou could sit down for a while.");
        break;
    case kSits: {
        float soon = fminf(1, dt * 1.5f);
        lookAt(p, home + V{0, 0.8f, 0}, soon);
        s.eye += (0.85f - s.eye) * soon;
        target = home + V{0.9f * sinf(time * 0.5f), 1.5f, 0.9f * cosf(time * 0.5f)} + hover;
        if (t - dt < 3 && t >= 3) say("Whoever kept it, let it go out.\nWhy would anyone do that?");
        s.fade = 1 - smooth((t - 10) / 4);
        if (t > 14.5f) { s.finished = true; go(kEnd); }
        break;
    }
    case kEnd:
        s.text = "End of part one\nThe dead fire";
        s.textLeft = 1;
        if (t > 3) { s.prompt = "A  Stay a little longer"; if (act) { s.text = nullptr; s.free = true; go(kStays); } }
        break;
    default: break;
    }

    if (s.step != kRises) fly(dt);
    if (s.step == kCalls || s.step == kWaits || s.step == kSeen) wisp.at.z = riverCenter(wisp.at.x) + 0.3f * sinf(time * 0.9f);
    bool heard = s.step >= kSeen && s.step <= kAsks && s.step != kRises;
    soundWispAt(wisp.at.x, wisp.at.z);
    if (heard && (ring -= dt) < 0) { soundWisp(kWispRings); ring = 3.5f + 2 * noise(time * 7, 11); }
}

V storyGoal(const Player& p) {
    V to = home;
    switch (story.step) {
#if defined(AUTOTEST) && AUTOTEST == 4 // the other way along the river
    case kDark: return onPath(home.x - 7, 0);
#else
    case kDark: return onPath(home.x + 7, 0);
#endif
    case kSeen: case kCalls: case kWaits: {
        float side = flatDistance(p, wisp.at) < 8 && story.step == kWaits ? 3.6f : kPathOffset;
        to = {wisp.at.x, 0, riverCenter(wisp.at.x) + side};
        break;
    }
    case kRises: case kLeads: to = wisp.at; break;
    default: return to;
    }
    float left = near(to.x - p.x);
    if (story.step >= kSeen && left * way < -12) left += way * kTile;
    return fabsf(left) > 5 ? onPath(p.x + (left > 0 ? 4 : -4), 0) : to;
}
