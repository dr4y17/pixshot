#include "../src/img.h"
#include "../src/gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static void wr(const char *fn, Buf *b) { FILE *f = fopen(fn, "wb"); fwrite(b->p, 1, b->n, f); fclose(f); }
int main(int argc, char **argv) {
    font_init();
    int w = 801, h = 503;
    Img im = {malloc(4 * w * h), w, h};
    srand(1);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) im.px[y * w + x] = y < 200 ? (x * 255 / w) << 16 | (y * 255 / 200) << 8 | 0x40 : (rand() & 1) ? 0xF0F0F0 : 0x202830;
    for (int y = 300; y < 500; y++) for (int x = 0; x < 300; x++) im.px[y * w + x] = rand() * 2654435761u;
    Annot a[9] = {0};
    a[0] = (Annot){AN_ARROW, 0xFF3B30, 1, 40, 60, 300, 150};
    a[1] = (Annot){AN_RECT, 0x34C759, 1, 320, 30, 500, 180};
    a[2] = (Annot){AN_ELLIPSE, 0x0A84FF, 2, 520, 30, 760, 180};
    a[3] = (Annot){AN_MARK, 0xFFE14D, 1, 340, 220, 700, 260};
    a[4] = (Annot){AN_BLUR, 0, 1, 20, 220, 280, 290};
    a[5] = (Annot){AN_TEXT, 0xFF3B30, 1, 340, 300, 0, 0}; wcscpy(a[5].text, L"Привет, мир! 你好 v1.0");
    a[6] = (Annot){AN_STEP, 0xFF3B30, 1, 600, 420, 0, 0}; a[6].num = 1;
    a[7] = (Annot){AN_STEP, 0xFFE14D, 2, 680, 420, 0, 0}; a[7].num = 12;
    int16_t pts[200]; for (int i = 0; i < 100; i++) { pts[i * 2] = 340 + i * 2; pts[i * 2 + 1] = 400 + (int)(sin(i * 0.2) * 30); }
    a[8] = (Annot){AN_PEN, 0x0A84FF, 0, 0, 0, 0, 0, 100, pts};
    for (int i = 0; i < 9; i++) an_render(&im, &im, &a[i], 0, 0);
    Buf b = {0}; png_encode(im.px, w, h, w, &b); wr(argv[1], &b);
    FILE *f = fopen(argv[2], "wb"); fwrite(im.px, 4, w * h, f); fclose(f);
    printf("png %zu bytes (raw %d)\n", b.n, w * h * 3);
    Buf g = {0}; GifEnc *ge = gif_begin(320, 200, &g);
    for (int fr = 0; fr < 20; fr++) {
        uint32_t *px = malloc(4 * 320 * 200);
        for (int y = 0; y < 200; y++) for (int x = 0; x < 320; x++) px[y * 320 + x] = im.px[y * w + x];
        for (int y = 0; y < 20; y++) for (int x = 0; x < 20; x++) px[(80 + y) * 320 + fr * 12 + x] = 0xFF0000;
        gif_frame(ge, px, 320, 7);
        free(px);
    }
    gif_frame(ge, im.px, w, 7);
    gif_end(ge); wr(argv[3], &g);
    printf("gif %zu bytes\n", g.n);
    return 0;
}
