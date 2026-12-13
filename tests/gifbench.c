#include "../src/img.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
int main(void) {
    int w = 1920, h = 1080; uint32_t *px = malloc(4 * w * h);
    srand(3);
    for (int i = 0; i < w * h; i++) px[i] = ((i % w) * 37 + (i / w) * 11) & 0xFFFFFF;
    Buf b = {0}; GifEnc *g = gif_begin(w, h, &b);
    clock_t t0 = clock();
    for (int f = 0; f < 30; f++) {
        for (int y = 200; y < 600; y++) for (int x = 100 + f * 20; x < 500 + f * 20; x++) px[y * w + x] = rand() & 0xFFFFFF;
        gif_frame(g, px, w, 7);
    }
    gif_end(g);
    printf("1080p 30 frames (400x400 noisy change): %.1f ms/frame, %zu KB\n", (double)(clock() - t0) * 1000 / CLOCKS_PER_SEC / 30, b.n / 1024);
    b.n = 0; g = gif_begin(w, h, &b); t0 = clock();
    for (int f = 0; f < 10; f++) { for (int i = 0; i < w * h; i++) px[i] += 0x010203; gif_frame(g, px, w, 7); }
    gif_end(g);
    printf("1080p full-change frames: %.1f ms/frame\n", (double)(clock() - t0) * 1000 / CLOCKS_PER_SEC / 10);
    uint32_t *big = malloc(4 * 3840 * 2160);
    for (int i = 0; i < 3840 * 2160; i++) big[i] = ((i % 3840) / 40 % 2 ? 0xF4F1EC : 0x2E86DE) ^ ((i / 3840) % 23 == 0 ? 0x333333 : 0);
    Buf p = {0}; t0 = clock(); png_encode(big, 3840, 2160, 3840, &p);
    printf("4K UI-like PNG: %.0f ms, %zu KB\n", (double)(clock() - t0) * 1000 / CLOCKS_PER_SEC, p.n / 1024);
    return 0;
}
