// Sounds of the forest: wind, river, birds, crickets, an owl, steps and quiet music. All are made by the program
// at the start. The sound chip then plays and mixes them, so they take nearly no time from the tracer.
#pragma once
#include <stdint.h>

// Volumes that can be set, 0 (off) .. 10. 7 is normal.
enum SoundGroup { kWindVolume, kRiverVolume, kAnimalVolume, kMusicVolume, kSoundGroupCount };
extern int soundLevels[kSoundGroupCount];

bool soundInit();  // false without the sound chip's program (dspfirm.cdc): the forest is then silent
void soundExit();
// To call for each frame. walked: meters since the start.
void soundUpdate(float x, float z, float yaw, float walked, float dt);

#ifdef EMBER
extern volatile int soundMusic;  // the piece to play next, or -1 for none
enum WispSound { kWispRings, kWispLaughs, kWispRises, kFireCatches, kShadeBreathes, kStonesMeet, kIceMelts, kBranchHisses };
extern volatile bool soundHush;  // the piece that plays comes to its end
void soundWisp(WispSound sound, float louder = 1);
void soundWispAt(float x, float z);
void soundStepOf(float dx, float dz); // somebody else takes a step in the snow, this far from the player
#endif

#ifdef AUTOTEST
int soundSample(int index, const int16_t*& data, float& rate, const char*& name); // samples, or 0 after the last one
bool soundPiece(int index); // plays only this piece of music, false if there is none
bool soundPlaying();
void soundMix(int16_t* out, int frames, int rate); // what the sound chip would play, in stereo
#endif
