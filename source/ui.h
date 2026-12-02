#ifndef UI_H
#define UI_H

#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "chess.h"

#define UI_BG        C2D_Color32(18, 20, 27, 255)
#define UI_PANEL     C2D_Color32(30, 33, 43, 255)
#define UI_PANEL2    C2D_Color32(40, 44, 57, 255)
#define UI_PANEL3    C2D_Color32(50, 55, 70, 255)
#define UI_TEXT      C2D_Color32(242, 243, 247, 255)
#define UI_MUTED     C2D_Color32(154, 160, 174, 255)
#define UI_DIM       C2D_Color32(100, 106, 120, 255)
#define UI_ACCENT    C2D_Color32(122, 204, 94, 255)
#define UI_ACCENT_D  C2D_Color32(70, 140, 60, 255)
#define UI_BLUE      C2D_Color32(91, 141, 239, 255)
#define UI_DANGER    C2D_Color32(224, 91, 91, 255)
#define UI_GOLD      C2D_Color32(232, 190, 90, 255)
#define UI_LIGHT_SQ  C2D_Color32(238, 238, 210, 255)
#define UI_DARK_SQ   C2D_Color32(118, 150, 86, 255)

void ui_init(void);
void ui_exit(void);
bool ui_ready(void);

void ui_frame_begin(void);
void ui_frame_end(void);
void ui_scene_top(void);
void ui_scene_bottom(void);
void ui_depth_offset(float offset);

void ui_rect(float x, float y, float w, float h, u32 color);
void ui_border(float x, float y, float w, float h, float thickness, u32 color);
void ui_hline(float x, float y, float w, u32 color);
void ui_dot(float x, float y, float radius, u32 color);

float ui_text(const char *text, float x, float y, float scale, u32 color);
float ui_text_width(const char *text, float scale);
float ui_text_scale(float scale);
float ui_line_height(void);
void ui_text_centered(const char *text, float center_x, float y, float scale, u32 color);
void ui_text_right(const char *text, float right_x, float y, float scale, u32 color);

void ui_draw_piece(int piece, float x, float y, float size);
void ui_draw_piece_index(int index, float x, float y, float size);
void ui_draw_board(const ChessBoard *board, int orientation, float x, float y, float square,
                   int cursor, int selected, int last_from, int last_to,
                   const ChessMove *legal, int legal_count);
void ui_draw_mini_board(float x, float y, float square);

bool ui_touch(int *x, int *y);
bool ui_keyboard(const char *hint, char *out, size_t out_size, bool password);

#endif
