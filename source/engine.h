// What every program using the ray tracer needs: threads, the frame being drawn and the screen.
#pragma once
#include <3ds.h>
#include "tracer.h"

struct Frame {
    Scene scene;
    Camera cameras[2];
    Settings settings;
    uint32_t* buffers[2];
    int chunks; // kChunksPerEye for each view to draw
};
extern Frame frame;
extern int workerCount, systemShare; // threads in use, percent of the system core we may take
extern const char* const kQualityNames[kQualityCount];

bool engineInit(); // screens, processor speed and threads; true on New 3DS
void engineExit();
float renderFrame(); // draws "frame"; returns milliseconds
void countRays(uint32_t& rays, uint32_t& pixels);
void saveBmp(const char* path, const uint32_t* fb);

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
};
extern Screen screen;
