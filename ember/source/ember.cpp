// Ember: the program around the story. Screens, buttons, texts and saving. See STORY.md for the plan.
#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include "engine.h"
#include "fire.h"
#include "sound.h"
#include "stones.h"
#include "winter.h"
#include "story.h"
#include "text.h"

extern "C" { u32 __stacksize__ = 64 * 1024; } // the main thread traces too

#ifdef AUTOTEST
extern uint32_t splitAt;
extern int skip;
#endif

namespace {

constexpr float kEyeHeight = 1.6f;

float paintMs;
float partMs[3]; // of the last picture: before the rays, rays, small lights
float draw(V head, float yaw, float pitch, float depth) { // returns milliseconds
    u64 begin = svcGetSystemTick();
    int views = depth > 0.01f ? 2 : 1;
    frame.chunks = views * kChunksPerEye;
    for (int e = 0; e < views; e++) frame.cameras[e] = lookFrom(head, yaw, pitch, views > 1 ? e * 2 - 1 : 0, depth);
    moveSparks(frame.cameras[0].eye, frame.cameras[0].forward);
    for (int e = 0; e < views; e++) prepareView(e, frame.cameras[e]);
    u64 prepared = svcGetSystemTick();
    partMs[0] = (float)((prepared - begin) / CPU_TICKS_PER_MSEC);
    renderFrame();
    u64 traced = svcGetSystemTick();
    partMs[1] = (float)((traced - prepared) / CPU_TICKS_PER_MSEC);
    if (!frame.settings.showRays)
        for (int e = 0; e < views; e++) drawSparks(e, frame.cameras[e], frame.buffers[e]);
    partMs[2] = (float)((svcGetSystemTick() - traced) / CPU_TICKS_PER_MSEC);
    return (float)((svcGetSystemTick() - begin) / CPU_TICKS_PER_MSEC);
}

[[maybe_unused]] float toward(float x, float z, V to) { return atan2f(-(to.x - x), -(to.z - z)); } // yaw

#ifdef AUTOTEST
uint32_t image[2][kWidth * kHeight];

// The lists by direction must give the same shadows as testing everything.
void testShadows(FILE* log) {
    static Fire::Entry all[kMaxThings];
    int count = 0, wrong = 0, dark = 0;
    V home = firePlace();
    for (int i = 0; i < forest.count; i++) {
        const Thing& o = forest.things[i];
        float x = o.x - home.x, z = o.z - home.z;
        x -= kTile * floorf(x / kTile + 0.5f); z -= kTile * floorf(z / kTile + 0.5f);
        if (o.kind == Kind::Mushroom && sqrtf(x * x + z * z) > 6) continue;
        all[count++] = entryFor(o, x, z, -9, o.reach + 0.14f, false);
    }
    srand(5);
    constexpr int kPoints = 20000;
    for (int i = 0; i < kPoints; i++) {
        if (i % 1000 == 0) {
            moveForest(i * 0.01f); moveFire(i * 0.01f, home);
            for (int k = 0; k < count; k++) all[k] = entryFor(*all[k].thing, all[k].x, all[k].z, -9, all[k].wide, false); // the wind moved them
        }
        float a = rand() % 6283 * 0.001f, r = 0.3f + rand() % 2500 * 0.01f;
        V p = fire.base + V{cosf(a) * r, rand() % 3 ? 0.0f : rand() % 800 * 0.01f, sinf(a) * r};
        float quick = throughToFire(fire, p), full = throughThings(fire, p, all, count);
        wrong += fabsf(quick - full) > 0.03f;
        dark += full < 0.5f;
    }
    fprintf(log, "%s: %d of %d shadows differ from testing all %d things (%d%% dark)\n", wrong ? "FAIL" : "ok", wrong, kPoints, count, dark * 100 / kPoints);
}

// Saves what is heard next to the fire.
void testSound(FILE* log) {
    if (!soundInit()) { fprintf(log, "FAIL: no sound\n"); return; }
    FILE* file = fopen("sdmc:/ember/sound.raw", "wb");
    static int16_t mix[1280 * 2];
    int loudest = 0;
    double power[2] = {};
    for (int i = 0; i < 25 * 24; i++) { // ten seconds close to it, then a walk away
        float away = i < 250 ? 2.5f : 2.5f + (i - 250) * 0.03f;
        soundUpdate(fire.base.x - away, fire.base.z, toward(-1, 0, {0, 0, 0}), 0, 0.04f);
        soundMix(mix, 1280, 32000);
        for (int16_t v : mix) { loudest = abs(v) > loudest ? abs(v) : loudest; if (i < 50 || i >= 550) power[i >= 550] += (double)v * v; }
        if (file) fwrite(mix, 1, sizeof mix, file);
    }
    if (file) fclose(file);
    fprintf(log, "%s: sound, loudest %d%%, average %.1f%% close, %.1f%% far\n", loudest < 32767 ? "ok" : "FAIL", loudest * 100 / 32767,
            sqrt(power[0] / (50 * 2560)) / 327.67, sqrt(power[1] / (50 * 2560)) / 327.67);
    soundExit();
}

void autotest() {
    mkdir("sdmc:/ember", 0777);
    FILE* log = fopen("sdmc:/ember/log.txt", "w");
    if (!log) return;
    char path[64];
    frame.buffers[0] = image[0]; frame.buffers[1] = image[1];
    V f = firePlace();
    u64 begun = svcGetSystemTick();
    for (int i = 0; i < 20; i++) moveFire(i, f);
    fprintf(log, "moving the fire takes %.2f ms\n", (float)((svcGetSystemTick() - begun) / CPU_TICKS_PER_MSEC) / 20);
    V least = {9, 9, 9}, most3 = {-9, -9, -9};
    for (int i = 0; i < 600; i++) {
        moveFire(i / 30.0f, f);
        V l = fire.light - fire.base;
        least = {fminf(least.x, l.x), fminf(least.y, l.y), fminf(least.z, l.z)};
        most3 = {fmaxf(most3.x, l.x), fmaxf(most3.y, l.y), fmaxf(most3.z, l.z)};
    }
    V range = (most3 - least) * 100;
    fprintf(log, "in 20 s the light moves over %.0f x %.0f x %.0f cm\n", range.x, range.y, range.z);
    fprintf(log, "painting the patterns takes %.0f ms\n", paintMs);
    int most = 0;
    moveFire(0, f);
    for (const auto& list : fire.counts) for (int n : list) most = n > most ? n : most;
    fprintf(log, "cores used: %d, %d things, at most %d in one direction of the fire\n", workerCount, forest.count, most);
    const struct { const char* name; float x, z, turn, pitch; } shots[] = { // relative to the fire
        {"near", -3.2f, -1.2f, 0, 0.12f},   {"path", -8, -2.2f, 0, 0.02f}, {"trees", 1, 10, 0, 0.12f},
        {"river", -3.5f, -8.6f, 0, 0.2f},       {"far", -15, -2.4f, 0, 0},     {"side", 5.5f, 4.5f, 0.75f, 0.15f}};
    int shotCount = AUTOTEST == 1 ? 6 : 0;
    for (int s = 0; s < shotCount; s++) {
        const auto& shot = shots[s];
        float x = f.x + shot.x, z = f.z + shot.z;
        walk(x, z);
        V head = {x, kEyeHeight, z};
        moveForest(20);
        moveFire(20, head);
        float yaw = toward(x, z, fire.base) + shot.turn;
        fprintf(log, "%-6s", shot.name);
        for (int q = 1; q <= 4; q++) {
            frame.settings = {q, 2, false};
            float ms[3], share[3] = {};
            for (int mode = q == 4 ? 2 : 0; mode < 3; mode++) {
                fire.level = mode ? 1 : 0;
                fire.shadows = mode == 2;
                moveFire(20, head);
                draw(head, yaw, shot.pitch, 0);
                ms[mode] = draw(head, yaw, shot.pitch, 0);
                uint32_t rays, pixels;
                countRays(rays, pixels);
                share[mode] = pixels * 100.0f / (kWidth * kHeight);
                snprintf(path, sizeof path, "sdmc:/ember/%s-q%d-%s.bmp", shot.name, q, mode == 0 ? "out" : mode == 1 ? "plain" : "fire");
                if (q >= 2) saveBmp(path, image[0]);
            }
            if (q == 2) fprintf(log, " (traced %.0f, %.0f, %.0f%%; before %.1f, rays %.1f, lights %.1f)", share[0], share[1], share[2], partMs[0], partMs[1], partMs[2]);
            if (q < 4) fprintf(log, " | %s: no fire %.1f, no shadows %.1f, fire %.1f ms", kQualityNames[q], ms[0], ms[1], ms[2]);
        }
        frame.settings = {2, 2, false};
        fprintf(log, " | 3D %.1f\n", draw(head, yaw, shot.pitch, 1));
        fflush(log);
    }
    // How much detail can be left out: time, and difference from the picture with every point traced.
    if (AUTOTEST == 2) {
        static uint32_t exact[kWidth * kHeight];
        const int limits[] = {48, 0, 0, 0};
        float ms[4] = {}, error[4] = {}, wrong[4] = {};
        for (int s = 0; s < 12; s++) {
            const auto& shot = shots[s % 6];
            forest.season = kSeasons[s < 6 ? 0 : 2];
            float x = f.x + shot.x, z = f.z + shot.z;
            walk(x, z);
            V head = {x, kEyeHeight, z};
            moveForest(20);
            moveFire(20, head);
            float yaw = toward(x, z, fire.base) + shot.turn;
            frame.settings = {4, 2, false};
            draw(head, yaw, shot.pitch, 0);
            memcpy(exact, image[0], sizeof exact);
            frame.settings = {2, 2, false};
            for (int k = 0; k < 4; k++) {
                skip = limits[k] ? 0 : 4; // without patterns
                splitAt = (limits[k] ? limits[k] : 26) * 0x010101;
                ms[k] += draw(head, yaw, shot.pitch, 0) / 12;
                for (int p = 0; p < kWidth * kHeight; p++) {
                    int d = abs((int)(image[0][p] >> 16 & 255) - (int)(exact[p] >> 16 & 255));
                    error[k] += d / (12.0f * kWidth * kHeight);
                    wrong[k] += (d > 24) * 100 / (12.0f * kWidth * kHeight);
                }
            }
        }
        skip = 0;
        for (int k = 0; k < 4; k++) fprintf(log, "split above %d: %.1f ms, error %.2f, visibly wrong %.2f%%\n", limits[k], ms[k], error[k], wrong[k]);
        splitAt = 0x303030;
        forest.season = kSeasons[0];
        fflush(log);
    }
    // Around the fire, looking at it and away from it.
    if (AUTOTEST == 2)
        for (int q = 1; q <= 3; q++) {
            frame.settings = {q, 2, false};
            float sum = 0, worst = 0;
            for (int i = 0; i < 60; i++) {
                float a = i * 0.1047f, r = 3 + 5 * (i % 3) * 0.5f, x = f.x + cosf(a) * r, z = f.z + sinf(a) * r;
                walk(x, z);
                V head = {x, kEyeHeight, z};
                moveForest(i * 0.3f);
                moveFire(i * 0.3f, head);
                float ms = draw(head, toward(x, z, fire.base) + (i % 4) * 1.57f, 0.03f, 0);
                sum += ms; worst = fmaxf(worst, ms);
                if (q == 2 && i < 3) { snprintf(path, sizeof path, "sdmc:/ember/round%d.bmp", i); saveBmp(path, image[0]); }
            }
            fprintf(log, "around the fire, %s: %.1f ms on average, %.1f at worst\n", kQualityNames[q], sum / 60, worst);
            fflush(log);
        }
    if (AUTOTEST == 2) { testShadows(log); testSound(log); }
    // The same place in a row of moments: the shadows must move.
    if (AUTOTEST == 1) {
        frame.settings = {2, 2, false};
        float x = f.x + 1, z = f.z + 10;
        forest.season = kSeasons[2];
        for (int i = 0; i < 3; i++) {
            const float places[3][2] = {{-3, -3}, {-14, -2.4f}, {2, 12}};
            float x = f.x + places[i][0], z = f.z + places[i][1];
            V head = {x, kEyeHeight, z};
            moveFire(20, head);
            draw(head, toward(x, z, fire.base), 0.15f, 0);
            snprintf(path, sizeof path, "sdmc:/ember/winter%d.bmp", i);
            saveBmp(path, image[0]);
        }
        forest.season = kSeasons[0];
        static uint32_t before[kWidth * kHeight];
        for (int i = 0; i < 8; i++) {
            forest.season = kSeasons[i < 4 ? 0 : 2];
            V head = {x, kEyeHeight, z};
            moveFire(20 + i * 0.5f, head);
            draw(head, toward(x, z, fire.base), 0.12f, 0);
            int moved = 0;
            for (int p = 0; p < kWidth * kHeight; p++) moved += abs((int)(image[0][p] >> 16 & 255) - (int)(before[p] >> 16 & 255)) > 5;
            memcpy(before, image[0], sizeof before);
            if (i && i != 4) fprintf(log, "%s, after 0.5 s, %d%% of the picture has changed a little\n", forest.season.name, moved * 100 / (kWidth * kHeight));
            snprintf(path, sizeof path, "sdmc:/ember/moment%d.bmp", i);
            saveBmp(path, image[0]);
        }
    }
    fprintf(log, "%s: every list was long enough (%d dropped)\n", forest.dropped ? "FAIL" : "ok", forest.dropped);
    fprintf(log, "done\n");
    fclose(log);
}
#endif

// ---- Texts. Each is drawn once, and then only its brightness changes.
struct Label {
    Canvas canvas;
    const char* shown = nullptr;
    float light = 0;
    void init(int width, int height) { canvas = {width, height, (uint8_t*)malloc(width * height)}; canvas.clear(); }
    // The old text goes before the new one comes. True when something changed.
    bool update(const char* wanted, float dt, float y, float scale) {
        float before = light;
        if (wanted != shown) {
            light -= dt * 3;
            if (light > 0) return true;
            light = 0;
            shown = wanted;
            canvas.clear();
            if (shown) textDraw(canvas, canvas.width * 0.5f, y, scale, 0.4f, shown);
            return true;
        }
        if (shown) light = fminf(1, light + dt * 1.6f);
        return light != before;
    }
};
Label words, action, title;

// The lower screen: rows of a label on black.
[[maybe_unused]] void showLabel(const Label& l, int top, V color) {
    u16 w, h;
    u16* fb = (u16*)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &w, &h);
    u16 shades[256];
    float light = l.light * l.light * (3 - 2 * l.light);
    for (int i = 0; i < 256; i++) {
        float a = i * light;
        shades[i] = (u16)((int)(color.x * a) >> 3 << 11 | (int)(color.y * a) >> 2 << 5 | (int)(color.z * a) >> 3);
    }
    for (int y = 0; y < l.canvas.height; y++)
        for (int x = 0; x < l.canvas.width; x++) fb[x * 240 + 239 - (y + top)] = shades[l.canvas.cover[y * l.canvas.width + x]];
    GSPGPU_FlushDataCache(fb, 320 * 240 * 2);
}

// The name of the game over the picture, with a glow like embers.
void drawTitle(uint32_t* fb, float light, float time) {
    const Canvas& c = title.canvas;
    for (int y = 0; y < c.height; y++)
        for (int x = 0; x < c.width; x++) {
            int a = c.cover[y * c.width + x];
            if (!a) continue;
            float hot = light * a * (0.75f + 0.25f * noise(x * 0.09f, y * 0.12f + time * 1.1f)), down = (float)y / c.height;
            uint32_t& p = fb[x * kHeight + kHeight - 1 - (y + 62)];
            int add[3] = {(int)(hot * 1.1f), (int)(hot * (0.86f - 0.5f * down)), (int)(hot * (0.62f - 0.55f * down))};
            uint32_t out = 0xFF;
            for (int k = 0; k < 3; k++) { int v = (p >> (24 - 8 * k) & 255) + add[k]; out |= (uint32_t)(v > 255 ? 255 : v) << (24 - 8 * k); }
            p = out;
        }
}
void makeTitle() {
    title.init(kWidth, 80);
    textDraw(title.canvas, kWidth * 0.5f, 4, 1.7f, 16, "EMBER");
    // A soft halo: the letters, spread out and faint.
    Canvas& c = title.canvas;
    static uint8_t sharp[kWidth * 80];
    static uint16_t sums[kWidth * 80];
    memcpy(sharp, c.cover, sizeof sharp);
    constexpr int r = 6;
    for (int y = 0; y < c.height; y++)
        for (int x = 0; x < c.width; x++) {
            int sum = 0;
            for (int k = -r; k <= r; k++) if (x + k >= 0 && x + k < c.width) sum += sharp[y * c.width + x + k] * (r + 1 - abs(k));
            sums[y * c.width + x] = (uint16_t)(sum / ((r + 1) * (r + 1)));
        }
    for (int y = 0; y < c.height; y++)
        for (int x = 0; x < c.width; x++) {
            int sum = 0;
            for (int k = -r; k <= r; k++) if (y + k >= 0 && y + k < c.height) sum += sums[(y + k) * c.width + x] * (r + 1 - abs(k));
            int halo = sum / ((r + 1) * (r + 1)) / 2, i = y * c.width + x;
            c.cover[i] = (uint8_t)(sharp[i] > halo ? sharp[i] : halo);
        }
}

constexpr const char* kSaveFolder = "sdmc:/3ds/ember";
constexpr const char* kSavePath = "sdmc:/3ds/ember/save.txt";
int savedPart() {
    int part = 0;
    if (FILE* f = fopen(kSavePath, "r")) { if (fscanf(f, "ember %d", &part) != 1) part = 0; fclose(f); }
    return part;
}
bool savePart(int part) {
    mkdir("sdmc:/3ds", 0777); mkdir(kSaveFolder, 0777);
    FILE* f = fopen(kSavePath, "w");
    if (!f) return false;
    bool good = fprintf(f, "ember %d\n", part) > 0;
    return fclose(f) == 0 && good;
}

// One moment of the game, without the drawing.
void live(float dt, float time, Player& p, bool act, float walked) {
    storyUpdate(dt, time, p, act);
    forest.fade = story.fade;
    float awake = story.step >= kBurns ? story.sparks : 0; // no other light until the fire burns
    forest.fireflies = story.step < kBurns ? 0 : forest.fireflies + fminf(fmaxf(awake - forest.fireflies, -dt * 0.5f), dt * 0.2f);
    moveMoon();
    moveForest(time);
    planShafts(story.turn != 0 ? 10 : 6);
    moveFire(time, {p.x, story.eye, p.z});
    moveTorch(time, {p.x, story.eye, p.z}, p.yaw);
    soundUpdate(p.x, p.z, p.yaw, walked, dt);
}

#ifdef AUTOTEST
// Single points much brighter than everything around them: holes in the picture.
int countDots(const uint32_t* fb, int* where) {
    auto light = [&](int x, int y) { uint32_t p = fb[x * kHeight + y]; return (int)((p >> 24) + (p >> 16 & 255) + (p >> 8 & 255)); };
    int count = 0;
    for (int x = 1; x < kWidth - 1; x++)
        for (int y = 1; y < kHeight - 1; y++) {
            int here = light(x, y), around = 0;
            if (here < 450) continue;
            for (int k = 0; k < 9; k++) if (k != 4 && light(x + k % 3 - 1, y + k / 3 - 1) > here - 250) around++;
            if (around > 2) continue;
            if (!count++) *where = x * 1000 + kHeight - 1 - y;
        }
    return count;
}

// While the moon or the sun moves, the shadows in the pictures must move as evenly as in exact ones.
void testMoving(int scene) { // the moon at the stones, the same with little traced exactly, the day at the fire
    char path[64];
    mkdir("sdmc:/ember", 0777); snprintf(path, sizeof path, "sdmc:/ember/t%d", AUTOTEST); mkdir(path, 0777);
    snprintf(path, sizeof path, "sdmc:/ember/t%d/log.txt", AUTOTEST);
    FILE* log = fopen(path, "w");
    if (!log) return;
    constexpr int kFrames = 64, kWarm = 48, kStep = 4, kPoints = (kWidth / kStep) * (kHeight / kStep);
    static uint8_t right[kFrames][kPoints], got[2][kPoints];
    auto shrink = [&](uint8_t* to) { for (int x = 0; x < kWidth / kStep; x++) for (int y = 0; y < kHeight / kStep; y++) to[x * (kHeight / kStep) + y] = (uint8_t)(image[0][x * kStep * kHeight + y * kStep] >> 16); };
    auto apart = [&](const uint8_t* a, const uint8_t* b) { long sum = 0; for (int k = 0; k < kPoints; k++) sum += abs(a[k] - b[k]); return (float)sum / kPoints; };
    frame.buffers[0] = image[0]; frame.buffers[1] = image[1];
    frame.settings = {2, 2, false};
    fire.level = 0; wisp = Wisp(); torch.level = 0; forest.fireflies = 0;
    V at = scene < 2 ? stones.end + V{-4.4f, 0, -2.2f} : firePlace() + V{-3.2f, 0, -1};
    V look = scene < 2 ? stones.end + V{0, 0, -1.8f} : firePlace();
    float yaw = toward(at.x, at.z, look), exact = scene == 0 ? 15 : scene == 1 ? 1.5f : 9;
    V eye = {at.x, scene < 2 ? 1.6f : 0.95f, at.z};
    forest.season = kSeasons[scene < 2 ? 0 : 1];
    auto set = [&](int i) {
        if (scene < 2) { moon.clock = 3; moon.light = 2.4f; moon.hour = 0.2f + i * 0.085f * 0.045f; } else moon.clock = 4.6f + i * 0.1f * 0.05f;
        moveMoon(); moveForest(5); moveFire(5, eye); moveTorch(5, eye, yaw);
    };
    float even = 0;
    for (int i = 0; i < kFrames; i++) {
        set(i); traceAllShafts(); forest.exact = 40;
        draw(eye, yaw, 0.1f, 0);
        shrink(right[i]);
        if (i > 12) even += apart(right[i], right[i - 1]) / (kFrames - 13);
    }
    fprintf(log, "exact pictures change by %.2f each time\n", even);
    forest.exact = exact;
    const int modes[] = {0, 1, 3, 5, 7};
    float worstOld = 0;
    for (int mode : modes) {
        forest.smooth = mode;
        set(-kWarm); traceAllShafts();
        float ms = 0, wrong = 0, change = 0, most = 0;
        for (int i = -kWarm; i < kFrames; i++) {
            set(i);
            planShafts(scene < 2 ? 10 : 6);
            float now = draw(eye, yaw, 0.1f, 0);
            if (i < 12) continue;
            shrink(got[i & 1]);
            wrong += apart(got[i & 1], right[i]);
            ms += now;
            if (i == 12) continue;
            float step = apart(got[0], got[1]);
            change += step; most = fmaxf(most, step);
            if (i == 40) { snprintf(path, sizeof path, "sdmc:/ember/t%d/story%d.bmp", AUTOTEST, mode); saveBmp(path, image[0]); }
        }
        const int n = kFrames - 12;
        fprintf(log, "%s%s%s: %.1f ms, difference %.2f, change %.2f on average, %.2f at worst\n", mode & 1 ? "slides" : "still", mode & 2 ? " fades" : "", mode & 4 ? " ahead" : "",
                ms / n, wrong / n, change / (n - 1), most);
        if (!mode) worstOld = most;
        if (mode == 7) fprintf(log, "%s: the shadows move evenly\n", most < 2.5f * change / (n - 1) && most <= worstOld ? "ok" : "FAIL");
        fflush(log);
    }
    fprintf(log, "%s: every list was long enough (%d dropped)\ndone\n", forest.dropped ? "FAIL" : "ok", forest.dropped);
    fclose(log);
}

// Plays a part from start to end, as a player who follows the light. 3 and 4: part 1, 5 and 6: part 2, 7 and 8: part 3, 9 and 10: part 4, each in both directions. 11 and 12: part 5, both endings. 13: everything in one go.
void testStory() {
    mkdir("sdmc:/ember", 0777);
    const std::string folder = "sdmc:/ember/t" + std::to_string(AUTOTEST) + "/"; // several tests can run at the same time
    mkdir(folder.c_str(), 0777);
    FILE* log = fopen((folder + "log.txt").c_str(), "w");
    if (!log) return;
    constexpr int kPart = AUTOTEST >= 11 ? 5 : AUTOTEST >= 9 ? 4 : AUTOTEST >= 7 ? 3 : AUTOTEST >= 5 ? 2 : 1;
    constexpr Step kLast = kPart == 1 ? kStays : kPart == 2 ? kWinter : kPart == 3 ? kThaw : kPart == 4 ? kDawn : kMorning;
    frame.buffers[0] = image[0]; frame.buffers[1] = image[1];
    frame.settings = {2, 2, false};
    soundInit();
    int before = savedPart();
    bool saves = AUTOTEST != 3 || (savePart(1) && savedPart() == 1);
    if (AUTOTEST == 3 && before) savePart(before); else if (AUTOTEST == 3) { remove(kSavePath); rmdir(kSaveFolder); }
    fprintf(log, "%s: saving\n", saves ? "ok" : "FAIL");
    FILE* tape = fopen((folder + "story.raw").c_str(), "wb");
    static int16_t mix[1280 * 2];
    int loudest = 0, peak = 0;
    double power = 0;
    int mixed = 0;
    words.init(320, 96); action.init(320, 40); makeTitle();
    fprintf(log, "%s: letters\n", title.canvas.cover[0] || memchr(title.canvas.cover, 255, kWidth * 80) ? "ok" : "FAIL");
    Player p;
    storyBegin(p, AUTOTEST == 13 ? 0 : kPart - 1);
    if (AUTOTEST == 6) { p.x += 5; walk(p.x, p.z); } // it looks to the fire from the other side
    int ended = 0, ownShots = 0, ownSeen = 0;
    const float dt = 1 / 25.0f;
    float time = 1, walked = 0, sum = 0, worst = 0, stepBegan = 0;
    int shots = 0, pictures = 0, last = -1, waited = 0;
    float around = 0, side = 1;
    const char* text = nullptr;
    for (int i = 0; i < 25 * (AUTOTEST == 13 ? 900 : 300) && (story.step != kLast || (kPart == 5 && ended != 5)); i++, time += dt) {
        bool act = story.prompt && ++waited > (AUTOTEST == 4 ? 220 : 40); // a player needs a moment
        if (act) { fprintf(log, "  [%s]\n", story.prompt); waited = 0; }
        if (story.step == kHours) story.turn = time - stepBegan < 9 ? 0 : moon.hour < 0.3f || (time - stepBegan > 16 && moon.hour < kMoonAim - 0.02f) ? 1 : 0;
        if (AUTOTEST == 6 && story.step == kHours && time - stepBegan < 12) story.turn = -story.turn;
        if (story.step == kTurns) story.turn = time - stepBegan < 6 ? 0 : moon.hour < 0.2f || (time - stepBegan > 11 && moon.hour < kIceAim - 0.02f) ? 1 : 0;
        if (AUTOTEST == 8 && story.step == kTurns && time - stepBegan < 7) story.turn = -story.turn;
        live(dt, time, p, act && story.step != kHours && story.step != kTurns, walked);
        walked += story.moved;
        if (story.finished) ended = story.finished;
        soundMix(mix, 1280, 32000);
        for (int16_t v : mix) { loudest = abs(v) > loudest ? abs(v) : loudest; peak = abs(v) > peak ? abs(v) : peak; power += (double)v * v; }
        mixed += 2560;
        if (tape) fwrite(mix, 1, sizeof mix, tape);
        if (story.text != text) {
            text = story.text;
            if (text) {
                Canvas& c = words.canvas;
                c.clear(); textDraw(c, 160, 8, 0.62f, 0.4f, text);
                bool cut = false;
                for (int y = 0; y < c.height; y++) for (int x = 0; x < 6; x++) cut |= c.cover[y * 320 + x] || c.cover[y * 320 + 319 - x] || (y > 92 && c.cover[y * 320 + 100 + x * 20]);
                if (cut) fprintf(log, "FAIL: too long for the screen\n");
            }
            if (text) { fprintf(log, "  %5.1f s: ", time); for (const char* c = text; *c; c++) fputc(*c == '\n' ? ' ' : *c, log); fputc('\n', log); }
        }
        if (story.free && story.step != kFigure) {
            V to = storyGoal(p);
            float dx = to.x - p.x, dz = to.z - p.z;
            dx -= kTile * floorf(dx / kTile + 0.5f); dz -= kTile * floorf(dz / kTile + 0.5f);
            float away = sqrtf(dx * dx + dz * dz), stop = story.step == kWaits ? 0.3f : story.step == kLeads ? 1.5f : story.step == kReturns || (story.step >= kAsks && story.step <= kStays) || story.step == kAshes || story.step == kDawn || (story.step == kMorning && AUTOTEST >= 12) ? 2.2f : 0.5f;
            if (story.step == kDigs) stop = 1.4f;
            if (story.step == kPrintsGo) stop = 3;
            if (story.step == kBrings) stop = 2.2f;
            if (story.step == kFinds) stop = 1.6f;
            if (story.step == kStands) stop = 0.2f;
            V look = story.step >= kSeen && story.step <= kLeads ? wisp.at : story.step == kHours || story.step == kDigs ? stones.end + V{0, 0, story.step == kHours ? -1.8f : 0} : story.step == kFigure ? shade.at : to;
            if (story.step == kCarries && away < 2) look = {notes[0].on->x, 0, notes[0].on->z};
            if (story.step >= kTurns && story.step <= kMelts) look = winter.ice;
            if (story.step == kGrove && away < 2) look = {notes[0].on->x, 0, notes[0].on->z};
            if (story.step == kStones && away < 2) look = {notes[1].on->x, 0, notes[1].on->z};
            if ((story.step == kReads && story.since < 3) || story.step == kFound) look = {p.x - sinf(p.yaw), 0, p.z - cosf(p.yaw)};
            if ((story.step == kHolds || story.step == kFinds) && away < 2) look = {notes[0].on->x, 0, notes[0].on->z};
            if (story.step == kStands && away < 1) look = p.z == firePlace().z ? V{p.x, 0, p.z + 1} : V{p.x * 2 - firePlace().x, 0, p.z * 2 - firePlace().z};
            if (story.step == kWhole) look = V{p.x * 2 - firePlace().x, 0, p.z * 2 - firePlace().z};
            if (AUTOTEST == 10 && story.step == kHomeward && story.since > 5 && story.since < 9.2f) look = shade.at;
            float lx = look.x - p.x, lz = look.z - p.z;
            lx -= kTile * floorf(lx / kTile + 0.5f); lz -= kTile * floorf(lz / kTile + 0.5f);
            float turn = atan2f(-lx, -lz) - p.yaw;
            p.yaw += (turn - 6.2831853f * floorf(turn / 6.2831853f + 0.5f)) * 0.1f;
            p.pitch += ((story.step >= kSeen && story.step <= kRises ? 0.22f : story.step == kHours || story.step == kDigs || story.step == kPrintsGo || story.step == kBrings || story.step == kWhole || story.step == kMorning ? 0.4f : story.step >= kTurns && story.step <= kMelts ? 0.2f : story.step == kFigure ? 0.16f : 0.08f) - p.pitch) * 0.1f;
            if (away > stop) { 
                float step = 2.2f * dt / away, wx = dx * step, wz = dz * step, fromX = p.x, fromZ = p.z;
                if (around > 0) { around -= dt; float swap = wx; wx = -wz * side; wz = swap * side; } // past something in the way
                p.x += wx; p.z += wz; walked += 2.2f * dt;
                walk(p.x, p.z);
                float mx = p.x - fromX, mz = p.z - fromZ;
                if (around <= 0 && mx * mx + mz * mz < 0.0025f * 0.6f) { around = 0.9f; side = -side; }
            }
        }
        bool begins = story.step != last;
        if (begins) {
            if (last >= 0) { fprintf(log, "%-7s %5.1f s, %.1f ms on average, %.1f at worst, sound %.1f%%\n", kStepNames[last], time - stepBegan, pictures ? sum / pictures : 0, worst, sqrt(power / (mixed + 1)) / 327.67); if (last >= 0) fprintf(log, "        loudest %d%%\n", peak * 100 / 32767); peak = 0; }
            power = 0; mixed = 0;
            if (story.step == kTurns) { // the way of the moon over the ice
                fprintf(log, "  %d things; moon on the ice by hour:", forest.count);
                float hour = moon.hour;
                for (int h = -2; h <= 20; h++) {
                    moon.hour = h * 0.05f; moveMoon(); moveForest(time);
                    float sum = 0;
                    for (int k = 0; k < 9; k++) sum += moonReaches(winter.ice + V{-0.3f + 0.3f * (k % 3), 1.3f, -0.3f + 0.3f * (k / 3)});
                    fprintf(log, " %.0f", sum * 100 / 9);
                }
                fputc('\n', log);
                moon.hour = hour; moveMoon(); moveForest(time);
            }
            if (story.step == kYields || story.step == kMelts) {
                float sum = 0;
                for (int k = 0; k < 5; k++) sum += moonReaches(winter.ice + winter.toMoon * 0.75f + V{0, 0.15f + 0.2f * k, 0});
                bool good = story.step == kYields ? sum < 1.5f : sum > 3.5f;
                fprintf(log, "%s: %.0f%% of the moon at the ice\n", good ? "ok" : "FAIL", sum * 20);
            }
            last = story.step; stepBegan = time; sum = worst = 0; pictures = 0; waited = 0;
            fflush(log);
        }
        float in = time - stepBegan;
        static const float moments[] = {0.8f, 3, 4.6f, 7, 9, 11.5f, 12.5f, 14, 16, 18, 20, 22, 26, 29, 33, 37, 41, 44};
        bool shot = false;
        for (float m : moments) shot |= in >= m && in - dt < m;
        if (i % 500 == 0 && in > 30) fprintf(log, "  stuck? player %.1f %.1f, wisp %.1f %.1f, fire %.1f %.1f, path %.1f\n", p.x, p.z, wisp.at.x, wisp.at.z, firePlace().x, firePlace().z, riverCenter(p.x) + kPathOffset);
        if (!shot && i % 25) continue;
        moveSparks({p.x, story.eye, p.z}, {0, 0, -1}); // the trail needs more than one moment
        float ms = draw({p.x, story.eye, p.z}, p.yaw, p.pitch, 0);
        if (story.title > 0) drawTitle(image[0], story.title * story.title, time);
        if (shot && shade.there && story.step != kEnd5) { // how much of the picture the Shadow darkens
            static uint32_t with[kWidth * kHeight];
            memcpy(with, image[0], sizeof with);
            shade.there = false; moveForest(time); moveTorch(time, {p.x, story.eye, p.z}, p.yaw);
            draw({p.x, story.eye, p.z}, p.yaw, p.pitch, 0);
            shade.there = true; moveForest(time); moveTorch(time, {p.x, story.eye, p.z}, p.yaw);
            int changed = 0, x0 = 999, x1 = 0, y0 = 999, y1 = 0;
            for (int x = 0; x < kWidth; x++)
                for (int y = 0; y < kHeight; y++) {
                    uint32_t a = with[x * kHeight + y], b = image[0][x * kHeight + y];
                    if ((int)(b >> 16 & 255) - (int)(a >> 16 & 255) < 20) continue;
                    changed++;
                    x0 = x < x0 ? x : x0; x1 = x > x1 ? x : x1; int row = kHeight - 1 - y; y0 = row < y0 ? row : y0; y1 = row > y1 ? row : y1;
                }
            memcpy(image[0], with, sizeof with);
            if (((story.step == kBlocked && in > 6) || (story.step == kGlows && in > 2 && in < 5)) && in < 9) fprintf(log, "%s: the Shadow can be seen\n", changed > (story.step == kGlows ? 500 : 2000) ? "ok" : "FAIL");
            if ((story.step == kComes && in > 11) || (AUTOTEST == 10 && story.step == kHomeward && in > 8 && in < 9.2f)) fprintf(log, "%s: the Shadow can be seen\n", changed > (story.step == kHomeward ? 500 : 1500) ? "ok" : "FAIL");
            if (story.step == kWhole && in > 4) { ownShots++; ownSeen += changed > 1500; } // not over the river, where no shadow can fall
            if (story.step == kFigure && in > 2 && in < 5) fprintf(log, "%s: the Shadow can be seen\n", changed > 2000 ? "ok" : "FAIL");
            fprintf(log, "  the Shadow darkens %d points at %d..%d, %d..%d (%s, %.1f s), %.1f m away\n", changed, x0, x1, y0, y1, kStepNames[story.step], in, sqrtf(powf(shade.at.x - p.x, 2) + powf(shade.at.z - p.z, 2)));
        }
        int w = 0, n = countDots(image[0], &w);
        if (n) fprintf(log, "  dots: %d in %s at %.2f s, first at %d,%d\n", n, kStepNames[story.step], in, w / 1000, w % 1000);
        sum += ms; worst = fmaxf(worst, ms); pictures++;
        if (shot) { char path[64]; snprintf(path, sizeof path, "%sstory%02d-%s.bmp", folder.c_str(), shots++, kStepNames[story.step]); saveBmp(path, image[0]); }
    }
    if (tape) fclose(tape);
    fprintf(log, "%s: sound, loudest %d%%\n", loudest < 32767 ? "ok" : "FAIL", loudest * 100 / 32767);
    if (kPart == 4 || AUTOTEST == 13) fprintf(log, "%s: the player's own shadow in %d of %d pictures\n", ownShots > 5 && ownSeen * 4 >= ownShots * 3 ? "ok" : "FAIL", ownSeen, ownShots);
    fprintf(log, "%s: played to the end in %.0f s, %.0f m walked, %d pictures\n", story.step == kLast && ended == kPart ? "ok" : "FAIL", time, walked, shots);
    if (AUTOTEST != 3) { fprintf(log, "%s: every list was long enough (%d dropped)\ndone\n", forest.dropped ? "FAIL" : "ok", forest.dropped); fclose(log); return; }
    storyBegin(p, 0);
    story.eye = 1.6f; forest.fade = 0.75f; forest.fireflies = 0;
    moveFire(time, {p.x, 1.6f, p.z});
    for (int q = 0; q < 3; q++) {
        int views = 0, all = 0, most = 0, where = 0;
        float at = 0;
        frame.settings = {q, 2, false};
        for (float yaw = 1.65f; yaw < 2.16f; yaw += 0.02f) {
            draw({p.x, 1.6f, p.z}, yaw, -0.12f, 0);
            int w = 0, n = countDots(image[0], &w);
            views++; all += n;
            if (n > most) { most = n; at = yaw; where = w; }
        }
        fprintf(log, "dots on the title, quality %d: %d in %d views, most %d at yaw %.2f, first at %d,%d\n", q, all, views, most, at, where / 1000, where % 1000);
        draw({p.x, 1.6f, p.z}, most ? at : 1.9f, -0.12f, 0);
        char path[64]; snprintf(path, sizeof path, "%sstory9%d-dots.bmp", folder.c_str(), q); saveBmp(path, image[0]);
    }
    frame.settings = {2, 2, false};
    p.yaw = 1.2f; forest.fade = 0.7f; story.eye = 1.6f;
    moveFire(time, {p.x, 1.6f, p.z});
    draw({p.x, 1.6f, p.z}, 1.9f, -0.12f, 0);
    drawTitle(image[0], 1, 3);
    saveBmp((folder + "title.bmp").c_str(), image[0]);
    fprintf(log, "%s: every list was long enough (%d dropped)\ndone\n", forest.dropped ? "FAIL" : "ok", forest.dropped);
    fclose(log);
}
#else


void play(bool isNew) {
    consoleClear();
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    u16 bw, bh;
    memset(gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &bw, &bh), 0, 320 * 240 * 2);
    words.init(320, 96); action.init(320, 40); makeTitle();
    Label info;
    info.init(320, 20);
    bool sound = soundInit(), stick = isNew && R_SUCCEEDED(irrstInit());
    Player p;
    storyBegin(p, 0);
    float px = p.x, pz = p.z;
    int part = savedPart(), choice = -1, quality = isNew ? 2 : 0, slow = 0, quick = 0, shown = 0;
    bool onTitle = true, leaving = false, continues = false, showInfo = false;
    float time = 0, steps = 0, titleLight = 0, sumFrame = 0;
    char line[64] = "";
    touchPosition last = {0, 0};
    u64 before = svcGetSystemTick();
    while (aptMainLoop()) {
        u64 now = svcGetSystemTick();
        float dt = (float)((now - before) / CPU_TICKS_PER_MSEC) / 1000;
        before = now;
        sumFrame += dt;
        if (dt > 0.1f) dt = 0.1f;
        time += dt;
        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld();
        if (down & KEY_START) break;
        if (down & KEY_X) { if (++choice == kQualityCount) choice = -1; slow = quick = 0; }
        if (down & KEY_SELECT) { showInfo = !showInfo; info.shown = nullptr; info.canvas.clear(); info.light = 0; showLabel(info, 216, {1, 1, 1}); }
        if (choice >= 0) quality = choice;
        else if (quality == kQualityCount - 1) quality--;

        const char *text = nullptr, *prompt = nullptr;
        if (onTitle) { // the camera turns slowly at the cold fire
            forest.fade = 0.75f * titleLight;
            titleLight = leaving ? fmaxf(0, titleLight - dt * 0.7f) : fminf(1, titleLight + dt * 0.4f);
            p = {px, pz, 1.9f + 0.25f * sinf(time * 0.07f), -0.12f};
            forest.fireflies = 0;
            soundMusic = -1;
            moveForest(time);
            moveFire(time, {p.x, 1.6f, p.z});
            soundUpdate(p.x, p.z, p.yaw, 0, dt);
            if (!leaving) {
                prompt = part ? "A  Return to the fire\nY  Begin again" : "A  Begin";
                if (!sound) text = "No sound: /3ds/dspfirm.cdc is missing";
                if (titleLight > 0.5f && (down & (KEY_A | KEY_Y))) { leaving = true; continues = part && (down & KEY_A); }
            } else if (titleLight <= 0) {
                onTitle = false;
                storyBegin(p, continues ? part : 0);
                steps = 0;
            }
        } else {
            if (story.free) {
                circlePosition pad, c = {0, 0};
                hidCircleRead(&pad);
                if (stick) { irrstScanInput(); irrstCstickRead(&c); }
                float turn = 0, tilt = 0;
                if (abs(c.dx) > 15) turn += c.dx / 100.0f;
                if (abs(c.dy) > 15) tilt += c.dy / 100.0f;
                if (held & KEY_DRIGHT) turn += 1;
                if (held & KEY_DLEFT) turn -= 1;
                if (held & KEY_DUP) tilt += 1;
                if (held & KEY_DDOWN) tilt -= 1;
                p.yaw -= turn * dt * 1.8f;
                p.pitch -= tilt * dt * 1.2f;
                touchPosition touch;
                hidTouchRead(&touch);
                if ((held & KEY_TOUCH) && !(down & KEY_TOUCH)) {
                    p.yaw -= (touch.px - last.px) * 0.008f;
                    p.pitch += (touch.py - last.py) * 0.006f;
                }
                last = touch;
                p.yaw = fmodf(p.yaw, 6.2831853f);
                p.pitch = fminf(fmaxf(p.pitch, -1.1f), 0.9f);
                float walkX = abs(pad.dx) > 20 ? pad.dx / 150.0f : 0, walkZ = abs(pad.dy) > 20 ? pad.dy / 150.0f : 0;
                float speed = 2.4f * dt, sy = sinf(p.yaw), cy = cosf(p.yaw);
                p.x += (walkX * cy - walkZ * sy) * speed;
                p.z += (-walkX * sy - walkZ * cy) * speed;
                steps += sqrtf(walkX * walkX + walkZ * walkZ) * speed;
                walk(p.x, p.z);
            }
            story.turn = (held & KEY_R ? 1 : 0) - (held & KEY_L ? 1 : 0);
            live(dt, time, p, down & KEY_A, steps);
            steps += story.moved;
            text = story.text;
            prompt = story.prompt;
            if (story.finished > part) savePart(part = story.finished);
            story.finished = 0;
        }
        if (words.update(text, dt, 8, 0.62f)) showLabel(words, 72, {0.95f, 0.88f, 0.76f});
        if (action.update(prompt, dt, 2, 0.5f)) showLabel(action, 172, {0.95f, 0.55f, 0.22f});

        V head = {p.x, (onTitle ? 1.6f : story.eye) + 0.025f * sinf(steps * 5), p.z};
#ifdef DEPTH
        float depth = DEPTH;
#else
        float depth = osGet3DSliderState();
#endif
        frame.settings = {quality, quality > 0 ? 2 : 1, false};
        frame.buffers[0] = screen.views[screen.drawing][0];
        frame.buffers[1] = screen.views[screen.drawing][1];
        float ms = draw(head, p.yaw, p.pitch, depth);
        if (onTitle) for (int e = 0; e < (depth > 0.01f ? 2 : 1); e++) drawTitle(frame.buffers[e], titleLight * titleLight, time);
        if (!onTitle && story.title > 0) for (int e = 0; e < (depth > 0.01f ? 2 : 1); e++) drawTitle(frame.buffers[e], story.title * story.title, time);
        screen.show(depth > 0.01f);
        if (choice < 0) { // keep between about 14 and 40 frames per second
            slow = ms > 72 ? slow + 1 : 0;
            quick = ms < 22 ? quick + 1 : 0;
            if (slow >= 4 && quality > 0) { quality--; slow = 0; }
            if (quick >= 30 && quality < kQualityCount - 2) { quality++; quick = 0; }
        }
        if (++shown == 20) {
            if (showInfo) {
                snprintf(line, sizeof line, "%s%s   %.1f FPS   %.0f ms", kQualityNames[quality], choice < 0 ? " (auto)" : "", shown / sumFrame, ms);
                info.canvas.clear();
                textDraw(info.canvas, 160, 1, 0.42f, 0, line);
                info.light = 1;
                showLabel(info, 216, {0.4f, 0.4f, 0.45f});
            }
            shown = 0; sumFrame = 0;
        }
    }
    soundExit();
    if (stick) irrstExit();
}
#endif

} // namespace

int main() {
    bool isNew = engineInit();
    (void)isNew;
    growForest();
    u64 begun = svcGetSystemTick();
    paintSkins();
    paintMs = (float)((svcGetSystemTick() - begun) / CPU_TICKS_PER_MSEC);
    moveMoon();
    moveForest(0);
    traceAllShafts();
#ifdef AUTOTEST
    textInit();
    if (AUTOTEST >= 14) testMoving(AUTOTEST - 14); else if (AUTOTEST >= 3) testStory(); else autotest();
#else
    textInit();
    if (screen.init()) play(isNew);
#endif
    engineExit();
    return 0;
}
