#ifndef LICHESS_H
#define LICHESS_H

#include <stdbool.h>
#include <stddef.h>

#include "net.h"

#define LICHESS_MAX_CHALLENGES 8

typedef struct {
    char id[40];
    char username[40];
    int rating_bullet;
    int rating_blitz;
    int rating_rapid;
} LichessAccount;

typedef struct {
    char id[16];
    char name[48];
    char username[40];
    int rating;
    char time_control[24];
    char speed[24];
    char variant[32];
    bool rated;
    bool incoming;
    bool online;
    char color[12];
    char url[96];
} LichessChallenge;

typedef struct {
    char id[16];
    char initial_fen[160];
    char moves[8192];
    int wtime;
    int btime;
    int winc;
    int binc;
    char status[32];
    char winner[8];
    bool wdraw;
    bool bdraw;
    int my_color; /* 0 white, 1 black, -1 unknown */
    bool rated;
    char speed[24];
    char variant[32];
    char white_name[48];
    char black_name[48];
    char white_id[40];
    char black_id[40];
    int white_rating;
    int black_rating;
    char last_move[8];
} LichessGame;

enum {
    LICHESS_EVENT_NONE = 0,
    LICHESS_EVENT_CHALLENGE,
    LICHESS_EVENT_CHALLENGE_CANCELED,
    LICHESS_EVENT_CHALLENGE_DECLINED,
    LICHESS_EVENT_GAME_START,
    LICHESS_EVENT_GAME_FINISH
};

typedef struct {
    int type;
    char game_id[16];
    int color; /* 0 white, 1 black, -1 unknown */
    char opponent[48];
    int opponent_rating;
    bool rated;
    char speed[24];
    LichessChallenge challenge;
} LichessEvent;

bool lichess_account_get(LichessAccount *account, char *error, size_t error_size);
NdjsonStream *lichess_event_stream(void);
NdjsonStream *lichess_game_stream(const char *game_id);

NdjsonStream *lichess_seek_start(bool rated, int minutes, int increment);
NdjsonStream *lichess_challenge_create(const char *username, int limit_seconds,
                                       int increment, bool rated);
bool lichess_challenge_accept(const char *challenge_id, char *error, size_t error_size);
bool lichess_challenge_decline(const char *challenge_id, char *error, size_t error_size);
bool lichess_challenge_ai(int level, int limit_seconds, int increment,
                          char *game_id, size_t game_id_size, int *my_color,
                          char *error, size_t error_size);

bool lichess_move(const char *game_id, const char *uci, char *error, size_t error_size);
bool lichess_move_start(const char *game_id, const char *uci);
bool lichess_resign(const char *game_id, char *error, size_t error_size);
bool lichess_abort(const char *game_id, char *error, size_t error_size);
bool lichess_draw(const char *game_id, bool accept, char *error, size_t error_size);

bool lichess_parse_event(const char *json, const char *my_id, LichessEvent *event);
bool lichess_parse_game_full(const char *json, const char *my_id, int fallback_color,
                             LichessGame *game);
bool lichess_parse_game_state(const char *json, LichessGame *game);

#endif
