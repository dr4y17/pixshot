#pragma once
#include "img.h"

typedef struct { int x, y, w, h; } Rc;

enum { ED_RUN, ED_CANCEL, ED_DONE, ED_COPY, ED_SAVE, ED_SAVEAS, ED_PIN, ED_REC };
enum { CUR_CROSS, CUR_ARROW, CUR_MOVE, CUR_NWSE, CUR_NESW, CUR_WE, CUR_NS, CUR_IBEAM, CUR_HAND };

void ed_begin(Img *scr, const Rc *wins, int nwins, const Rc *mons, int nmons, int gifMode, int us);
void ed_frame(Img *view, double t);
void ed_mouse_move(int x, int y);
void ed_mouse_down(int x, int y, int right);
void ed_mouse_up(int x, int y);
void ed_dblclick(int x, int y);
void ed_wheel(int d);
void ed_key(int vk, int ctrl, int shift);
void ed_char(unsigned c);
int  ed_state(void);
int  ed_cursor(void);
int  ed_take_color(uint32_t *c);
void ed_selection(Rc *r);
Img *ed_image(void);
void ed_end(void);
void ed_select(int x0, int y0, int x1, int y1);
void ed_set_tool(int tool);
void ed_add(const Annot *a);
