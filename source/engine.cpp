#include "engine.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

Frame frame;
Screen screen;
int workerCount = 1, systemShare;
const char* const kQualityNames[kQualityCount] = {"Fastest", "Fast", "Balanced", "Sharp", "Every pixel"};

namespace {

constexpr int kMaxWorkers = 4;
Borders borders[2];

Worker workers[kMaxWorkers];
Thread threads[kMaxWorkers];
LightEvent startEvents[kMaxWorkers];
LightSemaphore finished;
int workerCores[kMaxWorkers] = {0};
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

// Takes as much of the system core as the console allows, and returns the share in percent.
int borrowSystemCore() {
    for (int percent = 80; percent >= 20; percent -= 10)
        if (R_SUCCEEDED(APT_SetAppCpuTimeLimit(percent))) return percent;
    return 0;
}

} // namespace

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

void countRays(uint32_t& rays, uint32_t& pixels) {
    rays = pixels = 0;
    for (int i = 0; i < workerCount; i++) { rays += workers[i].rays; pixels += workers[i].pixels; }
}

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

bool engineInit() {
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
    return isNew;
}

void engineExit() {
    quitting = true;
    __dmb();
    for (int i = 1; i < workerCount; i++) {
        LightEvent_Signal(&startEvents[i]);
        threadJoin(threads[i], U64_MAX);
        threadFree(threads[i]);
    }
    gfxExit();
}
