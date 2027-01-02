/* A 5 x 7 pixel font (the classic public-domain HD44780-style shapes, drawn here as rows) for the placeholder screens:
 * an empty or loading machine shows its letter and its state, never a blank screen. Upper case, digits, a few signs. */
#pragma once
#include <stdint.h>
#include <string.h>

static const char *const FONT_CHARS = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-!:/";
static const uint8_t FONT_ROWS[][7] = {
    {0, 0, 0, 0, 0, 0, 0},                                   /* space */
    {14, 17, 17, 31, 17, 17, 17}, {30, 17, 17, 30, 17, 17, 30}, {14, 17, 16, 16, 16, 17, 14}, {28, 18, 17, 17, 17, 18, 28},
    {31, 16, 16, 30, 16, 16, 31}, {31, 16, 16, 30, 16, 16, 16}, {14, 17, 16, 23, 17, 17, 15}, {17, 17, 17, 31, 17, 17, 17},
    {14, 4, 4, 4, 4, 4, 14}, {7, 2, 2, 2, 2, 18, 12}, {17, 18, 20, 24, 20, 18, 17}, {16, 16, 16, 16, 16, 16, 31},
    {17, 27, 21, 21, 17, 17, 17}, {17, 17, 25, 21, 19, 17, 17}, {14, 17, 17, 17, 17, 17, 14}, {30, 17, 17, 30, 16, 16, 16},
    {14, 17, 17, 17, 21, 18, 13}, {30, 17, 17, 30, 20, 18, 17}, {15, 16, 16, 14, 1, 1, 30}, {31, 4, 4, 4, 4, 4, 4},
    {17, 17, 17, 17, 17, 17, 14}, {17, 17, 17, 17, 17, 10, 4}, {17, 17, 17, 21, 21, 21, 10}, {17, 17, 10, 4, 10, 17, 17},
    {17, 17, 17, 10, 4, 4, 4}, {31, 1, 2, 4, 8, 16, 31},
    {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14}, {14, 17, 1, 2, 4, 8, 31}, {31, 2, 4, 2, 1, 17, 14},
    {2, 6, 10, 18, 31, 2, 2}, {31, 16, 30, 1, 1, 17, 14}, {6, 8, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
    {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 2, 12},
    {0, 0, 0, 0, 0, 12, 12}, {0, 0, 0, 31, 0, 0, 0}, {4, 4, 4, 4, 4, 0, 4}, {0, 12, 12, 0, 12, 12, 0}, {1, 1, 2, 4, 8, 16, 16},
};

/* text centred on (cx, cy), each font pixel scale x scale, into an RGB565 picture w x h */
static void font_draw(uint16_t *img, int w, int h, const char *text, int cx, int cy, int scale, uint16_t colour) {
    int n = (int)strlen(text);
    int tw = n * 6 * scale - scale, th = 7 * scale;
    int x0 = cx - tw / 2, y0 = cy - th / 2;
    for (int i = 0; i < n; i++) {
        const char *at = strchr(FONT_CHARS, text[i]);
        if (!at || !text[i]) continue;
        const uint8_t *g = FONT_ROWS[at - FONT_CHARS];
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++) {
                if (!(g[r] >> (4 - c) & 1)) continue;
                for (int yy = 0; yy < scale; yy++)
                    for (int xx = 0; xx < scale; xx++) {
                        int x = x0 + i * 6 * scale + c * scale + xx, y = y0 + r * scale + yy;
                        if (x >= 0 && y >= 0 && x < w && y < h) img[y * w + x] = colour;
                    }
            }
    }
}
