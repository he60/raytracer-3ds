// Smooth text, drawn by the program with the letters of the console's own font.
#pragma once
#include <stdint.h>

struct Canvas {
    int width, height;
    uint8_t* cover;    // 0..255 for each point, row by row from the top
    void clear();
};
bool textInit(); // false when the console gives no font: then nothing is drawn
// Lines are centered on x. y is the top of the first line; spacing is added after each letter.
void textDraw(Canvas& canvas, float x, float y, float scale, float spacing, const char* text);
