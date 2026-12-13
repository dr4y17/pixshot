#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct { uint32_t *px; int w, h; } Img;

typedef struct { uint8_t *p; size_t n, cap; } Buf;
void buf_put(Buf *b, const void *d, size_t n);
void buf_byte(Buf *b, int v);

int  png_encode(const uint32_t *px, int w, int h, int stride, Buf *out);
int  png_decode_size(const uint8_t *d, size_t n, int *w, int *h);

typedef struct GifEnc GifEnc;
GifEnc *gif_begin(int w, int h, Buf *out);
void gif_frame(GifEnc *g, const uint32_t *px, int stride, int delayCs);
void gif_end(GifEnc *g);

enum { AN_ARROW, AN_RECT, AN_LINE, AN_PEN, AN_MARK, AN_BLUR, AN_TEXT, AN_STEP, AN_ELLIPSE, AN_COUNT };
#define AN_MAXPTS 2048
typedef struct {
    int type; uint32_t color; int size;
    int x0, y0, x1, y1;
    int npts; int16_t *pts;
    wchar_t text[128];
    int num;
} Annot;

void an_render(Img *dst, const Img *src, const Annot *a, int ox, int oy);
void an_bounds(const Annot *a, int *x0, int *y0, int *x1, int *y1);

void aa_capsule(Img *d, double ax, double ay, double bx, double by, double r, uint32_t c, int alpha);
void aa_disc(Img *d, double cx, double cy, double r, uint32_t c, int alpha);
void aa_tri(Img *d, double x0, double y0, double x1, double y1, double x2, double y2, uint32_t c, int alpha);
void aa_ring(Img *d, double cx, double cy, double rx, double ry, double t, uint32_t c, int alpha);
