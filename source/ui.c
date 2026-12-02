#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assets_font.h"
#include "assets_pieces.h"

static C3D_RenderTarget *g_top;
static C3D_RenderTarget *g_bottom;
static C2D_SpriteSheet g_piece_sheet;
static C2D_SpriteSheet g_font_sheet;
static C2D_Image g_piece_images[12];
static Tex3DS_SubTexture g_piece_sub[12];
static C2D_Image g_font_images[256];
static Tex3DS_SubTexture g_font_sub[256];
static int g_font_count;
static bool g_ready;
static float g_depth_offset;

static const int piece_order[6] = {
    PIECE_KING, PIECE_QUEEN, PIECE_ROOK, PIECE_BISHOP, PIECE_KNIGHT, PIECE_PAWN
};

static void build_subtexture(Tex3DS_SubTexture *sub, int x, int y, int w, int h,
                             int atlas_w, int atlas_h) {
    sub->width = (u16)w;
    sub->height = (u16)h;
    sub->left = (float)x / (float)atlas_w;
    sub->right = (float)(x + w) / (float)atlas_w;
    sub->top = 1.0f - (float)y / (float)atlas_h;
    sub->bottom = 1.0f - (float)(y + h) / (float)atlas_h;
}

void ui_init(void) {
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    g_top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    g_bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    g_piece_sheet = C2D_SpriteSheetLoadFromMem(pieces_t3x, pieces_t3x_size);
    g_font_sheet = C2D_SpriteSheetLoadFromMem(font_t3x, font_t3x_size);
    if (!g_piece_sheet || !g_font_sheet) {
        g_ready = false;
        return;
    }

    C2D_Image piece_base = C2D_SpriteSheetGetImage(g_piece_sheet, 0);
    for (int i = 0; i < 12; i++) {
        build_subtexture(&g_piece_sub[i], pieces_rect[i][0], pieces_rect[i][1],
                         pieces_rect[i][2], pieces_rect[i][3], PIECE_ATLAS_W, PIECE_ATLAS_H);
        g_piece_images[i] = piece_base;
        g_piece_images[i].subtex = &g_piece_sub[i];
    }

    C2D_Image font_base = C2D_SpriteSheetGetImage(g_font_sheet, 0);
    g_font_count = (int)(sizeof(font_glyphs) / sizeof(font_glyphs[0]));
    if (g_font_count > 256) g_font_count = 256;
    for (int i = 0; i < g_font_count; i++) {
        const FontGlyphDef *glyph = &font_glyphs[i];
        build_subtexture(&g_font_sub[i], glyph->x, glyph->y, glyph->w, glyph->h,
                         FONT_ATLAS_W, FONT_ATLAS_H);
        g_font_images[i] = font_base;
        g_font_images[i].subtex = &g_font_sub[i];
    }
    g_ready = true;
}

void ui_exit(void) {
    if (g_piece_sheet) C2D_SpriteSheetFree(g_piece_sheet);
    if (g_font_sheet) C2D_SpriteSheetFree(g_font_sheet);
    g_piece_sheet = NULL;
    g_font_sheet = NULL;
    C2D_Fini();
    C3D_Fini();
    gfxExit();
}

bool ui_ready(void) {
    return g_ready;
}

void ui_frame_begin(void) {
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
}

void ui_frame_end(void) {
    C3D_FrameEnd(0);
}

void ui_scene_top(void) {
    C2D_TargetClear(g_top, UI_BG);
    C2D_SceneBegin(g_top);
}

void ui_scene_bottom(void) {
    C2D_TargetClear(g_bottom, UI_BG);
    C2D_SceneBegin(g_bottom);
}

void ui_depth_offset(float offset) {
    g_depth_offset = offset;
}

void ui_rect(float x, float y, float w, float h, u32 color) {
    C2D_DrawRectSolid(x, y, 0.5f + g_depth_offset, w, h, color);
}

void ui_border(float x, float y, float w, float h, float thickness, u32 color) {
    ui_rect(x, y, w, thickness, color);
    ui_rect(x, y + h - thickness, w, thickness, color);
    ui_rect(x, y, thickness, h, color);
    ui_rect(x + w - thickness, y, thickness, h, color);
}

void ui_hline(float x, float y, float w, u32 color) {
    ui_rect(x, y, w, 1.0f, color);
}

void ui_dot(float x, float y, float radius, u32 color) {
    C2D_DrawCircleSolid(x, y, 0.55f + g_depth_offset, radius, color);
}

static uint32_t utf8_next(const char **text) {
    const unsigned char *s = (const unsigned char *)*text;
    if (!s || !*s) return 0;
    uint32_t cp;
    if (s[0] < 0x80) {
        cp = s[0];
        *text += 1;
    } else if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        cp = ((uint32_t)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        *text += 2;
    } else if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        cp = ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        *text += 3;
    } else if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 &&
               (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        cp = ((uint32_t)(s[0] & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
             ((uint32_t)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        *text += 4;
    } else {
        cp = '?';
        *text += 1;
    }
    return cp;
}

static const FontGlyphDef *find_glyph(uint32_t cp) {
    int lo = 0;
    int hi = g_font_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (font_glyphs[mid].codepoint == cp) return &font_glyphs[mid];
        if (font_glyphs[mid].codepoint < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

float ui_text_scale(float scale) {
    /* On an old 3DS the smallest labels were almost unreadable.  Keep larger
     * headings as designed, but lift every small scale towards ~10 px. */
    if (scale > 0.0f && scale < 0.55f) {
        return scale + (0.55f - scale) * 0.35f;
    }
    return scale;
}

float ui_line_height(void) {
    return FONT_LINE_HEIGHT;
}

float ui_text_width(const char *text, float scale) {
    if (!text) return 0.0f;
    scale = ui_text_scale(scale);
    float x = 0.0f;
    float max_width = 0.0f;
    const char *p = text;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        if (cp == '\n') {
            if (x > max_width) max_width = x;
            x = 0.0f;
            continue;
        }
        const FontGlyphDef *glyph = find_glyph(cp);
        if (glyph) x += glyph->advance * scale;
        else x += 7.0f * scale;
    }
    return x > max_width ? x : max_width;
}

float ui_text(const char *text, float x, float y, float scale, u32 color) {
    if (!text || !g_ready) return 0.0f;
    scale = ui_text_scale(scale);
    float start_x = x;
    float pen_x = x;
    float pen_y = y;
    float max_width = 0.0f;
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, color, 1.0f);
    const char *p = text;
    while (*p) {
        uint32_t cp = utf8_next(&p);
        if (cp == '\n') {
            if (pen_x - start_x > max_width) max_width = pen_x - start_x;
            pen_x = start_x;
            pen_y += FONT_LINE_HEIGHT * scale;
            continue;
        }
        const FontGlyphDef *glyph = find_glyph(cp);
        if (!glyph) {
            pen_x += 7.0f * scale;
            continue;
        }
        if (glyph->w > 0 && glyph->h > 0) {
            int index = (int)(glyph - font_glyphs);
            C2D_DrawImageAt(g_font_images[index],
                            pen_x + glyph->bearing_x * scale,
                            pen_y + glyph->bearing_y * scale,
                            0.6f + g_depth_offset, &tint, scale, scale);
        }
        pen_x += glyph->advance * scale;
    }
    if (pen_x - start_x > max_width) max_width = pen_x - start_x;
    return max_width;
}

void ui_text_centered(const char *text, float center_x, float y, float scale, u32 color) {
    float width = ui_text_width(text, scale);
    ui_text(text, center_x - width / 2.0f, y, scale, color);
}

void ui_text_right(const char *text, float right_x, float y, float scale, u32 color) {
    float width = ui_text_width(text, scale);
    ui_text(text, right_x - width, y, scale, color);
}

static int piece_index(int piece) {
    if (!piece) return -1;
    int type = PIECE_TYPE(piece);
    int index = 5;
    for (int i = 0; i < 6; i++) {
        if (piece_order[i] == type) {
            index = i;
            break;
        }
    }
    return index + (PIECE_COLOR(piece) == COLOR_BLACK ? 6 : 0);
}

void ui_draw_piece_index(int index, float x, float y, float size) {
    if (index < 0 || index >= 12 || !g_ready) return;
    float scale = size / 64.0f;
    C2D_DrawImageAt(g_piece_images[index], x, y, 0.55f + g_depth_offset, NULL, scale, scale);
}

void ui_draw_piece(int piece, float x, float y, float size) {
    ui_draw_piece_index(piece_index(piece), x, y, size);
}

static int display_square(int row, int col, int orientation) {
    int file = orientation ? 7 - col : col;
    int rank = orientation ? row : 7 - row;
    return rank * 8 + file;
}

void ui_draw_board(const ChessBoard *board, int orientation, float x, float y, float square,
                   int cursor, int selected, int last_from, int last_to,
                   const ChessMove *legal, int legal_count) {
    if (!board) return;
    int check_square = -1;
    if (chess_in_check(board, board->turn)) check_square = chess_king_square(board, board->turn);

    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 8; col++) {
            int sq = display_square(row, col, orientation);
            float sx = x + col * square;
            float sy = y + row * square;
            bool light = ((sq & 7) + (sq >> 3)) & 1;
            ui_rect(sx, sy, square, square, light ? UI_LIGHT_SQ : UI_DARK_SQ);
            if (sq == last_from || sq == last_to) {
                ui_rect(sx, sy, square, square, C2D_Color32(246, 246, 105, 90));
            }
            if (sq == selected) {
                ui_rect(sx, sy, square, square, C2D_Color32(122, 204, 94, 110));
            }
            if (sq == check_square) {
                ui_rect(sx, sy, square, square, C2D_Color32(224, 91, 91, 120));
            }
        }
    }

    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 8; col++) {
            int sq = display_square(row, col, orientation);
            int piece = board->squares[sq];
            if (piece) {
                float inset = square * 0.06f;
                ui_draw_piece(piece, x + col * square + inset, y + row * square + inset,
                              square - inset * 2.0f);
            }
        }
    }

    if (legal && selected >= 0) {
        for (int i = 0; i < legal_count; i++) {
            if (legal[i].from != selected) continue;
            int target = legal[i].to;
            int file = target & 7;
            int rank = target >> 3;
            int col = orientation ? 7 - file : file;
            int row = orientation ? rank : 7 - rank;
            float cx = x + col * square + square * 0.5f;
            float cy = y + row * square + square * 0.5f;
            ui_dot(cx, cy, square * 0.12f, C2D_Color32(20, 24, 20, 120));
        }
    }

    if (cursor >= 0 && cursor < 64) {
        int file = cursor & 7;
        int rank = cursor >> 3;
        int col = orientation ? 7 - file : file;
        int row = orientation ? rank : 7 - rank;
        ui_border(x + col * square + 1.0f, y + row * square + 1.0f,
                  square - 2.0f, square - 2.0f, 2.0f, UI_TEXT);
    }
    if (selected >= 0 && selected < 64) {
        int file = selected & 7;
        int rank = selected >> 3;
        int col = orientation ? 7 - file : file;
        int row = orientation ? rank : 7 - rank;
        ui_border(x + col * square + 1.0f, y + row * square + 1.0f,
                  square - 2.0f, square - 2.0f, 2.5f, UI_ACCENT);
    }
}

void ui_draw_mini_board(float x, float y, float square) {
    ChessBoard board;
    chess_init(&board);
    ui_draw_board(&board, 0, x, y, square, -1, -1, -1, -1, NULL, 0);
}

bool ui_touch(int *x, int *y) {
    if (!(hidKeysHeld() & KEY_TOUCH)) return false;
    touchPosition touch;
    hidTouchRead(&touch);
    if (x) *x = touch.px;
    if (y) *y = touch.py;
    return true;
}

bool ui_keyboard(const char *hint, char *out, size_t out_size, bool password) {
    if (!out || out_size < 2) return false;
    out[0] = '\0';
    SwkbdState keyboard;
    swkbdInit(&keyboard, SWKBD_TYPE_NORMAL, 2, (int)out_size - 1);
    swkbdSetHintText(&keyboard, hint ? hint : "");
    swkbdSetValidation(&keyboard, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    if (password) swkbdSetPasswordMode(&keyboard, SWKBD_PASSWORD_HIDE_DELAY);
    swkbdSetFeatures(&keyboard, SWKBD_PREDICTIVE_INPUT);
    SwkbdButton button = swkbdInputText(&keyboard, out, out_size);
    return button == SWKBD_BUTTON_RIGHT || button == SWKBD_BUTTON_CONFIRM;
}
