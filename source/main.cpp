// Real-time ray tracing demo: threads, input, screens.
#include <3ds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "tracer.h"

namespace {

#ifndef FIRST_SCENE
#define FIRST_SCENE 0
#endif

constexpr int kMaxWorkers = 4;

struct Frame {
    Scene scene;
    Camera cameras[2];
    Settings settings;
    uint32_t* buffers[2];
    int chunks;
} frame;
Borders borders[2];

Worker workers[kMaxWorkers];
Thread threads[kMaxWorkers];
LightEvent startEvents[kMaxWorkers];
LightSemaphore finished;
int workerCores[kMaxWorkers] = {0};
int workerCount = 1;
int nextChunk;
volatile bool quitting;

void work(int index) {
    // The system core only lends us part of its time: it must not hold the last pieces of a frame.
    int limit = workerCores[index] == 1 ? frame.chunks - 4 : frame.chunks;
    for (;;) {
        if (__atomic_load_n(&nextChunk, __ATOMIC_RELAXED) >= limit) break;
        int c = __atomic_fetch_add(&nextChunk, 1, __ATOMIC_RELAXED);
        if (c >= frame.chunks) break;
        int eye = c / kChunksPerEye;
        renderChunk(workers[index], borders[eye], frame.scene, frame.cameras[eye], frame.settings,
                    c % kChunksPerEye, frame.buffers[eye]);
    }
}

// Flush-to-zero and default-NaN: the fast mode of the floating-point unit.
void fastFloat() {
    uint32_t v;
    asm volatile("vmrs %0, fpscr" : "=r"(v));
    asm volatile("vmsr fpscr, %0" : : "r"(v | 3u << 24));
}

void threadMain(void* arg) {
    int index = (int)(intptr_t)arg;
    fastFloat();
    for (;;) {
        LightEvent_Wait(&startEvents[index]);
        if (quitting) return;
        work(index);
        LightSemaphore_Release(&finished, 1);
    }
}

void addWorker(int core) {
    int i = workerCount;
    LightEvent_Init(&startEvents[i], RESET_ONESHOT);
    workerCores[i] = core;
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    threads[i] = threadCreate(threadMain, (void*)(intptr_t)i, 32 * 1024, priority - 1, core, false);
    if (threads[i]) workerCount++;
}

float renderFrame() { // returns milliseconds
    u64 begin = svcGetSystemTick();
    for (int i = 0; i < workerCount; i++) workers[i].rays = workers[i].pixels = 0;
    for (int e = 0; e * kChunksPerEye < frame.chunks; e++) clearBorders(borders[e], frame.settings);
    nextChunk = 0;
    __dmb();
    for (int i = 1; i < workerCount; i++) LightEvent_Signal(&startEvents[i]);
    work(0);
    for (int i = 1; i < workerCount; i++) LightSemaphore_Acquire(&finished, 1);
    return (float)((svcGetSystemTick() - begin) / CPU_TICKS_PER_MSEC);
}

void setView(float yaw, float pitch, float distance, float depth) {
    bool stereo = depth > 0.01f;
    frame.chunks = stereo ? 2 * kChunksPerEye : kChunksPerEye;
    frame.cameras[0] = makeCamera(yaw, pitch, distance, stereo ? -1 : 0, depth);
    frame.cameras[1] = makeCamera(yaw, pitch, distance, 1, depth);
}

void countRays(uint32_t& rays, uint32_t& pixels) {
    rays = pixels = 0;
    for (int i = 0; i < workerCount; i++) { rays += workers[i].rays; pixels += workers[i].pixels; }
}

// Takes as much of the system core as the console allows, and returns the share in percent.
int borrowSystemCore() {
    for (int percent = 80; percent >= 20; percent -= 10)
        if (R_SUCCEEDED(APT_SetAppCpuTimeLimit(percent))) return percent;
    return 0;
}

int systemShare;

const char* const kQualityNames[kQualityCount] = {"Fastest", "Fast", "Balanced", "Sharp", "Every pixel"};

#ifdef AUTOTEST
uint32_t image[2][kWidth * kHeight], reference[kWidth * kHeight];

void saveBmp(const char* path, const uint32_t* fb) {
    static u8 out[54 + kWidth * kHeight * 3];
    u32 header[13] = {sizeof out, 0, 54, 40, kWidth, kHeight, 1 | 24 << 16, 0, 0, 0, 0, 0, 0};
    out[0] = 'B'; out[1] = 'M';
    memcpy(out + 2, header, 52);
    u8* p = out + 54;
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) {
            u32 c = fb[x * kHeight + y];
            *p++ = c >> 8; *p++ = c >> 16; *p++ = c >> 24;
        }
    if (FILE* f = fopen(path, "wb")) { fwrite(out, 1, sizeof out, f); fclose(f); }
}

void autotest() {
    char path[64];
    mkdir("sdmc:/raytracer", 0777);
    FILE* log = fopen("sdmc:/raytracer/log.txt", "w");
    if (!log) return;
    fprintf(log, "cores used: %d, system core at %d%%\n", workerCount, systemShare);
    frame.buffers[0] = image[0]; frame.buffers[1] = image[1];
    for (int scene = 0; scene < kSceneCount; scene++) {
        buildScene(frame.scene, scene, 2.0f, 0, 0);
        for (int q = kQualityCount - 1; q >= 0; q--) {
            frame.settings = {q, 2, false};
            setView(0.5f, 0.28f, 6.5f, 0);
            float ms = renderFrame();
            uint32_t rays, pixels;
            countRays(rays, pixels);
            if (q == kQualityCount - 1) memcpy(reference, image[0], sizeof reference);
            u64 error = 0; int bad = 0;
            for (int i = 0; i < kWidth * kHeight; i++) {
                int worst = 0;
                for (int b = 8; b < 32; b += 8) {
                    int e = abs((int)(image[0][i] >> b & 255) - (int)(reference[i] >> b & 255));
                    error += e; if (e > worst) worst = e;
                }
                if (worst > 32) bad++;
            }
            fprintf(log, "scene %d %-12s %7.1f ms  rays %7lu  traced %5.1f%%  mean error %.2f  visibly wrong %.2f%%\n",
                    scene, kQualityNames[q], ms, rays, pixels * 100.0f / (kWidth * kHeight),
                    error / (3.0f * kWidth * kHeight), bad * 100.0f / (kWidth * kHeight));
            snprintf(path, sizeof path, "sdmc:/raytracer/scene%d-q%d.bmp", scene, q);
            saveBmp(path, image[0]);
        }
        frame.settings = {0, 1, false};
        fprintf(log, "scene %d Fastest, 1 reflection %.1f ms\n", scene, renderFrame());
        frame.settings = {3, 2, false};
        setView(0.5f, 0.28f, 6.5f, 1);
        fprintf(log, "scene %d stereo Sharp %.1f ms\n", scene, renderFrame());
        for (int e = 0; e < 2; e++) {
            snprintf(path, sizeof path, "sdmc:/raytracer/scene%d-%s.bmp", scene, e ? "right" : "left");
            saveBmp(path, image[e]);
        }
    }
    frame.settings = {3, 2, true};
    setView(0.5f, 0.28f, 6.5f, 0);
    renderFrame();
    saveBmp("sdmc:/raytracer/rays.bmp", image[0]);
    fprintf(log, "done\n");
    fclose(log);
}
#else

// Three pictures: one on screen, one waiting for the screen, one being drawn. Drawing never has
// to wait for the screen unless it runs faster than 60 frames per second.
struct Screen {
    uint32_t* views[3][2];
    int drawing = 0;
    unsigned registers = 0;

    bool init() {
        for (auto& picture : views)
            for (auto& view : picture)
                if (!(view = (uint32_t*)linearAlloc(kWidth * kHeight * 4))) return false;
        return true;
    }
    void show(bool stereo) {
        uint32_t** v = views[drawing];
        for (int i = 0; i < (stereo ? 2 : 1); i++) GSPGPU_FlushDataCache(v[i], kWidth * kHeight * 4);
        while (gspIsPresentPending(GSP_SCREEN_TOP)) gspWaitForVBlank0();
        // Same mode bits as gfxScreenSwapBuffers: RGBA8, then 3D or normal 2D.
        gspPresentBuffer(GSP_SCREEN_TOP, registers, v[0], stereo ? v[1] : v[0], kHeight * 4,
                         GSP_RGBA8_OES | 0x100 | (stereo ? 0x20 : 0x40));
        registers ^= 1;
        drawing = (drawing + 1) % 3;
    }
} screen;

// Turns the camera with the console, as if the scene stayed still behind the screen.
// Sensor axes, for a console lying flat: left, up out of the touch screen, and away from the player.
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
        // libctru names the second value z and the third y.
        V rate = V{(float)g.x, (float)g.z, (float)g.y} * (1 / unitsPerDegree) - drift;
        float speed = dot(rate, rate);
        if (speed < 2 * 2) drift = drift + rate * fminf(dt, 1.0f);
        if (speed < 0.5f * 0.5f) return;
        // Gravity tells which way is up, so this works at any holding angle.
        V up = {(float)a.x, (float)a.y, (float)a.z};
        float size = dot(up, up);
        if (size < 100 * 100) up = {0, 1, 0};
        else up = up * ((up.y + up.z < 0 ? -1 : 1) / sqrtf(size));
        constexpr float gain = 1.5f * 3.14159f / 180;
        yaw += dot(rate, up) * gain * dt;
        pitch += rate.x * gain * dt;
    }
} gyro;

void demo(bool isNew) {
    int scene = FIRST_SCENE, choice = -1 /* automatic */, quality = isNew ? 2 : 0, bounces = isNew ? 2 : 1;
    int slow = 0, quick = 0, shown = 0;
    if (FIRST_SCENE) gyro.set(true); // test builds
    bool showRays = false, paused = false, wasStereo = false;
    float time = 0, yaw = 0.5f, pitch = 0.28f, distance = 6.5f, heroX = 0, heroZ = 0, sumMs = 0, sumFrame = 0;
    touchPosition last = {0, 0};
    u64 before = svcGetSystemTick();
    printf("\x1b[2J");
    printf("\x1b[1;1H\x1b[36mRAY TRACER 3D\x1b[0m  %s 3DS, %d cores (%d%%)", isNew ? "New" : "Old", workerCount, systemShare);
    printf("\x1b[15;1HCircle Pad    turn the camera");
    printf("\x1b[16;1HUp / Down     move closer / away");
    printf("\x1b[17;1HTouch + drag  move the big sphere");
    printf("\x1b[18;1H3D slider     depth (off = faster)");
    printf("\x1b[20;1HA  next scene      B  pause");
    printf("\x1b[21;1HX  quality         Y  show the rays");
    printf("\x1b[23;1HSELECT        gyro on / off");
    printf("\x1b[22;1HL / R  fewer / more reflections");
    printf("\x1b[28;1HSTART  exit");
    while (aptMainLoop()) {
        u64 now = svcGetSystemTick();
        float dt = (float)((now - before) / CPU_TICKS_PER_MSEC) / 1000;
        before = now;
        sumFrame += dt * 1000;
        if (dt > 0.2f) dt = 0.2f;

        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld();
        if (down & KEY_START) break;
        if (down & KEY_A) { scene = (scene + 1) % kSceneCount; heroX = heroZ = 0; }
        if (down & KEY_SELECT) gyro.set(!gyro.on);
        if (down & KEY_B) paused = !paused;
        if (down & KEY_X) { if (++choice == kQualityCount) choice = -1; slow = quick = 0; }
        if (down & KEY_Y) showRays = !showRays;
        if ((down & KEY_L) && bounces > 0) bounces--;
        if ((down & KEY_R) && bounces < 3) bounces++;
        if (choice >= 0) quality = choice;
        else if (quality == kQualityCount - 1) quality--;

        circlePosition pad;
        hidCircleRead(&pad);
        if (abs(pad.dx) > 20) yaw -= pad.dx / 150.0f * dt * 2;
        if (abs(pad.dy) > 20) pitch += pad.dy / 150.0f * dt * 1.2f;
        if (gyro.on) gyro.turn(yaw, pitch, dt);
        if (held & KEY_DUP) distance -= dt * 4;
        if (held & KEY_DDOWN) distance += dt * 4;
        yaw = fmodf(yaw, 6.2831853f);
        distance = fminf(fmaxf(distance, 4.0f), 14.0f);
        pitch = fminf(fmaxf(pitch, frame.scene.ground == Ground::None ? -1.3f : -0.05f), 1.3f);
        touchPosition touch;
        hidTouchRead(&touch);
        if ((held & KEY_TOUCH) && !(down & KEY_TOUCH)) {
            float mx = (touch.px - last.px) * 0.02f, mz = (touch.py - last.py) * 0.02f;
            heroX = fminf(fmaxf(heroX + mx * cosf(yaw) + mz * sinf(yaw), -4.0f), 4.0f);
            heroZ = fminf(fmaxf(heroZ - mx * sinf(yaw) + mz * cosf(yaw), -4.0f), 4.0f);
        }
        last = touch;
        if (!paused) time += dt;

#ifdef DEPTH
        float depth = DEPTH;
#else
        float depth = osGet3DSliderState();
#endif
        bool stereo = depth > 0.01f;
        if (stereo != wasStereo) { wasStereo = stereo; slow = quick = 0; }
        setView(yaw, pitch, distance, depth);
        buildScene(frame.scene, scene, time, heroX, heroZ);
        frame.settings = {quality, bounces, showRays};
        frame.buffers[0] = screen.views[screen.drawing][0];
        frame.buffers[1] = screen.views[screen.drawing][1];
        float ms = renderFrame();
        screen.show(stereo);

        if (choice < 0) { // keep between about 20 and 40 frames per second
            slow = ms > 48 ? slow + 1 : 0;
            quick = ms < 20 ? quick + 1 : 0;
            if (slow >= 4 && quality > 0) { quality--; slow = 0; }
            if (quick >= 30 && quality < kQualityCount - 2) { quality++; quick = 0; }
        }
        sumMs += ms;
        if (++shown == 15) {
            uint32_t rays, pixels;
            countRays(rays, pixels);
            printf("\x1b[3;1HScene        %s\x1b[K", frame.scene.name);
            printf("\x1b[4;1HQuality      %s%s\x1b[K", kQualityNames[quality], choice < 0 ? " (auto)" : "");
            printf("\x1b[5;1HReflections  %d\x1b[K", bounces);
            printf("\x1b[6;1H3D depth     %d%%\x1b[K", (int)(depth * 100));
            printf("\x1b[7;1HGyro         %s\x1b[K", gyro.on ? "on" : "off");
            printf("\x1b[8;1H\x1b[33mSpeed        %.1f FPS\x1b[0m\x1b[K", 1000 * shown / sumFrame);
            printf("\x1b[9;1HTracing      %.1f ms per frame\x1b[K", sumMs / shown);
            printf("\x1b[10;1HRays         %.2f million per second\x1b[K", rays / ms / 1000);
            printf("\x1b[11;1HTraced       %.0f%% of pixels\x1b[K",
                   pixels * 100.0f / (kWidth * kHeight * (stereo ? 2 : 1)));
            shown = 0; sumMs = sumFrame = 0;
        }
    }
    gyro.set(false);
}
#endif

} // namespace

int main() {
    gfxInit(GSP_RGBA8_OES, GSP_RGB565_OES, false);
    consoleInit(GFX_BOTTOM, nullptr);
    osSetSpeedupEnable(true);
    fastFloat();
    bool isNew = false;
    APT_CheckNew3DS(&isNew);
    LightSemaphore_Init(&finished, 0, kMaxWorkers);
    if (isNew) { addWorker(2); addWorker(3); } // refused where the console does not allow it
    systemShare = borrowSystemCore();
    if (systemShare) addWorker(1);
#ifdef AUTOTEST
    autotest();
#else
    if (screen.init()) demo(isNew);
#endif
    quitting = true;
    __dmb();
    for (int i = 1; i < workerCount; i++) {
        LightEvent_Signal(&startEvents[i]);
        threadJoin(threads[i], U64_MAX);
        threadFree(threads[i]);
    }
    gfxExit();
    return 0;
}
