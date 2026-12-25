#include "text.h"
#include <3ds.h>
#include <math.h>
#include <string.h>

namespace {
CFNT_s* font;

// The letters are stored in squares of 8 by 8 points, in the order that suits the graphics chip.
int point(const uint8_t* sheet, int width, int height, int x, int y) {
    if (x < 0 || y < 0 || x >= width || y >= height) return 0;
    int at = 0;
    for (int b = 0; b < 3; b++) at |= (x >> b & 1) << 2 * b | (y >> b & 1) << (2 * b + 1);
    at += (y / 8 * (width / 8) + x / 8) * 64;
    return (sheet[at / 2] >> (at & 1) * 4 & 15) * 17;
}
fontGlyphPos_s letter(char c, float scale) {
    fontGlyphPos_s g;
    fontCalcGlyphPos(&g, font, fontGlyphIndexFromCodePoint(font, (uint8_t)c), GLYPH_POS_CALC_VTXCOORD, scale, scale);
    return g;
}
} // namespace

void Canvas::clear() { memset(cover, 0, width * height); }

bool textInit() {
    if (R_FAILED(fontEnsureMapped())) return false;
    font = fontGetSystemFont();
    return font && fontGetGlyphInfo(font)->sheetFmt == 0xB; // 4 bits for each point
}

void textDraw(Canvas& canvas, float x, float y, float scale, float spacing, const char* text) {
    if (!font) return;
    const TGLP_s* info = fontGetGlyphInfo(font);
    int w = info->sheetWidth, h = info->sheetHeight;
    for (;;) {
        const char* end = strchr(text, '\n');
        int count = end ? (int)(end - text) : (int)strlen(text);
        float wide = -spacing;
        for (int i = 0; i < count; i++) wide += letter(text[i], scale).xAdvance + spacing;
        float at = x - wide * 0.5f;
        for (int i = 0; i < count; i++) {
            fontGlyphPos_s g = letter(text[i], scale);
            const uint8_t* sheet = (const uint8_t*)fontGetGlyphSheetTex(font, g.sheetIndex);
            float left = at + g.vtxcoord.left, right = at + g.vtxcoord.right, top = y + g.vtxcoord.top, bottom = y + g.vtxcoord.bottom;
            for (int py = (int)floorf(top); py < bottom; py++)
                for (int px = (int)floorf(left); px < right; px++) {
                    if (px < 0 || py < 0 || px >= canvas.width || py >= canvas.height) continue;
                    float fx = (px + 0.5f - left) / (right - left), fy = (py + 0.5f - top) / (bottom - top);
                    if (fx < 0 || fy < 0 || fx > 1 || fy > 1) continue;
                    float u = (g.texcoord.left + (g.texcoord.right - g.texcoord.left) * fx) * w - 0.5f;
                    float v = (1 - (g.texcoord.top + (g.texcoord.bottom - g.texcoord.top) * fy)) * h - 0.5f;
                    int iu = (int)floorf(u), iv = (int)floorf(v);
                    u -= iu; v -= iv;
                    float a = point(sheet, w, h, iu, iv) * (1 - u) + point(sheet, w, h, iu + 1, iv) * u;
                    float b = point(sheet, w, h, iu, iv + 1) * (1 - u) + point(sheet, w, h, iu + 1, iv + 1) * u;
                    uint8_t& c = canvas.cover[py * canvas.width + px];
                    int value = (int)(a + (b - a) * v);
                    if (value > c) c = (uint8_t)value;
                }
            at += g.xAdvance + spacing;
        }
        if (!end) return;
        text = end + 1;
        y += fontGetInfo(font)->lineFeed * scale * 1.1f;
    }
}
