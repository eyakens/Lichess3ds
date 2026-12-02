#ifndef CHESS_H
#define CHESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define COLOR_WHITE 0
#define COLOR_BLACK 1

enum {
    PIECE_EMPTY = 0,
    PIECE_PAWN = 1,
    PIECE_KNIGHT = 2,
    PIECE_BISHOP = 3,
    PIECE_ROOK = 4,
    PIECE_QUEEN = 5,
    PIECE_KING = 6
};

#define PIECE_MAKE(color, type) (((color) << 3) | (type))
#define PIECE_COLOR(piece) ((piece) >> 3)
#define PIECE_TYPE(piece) ((piece) & 7)
#define PIECE_IS(color, type, piece) ((piece) == PIECE_MAKE((color), (type)))

enum {
    CASTLE_WHITE_KING = 1,
    CASTLE_WHITE_QUEEN = 2,
    CASTLE_BLACK_KING = 4,
    CASTLE_BLACK_QUEEN = 8
};

enum {
    MOVE_FLAG_NONE = 0,
    MOVE_FLAG_EN_PASSANT = 1,
    MOVE_FLAG_CASTLE = 2,
    MOVE_FLAG_DOUBLE_PAWN = 4
};

typedef struct {
    uint8_t squares[64]; /* a1 = 0, b1 = 1, ... h8 = 63 */
    uint8_t turn;        /* COLOR_WHITE / COLOR_BLACK */
    uint8_t castling;
    int8_t ep_square;    /* -1 when unavailable */
    uint16_t halfmove;
    uint16_t fullmove;
} ChessBoard;

typedef struct {
    uint8_t from;
    uint8_t to;
    uint8_t promotion; /* PIECE_KNIGHT..PIECE_QUEEN, or 0 */
    uint8_t flags;
} ChessMove;

void chess_init(ChessBoard *board);
bool chess_from_fen(ChessBoard *board, const char *fen);
void chess_to_fen(const ChessBoard *board, char *out, size_t out_size);

int chess_legal_moves(const ChessBoard *board, ChessMove *moves, int max_moves);
bool chess_move_is_legal(const ChessBoard *board, ChessMove move);
bool chess_make_move(ChessBoard *board, ChessMove move);

bool chess_apply_uci(ChessBoard *board, const char *uci);
bool chess_apply_uci_force(ChessBoard *board, const char *uci);

bool chess_in_check(const ChessBoard *board, int color);
bool chess_square_attacked(const ChessBoard *board, int square, int by_color);
int chess_king_square(const ChessBoard *board, int color);

int chess_parse_square(const char *text);
void chess_square_name(int square, char out[3]);
const char *chess_move_uci(ChessMove move, char out[6]);

#endif
