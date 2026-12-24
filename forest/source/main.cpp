// An endless ray-traced forest: input, screens and automatic walk. See forest.h for the rest.
#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "engine.h"
#include "forest.h"
#include "sound.h"

extern "C" { u32 __stacksize__ = 64 * 1024; } // the main thread traces too

#ifdef AUTOTEST
extern int skip; // see render.cpp
#endif

namespace {

constexpr float kEyeHeight = 1.6f;

void setViews(V head, float yaw, float pitch, float depth) {
    bool stereo = depth > 0.01f;
    frame.chunks = stereo ? 2 * kChunksPerEye : kChunksPerEye;
    for (int e = 0; e < (stereo ? 2 : 1); e++)
        frame.cameras[e] = lookFrom(head, yaw, pitch, stereo ? e * 2 - 1 : 0, depth);
}

float drawForest() { // returns milliseconds
    u64 begin = svcGetSystemTick();
    int views = frame.chunks / kChunksPerEye;
    moveSparks(frame.cameras[0].eye, frame.cameras[0].forward);
    for (int e = 0; e < views; e++) prepareView(e, frame.cameras[e]);
    renderFrame();
    if (!frame.settings.showRays)
        for (int e = 0; e < views; e++) drawSparks(e, frame.cameras[e], frame.buffers[e]);
    return (float)((svcGetSystemTick() - begin) / CPU_TICKS_PER_MSEC);
}

// Follows the path: looks at where it will be in a few meters, a little to each side in turn.
void stroll(float& x, float& z, float& yaw, float& pitch, float time, float dt) {
    x += dt * 1.1f * 0.95f;
    float want = riverCenter(x) + kPathOffset, dz = want - z;
    dz -= kTile * floorf(dz / kTile + 0.5f);
    z += dz * fminf(1, dt * 2);
    float ahead = riverCenter(x + 5) + kPathOffset - want;
    float look = -1.5708f - atan2f(ahead, 5) + 0.42f * sinf(time * 0.17f) + 0.22f;
    float turn = look - yaw;
    turn -= 6.2831853f * floorf(turn / 6.2831853f + 0.5f);
    yaw += turn * fminf(1, dt * 1.2f);
    pitch += (-0.05f + 0.06f * sinf(time * 0.23f) - pitch) * fminf(1, dt);
}

#ifdef AUTOTEST
uint32_t image[2][kWidth * kHeight], reference[kWidth * kHeight];

void testPictures(FILE* log) {
    char path[64];
    const struct { const char* name; float x, side, yaw, pitch, clock; int season; } shots[] = {
        {"dawn", 4, kPathOffset, -1.45f, -0.05f, 0, 0},     {"river", 12, 2.6f, -1.3f, 0.02f, 0.25f, 0},
        {"noon", 30, kPathOffset, -1.2f, -0.03f, 1, 1},     {"sunset", 44, kPathOffset, -1.35f, -0.04f, 1.95f, 0},
        {"night", 14, 3.4f, -1.5f, 0, 3, 1},               {"winter", 52, kPathOffset, -1.1f, -0.03f, 0.75f, 2},
        {"up", 34, 8, -1.8f, -0.75f, 0.8f, 0},              {"ball", 17.2f, 0.6f, -1.45f, 0.08f, 0.5f, 0},
    };
    for (const auto& shot : shots) {
        forest.season = kSeasons[shot.season];
        setLight(shot.clock);
        moveForest(20);
        u64 begin = svcGetSystemTick();
        traceAllShafts();
        float shaftMs = (float)((svcGetSystemTick() - begin) / CPU_TICKS_PER_MSEC);
        float x = shot.x, z = riverCenter(x) + shot.side;
        walk(x, z);
        V head = {x, kEyeHeight, z};
        fprintf(log, "%-7s sunbeams %.0f ms;", shot.name, shaftMs);
        for (int q = kQualityCount - 1; q >= 0; q--) {
            frame.settings = {q, q > 0 ? 2 : 1, false};
            setViews(head, shot.yaw, shot.pitch, 0);
            float ms = drawForest();
            uint32_t rays, pixels;
            countRays(rays, pixels);
            if (q == kQualityCount - 1) memcpy(reference, image[0], sizeof reference);
            u64 error = 0;
            for (int i = 0; i < kWidth * kHeight; i++)
                for (int b = 8; b < 32; b += 8) error += abs((int)(image[0][i] >> b & 255) - (int)(reference[i] >> b & 255));
            fprintf(log, " %s %.0f ms, %lu%% traced, %luk rays, error %.1f;", kQualityNames[q], ms,
                    pixels * 100 / (kWidth * kHeight), rays / 1000, error / (3.0f * kWidth * kHeight));
            snprintf(path, sizeof path, "sdmc:/ray-forest/%s-q%d.bmp", shot.name, q);
            saveBmp(path, image[0]);
        }
        frame.settings = {2, 2, false};
        setViews(head, shot.yaw, shot.pitch, 1);
        fprintf(log, " 3D Balanced %.0f ms\n", drawForest());
        for (int e = 0; e < 2; e++) {
            snprintf(path, sizeof path, "sdmc:/ray-forest/%s-%s.bmp", shot.name, e ? "right" : "left");
            saveBmp(path, image[e]);
        }
        fflush(log);
    }

}

void testWalk(FILE* log) {
    frame.settings = {2, 2, false};
    setViews({4, kEyeHeight, riverCenter(4) + kPathOffset}, -1.45f, -0.05f, 1);
    setLight(0.2f); moveForest(20); traceAllShafts();
    float full = drawForest();
    skip = 2; float unshaded = drawForest();
    skip = 1; float empty = drawForest();
    skip = 0;
    fprintf(log, "3D Balanced takes %.0f ms, %.0f without shadows, %.0f without any ray\n", full, unshaded, empty);
    // The forest repeats: the same place one square further must give the same picture.
    float x = 1, z = riverCenter(x) + kPathOffset;
    frame.settings = {2, 2, false};
    setViews({x, kEyeHeight, z}, 1.2f, 0, 0);
    drawForest();
    memcpy(reference, image[0], sizeof reference);
    setViews({x + kTile, kEyeHeight, z}, 1.2f, 0, 0);
    drawForest();
    int seam = 0;
    for (int i = 0; i < kWidth * kHeight; i++)
        for (int b = 8; b < 32; b += 8) seam += abs((int)(image[0][i] >> b & 255) - (int)(reference[i] >> b & 255)) > 24;
    fprintf(log, "%s: crossing the edge of the square does not show (%d)\n", seam < 1500 ? "ok" : "FAIL", seam);
    // A long walk through every light.
    // The fingerprints show whether a change altered any pixel.
    float yaw = -1.5f, pitch = 0, sums[kQualityCount] = {};
    uint32_t print = 2166136261u;
    z = riverCenter(x) + kPathOffset;
    for (int i = 0; i < 150; i++) {
        stroll(x, z, yaw, pitch, i * 0.8f, 0.8f);
        walk(x, z);
        setLight(i * 4 / 150.0f);
        moveForest(i * 0.8f);
        planShafts(4);
        int quality = 1 + i % 3;
        frame.settings = {quality, 2, false};
        setViews({x, kEyeHeight, z}, yaw, pitch, 0);
        sums[quality] += drawForest() / 50;
        for (int p = 0; p < kWidth * kHeight; p++) print = (print ^ image[0][p]) * 16777619u;
        if (i % 15 == 14) fprintf(log, "%s%08lx%s", i < 15 ? "fingerprints " : "", print, i == 149 ? "\n" : " ");
    }
    fprintf(log, "walk: Fast %.2f ms, Balanced %.2f, Sharp %.2f on average\n", sums[1], sums[2], sums[3]);
}

struct Wav { // 16 bits
    FILE* file;
    uint32_t bytes = 0;
    Wav(const char* path, int channels, int rate) : file(fopen(path, "wb")) {
        uint32_t head[11] = {0x46464952, 0, 0x45564157, 0x20746D66, 16, 1u | channels << 16, (uint32_t)rate,
                             (uint32_t)rate * channels * 2, channels * 2u | 16 << 16, 0x61746164, 0};
        if (file) fwrite(head, 1, sizeof head, file);
    }
    void add(const int16_t* data, int count) { if (file) bytes += fwrite(data, 1, count * 2, file); }
    ~Wav() {
        if (!file) return;
        uint32_t all = bytes + 36;
        fseek(file, 4, SEEK_SET); fwrite(&all, 4, 1, file);
        fseek(file, 40, SEEK_SET); fwrite(&bytes, 4, 1, file);
        fclose(file);
    }
};

// Saves each sound, and what a walk through the seasons sounds like.
void testSound(FILE* log) {
    u64 begin = svcGetSystemTick();
    bool made = soundInit();
    fprintf(log, "%s: sounds made in %.0f ms\n", made ? "ok" : "FAIL", (float)((svcGetSystemTick() - begin) / CPU_TICKS_PER_MSEC));
    char path[64];
    const int16_t* data;
    float rate;
    const char* name;
    for (int i = 0; int count = soundSample(i, data, rate, name); i++) {
        snprintf(path, sizeof path, "sdmc:/ray-forest/sound-%s.wav", name);
        Wav(path, 1, (int)rate).add(data, count);
        double power = 0;
        for (int n = 0; n < count; n++) power += (double)data[n] * data[n];
        float average = (float)sqrt(power / count) * 100 / 32767;
        fprintf(log, "%s: %s %.1f s, average %.1f%%\n", average > 1 ? "ok" : "FAIL", name, count / rate, average);
    }
    const struct { const char* name; int season; float from, to; int seconds; } parts[] = {
        {"autumn dawn", 0, 0, 0.3f, 20}, {"summer noon", 1, 0.9f, 1.2f, 20}, {"summer dusk and night", 1, 2.2f, 3.2f, 25}, {"winter noon", 2, 0.9f, 1.1f, 15}};
    constexpr int kFps = 25, kOut = 32000, kFrames = kOut / kFps;
    static int16_t mix[kFrames * 2];
    Wav walkWav("sdmc:/ray-forest/sound-walk.wav", 2, kOut);
    float x = 4, z = riverCenter(x) + kPathOffset, yaw = -1.45f, pitch = 0, time = 0, steps = 0, dt = 1.0f / kFps, work = 0, longest = 0;
    int frames = 0;
    for (const auto& part : parts) {
        forest.season = kSeasons[part.season];
        int loudest = 0, clipped = 0;
        double power = 0;
        for (int i = 0; i < part.seconds * kFps; i++) {
            setLight(part.from + (part.to - part.from) * i / (part.seconds * kFps));
            moveForest(time += dt);
            if (i % 250 > 100) { stroll(x, z, yaw, pitch, time, dt); walk(x, z); steps += dt * 1.1f; }
            begin = svcGetSystemTick();
            soundUpdate(x, z, yaw, steps, dt);
            float ms = (float)((svcGetSystemTick() - begin) / CPU_TICKS_PER_MSEC);
            work += ms; longest = fmaxf(longest, ms); frames++;
            soundMix(mix, kFrames, kOut);
            for (int16_t v : mix) { loudest = abs(v) > loudest ? abs(v) : loudest; clipped += abs(v) >= 32767; power += (double)v * v; }
            walkWav.add(mix, kFrames * 2);
        }
        fprintf(log, "%s: %s, loudest %d%%, average %.1f%%, %d clipped\n", clipped ? "FAIL" : "ok", part.name, loudest * 100 / 32767,
                sqrt(power / (part.seconds * (double)kOut * 2)) * 100 / 32767, clipped);
    }
    for (int piece = 0; soundPiece(piece); piece++) {
        snprintf(path, sizeof path, "sdmc:/ray-forest/sound-music-%d.wav", piece + 1);
        Wav wav(path, 2, kOut);
        int loudest = 0, blocks = 0;
        for (int after = 0; after < 5 * kFps; blocks++) {
            if (!soundPlaying()) after++;
            soundMix(mix, kFrames, kOut);
            for (int16_t v : mix) loudest = abs(v) > loudest ? abs(v) : loudest;
            wav.add(mix, kFrames * 2);
        }
        fprintf(log, "%s: music %d, %d s, loudest %d%%\n", loudest < 32767 ? "ok" : "FAIL", piece + 1, blocks / kFps, loudest * 100 / 32767);
    }
    fprintf(log, "sound takes %.3f ms per frame, %.3f at worst\n", work / frames, longest);
    soundExit();
}

// AUTOTEST=1 makes pictures and compares the qualities, 2 walks around, 3 saves the sounds. They can run together.
void autotest() {
    mkdir("sdmc:/ray-forest", 0777);
    FILE* log = fopen(AUTOTEST == 2 ? "sdmc:/ray-forest/walk.txt" : AUTOTEST == 3 ? "sdmc:/ray-forest/sound.txt" : "sdmc:/ray-forest/log.txt", "w");
    if (!log) return;
    fprintf(log, "cores used: %d, system core at %d%%, %d things\n", workerCount, systemShare, forest.count);
    frame.buffers[0] = image[0]; frame.buffers[1] = image[1];
    if (AUTOTEST == 2) testWalk(log); else if (AUTOTEST == 3) testSound(log); else testPictures(log);
    fprintf(log, "%s: every list was long enough (%d dropped)\n", forest.dropped ? "FAIL" : "ok", forest.dropped);
    fprintf(log, "done\n");
    fclose(log);
}
#else

// Turns the head with the console. Same method as in the ray tracing demo.
struct Gyro {
    bool on = false;
    float unitsPerDegree = 14.375f;
    V drift = {0, 0, 0}; // what the sensor reports when nothing moves

    void set(bool enable) {
        if (enable == on) return;
        on = enable;
        if (on) {
            HIDUSER_EnableAccelerometer();
            HIDUSER_EnableGyroscope();
            float units;
            if (R_SUCCEEDED(HIDUSER_GetGyroscopeRawToDpsCoefficient(&units)) && units > 1) unitsPerDegree = units;
        } else {
            HIDUSER_DisableGyroscope();
            HIDUSER_DisableAccelerometer();
        }
    }
    void turn(float& yaw, float& pitch, float dt) {
        angularRate g;
        accelVector a;
        hidGyroRead(&g);
        hidAccelRead(&a);
        V rate = V{(float)g.x, (float)g.z, (float)g.y} * (1 / unitsPerDegree) - drift;
        float speed = dot(rate, rate);
        if (speed < 2 * 2) drift = drift + rate * fminf(dt, 1.0f);
        if (speed < 0.5f * 0.5f) return;
        V up = {(float)a.x, (float)a.y, (float)a.z}; // gravity
        float size = dot(up, up);
        if (size < 100 * 100) up = {0, 1, 0};
        else up = up * ((up.y + up.z < 0 ? -1 : 1) / sqrtf(size));
        constexpr float gain = 1.5f * 3.14159f / 180;
        yaw += dot(rate, up) * gain * dt;
        pitch += rate.x * gain * dt;
    }
} gyro;

const char* timeName(float clock) {
    static const char* const names[8] = {"Dawn", "Morning", "Noon", "Afternoon", "Sunset", "Dusk", "Night", "Late night"};
    return names[(int)(clock * 2 + 0.5f) & 7];
}

// The volumes, on the touch screen. They are kept on the SD card.
struct SoundPage {
    static constexpr int kFirstRow = 4, kRows = 5, kButtonRow = 24; // text rows are 8 points high, from 1
    bool open = false, touching = false;
    int grabbed = -1;

    static const char* path() { return "sdmc:/3ds/ray-forest.txt"; }
    void load() {
        FILE* file = fopen(path(), "r");
        if (!file) return;
        for (int& level : soundLevels) {
            int value;
            if (fscanf(file, "%d", &value) != 1) break;
            if (value >= 0 && value <= 10) level = value;
        }
        fclose(file);
    }
    void save() {
        mkdir("sdmc:/3ds", 0777);
        FILE* file = fopen(path(), "w");
        if (!file) return;
        for (int level : soundLevels) fprintf(file, "%d\n", level);
        fclose(file);
    }
    static void button(const char* text) {
        for (int i = 0; i < 3; i++) printf("\x1b[%d;8H\x1b[7m%-26s\x1b[0m", kButtonRow + i, i == 1 ? text : "");
    }
    void drawLevel(int group) {
        static const char* const names[kSoundGroupCount] = {"Wind and steps", "River", "Birds and night animals", "Music"};
        int row = kFirstRow + group * kRows, level = soundLevels[group];
        if (level) printf("\x1b[%d;3H%s  %d\x1b[K", row, names[group], level);
        else printf("\x1b[%d;3H%s  off\x1b[K", row, names[group]);
        for (int line = 1; line <= 2; line++) {
            printf("\x1b[%d;3H", row + line);
            for (int i = 0; i < 10; i++) printf(i < level ? "\x1b[42m  \x1b[0m " : "-- ");
        }
    }
    void draw() {
        printf("\x1b[2J\x1b[1;1H\x1b[32mSOUND\x1b[0m  slide to change, 7 is normal");
        for (int i = 0; i < kSoundGroupCount; i++) drawLevel(i);
        button("          BACK");
    }
    // True while the touch belongs to this page and not to looking around. "changed": opened or closed.
    bool update(u32 down, u32 held, const touchPosition& touch, bool& changed) {
        changed = false;
        if (!(held & KEY_TOUCH)) { touching = false; grabbed = -1; return false; }
        int row = touch.py / 8 + 1;
        if (down & KEY_TOUCH) {
            bool onButton = row >= kButtonRow && row < kButtonRow + 3 && touch.px >= 56 && touch.px < 264;
            touching = open || onButton;
            if (onButton) {
                open = !open;
                changed = true;
                if (!open) save();
            } else if (open && row >= kFirstRow && row < kFirstRow + kRows * kSoundGroupCount) {
                grabbed = (row - kFirstRow) / kRows;
            }
        }
        if (grabbed >= 0) {
            int level = touch.px < 16 ? 0 : (touch.px - 16) / 24 + 1;
            if (level > 10) level = 10;
            if (level != soundLevels[grabbed]) { soundLevels[grabbed] = level; drawLevel(grabbed); }
        }
        return touching;
    }
};

void explore(bool isNew) {
    int season = 0, choice = -1 /* automatic */, quality = isNew ? 2 : 0, slow = 0, quick = 0, shown = 0;
    bool showRays = false, strolling = true, wasStereo = false;
    float x = 4, z = riverCenter(x) + kPathOffset, yaw = -1.45f, pitch = -0.05f;
    float time = 0, clock = 0, litClock = 0, steps = 0, sumMs = 0, sumFrame = 0;
    touchPosition last = {0, 0};
    SoundPage page;
    page.load();
    bool sound = soundInit();
    bool stick = isNew && R_SUCCEEDED(irrstInit());
    auto drawMenu = [&] {
        printf("\x1b[2J");
        printf("\x1b[1;1H\x1b[32mRAY FOREST\x1b[0m  %s 3DS, %d cores (%d%%)", isNew ? "New" : "Old", workerCount, systemShare);
        printf("\x1b[14;1HCircle Pad       walk");
        printf("\x1b[15;1HTouch, D-Pad%s  look around", isNew ? ", C" : "   ");
        printf("\x1b[16;1HL / R            time back / forward");
        printf("\x1b[17;1HA                next season");
        printf("\x1b[18;1HB                automatic walk on / off");
        printf("\x1b[19;1HX                quality");
        printf("\x1b[20;1HY                show the rays");
        printf("\x1b[21;1HSELECT           gyro on / off");
        if (isNew) printf("\x1b[23;1HZL / ZR          paler / stronger colors");
        printf("\x1b[22;1H3D slider        depth (off = faster)");
        if (sound) SoundPage::button("      SOUND SETTINGS");
        else printf("\x1b[25;1HNo sound: /3ds/dspfirm.cdc is missing");
        printf("\x1b[28;1HSTART            exit");
    };
    drawMenu();
    setLight(clock);
    moveForest(time);
    traceAllShafts();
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
        if (down & KEY_A) season = (season + 1) % kSeasonCount;
        if (down & KEY_ZR) forest.saturation = fminf(forest.saturation + 0.15f, 2.2f);
        if (down & KEY_ZL) forest.saturation = fmaxf(forest.saturation - 0.15f, 1.0f);
        if (down & KEY_B) strolling = !strolling;
        if (down & KEY_X) { if (++choice == kQualityCount) choice = -1; slow = quick = 0; }
        if (down & KEY_Y) showRays = !showRays;
        if (down & KEY_SELECT) gyro.set(!gyro.on);
        if (choice >= 0) quality = choice;
        else if (quality == kQualityCount - 1) quality--;

        circlePosition pad, c = {0, 0};
        hidCircleRead(&pad);
        if (stick) { irrstScanInput(); irrstCstickRead(&c); }
        float turn = 0, tilt = 0, walkX = 0, walkZ = 0;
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
        bool changed = false, onPage = sound && page.update(down, held, touch, changed);
        if (changed) { if (page.open) page.draw(); else drawMenu(); }
        if (!onPage && (held & KEY_TOUCH) && !(down & KEY_TOUCH)) {
            yaw -= (touch.px - last.px) * 0.008f;
            pitch += (touch.py - last.py) * 0.006f;
        }
        last = touch;
        if (gyro.on) gyro.turn(yaw, pitch, dt);
        if (abs(pad.dx) > 20) walkX = pad.dx / 150.0f;
        if (abs(pad.dy) > 20) walkZ = pad.dy / 150.0f;
        if (walkX || walkZ || turn || tilt || (!onPage && (held & KEY_TOUCH))) strolling = false;

        time += dt;
        if (held & KEY_R) clock += dt * 0.35f;
        else if (held & KEY_L) clock -= dt * 0.35f;
        else clock += dt * 0.008f;
        clock -= 4 * floorf(clock / 4);
        if (strolling) {
            stroll(x, z, yaw, pitch, time, dt);
            steps += dt * 1.1f;
        } else {
            float speed = 2.6f * dt, sy = sinf(yaw), cy = cosf(yaw);
            x += (walkX * cy - walkZ * sy) * speed;
            z += (-walkX * sy - walkZ * cy) * speed;
            steps += sqrtf(walkX * walkX + walkZ * walkZ) * speed;
        }
        walk(x, z);
        soundUpdate(x, z, yaw, steps, dt);
        yaw = fmodf(yaw, 6.2831853f);
        pitch = fminf(fmaxf(pitch, -1.1f), 0.9f);

        forest.season = kSeasons[season];
        // By itself the sun moves too slowly to be updated in every frame.
        float moved = fabsf(clock - litClock);
        if (moved > 0.004f || (moved > 0 && (held & (KEY_L | KEY_R)))) setLight(litClock = clock);
        moveForest(time);
        planShafts((held & (KEY_L | KEY_R)) ? 10 : 4);

#ifdef DEPTH
        float depth = DEPTH;
#else
        float depth = osGet3DSliderState();
#endif
        bool stereo = depth > 0.01f;
        if (stereo != wasStereo) { wasStereo = stereo; slow = quick = 0; }
        setViews({x, kEyeHeight + 0.025f * sinf(steps * 5), z}, yaw, pitch, depth);
        frame.settings = {quality, quality > 0 ? 2 : 1, showRays};
        frame.buffers[0] = screen.views[screen.drawing][0];
        frame.buffers[1] = screen.views[screen.drawing][1];
        float ms = drawForest();
        screen.show(stereo);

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
            if (!page.open) {
                printf("\x1b[3;1HSeason       %s\x1b[K", forest.season.name);
                printf("\x1b[4;1HTime         %s\x1b[K", timeName(clock));
                printf("\x1b[5;1HQuality      %s%s\x1b[K", kQualityNames[quality], choice < 0 ? " (auto)" : "");
                printf("\x1b[6;1HWalk         %s%s\x1b[K", strolling ? "automatic" : "free", gyro.on ? ", gyro" : "");
                printf("\x1b[7;1HColors       %d%%\x1b[K", (int)(forest.saturation * 100 + 0.5f));
                printf("\x1b[8;1H\x1b[33mSpeed        %.1f FPS\x1b[0m\x1b[K", 1000 * shown / sumFrame);
                printf("\x1b[9;1HTracing      %.1f ms per frame\x1b[K", sumMs / shown);
                printf("\x1b[10;1HRays         %.2f million per second\x1b[K", rays / ms / 1000);
                printf("\x1b[11;1HTraced       %.0f%% of pixels\x1b[K",
                       pixels * 100.0f / (kWidth * kHeight * (stereo ? 2 : 1)));
            }
            shown = 0; sumMs = sumFrame = 0;
        }
    }
    if (page.open) page.save();
    soundExit();
    gyro.set(false);
    if (stick) irrstExit();
}
#endif

} // namespace

int main() {
    bool isNew = engineInit();
    (void)isNew;
    growForest();
#ifdef AUTOTEST
    autotest();
#else
    if (screen.init()) explore(isNew);
#endif
    engineExit();
    return 0;
}
