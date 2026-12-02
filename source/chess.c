#include "chess.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const int knight_df[8] = {1, 2, 2, 1, -1, -2, -2, -1};
static const int knight_dr[8] = {2, 1, -1, -2, -2, -1, 1, 2};
static const int king_df[8] = {1, 1, 0, -1, -1, -1, 0, 1};
static const int king_dr[8] = {0, 1, 1, 1, 0, -1, -1, -1};
static const int bishop_df[4] = {1, 1, -1, -1};
static const int bishop_dr[4] = {1, -1, 1, -1};
static const int rook_df[4] = {1, 0, -1, 0};
static const int rook_dr[4] = {0, 1, 0, -1};

static int file_of(int square) { return square & 7; }
static int rank_of(int square) { return square >> 3; }
static int on_board(int file, int rank) {
    return file >= 0 && file < 8 && rank >= 0 && rank < 8;
}
static int square_of(int file, int rank) { return rank * 8 + file; }

void chess_init(ChessBoard *board) {
    memset(board, 0, sizeof(*board));
    chess_from_fen(board, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

bool chess_from_fen(ChessBoard *board, const char *fen) {
    if (!board || !fen) return false;
    memset(board, 0, sizeof(*board));
    board->ep_square = -1;
    board->halfmove = 0;
    board->fullmove = 1;

    int rank = 7;
    int file = 0;
    const char *p = fen;
    while (*p && *p != ' ') {
        char c = *p++;
        if (c == '/') {
            if (file != 8 || rank <= 0) return false;
            rank--;
            file = 0;
        } else if (c >= '1' && c <= '8') {
            file += c - '0';
            if (file > 8) return false;
        } else {
            int color = (c >= 'a' && c <= 'z') ? COLOR_BLACK : COLOR_WHITE;
            int type = 0;
            switch (c | 0x20) {
                case 'p': type = PIECE_PAWN; break;
                case 'n': type = PIECE_KNIGHT; break;
                case 'b': type = PIECE_BISHOP; break;
                case 'r': type = PIECE_ROOK; break;
                case 'q': type = PIECE_QUEEN; break;
                case 'k': type = PIECE_KING; break;
                default: return false;
            }
            if (file >= 8 || rank < 0) return false;
            board->squares[square_of(file, rank)] = PIECE_MAKE(color, type);
            file++;
        }
    }
    if (file != 8 || rank != 0) return false;
    while (*p == ' ') p++;

    if (*p == 'w' || *p == 'b') {
        board->turn = (*p == 'w') ? COLOR_WHITE : COLOR_BLACK;
        p++;
    } else {
        return false;
    }
    while (*p == ' ') p++;

    if (*p == '-') {
        p++;
    } else {
        while (*p && *p != ' ') {
            switch (*p) {
                case 'K': board->castling |= CASTLE_WHITE_KING; break;
                case 'Q': board->castling |= CASTLE_WHITE_QUEEN; break;
                case 'k': board->castling |= CASTLE_BLACK_KING; break;
                case 'q': board->castling |= CASTLE_BLACK_QUEEN; break;
                default: return false;
            }
            p++;
        }
    }
    while (*p == ' ') p++;

    if (*p == '-') {
        board->ep_square = -1;
        p++;
    } else {
        if (p[0] >= 'a' && p[0] <= 'h' && p[1] >= '1' && p[1] <= '8') {
            board->ep_square = (int8_t)chess_parse_square(p);
            p += 2;
        } else {
            return false;
        }
    }
    while (*p == ' ') p++;

    if (*p >= '0' && *p <= '9') {
        board->halfmove = (uint16_t)strtoul(p, (char **)&p, 10);
    }
    while (*p == ' ') p++;
    if (*p >= '0' && *p <= '9') {
        board->fullmove = (uint16_t)strtoul(p, (char **)&p, 10);
    }
    if (board->fullmove == 0) board->fullmove = 1;
    return true;
}

void chess_to_fen(const ChessBoard *board, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    size_t pos = 0;
    for (int rank = 7; rank >= 0; rank--) {
        int empty = 0;
        for (int file = 0; file < 8; file++) {
            int piece = board->squares[square_of(file, rank)];
            if (!piece) {
                empty++;
                continue;
            }
            if (empty) {
                if (pos + 1 < out_size) out[pos++] = (char)('0' + empty);
                empty = 0;
            }
            char c = '?';
            switch (PIECE_TYPE(piece)) {
                case PIECE_PAWN: c = 'p'; break;
                case PIECE_KNIGHT: c = 'n'; break;
                case PIECE_BISHOP: c = 'b'; break;
                case PIECE_ROOK: c = 'r'; break;
                case PIECE_QUEEN: c = 'q'; break;
                case PIECE_KING: c = 'k'; break;
            }
            if (PIECE_COLOR(piece) == COLOR_WHITE) c = (char)(c - 'a' + 'A');
            if (pos + 1 < out_size) out[pos++] = c;
        }
        if (empty && pos + 1 < out_size) out[pos++] = (char)('0' + empty);
        if (rank > 0 && pos + 1 < out_size) out[pos++] = '/';
    }
    if (pos + 1 < out_size) out[pos++] = ' ';
    if (pos + 1 < out_size) out[pos++] = board->turn == COLOR_WHITE ? 'w' : 'b';
    if (pos + 1 < out_size) out[pos++] = ' ';
    if (board->castling == 0) {
        if (pos + 1 < out_size) out[pos++] = '-';
    } else {
        if ((board->castling & CASTLE_WHITE_KING) && pos + 1 < out_size) out[pos++] = 'K';
        if ((board->castling & CASTLE_WHITE_QUEEN) && pos + 1 < out_size) out[pos++] = 'Q';
        if ((board->castling & CASTLE_BLACK_KING) && pos + 1 < out_size) out[pos++] = 'k';
        if ((board->castling & CASTLE_BLACK_QUEEN) && pos + 1 < out_size) out[pos++] = 'q';
    }
    if (pos + 1 < out_size) out[pos++] = ' ';
    if (board->ep_square >= 0) {
        char name[3];
        chess_square_name(board->ep_square, name);
        if (pos + 1 < out_size) out[pos++] = name[0];
        if (pos + 1 < out_size) out[pos++] = name[1];
    } else {
        if (pos + 1 < out_size) out[pos++] = '-';
    }
    char tail[32];
    int n = snprintf(tail, sizeof(tail), " %u %u", board->halfmove, board->fullmove);
    if (n > 0 && pos + (size_t)n < out_size) {
        memcpy(out + pos, tail, (size_t)n);
        pos += (size_t)n;
    }
    out[pos < out_size ? pos : out_size - 1] = '\0';
}

int chess_parse_square(const char *text) {
    if (!text || text[0] < 'a' || text[0] > 'h' || text[1] < '1' || text[1] > '8') return -1;
    return square_of(text[0] - 'a', text[1] - '1');
}

void chess_square_name(int square, char out[3]) {
    if (square < 0 || square > 63) {
        out[0] = '-';
        out[1] = '-';
        out[2] = '\0';
        return;
    }
    out[0] = (char)('a' + file_of(square));
    out[1] = (char)('1' + rank_of(square));
    out[2] = '\0';
}

const char *chess_move_uci(ChessMove move, char out[6]) {
    chess_square_name(move.from, out);
    char to[3];
    chess_square_name(move.to, to);
    out[2] = to[0];
    out[3] = to[1];
    int pos = 4;
    if (move.promotion) {
        const char *promo = "nbrq";
        out[pos++] = promo[(move.promotion - PIECE_KNIGHT) & 3];
    }
    out[pos] = '\0';
    return out;
}

bool chess_square_attacked(const ChessBoard *board, int square, int by_color) {
    if (!board || square < 0 || square > 63) return false;
    int file = file_of(square);
    int rank = rank_of(square);

    if (by_color == COLOR_WHITE) {
        if (rank > 0) {
            if (file > 0 && board->squares[square - 9] == PIECE_MAKE(COLOR_WHITE, PIECE_PAWN)) return true;
            if (file < 7 && board->squares[square - 7] == PIECE_MAKE(COLOR_WHITE, PIECE_PAWN)) return true;
        }
    } else {
        if (rank < 7) {
            if (file > 0 && board->squares[square + 7] == PIECE_MAKE(COLOR_BLACK, PIECE_PAWN)) return true;
            if (file < 7 && board->squares[square + 9] == PIECE_MAKE(COLOR_BLACK, PIECE_PAWN)) return true;
        }
    }

    for (int i = 0; i < 8; i++) {
        int f = file + knight_df[i];
        int r = rank + knight_dr[i];
        if (on_board(f, r) && board->squares[square_of(f, r)] == PIECE_MAKE(by_color, PIECE_KNIGHT)) {
            return true;
        }
    }

    for (int i = 0; i < 8; i++) {
        int f = file + king_df[i];
        int r = rank + king_dr[i];
        if (on_board(f, r) && board->squares[square_of(f, r)] == PIECE_MAKE(by_color, PIECE_KING)) {
            return true;
        }
    }

    for (int i = 0; i < 4; i++) {
        int f = file + bishop_df[i];
        int r = rank + bishop_dr[i];
        while (on_board(f, r)) {
            int piece = board->squares[square_of(f, r)];
            if (piece) {
                if (PIECE_COLOR(piece) == by_color) {
                    int type = PIECE_TYPE(piece);
                    if (type == PIECE_BISHOP || type == PIECE_QUEEN) return true;
                }
                break;
            }
            f += bishop_df[i];
            r += bishop_dr[i];
        }
    }

    for (int i = 0; i < 4; i++) {
        int f = file + rook_df[i];
        int r = rank + rook_dr[i];
        while (on_board(f, r)) {
            int piece = board->squares[square_of(f, r)];
            if (piece) {
                if (PIECE_COLOR(piece) == by_color) {
                    int type = PIECE_TYPE(piece);
                    if (type == PIECE_ROOK || type == PIECE_QUEEN) return true;
                }
                break;
            }
            f += rook_df[i];
            r += rook_dr[i];
        }
    }
    return false;
}

int chess_king_square(const ChessBoard *board, int color) {
    int target = PIECE_MAKE(color, PIECE_KING);
    for (int i = 0; i < 64; i++) {
        if (board->squares[i] == target) return i;
    }
    return -1;
}

bool chess_in_check(const ChessBoard *board, int color) {
    int king = chess_king_square(board, color);
    if (king < 0) return false;
    return chess_square_attacked(board, king, color ^ 1);
}

static int add_move(ChessMove *moves, int count, int max, int from, int to, int promotion, int flags) {
    if (count >= max) return count;
    moves[count].from = (uint8_t)from;
    moves[count].to = (uint8_t)to;
    moves[count].promotion = (uint8_t)promotion;
    moves[count].flags = (uint8_t)flags;
    return count + 1;
}

static void make_move_unchecked(ChessBoard *board, ChessMove move) {
    int us = board->turn;
    int them = us ^ 1;
    int piece = board->squares[move.from];
    int type = PIECE_TYPE(piece);
    int captured = board->squares[move.to];

    if (type == PIECE_PAWN && move.to == board->ep_square && file_of(move.to) != file_of(move.from) && captured == 0) {
        int captured_square = move.to + (us == COLOR_WHITE ? -8 : 8);
        board->squares[captured_square] = 0;
        captured = PIECE_MAKE(them, PIECE_PAWN);
    }

    board->squares[move.from] = 0;
    board->squares[move.to] = move.promotion ? PIECE_MAKE(us, move.promotion) : (uint8_t)piece;

    if (type == PIECE_KING && abs((int)move.to - (int)move.from) == 2) {
        if (move.to == 6) {
            board->squares[5] = board->squares[7];
            board->squares[7] = 0;
        } else if (move.to == 2) {
            board->squares[3] = board->squares[0];
            board->squares[0] = 0;
        } else if (move.to == 62) {
            board->squares[61] = board->squares[63];
            board->squares[63] = 0;
        } else if (move.to == 58) {
            board->squares[59] = board->squares[56];
            board->squares[56] = 0;
        }
    }

    if (type == PIECE_KING) {
        board->castling &= (uint8_t)~(us == COLOR_WHITE
            ? (CASTLE_WHITE_KING | CASTLE_WHITE_QUEEN)
            : (CASTLE_BLACK_KING | CASTLE_BLACK_QUEEN));
    }
    if (move.from == 0 || move.to == 0) board->castling &= (uint8_t)~CASTLE_WHITE_QUEEN;
    if (move.from == 7 || move.to == 7) board->castling &= (uint8_t)~CASTLE_WHITE_KING;
    if (move.from == 56 || move.to == 56) board->castling &= (uint8_t)~CASTLE_BLACK_QUEEN;
    if (move.from == 63 || move.to == 63) board->castling &= (uint8_t)~CASTLE_BLACK_KING;

    if (type == PIECE_PAWN && abs((int)move.to - (int)move.from) == 16) {
        board->ep_square = (int8_t)((move.from + move.to) / 2);
    } else {
        board->ep_square = -1;
    }

    if (type == PIECE_PAWN || captured) board->halfmove = 0;
    else board->halfmove++;

    if (us == COLOR_BLACK) board->fullmove++;
    board->turn = (uint8_t)them;
}

int chess_legal_moves(const ChessBoard *board, ChessMove *moves, int max_moves) {
    if (!board || !moves || max_moves <= 0) return 0;
    int us = board->turn;
    int them = us ^ 1;
    int count = 0;

    for (int from = 0; from < 64; from++) {
        int piece = board->squares[from];
        if (!piece || PIECE_COLOR(piece) != us) continue;
        int type = PIECE_TYPE(piece);
        int file = file_of(from);
        int rank = rank_of(from);

        if (type == PIECE_PAWN) {
            int dir = us == COLOR_WHITE ? 8 : -8;
            int start_rank = us == COLOR_WHITE ? 1 : 6;
            int promo_rank = us == COLOR_WHITE ? 7 : 0;
            int one = from + dir;
            if (one >= 0 && one < 64 && board->squares[one] == 0) {
                if (rank_of(one) == promo_rank) {
                    for (int promo = PIECE_KNIGHT; promo <= PIECE_QUEEN; promo++)
                        count = add_move(moves, count, max_moves, from, one, promo, MOVE_FLAG_NONE);
                } else {
                    count = add_move(moves, count, max_moves, from, one, 0, MOVE_FLAG_NONE);
                    if (rank == start_rank) {
                        int two = from + dir * 2;
                        if (board->squares[two] == 0)
                            count = add_move(moves, count, max_moves, from, two, 0, MOVE_FLAG_DOUBLE_PAWN);
                    }
                }
            }
            for (int df = -1; df <= 1; df += 2) {
                int nf = file + df;
                int to = from + dir + df;
                if (!on_board(nf, rank + (us == COLOR_WHITE ? 1 : -1))) continue;
                int target = board->squares[to];
                if (target && PIECE_COLOR(target) == them) {
                    if (rank_of(to) == promo_rank) {
                        for (int promo = PIECE_KNIGHT; promo <= PIECE_QUEEN; promo++)
                            count = add_move(moves, count, max_moves, from, to, promo, MOVE_FLAG_NONE);
                    } else {
                        count = add_move(moves, count, max_moves, from, to, 0, MOVE_FLAG_NONE);
                    }
                } else if (!target && to == board->ep_square) {
                    count = add_move(moves, count, max_moves, from, to, 0, MOVE_FLAG_EN_PASSANT);
                }
            }
        } else if (type == PIECE_KNIGHT || type == PIECE_KING) {
            const int *df = type == PIECE_KNIGHT ? knight_df : king_df;
            const int *dr = type == PIECE_KNIGHT ? knight_dr : king_dr;
            int steps = 8;
            for (int i = 0; i < steps; i++) {
                int f = file + df[i];
                int r = rank + dr[i];
                if (!on_board(f, r)) continue;
                int to = square_of(f, r);
                int target = board->squares[to];
                if (!target || PIECE_COLOR(target) == them)
                    count = add_move(moves, count, max_moves, from, to, 0, MOVE_FLAG_NONE);
            }
            if (type == PIECE_KING) {
                if (us == COLOR_WHITE && from == 4) {
                    if ((board->castling & CASTLE_WHITE_KING) &&
                        board->squares[5] == 0 && board->squares[6] == 0 &&
                        board->squares[7] == PIECE_MAKE(COLOR_WHITE, PIECE_ROOK) &&
                        !chess_square_attacked(board, 4, them) &&
                        !chess_square_attacked(board, 5, them) &&
                        !chess_square_attacked(board, 6, them))
                        count = add_move(moves, count, max_moves, 4, 6, 0, MOVE_FLAG_CASTLE);
                    if ((board->castling & CASTLE_WHITE_QUEEN) &&
                        board->squares[3] == 0 && board->squares[2] == 0 && board->squares[1] == 0 &&
                        board->squares[0] == PIECE_MAKE(COLOR_WHITE, PIECE_ROOK) &&
                        !chess_square_attacked(board, 4, them) &&
                        !chess_square_attacked(board, 3, them) &&
                        !chess_square_attacked(board, 2, them))
                        count = add_move(moves, count, max_moves, 4, 2, 0, MOVE_FLAG_CASTLE);
                } else if (us == COLOR_BLACK && from == 60) {
                    if ((board->castling & CASTLE_BLACK_KING) &&
                        board->squares[61] == 0 && board->squares[62] == 0 &&
                        board->squares[63] == PIECE_MAKE(COLOR_BLACK, PIECE_ROOK) &&
                        !chess_square_attacked(board, 60, them) &&
                        !chess_square_attacked(board, 61, them) &&
                        !chess_square_attacked(board, 62, them))
                        count = add_move(moves, count, max_moves, 60, 62, 0, MOVE_FLAG_CASTLE);
                    if ((board->castling & CASTLE_BLACK_QUEEN) &&
                        board->squares[59] == 0 && board->squares[58] == 0 && board->squares[57] == 0 &&
                        board->squares[56] == PIECE_MAKE(COLOR_BLACK, PIECE_ROOK) &&
                        !chess_square_attacked(board, 60, them) &&
                        !chess_square_attacked(board, 59, them) &&
                        !chess_square_attacked(board, 58, them))
                        count = add_move(moves, count, max_moves, 60, 58, 0, MOVE_FLAG_CASTLE);
                }
            }
        } else {
            const int *df = (type == PIECE_BISHOP || type == PIECE_QUEEN) ? bishop_df : rook_df;
            const int *dr = (type == PIECE_BISHOP || type == PIECE_QUEEN) ? bishop_dr : rook_dr;
            int dirs = (type == PIECE_QUEEN) ? 8 : 4;
            for (int i = 0; i < dirs; i++) {
                int f = file + (i < 4 ? df[i] : rook_df[i - 4]);
                int r = rank + (i < 4 ? dr[i] : rook_dr[i - 4]);
                while (on_board(f, r)) {
                    int to = square_of(f, r);
                    int target = board->squares[to];
                    if (!target) {
                        count = add_move(moves, count, max_moves, from, to, 0, MOVE_FLAG_NONE);
                    } else {
                        if (PIECE_COLOR(target) == them)
                            count = add_move(moves, count, max_moves, from, to, 0, MOVE_FLAG_NONE);
                        break;
                    }
                    f += (i < 4 ? df[i] : rook_df[i - 4]);
                    r += (i < 4 ? dr[i] : rook_dr[i - 4]);
                }
            }
        }
    }

    int legal = 0;
    for (int i = 0; i < count; i++) {
        ChessBoard copy = *board;
        make_move_unchecked(&copy, moves[i]);
        if (!chess_in_check(&copy, us)) {
            moves[legal++] = moves[i];
        }
    }
    return legal;
}

bool chess_move_is_legal(const ChessBoard *board, ChessMove move) {
    ChessMove legal[256];
    int count = chess_legal_moves(board, legal, 256);
    for (int i = 0; i < count; i++) {
        if (legal[i].from == move.from && legal[i].to == move.to &&
            (move.promotion == 0 || legal[i].promotion == move.promotion)) {
            return true;
        }
    }
    return false;
}

bool chess_make_move(ChessBoard *board, ChessMove move) {
    if (!board) return false;
    ChessBoard copy = *board;
    make_move_unchecked(&copy, move);
    if (chess_in_check(&copy, board->turn)) return false;
    *board = copy;
    return true;
}

bool chess_apply_uci(ChessBoard *board, const char *uci) {
    if (!board || !uci || strlen(uci) < 4) return false;
    int from = chess_parse_square(uci);
    int to = chess_parse_square(uci + 2);
    if (from < 0 || to < 0) return false;
    int promotion = 0;
    if (uci[4]) {
        switch (uci[4] | 0x20) {
            case 'n': promotion = PIECE_KNIGHT; break;
            case 'b': promotion = PIECE_BISHOP; break;
            case 'r': promotion = PIECE_ROOK; break;
            case 'q': promotion = PIECE_QUEEN; break;
            default: return false;
        }
    }
    ChessMove moves[256];
    int count = chess_legal_moves(board, moves, 256);
    for (int i = 0; i < count; i++) {
        if (moves[i].from == from && moves[i].to == to) {
            if (moves[i].promotion) {
                if (promotion == 0) promotion = PIECE_QUEEN;
                if (moves[i].promotion != promotion) continue;
            }
            return chess_make_move(board, moves[i]);
        }
    }
    return false;
}

bool chess_apply_uci_force(ChessBoard *board, const char *uci) {
    if (!board || !uci || strlen(uci) < 4) return false;
    int from = chess_parse_square(uci);
    int to = chess_parse_square(uci + 2);
    if (from < 0 || to < 0) return false;
    int piece = board->squares[from];
    if (!piece) return false;
    int type = PIECE_TYPE(piece);
    int promotion = 0;
    if (uci[4]) {
        switch (uci[4] | 0x20) {
            case 'n': promotion = PIECE_KNIGHT; break;
            case 'b': promotion = PIECE_BISHOP; break;
            case 'r': promotion = PIECE_ROOK; break;
            case 'q': promotion = PIECE_QUEEN; break;
        }
    }
    if (type == PIECE_PAWN && (rank_of(to) == 0 || rank_of(to) == 7) && promotion == 0) {
        promotion = PIECE_QUEEN;
    }
    ChessMove move;
    move.from = (uint8_t)from;
    move.to = (uint8_t)to;
    move.promotion = (uint8_t)promotion;
    move.flags = MOVE_FLAG_NONE;
    if (type == PIECE_KING && abs(to - from) == 2) move.flags |= MOVE_FLAG_CASTLE;
    if (type == PIECE_PAWN && abs(to - from) == 16) move.flags |= MOVE_FLAG_DOUBLE_PAWN;
    if (type == PIECE_PAWN && file_of(to) != file_of(from) && board->squares[to] == 0)
        move.flags |= MOVE_FLAG_EN_PASSANT;
    make_move_unchecked(board, move);
    return true;
}
