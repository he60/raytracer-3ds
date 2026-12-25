// Ember, first step: a campfire in the night forest, to look at and to measure. See STORY.md for the plan.
#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "engine.h"
#include "fire.h"
#include "sound.h"

extern "C" { u32 __stacksize__ = 64 * 1024; } // the main thread traces too

#ifdef AUTOTEST
extern uint32_t splitAt;
extern int skip;
#endif

namespace {

constexpr float kEyeHeight = 1.6f, kNight = 3;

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

// Darker than in Ray Forest, so that the fire counts.
void darkNight() {
    setLight(kNight);
    Light& l = forest.light;
    l.ambient = l.ambient * 0.5f; l.sunColor = l.sunColor * 0.7f; l.beam = l.beam * 0.6f;
    l.skyLow = l.skyLow * 0.5f; l.skyHigh = l.skyHigh * 0.6f;
    forest.saturation = 1.15f;
}

float toward(float x, float z, V to) { return atan2f(-(to.x - x), -(to.z - z)); } // yaw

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
        float quick = throughToFire(p), full = throughThings(p, all, count);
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
#else

void play(bool isNew) {
    V f = firePlace();
    float x = f.x - 9, z = riverCenter(f.x - 9) + kPathOffset, yaw = toward(x, z, f), pitch = 0;
    float time = 0, steps = 0, sumMs = 0, sumFrame = 0, level = 1;
    int choice = -1, quality = isNew ? 2 : 0, slow = 0, quick = 0, shown = 0;
    bool burning = true, showRays = false;
    touchPosition last = {0, 0};
    bool sound = soundInit();
    bool stick = isNew && R_SUCCEEDED(irrstInit());
    printf("\x1b[2J\x1b[1;1H\x1b[31mEMBER\x1b[0m  campfire test, %d cores (%d%%)", workerCount, systemShare);
    printf("\x1b[14;1HCircle Pad       walk");
    printf("\x1b[15;1HTouch, D-Pad%s  look around", isNew ? ", C" : "   ");
    printf("\x1b[16;1HA                fire on / off");
    printf("\x1b[17;1HB                its shadows on / off");
    printf("\x1b[18;1HX                quality");
    printf("\x1b[19;1HY                show the rays");
    printf("\x1b[20;1HL / R            season");
    printf("\x1b[21;1H3D slider        depth (off = faster)");
    if (!sound) printf("\x1b[25;1HNo sound: /3ds/dspfirm.cdc is missing");
    printf("\x1b[28;1HSTART            exit");
    int season = 0;
    u64 before = svcGetSystemTick();
    while (aptMainLoop()) {
        u64 now = svcGetSystemTick();
        float dt = (float)((now - before) / CPU_TICKS_PER_MSEC) / 1000;
        before = now;
        sumFrame += dt * 1000;
        if (dt > 0.2f) dt = 0.2f;
        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld();
        if (down & KEY_START) break;
        if (down & KEY_A) burning = !burning;
        if (down & KEY_B) fire.shadows = !fire.shadows;
        if (down & KEY_X) { if (++choice == kQualityCount) choice = -1; slow = quick = 0; }
        if (down & KEY_Y) showRays = !showRays;
        if (down & KEY_R) season = (season + 1) % kSeasonCount;
        if (down & KEY_L) season = (season + kSeasonCount - 1) % kSeasonCount;
        forest.season = kSeasons[season];
        if (choice >= 0) quality = choice;
        else if (quality == kQualityCount - 1) quality--;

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
        yaw -= turn * dt * 1.8f;
        pitch -= tilt * dt * 1.2f;
        touchPosition touch;
        hidTouchRead(&touch);
        if ((held & KEY_TOUCH) && !(down & KEY_TOUCH)) {
            yaw -= (touch.px - last.px) * 0.008f;
            pitch += (touch.py - last.py) * 0.006f;
        }
        last = touch;
        yaw = fmodf(yaw, 6.2831853f);
        pitch = fminf(fmaxf(pitch, -1.1f), 0.9f);
        float walkX = abs(pad.dx) > 20 ? pad.dx / 150.0f : 0, walkZ = abs(pad.dy) > 20 ? pad.dy / 150.0f : 0;
        float speed = 2.4f * dt, sy = sinf(yaw), cy = cosf(yaw);
        x += (walkX * cy - walkZ * sy) * speed;
        z += (-walkX * sy - walkZ * cy) * speed;
        steps += sqrtf(walkX * walkX + walkZ * walkZ) * speed;
        walk(x, z);

        time += dt;
        level += ((burning ? 1 : 0) - level) * fminf(1, dt * 1.5f); // catches and dies slowly
        fire.level = level < 0.01f ? 0 : level;
        V head = {x, kEyeHeight + 0.025f * sinf(steps * 5), z};
        moveForest(time);
        moveFire(time, head);
        soundUpdate(x, z, yaw, steps, dt);
#ifdef DEPTH
        float depth = DEPTH;
#else
        float depth = osGet3DSliderState();
#endif
        frame.settings = {quality, quality > 0 ? 2 : 1, showRays};
        frame.buffers[0] = screen.views[screen.drawing][0];
        frame.buffers[1] = screen.views[screen.drawing][1];
        float ms = draw(head, yaw, pitch, depth);
        screen.show(depth > 0.01f);
        if (choice < 0) { // keep between about 14 and 40 frames per second
            slow = ms > 72 ? slow + 1 : 0;
            quick = ms < 22 ? quick + 1 : 0;
            if (slow >= 4 && quality > 0) { quality--; slow = 0; }
            if (quick >= 30 && quality < kQualityCount - 2) { quality++; quick = 0; }
        }
        sumMs += ms;
        if (++shown == 15) {
            uint32_t rays, pixels;
            countRays(rays, pixels);
            printf("\x1b[3;1HQuality      %s%s\x1b[K", kQualityNames[quality], choice < 0 ? " (auto)" : "");
            printf("\x1b[4;1H\x1b[33mSpeed        %.1f FPS\x1b[0m\x1b[K", 1000 * shown / sumFrame);
            printf("\x1b[5;1HTracing      %.1f ms per frame\x1b[K", sumMs / shown);
            printf("\x1b[6;1HRays         %.0f thousand per frame\x1b[K", rays / 1000.0f);
            printf("\x1b[7;1HFire         %s\x1b[K", !burning ? "out" : fire.shadows ? "burning" : "burning, no shadows");
            printf("\x1b[8;1HSeason       %s\x1b[K", forest.season.name);
            shown = 0; sumMs = sumFrame = 0;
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
    darkNight();
    moveForest(0);
    traceAllShafts(); // the moon does not move yet
#ifdef AUTOTEST
    autotest();
#else
    if (screen.init()) play(isNew);
#endif
    engineExit();
    return 0;
}
