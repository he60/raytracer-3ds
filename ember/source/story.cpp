#include "story.h"
#include <math.h>
#include <string.h>
#include "fire.h"
#include "shading.h"
#include "sound.h"
#include "stones.h"
#include "winter.h"

const char* const kStepNames[kStepCount] = {"asleep", "ashes", "dark", "seen", "calls", "waits", "rises", "leads", "asks", "dives", "burns", "sits", "end", "stays",
    "carries", "reads", "figure", "follows", "stones", "hours", "digs", "found", "returns", "feeds", "snows", "end2", "winter",
    "prints", "grove", "turns", "blocked", "yields", "melts", "brings", "warms", "glows", "end3", "thaw",
    "refuses", "listens", "finds", "holds", "knows", "homeward", "stands", "comes", "whole", "end4", "dawn", "breaks", "morning", "gone", "keeps", "end5"};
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
int line;            // of what is said in this step
float tried, calm;   // how far the moon was moved, and seconds without moving it
V flees;             // where the Shadow goes
struct Walker { V at, last; float since; int foot; } feet[2]; // who leaves footprints: the player, and nobody
int leg;             // of the way of the footprints
bool touched;        // the ice, with the burning branch
V hides[3];          // where the Wisp is heard in the dark
float flash;         // of its light, each time it rings
V away;              // from the fire, along the ground
bool turned;         // the page
int ending;          // 1 left, 2 stayed
float setsOut;       // the way out: 1 or -1 along the river

float near(float v) { return v - kTile * floorf(v * (1 / kTile) + 0.5f); }
float smooth(float v) { v = clamp01(v); return v * v * (3 - 2 * v); }
float flatDistance(const Player& p, V to) { float x = near(to.x - p.x), z = near(to.z - p.z); return sqrtf(x * x + z * z); }
float facing(const Player& p, V to) { // 1 straight ahead
    float x = near(to.x - p.x), z = near(to.z - p.z);
    return (-sinf(p.yaw) * x - cosf(p.yaw) * z) / (sqrtf(x * x + z * z) + 1e-3f);
}
V onRiver(float x, float y) { return {x, y, riverCenter(x)}; }
V onPath(float x, float y) { return {x, y, riverCenter(x) + kPathOffset}; }

void go(Step s) { story.step = s; story.since = 0; told = 0; saidHint = false; line = 0; }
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

// Says each text once, when its time has come.
void sayAt(int number, float when, const char* text) { if (line == number && story.since >= when) { line++; say(text); } }

// The Wisp shows the way: ahead on the path, then at the place itself.
void guide(const Player& p, V to, V hover) {
    float left = near(to.x - p.x);
    if (left * way < 0 && fabsf(left) > 12) left += way * kTile;
    if (fabsf(left) > 6) target = onPath(p.x + (left > 0 ? 3.6f : -3.6f), 1.35f) + hover;
    else target = V{to.x, 1.5f, to.z} + hover;
    speed = 4;
}

// The first note hangs on a trunk next to the path, and so does the last one.
void hangNote(float middle) {
    notes[0] = Note();
    float best = 1e9f;
    for (int i = 0; i < forest.count; i++) {
        const Thing& o = forest.things[i];
        if (o.kind > Kind::Birch || o.height < 5) continue;
        float along = near(o.x - middle), across = pathDistance(o.x, o.z), radius = o.cones[0].slope * (o.cones[0].apex - 1.4f);
        if (fabsf(along) > 4 || across > 3.5f || riverDistance(o.x, o.z) < 0.5f) continue;
        float score = across + fabsf(along) * 0.3f + (radius < 0.11f ? 2 : 0);
        for (int k = 1; k < o.coneCount; k++) if (o.cones[k].low < 1.9f) score += 5;
        if (score > best) continue;
        best = score;
        V from = onPath(o.x - way * 1.6f, 0);
        notes[0] = {&o, normalize(V{near(from.x - o.x), 0, near(from.z - o.z)})};
    }
}
V before(const Note& n, float away) { return n.on ? V{n.on->x, 0, n.on->z} + n.to * away : home; }

void shadeFlees(float dt, float fast) {
    if (!shade.there) return;
    V to = {near(flees.x - shade.at.x), 0, near(flees.z - shade.at.z)};
    float left = sqrtf(dot(to, to));
    if (left < 0.3f) { shade.there = false; return; }
    shade.at = shade.at + to * (fminf(fast * dt, left) / left);
}

// A footprint for each step, left and right in turn.
void leavePrints(int who, V at) {
    Walker& w = feet[who];
    V moved = {near(at.x - w.last.x), 0, near(at.z - w.last.z)};
    float far = sqrtf(moved.x * moved.x + moved.z * moved.z);
    if (far > 3) { w.last = at; return; }
    if (far < 0.64f) return;
    V dir = moved * (1 / far);
    w.last = at;
    w.foot ^= 1;
    float side = w.foot ? 0.11f : -0.11f;
    addPrint(who, at.x - dir.z * side, at.z + dir.x * side, dir.x, dir.z);
}
// The other one walks towards a place, around the trees.
void ghostWalks(const Player& p, V to, float fast, float dt) {
    V way = {near(to.x - shade.at.x), 0, near(to.z - shade.at.z)};
    float left = sqrtf(way.x * way.x + way.z * way.z), step = fminf(fast * dt, left);
    if (left < 0.05f) return;
    float x = shade.at.x + way.x * step / left, z = shade.at.z + way.z * step / left, bx = x, bz = z;
    walk(bx, bz);
    if (fabsf(near(bx - x)) + fabsf(near(bz - z)) > 0.3f * step) { bx += -way.z / left * step * 0.8f; bz += way.x / left * step * 0.8f; walk(bx, bz); }
    shade.at = {shade.at.x + near(bx - shade.at.x), 0, shade.at.z + near(bz - shade.at.z)};
    int foot = feet[1].foot;
    leavePrints(1, shade.at);
    if (foot != feet[1].foot) soundStepOf(near(shade.at.x - p.x), near(shade.at.z - p.z));
}
// The footprints lead along the path, around the dark trees, and to the side from which the moon will be seen.
V ghostGoal() {
    V ice = winter.ice;
    if (leg == 0) return near(ice.x - 9 - shade.at.x) > 3 ? onPath(shade.at.x + 2.5f, 0) : onPath(ice.x - 9, 0);
    if (leg == 1) return ice + V{-6.6f, 0, 0.5f};
    if (leg == 2) return ice + V{-3.6f, 0, 3.2f};
    return winter.watch;
}
void beginWinter() {
    forest.season = kSeasons[2];
    setIce(1);
    winter.thawed = false;
    clearPrints();
    moon = Moon();
    shade = Shade();
    notes[0] = {winter.noteTree, {0, 0, 1}};
    V to = {near(winter.watch.x - winter.noteTree->x), 0, near(winter.watch.z - winter.noteTree->z)};
    notes[0].to = normalize(to);
    coal.at = winter.ice + V{0, 0.45f, 0};
    coal.color = {1.5f, 0.42f, 0.3f};
    coal.light = 0.7f;
    leg = 0; touched = false;
}
bool startsTorch(const Player& p) {
    way = -sinf(p.yaw) >= 0 ? 1 : -1;
    hangNote(home.x + way * 13);
    soundWisp(kFireCatches);
    say("The branch burns slowly.\nIt will last for a while.");
    return true;
}

// An open place near the path, on one of its sides, where a light on the ground can be seen.
V hidingPlace(float x, float side) {
    float best = -9;
    V found = onPath(x, 0);
    for (float along = -4; along <= 4; along += 0.5f)
        for (float out = 0; out <= 2; out += 0.5f) {
            V at = onPath(x + along, 0) + V{0, 0, side + (side > 0 ? out : -out * 0.4f)};
            if (riverDistance(at.x, at.z) < 1.2f) continue;
            float open = 2;
            for (int i = 0; i < forest.count; i++) {
                const Thing& o = forest.things[i];
                if (o.height < 0.3f) continue;
                float ox = near(o.x - at.x), oz = near(o.z - at.z);
                open = fminf(open, sqrtf(ox * ox + oz * oz) - (o.kind <= Kind::Birch ? 0.5f : o.reach));
            }
            open -= fabsf(along) * 0.05f;
            if (open > best) { best = open; found = at; }
        }
    return found;
}
Season between(const Season& a, const Season& b, float f) {
    if (f <= 0) return a;
    if (f >= 1) return b;
    Season s = a;
    V Season::*colors[] = {&Season::pineDark, &Season::pineLight, &Season::leafA, &Season::leafB, &Season::moss, &Season::earth, &Season::litter};
    for (auto c : colors) s.*c = mix(a.*c, b.*c, f);
    s.litterAmount = a.litterAmount + (b.litterAmount - a.litterAmount) * f;
    s.snow = a.snow + (b.snow - a.snow) * f;
    return s;
}
// Where the first sun reaches the player, and the ground for the shadow is free.
V sunnyPlace(const Player& p) {
    V sun = normalize({0.80f, 0, -0.42f}), best = {p.x, 0, p.z};
    float most = -9;
    for (int k = 0; k < 96; k++) {
        float turn = (k % 24) * 0.2618f, out = 2.5f + 0.7f * (k / 24);
        V at = home + V{cosf(turn), 0, sinf(turn)} * out;
        if (riverDistance(at.x, at.z) < 0.8f) continue;
        float open = 1.3f;
        for (int i = 0; i < forest.count; i++) {
            const Thing& o = forest.things[i];
            float x = near(o.x - at.x), z = near(o.z - at.z), along = x * sun.x + z * sun.z, side = fabsf(x * sun.z - z * sun.x);
            if (along < 0 && along > -5.5f && o.height > 0.3f) open = fminf(open, side - o.solid); // on the shadow
            if (along >= 0 && along < 25 && o.height > along * 0.46f) open = fminf(open, side - o.reach * 0.8f); // in the sun
        }
        open -= 0.06f * flatDistance(p, at);
        if (open > most) { most = open; best = at; }
    }
    return best;
}
float evening(float clock) { return smooth((clock - 6) / 0.6f); }
void beginDark() {
    coal.light = 0; notes[1] = Note();
    shade = Shade();
    hides[0] = hidingPlace(home.x + 13, 3.4f);
    hides[1] = hidingPlace(home.x + 25, -2.6f);
    hangNote(home.x + 39);
    hides[2] = before(notes[0], 1.0f);
    spot = 0; flash = 0; turned = false;
}

} // namespace

void storyBegin(Player& p, int part) {
    bool burning = part > 0;
    shade = Shade(); coal = Coal(); notes[0] = notes[1] = Note();
    setIce(0); winter.thawed = false; clearPrints();
    moon = Moon();
    lantern = Lantern(); soundHush = false;
    torch.level = 0;
    forest.exact = 4;
    forest.season = kSeasons[part >= 2 ? 2 : 0];
    home = firePlace();
    story = Story();
    wisp = Wisp();
    wisp.at = home + V{0, 1.2f, 0};
    walked = 0; way = 1; spot = 0; ring = 2;
    p = {home.x - 2.6f, home.z - 1.1f, 0, 0};
    walk(p.x, p.z);
    p.yaw = atan2f(-near(home.x - p.x), -near(home.z - p.z));
    beforeX = p.x;
    feet[0] = feet[1] = Walker();
    feet[0].last = {p.x, 0, p.z};
    fire.level = burning ? 1 : 0;
    soundMusic = burning ? 2 : -1;
    if (part == 2) beginWinter();
    if (part >= 3) { winter.thawed = true; beginDark(); moon.light = 0.32f; }
    if (part >= 4) { shade.there = true; shade.at = {p.x, 0, p.z}; }
    if (part >= 5) { V spot = sunnyPlace(p); p.x = beforeX = spot.x; p.z = spot.z; walk(p.x, p.z); forest.season = kSeasons[1]; moon.clock = 4; moon.light = 0.75f; fire.level = 0.12f; soundMusic = 0; forest.exact = 9; clearPrints(); }
    go(part >= 5 ? kMorning : part == 4 ? kDawn : part == 3 ? kThaw : part == 2 ? kWinter : burning ? kStays : kAsleep);
    if (burning) { wisp.real = wisp.mirrored = 0.6f; story.free = true; story.eye = kStanding; p.pitch = 0.05f; }
}

void storyUpdate(float dt, float time, Player& p, bool act) {
    Story& s = story;
    s.since += dt; told += dt; s.textAge += dt; s.textLeft -= dt;
    if (s.textLeft < 0) s.text = nullptr;
    s.prompt = nullptr; s.moved = 0;
    walked += near(p.x - beforeX);
    beforeX = p.x;
    float t = s.since, toFire = flatDistance(p, home), toWisp = flatDistance(p, wisp.at);
    // Once it is awake, the picture and the head go back to normal in every step.
    if (s.step != kAsleep && s.step != kSits && s.step != kEnd && s.step != kFeeds && s.step != kSnows && s.step != kEnd2 && s.step != kGlows && s.step != kEnd3 && s.step != kWhole && s.step != kEnd4 && s.step < kGone) {
        s.fade = fminf(1, s.fade + dt * 0.5f);
        s.eye += (kStanding - s.eye) * fminf(1, dt * 1.5f);
    }
    auto offer = [&](float far, V to, const char* text) { // something that A does
        if (flatDistance(p, to) > far || facing(p, to) < 0.5f) return false;
        s.prompt = text;
        return act;
    };
    V hover = {0.25f * sinf(time * 1.7f), 0.12f * sinf(time * 2.3f), 0.25f * cosf(time * 1.3f)};

    float toStones = flatDistance(p, stones.end), toIce = flatDistance(p, winter.ice);
    if (forest.season.snow > 0.6f && s.free && toFire > 0.8f) leavePrints(0, {p.x, 0, p.z});
    auto lights = [&](float hand, float sky, float exact) { // slowly to these
        torch.level += (hand - torch.level) * fminf(1, dt * 1.5f);
        if (hand == 0 && torch.level < 0.02f) torch.level = 0;
        moon.light += (sky - moon.light) * fminf(1, dt * 0.8f);
        if (fabsf(sky - moon.light) < 0.002f) moon.light = sky;
        forest.exact += (exact - forest.exact) * fminf(1, dt * 2);
    };
    // At the fire the torch adds nothing that can be seen.
    float inHand = 0.12f + 0.88f * smooth((toFire - 3) / 6);
    // An ember floats in front of the player, on the left.
    auto carry = [&] {
        V at = V{p.x, 1.25f, p.z} + V{-sinf(p.yaw - 0.1f), 0, -cosf(p.yaw - 0.1f)} * 1.6f + V{-cosf(p.yaw), 0, sinf(p.yaw)} * 0.45f + hover * 0.3f;
        V to = {near(at.x - coal.at.x), at.y - coal.at.y, near(at.z - coal.at.z)};
        coal.at = coal.at + to * fminf(1, dt * 9);
        coal.light = 1;
    };
    // It sinks into the fire, which flares up.
    auto feed = [&] {
        lookAt(p, home + V{0, 0.7f, 0}, dt * 1.6f);
        speed = 2;
        target = home + V{1.5f * sinf(time * 0.5f), 1.7f, 1.5f * cosf(time * 0.5f)} + hover;
        V to = {near(home.x - coal.at.x), 0.45f - coal.at.y, near(home.z - coal.at.z)};
        if (t < 2.2f) coal.at = coal.at + to * fminf(1, dt * 2.2f);
        else coal.light = fmaxf(0, coal.light - dt);
        if (t - dt < 2.2f && t >= 2.2f) soundWisp(kFireCatches);
    };
    // The dark of part four: slowly to these.
    auto night = [&](float sky, float dark, float exact) {
        lights(torch.level, sky, exact);
        moon.dark += (dark - moon.dark) * fminf(1, dt * 0.7f);
        if (fabsf(dark - moon.dark) < 0.004f) moon.dark = dark;
    };
    // The light of the Wisp is the one that is traced; it stays where it is.
    auto glow = [&](float level) { lantern.on = true; lantern.at = wisp.at; torch.level = level; wisp.real = wisp.mirrored = fminf(0.8f, level); };
    float homeward = near(home.x - p.x) > 0 ? 1 : -1;
    if (s.step > kStays && s.step < kThaw) wisp.real = wisp.mirrored = 0.6f;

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
        if (s.step == kStays) {
            if (t > 1 && offer(3.2f, home, "A  Light a branch") && startsTorch(p)) go(kCarries);
            hint(14, "The night is still dark.\nYou could take some of the fire with you.");
            break;
        }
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
        if (t > 14.5f) { s.finished = 1; go(kEnd); }
        break;
    }
    case kEnd:
        s.text = "End of part one\nThe dead fire";
        s.textLeft = 1;
        if (t > 3) { s.prompt = "A  Go on"; if (act) { s.text = nullptr; s.free = true; go(kStays); } }
        break;
    case kCarries: { // through the dark, to the first note
        lights(inHand, 0.7f, 4);
        float moved = near(p.x - home.x);
        if (toFire < 8 && fabsf(moved) > 2.5f && moved * way < 0) { way = -way; hangNote(home.x + way * 13); }
        V paper = before(notes[0], 0.7f);
        guide(p, paper, hover);
        if (toFire > 9) sayAt(0, 0, "Something pale hangs on a tree.");
        if (offer(2.4f, before(notes[0], 0), "A  Read the note")) {
            say("\"The fire must not sleep.\nWhile it burns, the night can end.\"");
            s.textLeft = 7;
            go(kReads);
        }
        hint(45, "The Wisp waits along the path.");
        break;
    }
    case kReads: { // on to where the Shadow stands
        V first = shadePlace(way);
        float toFirst = flatDistance(p, first);
        lights(toFirst > 11 ? inHand : 0.4f, toFirst > 11 ? 0.8f : 2.4f, toFirst > 11 ? 4 : 13);
        if (t < 5) target = V{p.x, 1.5f, p.z} + V{cosf(p.yaw) * 0.9f, 0, -sinf(p.yaw) * 0.9f} + hover;
        else guide(p, way > 0 ? first : stones.end, hover);
        if (toStones < 7) { go(kFollows); break; } // came another way
        hint(35, "The Wisp waits along the path.");
        // Its shadow has to fall towards the player: ahead on one way, and behind them on the other.
        if (t > 5 && (way > 0 ? toFirst < 6.6f : near(first.x - p.x) > 5.4f)) {
            shade.at = first;
            shade.turn = atan2f(forest.light.sun.x, forest.light.sun.z);
            shade.there = true;
            soundWisp(kShadeBreathes);
            go(kFigure);
        }
        break;
    }
    case kFigure: { // the shadow of a person, and no person
        lights(0.2f, 2.4f, 13);
        V behind = V{p.x, 1.5f, p.z} + V{sinf(p.yaw), 0, cosf(p.yaw)} * 0.9f; // the Wisp hides
        target = behind; speed = 6;
        V sun = forest.light.sun, onGround = shade.at - V{sun.x, 0, sun.z} * (1.0f / sun.y);
        s.free = t > 5;
        if (t < 5) lookAt(p, onGround, dt * 3);
        sayAt(0, 1.8f, "A shadow on the ground.\nNobody stands there.");
        if (line == 1 && (t > 8 || (t > 4.5f && flatDistance(p, shade.at) < 2.4f))) {
            line = 2;
            flees = onPath(shade.at.x + 13, 0);
        }
        if (line == 2) shadeFlees(dt, fminf(1.2f + (t - 7) * 0.8f, 4.5f));
        if (line == 2 && !shade.there) { say("It went along the river."); go(kFollows); }
        break;
    }
    case kFollows:
        lights(inHand, 0.9f, 7);
        guide(p, stones.end, hover);
        if (toStones < 9) { notes[1] = {stones.stones[2], {0, 0, -1}}; say("Three stones stand in the open."); go(kStones); }
        hint(40, "The Wisp waits along the path.");
        break;
    case kStones: {
        lights(inHand, 1.1f, 13);
        V paper = before(notes[1], 0.8f);
        target = paper + V{0.5f, 1.6f, 0} + hover;
        if (offer(2.4f, before(notes[1], 0), "A  Read the note")) {
            say("\"Three stones, one shadow.\nWhere it ends I buried\nwhat I was afraid of.\"");
            s.textLeft = 9;
            tried = calm = 0;
            go(kHours);
        }
        hint(30, "There is paper on the tallest stone.");
        break;
    }
    case kHours: { // the player moves the moon
        lights(t < 5 ? 0.8f : 0.1f, 2.4f, 15);
        speed = 2;
        target = stones.end + V{-1.8f, 2.2f, 1.2f} + hover;
        if (t < 8) break;
        sayAt(0, 9, "The Wisp has learned\nthe hours of the night.");
        s.prompt = "L / R  Move the moon";
        float aim = kMoonAim - moon.hour;
        if (s.turn != 0) {
            float by = s.turn * dt * 0.085f, was = moon.hour;
            moon.hour = fminf(fmaxf(moon.hour + by, -0.1f), 1);
            tried += fabsf(moon.hour - was); calm = 0;
        } else if ((calm += dt) > 0.4f && fabsf(aim) < 0.05f) { // close enough: the rest goes by itself
            moon.hour += fminf(fmaxf(aim, -0.03f * dt), 0.03f * dt);
            if (fabsf(kMoonAim - moon.hour) < 1e-4f) {
                moon.hour = kMoonAim;
                soundWisp(kStonesMeet);
                say("Three stones, one shadow.\nSomething glows where it ends.");
                flees = shade.at + V{way * 11, 0, 2};
                go(kDigs);
                break;
            }
        }
        if (tried > 0.22f && line == 1) { // it is here again, and stands in the row
            line = 2;
            // On the side of the player, where the stones do not hide it.
            float side = near(p.x - stones.end.x) > 0 ? 1 : -1;
            shade.at = stones.end + V{side * 1.9f, 0, -2.3f};
            if (flatDistance(p, shade.at) < 1.6f) shade.at.x -= side * 3.8f;
            shade.turn = atan2f(moonAt(kMoonAim).x, moonAt(kMoonAim).z);
            shade.there = true;
            soundWisp(kShadeBreathes);
            say("There are four shadows.");
        }
        if (told > 45 && !saidHint) { saidHint = true; say("The three shadows want to be one."); }
        if (told > 80) { told = 40; saidHint = false; }
        break;
    }
    case kDigs:
        lights(0.1f, 2.4f, 15);
        if (t > 1.5f) shadeFlees(dt, 3);
        coal.at = stones.end + V{0, 0.04f, 0};
        coal.light = 0.45f * smooth(t / 3);
        speed = 2;
        target = stones.end + V{0.6f, 1.2f, 0.4f} + hover;
        if (t > 2 && offer(2.2f, stones.end, "A  Dig")) { soundWisp(kWispRises); go(kFound); }
        hint(25, "It glows at the end of the shadow.");
        break;
    case kFound: // it comes out of the ground
        lights(0.1f, 1.8f, 13);
        shade.there = false;
        s.free = t > 4.5f;
        coal.light = 0.45f + 0.55f * smooth(t / 3);
        coal.at = stones.end + V{0, 0.04f + 1.25f * smooth((t - 0.5f) / 3.5f), 0};
        if (!s.free) lookAt(p, coal.at, dt * 2);
        sayAt(0, 2, "The second ember.\nIt is cold, and still it glows.");
        if (t > 7) { say("It belongs in the fire."); go(kReturns); }
        break;
    case kReturns: {
        lights(inHand, 0.8f, 5);
        carry();
        // Home by the shorter way.
        float left = near(home.x - p.x);
        if (fabsf(left) < 24) way = left > 0 ? 1 : -1;
        guide(p, home, hover);
        if (offer(2.9f, home, "A  Give the ember to the fire")) { s.free = false; soundWisp(kWispRises); go(kFeeds); }
        hint(50, "The fire is waiting.");
        break;
    }
    case kFeeds: {
        lights(0, 0.7f, 4);
        feed();
        fire.level = t < 2.2f ? 1 : 1 + 0.35f * smooth((t - 2.2f) * 2) * (1 - smooth((t - 3.5f) / 2)) - 0.25f * smooth((t - 4) / 2);
        s.fade = 1 - smooth((t - 4) / 2.5f);
        if (t > 7) {
            notes[0] = notes[1] = Note();
            torch.level = 0;
            beginWinter();
            say("The ember was full of winter.");
            go(kSnows);
        }
        break;
    }
    case kSnows:
        lights(0, 0.32f, 6);
        fire.level = 0.75f + 0.25f * smooth(t / 6);
        s.fade = t < 14 ? smooth((t - 2.5f) / 5) : 1 - smooth((t - 14) / 4);
        speed = 2.5f;
        target = home + V{1.7f * sinf(time * 0.5f), 1.5f, 1.7f * cosf(time * 0.5f)} + hover;
        s.free = t > 5 && t < 15;
        sayAt(0, 8, "It snows, without a sound.\nThe night has not become shorter.");
        if (t > 18.5f) { s.finished = 2; go(kEnd2); }
        break;
    case kEnd2:
        s.text = "End of part two\nThe stones";
        s.textLeft = 1;
        if (t > 3) { s.prompt = "A  Go on"; if (act) { s.text = nullptr; s.free = true; go(kWinter); } }
        break;
    case kWinter:
        lights(0, 0.32f, 6);
        fire.level = 1; speed = 2.5f;
        target = home + V{1.7f * sinf(time * 0.5f), 1.5f, 1.7f * cosf(time * 0.5f)} + hover;
        if (toFire > 5) target = V{p.x - sinf(p.yaw + 0.5f) * 2, 1.4f, p.z - cosf(p.yaw + 0.5f) * 2} + hover;
        if (t > 1 && offer(3.2f, home, "A  Light a branch")) {
            soundWisp(kFireCatches);
            say("The branch burns.\nThe snow hisses under it.");
            way = 1; leg = 0;
            shade.at = onPath(home.x + 1.5f, 0);
            feet[1] = {shade.at, shade.at, 0, 0};
            go(kPrintsGo);
        }
        hint(14, "The fire has room\nfor one more ember.");
        break;
    case kPrintsGo: { // footprints, one after the other, and nobody in them
        lights(inHand, 0.3f + 0.95f * smooth((toFire - 5) / 8), 9);
        float toGhost = flatDistance(p, shade.at), moved = near(p.x - home.x);
        if (moved < -6 && toGhost > 10) way = -1; // the player goes the other way around
        if (moved > 0 && toGhost < 8) way = 1;
        s.free = t > 5 || t < 1.5f;
        if (!s.free) lookAt(p, shade.at + V{0, 0.1f, 0}, dt * 2.5f);
        sayAt(0, 2.2f, "Footprints in the snow.\nNobody is there to make them.");
        if (t > 1.8f) {
            // It waits when the player falls behind.
            float fast = t < 5 ? 0.9f : 2.5f * clamp01((8.5f - toGhost) * 0.5f);
            V to = ghostGoal();
            if (fast > 0) ghostWalks(p, to, fast, dt);
            float left = flatDistance({shade.at.x, shade.at.z, 0, 0}, leg == 0 ? onPath(winter.ice.x - 9, 0) : to);
            if (left < 0.5f && leg < 3) leg++;
        }
        guide(p, toGhost < 12 ? shade.at : winter.ice, hover);
        if (toGhost < 12) { target = V{shade.at.x, 1.5f, shade.at.z} + hover; speed = 3.5f; }
        if (told > 20 && toGhost > 7.5f && !saidHint) { saidHint = true; say(way > 0 ? "The footprints wait\nfor you to follow." : "The footprints went\nthe other way."); }
        if (toIce < 6.3f) { shade.at = winter.watch; say("Something glows in there,\ndeep in the ice."); go(kGrove); }
        break;
    }
    case kGrove: {
        lights(inHand, 1.3f, 13);
        target = before(notes[0], 0.8f) + V{0, 1.7f, 0} + hover; speed = 3;
        if (offer(2.4f, before(notes[0], 0), "A  Read the note")) {
            say("\"What I could not burn,\nI gave to the ice. Only\nthe moon can open it.\"");
            s.textLeft = 9;
            tried = calm = 0;
            go(kTurns);
        } else if (!touched && offer(2.3f, winter.ice, "A  Hold the fire to the ice")) {
            touched = true;
            soundWisp(kWispRings);
            say("Not one drop falls.\nThis cold is not afraid of fire.");
        }
        hint(28, "There is paper on one\nof the dark trees.");
        break;
    }
    case kTurns: { // the only gap between the trees has to be in front of the moon
        lights(t < 4 ? 0.8f : 0.3f, 2.6f, 15);
        speed = 2;
        target = winter.ice + V{1.5f, 1.9f, 0.4f} + hover;
        if (t < 5) break;
        s.prompt = "L / R  Move the moon";
        float aim = kIceAim - moon.hour;
        if (s.turn != 0) {
            float by = s.turn * dt * 0.075f, was = moon.hour;
            moon.hour = fminf(fmaxf(moon.hour + by, -0.1f), 1);
            tried += fabsf(moon.hour - was); calm = 0;
        } else if ((calm += dt) > 0.4f && fabsf(aim) < 0.04f) {
            moon.hour += fminf(fmaxf(aim, -0.03f * dt), 0.03f * dt);
            if (fabsf(kIceAim - moon.hour) < 1e-4f) { moon.hour = kIceAim; soundWisp(kStonesMeet); go(kBlocked); break; }
        }
        if (tried > 0.1f) sayAt(0, 0, "Somewhere between the trees\nthe moon finds a gap.");
        if (told > 45 && !saidHint) { saidHint = true; say("The light has to fall on the ice."); }
        if (told > 80) { told = 40; saidHint = false; }
        break;
    }
    case kBlocked: { // the Shadow steps into the light
        lights(0.35f, 2.6f, 15);
        V m = winter.toMoon, in = winter.ice + m * 0.8f, out = in + V{-m.z, 0, m.x} * 3.2f;
        target = V{p.x, 1.5f, p.z} + V{sinf(p.yaw), 0, cosf(p.yaw)} * 0.9f; speed = 6;
        s.free = t > 6.5f;
        if (!s.free) lookAt(p, winter.ice + V{0, 0.35f, 0}, dt * 2);
        if (t > 2 && !shade.there) {
            shade.at = out; feet[1] = {out, out, 0, 0};
            shade.turn = atan2f(m.x, m.z);
            shade.there = true;
            soundWisp(kShadeBreathes);
        }
        if (shade.there) ghostWalks(p, in, 1.3f, dt);
        sayAt(0, 3.6f, "Somebody steps into the light.");
        sayAt(1, 9.5f, "It does not move.\nIt only looks at your fire.");
        if (t > 6.5f && toIce < 9) {
            s.prompt = "A  Put out the branch";
            if (act) { soundWisp(kBranchHisses); say("It is dark now,\nexcept for the moon."); go(kYields); break; }
        }
        if (told > 26 && !saidHint) { saidHint = true; say("Maybe it is afraid of the branch."); }
        if (told > 50) { told = 20; saidHint = false; }
        break;
    }
    case kYields: {
        torch.level = fmaxf(0, torch.level - dt * 0.8f);
        lights(0, 2.6f, 15);
        V m = winter.toMoon, out = winter.ice + m * 1.7f + V{-m.z, 0, m.x} * 3.6f;
        target = V{p.x, 1.5f, p.z} + V{sinf(p.yaw), 0, cosf(p.yaw)} * 0.9f;
        s.free = false;
        lookAt(p, winter.ice + V{0, 0.35f, 0}, dt * 2);
        if (t > 3.2f) ghostWalks(p, out, 1.1f, dt);
        sayAt(0, 4.2f, "It steps aside.");
        if (t > 7.5f) { shade.there = false; soundWisp(kIceMelts); go(kMelts); }
        break;
    }
    case kMelts: // the moon opens the ice
        lights(0, 2.6f, 15);
        speed = 2;
        target = winter.ice + V{1.2f, 1.6f, 0.5f} + hover;
        winter.thawed = true;
        setIce(1 - smooth((t - 0.5f) / 6.5f));
        coal.at = winter.ice + V{0, 0.45f + 0.8f * smooth((t - 4) / 3.5f), 0};
        coal.light = 0.7f + 0.3f * smooth(t / 4);
        s.free = t > 8.5f;
        if (!s.free) lookAt(p, V{winter.ice.x, 0.7f, winter.ice.z}, dt * 2);
        sayAt(0, 1.2f, "The ice remembers\nthat it was water.");
        if (t > 9) {
            say("The third ember.\nIt has helped you to find it.");
            go(kBrings);
        }
        break;
    case kBrings: { // home, and somebody walks beside you
        lights(0, toFire > 9 ? 2.1f : 0.9f, 11);
        carry();
        float left = near(home.x - p.x);
        if (fabsf(left) < 24) way = left > 0 ? 1 : -1;
        guide(p, home, hover);
        V sun = forest.light.sun;
        float inv = 1 / sqrtf(sun.x * sun.x + sun.z * sun.z);
        float homeward = left > 0 ? 1 : -1;
        // Next to the path towards the moon, so that its shadow falls in front of the player.
        V beside = V{p.x + homeward * 5.4f, 0, p.z} + V{sun.x, 0, sun.z} * (1.5f * inv);
        if (line == 0 && t > 1.5f && toFire > 9 && pathDistance(p.x, p.z) < 3) {
            line = 1;
            shade.at = beside + V{homeward * 2.0f, 0, 0};
            feet[1] = {shade.at, shade.at, 0, 0};
            shade.turn = atan2f(sun.x, sun.z);
            shade.there = true;
            soundWisp(kShadeBreathes);
        }
        if (line == 0) {}
        else if (line < 3 && toFire > 5 && flatDistance({shade.at.x, shade.at.z, 0, 0}, home) > 5.6f) {
            float behind = flatDistance({shade.at.x, shade.at.z, 0, 0}, beside), ahead = near(shade.at.x - beside.x) * homeward;
            if (behind > 0.25f && ahead < 0.3f) ghostWalks(p, beside, fminf(3.6f, behind * 2), dt);
            sayAt(1, 4.0f, "Two rows of footprints.\nOne of them is yours.");
        } else if (line < 3) {
            line = 3;
            say("It stops where the light\nof the fire begins.");
        }
        if (offer(2.9f, home, "A  Give the ember to the fire")) { s.free = false; soundWisp(kWispRises); go(kWarms); }
        hint(50, "The fire is waiting.");
        break;
    }
    case kWarms:
        lights(0, 0.4f, 9);
        feed();
        fire.level = t < 2.2f ? 1 : 1 + 0.45f * smooth((t - 2.2f) * 2) * (1 - 0.7f * smooth((t - 4) / 3));
        if (t > 7.5f) { say("The fire is warmer now.\nIt could keep two."); go(kGlows); }
        break;
    case kGlows: { // a last look at the one who stays outside
        lights(0, 0.4f, 11);
        fire.level = 1.13f;
        V sun = forest.light.sun;
        if (shade.there) lookAt(p, shade.at - V{sun.x, 0, sun.z} * (0.9f / sun.y), dt * 1.6f);
        target = home + V{1.7f * sinf(time * 0.5f), 1.5f, 1.7f * cosf(time * 0.5f)} + hover;
        if (t > 6.5f) shadeFlees(dt, 0.8f); else flees = shade.at + V{shade.at.x > home.x ? 5.0f : -5.0f, 0, -1};
        sayAt(0, 5.5f, "When you look for it,\nit is already leaving.");
        s.fade = 1 - smooth((t - 9.5f) / 4);
        if (t > 14) { shade.there = false; s.finished = 3; go(kEnd3); }
        break;
    }
    case kEnd3:
        s.text = "End of part three\nThe winter";
        s.textLeft = 1;
        if (t > 3) { s.prompt = "A  Go on"; if (act) { s.text = nullptr; s.free = true; beginDark(); go(kThaw); } }
        break;
    case kThaw: // the Wisp leaves
        lights(0, 0.32f, 6);
        fire.level += (0.85f - fire.level) * fminf(1, dt); speed = 2.5f;
        target = home + V{1.7f * sinf(time * 0.5f), 1.5f, 1.7f * cosf(time * 0.5f)} + hover;
        if (t < 4) wisp.real = wisp.mirrored = 0.6f;
        else {
            if (t - dt < 4) soundWisp(kWispLaughs, 0.7f);
            speed = 5;
            target = onPath(home.x + 13, 1.6f);
            wisp.real = wisp.mirrored = fmaxf(0, 0.6f * (1 - (t - 4) / 2.5f));
        }
        sayAt(0, 7, "The Wisp is gone.");
        if (t > 8 && offer(3.2f, home, "A  Light a branch")) {
            soundWisp(kBranchHisses);
            soundHush = true; soundMusic = -1;
            say("The branch does not burn.\nThe fire has nothing left to give.");
            go(kRefuses);
        }
        hint(18, "The fire is getting smaller.");
        break;
    case kRefuses: // the moon goes too
        night(0, 1, 6);
        wisp.real = wisp.mirrored = 0;
        fire.level += (0.55f - fire.level) * fminf(1, dt * 0.5f);
        sayAt(0, 6, "And now the moon.");
        if (t > 10.5f) {
            say("Something rings, far away\nin the dark. Listen.");
            wisp.at = target = hides[0] + V{0, 0.45f, 0};
            ring = 0;
            go(kListens);
        }
        break;
    case kListens: { // it can only be heard, and seen for a moment
        night(0, 1, 6);
        target = wisp.at = hides[spot] + V{0, spot == 2 ? 0.2f : 0.45f, 0};
        if ((ring -= dt) < 0) {
            ring = told > 40 ? 2.4f : 3.6f;
            flash = spot == 2 ? 0.6f : 1;
            soundWisp(kWispRings, 2);
        }
        flash *= expf(-dt * 1.5f);
        glow(fmaxf(flash, spot == 2 ? 0.12f : 0.03f) * smooth((3.4f - ring) * 4 + 0.2f));
        float moved = near(p.x - home.x);
        if (spot == 0 && moved < -7 && toWisp > 18 && line == 0) { line = 1; say("It is quieter here.\nThe sound came from the other way."); }
        if (spot == 1 && t > 4) sayAt(1, 4, "The ringing comes from\nfurther away now.");
        if (t > 1 && toWisp < (spot == 2 ? 2.6f : 3.2f)) {
            if (spot == 2) { say("It lies in the snow.\nIt has burned down to almost nothing."); go(kFinds); break; }
            soundWisp(spot ? kShadeBreathes : kWispLaughs, spot ? 0.8f : 0.6f);
            say(spot ? "It was here. Something else\nwas here too." : "It was here.\nThe snow is still warm.");
            spot++;
            ring = 3.5f; flash = 0;
            s.since = told = 0;
            line = 1;
            break;
        }
        if (told > 22 && !saidHint) { saidHint = true; say("Stand still, and listen.\nThen turn your head."); }
        if (told > 50) { told = 23; saidHint = false; }
        break;
    }
    case kFinds:
        night(0, 1, 6);
        wisp.at.y = 0.2f;
        glow(0.2f + 0.08f * sinf(time * 2.2f));
        if (offer(2.9f, wisp.at, "A  Take it in your hands")) { soundWisp(kWispRises); go(kHolds); }
        hint(20, "It is cold down there.");
        break;
    case kHolds: { // by its light, the last note can be read
        night(0, 1, 6);
        target = before(notes[0], 0.8f) + V{0.35f * notes[0].to.z, 1.75f, -0.35f * notes[0].to.x} + hover * 0.2f;
        speed = 1.2f;
        glow(0.2f + 0.45f * smooth(t / 4));
        s.free = t > 3.5f;
        if (!s.free) lookAt(p, V{notes[0].on->x, 1.4f, notes[0].on->z}, dt * 1.6f);
        sayAt(0, 0.6f, "It is still warm.\nIt wanted to show you something.");
        if (t > 5 && !turned && offer(2.6f, before(notes[0], 0), "A  Read the note")) {
            turned = true; calm = 0;
            say("\"I was afraid of the morning.\nSo I let the fire die, and that\nnight my shadow left me.\"");
            s.textLeft = 12;
            break;
        }
        if (turned) {
            calm += dt;
            if (calm > 2.5f) {
                s.prompt = "A  Turn the page";
                if (act) {
                    say("\"If I ever forget: stand with your\nback to the fire. Do not run.\nIt only wants to come home.\"");
                    s.textLeft = 11;
                    go(kKnows);
                }
            }
        }
        hint(24, "There is paper on the tree.");
        break;
    }
    case kKnows: { // a light behind the player, and no shadow in front
        night(0, 1, 6);
        s.free = t > 20;
        if (t < 7) { glow(0.65f); if (t > 2) s.free = false; }
        else {
            V ahead = {homeward, 0, 0};
            speed = 1.8f;
            target = V{p.x, 1.95f, p.z} - ahead * 1.5f;
            glow(0.65f + 0.35f * smooth((t - 7) / 3));
            if (!s.free) lookAt(p, V{p.x, 0, p.z} + ahead * 2.9f, dt * 1.4f);
        }
        sayAt(0, 6.5f, "You know this writing.\nIt is yours.");
        sayAt(1, 11.5f, "The light is right behind you.");
        sayAt(2, 15.5f, "Everything here has a shadow.\nEverything but you.");
        if (t > 20) {
            shade.at = V{p.x - homeward * 5, 0, p.z};
            float x = shade.at.x, z = shade.at.z;
            walk(x, z);
            shade.at.x = x; shade.at.z = z;
            feet[1] = {shade.at, shade.at, 0, 0};
            shade.there = true;
            go(kHomeward);
        }
        break;
    }
    case kHomeward: { // steps behind the player, that stop when the player stops
        night(0, 1, 6);
        V hand = V{p.x, 1.35f, p.z} + V{-sinf(p.yaw - 0.1f), 0, -cosf(p.yaw - 0.1f)} * 1.3f + V{-cosf(p.yaw), 0, sinf(p.yaw)} * 0.6f;
        target = hand + hover * 0.3f;
        speed = 6;
        glow(0.62f);
        fire.level += (0.8f - fire.level) * fminf(1, dt * 0.3f);
        float behind = flatDistance(p, shade.at);
        shade.turn = atan2f(near(p.x - shade.at.x), near(p.z - shade.at.z));
        if (toFire > 9) {
            if (behind > 3.8f) ghostWalks(p, {p.x, 0, p.z}, fminf(2.8f, 0.9f + (behind - 3.8f) * 2), dt);
            else if (behind < 2.4f) ghostWalks(p, shade.at * 2 - V{p.x, 0, p.z}, 1.6f, dt);
        }
        sayAt(0, 5, "Steps in the snow, behind you.");
        sayAt(1, 13, "They stop when you stop.");
        if (toFire < 5.5f) {
            shade.there = false;
            say("The fire is still burning.\nThe Wisp slips back into it.");
            soundWisp(kWispRises);
            go(kStands);
        }
        hint(50, "The fire is waiting.");
        break;
    }
    case kStands: {
        night(0, 1, 6);
        speed = 5;
        target = home + V{0, 0.9f, 0};
        float left = flatDistance({wisp.at.x, wisp.at.z, 0, 0}, home);
        if (line == 0) {
            glow(0.62f);
            if (left < 0.4f) { line = 1; soundWisp(kFireCatches); told = 0; }
        } else {
            wisp.real = wisp.mirrored = 0;
            torch.level = fmaxf(0, torch.level - dt);
            fire.level += (1.1f - fire.level) * fminf(1, dt * 1.2f);
            if (toFire > 1.7f && toFire < 5 && facing(p, home) < -0.55f) {
                s.prompt = "A  Stand still";
                if (act) {
                    away = normalize(V{near(p.x - home.x), 0, near(p.z - home.z)});
                    wisp.at = home + V{0, 1, 0};
                    s.free = false;
                    s.text = nullptr;
                    go(kComes);
                }
            }
            if (told > 9 && !saidHint) { saidHint = true; say("Stand with your back to the fire."); }
            if (told > 34) { told = 5; saidHint = false; }
        }
        break;
    }
    case kComes: { // it comes to the player's feet
        night(0, 1, 9);
        s.free = false;
        // High above the fire, the Wisp throws whole shadows, with their heads.
        speed = 1.4f;
        target = home + V{0, 3.5f, 0};
        glow(1.9f * smooth((t - 0.5f) / 3));
        wisp.real = wisp.mirrored = 0.8f * smooth(t / 2);
        fire.level += (0.22f - fire.level) * fminf(1, dt * 0.8f);
        float far = 7.5f * (1 - smooth((t - 4) / 9.5f));
        lookAt(p, V{p.x, 0, p.z} + away * (4.2f - 0.9f * smooth((t - 8) / 5)), dt * 1.3f);
        if (t > 4) {
            if (!shade.there) { shade.there = true; shade.at = V{p.x, 0, p.z} + away * 7.5f; feet[1] = {shade.at, shade.at, 0, 0}; soundWisp(kShadeBreathes); }
            shade.at = V{p.x, 0, p.z} + away * far;
            shade.turn = atan2f(away.x, away.z);
            int foot = feet[1].foot;
            leavePrints(1, shade.at);
            if (foot != feet[1].foot) soundStepOf(near(shade.at.x - p.x), near(shade.at.z - p.z));
        }
        sayAt(0, 2, "Do not turn around.");
        sayAt(1, 7, "It is afraid too.");
        if (t > 13.6f) {
            soundWisp(kStonesMeet);
            say("It fits.");
            soundHush = false; soundMusic = 2;
            moon.hour = 0.3f;
            go(kWhole);
        }
        break;
    }
    case kWhole: // the player has a shadow
        night(0.75f, smooth(1 - t / 14), 9);
        s.free = t > 2.5f;
        speed = 1;
        target = home + V{0.5f * sinf(time * 0.5f), 3.5f, 0.5f * cosf(time * 0.5f)};
        glow(1.9f); wisp.real = wisp.mirrored = 0.8f;
        fire.level += (0.6f - fire.level) * fminf(1, dt * 0.3f);
        shade.at = {p.x, 0, p.z};
        shade.turn = p.yaw;
        sayAt(0, 4.5f, "When you move, it moves.");
        sayAt(1, 13, "It was never hunting you.");
        sayAt(2, 20, "Behind the trees, the sky\nis a little less black.");
        s.fade = 1 - smooth((t - 25) / 4);
        if (t > 29.5f) { s.finished = 4; go(kEnd4); }
        break;
    case kEnd4:
        shade.at = {p.x, 0, p.z};
        s.text = "End of part four\nYour shadow";
        s.textLeft = 1;
        if (t > 3) { s.prompt = "A  Stay a little longer"; if (act) { s.text = nullptr; s.free = true; go(kDawn); } }
        break;
    case kDawn:
        night(0.75f, 0, 9);
        speed = 2;
        target = home + V{0.5f * sinf(time * 0.5f), 3.5f, 0.5f * cosf(time * 0.5f)};
        glow(1.9f); wisp.real = wisp.mirrored = 0.8f;
        shade.there = true;
        shade.at = {p.x, 0, p.z};
        shade.turn = p.yaw;
        fire.level = 0.6f;
        sayAt(0, 2, "The night is still here.\nIt is waiting for you.");
        if (t > 4 && offer(3.6f, home, "A  Wait for the morning")) {
            say("This time you do not hide.\nYou let the fire burn down.");
            soundHush = true; soundMusic = -1;
            s.free = false;
            flees = sunnyPlace(p); // the next steps go there
            go(kBreaks);
        }
        hint(16, "The fire is getting low.\nIt is allowed to.");
        break;
    case kBreaks: { // the first sunrise
        lights(0, 0.75f, 9);
        moon.dark = 0;
        lantern.on = torch.level > 0; lantern.at = wisp.at;
        moon.clock = 3 + clamp01((t - 2) / 24);
        fire.level += (0.12f - fire.level) * fminf(1, dt * 0.15f);
        // The Wisp gets pale in the light of the day.
        float pale = 0.8f - 0.45f * smooth((t - 10) / 12);
        wisp.real = wisp.mirrored = pale;
        speed = 1.5f;
        target = V{p.x, 1.7f, p.z} + V{-sinf(p.yaw - 0.45f), 0, -cosf(p.yaw - 0.45f)} * 2.4f + hover;
        forest.season = between(kSeasons[2], kSeasons[1], smooth((t - 15) / 16));
        s.free = false;
        if (t > 1.5f && t < 14) {
            float left = flatDistance(p, flees);
            if (left > 0.05f) {
                float step = fminf(fminf(0.9f, 0.4f + left) * dt, left), x = p.x, z = p.z, round = toFire < 1.9f ? 1 : 0; // and not through the fire
                V to = {near(flees.x - p.x) / left, 0, near(flees.z - p.z) / left}, out = {near(p.x - home.x) / (toFire + 0.01f), 0, near(p.z - home.z) / (toFire + 0.01f)};
                float turnTo = out.x * to.z - out.z * to.x > 0 ? 1 : -1;
                if (round > 0 && dot(out, to) < 0) to = V{-out.z, 0, out.x} * turnTo;
                p.x += to.x * step; p.z += to.z * step;
                walk(p.x, p.z);
                s.moved = sqrtf(near(p.x - x) * near(p.x - x) + near(p.z - z) * near(p.z - z));
            }
        }
        if (!s.free) lookAt(p, V{p.x, 0, p.z} + V{0.907f, 0, -0.421f} * 20 + V{0, 1.6f + 3.6f * smooth((t - 3) / 12), 0}, dt * 0.7f);
        if (t - dt < 9 && t >= 9) { soundHush = false; soundMusic = 0; }
        sayAt(0, 7, "Behind the river,\nthe black turns blue.");
        sayAt(1, 17, "The sun.\nYou had forgotten its colour.");
        sayAt(2, 24.5f, "The snow lets the forest go.");
        if (t > 30) { turned = false; fire.level = 0.12f; forest.season = kSeasons[1]; moon.clock = 4; clearPrints(); go(kMorning); }
        break;
    }
    case kMorning: { // leave or stay
        lights(0, 0.75f, 9);
        wisp.real = wisp.mirrored = 0.35f;
        speed = 2.5f;
        target = home + V{1.5f * sinf(time * 0.5f), 1.4f, 1.5f * cosf(time * 0.5f)} + hover;
        float moved = near(p.x - home.x), gone = fabsf(moved);
        if (line < 2 && t < 5.5f && s.fade > 0.99f && !turned) { // the first look goes to the shadow
            V sun = forest.light.sun;
            s.free = false;
            lookAt(p, V{p.x, 0, p.z} - V{sun.x, 0, sun.z} * (1.1f / sun.y), dt * 1.8f);
        } else if (!s.free) { s.free = true; turned = true; }
        sayAt(0, 1.5f, "It is morning.\nYour shadow lies at your feet.");
        sayAt(1, 9, "The path does not lead back\nany more. You can go.");
        sayAt(2, 17, "Or you can sit down,\nand keep the fire.");
        if (gone > 13 && !touched) { touched = true; line = 3; say("The Wisp stays with the fire.\nIt rings once."); soundWisp(kWispRings, 2); }
        if (gone < 8) touched = false;
        if (gone > 24) { setsOut = moved > 0 ? 1 : -1; s.free = false; go(kGone); break; }
        if (t > 3 && offer(3.2f, home, "A  Sit down and keep the fire")) { s.free = false; go(kKeeps); }
        break;
    }
    case kGone: { // by itself along the path, into the light
        lights(0, 0.75f, 9);
        wisp.real = wisp.mirrored = 0;
        V ahead = onPath(p.x + setsOut * 3, 0);
        lookAt(p, onPath(p.x + setsOut * 9, 1.5f), dt * 1.2f);
        float x = near(ahead.x - p.x), z = near(ahead.z - p.z), step = 1.5f * smooth(t / 1.5f) * dt / sqrtf(x * x + z * z + 1e-6f);
        p.x += x * step; p.z += z * step;
        walk(p.x, p.z);
        s.moved = 1.5f * smooth(t / 1.5f) * dt;
        sayAt(0, 1, "You do not look back.");
        sayAt(1, 6, "Your shadow comes with you.");
        moon.glare = smooth((t - 3) / 8);
        if (t > 11.5f) { ending = 1; s.finished = 5; go(kEnd5); }
        break;
    }
    case kKeeps: { // a whole day, and the night again
        lights(0, 0.9f, 9);
        float day = clamp01((t - 4) / 32), soon = fminf(1, dt * 1.2f);
        moon.clock = 4 + 3 * (0.65f * day + 0.35f * smooth(day));
        moon.hour = 0.25f;
        s.eye += (0.95f - s.eye) * soon;
        shade.tall += (0.62f - shade.tall) * soon;
        if (fabsf(shade.tall - 0.62f) < 0.003f) shade.tall = 0.62f;
        // Back to where the whole fire can be seen.
        if (toFire < 3.4f && t < 6) {
            V out = V{near(p.x - home.x), 0, near(p.z - home.z)} * (1 / (toFire + 0.01f));
            float step = fminf(0.8f * dt, 3.4f - toFire);
            p.x += out.x * step; p.z += out.z * step;
            walk(p.x, p.z);
        }
        lookAt(p, home + V{0.5f * sinf(t * 0.12f), 1.05f + 0.5f * smooth((t - 8) / 8) * (1 - evening(moon.clock)), 0.5f * cosf(t * 0.12f)}, dt * 0.8f);
        forest.season = between(kSeasons[1], kSeasons[0], smooth((moon.clock - 4.7f) / 1.3f));
        float late = evening(moon.clock);
        fire.level = 0.12f + 0.88f * late;
        if (late > 0 && !turned) { turned = true; soundWisp(kFireCatches, 0.8f); }
        wisp.real = wisp.mirrored = 0.35f + 0.25f * late;
        speed = 2;
        target = home + V{1.7f * sinf(time * 0.5f), 1.5f, 1.7f * cosf(time * 0.5f)} + hover;
        sayAt(0, 1.5f, "You sit down.\nYour shadow sits down with you.");
        sayAt(1, 11, "The day walks over the forest.");
        sayAt(2, 21, "The leaves turn. The light goes.");
        sayAt(3, 31, "The night comes back.\nNow it always has a morning.");
        sayAt(4, 39, "And if somebody wakes up here,\nthe fire will be burning.");
        s.fade = fminf(s.fade + dt * 0.5f, 1 - smooth((t - 45) / 4));
        if (t > 49.5f) { ending = 2; s.finished = 5; go(kEnd5); }
        break;
    }
    case kEnd5: // the light goes out, and the name glows once more
        s.free = false;
        if (ending == 1) { s.fade = 1 - smooth(t / 3.5f); if (t > 3.6f) moon.glare = 0; } else s.fade = 0;
        s.title = smooth((t - 3.5f) / 3);
        sayAt(0, 2, ending == 1 ? "You left with the morning." : "You kept the fire.");
        sayAt(1, 9, "The end");
        sayAt(2, 15, "Every light and every shadow\nin this forest was traced,\nray by ray.");
        if (t > 9) { s.prompt = "A  Back to the morning"; if (act) { storyBegin(p, 5); return; } }
        break;
    default: break;
    }
    if (s.step >= kBreaks) { // the shadow stays now
        shade.there = true;
        shade.at = {p.x, 0, p.z};
        shade.turn = p.yaw;
    }
    s.sparks = s.step == kFigure || s.step == kHours || s.step == kDigs ? 0.1f : forest.season.snow > 0 || (s.step >= kBreaks && s.step < kKeeps) ? 0.0f : 1;

    if (s.step != kRises) fly(dt);
    if (s.step == kCalls || s.step == kWaits || s.step == kSeen) wisp.at.z = riverCenter(wisp.at.x) + 0.3f * sinf(time * 0.9f);
    bool heard = s.step >= kSeen && s.step <= kAsks && s.step != kRises;
    soundWispAt(wisp.at.x, wisp.at.z);
    if (heard && (ring -= dt) < 0) { soundWisp(kWispRings); ring = 3.5f + 2 * noise(time * 7, 11); }
}

V storyGoal(const Player& p) {
    V to = home;
    switch (story.step) {
#if defined(AUTOTEST) && (AUTOTEST == 4) // the other way along the river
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
    case kCarries: to = before(notes[0], 1.2f); break;
    case kReads: to = story.since < 3 ? V{p.x, 0, p.z} : way > 0 ? shadePlace(1) : V{stones.end.x, 0, riverCenter(stones.end.x) + kPathOffset}; break;
    case kFollows: to = {stones.end.x, 0, riverCenter(stones.end.x) + kPathOffset}; break;
    case kStones: to = before(notes[1], 1.3f); break;
    case kHours: to = stones.end + V{-4.4f, 0, -2.2f}; break; // where the three can be seen from the side
    case kDigs: to = stones.end; break;
    case kReturns: to = {home.x, 0, home.z}; break;
    case kPrintsGo:
#if defined(AUTOTEST) && (AUTOTEST == 8) // not where the footprints go
        if (flatDistance(p, winter.ice) > 14 && near(p.x - home.x) < 20 && story.since > 1) return onPath(p.x - 4, 0);
        return winter.watch;
#else
        return shade.at;
#endif
    case kGrove: return before(notes[0], 1.1f);
    case kTurns: case kBlocked: case kYields: case kMelts: return winter.watch - winter.toMoon * 0.8f;
    case kBrings: to = {home.x, 0, home.z}; break;
    case kListens:
#if defined(AUTOTEST) && (AUTOTEST == 10) // first the wrong way
        if (spot == 0 && line == 0) return onPath(p.x - 4, 0);
#endif
        to = {hides[spot].x, 0, hides[spot].z}; break;
    case kFinds: return {hides[2].x, 0, hides[2].z};
    case kHolds: case kKnows: return before(notes[0], 1.2f);
    case kHomeward:
#if defined(AUTOTEST) && (AUTOTEST == 10) // stops to look back
        if (story.since > 5 && story.since < 9.2f) return {p.x, 0, p.z};
#endif
        to = {home.x, 0, home.z}; break;
    case kStands: return flatDistance(p, home) > 3.6f ? home : V{p.x, 0, p.z};
    case kMorning:
#if defined(AUTOTEST) && (AUTOTEST == 11) // leaves
        return onPath(p.x - 4, 0);
#else
        return home;
#endif
    case kWhole: { // around the fire
        float x = near(p.x - home.x), z = near(p.z - home.z), inv = 3.6f / (sqrtf(x * x + z * z) + 0.01f);
        return home + V{(x * 0.9f + z * 0.44f) * inv, 0, (z * 0.9f - x * 0.44f) * inv};
    }
    case kFigure: case kFound: return {p.x, 0, p.z};
    default: return to;
    }
    float left = near(to.x - p.x);
    if (story.step >= kSeen && story.step != kReturns && story.step != kBrings && story.step < kThaw && left * way < -12) left += way * kTile;
    return fabsf(left) > 5 ? onPath(p.x + (left > 0 ? 4 : -4), 0) : to;
}
