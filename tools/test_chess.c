#include "../source/chess.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static uint64_t perft(ChessBoard *board, int depth) {
    if (depth == 0) return 1;
    ChessMove moves[256];
    int count = chess_legal_moves(board, moves, 256);
    if (depth == 1) return (uint64_t)count;
    uint64_t nodes = 0;
    for (int i = 0; i < count; i++) {
        ChessBoard copy = *board;
        chess_make_move(&copy, moves[i]);
        nodes += perft(&copy, depth - 1);
    }
    return nodes;
}

static int check_position(const char *name, const char *fen, const uint64_t *expected, int depth) {
    ChessBoard board;
    if (!chess_from_fen(&board, fen)) {
        printf("FAIL %s: bad FEN\n", name);
        return 1;
    }
    int failures = 0;
    for (int d = 1; d <= depth; d++) {
        uint64_t got = perft(&board, d);
        printf("%s depth %d: %" PRIu64 " (expected %" PRIu64 ")%s\n",
               name, d, got, expected[d - 1], got == expected[d - 1] ? "" : "  <-- FAIL");
        if (got != expected[d - 1]) failures++;
    }
    return failures;
}

int main(void) {
    const uint64_t start[] = {20, 400, 8902, 197281};
    const uint64_t kiwipete[] = {48, 2039, 97862};
    const uint64_t pos3[] = {14, 191, 2812, 43238};
    const uint64_t pos4[] = {6, 264, 9467};
    const uint64_t pos5[] = {44, 1486, 62379};

    int failures = 0;
    failures += check_position("startpos", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", start, 4);
    failures += check_position("kiwipete", "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", kiwipete, 3);
    failures += check_position("pos3", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", pos3, 4);
    failures += check_position("pos4", "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", pos4, 3);
    failures += check_position("pos5", "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", pos5, 3);

    ChessBoard board;
    chess_init(&board);
    char fen[128];
    chess_to_fen(&board, fen, sizeof(fen));
    printf("start FEN: %s\n", fen);

    const char *moves[] = {"e2e4", "e7e5", "g1f3", "b8c6", "f1b5", "a7a6", "b5a4", "g8f6", "e1g1"};
    for (int i = 0; i < 9; i++) {
        if (!chess_apply_uci(&board, moves[i])) {
            printf("FAIL apply %s\n", moves[i]);
            failures++;
        }
    }
    chess_to_fen(&board, fen, sizeof(fen));
    printf("after opening FEN: %s\n", fen);
    if (strcmp(fen, "r1bqkb1r/1ppp1ppp/p1n2n2/4p3/B3P3/5N2/PPPP1PPP/RNBQ1RK1 b kq - 3 5") != 0) {
        printf("FAIL opening FEN mismatch\n");
        failures++;
    }

    printf(failures ? "FAILURES: %d\n" : "ALL TESTS PASSED\n", failures);
    return failures ? 1 : 0;
}
