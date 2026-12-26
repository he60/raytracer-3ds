#include "sound.h"
#include <3ds.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "forest.h"
#include "shading.h"
#ifdef EMBER
#include "fire.h"
#include "stones.h"
#endif

namespace {

constexpr int kRate = 22050, kLongest = 12 * kRate;
constexpr float kTurn = 6.2831853f;

enum Sound {
    kWind, kLeaves, kRiver, kCrickets, kTit, kWarbler, kBlackbird, kChiffchaff, kCuckoo, kWoodpecker, kOwl,
    kGrassStep, kLeafStep, kSnowStep, kWaterStep, kPiano, kPiano2, kPiano3, kPiano4, kFlute, kString,
#ifdef EMBER
    kFire, kRing, kLaugh, kRise, kCatch, kBreath, kMeet, kMelt, kHiss,
#endif
    kSoundCount
};
const char* const kNames[kSoundCount] = {
    "wind", "leaves", "river", "crickets", "tit", "warbler", "blackbird", "chiffchaff", "cuckoo", "woodpecker", "owl",
    "step-grass", "step-leaves", "step-snow", "step-water", "piano-1", "piano-2", "piano-3", "piano-4", "flute", "strings",
#ifdef EMBER
    "fire", "wisp-rings", "wisp-laughs", "wisp-rises", "fire-catches", "shadow", "stones", "ice", "branch-out",
#endif
};

const int kPianoNotes[4] = {40, 54, 66, 78}; // the piano is made at four heights

struct Recording { s16* data; int count; } samples[kSoundCount];

uint32_t seed = 90210;
float random01() {
    seed = seed * 1664525 + 1013904223;
    return (seed >> 8) * (1.0f / 16777216);
}
float hiss() { return random01() * 2 - 1; }
float between(float a, float b) { return a + (b - a) * random01(); }

// Sine of a full turn for each unit, close enough for the ear and much faster than sinf. For 0..1.
float wave(float turns) {
    float x = turns < 0.5f ? 1 - 4 * turns : 4 * turns - 3; // 1 .. -1 .. 1
    x = turns < 0.5f ? 1 - x * x : x * x - 1;
    return x * (0.775f + 0.225f * fabsf(x));
}

// ---- Making the sounds. "Tape" is a piece of sound; what goes past its end continues at its start,
// so that long ones can be repeated without a gap.
struct Tape {
    float* data;
    int count;
    float& at(int i) { return data[i % count]; }

    // A whistle that slides from one pitch to another.
    void note(float start, float seconds, float from, float to, float volume, float wobbles = 0, float wobble = 0) {
        int first = (int)(start * kRate), n = (int)(seconds * kRate);
        float phase = 0;
        for (int i = 0; i < n; i++) {
            float u = (float)i / n, e = 4 * u * (1 - u);
            phase += (from + (to - from) * u + (wobble ? wobble * sinf(kTurn * wobbles * i / kRate) : 0)) / kRate;
            phase -= (int)phase;
            float s = wave(phase);
            at(first + i) += volume * e * (2 - e) * (s + 0.2f * s * s * s);
        }
    }
    // Something hit or popped: rings for a moment. Bubbles rise in pitch.
    void ring(float start, float seconds, float pitch, float rise, float volume) {
        int first = (int)(start * kRate), n = (int)(seconds * 5 * kRate);
        float phase = 0, level = volume, fade = expf(-1 / (seconds * kRate)), slide = pitch * rise / n;
        for (int i = 0; i < n; i++, level *= fade) {
            phase += (pitch + slide * i) * (1.0f / kRate);
            phase -= (int)phase;
            at(first + i) += level * wave(phase) * (i < 20 ? i / 20.0f : 1);
        }
    }
    // A short rush of noise around a pitch. The filter needs f * f + 2 * f * width < 4, where f is "tune".
    void crunch(float start, float seconds, float pitch, float width, float volume) {
        int first = (int)(start * kRate), n = (int)(seconds * 5 * kRate);
        float low = 0, band = 0, tune = 2 * sinf(kTurn / 2 * pitch / kRate), level = volume, fade = expf(-1 / (seconds * kRate));
        for (int i = 0; i < n; i++, level *= fade) {
            low += tune * band;
            band += tune * (hiss() - low - width * band);
            at(first + i) += level * band * (i < 30 ? i / 30.0f : 1);
        }
    }
    // A string of a piano, after the hammer. Each point follows from the two before it.
    void string(float pitch, float seconds, float volume) {
        int n = (int)(seconds * 6 * kRate);
        if (n > count) n = count;
        float fade = expf(-1 / (seconds * kRate)), turn = kTurn * pitch / kRate;
        float a = 2 * cosf(turn) * fade, b = fade * fade, before = 0, now = volume * sinf(turn);
        for (int i = 0; i < n; i++) {
            data[i] += before;
            float next = a * now - b * before;
            before = now; now = next;
        }
    }
    // The sound of a large room: many echoes that lose their high tones.
    void room(float strength) {
        static const int delays[] = {907, 1021, 1153, 1303}, spreads[] = {223, 89};
        static float lines[4][1303], thin[2][223];
        memset(lines, 0, sizeof lines); memset(thin, 0, sizeof thin);
        int at[4] = {}, place[2] = {};
        float soft[4] = {};
        for (int i = 0; i < count; i++) {
            float wet = 0;
            for (int k = 0; k < 4; k++) {
                float& cell = lines[k][at[k]];
                wet += cell;
                soft[k] += (cell - soft[k]) * 0.55f;
                cell = data[i] + soft[k] * 0.84f;
                if (++at[k] == delays[k]) at[k] = 0;
            }
            for (int k = 0; k < 2; k++) {
                float& cell = thin[k][place[k]];
                float out = cell - 0.6f * wet;
                cell = wet + 0.6f * out;
                wet = out;
                if (++place[k] == spreads[k]) place[k] = 0;
            }
            data[i] += wet * strength * 0.35f;
        }
    }
    // The trees send a little of each call back.
    void echo(float seconds, float strength) {
        int d = (int)(seconds * kRate);
        float soft = 0;
        for (int i = d; i < count; i++) {
            soft += (data[i - d] - soft) * 0.4f;
            data[i] += soft * strength;
        }
    }
};

float work[kLongest + kRate];

// Noise around a pitch that moves with the wind. Same limit as for Tape::crunch. swell(u): 0..1 over the whole tape, for pitch and volume.
template <typename Swell> void rush(Tape& t, float lowPitch, float highPitch, float width, float volume, Swell swell) {
    int fade = kRate; // the last second is blended into the first one
    float low = 0, band = 0, level = 0, tune = 0;
    static float extra[kRate];
    for (int i = 0; i < t.count + fade; i++) {
        if (i % 64 == 0) {
            float s = swell((float)(i % t.count) / t.count);
            tune = 2 * sinf(kTurn / 2 * (lowPitch + (highPitch - lowPitch) * s) / kRate);
            level = volume * (0.25f + 0.75f * s);
        }
        low += tune * band;
        band += tune * (hiss() - low - width * band);
        if (i < fade) extra[i] = band * level;
        else if (i < t.count) t.data[i] += band * level;
        else {
            float u = (float)(i - t.count) / fade;
            t.data[i - t.count] += band * level * sqrtf(1 - u) + extra[i - t.count] * sqrtf(u);
        }
    }
}

float waves(float u, int a, int b, int c) { // slow and uneven, the same at both ends
    return clamp01(0.5f + 0.25f * sinf(kTurn * a * u) + 0.2f * sinf(kTurn * b * u + 1) + 0.15f * sinf(kTurn * c * u + 4));
}

float lengthOf(int sound) {
    static const float seconds[kSoundCount] = {12, 8, 10, 5, 1.7f, 2.4f, 2.8f, 2.4f, 1.6f, 1.3f, 4.2f, 0.5f, 0.5f, 0.5f, 0.8f, 5, 5, 4.5f, 4, 2, 4,
#ifdef EMBER
        11, 3, 2.6f, 5, 5, 5, 6, 9, 3,
#endif
    };
    return seconds[sound];
}

void perform(int sound, Tape& t) {
    switch (sound) {
    case kWind:
        rush(t, 180, 620, 0.35f, 1, [](float u) { return waves(u, 1, 3, 5); });
        rush(t, 500, 1500, 0.8f, 0.25f, [](float u) { return waves(u, 2, 3, 7); });
        break;
    case kLeaves:
        rush(t, 3000, 4200, 0.8f, 1, [](float u) { float w = waves(u, 1, 2, 5); return w * w; });
        for (int i = 0; i < 260; i++) t.crunch(between(0, 8), between(0.002f, 0.006f), between(2500, 5000), 0.6f, between(0.2f, 0.9f));
        break;
    case kRiver:
        rush(t, 500, 750, 1.1f, 0.35f, [](float u) { return waves(u, 2, 5, 7); });
        for (int i = 0; i < 900; i++) {
            float high = random01();
            t.ring(between(0, 10), between(0.006f, 0.02f), 380 + 1500 * high * high, between(0.1f, 0.7f), between(0.05f, 0.35f));
        }
        break;
    case kCrickets: {
        static const struct { int chirps; float pitch, volume; } singers[] = {{8, 4300, 1}, {7, 4720, 0.5f}, {5, 3900, 0.35f}};
        for (const auto& s : singers)
            for (int i = 0; i < s.chirps; i++)
                for (int k = 0; k < 4; k++) t.note((i + s.volume * 0.7f) * 5.0f / s.chirps + k * 0.024f, 0.017f, s.pitch, s.pitch * 0.99f, s.volume * (0.6f + 0.13f * k));
        break;
    }
    case kTit: // two notes in turn
        for (int i = 0; i < 4; i++) {
            t.note(i * 0.32f, 0.11f, 4700, 4500, 0.8f);
            t.note(i * 0.32f + 0.15f, 0.13f, 3500, 3350, 1);
        }
        break;
    case kWarbler: // falls down a scale
        for (int i = 0; i < 16; i++) {
            float down = i / 15.0f, pitch = 4900 - 2300 * down;
            t.note(i * 0.115f + 0.03f * down, 0.085f + 0.03f * down, pitch * 1.12f, pitch * 0.92f, 0.5f + 0.5f * down);
        }
        break;
    case kBlackbird: { // slow and flute-like, with a thin end
        static const float tune[][4] = {{0, 0.24f, 1900, 2150}, {0.28f, 0.2f, 2450, 2300}, {0.52f, 0.34f, 1750, 2050}, {0.92f, 0.15f, 2700, 2500}, {1.1f, 0.4f, 2050, 1800}};
        for (const auto& n : tune) t.note(n[0], n[1], n[2], n[3], 1, 11, 45);
        for (int i = 0; i < 6; i++) t.note(1.6f + i * 0.055f, 0.045f, between(4200, 5800), between(4200, 5800), 0.22f);
        break;
    }
    case kChiffchaff:
        for (int i = 0; i < 7; i++) t.note(i * 0.27f, 0.09f, i * 5 % 3 ? 5000 : 5900, i * 5 % 3 ? 3700 : 4300, 0.9f);
        break;
    case kCuckoo:
        t.note(0, 0.2f, 690, 665, 1);
        t.note(0.38f, 0.32f, 550, 530, 0.9f);
        break;
    case kWoodpecker:
        for (int i = 0; i < 15; i++) {
            float at = i * 0.048f - i * i * 0.0004f, level = 1 - 0.045f * i;
            t.ring(at, 0.008f, 950, 0, level);
            t.crunch(at, 0.003f, 1900, 0.7f, level * 0.8f);
        }
        break;
    case kOwl:
        t.note(0, 0.75f, 740, 700, 1);
        t.note(1.75f, 0.13f, 690, 720, 0.45f);
        t.note(2.1f, 1.2f, 800, 720, 1, 13, 38);
        break;
    case kGrassStep:
        t.crunch(0, 0.022f, 420, 0.9f, 1);
        t.crunch(0.02f, 0.03f, 2300, 1.2f, 0.35f);
        t.crunch(0.11f, 0.025f, 1500, 1.1f, 0.35f);
        break;
    case kLeafStep:
        t.crunch(0, 0.02f, 420, 0.9f, 0.7f);
        for (int i = 0; i < 26; i++) { float u = random01(); t.crunch(u * 0.24f, between(0.002f, 0.007f), between(1800, 4800), 0.6f, (1 - u) * between(0.3f, 1)); }
        break;
    case kSnowStep: // pressed together: a dull part and many small breaks
        t.crunch(0, 0.05f, 520, 0.7f, 0.8f);
        for (int i = 0; i < 60; i++) { float u = i / 60.0f; t.crunch(u * 0.22f, 0.003f, between(1100, 2600), 0.5f, sinf(3.14f * u) * between(0.2f, 0.9f)); }
        break;
    case kWaterStep:
        t.crunch(0, 0.045f, 900, 1, 1);
        t.crunch(0.05f, 0.07f, 2400, 1.3f, 0.4f);
        for (int i = 0; i < 22; i++) t.ring(between(0.03f, 0.45f), between(0.006f, 0.018f), between(500, 1700), 0.6f, between(0.1f, 0.4f));
        break;
    case kPiano: case kPiano2: case kPiano3: case kPiano4: {
        int note = kPianoNotes[sound - kPiano];
        float pitch = 440 * exp2f((note - 69) / 12.0f), ringing = 1.5f * exp2f((60 - note) / 26.0f);
        float stiff = 0.0003f * exp2f((note - 60) / 14.0f);
        for (int n = 1; n < 16; n++) {
            float high = pitch * n * sqrtf(1 + stiff * n * n);
            if (high > 7000) break;
            // A felt hammer hits at one eighth of the string: soft, and without the eighth part.
            float loud = fabsf(sinf(kTurn / 16 * n)) * expf(-0.24f * n - high * 0.00042f) * 3, lasts = ringing / (1 + 0.3f * (n - 1));
            t.string(high * 0.9996f, lasts * 0.4f, loud * 0.65f); // two strings: one gives its force away
            t.string(high * 1.0005f, lasts * 1.3f, loud * 0.35f); // quickly, the other sings on
        }
        int push = (int)(kRate * 0.006f * exp2f((60 - note) / 40.0f)); // the soft felt needs a moment to push
        for (int i = 0; i < push; i++) { float u = (float)i / push; t.data[i] *= u * u * (3 - 2 * u); }
        t.crunch(0, 0.007f, 260, 0.8f, 0.25f);
        t.room(0.3f);
        break;
    }
    case kFlute: // D5, repeated for as long as the note lasts
        for (int n = 1; n <= 5; n++) {
            static const float parts[] = {1, 0.32f, 0.14f, 0.035f, 0.015f};
            float phase = 0;
            for (int i = 0; i < t.count; i++) {
                phase += 587.0f * n / kRate;
                phase -= (int)phase;
                t.data[i] += parts[n - 1] * wave(phase);
            }
        }
        rush(t, 1100, 1300, 0.7f, 0.035f, [](float) { return 1.0f; });
        break;
#ifdef EMBER
    // Small bells of glass. Their upper tones are not in tune with the lower ones, which is a bit strange to hear.
    case kRing: case kLaugh: case kRise: {
        static const float rings[] = {0, 79, 0.28f, 86}, laughs[] = {0, 91, 0.09f, 88, 0.18f, 93, 0.3f, 86, 0.42f, 95};
        static const float rises[] = {0, 67, 0.35f, 71, 0.7f, 74, 1.05f, 78, 1.4f, 81, 1.75f, 83, 2.1f, 86, 2.4f, 90, 2.6f, 93, 2.7f, 98};
        const float* list = sound == kRing ? rings : sound == kLaugh ? laughs : rises;
        int count = sound == kRing ? 2 : sound == kLaugh ? 5 : 10;
        for (int i = 0; i < count; i++) {
            float pitch = 440 * exp2f((list[i * 2 + 1] - 69) / 12), loud = 0.6f + 0.4f * i / count, last = sound == kLaugh ? 0.12f : 0.32f;
            t.ring(list[i * 2], last, pitch, 0, loud);
            t.ring(list[i * 2], last * 0.5f, pitch * 2.76f, 0, loud * 0.35f);
            t.ring(list[i * 2], last * 0.25f, fminf(pitch * 5.4f, 9000), 0, loud * 0.12f);
            t.ring(list[i * 2] + 0.004f, last * 1.2f, pitch * 1.004f, 0, loud * 0.4f);
        }
        t.room(0.5f);
        return;
    }
    case kCatch: // air is pulled in, then the wood catches
        rush(t, 120, 520, 0.8f, 1.6f, [](float u) { float a = u * 5; return a < 0.45f ? a * a * 5 : expf(-(a - 0.45f) * 1.1f); });
        rush(t, 600, 1800, 1, 0.35f, [](float u) { float a = u * 5; return a < 0.45f ? a * a * 5 : expf(-(a - 0.45f) * 2); });
        for (int i = 0; i < 70; i++) { float at = 0.4f + 4 * random01() * random01(); t.crunch(at, between(0.002f, 0.008f), between(700, 4000), 0.6f, between(0.6f, 2.6f)); }
        return;
    case kBreath: // air drawn in the wrong way around, and a low tone that sinks
        rush(t, 180, 700, 0.5f, 1.1f, [](float u) { float a = u * 5; return a < 1.8f ? a * a / 3.3f : expf(-(a - 1.8f) * 4); });
        t.note(1.2f, 3.2f, 92, 69, 0.5f, 4.5f, 1.5f);
        t.note(1.25f, 3.2f, 97.5f, 72, 0.4f, 3.7f, 1.5f);
        t.room(0.6f);
        return;
    case kMeet: { // three deep bells, then all together
        static const float bells[] = {0, 45, 0.55f, 52, 1.1f, 57, 1.9f, 45, 1.9f, 52, 1.9f, 57, 1.9f, 64};
        for (int i = 0; i < 7; i++) {
            float pitch = 440 * exp2f((bells[i * 2 + 1] - 69) / 12);
            t.ring(bells[i * 2], 0.5f, pitch, 0, 0.6f);
            t.ring(bells[i * 2], 0.3f, pitch * 2.01f, 0, 0.3f);
            t.ring(bells[i * 2], 0.15f, pitch * 2.76f, 0, 0.2f);
        }
        t.room(0.6f);
        return;
    }
    case kMelt: // the ice sings and cracks, then it drips
        for (int i = 0; i < 9; i++) {
            float at = i * 0.45f + between(0, 0.3f), pitch = between(900, 2600);
            t.crunch(at, between(0.004f, 0.02f), between(1500, 5000), 0.3f, between(0.8f, 2));
            t.ring(at, between(0.05f, 0.16f), pitch, between(-0.3f, -0.05f), 0.35f);
            t.ring(at + 0.003f, 0.08f, pitch * 1.51f, -0.1f, 0.2f);
        }
        for (int i = 0; i < 46; i++) { float u = i / 46.0f; t.ring(1.5f + 6.8f * u + between(0, 0.12f), between(0.008f, 0.022f), between(700, 1900), between(0.3f, 0.8f), 0.7f * (1 - 0.6f * u)); }
        t.room(0.5f);
        return;
    case kHiss: // a burning branch in the snow
        rush(t, 2200, 3600, 0.9f, 1, [](float u) { float a = u * 3; return a < 0.06f ? a / 0.06f : expf(-(a - 0.06f) * 2.6f); });
        for (int i = 0; i < 26; i++) t.crunch(0.05f + 1.6f * random01() * random01(), between(0.002f, 0.007f), between(900, 3500), 0.6f, between(0.5f, 1.8f));
        return;
    case kFire: // a soft roar, small cracks, and now and then a big one
        rush(t, 90, 210, 0.9f, 0.5f, [](float u) { return waves(u, 3, 7, 11); });
        rush(t, 500, 900, 1.2f, 0.10f, [](float u) { return waves(u, 4, 9, 13); });
        for (int i = 0; i < 190; i++) {
            float strong = random01();
            t.crunch(between(0, 11), between(0.0015f, 0.006f), between(900, 4200), 0.7f, 0.3f + 4 * strong * strong * strong * strong);
        }
        for (int i = 0; i < 9; i++) {
            float at = between(0, 11);
            t.crunch(at, 0.012f, between(500, 1100), 0.6f, 3.2f);
            for (int k = 0; k < 7; k++) t.crunch(at + between(0.01f, 0.16f), 0.003f, between(1500, 4200), 0.6f, between(0.8f, 2.5f));
        }
        break;
#endif
    case kString: { // A2 with its fifth and octave; every part turns a whole number of times
        static const struct { float pitch, volume; } parts[] = {{110, 0.7f}, {110.25f, 0.5f}, {165, 0.4f}, {165.25f, 0.3f}, {219.75f, 0.5f},
            {220, 0.4f}, {220.5f, 0.4f}, {329.75f, 0.2f}, {330.25f, 0.2f}, {440, 0.13f}, {440.75f, 0.13f}, {660.5f, 0.05f}, {661, 0.05f}};
        for (const auto& p : parts) {
            float phase = 0;
            for (int i = 0; i < t.count; i++) {
                phase += p.pitch / kRate;
                phase -= (int)phase;
                t.data[i] += p.volume * wave(phase);
            }
        }
        break;
    }
    }
    if (sound >= kTit && sound <= kOwl) {
        t.echo(0.071f, 0.3f);
        t.echo(0.113f, 0.3f);
        t.echo(0.047f, 0.25f);
    }
}

bool makeSounds() {
    for (int i = 0; i < kSoundCount; i++) {
        Tape t = {work, (int)(lengthOf(i) * kRate)};
        memset(work, 0, t.count * sizeof(float));
        perform(i, t);
        float most = 0;
        for (int n = 0; n < t.count; n++) most = fmaxf(most, fabsf(work[n]));
        s16* data = (s16*)linearAlloc(t.count * 2);
        if (!data) return false;
        float scale = 30000 / most;
        for (int n = 0; n < t.count; n++) {
#ifdef EMBER
            float end = i <= kCrickets || (i >= kFlute && i <= kFire) ? 1 : (t.count - n) / (i >= kPiano ? 15000.0f : 500.0f); // no click at the end
#else
            float end = i <= kCrickets || i >= kFlute ? 1 : (t.count - n) / (i >= kPiano ? 15000.0f : 500.0f); // no click at the end
#endif
            data[n] = (s16)(work[n] * scale * (end < 1 ? end : 1));
        }
        DSP_FlushDataCache(data, t.count * 2);
        samples[i] = {data, t.count};
    }
    return true;
}

// ---- Playing them. Each voice is a channel of the sound chip.
enum { kWindLeft, kWindRight, kLeavesVoice, kRiverVoice, kCricketsLeft, kCricketsRight, kStepVoice,
#ifdef EMBER
       kFireVoice, kWispVoice, kCaller, kCallers = 1,
#else
       kCaller, kCallers = 3,
#endif
      
       kPianos = kCaller + kCallers, kPianoCount = 9, kFlutes = kPianos + kPianoCount, kFluteCount = 3,
       kStrings = kFlutes + kFluteCount, kStringCount = 2, kVoiceCount = kStrings + kStringCount }; // the chip has 24

SoundGroup groupOf(int voice) {
    return voice >= kPianos ? kMusicVolume : voice >= kCaller || voice == kCricketsLeft || voice == kCricketsRight ? kAnimalVolume :
           voice == kRiverVoice ? kRiverVolume : kWindVolume;
}

struct Voice {
    int sound = -1;
    float left = 0, right = 0;
    float pitch = 1;
    bool looping = false;
#ifdef AUTOTEST
    double at = 0;
#else
    ndspWaveBuf wave;
#endif
} voices[kVoiceCount];
bool ready;
constexpr float kLoudness = 1.8f;

// 7 is the normal level, 10 twice as loud.
float loudness(int voice) {
    float level = soundLevels[groupOf(voice)] * (1 / 7.0f);
    return level * level * kLoudness;
}

void setVolume(int v, float left, float right) {
    Voice& o = voices[v];
    o.left = left; o.right = right;
#ifndef AUTOTEST
    float loud = loudness(v), mix[12] = {left * loud, right * loud};
    ndspChnSetMix(v, mix);
#endif
}

void play(int v, int sound, bool looping, float pitch) {
    Voice& o = voices[v];
    o.sound = sound; o.looping = looping; o.pitch = pitch;
#ifdef AUTOTEST
    o.at = 0;
#else
    ndspChnWaveBufClear(v);
    ndspChnSetRate(v, kRate * pitch);
    memset(&o.wave, 0, sizeof o.wave);
    o.wave.data_vaddr = samples[sound].data;
    o.wave.nsamples = samples[sound].count;
    o.wave.looping = looping;
    ndspChnWaveBufAdd(v, &o.wave);
#endif
}

bool playing(int v) {
#ifdef AUTOTEST
    return voices[v].sound >= 0;
#else
    return voices[v].sound >= 0 && voices[v].wave.status != NDSP_WBUF_DONE;
#endif
}

// A bird somewhere around. It stays in its place while the head turns.
struct Caller { float angle, volume; } callers[kCallers];
float nextBird = 1.5f, nextOwl = 4, lastStep = 0;

// side: -1 left .. 1 right
void setPlace(int v, float volume, float side) {
    setVolume(v, volume * sqrtf(0.5f - 0.42f * side), volume * sqrtf(0.5f + 0.42f * side));
}

void call(int sound, float volume) {
    for (int i = 0; i < kCallers; i++) {
        if (playing(kCaller + i)) continue;
        float far = random01(); // the quiet ones are far away
        callers[i] = {between(0, kTurn), volume * (1 - 0.75f * far)};
        play(kCaller + i, sound, false, between(0.8f, 0.92f));
        return;
    }
}

// ---- Music: three pieces written for the forest. They run with the clock of the sound chip, not with the
// frames, or the rhythm would change with the speed of the picture. Notes are in half tones, 69 is A4.
struct Note { uint8_t pitch, length; }; // length in half beats, pitch 0 is a rest
struct Chord { uint8_t root, notes[4]; };
struct Piece {
    float halfBeat; // seconds
    // Parts of 8 bars: a (open end), z (a with a closing end), b (the middle). i: two bars alone before,
    // e: the last chord. In capitals the flute has the melody.
    const char* form;
    const char* pattern; // the left hand: which note of the chord on each half beat
    Chord a[8], close[2], b[8];
    Note tuneA[40], tuneClose[10], tuneB[40]; // 64, 16 and 64 half beats
};

const Piece kPieces[] = {
    {0.385f, "iaZBze", "01232131", // adventure, in D
     {{50, {38, 57, 62, 64}}, {45, {37, 57, 61, 64}}, {47, {35, 54, 57, 62}}, {43, {43, 50, 59, 62}},
      {50, {42, 50, 57, 62}}, {43, {43, 50, 59, 62}}, {40, {40, 52, 55, 62}}, {45, {45, 52, 57, 62}}},
     {{45, {45, 52, 55, 61}}, {50, {38, 57, 62, 66}}},
     {{47, {35, 54, 59, 62}}, {42, {42, 49, 57, 61}}, {43, {43, 50, 59, 62}}, {50, {38, 54, 57, 62}},
      {47, {35, 54, 59, 62}}, {42, {42, 49, 57, 61}}, {43, {43, 50, 59, 62}}, {45, {45, 52, 57, 61}}},
     {{69, 3}, {74, 1}, {76, 2}, {78, 2}, {76, 4}, {73, 2}, {69, 2}, {71, 3}, {74, 1}, {78, 2}, {76, 2}, {74, 6}, {0, 2},
      {69, 3}, {74, 1}, {78, 2}, {81, 2}, {83, 3}, {81, 1}, {78, 2}, {74, 2}, {76, 3}, {78, 1}, {79, 2}, {76, 2}, {74, 2}, {76, 4}, {0, 2}},
     {{76, 2}, {79, 2}, {78, 2}, {76, 2}, {74, 8}},
     {{78, 3}, {76, 1}, {74, 2}, {71, 2}, {73, 4}, {69, 2}, {73, 2}, {71, 3}, {73, 1}, {74, 2}, {79, 2}, {78, 6}, {0, 2},
      {78, 3}, {79, 1}, {81, 2}, {78, 2}, {76, 4}, {73, 2}, {76, 2}, {74, 2}, {71, 2}, {74, 2}, {79, 2}, {76, 8}}},
    {0.44f, "iazbze", "01231321", // melancholic, in E minor
     {{48, {36, 52, 55, 59}}, {43, {35, 50, 55, 59}}, {45, {45, 52, 55, 60}}, {40, {40, 52, 55, 59}},
      {48, {36, 52, 55, 59}}, {43, {35, 50, 55, 59}}, {50, {38, 54, 57, 62}}, {50, {38, 54, 57, 62}}},
     {{50, {38, 54, 57, 62}}, {40, {40, 52, 55, 59}}},
     {{40, {40, 52, 55, 59}}, {47, {35, 54, 57, 62}}, {48, {36, 52, 55, 60}}, {43, {43, 50, 55, 59}},
      {45, {45, 52, 55, 60}}, {40, {40, 52, 55, 59}}, {48, {36, 52, 55, 59}}, {50, {38, 54, 57, 62}}},
     {{76, 4}, {74, 2}, {71, 2}, {74, 6}, {0, 2}, {72, 4}, {71, 2}, {67, 2}, {71, 6}, {0, 2},
      {76, 4}, {79, 2}, {78, 2}, {74, 4}, {71, 2}, {67, 2}, {69, 3}, {71, 1}, {74, 2}, {78, 2}, {76, 4}, {74, 4}},
     {{69, 2}, {74, 2}, {78, 2}, {74, 2}, {76, 8}},
     {{79, 3}, {78, 1}, {76, 2}, {71, 2}, {74, 6}, {78, 2}, {76, 3}, {74, 1}, {72, 2}, {79, 2}, {74, 6}, {0, 2},
      {72, 2}, {76, 2}, {81, 2}, {79, 2}, {79, 2}, {78, 2}, {76, 4}, {76, 2}, {79, 2}, {83, 2}, {79, 2}, {81, 6}, {78, 2}}},
    {0.47f, "iazBze", "0-12-3-2", // calm and wide, in F
     {{41, {41, 48, 52, 57}}, {48, {40, 48, 55, 60}}, {50, {38, 53, 57, 60}}, {46, {46, 53, 57, 62}},
      {41, {45, 48, 53, 60}}, {48, {40, 48, 55, 60}}, {46, {46, 53, 57, 62}}, {48, {36, 48, 55, 60}}},
     {{48, {36, 48, 55, 58}}, {41, {41, 48, 53, 57}}},
     {{50, {38, 53, 57, 60}}, {45, {45, 52, 57, 60}}, {46, {46, 53, 58, 62}}, {41, {41, 48, 53, 57}},
      {50, {38, 53, 57, 60}}, {45, {45, 52, 57, 60}}, {43, {43, 50, 58, 62}}, {48, {36, 48, 55, 60}}},
     {{69, 2}, {72, 2}, {76, 4}, {74, 2}, {72, 2}, {67, 4}, {65, 2}, {69, 2}, {72, 4}, {69, 2}, {74, 2}, {72, 4},
      {69, 2}, {72, 2}, {77, 4}, {76, 2}, {72, 2}, {74, 4}, {74, 3}, {77, 1}, {79, 2}, {77, 2}, {76, 4}, {72, 4}},
     {{76, 2}, {74, 2}, {72, 2}, {67, 2}, {69, 8}},
     {{77, 4}, {76, 2}, {74, 2}, {76, 4}, {72, 4}, {74, 4}, {70, 2}, {74, 2}, {72, 6}, {0, 2},
      {77, 4}, {79, 2}, {81, 2}, {79, 2}, {76, 2}, {72, 4}, {70, 2}, {74, 2}, {79, 4}, {76, 2}, {77, 2}, {79, 4}}}};
constexpr int kPieceCount = 3;

} // namespace
#ifdef EMBER
volatile int soundMusic = 0;
volatile bool soundHush = false;
#endif
namespace {

struct Music {
    uint32_t dice = 4711; // its own, because it runs in another thread
    float wait = 2, clock = 0, time = 0;
    const Piece* piece = nullptr;
    int part = 0, at = 0, played = 0; // at: half beats since the start of the part
    struct Key { float wait = -1, volume = 0, age = 100; int note = 0; } keys[kPianoCount];
    struct Breath { float level = 0, target = 0, left = 0, age = 0, pitch = 1; } flutes[kFluteCount];
    float strings[kStringCount] = {}, stringTargets[kStringCount] = {};
    int flute = 0, string = 0;

    float random() {
        dice = dice * 1664525 + 1013904223;
        return (dice >> 8) * (1.0f / 16777216);
    }
    static float pitch(int note, int base) { return exp2f((note - base) * (1 / 12.0f)); }

    // Fingers are never exactly together. The wait also lets an old note on the same voice end without a click.
    void strike(int note, float volume, float later = 0) {
        int best = 0;
        float quiet = 1e9f;
        for (int i = 0; i < kPianoCount; i++) {
            float loud = keys[i].wait >= 0 ? 1e8f : keys[i].volume * expf(-keys[i].age * 1.1f);
            if (keys[i].note == note && keys[i].wait < 0) loud *= 0.3f; // the same string again
            if (loud < quiet) { quiet = loud; best = i; }
        }
        keys[best] = {later + 0.022f + 0.012f * random(), volume * (0.88f + 0.24f * random()), 0, note};
    }
    void blow(int note, float seconds) {
        flutes[flute].target = 0;
        flute = (flute + 1) % kFluteCount;
        flutes[flute] = {0, 0.075f, seconds, 0, pitch(note, 74)};
        play(kFlutes + flute, kFlute, true, flutes[flute].pitch);
    }
    void bow(int root, float volume) {
        stringTargets[string] = 0;
        string = (string + 1) % kStringCount;
        stringTargets[string] = volume;
        strings[string] = 0;
        play(kStrings + string, kString, true, pitch(root, 45));
    }
    // The note that starts at a half beat, or none.
    static Note noteAt(const Note* tune, int when) {
        for (; when > 0; tune++) when -= tune->length;
        return when == 0 ? *tune : Note{0, 0};
    }

    void start(int index) {
        piece = &kPieces[index];
        part = at = 0;
        clock = 0;
        step();
    }
#ifdef EMBER
    bool hushed = false;
#endif
    void step() {
#ifdef EMBER
        if (soundHush && at % 8 == 0) { at = 0; while (piece->form[part] != 'e') part++; hushed = true; }
#endif
        char kind = piece->form[part];
        bool blown = kind < 'a';
        if (blown) kind += 'a' - 'A';
        int bar = at / 8, beat = at % 8;
        if (kind == 'e') {
            const Chord& c = piece->close[1];
            for (int i = 0; i < 4; i++) strike(c.notes[i], 0.085f, i * 0.09f);
            strike(c.notes[1] + 24, 0.09f, 0.42f);
            for (float& t : stringTargets) t = 0;
            for (Breath& f : flutes) f.target = 0;
            piece = nullptr;
            wait = 14 + 10 * random();
#ifdef EMBER
            if (hushed) wait = 2;
            hushed = false;
#endif
            return;
        }
        bool closing = kind == 'z' && bar >= 6, last = piece->form[part + 1] == 'e';
        const Chord& chord = closing ? piece->close[bar - 6] : kind == 'b' ? piece->b[bar] : piece->a[bar];
        float swell = kind == 'i' ? 0.8f : kind == 'b' ? 1.2f : 1;
        if (beat == 0) bow(chord.root, kind == 'i' ? 0.02f : 0.036f * swell);
        char finger = piece->pattern[beat];
        if (closing && bar == 7 && beat > 4) finger = '-';
        if (finger != '-') strike(chord.notes[finger - '0'], (beat == 0 ? 0.095f : beat == 4 ? 0.062f : 0.05f) * swell);
        if (kind != 'i') {
            Note n = closing ? noteAt(piece->tuneClose, at - 48) : noteAt(kind == 'b' ? piece->tuneB : piece->tuneA, at);
            if (n.pitch) {
                float loud = (beat % 4 == 0 ? 0.165f : 0.14f) * (kind == 'b' ? 1.1f : 1);
                if (blown) blow(n.pitch, n.length * piece->halfBeat);
                else strike(n.pitch, loud);
                if (blown && beat == 0) strike(n.pitch, 0.05f); // the piano touches the flute's strong notes
                if (last && n.length > 1) strike(n.pitch - 12, 0.055f);
            }
        }
        if (++at == (kind == 'i' ? 16 : 64)) { at = 0; part++; }
    }

    void run(float dt) {
        if (!piece) {
            wait -= dt;
            if (wait <= 0) {
#ifdef EMBER
                if (soundMusic >= 0) { start(soundMusic); soundMusic = soundMusic == 2 ? 1 : 2; }
#else
                bool sad = forest.light.night > 0.5f || forest.season.snow > 0;
                start(played++ % 2 ? 2 : sad ? 1 : 0);
#endif
            }
        } else {
            clock += dt;
            if (clock >= piece->halfBeat) { clock -= piece->halfBeat; step(); }
        }
        time += dt;
        if (time > 100) time -= 100;
        for (int i = 0; i < kPianoCount; i++) {
            Key& k = keys[i];
            k.age += dt;
            if (k.wait < 0) continue;
            k.wait -= dt;
            if (k.wait >= 0) { // the note before fades away
                const Voice& old = voices[kPianos + i];
                float less = k.wait / (k.wait + dt);
                if (k.wait < 0.034f) setVolume(kPianos + i, old.left * less, old.right * less);
                continue;
            }
            int which = k.note < 47 ? 0 : k.note < 60 ? 1 : k.note < 72 ? 2 : 3;
            float side = fmaxf(-0.6f, fminf(0.6f, (k.note - 62) * 0.03f));
            play(kPianos + i, kPiano + which, false, pitch(k.note, kPianoNotes[which]));
            setVolume(kPianos + i, k.volume * sqrtf(0.5f - 0.42f * side) * 1.3f, k.volume * sqrtf(0.5f + 0.42f * side) * 1.3f);
            k.age = 0;
        }
        for (int i = 0; i < kFluteCount; i++) {
            Breath& f = flutes[i];
            f.age += dt;
            f.left -= dt;
            if (f.left < 0.04f) f.target = 0;
            if (f.level < 0.0002f && f.target == 0) { setVolume(kFlutes + i, 0, 0); continue; }
            f.level += (f.target - f.level) * dt * (f.target > 0 ? 11 : 4.5f); // fades like in a large room
            float shake = clamp01((f.age - 0.25f) * 2);
            setVolume(kFlutes + i, f.level * (1 + 0.1f * shake * sinf(kTurn * 5 * time)), f.level * 0.85f);
#ifndef AUTOTEST
            ndspChnSetRate(kFlutes + i, kRate * f.pitch * (1 + 0.0045f * shake * sinf(kTurn * 5 * time)));
#else
            voices[kFlutes + i].pitch = f.pitch * (1 + 0.0045f * shake * sinf(kTurn * 5 * time));
#endif
        }
        for (int i = 0; i < kStringCount; i++) {
            strings[i] += (stringTargets[i] - strings[i]) * dt * (stringTargets[i] > 0 ? 1.1f : 0.9f);
            setVolume(kStrings + i, strings[i], strings[i]);
        }
    }
} music;

#ifndef AUTOTEST
// Called by the sound thread each time the chip has played 160 points.
void soundTick(void*) { music.run(160 / 32728.0f); }
#endif

} // namespace

int soundLevels[kSoundGroupCount] = {7, 7, 7, 7};

bool soundInit() {
#ifndef AUTOTEST
    if (R_FAILED(ndspInit())) return false;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    for (int i = 0; i < kVoiceCount; i++) {
        ndspChnReset(i);
        ndspChnSetFormat(i, NDSP_FORMAT_MONO_PCM16);
        ndspChnSetInterp(i, NDSP_INTERP_LINEAR);
    }
#endif
    ready = true;
    if (!makeSounds()) { soundExit(); return false; }
#ifdef EMBER
    setVolume(kFireVoice, 0, 0);
    play(kFireVoice, kFire, true, 1);
#endif
    // Two copies at different speeds never line up, which sounds wide.
    static const struct { int voice, sound; float pitch; } loops[] = {
        {kWindLeft, kWind, 1}, {kWindRight, kWind, 0.87f}, {kLeavesVoice, kLeaves, 1}, {kRiverVoice, kRiver, 1},
        {kCricketsLeft, kCrickets, 1}, {kCricketsRight, kCrickets, 0.93f}};
    for (const auto& l : loops) { setVolume(l.voice, 0, 0); play(l.voice, l.sound, true, l.pitch); }
#ifndef AUTOTEST
    ndspSetCallback(soundTick, nullptr);
#endif
    return true;
}

void soundExit() {
    if (!ready) return;
    ready = false;
#ifndef AUTOTEST
    ndspSetCallback(nullptr, nullptr);
    ndspExit();
#endif
    for (Recording& s : samples) { if (s.data) linearFree(s.data); s = {}; }
}

#ifdef EMBER
static float wispX, wispZ, wispLoud;
void soundWispAt(float x, float z) { wispX = x; wispZ = z; }
void soundWisp(WispSound sound, float louder) {
    if (!ready) return;
    static const float loud[] = {0.16f, 0.2f, 0.3f, 0.6f, 0.5f, 0.45f, 0.4f, 0.35f};
    wispLoud = loud[sound] * louder;
    play(kWispVoice, kRing + sound, false, 1);
}
void soundStepOf(float dx, float dz) {
    if (!ready) return;
    callers[0].volume = 0.27f / (1 + (dx * dx + dz * dz) * 0.03f);
    callers[0].angle = atan2f(dx, -dz);
    play(kCaller, kSnowStep, false, between(0.74f, 0.86f));
}
#endif

#ifdef EMBER
#define SNOWY 0.4f
#else
#define SNOWY 0
#endif
void soundUpdate(float x, float z, float yaw, float walked, float dt) {
    if (!ready) return;
    const Season& season = forest.season;
    float night = forest.light.night, day = clamp01(1 - night * 2), snow = season.snow > SNOWY ? 1 : 0;
    float soon = fminf(1, dt * 5); // volumes change smoothly
    auto toward = [&](int v, float left, float right) {
        Voice& o = voices[v];
        setVolume(v, o.left + (left - o.left) * soon, o.right + (right - o.right) * soon);
    };

    // The wind comes and goes, a little earlier on one side.
    auto gust = [](float t) { return clamp01(noise(t * 0.16f, 50) * 1.7f - 0.35f); };
    float gustLeft = gust(forest.time), gustRight = gust(forest.time - 0.8f), base = 0.10f + 0.08f * snow;
#ifdef EMBER
    float still = 1 - 0.7f * moon.dark; // in the dark the forest holds its breath
    base *= still; gustLeft *= still; gustRight *= still;
#endif
    toward(kWindLeft, base + 0.30f * gustLeft, (base + 0.30f * gustLeft) * 0.35f);
    toward(kWindRight, (base + 0.30f * gustRight) * 0.35f, base + 0.30f * gustRight);
    float leaves = (0.015f + 0.11f * gustLeft) * (1 - 0.85f * snow);
    toward(kLeavesVoice, leaves, leaves);

    float across = riverCenter(x) - z;
    across -= kTile * floorf(across / kTile + 0.5f);
    float bank = fmaxf(riverDistance(x, z), 0), near = 1 / (1 + bank * bank * 0.06f);
    // To the right is (cos yaw, -sin yaw). In the middle of the river it is on both sides.
    float side = -sinf(yaw) * across / (fabsf(across) + 1.5f);
    float river = 0.13f * near;
#ifdef EMBER
    river *= still;
#endif
    toward(kRiverVoice, river * sqrtf(0.5f - 0.42f * side), river * sqrtf(0.5f + 0.42f * side));

#ifdef EMBER
    V burning = firePlace();
    float fx = burning.x - x, fz = burning.z - z;
    fx -= kTile * floorf(fx / kTile + 0.5f); fz -= kTile * floorf(fz / kTile + 0.5f);
    float away2 = fx * fx + fz * fz;
    float roar = 0.8f * (wisp.traced ? 0 : fire.level) / (1 + away2 * 0.09f) + 0.07f * (lantern.on ? 0 : torch.level), aside = (fx * cosf(yaw) - fz * sinf(yaw)) / sqrtf(away2 + 0.6f);
    float wx = wispX - x, wz = wispZ - z;
    wx -= kTile * floorf(wx / kTile + 0.5f); wz -= kTile * floorf(wz / kTile + 0.5f);
    float wispFar2 = wx * wx + wz * wz;
    setPlace(kWispVoice, wispLoud / (1 + wispFar2 * 0.012f), (wx * cosf(yaw) - wz * sinf(yaw)) / sqrtf(wispFar2 + 0.6f));
    toward(kFireVoice, roar * sqrtf(0.5f - 0.42f * aside), roar * sqrtf(0.5f + 0.42f * aside));
#endif
    float crickets = 0.085f * clamp01(night * 1.6f - 0.4f) * (1 - snow) * (season.litterAmount > 0.5f ? 0.5f : 1);
    toward(kCricketsLeft, crickets, crickets * 0.3f);
    toward(kCricketsRight, crickets * 0.3f, crickets);

    nextBird -= dt * day * (snow ? 0.3f : 1);
    if (nextBird < 0) {
        nextBird = between(0.8f, 5);
        static const int summer[] = {kTit, kWarbler, kWarbler, kBlackbird, kBlackbird, kChiffchaff, kChiffchaff, kCuckoo};
        static const int autumn[] = {kTit, kTit, kBlackbird, kWarbler, kChiffchaff, kWoodpecker};
        static const int winter[] = {kTit, kTit, kWoodpecker};
        int pick = (int)(random01() * 256);
        call(snow ? winter[pick % 3] : season.litterAmount > 0.5f ? autumn[pick % 6] : summer[pick % 8], 0.105f);
    }
    if (night > 0.7f) nextOwl -= dt;
    if (nextOwl < 0) { nextOwl = between(11, 26); call(kOwl, 0.17f); }
    for (int i = 0; i < kCallers; i++)
        setPlace(kCaller + i, callers[i].volume, sinf(callers[i].angle + yaw));

    // A step each time the head is at its lowest, see setViews in main.cpp.
    float step = floorf(walked * 5 / kTurn + 0.25f);
    if (step != lastStep) {
        lastStep = step;
        bool wet = riverDistance(x, z) < 0;
        play(kStepVoice, wet ? kWaterStep : snow ? kSnowStep : season.litterAmount > 0.5f ? kLeafStep : kGrassStep, false, between(0.88f, 1.12f));
        setPlace(kStepVoice, wet ? 0.4f : 0.26f, (int)step & 1 ? 0.25f : -0.25f);
    }
}

#ifdef AUTOTEST
// Only the music from here on. False after the last piece.
bool soundPiece(int index) {
    if (index >= kPieceCount) return false;
    for (Voice& v : voices) v.sound = -1;
    music = Music();
    music.start(index);
    return true;
}
bool soundPlaying() { return music.piece; }

int soundSample(int index, const int16_t*& data, float& rate, const char*& name) {
    if (index >= kSoundCount) return 0;
    data = samples[index].data; rate = kRate; name = kNames[index];
    return samples[index].count;
}

void soundMix(int16_t* out, int frames, int rate) {
    for (int n = 0; n < frames; n++) {
        if (n % 160 == 0) music.run(160.0f / rate);
        float left = 0, right = 0;
        for (int v = 0; v < kVoiceCount; v++) {
            Voice& o = voices[v];
            if (o.sound < 0) continue;
            const Recording& s = samples[o.sound];
            int i = (int)o.at, next = i + 1 < s.count ? i + 1 : o.looping ? 0 : i;
            float f = (float)(o.at - i), value = (s.data[i] + (s.data[next] - s.data[i]) * f) * loudness(v);
            left += value * o.left; right += value * o.right;
            o.at += (double)o.pitch * kRate / rate;
            if (o.at >= s.count) { if (o.looping) o.at -= s.count; else o.sound = -1; }
        }
        out[n * 2] = (int16_t)fmaxf(-32767, fminf(32767, left));
        out[n * 2 + 1] = (int16_t)fmaxf(-32767, fminf(32767, right));
    }
}
#endif
