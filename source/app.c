#include "app.h"

#include <3ds.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "chess.h"
#include "i18n.h"
#include "lichess.h"
#include "net.h"
#include "ui.h"
#include "vendor/cJSON.h"

#define TOKEN_DIR "sdmc:/3ds/lichess3ds"
#define TOKEN_PATH TOKEN_DIR "/token.txt"
#define TOKEN_MAX 160
#define LINE_MAX 16384
#define PI_F 3.14159265f
#define APP_VERSION "1.0"

#define TOP_W 400.0f
#define BOTTOM_W 320.0f
#define BOARD_TOP_X 6.0f
#define BOARD_TOP_Y 8.0f
#define BOARD_TOP_SQ 28.0f
#define BOARD_BOTTOM_X 6.0f
#define BOARD_BOTTOM_Y 10.0f
#define BOARD_BOTTOM_SQ 27.5f
#define OVERLAY_DEPTH 0.2f
#define OVERLAY_BG C2D_Color32(8, 10, 15, 255)
#define UI_ON_ACCENT C2D_Color32(12, 24, 10, 255)
#define UI_ON_GOLD C2D_Color32(35, 27, 8, 255)

typedef enum {
    SCREEN_LOGIN = 0,
    SCREEN_LOBBY,
    SCREEN_QUICK,
    SCREEN_CHALLENGE,
    SCREEN_AI,
    SCREEN_INCOMING,
    SCREEN_WAITING,
    SCREEN_GAME
} Screen;

typedef enum {
    LOGIN_IDLE = 0,
    LOGIN_VALIDATING,
    LOGIN_ERROR
} LoginState;

typedef enum {
    WAIT_MODE_NONE = 0,
    WAIT_MODE_SEEK,
    WAIT_MODE_CHALLENGE,
    WAIT_MODE_ACCEPT
} WaitType;

typedef struct {
    const char *clock;
    const char *name;
    int minutes;
    int increment;
    int limit;
} TimeOption;

typedef struct {
    bool active;
    bool loading;
    bool over;
    bool send_queued;
    bool move_request_active;
    bool pending;
    bool action_pending;
    bool event_finished;
    bool promo_active;
    int confirm;
    int my_color;
    int fallback_color;
    char id[16];
    char fallback_opponent[48];
    int fallback_rating;
    LichessGame info;
    ChessBoard board;
    ChessMove legal[256];
    int legal_count;
    int selected;
    int cursor;
    int orientation;
    int last_from;
    int last_to;
    int move_count;
    int pending_ply;
    char pending_uci[8];
    ChessMove send_move;
    u64 pending_since;
    u64 action_since;
    u64 clock_base;
    int clock_w;
    int clock_b;
    bool clock_ok;
    NdjsonStream *stream;
    u64 retry_at;
    int retries;
    char error[160];
    u64 event_finished_at;
} Game;

static const TimeOption QUICK_TIMES[] = {
    {"10+0", S("Рапид", "Rapid", "Рапід"), 10, 0, 600},
    {"10+5", S("Рапид", "Rapid", "Рапід"), 10, 5, 600},
    {"15+10", S("Рапид", "Rapid", "Рапід"), 15, 10, 900},
    {"30+0", S("Классика", "Classical", "Класика"), 30, 0, 1800},
    {"30+20", S("Классика", "Classical", "Класика"), 30, 20, 1800},
    {"60+0", S("Классика", "Classical", "Класика"), 60, 0, 3600},
};

static const TimeOption FRIEND_TIMES[] = {
    {"3+0", S("Блиц", "Blitz", "Бліц"), 3, 0, 180},
    {"5+3", S("Блиц", "Blitz", "Бліц"), 5, 3, 300},
    {"10+0", S("Рапид", "Rapid", "Рапід"), 10, 0, 600},
    {"10+5", S("Рапид", "Rapid", "Рапід"), 10, 5, 600},
    {"15+10", S("Рапид", "Rapid", "Рапід"), 15, 10, 900},
    {"30+0", S("Классика", "Classical", "Класика"), 30, 0, 1800},
};

static const TimeOption AI_TIMES[] = {
    {"3+0", S("Блиц", "Blitz", "Бліц"), 3, 0, 180},
    {"5+3", S("Блиц", "Blitz", "Бліц"), 5, 3, 300},
    {"10+0", S("Рапид", "Rapid", "Рапід"), 10, 0, 600},
    {"15+10", S("Рапид", "Rapid", "Рапід"), 15, 10, 900},
};

#define QUICK_COUNT ((int)(sizeof(QUICK_TIMES) / sizeof(QUICK_TIMES[0])))
#define FRIEND_COUNT ((int)(sizeof(FRIEND_TIMES) / sizeof(FRIEND_TIMES[0])))
#define AI_COUNT ((int)(sizeof(AI_TIMES) / sizeof(AI_TIMES[0])))

static Screen g_screen = SCREEN_LOGIN;
static bool g_exit;
static u64 g_now;
static char g_toast[192];
static u64 g_toast_until;

static char g_token[TOKEN_MAX];
static bool g_have_token;
static LichessAccount g_account;
static LoginState g_login_state;
static char g_login_error[192];
static u64 g_login_try_at;

static NdjsonStream *g_events;
static u64 g_event_retry_at;
static int g_event_retries;
static char g_event_error[160];

static LichessChallenge g_challenges[LICHESS_MAX_CHALLENGES];
static int g_challenge_count;
static int g_challenge_selected;

static int g_lobby_selected;
static int g_quick_selected;
static int g_friend_selected;
static int g_ai_selected;
static int g_ai_level = 1;
static bool g_quick_rated = true;
static bool g_friend_rated = true;
static char g_friend_user[40];
static bool g_logout_confirm;

static WaitType g_wait_type;
static NdjsonStream *g_wait_stream;
static char g_wait_target[48];
static char g_wait_detail[112];
static char g_wait_message[128];
static char g_wait_error[192];
static u64 g_wait_started;
static bool g_wait_stream_closed;
static u64 g_wait_closed_at;
static bool g_wait_done_accepted;
static char g_wait_challenge_id[16];

static Game g_game;
static LichessGame g_parsed_game;
static char g_line[LINE_MAX];

static void toast(const char *fmt, ...);
static void events_open(void);
static void events_close(void);
static void events_poll(void);
static void handle_event_line(const char *line);
static void auth_lost(const char *message);
static void login_start_validate(void);
static void wait_close_stream(void);
static void wait_start(WaitType type, NdjsonStream *stream, const char *target,
                       const char *message, const char *detail);
static void wait_fail(const char *fmt, ...);
static void wait_cancel_to_lobby(bool silent);
static void game_begin(const char *id, int color, const char *opponent, int rating);
static void game_stop_stream(void);
static void game_cancel_move_request(void);
static int game_rebuild_board(void);
static void game_apply_info(void);
static void game_to_lobby(void);
static bool game_draw_offer_mine(void);
static bool game_draw_offer_theirs(void);
static void challenge_add(const LichessChallenge *challenge);
static void challenge_remove(const char *id);
static bool challenge_supported(const LichessChallenge *challenge);

static u64 now_ms(void) {
    return osGetTime();
}

static int clamp_int(int value, int low, int high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static void trim(char *text) {
    if (!text) return;
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == '\r' ||
                       text[len - 1] == ' ' || text[len - 1] == '\t')) {
        text[--len] = '\0';
    }
    size_t start = 0;
    while (text[start] == ' ' || text[start] == '\t' || text[start] == '\n' ||
           text[start] == '\r') {
        start++;
    }
    if (start > 0) memmove(text, text + start, strlen(text + start) + 1);
}

static void append_str(char *out, size_t out_size, const char *text) {
    if (!out || out_size == 0 || !text) return;
    size_t len = strlen(out);
    if (len >= out_size - 1) return;
    snprintf(out + len, out_size - len, "%s", text);
}

static void ellipsize(const char *source, char *out, size_t out_size, float scale,
                      float max_width) {
    if (!out || out_size == 0) return;
    if (!source) source = "";
    snprintf(out, out_size, "%s", source);
    if (ui_text_width(out, scale) <= max_width) return;
    size_t len = strlen(out);
    while (len > 0) {
        len--;
        while (len > 0 && (((unsigned char)out[len] & 0xC0) == 0x80)) len--;
        out[len] = '\0';
        if (ui_text_width(out, scale) + ui_text_width("...", scale) <= max_width) break;
    }
    append_str(out, out_size, "...");
}

static void format_clock(int ms, char *out, size_t out_size) {
    if (ms < 0) ms = 0;
    if (ms < 10000) {
        int tenths = (ms + 99) / 100;
        if (tenths > 99) tenths = 99;
        snprintf(out, out_size, "%d.%d", tenths / 10, tenths % 10);
    } else {
        int total = (ms + 999) / 1000;
        int minutes = total / 60;
        int seconds = total % 60;
        if (minutes >= 60) {
            snprintf(out, out_size, "%d:%02d:%02d", minutes / 60, minutes % 60, seconds);
        } else {
            snprintf(out, out_size, "%d:%02d", minutes, seconds);
        }
    }
}

static void format_elapsed(u64 ms, char *out, size_t out_size) {
    unsigned seconds = (unsigned)(ms / 1000);
    if (seconds < 60) {
        snprintf(out, out_size, S("%u с", "%u s", "%u с"), seconds);
    } else {
        snprintf(out, out_size, "%u:%02u", seconds / 60, seconds % 60);
    }
}

static const char *speed_ru(const char *speed) {
    if (!speed || !speed[0]) return "—";
    if (strcmp(speed, "bullet") == 0) return S("Пуля", "Bullet", "Куля");
    if (strcmp(speed, "blitz") == 0) return S("Блиц", "Blitz", "Бліц");
    if (strcmp(speed, "rapid") == 0) return S("Рапид", "Rapid", "Рапід");
    if (strcmp(speed, "classical") == 0) return S("Классика", "Classical", "Класика");
    if (strcmp(speed, "correspondence") == 0) return S("По переписке", "Correspondence", "За листуванням");
    return speed;
}

static const char *rated_ru(bool rated) {
    return rated ? S("Рейтинговая", "Rated", "Рейтингова") : S("Без рейтинга", "Unrated", "Без рейтингу");
}

static const char *color_ru(const char *color) {
    if (!color || !color[0] || strcmp(color, "random") == 0) return S("случайно", "random", "випадково");
    if (strcmp(color, "white") == 0) return S("белые", "white", "білі");
    if (strcmp(color, "black") == 0) return S("чёрные", "black", "чорні");
    return color;
}

static bool point_in(float x, float y, float w, float h, int px, int py) {
    return px >= x && py >= y && px < x + w && py < y + h;
}

static bool touch_pos(u32 keys, int *x, int *y) {
    if (!(keys & KEY_TOUCH)) return false;
    touchPosition touch;
    hidTouchRead(&touch);
    if (x) *x = touch.px;
    if (y) *y = touch.py;
    return true;
}

static void toast(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(g_toast, sizeof(g_toast), fmt, args);
    va_end(args);
    g_toast_until = now_ms() + 3800;
}

static bool load_token_file(char *out, size_t out_size) {
    if (!out || out_size == 0) return false;
    out[0] = '\0';
    FILE *file = fopen(TOKEN_PATH, "rb");
    if (!file) return false;
    size_t len = fread(out, 1, out_size - 1, file);
    fclose(file);
    out[len] = '\0';
    trim(out);
    return out[0] != '\0';
}

static bool save_token_file(const char *token) {
    mkdir("sdmc:/3ds", 0777);
    mkdir(TOKEN_DIR, 0777);
    FILE *file = fopen(TOKEN_PATH, "wb");
    if (!file) return false;
    size_t len = strlen(token);
    bool ok = fwrite(token, 1, len, file) == len;
    if (ok) ok = fputc('\n', file) != EOF;
    fclose(file);
    return ok;
}

static void delete_token_file(void) {
    remove(TOKEN_PATH);
}

static void login_start_validate(void) {
    if (!g_have_token || !g_token[0]) {
        g_login_state = LOGIN_IDLE;
        g_login_error[0] = '\0';
        return;
    }
    g_login_state = LOGIN_VALIDATING;
    g_login_error[0] = '\0';
    g_login_try_at = now_ms() + 150;
}

static void enter_token(void) {
    char buffer[TOKEN_MAX];
    if (!ui_keyboard(S("Токен Lichess", "Lichess token", "Токен Lichess"), buffer, sizeof(buffer), true)) return;
    trim(buffer);
    if (strlen(buffer) < 10) {
        toast(S("Токен слишком короткий", "Token is too short", "Токен надто короткий"));
        return;
    }
    snprintf(g_token, sizeof(g_token), "%s", buffer);
    g_have_token = true;
    net_set_token(g_token);
    login_start_validate();
}

static void load_token_from_file(void) {
    char buffer[TOKEN_MAX];
    if (!load_token_file(buffer, sizeof(buffer))) {
        toast(S("Файл %s не найден", "File %s not found", "Файл %s не знайдено"), TOKEN_PATH);
        return;
    }
    snprintf(g_token, sizeof(g_token), "%s", buffer);
    g_have_token = true;
    net_set_token(g_token);
    login_start_validate();
    toast(S("Токен загружен из файла", "Token loaded from file", "Токен завантажено з файлу"));
}

static void login_update(void) {
    if (g_login_state != LOGIN_VALIDATING) return;
    if (g_now < g_login_try_at) return;
    g_login_try_at = U64_MAX;

    char error[160];
    error[0] = '\0';
    LichessAccount account;
    if (lichess_account_get(&account, error, sizeof(error))) {
        g_account = account;
        g_login_state = LOGIN_IDLE;
        g_login_error[0] = '\0';
        if (!save_token_file(g_token)) {
            toast(S("Вход выполнен, но токен не сохранён на SD", "Signed in, but token was not saved to SD", "Вхід виконано, але токен не збережено на SD"));
        } else {
            toast(S("Вход выполнен: %s", "Signed in: %s", "Вхід виконано: %s"), g_account.username);
        }
        g_screen = SCREEN_LOBBY;
        g_lobby_selected = 0;
        g_event_retries = 0;
        g_event_retry_at = 0;
        events_open();
    } else {
        g_login_state = LOGIN_ERROR;
        snprintf(g_login_error, sizeof(g_login_error), "%s",
                 error[0] ? error : S("Не удалось проверить токен", "Could not verify token", "Не вдалося перевірити токен"));
    }
}

static bool challenge_supported(const LichessChallenge *challenge) {
    if (!challenge) return false;
    if (challenge->variant[0] && strcmp(challenge->variant, "Standard") != 0 &&
        strcmp(challenge->variant, "standard") != 0) {
        return false;
    }
    if (strcmp(challenge->speed, "correspondence") == 0) return false;
    if (!challenge->time_control[0]) return false;
    if (strstr(challenge->time_control, "unlimited") != NULL) return false;
    return true;
}

static void challenge_add(const LichessChallenge *challenge) {
    if (!challenge || !challenge->id[0]) return;
    for (int i = 0; i < g_challenge_count; i++) {
        if (strcmp(g_challenges[i].id, challenge->id) == 0) {
            g_challenges[i] = *challenge;
            return;
        }
    }
    if (g_challenge_count == LICHESS_MAX_CHALLENGES) {
        for (int i = 1; i < g_challenge_count; i++) {
            g_challenges[i - 1] = g_challenges[i];
        }
        g_challenge_count--;
    }
    g_challenges[g_challenge_count++] = *challenge;
    g_challenge_selected = clamp_int(g_challenge_selected, 0, g_challenge_count - 1);
    toast(S("Вызов от %s", "Challenge from %s", "Виклик від %s"), challenge->name[0] ? challenge->name : challenge->username);
}

static void challenge_remove(const char *id) {
    if (!id || !id[0]) return;
    for (int i = 0; i < g_challenge_count; i++) {
        if (strcmp(g_challenges[i].id, id) == 0) {
            for (int j = i + 1; j < g_challenge_count; j++) {
                g_challenges[j - 1] = g_challenges[j];
            }
            g_challenge_count--;
            g_challenge_selected = clamp_int(g_challenge_selected, 0,
                                             g_challenge_count > 0 ? g_challenge_count - 1 : 0);
            return;
        }
    }
}

static void events_open(void) {
    if (g_events || !g_have_token || !g_account.id[0]) return;
    g_events = lichess_event_stream();
    g_event_error[0] = '\0';
    if (!g_events) {
        snprintf(g_event_error, sizeof(g_event_error), S("Не удалось открыть поток событий", "Could not open event stream", "Не вдалося відкрити потік подій"));
        g_event_retry_at = now_ms() + 3000;
    }
}

static void events_close(void) {
    if (g_events) {
        ndjson_free(g_events);
        g_events = NULL;
    }
}

static void auth_lost(const char *message) {
    events_close();
    wait_close_stream();
    game_cancel_move_request();
    game_stop_stream();
    g_game.active = false;
    delete_token_file();
    g_token[0] = '\0';
    g_have_token = false;
    net_set_token("");
    memset(&g_account, 0, sizeof(g_account));
    memset(g_challenges, 0, sizeof(g_challenges));
    g_challenge_count = 0;
    g_login_state = LOGIN_ERROR;
    snprintf(g_login_error, sizeof(g_login_error), "%s",
             message ? message : S("Токен недействителен", "Token is invalid", "Токен недійсний"));
    g_screen = SCREEN_LOGIN;
}

static void handle_event_line(const char *line) {
    if (!line || !line[0]) return;
    LichessEvent event;
    if (!lichess_parse_event(line, g_account.id, &event)) return;

    switch (event.type) {
        case LICHESS_EVENT_CHALLENGE:
            if (event.challenge.incoming) {
                challenge_add(&event.challenge);
            } else if (g_wait_type == WAIT_MODE_CHALLENGE &&
                       strcmp(event.challenge.username, g_wait_target) == 0) {
                snprintf(g_wait_challenge_id, sizeof(g_wait_challenge_id), "%s",
                         event.challenge.id);
            }
            break;

        case LICHESS_EVENT_CHALLENGE_CANCELED:
            challenge_remove(event.challenge.id);
            if (g_wait_type == WAIT_MODE_CHALLENGE &&
                (strcmp(event.challenge.username, g_wait_target) == 0 ||
                 strcmp(event.challenge.id, g_wait_challenge_id) == 0)) {
                wait_fail(S("Вызов отменён", "Challenge cancelled", "Виклик скасовано"));
            }
            break;

        case LICHESS_EVENT_CHALLENGE_DECLINED:
            challenge_remove(event.challenge.id);
            if (g_wait_type == WAIT_MODE_CHALLENGE &&
                (strcmp(event.challenge.username, g_wait_target) == 0 ||
                 strcmp(event.challenge.id, g_wait_challenge_id) == 0)) {
                wait_fail(S("Вызов отклонён", "Challenge declined", "Виклик відхилено"));
            } else {
                toast(S("Вызов отклонён: %s", "Challenge declined: %s", "Виклик відхилено: %s"),
                      event.challenge.name[0] ? event.challenge.name : S("соперник", "opponent", "суперник"));
            }
            break;

        case LICHESS_EVENT_GAME_START:
            if (!event.game_id[0]) break;
            if (g_game.active) {
                if (strcmp(g_game.id, event.game_id) != 0 && g_screen == SCREEN_GAME) {
                    toast(S("Уже идёт другая партия", "Another game is already in progress", "Уже йде інша партія"));
                }
            } else {
                game_begin(event.game_id, event.color, event.opponent,
                           event.opponent_rating);
            }
            break;

        case LICHESS_EVENT_GAME_FINISH:
            if (g_game.active && strcmp(g_game.id, event.game_id) == 0) {
                g_game.event_finished = true;
                g_game.event_finished_at = now_ms();
            }
            break;

        default:
            break;
    }
}

static void events_poll(void) {
    if (!g_have_token || !g_account.id[0]) return;
    if (!g_events) {
        if (g_now >= g_event_retry_at) events_open();
        return;
    }

    int processed = 0;
    while (processed < 12 && ndjson_pop(g_events, g_line, sizeof(g_line))) {
        handle_event_line(g_line);
        processed++;
    }

    if (g_events && ndjson_finished(g_events)) {
        int status = ndjson_status(g_events);
        const char *error = ndjson_error(g_events);
        char copy[160];
        snprintf(copy, sizeof(copy), "%s", error ? error : S("Соединение потеряно", "Connection lost", "З'єднання втрачено"));
        events_close();
        if (status == 401 || status == 403) {
            auth_lost(status == 401
                          ? S("Токен недействителен или отозван", "Token is invalid or revoked", "Токен недійсний або відкликаний")
                          : S("Токену не хватает прав board:play / challenge:write", "Token lacks board:play / challenge:write permissions", "Токену бракує прав board:play / challenge:write"));
            return;
        }
        g_event_retries++;
        int shift = g_event_retries > 4 ? 4 : g_event_retries;
        u64 delay = 2000ULL << shift;
        if (delay > 30000) delay = 30000;
        g_event_retry_at = now_ms() + delay;
        snprintf(g_event_error, sizeof(g_event_error), "%s", copy);
    }
}

static void wait_close_stream(void) {
    if (g_wait_stream) {
        ndjson_free(g_wait_stream);
        g_wait_stream = NULL;
    }
}

static void wait_start(WaitType type, NdjsonStream *stream, const char *target,
                       const char *message, const char *detail) {
    wait_close_stream();
    g_wait_type = type;
    g_wait_stream = stream;
    g_wait_started = now_ms();
    g_wait_error[0] = '\0';
    g_wait_stream_closed = false;
    g_wait_closed_at = 0;
    g_wait_done_accepted = false;
    g_wait_challenge_id[0] = '\0';
    snprintf(g_wait_target, sizeof(g_wait_target), "%s", target ? target : "");
    snprintf(g_wait_message, sizeof(g_wait_message), "%s", message ? message : "");
    snprintf(g_wait_detail, sizeof(g_wait_detail), "%s", detail ? detail : "");
    g_screen = SCREEN_WAITING;
}

static void wait_fail(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(g_wait_error, sizeof(g_wait_error), fmt, args);
    va_end(args);
    wait_close_stream();
    g_wait_stream_closed = true;
    g_wait_closed_at = now_ms();
}

static void wait_cancel_to_lobby(bool silent) {
    WaitType type = g_wait_type;
    wait_close_stream();
    g_wait_type = WAIT_MODE_NONE;
    g_wait_error[0] = '\0';
    g_screen = SCREEN_LOBBY;
    g_lobby_selected = 0;
    if (!silent) {
        if (type == WAIT_MODE_SEEK) toast(S("Поиск отменён", "Search cancelled", "Пошук скасовано"));
        else if (type == WAIT_MODE_CHALLENGE) toast(S("Вызов отменён", "Challenge cancelled", "Виклик скасовано"));
    }
}

static void handle_wait_line(const char *line) {
    if (!line || !line[0]) return;
    cJSON *root = cJSON_Parse(line);
    if (root) {
        cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "id");
        if (cJSON_IsString(id) && id->valuestring && !g_wait_challenge_id[0]) {
            snprintf(g_wait_challenge_id, sizeof(g_wait_challenge_id), "%s",
                     id->valuestring);
        }
        cJSON *done = cJSON_GetObjectItemCaseSensitive(root, "done");
        if (cJSON_IsString(done) && done->valuestring) {
            if (strcmp(done->valuestring, "accepted") == 0) {
                g_wait_done_accepted = true;
                snprintf(g_wait_message, sizeof(g_wait_message),
                         S("Соперник найден! Загружаем партию...", "Opponent found! Loading game...", "Суперника знайдено! Завантажуємо партію..."));
            } else if (strcmp(done->valuestring, "declined") == 0) {
                wait_fail(S("Вызов отклонён", "Challenge declined", "Виклик відхилено"));
            } else if (strcmp(done->valuestring, "canceled") == 0) {
                wait_fail(S("Вызов отменён", "Challenge cancelled", "Виклик скасовано"));
            } else {
                wait_fail(S("Вызов закрыт: %s", "Challenge closed: %s", "Виклик закрито: %s"), done->valuestring);
            }
        }
        cJSON_Delete(root);
    }
    if (g_screen == SCREEN_WAITING) handle_event_line(line);
}

static void wait_poll(void) {
    if (g_screen != SCREEN_WAITING || g_wait_type == WAIT_MODE_NONE) return;

    if (g_wait_stream) {
        int processed = 0;
        while (processed < 8 && ndjson_pop(g_wait_stream, g_line, sizeof(g_line))) {
            handle_wait_line(g_line);
            processed++;
            if (g_screen != SCREEN_WAITING) return;
        }
        if (g_wait_stream && ndjson_finished(g_wait_stream)) {
            int status = ndjson_status(g_wait_stream);
            const char *error = ndjson_error(g_wait_stream);
            char copy[160];
            snprintf(copy, sizeof(copy), "%s", error ? error : S("Поток закрыт", "Stream closed", "Потік закрито"));
            wait_close_stream();
            g_wait_stream_closed = true;
            g_wait_closed_at = now_ms();
            if (status == 401 || status == 403) {
                auth_lost(status == 401
                              ? S("Токен недействителен или отозван", "Token is invalid or revoked", "Токен недійсний або відкликаний")
                              : S("Токену не хватает прав board:play / challenge:write", "Token lacks board:play / challenge:write permissions", "Токену бракує прав board:play / challenge:write"));
                return;
            }
            if (status >= 400) {
                snprintf(g_wait_error, sizeof(g_wait_error), "%s", copy);
            } else {
                snprintf(g_wait_message, sizeof(g_wait_message), "%s",
                         g_wait_type == WAIT_MODE_SEEK ? S("Ожидаем подтверждение...", "Waiting for confirmation...", "Очікуємо підтвердження...")
                                                  : S("Ожидаем начало партии...", "Waiting for game to start...", "Очікуємо початку партії..."));
            }
        }
    }

    if (g_wait_stream_closed && !g_wait_error[0]) {
        u64 age = now_ms() - g_wait_closed_at;
        if (g_wait_type == WAIT_MODE_SEEK && age > 5000) {
            snprintf(g_wait_error, sizeof(g_wait_error),
                     S("Соперник не найден. Попробуйте ещё раз.", "Opponent not found. Try again.", "Суперника не знайдено. Спробуйте ще раз."));
        } else if (g_wait_type == WAIT_MODE_CHALLENGE && age > 6000) {
            if (g_wait_done_accepted && g_wait_challenge_id[0]) {
                game_begin(g_wait_challenge_id, -1, g_wait_target, 0);
            } else {
                snprintf(g_wait_error, sizeof(g_wait_error),
                         S("Вызов закрыт без начала партии", "Challenge closed before the game started", "Виклик закрито без початку партії"));
            }
        }
    }

    if (g_wait_type == WAIT_MODE_ACCEPT && !g_wait_error[0] &&
        now_ms() - g_wait_started > 15000) {
        if (g_wait_challenge_id[0]) {
            game_begin(g_wait_challenge_id, -1, NULL, 0);
        } else {
            snprintf(g_wait_error, sizeof(g_wait_error),
                     S("Партия не началась. Вернитесь в лобби.", "Game did not start. Return to lobby.", "Партія не почалася. Поверніться до лобі."));
        }
    }
}

static void game_stop_stream(void) {
    if (g_game.stream) {
        ndjson_free(g_game.stream);
        g_game.stream = NULL;
    }
}

static void game_cancel_move_request(void) {
    if (g_game.move_request_active) {
        net_request_async_cancel();
        g_game.move_request_active = false;
    }
    g_game.send_queued = false;
}

static int game_rebuild_board(void) {
    ChessBoard board;
    if (!g_game.info.initial_fen[0] ||
        strcmp(g_game.info.initial_fen, "startpos") == 0) {
        chess_init(&board);
    } else if (!chess_from_fen(&board, g_game.info.initial_fen)) {
        chess_init(&board);
    }

    int count = 0;
    int last_from = -1;
    int last_to = -1;
    const char *p = g_game.info.moves;
    while (p && *p && count < 512) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ' ') p++;
        size_t len = (size_t)(p - start);
        if (len < 4 || len > 5) break;
        char uci[8];
        memcpy(uci, start, len);
        uci[len] = '\0';
        if (!chess_apply_uci_force(&board, uci)) break;
        last_from = chess_parse_square(uci);
        last_to = chess_parse_square(uci + 2);
        count++;
    }

    g_game.board = board;
    g_game.move_count = count;
    g_game.last_from = last_from;
    g_game.last_to = last_to;
    g_game.legal_count = chess_legal_moves(&board, g_game.legal, 256);

    if (g_game.selected >= 0) {
        int piece = g_game.board.squares[g_game.selected];
        if (!piece || PIECE_COLOR(piece) != g_game.my_color) g_game.selected = -1;
    }
    if (g_game.cursor < 0 || g_game.cursor > 63) {
        g_game.cursor = g_game.my_color == COLOR_BLACK ? 52 : 12;
    }
    return count;
}

/* The move is shown immediately after the player taps it.  While the server
 * has not confirmed it yet, keep it on the board even if a gameState update
 * (for example a draw offer) rebuilds the position from the server moves. */
static void game_reapply_pending(void) {
    if (!g_game.pending) return;
    ChessBoard copy = g_game.board;
    if (!chess_make_move(&copy, g_game.send_move)) return;
    g_game.board = copy;
    g_game.last_from = g_game.send_move.from;
    g_game.last_to = g_game.send_move.to;
    g_game.legal_count = chess_legal_moves(&g_game.board, g_game.legal, 256);
    g_game.move_count++;
}

static void game_apply_info(void) {
    bool was_over = g_game.over;
    int server_count = game_rebuild_board();
    bool pending_confirmed = g_game.pending && server_count > g_game.pending_ply;
    if (g_game.pending && !pending_confirmed) {
        game_reapply_pending();
    }

    bool now_over = g_game.info.status[0] &&
                    strcmp(g_game.info.status, "started") != 0 &&
                    strcmp(g_game.info.status, "created") != 0;

    /* While an optimistic move is not confirmed, keep the clock values frozen
     * at the moment of the move.  A draw-offer gameState, for example, still
     * describes the position before our move and must not rewind the clocks. */
    if (!g_game.pending || pending_confirmed || now_over) {
        g_game.clock_base = now_ms();
        g_game.clock_w = g_game.info.wtime;
        g_game.clock_b = g_game.info.btime;
        g_game.clock_ok = !(g_game.info.wtime == 0 && g_game.info.btime == 0);
    }

    g_game.over = now_over;

    if (g_game.over) {
        g_game.pending = false;
        game_cancel_move_request();
        g_game.action_pending = false;
        g_game.promo_active = 0;
        g_game.confirm = 0;
        g_game.selected = -1;
        g_game.event_finished = false;
        game_stop_stream();
    } else {
        if (pending_confirmed) {
            g_game.pending = false;
            g_game.send_queued = false;
        }
        g_game.action_pending = false;
        if (!was_over) {
            g_game.retries = 0;
        }
    }

    g_game.error[0] = '\0';
}

static void game_begin(const char *id, int color, const char *opponent, int rating) {
    if (!id || !id[0]) return;
    if (g_game.active) {
        if (strcmp(g_game.id, id) == 0) return;
        toast(S("Сначала завершите текущую партию", "Finish the current game first", "Спочатку завершіть поточну партію"));
        return;
    }

    if (g_game.stream) game_stop_stream();
    game_cancel_move_request();
    wait_close_stream();
    g_wait_type = WAIT_MODE_NONE;

    memset(&g_game, 0, sizeof(g_game));
    snprintf(g_game.id, sizeof(g_game.id), "%s", id);
    g_game.active = true;
    g_game.loading = true;
    g_game.fallback_color = color;
    g_game.my_color = color;
    g_game.orientation = color == COLOR_BLACK ? 1 : 0;
    g_game.cursor = color == COLOR_BLACK ? 52 : 12;
    g_game.selected = -1;
    g_game.last_from = -1;
    g_game.last_to = -1;
    g_game.fallback_rating = rating;
    if (opponent) {
        snprintf(g_game.fallback_opponent, sizeof(g_game.fallback_opponent), "%s",
                 opponent);
    }
    chess_init(&g_game.board);
    g_game.legal_count = chess_legal_moves(&g_game.board, g_game.legal, 256);
    g_game.info.my_color = color;

    g_game.stream = lichess_game_stream(id);
    if (!g_game.stream) {
        snprintf(g_game.error, sizeof(g_game.error), S("Не удалось открыть поток партии", "Could not open game stream", "Не вдалося відкрити потік партії"));
        g_game.retry_at = now_ms() + 2000;
    }
    g_screen = SCREEN_GAME;
}

static void game_to_lobby(void) {
    game_cancel_move_request();
    game_stop_stream();
    memset(&g_game, 0, sizeof(g_game));
    g_screen = SCREEN_LOBBY;
    g_lobby_selected = 0;
}

static bool game_i_won(void) {
    if (g_game.my_color < 0) return false;
    if (strcmp(g_game.info.winner, "white") == 0) return g_game.my_color == COLOR_WHITE;
    if (strcmp(g_game.info.winner, "black") == 0) return g_game.my_color == COLOR_BLACK;
    return false;
}

static bool game_i_lost(void) {
    if (g_game.my_color < 0 || !g_game.info.winner[0]) return false;
    if (strcmp(g_game.info.winner, "white") == 0) return g_game.my_color == COLOR_BLACK;
    if (strcmp(g_game.info.winner, "black") == 0) return g_game.my_color == COLOR_WHITE;
    return false;
}

static void game_result_text(char *out, size_t out_size) {
    const char *status = g_game.info.status;
    if (strcmp(status, "aborted") == 0) {
        snprintf(out, out_size, S("Партия отменена", "Game aborted", "Партію скасовано"));
    } else if (strcmp(status, "noStart") == 0) {
        snprintf(out, out_size, S("Партия не началась", "Game did not start", "Партія не почалася"));
    } else if (strcmp(status, "stalemate") == 0) {
        snprintf(out, out_size, S("Ничья: пат", "Draw: stalemate", "Нічия: пат"));
    } else if (strcmp(status, "draw") == 0) {
        snprintf(out, out_size, S("Ничья", "Draw", "Нічия"));
    } else if (strcmp(status, "mate") == 0) {
        if (game_i_won()) snprintf(out, out_size, S("Мат. Вы победили!", "Checkmate. You won!", "Мат. Ви перемогли!"));
        else if (game_i_lost()) snprintf(out, out_size, S("Мат. Вы проиграли", "Checkmate. You lost", "Мат. Ви програли"));
        else snprintf(out, out_size, S("Мат", "Checkmate", "Мат"));
    } else if (strcmp(status, "resign") == 0) {
        if (game_i_won()) snprintf(out, out_size, S("Соперник сдался", "Opponent resigned", "Суперник здався"));
        else if (game_i_lost()) snprintf(out, out_size, S("Вы сдались", "You resigned", "Ви здалися"));
        else snprintf(out, out_size, S("Сдача", "Resignation", "Здача"));
    } else if (strcmp(status, "timeout") == 0 ||
               strcmp(status, "outoftime") == 0) {
        if (game_i_won()) snprintf(out, out_size, S("Соперник просрочил время", "Opponent ran out of time", "Суперник прострочив час"));
        else if (game_i_lost()) snprintf(out, out_size, S("Время вышло", "Time out", "Час вийшов"));
        else snprintf(out, out_size, S("Время вышло", "Time out", "Час вийшов"));
    } else if (strcmp(status, "cheat") == 0) {
        snprintf(out, out_size, S("Партия закрыта модерацией", "Game closed by moderation", "Партію закрито модерацією"));
    } else if (strcmp(status, "variantEnd") == 0) {
        snprintf(out, out_size, S("Вариант завершён", "Variant finished", "Варіант завершено"));
    } else if (g_game.info.winner[0]) {
        if (game_i_won()) snprintf(out, out_size, S("Вы победили!", "You won!", "Ви перемогли!"));
        else if (game_i_lost()) snprintf(out, out_size, S("Вы проиграли", "You lost", "Ви програли"));
        else if (strcmp(g_game.info.winner, "white") == 0)
            snprintf(out, out_size, S("Победили белые", "White won", "Перемогли білі"));
        else snprintf(out, out_size, S("Победили чёрные", "Black won", "Перемогли чорні"));
    } else {
        snprintf(out, out_size, S("Партия завершена", "Game over", "Партію завершено"));
    }
}

static void game_status_text(char *out, size_t out_size) {
    if (g_game.loading) {
        snprintf(out, out_size, S("Загрузка партии...", "Loading game...", "Завантаження партії..."));
        return;
    }
    if (g_game.over) {
        game_result_text(out, out_size);
        return;
    }
    if (game_draw_offer_theirs()) {
        snprintf(out, out_size, S("Соперник\nпредлагает ничью", "Opponent offers\na draw", "Суперник\nпропонує нічию"));
        return;
    }
    if (game_draw_offer_mine()) {
        snprintf(out, out_size, S("Вы предложили ничью", "You offered a draw", "Ви запропонували нічию"));
        return;
    }
    if (g_game.pending || g_game.send_queued || g_game.move_request_active) {
        snprintf(out, out_size, S("Ход отправлен...", "Move sent...", "Хід надіслано..."));
        return;
    }
    if (!g_game.stream) {
        snprintf(out, out_size, S("Переподключение...", "Reconnecting...", "Перепідключення..."));
        return;
    }
    if (g_game.my_color < 0) {
        snprintf(out, out_size, S("Ожидание данных...", "Waiting for data...", "Очікування даних..."));
        return;
    }
    if (strcmp(g_game.info.status, "created") == 0) {
        snprintf(out, out_size, S("Ожидание начала...", "Waiting for start...", "Очікування початку..."));
        return;
    }
    if (g_game.board.turn == g_game.my_color) {
        if (chess_in_check(&g_game.board, g_game.my_color)) {
            snprintf(out, out_size, S("Вам шах!\nВаш ход", "You are in check!\nYour move", "Вам шах!\nВаш хід"));
        } else {
            snprintf(out, out_size, S("Ваш ход", "Your move", "Ваш хід"));
        }
    } else {
        snprintf(out, out_size, S("Ход соперника", "Opponent's move", "Хід суперника"));
    }
}

static int game_clock_ms(int color) {
    int base = color == COLOR_WHITE ? g_game.clock_w : g_game.clock_b;
    if (!g_game.clock_ok) return -1;
    if (!g_game.over && strcmp(g_game.info.status, "started") == 0 &&
        g_game.board.turn == color) {
        int64_t elapsed = (int64_t)(now_ms() - g_game.clock_base);
        if (elapsed < 0) elapsed = 0;
        base -= (int)elapsed;
    }
    if (base < 0) base = 0;
    return base;
}

static bool game_draw_offer_mine(void) {
    if (g_game.my_color == COLOR_WHITE) return g_game.info.wdraw;
    if (g_game.my_color == COLOR_BLACK) return g_game.info.bdraw;
    return false;
}

static bool game_draw_offer_theirs(void) {
    if (g_game.my_color == COLOR_WHITE) return g_game.info.bdraw;
    if (g_game.my_color == COLOR_BLACK) return g_game.info.wdraw;
    return false;
}

static bool game_abortable(void) {
    return g_game.active && !g_game.loading && !g_game.over &&
           g_game.move_count < 2 && strcmp(g_game.info.status, "started") == 0;
}

static bool game_can_move(void) {
    if (!g_game.active || g_game.loading || g_game.over || g_game.pending ||
        g_game.send_queued || g_game.move_request_active || g_game.action_pending ||
        g_game.promo_active || g_game.confirm) {
        return false;
    }
    if (g_game.my_color < 0 || g_game.my_color > 1) return false;
    if (strcmp(g_game.info.status, "started") != 0) return false;
    if (g_game.board.turn != g_game.my_color) return false;
    if (!g_game.stream) return false;
    if (game_draw_offer_theirs()) return false;
    return true;
}

static void game_move_cursor(int dx, int dy) {
    int file = g_game.cursor & 7;
    int rank = g_game.cursor >> 3;
    int col = g_game.orientation ? 7 - file : file;
    int row = g_game.orientation ? rank : 7 - rank;
    col = clamp_int(col + dx, 0, 7);
    row = clamp_int(row + dy, 0, 7);
    file = g_game.orientation ? 7 - col : col;
    rank = g_game.orientation ? row : 7 - row;
    g_game.cursor = rank * 8 + file;
}

static void game_queue_move(ChessMove move) {
    if (g_game.pending || g_game.send_queued || g_game.move_request_active || g_game.over) return;
    char uci[6];
    chess_move_uci(move, uci);
    snprintf(g_game.pending_uci, sizeof(g_game.pending_uci), "%s", uci);
    g_game.pending_ply = g_game.move_count;
    g_game.pending = true;
    g_game.send_move = move;
    g_game.send_queued = true;
    g_game.pending_since = now_ms();
    g_game.selected = -1;
    g_game.promo_active = 0;

    /* Freeze the clocks at the moment of the move.  Without this the side to
     * move would appear to gain back the thinking time after the turn flips. */
    int white = game_clock_ms(COLOR_WHITE);
    int black = game_clock_ms(COLOR_BLACK);
    if (white >= 0) g_game.clock_w = white;
    if (black >= 0) g_game.clock_b = black;
    g_game.clock_base = now_ms();

    /* Apply optimistically so the piece moves as soon as the player taps.
     * The request is sent without blocking the UI; if it fails, the board is
     * rebuilt from the last confirmed server position. */
    ChessBoard copy = g_game.board;
    if (chess_make_move(&copy, move)) {
        g_game.board = copy;
        g_game.last_from = move.from;
        g_game.last_to = move.to;
        g_game.legal_count = chess_legal_moves(&g_game.board, g_game.legal, 256);
        g_game.move_count++;
    }
}

static void game_activate_square(int square) {
    if (square < 0 || square > 63) return;
    if (!game_can_move()) {
        if (g_game.over || g_game.loading) return;
        if (g_game.pending || g_game.send_queued || g_game.move_request_active) {
            toast(S("Ход уже отправляется", "Move is already being sent", "Хід уже надсилається"));
        } else if (g_game.action_pending) {
            toast(S("Ожидаем ответ сервера", "Waiting for server response", "Очікуємо відповідь сервера"));
        } else if (g_game.my_color < 0) {
            toast(S("Данные партии ещё загружаются", "Game data is still loading", "Дані партії ще завантажуються"));
        } else if (!g_game.stream) {
            toast(S("Нет связи с партией", "No game connection", "Немає зв'язку з партією"));
        } else if (g_game.board.turn != g_game.my_color) {
            toast(S("Сейчас ход соперника", "It is the opponent's turn", "Зараз хід суперника"));
        }
        return;
    }

    int piece = g_game.board.squares[square];
    if (g_game.selected < 0) {
        if (piece && PIECE_COLOR(piece) == g_game.my_color) {
            g_game.selected = square;
            g_game.cursor = square;
        }
        return;
    }

    if (square == g_game.selected) {
        g_game.selected = -1;
        return;
    }
    if (piece && PIECE_COLOR(piece) == g_game.my_color) {
        g_game.selected = square;
        g_game.cursor = square;
        return;
    }

    ChessMove matches[8];
    int count = 0;
    for (int i = 0; i < g_game.legal_count; i++) {
        if (g_game.legal[i].from == g_game.selected && g_game.legal[i].to == square) {
            if (count < (int)(sizeof(matches) / sizeof(matches[0]))) {
                matches[count++] = g_game.legal[i];
            }
        }
    }
    if (count == 0) {
        g_game.selected = -1;
        return;
    }
    if (count > 1) {
        g_game.promo_active = 1;
        g_game.cursor = square;
        return;
    }
    game_queue_move(matches[0]);
}

static void game_start_queued_move(void) {
    if (!g_game.send_queued) return;
    g_game.send_queued = false;

    if (!lichess_move_start(g_game.id, g_game.pending_uci)) {
        g_game.pending = false;
        g_game.move_request_active = false;
        toast(S("Ход не отправлен: сеть занята", "Move not sent: network busy", "Хід не надіслано: мережа зайнята"));
        game_rebuild_board();
        return;
    }
    g_game.move_request_active = true;
}

static void game_poll_move_request(void) {
    if (!g_game.move_request_active) return;

    NetResponse response;
    if (!net_request_async_poll(&response)) return;

    g_game.move_request_active = false;
    bool ok = response.status >= 200 && response.status < 300 && !response.error[0];

    if (!ok) {
        /* If the stream already confirmed the move, the server accepted it and
         * only the response was lost; keep the confirmed board. */
        if (g_game.pending) {
            g_game.pending = false;
            game_rebuild_board();
            toast(S("Ход не отправлен: %s", "Move not sent: %s", "Хід не надіслано: %s"),
                  response.error[0] ? response.error : S("ошибка сети", "network error", "помилка мережі"));
        }
        net_response_free(&response);
        return;
    }

    int white = game_clock_ms(COLOR_WHITE);
    int black = game_clock_ms(COLOR_BLACK);
    if (white >= 0) g_game.clock_w = white;
    if (black >= 0) g_game.clock_b = black;
    g_game.clock_base = now_ms();
    g_game.pending_since = now_ms();
    net_response_free(&response);
}

static void game_offer_draw(void) {
    if (!g_game.active || g_game.over || g_game.loading || g_game.action_pending ||
        g_game.pending || g_game.move_request_active) {
        return;
    }
    if (game_draw_offer_mine()) {
        toast(S("Ничья уже предложена", "Draw already offered", "Нічию вже запропоновано"));
        return;
    }
    char error[160];
    error[0] = '\0';
    if (lichess_draw(g_game.id, true, error, sizeof(error))) {
        toast(S("Ничья предложена", "Draw offered", "Нічию запропоновано"));
    } else {
        toast(S("Не удалось предложить ничью: %s", "Could not offer a draw: %s", "Не вдалося запропонувати нічию: %s"), error[0] ? error : S("ошибка", "error", "помилка"));
    }
}

static void game_respond_draw(bool accept) {
    if (!g_game.active || g_game.over) return;
    char error[160];
    error[0] = '\0';
    if (lichess_draw(g_game.id, accept, error, sizeof(error))) {
        if (accept) {
            g_game.action_pending = true;
            g_game.action_since = now_ms();
            toast(S("Ничья принята", "Draw accepted", "Нічию прийнято"));
        } else {
            toast(S("Ничья отклонена", "Draw declined", "Нічию відхилено"));
        }
    } else {
        toast(S("Не удалось ответить: %s", "Could not respond: %s", "Не вдалося відповісти: %s"), error[0] ? error : S("ошибка", "error", "помилка"));
    }
}

static void game_resign_or_abort(int action) {
    if (!g_game.active || g_game.over) return;
    char error[160];
    error[0] = '\0';
    g_game.action_pending = true;
    g_game.action_since = now_ms();
    bool ok = action == 2 ? lichess_abort(g_game.id, error, sizeof(error))
                          : lichess_resign(g_game.id, error, sizeof(error));
    g_game.confirm = 0;
    if (ok) {
        toast(action == 2 ? S("Партия отменена", "Game aborted", "Партію скасовано") : S("Вы сдались", "You resigned", "Ви здалися"));
    } else {
        g_game.action_pending = false;
        toast(S("Не удалось: %s", "Failed: %s", "Не вдалося: %s"), error[0] ? error : S("ошибка", "error", "помилка"));
    }
}

static int board_square_at(int tx, int ty) {
    if (tx < BOARD_BOTTOM_X || ty < BOARD_BOTTOM_Y) return -1;
    if (tx >= BOARD_BOTTOM_X + BOARD_BOTTOM_SQ * 8) return -1;
    if (ty >= BOARD_BOTTOM_Y + BOARD_BOTTOM_SQ * 8) return -1;
    int col = (int)((tx - BOARD_BOTTOM_X) / BOARD_BOTTOM_SQ);
    int row = (int)((ty - BOARD_BOTTOM_Y) / BOARD_BOTTOM_SQ);
    int file = g_game.orientation ? 7 - col : col;
    int rank = g_game.orientation ? row : 7 - row;
    return rank * 8 + file;
}

static void game_handle_input(u32 keys, bool touched, int tx, int ty) {
    if (!g_game.active) return;

    if (g_game.over) {
        if ((touched && point_in(80, 160, 160, 42, tx, ty)) || (keys & KEY_A) ||
            (keys & KEY_B) || (keys & KEY_START)) {
            game_to_lobby();
        }
        return;
    }

    if (g_game.promo_active) {
        if (keys & KEY_B) {
            g_game.promo_active = 0;
            g_game.selected = -1;
            return;
        }
        static const int promos[4] = {PIECE_QUEEN, PIECE_ROOK, PIECE_BISHOP, PIECE_KNIGHT};
        if (touched) {
            for (int i = 0; i < 4; i++) {
                if (point_in(12 + i * 54, 82, 48, 70, tx, ty)) {
                    ChessMove move;
                    move.from = (uint8_t)g_game.selected;
                    move.to = (uint8_t)g_game.cursor;
                    move.promotion = (uint8_t)promos[i];
                    move.flags = 0;
                    if (g_game.selected >= 0 && chess_move_is_legal(&g_game.board, move)) {
                        game_queue_move(move);
                    }
                    return;
                }
            }
        }
        return;
    }

    if (g_game.confirm) {
        if (keys & KEY_B) {
            g_game.confirm = 0;
            return;
        }
        if (touched) {
            if (point_in(34, 132, 68, 36, tx, ty)) {
                game_resign_or_abort(g_game.confirm);
            } else if (point_in(118, 132, 68, 36, tx, ty)) {
                g_game.confirm = 0;
            }
        }
        return;
    }

    if (game_draw_offer_theirs()) {
        if (keys & KEY_B) {
            game_respond_draw(false);
            return;
        }
        if (touched) {
            if (point_in(34, 132, 68, 36, tx, ty)) {
                game_respond_draw(true);
            } else if (point_in(118, 132, 68, 36, tx, ty)) {
                game_respond_draw(false);
            }
        }
        return;
    }

    if (keys & KEY_DLEFT) game_move_cursor(-1, 0);
    if (keys & KEY_DRIGHT) game_move_cursor(1, 0);
    if (keys & KEY_DUP) game_move_cursor(0, -1);
    if (keys & KEY_DDOWN) game_move_cursor(0, 1);
    if (keys & KEY_A) game_activate_square(g_game.cursor);
    if (keys & KEY_X) g_game.orientation ^= 1;
    if (keys & KEY_B) g_game.selected = -1;

    if (touched) {
        int square = board_square_at(tx, ty);
        if (square >= 0) {
            game_activate_square(square);
            return;
        }
        if (point_in(232, 10, 82, 36, tx, ty)) {
            game_offer_draw();
        } else if (point_in(232, 52, 82, 36, tx, ty)) {
            if (!g_game.loading && !g_game.action_pending) g_game.confirm = 1;
        } else if (point_in(232, 94, 82, 36, tx, ty)) {
            g_game.orientation ^= 1;
        } else if (game_abortable() && point_in(232, 136, 82, 36, tx, ty)) {
            g_game.confirm = 2;
        }
    }
}

static void game_handle_line(const char *line) {
    if (!line || !line[0]) return;
    cJSON *root = cJSON_Parse(line);
    if (!root) return;
    cJSON *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    const char *name = cJSON_IsString(type) ? type->valuestring : "";

    if (strcmp(name, "gameFull") == 0) {
        if (lichess_parse_game_full(line, g_account.id, g_game.fallback_color,
                                    &g_parsed_game)) {
            bool first = g_game.loading;
            g_game.info = g_parsed_game;
            if (g_game.info.my_color >= 0) {
                g_game.my_color = g_game.info.my_color;
            } else if (g_game.my_color < 0) {
                g_game.my_color = g_game.fallback_color;
            }
            if (first && (g_game.my_color == COLOR_WHITE || g_game.my_color == COLOR_BLACK)) {
                g_game.orientation = g_game.my_color;
                g_game.cursor = g_game.my_color == COLOR_BLACK ? 52 : 12;
            }
            g_game.loading = false;
            game_apply_info();
        }
    } else if (strcmp(name, "gameState") == 0) {
        if (!g_game.loading && lichess_parse_game_state(line, &g_game.info)) {
            game_apply_info();
        }
    }
    cJSON_Delete(root);
}

static void game_poll(void) {
    if (!g_game.active) return;

    if (g_game.stream) {
        int processed = 0;
        while (processed < 8 && ndjson_pop(g_game.stream, g_line, sizeof(g_line))) {
            game_handle_line(g_line);
            processed++;
        }
        if (g_game.stream && ndjson_finished(g_game.stream)) {
            int status = ndjson_status(g_game.stream);
            const char *error = ndjson_error(g_game.stream);
            char copy[160];
            snprintf(copy, sizeof(copy), "%s", error ? error : S("Соединение потеряно", "Connection lost", "З'єднання втрачено"));
            game_stop_stream();
            if (status == 401 || status == 403) {
                auth_lost(status == 401
                              ? S("Токен недействителен или отозван", "Token is invalid or revoked", "Токен недійсний або відкликаний")
                              : S("Токену не хватает прав board:play", "Token lacks board:play permission", "Токену бракує прав board:play"));
                return;
            }
            if (g_game.over) return;
            g_game.retries++;
            int shift = g_game.retries > 4 ? 4 : g_game.retries;
            u64 delay = 2000ULL << shift;
            if (delay > 20000) delay = 20000;
            g_game.retry_at = now_ms() + delay;
            snprintf(g_game.error, sizeof(g_game.error), "%s", copy);
            toast(S("Связь с партией потеряна", "Game connection lost", "Зв'язок із партією втрачено"));
        }
    }

    if (g_game.event_finished && !g_game.over &&
        now_ms() - g_game.event_finished_at > 2500) {
        g_game.over = true;
        snprintf(g_game.info.status, sizeof(g_game.info.status), "%s", "finished");
        g_game.info.winner[0] = '\0';
        g_game.pending = false;
        g_game.action_pending = false;
        game_stop_stream();
        toast(S("Партия завершена", "Game over", "Партію завершено"));
    }

    if (!g_game.stream && !g_game.over && now_ms() >= g_game.retry_at) {
        g_game.stream = lichess_game_stream(g_game.id);
        if (g_game.stream) {
            g_game.error[0] = '\0';
        } else {
            g_game.retry_at = now_ms() + 3000;
        }
    }
}

static void game_update(void) {
    if (!g_game.active) return;
    game_poll();
    if (!g_game.active) return;

    if (g_game.send_queued) game_start_queued_move();
    if (g_game.move_request_active) game_poll_move_request();

    if (g_game.pending && !g_game.send_queued && !g_game.move_request_active &&
        now_ms() - g_game.pending_since > 12000) {
        g_game.pending = false;
        toast(S("Нет подтверждения хода, синхронизация...", "Move not confirmed, syncing...", "Немає підтвердження ходу, синхронізація..."));
        game_rebuild_board();
        game_stop_stream();
        g_game.retry_at = now_ms() + 300;
    }

    if (g_game.action_pending && now_ms() - g_game.action_since > 15000) {
        g_game.action_pending = false;
        toast(S("Сервер не ответил, попробуйте ещё раз", "Server did not respond, try again", "Сервер не відповів, спробуйте ще раз"));
    }
}

static void draw_button(float x, float y, float w, float h, const char *label,
                        u32 background, u32 foreground, float scale) {
    ui_rect(x, y, w, h, background);
    ui_border(x, y, w, h, 1.0f, C2D_Color32(255, 255, 255, 24));
    float text_y = y + (h - ui_line_height() * ui_text_scale(scale)) * 0.5f - 1.0f;
    ui_text_centered(label ? label : "", x + w * 0.5f, text_y, scale, foreground);
}

static void draw_button2(float x, float y, float w, float h, const char *line1,
                         const char *line2, u32 background, u32 foreground,
                         u32 foreground2, float scale1, float scale2) {
    ui_rect(x, y, w, h, background);
    ui_border(x, y, w, h, 1.0f, C2D_Color32(255, 255, 255, 24));
    float s1 = ui_text_scale(scale1);
    float s2 = ui_text_scale(scale2);
    float total = ui_line_height() * s1 + ui_line_height() * s2;
    float text_y = y + (h - total) * 0.5f - 1.0f;
    ui_text_centered(line1 ? line1 : "", x + w * 0.5f, text_y, scale1, foreground);
    ui_text_centered(line2 ? line2 : "", x + w * 0.5f, text_y + ui_line_height() * s1,
                     scale2, foreground2);
}

static void draw_selected_border(float x, float y, float w, float h) {
    ui_border(x, y, w, h, 2.0f, UI_ACCENT);
}

static void draw_top_header(const char *title, const char *right) {
    ui_rect(0, 0, TOP_W, 34, UI_PANEL);
    ui_hline(0, 33, TOP_W, UI_PANEL3);
    ui_text(title, 12, 7, 0.7f, UI_TEXT);
    if (right && right[0]) {
        char buffer[64];
        ellipsize(right, buffer, sizeof(buffer), 0.5f, 200.0f);
        ui_text_right(buffer, TOP_W - 12, 10, 0.5f, UI_MUTED);
    }
}

static void draw_bottom_header(const char *title, bool back) {
    ui_rect(0, 0, BOTTOM_W, 30, UI_PANEL);
    ui_hline(0, 29, BOTTOM_W, UI_PANEL3);
    ui_text(title, 10, 6, 0.6f, UI_TEXT);
    if (back) draw_button(252, 4, 60, 22, S("НАЗАД", "BACK", "НАЗАД"), UI_PANEL2, UI_MUTED, 0.42f);
}

static bool bottom_back_hit(int tx, int ty) {
    return point_in(252, 4, 60, 22, tx, ty);
}

static void draw_spinner(float cx, float cy, float radius) {
    u64 phase = now_ms() % 1200;
    float base = (float)phase / 1200.0f * 2.0f * PI_F;
    for (int i = 0; i < 8; i++) {
        float angle = base + (float)i * PI_F / 4.0f;
        u8 alpha = (u8)(60 + i * 24);
        ui_dot(cx + cosf(angle) * radius, cy + sinf(angle) * radius, 3.2f,
               C2D_Color32(122, 204, 94, alpha));
    }
}

static u32 clock_text_color(int ms) {
    if (ms >= 0 && ms < 20000) return UI_DANGER;
    return UI_TEXT;
}

static void draw_clock_box(float x, float y, float w, float h, int ms, bool active) {
    ui_rect(x, y, w, h, active ? UI_PANEL3 : UI_PANEL2);
    ui_border(x, y, w, h, active ? 2.0f : 1.0f,
              active ? UI_ACCENT : UI_PANEL3);
    char text[24];
    if (ms < 0) {
        snprintf(text, sizeof(text), "--:--");
    } else {
        format_clock(ms, text, sizeof(text));
    }
    ui_text_right(text, x + w - 8, y + (h - ui_line_height() * 0.78f) * 0.5f - 1.0f, 0.78f,
                  active ? clock_text_color(ms) : UI_MUTED);
}

static void draw_toast(void) {
    if (!g_toast[0] || now_ms() >= g_toast_until) return;
    char text[160];
    ellipsize(g_toast, text, sizeof(text), 0.5f, 360.0f);
    float width = ui_text_width(text, 0.5f) + 20.0f;
    if (width < 80.0f) width = 80.0f;
    if (width > 380.0f) width = 380.0f;
    ui_depth_offset(OVERLAY_DEPTH);
    ui_rect((TOP_W - width) * 0.5f, 214, width, 20, C2D_Color32(0, 0, 0, 210));
    ui_text_centered(text, TOP_W * 0.5f, 216, 0.5f, UI_TEXT);
    ui_depth_offset(0.0f);
}

static void build_moves_text(char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    const char *starts[256];
    int lengths[256];
    int count = 0;
    const char *p = g_game.info.moves;
    while (p && *p && count < 256) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != ' ') p++;
        starts[count] = start;
        lengths[count] = (int)(p - start);
        count++;
    }
    if (g_game.pending && g_game.pending_uci[0] && count < 256) {
        starts[count] = g_game.pending_uci;
        lengths[count] = (int)strlen(g_game.pending_uci);
        count++;
    }
    if (count == 0) {
        snprintf(out, out_size, S("Ходов пока нет", "No moves yet", "Ходів ще немає"));
        return;
    }

    int first = count > 4 ? count - 4 : 0;
    if (first % 2 != 0) first++;
    if (first < 0) first = 0;
    for (int i = first; i < count; i++) {
        char token[8];
        int len = lengths[i];
        if (len > (int)sizeof(token) - 1) len = (int)sizeof(token) - 1;
        memcpy(token, starts[i], (size_t)len);
        token[len] = '\0';
        if (i % 2 == 0) {
            char number[16];
            snprintf(number, sizeof(number), "%d. ", i / 2 + 1);
            append_str(out, out_size, number);
        }
        append_str(out, out_size, token);
        append_str(out, out_size, (i % 2 == 0) ? " " : "\n");
    }
}

static void draw_rating_row(const char *label, int rating, float y) {
    ui_text(label, 20, y, 0.45f, UI_MUTED);
    char value[16];
    snprintf(value, sizeof(value), "%d", rating > 0 ? rating : 0);
    ui_text_right(value, 184, y, 0.45f, UI_TEXT);
}

static void draw_login_top(void) {
    draw_top_header("LICHESS 3DS", NULL);

    if (g_login_state == LOGIN_VALIDATING) {
        ui_text(S("Проверяем токен Lichess", "Checking Lichess token", "Перевіряємо токен Lichess"), 20, 58, 0.72f, UI_TEXT);
        draw_spinner(200, 112, 24);
        ui_text_centered(S("Соединение с lichess.org...", "Connecting to lichess.org...", "З'єднання з lichess.org..."), 200, 150, 0.55f, UI_MUTED);
        if (g_have_token) {
            ui_text_centered(S("Токен будет сохранён на SD-карте", "Token will be saved to the SD card", "Токен буде збережено на SD-карті"), 200, 174, 0.42f,
                             UI_DIM);
        }
        return;
    }

    ui_text(S("Шахматы онлайн для Nintendo 3DS", "Online chess for Nintendo 3DS", "Шахи онлайн для Nintendo 3DS"), 16, 44, 0.6f, UI_MUTED);
    ui_text(S("1. Создайте личный API-токен:", "1. Create a personal API token:", "1. Створіть особистий API-токен:"), 16, 70, 0.55f, UI_TEXT);
    ui_text("lichess.org/account/oauth/token", 26, 88, 0.48f, UI_ACCENT);
    ui_text(S("2. Включите права:", "2. Enable permissions:", "2. Увімкніть права:"), 16, 112, 0.55f, UI_TEXT);
    draw_button(26, 130, 94, 22, "board:play", UI_PANEL2, UI_GOLD, 0.42f);
    draw_button(128, 130, 132, 22, "challenge:write", UI_PANEL2, UI_GOLD, 0.42f);

    if (g_login_error[0]) {
        ui_rect(12, 160, 376, 62, C2D_Color32(58, 25, 30, 255));
        ui_border(12, 160, 376, 62, 1.0f, UI_DANGER);
        ui_text(S("Ошибка входа", "Login error", "Помилка входу"), 22, 166, 0.48f, UI_DANGER);
        char error[128];
        ellipsize(g_login_error, error, sizeof(error), 0.44f, 350.0f);
        ui_text(error, 22, 184, 0.44f, UI_TEXT);
        ui_text(S("Нажмите A, чтобы ввести новый токен.", "Press A to enter a new token.", "Натисніть A, щоб ввести новий токен."), 22, 202, 0.38f, UI_MUTED);
    } else {
        ui_text(S("3. Скопируйте токен в файл:", "3. Copy the token to a file:", "3. Скопіюйте токен у файл:"), 16, 164, 0.55f, UI_TEXT);
        ui_text("/3ds/lichess3ds/token.txt", 26, 182, 0.48f, UI_ACCENT);
        ui_text(S("или введите его на нижнем экране.", "or enter it on the bottom screen.", "або введіть його на нижньому екрані."), 16, 204, 0.45f, UI_MUTED);
        ui_text(S("Токен хранится на SD в открытом виде.", "Token is stored on SD in plain text.", "Токен зберігається на SD у відкритому вигляді."), 16, 222, 0.38f, UI_DIM);
    }
}

static void draw_login_bottom(void) {
    draw_bottom_header(S("ВХОД", "LOGIN", "ВХІД"), false);

    if (g_login_state == LOGIN_VALIDATING) {
        draw_spinner(160, 92, 26);
        ui_text_centered(S("Проверка токена...", "Checking token...", "Перевірка токена..."), 160, 132, 0.65f, UI_TEXT);
        ui_text_centered(S("Подождите несколько секунд", "Please wait a few seconds", "Зачекайте кілька секунд"), 160, 158, 0.45f, UI_MUTED);
        return;
    }

    draw_button(20, 44, 280, 46,
                g_login_state == LOGIN_ERROR ? S("НОВЫЙ ТОКЕН", "NEW TOKEN", "НОВИЙ ТОКЕН") : S("ВВЕСТИ ТОКЕН", "ENTER TOKEN", "ВВЕСТИ ТОКЕН"),
                UI_ACCENT, UI_ON_ACCENT, 0.65f);
    draw_button(20, 100, 280, 38, S("ЗАГРУЗИТЬ ИЗ ФАЙЛА", "LOAD FROM FILE", "ЗАВАНТАЖИТИ З ФАЙЛУ"), UI_PANEL2, UI_TEXT, 0.55f);
    if (g_have_token) {
        draw_button(20, 148, 280, 38, S("ПОВТОРИТЬ ПРОВЕРКУ", "RETRY CHECK", "ПОВТОРИТИ ПЕРЕВІРКУ"), UI_BLUE, UI_TEXT, 0.55f);
    }
    ui_text_centered(S("Токен нужен только для игры онлайн.", "Token is only needed for online play.", "Токен потрібен лише для гри онлайн."), 160, 204, 0.4f, UI_MUTED);
    ui_text_centered(S("START — выход", "START — exit", "START — вихід"), 160, 224, 0.38f, UI_DIM);
}

static void draw_lobby_top(void) {
    draw_top_header("LICHESS 3DS", g_account.username);

    ui_rect(12, 44, 182, 132, UI_PANEL);
    ui_border(12, 44, 182, 132, 1.0f, UI_PANEL3);
    ui_text(S("АККАУНТ", "ACCOUNT", "АКАУНТ"), 20, 52, 0.4f, UI_MUTED);
    char name[40];
    ellipsize(g_account.username, name, sizeof(name), 0.7f, 160.0f);
    ui_text(name, 20, 68, 0.7f, UI_ACCENT);
    draw_rating_row(S("Пуля", "Bullet", "Куля"), g_account.rating_bullet, 100);
    draw_rating_row(S("Блиц", "Blitz", "Бліц"), g_account.rating_blitz, 118);
    draw_rating_row(S("Рапид", "Rapid", "Рапід"), g_account.rating_rapid, 136);
    ui_text(S("Токен сохранён на SD", "Token saved to SD", "Токен збережено на SD"), 20, 158, 0.4f, UI_DIM);

    ui_rect(206, 44, 182, 132, UI_PANEL);
    ui_border(206, 44, 182, 132, 1.0f, UI_PANEL3);
    ui_text(S("СЕТЬ", "NETWORK", "МЕРЕЖА"), 214, 52, 0.4f, UI_MUTED);

    bool connected = g_events && ndjson_connected(g_events);
    u32 dot_color = connected ? UI_ACCENT : (g_events ? UI_GOLD : UI_DANGER);
    const char *event_text = connected ? S("События: онлайн", "Events: online", "Події: онлайн")
                                       : (g_events ? S("События: подключение...", "Events: connecting...", "Події: підключення...")
                                                   : S("События: офлайн", "Events: offline", "Події: офлайн"));
    ui_dot(220, 75, 4.0f, dot_color);
    ui_text(event_text, 230, 68, 0.42f, UI_TEXT);

    ui_text(S("Вызовы", "Challenges", "Виклики"), 214, 94, 0.42f, UI_MUTED);
    char count[16];
    snprintf(count, sizeof(count), "%d", g_challenge_count);
    ui_text_right(count, 380, 94, 0.5f, g_challenge_count > 0 ? UI_GOLD : UI_TEXT);

    ui_text(S("Партия", "Game", "Партія"), 214, 112, 0.42f, UI_MUTED);
    ui_text_right(g_game.active ? g_game.id : "—", 380, 112, 0.42f, UI_TEXT);

    ui_text(S("Токен", "Token", "Токен"), 214, 130, 0.42f, UI_MUTED);
    ui_text_right(S("на SD", "on SD", "на SD"), 380, 130, 0.42f, UI_TEXT);

    if (g_event_error[0] && !connected) {
        char error[64];
        ellipsize(g_event_error, error, sizeof(error), 0.38f, 166.0f);
        ui_text(error, 214, 150, 0.38f, UI_DANGER);
    }

    ui_rect(0, 190, TOP_W, 50, UI_PANEL);
    ui_hline(0, 190, TOP_W, UI_PANEL3);
    ui_text(S("A — выбрать   B — назад   START — выход", "A — select   B — back   START — exit", "A — вибрати   B — назад   START — вихід"), 12, 198, 0.44f, UI_MUTED);
    ui_text("Lichess Board API • v" APP_VERSION " • Old 3DS", 12, 216, 0.4f, UI_DIM);
}

static void draw_lobby_bottom(void) {
    draw_bottom_header(S("МЕНЮ", "MENU", "МЕНЮ"), false);

    static const char *titles[5] = {
        S("БЫСТРАЯ ИГРА", "QUICK GAME", "ШВИДКА ГРА"),
        S("ВЫЗВАТЬ ДРУГА", "CHALLENGE FRIEND", "ВИКЛИКАТИ ДРУГА"),
        S("ИГРА С КОМПЬЮТЕРОМ", "PLAY COMPUTER", "ГРА З КОМП'ЮТЕРОМ"),
        S("ВХОДЯЩИЕ ВЫЗОВЫ", "INCOMING", "ВХІДНІ ВИКЛИКИ"),
        S("ВЫЙТИ ИЗ АККАУНТА", "LOG OUT", "ВИЙТИ З АКАУНТА"),
    };
    char incoming[48];
    snprintf(incoming, sizeof(incoming), S("%d новых", "%d new", "%d нових"), g_challenge_count);
    const char *subs[5] = {
        S("рапид / классика", "rapid / classical", "рапід / класика"),
        S("по имени пользователя", "by username", "за іменем користувача"),
        S("Stockfish, уровни 1–8", "Stockfish, levels 1–8", "Stockfish, рівні 1–8"),
        incoming,
        S("удалить токен с SD", "remove token from SD", "видалити токен з SD"),
    };

    for (int i = 0; i < 5; i++) {
        float y = 38.0f + (float)i * 38.0f;
        bool highlight = i == 3 && g_challenge_count > 0;
        u32 background = highlight ? UI_PANEL3 : UI_PANEL;
        u32 foreground = highlight ? UI_GOLD : UI_TEXT;
        draw_button2(12, y, 296, 34, titles[i], subs[i], background, foreground,
                     UI_MUTED, 0.55f, 0.4f);
        if (g_lobby_selected == i) draw_selected_border(12, y, 296, 34);
    }

    if (g_logout_confirm) {
        ui_rect(0, 0, BOTTOM_W, 240, C2D_Color32(0, 0, 0, 220));
        ui_text_centered(S("Выйти из аккаунта?", "Log out?", "Вийти з акаунта?"), 160, 60, 0.72f, UI_TEXT);
        ui_text_centered(S("Токен будет удалён с SD-карты.", "Token will be removed from the SD card.", "Токен буде видалено з SD-карти."), 160, 92, 0.45f, UI_MUTED);
        draw_button(34, 132, 68, 38, S("ДА", "YES", "ТАК"), UI_DANGER, UI_TEXT, 0.55f);
        draw_button(118, 132, 68, 38, S("НЕТ", "NO", "НІ"), UI_PANEL2, UI_TEXT, 0.55f);
        ui_text_centered(S("B — отмена", "B — cancel", "B — скасувати"), 160, 190, 0.42f, UI_DIM);
    }
}

static void draw_quick_top(void) {
    draw_top_header(S("БЫСТРАЯ ИГРА", "QUICK GAME", "ШВИДКА ГРА"), NULL);
    ui_text(S("Публичный поиск соперника по рейтингу.", "Public opponent search by rating.", "Публічний пошук суперника за рейтингом."), 16, 48, 0.58f, UI_TEXT);
    ui_text(S("Board API разрешает рапид и классику.", "Board API allows rapid and classical.", "Board API дозволяє рапід і класику."), 16, 68, 0.48f, UI_MUTED);

    const TimeOption *option = &QUICK_TIMES[g_quick_selected];
    ui_rect(16, 96, 368, 72, UI_PANEL);
    ui_border(16, 96, 368, 72, 1.0f, UI_PANEL3);
    ui_text(option->clock, 28, 106, 1.05f, UI_TEXT);
    ui_text(option->name, 158, 110, 0.68f, UI_ACCENT);
    ui_text(g_quick_rated ? S("Рейтинговая партия", "Rated game", "Рейтингова партія") : S("Без рейтинга", "Unrated", "Без рейтингу"), 158, 136,
            0.44f, UI_MUTED);
    ui_text(S("Противник будет найден автоматически.", "Opponent will be found automatically.", "Суперника буде знайдено автоматично."), 16, 184, 0.44f, UI_MUTED);
    ui_text(S("Не закрывайте приложение во время поиска.", "Do not close the app while searching.", "Не закривайте додаток під час пошуку."), 16, 202, 0.44f, UI_DANGER);
    ui_text(S("X — рейтинг   B — назад", "X — rated   B — back", "X — рейтинг   B — назад"), 16, 220, 0.4f, UI_DIM);
}

static void draw_quick_bottom(void) {
    draw_bottom_header(S("ВРЕМЯ", "TIME", "ЧАС"), true);
    for (int i = 0; i < QUICK_COUNT; i++) {
        int col = i % 2;
        int row = i / 2;
        float x = 12.0f + (float)col * 152.0f;
        float y = 34.0f + (float)row * 46.0f;
        bool selected = i == g_quick_selected;
        draw_button2(x, y, 144, 40, QUICK_TIMES[i].clock, QUICK_TIMES[i].name,
                     selected ? UI_ACCENT_D : UI_PANEL, UI_TEXT, UI_MUTED,
                     0.62f, 0.42f);
        if (selected) draw_selected_border(x, y, 144, 40);
    }
    draw_button(12, 182, 140, 26, g_quick_rated ? S("РЕЙТИНГОВАЯ", "RATED", "РЕЙТИНГОВА") : S("БЕЗ РЕЙТИНГА", "UNRATED", "БЕЗ РЕЙТИНГУ"),
                g_quick_rated ? UI_BLUE : UI_PANEL2, UI_TEXT, 0.42f);
    draw_button(164, 182, 144, 26, S("ИСКАТЬ", "SEARCH", "ШУКАТИ"), UI_ACCENT, UI_ON_ACCENT, 0.52f);
    ui_text_centered(S("A — искать   X — рейтинг", "A — search   X — rated", "A — шукати   X — рейтинг"), 160, 220, 0.42f, UI_DIM);
}

static void draw_challenge_top(void) {
    draw_top_header(S("ВЫЗОВ ДРУГУ", "CHALLENGE FRIEND", "ВИКЛИК ДРУГУ"), NULL);
    ui_text(S("Отправьте вызов игроку Lichess.", "Send a challenge to a Lichess player.", "Надішліть виклик гравцю Lichess."), 16, 48, 0.58f, UI_TEXT);
    ui_text(S("Кому:", "To:", "Кому:"), 16, 78, 0.42f, UI_MUTED);
    ui_text(g_friend_user[0] ? g_friend_user : S("не указано", "not set", "не вказано"), 26, 94, 0.7f,
            g_friend_user[0] ? UI_ACCENT : UI_DANGER);

    const TimeOption *option = &FRIEND_TIMES[g_friend_selected];
    ui_rect(16, 130, 368, 64, UI_PANEL);
    ui_border(16, 130, 368, 64, 1.0f, UI_PANEL3);
    ui_text(option->clock, 28, 138, 0.95f, UI_TEXT);
    ui_text(option->name, 158, 140, 0.65f, UI_ACCENT);
    ui_text(g_friend_rated ? S("Рейтинговая", "Rated", "Рейтингова") : S("Без рейтинга", "Unrated", "Без рейтингу"), 158, 164, 0.44f,
            UI_MUTED);
    ui_text(S("Соперник должен принять вызов.", "Opponent must accept the challenge.", "Суперник має прийняти виклик."), 16, 208, 0.4f, UI_MUTED);
}

static void draw_challenge_bottom(void) {
    draw_bottom_header(S("ВЫЗОВ", "CHALLENGE", "ВИКЛИК"), true);

    char user[80];
    if (g_friend_user[0]) {
        snprintf(user, sizeof(user), S("ИМЯ: %s", "NAME: %s", "ІМ'Я: %s"), g_friend_user);
    } else {
        snprintf(user, sizeof(user), S("УКАЗАТЬ ИМЯ", "SET NAME", "ВКАЗАТИ ІМ'Я"));
    }
    draw_button(12, 32, 296, 28, user, UI_PANEL2, g_friend_user[0] ? UI_TEXT : UI_GOLD,
                0.48f);

    for (int i = 0; i < FRIEND_COUNT; i++) {
        int col = i % 2;
        int row = i / 2;
        float x = 12.0f + (float)col * 152.0f;
        float y = 66.0f + (float)row * 42.0f;
        bool selected = i == g_friend_selected;
        draw_button2(x, y, 144, 38, FRIEND_TIMES[i].clock, FRIEND_TIMES[i].name,
                     selected ? UI_ACCENT_D : UI_PANEL, UI_TEXT, UI_MUTED,
                     0.58f, 0.4f);
        if (selected) draw_selected_border(x, y, 144, 38);
    }

    draw_button(12, 192, 140, 26, g_friend_rated ? S("РЕЙТИНГОВАЯ", "RATED", "РЕЙТИНГОВА") : S("БЕЗ РЕЙТИНГА", "UNRATED", "БЕЗ РЕЙТИНГУ"),
                g_friend_rated ? UI_BLUE : UI_PANEL2, UI_TEXT, 0.42f);
    draw_button(164, 192, 144, 26, S("ОТПРАВИТЬ", "SEND", "НАДІСЛАТИ"), UI_ACCENT, UI_ON_ACCENT, 0.5f);
    ui_text_centered(S("A — отправить   X — рейтинг   Y — имя", "A — send   X — rated   Y — name", "A — надіслати   X — рейтинг   Y — ім'я"), 160, 222, 0.4f,
                     UI_DIM);
}

static const char *ai_level_name(int level) {
    switch (level) {
        case 1: return S("Новичок", "Beginner", "Новачок");
        case 2: return S("Лёгкий", "Easy", "Легкий");
        case 3: return S("Средний", "Medium", "Середній");
        case 4: return S("Сложный", "Hard", "Складний");
        case 5: return S("Сильный", "Strong", "Сильний");
        case 6: return S("Очень сильный", "Very strong", "Дуже сильний");
        case 7: return S("Эксперт", "Expert", "Експерт");
        default: return S("Максимум", "Maximum", "Максимум");
    }
}

static void draw_ai_top(void) {
    draw_top_header(S("ИГРА С КОМПЬЮТЕРОМ", "PLAY COMPUTER", "ГРА З КОМП'ЮТЕРОМ"), NULL);
    ui_text(S("Соперник — Stockfish Lichess.", "Opponent: Lichess Stockfish.", "Суперник — Stockfish Lichess."), 16, 48, 0.58f, UI_TEXT);
    char level[64];
    snprintf(level, sizeof(level), S("Уровень %d — %s", "Level %d — %s", "Рівень %d — %s"), g_ai_level, ai_level_name(g_ai_level));
    ui_text(level, 16, 78, 0.68f, UI_ACCENT);
    ui_text(S("Партия без рейтинга.", "Unrated game.", "Партія без рейтингу."), 16, 108, 0.48f, UI_MUTED);
    ui_text(S("Здесь компьютер — официальный соперник Lichess.", "The computer is an official Lichess opponent.", "Тут комп'ютер — офіційний суперник Lichess."), 16, 146, 0.42f,
            UI_MUTED);
    ui_text(S("В играх с людьми помощь движка запрещена.", "Engine help is forbidden in human games.", "У грі з людьми допомога движка заборонена."), 16, 164, 0.42f, UI_DIM);
    ui_text(S("Выберите уровень и контроль времени.", "Choose level and time control.", "Виберіть рівень і контроль часу."), 16, 196, 0.42f, UI_MUTED);
}

static void draw_ai_bottom(void) {
    draw_bottom_header(S("КОМПЬЮТЕР", "COMPUTER", "КОМП'ЮТЕР"), true);
    ui_text(S("УРОВЕНЬ", "LEVEL", "РІВЕНЬ"), 12, 38, 0.38f, UI_MUTED);
    for (int i = 0; i < 8; i++) {
        int col = i % 4;
        int row = i / 4;
        float x = 12.0f + (float)col * 72.0f;
        float y = 48.0f + (float)row * 38.0f;
        char label[8];
        snprintf(label, sizeof(label), "%d", i + 1);
        bool selected = g_ai_level == i + 1;
        draw_button(x, y, 68, 34, label, selected ? UI_ACCENT_D : UI_PANEL,
                    selected ? UI_TEXT : UI_MUTED, 0.58f);
        if (selected) draw_selected_border(x, y, 68, 34);
    }

    ui_text(S("ВРЕМЯ", "TIME", "ЧАС"), 12, 128, 0.38f, UI_MUTED);
    for (int i = 0; i < AI_COUNT; i++) {
        float x = 12.0f + (float)i * 76.0f;
        bool selected = i == g_ai_selected;
        draw_button2(x, 142, 68, 34, AI_TIMES[i].clock, AI_TIMES[i].name,
                     selected ? UI_ACCENT_D : UI_PANEL, UI_TEXT, UI_MUTED,
                     0.5f, 0.38f);
        if (selected) draw_selected_border(x, 142, 68, 34);
    }

    draw_button(12, 190, 296, 30, S("НАЧАТЬ ПАРТИЮ", "START GAME", "ПОЧАТИ ПАРТІЮ"), UI_ACCENT, UI_ON_ACCENT, 0.55f);
    ui_text_centered(S("A — начать   B — назад", "A — start   B — back", "A — почати   B — назад"), 160, 222, 0.4f, UI_DIM);
}

static int challenge_window_start(void) {
    int first = g_challenge_selected - 1;
    if (first < 0) first = 0;
    if (first > g_challenge_count - 3) first = g_challenge_count - 3;
    if (first < 0) first = 0;
    return first;
}

static void draw_incoming_top(void) {
    draw_top_header(S("ВХОДЯЩИЕ ВЫЗОВЫ", "INCOMING", "ВХІДНІ ВИКЛИКИ"), NULL);

    if (g_challenge_count == 0) {
        ui_text_centered(S("Пока нет входящих вызовов.", "No incoming challenges yet.", "Поки немає вхідних викликів."), 200, 100, 0.68f, UI_TEXT);
        ui_text_centered(S("Они появятся здесь автоматически.", "They will appear here automatically.", "Вони з'являться тут автоматично."), 200, 130, 0.48f,
                         UI_MUTED);
        ui_text_centered(S("Можно отправить вызов другу или искать игру.", "You can challenge a friend or seek a game.", "Можна викликати друга або шукати гру."), 200, 158,
                         0.42f, UI_DIM);
        return;
    }

    g_challenge_selected = clamp_int(g_challenge_selected, 0, g_challenge_count - 1);
    const LichessChallenge *challenge = &g_challenges[g_challenge_selected];
    char name[64];
    snprintf(name, sizeof(name), "%s", challenge->name[0] ? challenge->name
                                                          : challenge->username);
    ui_text(name, 18, 48, 0.72f, UI_ACCENT);
    if (challenge->rating > 0) {
        char rating[24];
        snprintf(rating, sizeof(rating), "(%d)", challenge->rating);
        ui_text(rating, 18, 72, 0.45f, UI_MUTED);
    }

    char line[96];
    snprintf(line, sizeof(line), S("Контроль: %s • %s", "Time: %s • %s", "Контроль: %s • %s"),
             challenge->time_control[0] ? challenge->time_control : "?",
             speed_ru(challenge->speed));
    ui_text(line, 18, 104, 0.5f, UI_TEXT);
    snprintf(line, sizeof(line), S("%s • цвет: %s", "%s • color: %s", "%s • колір: %s"), rated_ru(challenge->rated),
             color_ru(challenge->color));
    ui_text(line, 18, 124, 0.5f, UI_TEXT);
    snprintf(line, sizeof(line), S("Вариант: %s", "Variant: %s", "Варіант: %s"),
             challenge->variant[0] ? challenge->variant : "Standard");
    ui_text(line, 18, 144, 0.45f, UI_MUTED);

    if (challenge_supported(challenge)) {
        ui_text(S("Формат поддерживается этим клиентом.", "Format supported by this client.", "Формат підтримується цим клієнтом."), 18, 172, 0.45f, UI_ACCENT);
    } else {
        ui_text(S("Формат не поддерживается клиентом.", "Format not supported by this client.", "Формат не підтримується клієнтом."), 18, 172, 0.45f, UI_DANGER);
    }
    ui_text(S("A — принять   X — отклонить   B — назад", "A — accept   X — decline   B — back", "A — прийняти   X — відхилити   B — назад"), 18, 206, 0.38f, UI_DIM);
}

static void draw_incoming_bottom(void) {
    draw_bottom_header(S("ВЫЗОВЫ", "CHALLENGES", "ВИКЛИКИ"), true);

    if (g_challenge_count == 0) {
        ui_text_centered(S("Нет вызовов", "No challenges", "Немає викликів"), 160, 100, 0.68f, UI_MUTED);
        ui_text_centered(S("Вызовы приходят через поток событий Lichess.", "Challenges arrive via the Lichess event stream.", "Виклики надходять через потік подій Lichess."), 160, 130,
                         0.4f, UI_DIM);
        return;
    }

    g_challenge_selected = clamp_int(g_challenge_selected, 0, g_challenge_count - 1);
    char count[24];
    snprintf(count, sizeof(count), "%d / %d", g_challenge_selected + 1,
             g_challenge_count);
    ui_text_right(count, 244, 8, 0.42f, UI_MUTED);

    int first = challenge_window_start();
    for (int row = 0; row < 3; row++) {
        int index = first + row;
        if (index >= g_challenge_count) break;
        const LichessChallenge *challenge = &g_challenges[index];
        float y = 34.0f + (float)row * 64.0f;
        ui_rect(8, y, 304, 58, UI_PANEL);
        ui_border(8, y, 304, 58, index == g_challenge_selected ? 2.0f : 1.0f,
                  index == g_challenge_selected ? UI_ACCENT : UI_PANEL3);

        char name[40];
        ellipsize(challenge->name[0] ? challenge->name : challenge->username,
                  name, sizeof(name), 0.55f, 150.0f);
        ui_text(name, 16, y + 6, 0.55f, UI_TEXT);
        if (challenge->rating > 0) {
            char rating[24];
            snprintf(rating, sizeof(rating), "%d", challenge->rating);
            ui_text_right(rating, 196, y + 8, 0.42f, UI_MUTED);
        }
        char detail[72];
        snprintf(detail, sizeof(detail), "%s • %s",
                 challenge->time_control[0] ? challenge->time_control : "?",
                 speed_ru(challenge->speed));
        ui_text(detail, 16, y + 28, 0.4f, UI_MUTED);
        if (!challenge_supported(challenge)) {
            ui_text(S("не поддерживается", "not supported", "не підтримується"), 16, y + 43, 0.38f, UI_DANGER);
        }

        bool supported = challenge_supported(challenge);
        draw_button(200, y + 4, 104, 22, S("ПРИНЯТЬ", "ACCEPT", "ПРИЙНЯТИ"),
                    supported ? UI_ACCENT : UI_PANEL2,
                    supported ? UI_ON_ACCENT : UI_DIM, 0.4f);
        draw_button(200, y + 30, 104, 22, S("ОТКЛ.", "DECLINE", "ВІДХИЛИТИ"), UI_DANGER, UI_TEXT, 0.4f);
    }

    if (g_challenge_count > 3) {
        ui_text_centered(S("ВВЕРХ / ВНИЗ — прокрутка", "UP / DOWN — scroll", "ВГОРУ / ВНИЗ — прокрутка"), 160, 226, 0.36f, UI_DIM);
    }
}

static void draw_waiting_top(void) {
    const char *title = g_wait_type == WAIT_MODE_SEEK
                            ? S("ПОИСК СОПЕРНИКА", "SEEKING GAME", "ПОШУК СУПЕРНИКА")
                            : (g_wait_type == WAIT_MODE_CHALLENGE ? S("ВЫЗОВ ОТПРАВЛЕН", "CHALLENGE SENT", "ВИКЛИК НАДІСЛАНО")
                                                             : S("ПАРТИЯ", "GAME", "ПАРТІЯ"));
    draw_top_header(title, NULL);
    draw_spinner(200, 84, 26);

    if (g_wait_error[0]) {
        ui_text_centered(S("Не получилось", "Failed", "Не вдалося"), 200, 124, 0.72f, UI_DANGER);
        char error[160];
        ellipsize(g_wait_error, error, sizeof(error), 0.48f, 350.0f);
        ui_text_centered(error, 200, 154, 0.48f, UI_TEXT);
        ui_text_centered(S("Нажмите кнопку ниже, чтобы вернуться.", "Press the button below to return.", "Натисніть кнопку нижче, щоб повернутися."), 200, 182, 0.42f,
                         UI_MUTED);
    } else {
        char message[128];
        ellipsize(g_wait_message, message, sizeof(message), 0.65f, 360.0f);
        ui_text_centered(message, 200, 124, 0.65f, UI_TEXT);
        if (g_wait_detail[0]) {
            ui_text_centered(g_wait_detail, 200, 154, 0.5f, UI_ACCENT);
        }
        char elapsed[32];
        format_elapsed(now_ms() - g_wait_started, elapsed, sizeof(elapsed));
        ui_text_centered(elapsed, 200, 180, 0.44f, UI_MUTED);
    }

    if (g_wait_type == WAIT_MODE_SEEK && !g_wait_error[0]) {
        ui_text_centered(S("Не закрывайте приложение во время поиска.", "Do not close the app while searching.", "Не закривайте додаток під час пошуку."), 200, 206,
                         0.4f, UI_DIM);
    } else if (g_wait_type == WAIT_MODE_CHALLENGE && !g_wait_error[0]) {
        ui_text_centered(S("Вызов будет отменён при закрытии.", "Challenge will be cancelled on exit.", "Виклик буде скасовано під час закриття."), 200, 206, 0.4f,
                         UI_DIM);
    }
}

static void draw_waiting_bottom(void) {
    draw_bottom_header(S("ОЖИДАНИЕ", "WAITING", "ОЧІКУВАННЯ"), false);
    const char *label = g_wait_error[0] ? S("В ЛОББИ", "LOBBY", "ДО ЛОБІ")
                                        : (g_wait_type == WAIT_MODE_ACCEPT ? S("В ЛОББИ", "LOBBY", "ДО ЛОБІ")
                                                                      : S("ОТМЕНИТЬ", "CANCEL", "СКАСУВАТИ"));
    draw_button(60, 78, 200, 46, label, g_wait_error[0] ? UI_ACCENT : UI_PANEL2,
                g_wait_error[0] ? UI_ON_ACCENT : UI_TEXT, 0.6f);
    ui_text_centered(S("B — назад", "B — back", "B — назад"), 160, 146, 0.44f, UI_MUTED);

    if (!g_events || !ndjson_connected(g_events)) {
        ui_text_centered(S("Поток событий переподключается...", "Event stream reconnecting...", "Потік подій перепідключається..."), 160, 188, 0.4f,
                         UI_GOLD);
    }
}

static void game_names(const char **opponent, const char **me, int *opponent_rating,
                       int *my_rating) {
    const char *white = g_game.info.white_name;
    const char *black = g_game.info.black_name;
    int white_rating = g_game.info.white_rating;
    int black_rating = g_game.info.black_rating;

    if (g_game.my_color == COLOR_BLACK) {
        *opponent = white;
        *me = black;
        *opponent_rating = white_rating;
        *my_rating = black_rating;
    } else {
        *opponent = black;
        *me = white;
        *opponent_rating = black_rating;
        *my_rating = white_rating;
    }

    if (!*opponent || !(*opponent)[0]) {
        *opponent = g_game.fallback_opponent[0] ? g_game.fallback_opponent : S("Соперник", "Opponent", "Суперник");
    }
    if (!*me || !(*me)[0]) {
        *me = g_account.username[0] ? g_account.username : S("Вы", "You", "Ви");
    }
    if (*opponent_rating <= 0 && g_game.my_color < 0) {
        *opponent_rating = g_game.fallback_rating;
    }
}

static void draw_game_top(void) {
    ui_draw_board(&g_game.board, g_game.orientation, BOARD_TOP_X, BOARD_TOP_Y,
                  BOARD_TOP_SQ, g_game.cursor, g_game.selected, g_game.last_from,
                  g_game.last_to, g_game.legal, g_game.legal_count);

    float x = 236.0f;
    float y = 8.0f;
    float w = 156.0f;
    float h = 224.0f;
    ui_rect(x, y, w, h, UI_PANEL);
    ui_border(x, y, w, h, 1.0f, UI_PANEL3);

    const char *opponent;
    const char *me;
    int opponent_rating;
    int my_rating;
    game_names(&opponent, &me, &opponent_rating, &my_rating);

    int my = g_game.my_color >= 0 ? g_game.my_color : COLOR_WHITE;
    int opponent_color = my ^ 1;

    char name[48];
    ellipsize(opponent, name, sizeof(name), 0.5f, 118.0f);
    ui_text(name, x + 8, y + 6, 0.5f, UI_TEXT);
    if (opponent_rating > 0) {
        char rating[20];
        snprintf(rating, sizeof(rating), "%d", opponent_rating);
        ui_text_right(rating, x + w - 8, y + 8, 0.38f, UI_MUTED);
    }
    draw_clock_box(x + 8, y + 24, w - 16, 30,
                   game_clock_ms(opponent_color),
                   !g_game.over && g_game.board.turn == opponent_color);

    char status[64];
    game_status_text(status, sizeof(status));
    char status_fit[64];
    ellipsize(status, status_fit, sizeof(status_fit), 0.5f, 140.0f);
    u32 status_color = UI_TEXT;
    if (g_game.over) status_color = UI_MUTED;
    else if (game_draw_offer_theirs() || game_draw_offer_mine()) status_color = UI_GOLD;
    else if (g_game.pending || g_game.send_queued || g_game.move_request_active) status_color = UI_GOLD;
    else if (!g_game.stream) status_color = UI_DANGER;
    else if (g_game.board.turn == g_game.my_color) {
        status_color = chess_in_check(&g_game.board, g_game.my_color) ? UI_DANGER
                                                                      : UI_ACCENT;
    } else status_color = UI_MUTED;
    ui_text(status_fit, x + 8, y + 58, 0.5f, status_color);

    ui_text(S("ХОДЫ", "MOVES", "ХОДИ"), x + 8, y + 98, 0.36f, UI_MUTED);
    char moves[192];
    build_moves_text(moves, sizeof(moves));
    ui_text(moves, x + 8, y + 110, 0.48f, UI_MUTED);

    if (g_game.error[0] && !g_game.stream) {
        char error[64];
        ellipsize(g_game.error, error, sizeof(error), 0.38f, 140.0f);
        ui_text(error, x + 8, y + 144, 0.38f, UI_DANGER);
    } else {
        char info[64];
        snprintf(info, sizeof(info), "%s • %s", rated_ru(g_game.info.rated),
                 speed_ru(g_game.info.speed));
        ui_text(info, x + 8, y + 144, 0.38f, UI_MUTED);
    }

    draw_clock_box(x + 8, y + 166, w - 16, 30, game_clock_ms(my),
                   !g_game.over && g_game.board.turn == my);

    ellipsize(me, name, sizeof(name), 0.5f, 118.0f);
    ui_text(name, x + 8, y + 202, 0.5f, UI_TEXT);
    if (my_rating > 0) {
        char rating[20];
        snprintf(rating, sizeof(rating), "%d", my_rating);
        ui_text_right(rating, x + w - 8, y + 204, 0.38f, UI_MUTED);
    }
}

static void draw_promotion_overlay(void) {
    ui_depth_offset(OVERLAY_DEPTH);
    ui_rect(6, 10, 220, 220, OVERLAY_BG);
    ui_text_centered(S("ВЫБЕРИТЕ ФИГУРУ", "CHOOSE PIECE", "ВИБЕРІТЬ ФІГУРУ"), 116, 30, 0.55f, UI_TEXT);
    static const int promos[4] = {PIECE_QUEEN, PIECE_ROOK, PIECE_BISHOP, PIECE_KNIGHT};
    static const char *labels[4] = {S("Ф", "Q", "Ф"), S("Л", "R", "Т"), S("С", "B", "С"), S("К", "N", "К")};
    int color = (g_game.my_color == COLOR_BLACK) ? COLOR_BLACK : COLOR_WHITE;
    for (int i = 0; i < 4; i++) {
        float x = 12.0f + (float)i * 54.0f;
        ui_rect(x, 82, 48, 70, UI_PANEL2);
        ui_border(x, 82, 48, 70, 1.0f, UI_PANEL3);
        ui_draw_piece(PIECE_MAKE(color, promos[i]), x + 4, 86, 40);
        ui_text_centered(labels[i], x + 24, 132, 0.5f, UI_TEXT);
    }
    ui_text_centered(S("B — отмена", "B — cancel", "B — скасувати"), 116, 186, 0.44f, UI_MUTED);
    ui_depth_offset(0.0f);
}

static void draw_confirm_overlay(void) {
    ui_depth_offset(OVERLAY_DEPTH);
    ui_rect(6, 10, 220, 220, OVERLAY_BG);
    const char *title = g_game.confirm == 2 ? S("Отменить партию?", "Abort game?", "Скасувати партію?") : S("Сдаться?", "Resign?", "Здатися?");
    const char *subtitle = g_game.confirm == 2
                               ? S("Доступно только до второго хода.", "Only available before move 2.", "Доступно лише до другого ходу.")
                               : S("Партия будет засчитана как поражение.", "The game will count as a loss.", "Партію буде зараховано як поразку.");
    ui_text_centered(title, 116, 54, 0.7f, UI_TEXT);
    ui_text_centered(subtitle, 116, 86, 0.42f, UI_MUTED);
    draw_button(34, 132, 68, 36, S("ДА", "YES", "ТАК"), UI_DANGER, UI_TEXT, 0.55f);
    draw_button(118, 132, 68, 36, S("НЕТ", "NO", "НІ"), UI_PANEL2, UI_TEXT, 0.55f);
    ui_text_centered(S("B — отмена", "B — cancel", "B — скасувати"), 116, 190, 0.42f, UI_DIM);
    ui_depth_offset(0.0f);
}

static void draw_draw_overlay(void) {
    ui_depth_offset(OVERLAY_DEPTH);
    ui_rect(6, 10, 220, 220, OVERLAY_BG);
    ui_text_centered(S("Соперник предлагает", "Opponent offers", "Суперник пропонує"), 116, 54, 0.55f, UI_TEXT);
    ui_text_centered(S("ничью", "a draw", "нічию"), 116, 76, 0.7f, UI_GOLD);
    draw_button(34, 132, 68, 36, S("ПРИНЯТЬ", "ACCEPT", "ПРИЙНЯТИ"), UI_ACCENT, UI_ON_ACCENT, 0.5f);
    draw_button(118, 132, 68, 36, S("ОТКЛ.", "DECLINE", "ВІДХИЛИТИ"), UI_PANEL2, UI_TEXT, 0.5f);
    ui_text_centered(S("B — отклонить", "B — decline", "B — відхилити"), 116, 190, 0.42f, UI_DIM);
    ui_depth_offset(0.0f);
}

static void draw_game_over_overlay(void) {
    ui_depth_offset(OVERLAY_DEPTH);
    ui_rect(0, 0, BOTTOM_W, 240, OVERLAY_BG);
    ui_text_centered(S("ПАРТИЯ ЗАВЕРШЕНА", "GAME OVER", "ПАРТІЮ ЗАВЕРШЕНО"), 160, 32, 0.55f, UI_MUTED);

    char result[96];
    game_result_text(result, sizeof(result));
    char result_fit[96];
    ellipsize(result, result_fit, sizeof(result_fit), 0.72f, 290.0f);
    ui_text_centered(result_fit, 160, 72, 0.72f, UI_TEXT);

    char detail[96];
    snprintf(detail, sizeof(detail), S("Вы: %s", "You: %s", "Ви: %s"),
             g_game.my_color == COLOR_WHITE
                 ? S("белые", "white", "білі")
                 : (g_game.my_color == COLOR_BLACK ? S("чёрные", "black", "чорні") : "?"));
    ui_text_centered(detail, 160, 112, 0.45f, UI_MUTED);

    char detail2[96];
    snprintf(detail2, sizeof(detail2), "%s • %s", speed_ru(g_game.info.speed),
             rated_ru(g_game.info.rated));
    ui_text_centered(detail2, 160, 132, 0.42f, UI_DIM);

    draw_button(80, 164, 160, 42, S("В ЛОББИ", "LOBBY", "ДО ЛОБІ"), UI_ACCENT, UI_ON_ACCENT, 0.58f);
    ui_text_centered(S("A / B / START — в лобби", "A / B / START — lobby", "A / B / START — до лобі"), 160, 218, 0.42f, UI_DIM);
    ui_depth_offset(0.0f);
}

static void draw_game_bottom(void) {
    ui_draw_board(&g_game.board, g_game.orientation, BOARD_BOTTOM_X,
                  BOARD_BOTTOM_Y, BOARD_BOTTOM_SQ, g_game.cursor, g_game.selected,
                  g_game.last_from, g_game.last_to, g_game.legal, g_game.legal_count);

    bool can_act = g_game.active && !g_game.loading && !g_game.over &&
                   !g_game.action_pending && !g_game.pending && !g_game.send_queued &&
                   !g_game.move_request_active;
    bool my_offer = game_draw_offer_mine();
    const char *draw_label = my_offer ? S("НИЧЬЯ...", "DRAW...", "НІЧИЯ...") : S("НИЧЬЯ", "DRAW", "НІЧИЯ");
    u32 draw_bg = (can_act && !my_offer) ? UI_BLUE : UI_PANEL2;
    u32 draw_fg = (can_act && !my_offer) ? UI_TEXT : UI_DIM;
    draw_button(232, 10, 82, 36, draw_label, draw_bg, draw_fg, 0.5f);
    draw_button(232, 52, 82, 36, S("СДАТЬСЯ", "RESIGN", "ЗДАТИСЯ"), can_act ? UI_DANGER : UI_PANEL2,
                can_act ? UI_TEXT : UI_DIM, 0.5f);
    draw_button(232, 94, 82, 36, S("ПОВЕРНУТЬ", "FLIP", "ПОВЕРНУТИ"), UI_PANEL2, UI_TEXT, 0.5f);
    if (game_abortable()) {
        draw_button(232, 136, 82, 36, S("ОТМЕНИТЬ", "ABORT", "СКАСУВАТИ"), UI_GOLD, UI_ON_GOLD, 0.5f);
    }

    if (g_game.promo_active) {
        draw_promotion_overlay();
    } else if (g_game.confirm) {
        draw_confirm_overlay();
    } else if (g_game.over) {
        draw_game_over_overlay();
    } else if (game_draw_offer_theirs()) {
        draw_draw_overlay();
    }
}

static void draw_top_screen(void) {
    switch (g_screen) {
        case SCREEN_LOGIN: draw_login_top(); break;
        case SCREEN_LOBBY: draw_lobby_top(); break;
        case SCREEN_QUICK: draw_quick_top(); break;
        case SCREEN_CHALLENGE: draw_challenge_top(); break;
        case SCREEN_AI: draw_ai_top(); break;
        case SCREEN_INCOMING: draw_incoming_top(); break;
        case SCREEN_WAITING: draw_waiting_top(); break;
        case SCREEN_GAME: draw_game_top(); break;
        default: break;
    }
}

static void draw_bottom_screen(void) {
    switch (g_screen) {
        case SCREEN_LOGIN: draw_login_bottom(); break;
        case SCREEN_LOBBY: draw_lobby_bottom(); break;
        case SCREEN_QUICK: draw_quick_bottom(); break;
        case SCREEN_CHALLENGE: draw_challenge_bottom(); break;
        case SCREEN_AI: draw_ai_bottom(); break;
        case SCREEN_INCOMING: draw_incoming_bottom(); break;
        case SCREEN_WAITING: draw_waiting_bottom(); break;
        case SCREEN_GAME: draw_game_bottom(); break;
        default: break;
    }
}

void app_draw(void) {
    ui_frame_begin();
    ui_scene_top();
    draw_top_screen();
    draw_toast();
    ui_scene_bottom();
    draw_bottom_screen();
    ui_frame_end();
}

static void back_to_lobby(void) {
    g_screen = SCREEN_LOBBY;
    g_lobby_selected = 0;
}

static void logout_account(void) {
    events_close();
    wait_close_stream();
    game_cancel_move_request();
    game_stop_stream();
    memset(&g_game, 0, sizeof(g_game));
    delete_token_file();
    g_token[0] = '\0';
    g_have_token = false;
    net_set_token("");
    memset(&g_account, 0, sizeof(g_account));
    memset(g_challenges, 0, sizeof(g_challenges));
    g_challenge_count = 0;
    g_login_state = LOGIN_IDLE;
    g_login_error[0] = '\0';
    g_logout_confirm = false;
    g_screen = SCREEN_LOGIN;
    toast(S("Вы вышли из аккаунта", "Signed out", "Ви вийшли з акаунта"));
}

static void login_input(u32 keys, bool touched, int tx, int ty) {
    if (g_login_state == LOGIN_VALIDATING) return;

    if ((keys & KEY_A) || (touched && point_in(20, 44, 280, 46, tx, ty))) {
        enter_token();
        return;
    }
    if ((keys & KEY_Y) || (touched && point_in(20, 100, 280, 38, tx, ty))) {
        load_token_from_file();
        return;
    }
    if (g_have_token &&
        ((keys & KEY_X) || (touched && point_in(20, 148, 280, 38, tx, ty)))) {
        login_start_validate();
    }
}

static void lobby_activate(int index) {
    switch (index) {
        case 0:
            g_screen = SCREEN_QUICK;
            break;
        case 1:
            g_screen = SCREEN_CHALLENGE;
            break;
        case 2:
            g_screen = SCREEN_AI;
            break;
        case 3:
            g_screen = SCREEN_INCOMING;
            g_challenge_selected = clamp_int(g_challenge_selected, 0,
                                             g_challenge_count > 0
                                                 ? g_challenge_count - 1
                                                 : 0);
            break;
        case 4:
            g_logout_confirm = true;
            break;
        default:
            break;
    }
}

static void lobby_input(u32 keys, bool touched, int tx, int ty) {
    if (g_logout_confirm) {
        if (keys & KEY_B) {
            g_logout_confirm = false;
            return;
        }
        if (touched && point_in(34, 132, 68, 38, tx, ty)) {
            logout_account();
            return;
        }
        if (touched && point_in(118, 132, 68, 38, tx, ty)) {
            g_logout_confirm = false;
            return;
        }
        if (keys & KEY_A) {
            logout_account();
        }
        return;
    }

    if (keys & KEY_DUP) {
        g_lobby_selected = (g_lobby_selected + 4) % 5;
    }
    if (keys & KEY_DDOWN) {
        g_lobby_selected = (g_lobby_selected + 1) % 5;
    }

    int activate = -1;
    if (keys & KEY_A) activate = g_lobby_selected;
    if (touched) {
        for (int i = 0; i < 5; i++) {
            float y = 38.0f + (float)i * 38.0f;
            if (point_in(12, y, 296, 34, tx, ty)) {
                g_lobby_selected = i;
                activate = i;
                break;
            }
        }
    }
    if (activate >= 0) lobby_activate(activate);
}

static void quick_start(void) {
    const TimeOption *option = &QUICK_TIMES[g_quick_selected];
    NdjsonStream *stream =
        lichess_seek_start(g_quick_rated, option->minutes, option->increment);
    if (!stream) {
        toast(S("Не удалось подключиться к Lichess", "Could not connect to Lichess", "Не вдалося підключитися до Lichess"));
        return;
    }
    char detail[112];
    snprintf(detail, sizeof(detail), "%s • %s", option->clock,
             rated_ru(g_quick_rated));
    wait_start(WAIT_MODE_SEEK, stream, "", S("Ищем соперника...", "Seeking opponent...", "Шукаємо суперника..."), detail);
}

static void quick_input(u32 keys, bool touched, int tx, int ty) {
    if ((keys & KEY_B) || (touched && bottom_back_hit(tx, ty))) {
        back_to_lobby();
        return;
    }
    if (keys & KEY_DLEFT) g_quick_selected = clamp_int(g_quick_selected - 1, 0, QUICK_COUNT - 1);
    if (keys & KEY_DRIGHT) g_quick_selected = clamp_int(g_quick_selected + 1, 0, QUICK_COUNT - 1);
    if (keys & KEY_DUP) g_quick_selected = clamp_int(g_quick_selected - 2, 0, QUICK_COUNT - 1);
    if (keys & KEY_DDOWN) g_quick_selected = clamp_int(g_quick_selected + 2, 0, QUICK_COUNT - 1);
    if (keys & KEY_X) g_quick_rated = !g_quick_rated;
    if (keys & KEY_A) {
        quick_start();
        return;
    }

    if (!touched) return;
    for (int i = 0; i < QUICK_COUNT; i++) {
        int col = i % 2;
        int row = i / 2;
        float x = 12.0f + (float)col * 152.0f;
        float y = 34.0f + (float)row * 46.0f;
        if (point_in(x, y, 144, 40, tx, ty)) {
            g_quick_selected = i;
            return;
        }
    }
    if (point_in(12, 182, 140, 26, tx, ty)) {
        g_quick_rated = !g_quick_rated;
    } else if (point_in(164, 182, 144, 26, tx, ty)) {
        quick_start();
    }
}

static void edit_friend_user(void) {
    char buffer[40];
    snprintf(buffer, sizeof(buffer), "%s", g_friend_user);
    if (!ui_keyboard(S("Имя игрока Lichess", "Lichess username", "Ім'я гравця Lichess"), buffer, sizeof(buffer), false)) return;
    trim(buffer);
    if (buffer[0] == '@') memmove(buffer, buffer + 1, strlen(buffer));
    if (strlen(buffer) < 2) {
        toast(S("Введите имя игрока", "Enter a username", "Введіть ім'я гравця"));
        return;
    }
    snprintf(g_friend_user, sizeof(g_friend_user), "%s", buffer);
}

static void challenge_send(void) {
    if (!g_friend_user[0]) {
        toast(S("Сначала укажите имя игрока", "Set a username first", "Спочатку вкажіть ім'я гравця"));
        return;
    }
    const TimeOption *option = &FRIEND_TIMES[g_friend_selected];
    NdjsonStream *stream = lichess_challenge_create(
        g_friend_user, option->limit, option->increment, g_friend_rated);
    if (!stream) {
        toast(S("Не удалось отправить вызов", "Could not send challenge", "Не вдалося надіслати виклик"));
        return;
    }
    char detail[112];
    snprintf(detail, sizeof(detail), "%s • %s", option->clock,
             rated_ru(g_friend_rated));
    wait_start(WAIT_MODE_CHALLENGE, stream, g_friend_user, S("Вызов отправлен", "Challenge sent", "Виклик надіслано"), detail);
}

static void challenge_input(u32 keys, bool touched, int tx, int ty) {
    if ((keys & KEY_B) || (touched && bottom_back_hit(tx, ty))) {
        back_to_lobby();
        return;
    }
    if ((keys & KEY_Y) || (touched && point_in(12, 32, 296, 28, tx, ty))) {
        edit_friend_user();
        return;
    }
    if (keys & KEY_DLEFT) g_friend_selected = clamp_int(g_friend_selected - 1, 0, FRIEND_COUNT - 1);
    if (keys & KEY_DRIGHT) g_friend_selected = clamp_int(g_friend_selected + 1, 0, FRIEND_COUNT - 1);
    if (keys & KEY_DUP) g_friend_selected = clamp_int(g_friend_selected - 2, 0, FRIEND_COUNT - 1);
    if (keys & KEY_DDOWN) g_friend_selected = clamp_int(g_friend_selected + 2, 0, FRIEND_COUNT - 1);
    if (keys & KEY_X) g_friend_rated = !g_friend_rated;
    if (keys & KEY_A) {
        challenge_send();
        return;
    }

    if (!touched) return;
    for (int i = 0; i < FRIEND_COUNT; i++) {
        int col = i % 2;
        int row = i / 2;
        float x = 12.0f + (float)col * 152.0f;
        float y = 66.0f + (float)row * 42.0f;
        if (point_in(x, y, 144, 38, tx, ty)) {
            g_friend_selected = i;
            return;
        }
    }
    if (point_in(12, 196, 140, 26, tx, ty)) {
        g_friend_rated = !g_friend_rated;
    } else if (point_in(164, 196, 144, 26, tx, ty)) {
        challenge_send();
    }
}

static void ai_start(void) {
    const TimeOption *option = &AI_TIMES[g_ai_selected];
    char game_id[16] = {0};
    int color = -1;
    char error[160] = {0};
    if (!lichess_challenge_ai(g_ai_level, option->limit, option->increment, game_id,
                              sizeof(game_id), &color, error, sizeof(error))) {
        toast(S("Не удалось создать партию: %s", "Could not create game: %s", "Не вдалося створити партію: %s"),
              error[0] ? error : S("ошибка сети", "network error", "помилка мережі"));
        return;
    }
    char opponent[48];
    snprintf(opponent, sizeof(opponent), "Stockfish %d", g_ai_level);
    game_begin(game_id, color, opponent, 0);
}

static void ai_input(u32 keys, bool touched, int tx, int ty) {
    if ((keys & KEY_B) || (touched && bottom_back_hit(tx, ty))) {
        back_to_lobby();
        return;
    }
    if (keys & KEY_DLEFT) g_ai_level = clamp_int(g_ai_level - 1, 1, 8);
    if (keys & KEY_DRIGHT) g_ai_level = clamp_int(g_ai_level + 1, 1, 8);
    if (keys & KEY_DUP) g_ai_selected = clamp_int(g_ai_selected - 1, 0, AI_COUNT - 1);
    if (keys & KEY_DDOWN) g_ai_selected = clamp_int(g_ai_selected + 1, 0, AI_COUNT - 1);
    if (keys & KEY_A) {
        ai_start();
        return;
    }

    if (!touched) return;
    for (int i = 0; i < 8; i++) {
        int col = i % 4;
        int row = i / 4;
        float x = 12.0f + (float)col * 72.0f;
        float y = 48.0f + (float)row * 38.0f;
        if (point_in(x, y, 68, 34, tx, ty)) {
            g_ai_level = i + 1;
            return;
        }
    }
    for (int i = 0; i < AI_COUNT; i++) {
        float x = 12.0f + (float)i * 76.0f;
        if (point_in(x, 142, 68, 34, tx, ty)) {
            g_ai_selected = i;
            return;
        }
    }
    if (point_in(12, 190, 296, 30, tx, ty)) {
        ai_start();
    }
}

static void incoming_accept(int index) {
    if (index < 0 || index >= g_challenge_count) return;
    LichessChallenge *challenge = &g_challenges[index];
    if (!challenge_supported(challenge)) {
        toast(S("Этот формат не поддерживается клиентом", "This format is not supported", "Цей формат не підтримується клієнтом"));
        return;
    }
    char id[16];
    char name[48];
    snprintf(id, sizeof(id), "%s", challenge->id);
    snprintf(name, sizeof(name), "%s",
             challenge->name[0] ? challenge->name : challenge->username);

    char error[160] = {0};
    if (!lichess_challenge_accept(id, error, sizeof(error))) {
        toast(S("Не удалось принять вызов: %s", "Could not accept challenge: %s", "Не вдалося прийняти виклик: %s"),
              error[0] ? error : S("ошибка сети", "network error", "помилка мережі"));
        return;
    }
    challenge_remove(id);
    char detail[112];
    snprintf(detail, sizeof(detail), S("Соперник: %s", "Opponent: %s", "Суперник: %s"), name);
    wait_start(WAIT_MODE_ACCEPT, NULL, name, S("Вызов принят", "Challenge accepted", "Виклик прийнято"), detail);
    snprintf(g_wait_challenge_id, sizeof(g_wait_challenge_id), "%s", id);
}

static void incoming_decline(int index) {
    if (index < 0 || index >= g_challenge_count) return;
    char id[16];
    snprintf(id, sizeof(id), "%s", g_challenges[index].id);
    char error[160] = {0};
    if (!lichess_challenge_decline(id, error, sizeof(error))) {
        toast(S("Не удалось отклонить вызов: %s", "Could not decline challenge: %s", "Не вдалося відхилити виклик: %s"),
              error[0] ? error : S("ошибка сети", "network error", "помилка мережі"));
        return;
    }
    challenge_remove(id);
    toast(S("Вызов отклонён", "Challenge declined", "Виклик відхилено"));
}

static void incoming_input(u32 keys, bool touched, int tx, int ty) {
    if ((keys & KEY_B) || (touched && bottom_back_hit(tx, ty))) {
        back_to_lobby();
        return;
    }
    if (g_challenge_count == 0) return;

    g_challenge_selected = clamp_int(g_challenge_selected, 0, g_challenge_count - 1);
    if (keys & KEY_DUP) {
        g_challenge_selected = clamp_int(g_challenge_selected - 1, 0, g_challenge_count - 1);
    }
    if (keys & KEY_DDOWN) {
        g_challenge_selected = clamp_int(g_challenge_selected + 1, 0, g_challenge_count - 1);
    }
    if (keys & KEY_A) {
        incoming_accept(g_challenge_selected);
        return;
    }
    if (keys & KEY_X) {
        incoming_decline(g_challenge_selected);
        return;
    }

    if (!touched) return;
    int first = challenge_window_start();
    for (int row = 0; row < 3; row++) {
        int index = first + row;
        if (index >= g_challenge_count) break;
        float y = 34.0f + (float)row * 64.0f;
        if (point_in(200, y + 6, 50, 22, tx, ty)) {
            incoming_accept(index);
            return;
        }
        if (point_in(254, y + 6, 50, 22, tx, ty)) {
            incoming_decline(index);
            return;
        }
        if (point_in(8, y, 304, 58, tx, ty)) {
            g_challenge_selected = index;
            return;
        }
    }
}

static void waiting_input(u32 keys, bool touched, int tx, int ty) {
    bool button = touched && point_in(60, 78, 200, 46, tx, ty);
    bool back = (keys & KEY_B) || button;

    if (g_wait_error[0]) {
        if (back || (keys & KEY_A)) wait_cancel_to_lobby(true);
        return;
    }
    if (!back) return;

    if (g_wait_type == WAIT_MODE_ACCEPT) {
        wait_cancel_to_lobby(true);
        toast(S("Ожидаем начала партии в лобби", "Waiting for the game to start in the lobby", "Очікуємо початку партії в лобі"));
    } else {
        wait_cancel_to_lobby(false);
    }
}

void app_init(void) {
    g_exit = false;
    g_screen = SCREEN_LOGIN;
    g_login_state = LOGIN_IDLE;
    g_now = now_ms();

    ui_init();
    if (!ui_ready()) {
        g_exit = true;
        return;
    }

    net_init();
    if (load_token_file(g_token, sizeof(g_token))) {
        g_have_token = true;
        net_set_token(g_token);
        login_start_validate();
    }
}

void app_update(u32 keys) {
    g_now = now_ms();

    int tx = 0;
    int ty = 0;
    bool touched = touch_pos(keys, &tx, &ty);

    if ((keys & KEY_START) &&
        (g_screen == SCREEN_LOGIN || g_screen == SCREEN_LOBBY)) {
        g_exit = true;
        return;
    }

    if (g_login_state == LOGIN_VALIDATING) login_update();
    events_poll();
    if (g_screen == SCREEN_WAITING) wait_poll();
    if (g_game.active) game_update();

    switch (g_screen) {
        case SCREEN_LOGIN:
            login_input(keys, touched, tx, ty);
            break;
        case SCREEN_LOBBY:
            lobby_input(keys, touched, tx, ty);
            break;
        case SCREEN_QUICK:
            quick_input(keys, touched, tx, ty);
            break;
        case SCREEN_CHALLENGE:
            challenge_input(keys, touched, tx, ty);
            break;
        case SCREEN_AI:
            ai_input(keys, touched, tx, ty);
            break;
        case SCREEN_INCOMING:
            incoming_input(keys, touched, tx, ty);
            break;
        case SCREEN_WAITING:
            waiting_input(keys, touched, tx, ty);
            break;
        case SCREEN_GAME:
            game_handle_input(keys, touched, tx, ty);
            break;
        default:
            break;
    }
}

void app_exit(void) {
    events_close();
    wait_close_stream();
    game_stop_stream();
    net_exit();
    ui_exit();
}

bool app_exit_requested(void) {
    return g_exit;
}



