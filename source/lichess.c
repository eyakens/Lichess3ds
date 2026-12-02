#include "lichess.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "i18n.h"
#include "vendor/cJSON.h"

static void json_string(cJSON *object, const char *key, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!object) return;
    cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (cJSON_IsString(item) && item->valuestring) {
        snprintf(out, out_size, "%s", item->valuestring);
    }
}

static int json_int(cJSON *object, const char *key, int fallback) {
    if (!object) return fallback;
    cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (cJSON_IsNumber(item)) return item->valueint;
    return fallback;
}

static bool json_bool(cJSON *object, const char *key, bool fallback) {
    if (!object) return fallback;
    cJSON *item = cJSON_GetObjectItemCaseSensitive(object, key);
    if (cJSON_IsBool(item)) return cJSON_IsTrue(item);
    return fallback;
}

static void http_error(NetResponse *response, char *error, size_t error_size) {
    if (!error || error_size == 0) return;
    if (response->status == 401) {
        snprintf(error, error_size, S("Токен недействителен или отозван", "Token is invalid or revoked", "Токен недійсний або відкликаний"));
    } else if (response->status == 403) {
        snprintf(error, error_size,
                 S("Токену не хватает прав board:play / challenge:write", "Token lacks board:play / challenge:write permissions", "Токену бракує прав board:play / challenge:write"));
    } else if (response->status == 429) {
        snprintf(error, error_size, S("Lichess ограничил запросы, подождите", "Lichess rate limit, please wait", "Lichess обмежив запити, зачекайте"));
    } else if (response->error[0]) {
        snprintf(error, error_size, "%s", response->error);
    } else {
        snprintf(error, error_size, S("Ошибка HTTP %d", "HTTP error %d", "Помилка HTTP %d"), response->status);
    }
}

bool lichess_account_get(LichessAccount *account, char *error, size_t error_size) {
    if (!account) return false;
    memset(account, 0, sizeof(*account));
    NetResponse response;
    if (!net_request("GET", "/api/account", NULL, "application/json", &response)) {
        snprintf(error, error_size, "%s", response.error);
        net_response_free(&response);
        return false;
    }
    if (response.status != 200) {
        http_error(&response, error, error_size);
        net_response_free(&response);
        return false;
    }
    cJSON *root = cJSON_Parse(response.body);
    if (!root) {
        snprintf(error, error_size, S("Некорректный ответ аккаунта", "Invalid account response", "Некоректна відповідь акаунта"));
        net_response_free(&response);
        return false;
    }
    json_string(root, "id", account->id, sizeof(account->id));
    json_string(root, "username", account->username, sizeof(account->username));
    cJSON *perfs = cJSON_GetObjectItemCaseSensitive(root, "perfs");
    cJSON *bullet = cJSON_GetObjectItemCaseSensitive(perfs, "bullet");
    cJSON *blitz = cJSON_GetObjectItemCaseSensitive(perfs, "blitz");
    cJSON *rapid = cJSON_GetObjectItemCaseSensitive(perfs, "rapid");
    account->rating_bullet = json_int(bullet, "rating", 0);
    account->rating_blitz = json_int(blitz, "rating", 0);
    account->rating_rapid = json_int(rapid, "rating", 0);
    if (!account->id[0]) snprintf(account->id, sizeof(account->id), "%s", account->username);
    cJSON_Delete(root);
    net_response_free(&response);
    if (!account->username[0]) {
        snprintf(error, error_size, S("В ответе аккаунта нет имени пользователя", "Account response has no username", "У відповіді акаунта немає імені користувача"));
        return false;
    }
    return true;
}

NdjsonStream *lichess_event_stream(void) {
    return ndjson_start("GET", "/api/stream/event", NULL, "application/x-ndjson");
}

NdjsonStream *lichess_game_stream(const char *game_id) {
    char path[96];
    /* Board API stream path differs from the move/action paths. */
    snprintf(path, sizeof(path), "/api/board/game/stream/%s", game_id);
    return ndjson_start("GET", path, NULL, "application/x-ndjson");
}

NdjsonStream *lichess_seek_start(bool rated, int minutes, int increment) {
    char body[192];
    snprintf(body, sizeof(body), "rated=%s&time=%d&increment=%d&variant=standard",
             rated ? "true" : "false", minutes, increment);
    return ndjson_start("POST", "/api/board/seek", body, "application/x-ndjson");
}

NdjsonStream *lichess_challenge_create(const char *username, int limit_seconds,
                                       int increment, bool rated) {
    char encoded[128];
    char path[192];
    char body[256];
    net_url_encode(username, encoded, sizeof(encoded));
    snprintf(path, sizeof(path), "/api/challenge/%s", encoded);
    snprintf(body, sizeof(body),
             "rated=%s&clock.limit=%d&clock.increment=%d&color=random"
             "&keepAliveStream=true&variant=standard",
             rated ? "true" : "false", limit_seconds, increment);
    return ndjson_start("POST", path, body, "application/x-ndjson");
}

static bool simple_ok_request(const char *path, const char *body, char *error, size_t error_size) {
    NetResponse response;
    if (!net_request("POST", path, body, "application/json", &response)) {
        snprintf(error, error_size, "%s", response.error);
        net_response_free(&response);
        return false;
    }
    bool ok = response.status >= 200 && response.status < 300;
    if (!ok) http_error(&response, error, error_size);
    net_response_free(&response);
    return ok;
}

bool lichess_challenge_accept(const char *challenge_id, char *error, size_t error_size) {
    char path[128];
    snprintf(path, sizeof(path), "/api/challenge/%s/accept", challenge_id);
    return simple_ok_request(path, NULL, error, error_size);
}

bool lichess_challenge_decline(const char *challenge_id, char *error, size_t error_size) {
    char path[128];
    snprintf(path, sizeof(path), "/api/challenge/%s/decline", challenge_id);
    return simple_ok_request(path, "reason=generic", error, error_size);
}

bool lichess_challenge_ai(int level, int limit_seconds, int increment,
                          char *game_id, size_t game_id_size, int *my_color,
                          char *error, size_t error_size) {
    char body[192];
    snprintf(body, sizeof(body),
             "level=%d&clock.limit=%d&clock.increment=%d&color=random&variant=standard",
             level, limit_seconds, increment);
    NetResponse response;
    if (!net_request("POST", "/api/challenge/ai", body, "application/json", &response)) {
        snprintf(error, error_size, "%s", response.error);
        net_response_free(&response);
        return false;
    }
    if (response.status != 200 && response.status != 201) {
        http_error(&response, error, error_size);
        net_response_free(&response);
        return false;
    }
    cJSON *root = cJSON_Parse(response.body);
    if (!root) {
        snprintf(error, error_size, S("Некорректный ответ при создании партии с ИИ", "Invalid response when creating AI game", "Некоректна відповідь під час створення партії з ШІ"));
        net_response_free(&response);
        return false;
    }
    json_string(root, "id", game_id, game_id_size);
    char player[16];
    json_string(root, "finalColor", player, sizeof(player));
    if (!player[0]) json_string(root, "player", player, sizeof(player));
    if (!player[0]) json_string(root, "color", player, sizeof(player));
    if (my_color) {
        *my_color = strcmp(player, "black") == 0
                        ? 1
                        : (strcmp(player, "white") == 0 ? 0 : -1);
    }
    cJSON_Delete(root);
    net_response_free(&response);
    if (!game_id[0]) {
        snprintf(error, error_size, S("Ответ ИИ не содержит ID партии", "AI response has no game ID", "Відповідь ШІ не містить ID партії"));
        return false;
    }
    return true;
}

bool lichess_move(const char *game_id, const char *uci, char *error, size_t error_size) {
    char path[160];
    snprintf(path, sizeof(path), "/api/board/game/%s/move/%s", game_id, uci);
    return simple_ok_request(path, NULL, error, error_size);
}

bool lichess_move_start(const char *game_id, const char *uci) {
    char path[160];
    snprintf(path, sizeof(path), "/api/board/game/%s/move/%s", game_id, uci);
    return net_request_async_start("POST", path, NULL, "application/json");
}

bool lichess_resign(const char *game_id, char *error, size_t error_size) {
    char path[128];
    snprintf(path, sizeof(path), "/api/board/game/%s/resign", game_id);
    return simple_ok_request(path, NULL, error, error_size);
}

bool lichess_abort(const char *game_id, char *error, size_t error_size) {
    char path[128];
    snprintf(path, sizeof(path), "/api/board/game/%s/abort", game_id);
    return simple_ok_request(path, NULL, error, error_size);
}

bool lichess_draw(const char *game_id, bool accept, char *error, size_t error_size) {
    char path[128];
    snprintf(path, sizeof(path), "/api/board/game/%s/draw/%s", game_id, accept ? "yes" : "no");
    return simple_ok_request(path, NULL, error, error_size);
}

static void parse_challenge(cJSON *object, const char *my_id, LichessChallenge *challenge) {
    memset(challenge, 0, sizeof(*challenge));
    json_string(object, "id", challenge->id, sizeof(challenge->id));
    json_string(object, "url", challenge->url, sizeof(challenge->url));
    json_string(object, "speed", challenge->speed, sizeof(challenge->speed));
    challenge->rated = json_bool(object, "rated", false);
    cJSON *variant = cJSON_GetObjectItemCaseSensitive(object, "variant");
    json_string(variant, "name", challenge->variant, sizeof(challenge->variant));
    cJSON *time_control = cJSON_GetObjectItemCaseSensitive(object, "timeControl");
    json_string(time_control, "show", challenge->time_control, sizeof(challenge->time_control));
    if (!challenge->time_control[0] && time_control) {
        int limit = json_int(time_control, "limit", 0);
        int increment = json_int(time_control, "increment", 0);
        if (limit > 0) {
            snprintf(challenge->time_control, sizeof(challenge->time_control), "%d+%d",
                     limit / 60, increment);
        } else {
            snprintf(challenge->time_control, sizeof(challenge->time_control), "%s", challenge->speed);
        }
    }

    cJSON *challenger = cJSON_GetObjectItemCaseSensitive(object, "challenger");
    cJSON *dest = cJSON_GetObjectItemCaseSensitive(object, "destUser");
    char challenger_id[40] = {0};
    char challenger_name[48] = {0};
    char dest_id[40] = {0};
    char dest_name[48] = {0};
    json_string(challenger, "id", challenger_id, sizeof(challenger_id));
    json_string(challenger, "name", challenger_name, sizeof(challenger_name));
    json_string(dest, "id", dest_id, sizeof(dest_id));
    json_string(dest, "name", dest_name, sizeof(dest_name));
    if (!challenger_name[0]) snprintf(challenger_name, sizeof(challenger_name), "%s", challenger_id);
    if (!dest_name[0]) snprintf(dest_name, sizeof(dest_name), "%s", dest_id);

    challenge->incoming = my_id && challenger_id[0] && strcmp(challenger_id, my_id) != 0;
    if (challenge->incoming) {
        snprintf(challenge->name, sizeof(challenge->name), "%s", challenger_name);
        snprintf(challenge->username, sizeof(challenge->username), "%s", challenger_id);
        challenge->rating = json_int(challenger, "rating", 0);
        challenge->online = json_bool(challenger, "online", true);
    } else {
        snprintf(challenge->name, sizeof(challenge->name), "%s", dest_name);
        snprintf(challenge->username, sizeof(challenge->username), "%s", dest_id);
        challenge->rating = json_int(dest, "rating", 0);
        challenge->online = json_bool(dest, "online", true);
    }
    char color[16];
    json_string(object, "finalColor", color, sizeof(color));
    if (!color[0]) json_string(object, "color", color, sizeof(color));
    /* color/finalColor describe the challenger's side. For an incoming
       challenge the local player gets the opposite color. */
    if (challenge->incoming && strcmp(color, "white") == 0) {
        snprintf(challenge->color, sizeof(challenge->color), "black");
    } else if (challenge->incoming && strcmp(color, "black") == 0) {
        snprintf(challenge->color, sizeof(challenge->color), "white");
    } else {
        snprintf(challenge->color, sizeof(challenge->color), "%s", color);
    }
}

bool lichess_parse_event(const char *json, const char *my_id, LichessEvent *event) {
    if (!event) return false;
    memset(event, 0, sizeof(*event));
    event->color = -1;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;
    char type[40];
    json_string(root, "type", type, sizeof(type));
    if (strcmp(type, "challenge") == 0) {
        event->type = LICHESS_EVENT_CHALLENGE;
        cJSON *challenge = cJSON_GetObjectItemCaseSensitive(root, "challenge");
        if (challenge) parse_challenge(challenge, my_id, &event->challenge);
    } else if (strcmp(type, "challengeCanceled") == 0) {
        event->type = LICHESS_EVENT_CHALLENGE_CANCELED;
        cJSON *challenge = cJSON_GetObjectItemCaseSensitive(root, "challenge");
        if (challenge) parse_challenge(challenge, my_id, &event->challenge);
    } else if (strcmp(type, "challengeDeclined") == 0) {
        event->type = LICHESS_EVENT_CHALLENGE_DECLINED;
        cJSON *challenge = cJSON_GetObjectItemCaseSensitive(root, "challenge");
        if (challenge) parse_challenge(challenge, my_id, &event->challenge);
    } else if (strcmp(type, "gameStart") == 0) {
        event->type = LICHESS_EVENT_GAME_START;
        cJSON *game = cJSON_GetObjectItemCaseSensitive(root, "game");
        if (game) {
            json_string(game, "gameId", event->game_id, sizeof(event->game_id));
            if (!event->game_id[0]) json_string(game, "id", event->game_id, sizeof(event->game_id));
            char color[16];
            json_string(game, "color", color, sizeof(color));
            if (strcmp(color, "black") == 0) event->color = 1;
            else if (strcmp(color, "white") == 0) event->color = 0;
            cJSON *opponent = cJSON_GetObjectItemCaseSensitive(game, "opponent");
            json_string(opponent, "username", event->opponent, sizeof(event->opponent));
            if (!event->opponent[0]) json_string(opponent, "name", event->opponent, sizeof(event->opponent));
            event->opponent_rating = json_int(opponent, "rating", 0);
            event->rated = json_bool(game, "rated", false);
            json_string(game, "speed", event->speed, sizeof(event->speed));
        }
    } else if (strcmp(type, "gameFinish") == 0) {
        event->type = LICHESS_EVENT_GAME_FINISH;
        cJSON *game = cJSON_GetObjectItemCaseSensitive(root, "game");
        if (game) {
            json_string(game, "gameId", event->game_id, sizeof(event->game_id));
            if (!event->game_id[0]) json_string(game, "id", event->game_id, sizeof(event->game_id));
        }
    }
    cJSON_Delete(root);
    return event->type != LICHESS_EVENT_NONE;
}

static void parse_player(cJSON *player, char *name, size_t name_size, char *id, size_t id_size,
                         int *rating) {
    json_string(player, "name", name, name_size);
    json_string(player, "id", id, id_size);
    if (!name[0]) {
        int ai_level = json_int(player, "aiLevel", 0);
        if (ai_level > 0) {
            snprintf(name, name_size, S("ИИ уровень %d", "AI level %d", "ШІ рівень %d"), ai_level);
        } else {
            snprintf(name, name_size, "%s", id[0] ? id : "?");
        }
    }
    *rating = json_int(player, "rating", 0);
}

static void update_last_move(LichessGame *game) {
    game->last_move[0] = '\0';
    size_t len = strlen(game->moves);
    while (len > 0 && game->moves[len - 1] == ' ') len--;
    if (len == 0) return;
    size_t start = len;
    while (start > 0 && game->moves[start - 1] != ' ') start--;
    size_t copy = len - start;
    if (copy >= sizeof(game->last_move)) copy = sizeof(game->last_move) - 1;
    memcpy(game->last_move, game->moves + start, copy);
    game->last_move[copy] = '\0';
}

bool lichess_parse_game_full(const char *json, const char *my_id, int fallback_color,
                             LichessGame *game) {
    if (!game) return false;
    memset(game, 0, sizeof(*game));
    game->my_color = fallback_color;
    game->wtime = 0;
    game->btime = 0;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;
    char type[32];
    json_string(root, "type", type, sizeof(type));
    if (strcmp(type, "gameFull") != 0) {
        cJSON_Delete(root);
        return false;
    }
    json_string(root, "id", game->id, sizeof(game->id));
    json_string(root, "initialFen", game->initial_fen, sizeof(game->initial_fen));
    if (!game->initial_fen[0] || strcmp(game->initial_fen, "startpos") == 0) {
        snprintf(game->initial_fen, sizeof(game->initial_fen), "startpos");
    }
    game->rated = json_bool(root, "rated", false);
    json_string(root, "speed", game->speed, sizeof(game->speed));
    cJSON *variant = cJSON_GetObjectItemCaseSensitive(root, "variant");
    json_string(variant, "name", game->variant, sizeof(game->variant));
    if (!game->variant[0]) json_string(variant, "key", game->variant, sizeof(game->variant));

    cJSON *white = cJSON_GetObjectItemCaseSensitive(root, "white");
    cJSON *black = cJSON_GetObjectItemCaseSensitive(root, "black");
    parse_player(white, game->white_name, sizeof(game->white_name), game->white_id,
                 sizeof(game->white_id), &game->white_rating);
    parse_player(black, game->black_name, sizeof(game->black_name), game->black_id,
                 sizeof(game->black_id), &game->black_rating);
    if (my_id && my_id[0]) {
        if (strcmp(game->white_id, my_id) == 0) game->my_color = 0;
        else if (strcmp(game->black_id, my_id) == 0) game->my_color = 1;
    }

    cJSON *clock = cJSON_GetObjectItemCaseSensitive(root, "clock");
    int initial = json_int(clock, "initial", 0);
    int increment = json_int(clock, "increment", 0);
    game->winc = increment;
    game->binc = increment;
    game->wtime = initial;
    game->btime = initial;

    cJSON *state = cJSON_GetObjectItemCaseSensitive(root, "state");
    if (state) {
        json_string(state, "moves", game->moves, sizeof(game->moves));
        game->wtime = json_int(state, "wtime", game->wtime);
        game->btime = json_int(state, "btime", game->btime);
        game->winc = json_int(state, "winc", game->winc);
        game->binc = json_int(state, "binc", game->binc);
        json_string(state, "status", game->status, sizeof(game->status));
        json_string(state, "winner", game->winner, sizeof(game->winner));
        game->wdraw = json_bool(state, "wdraw", false);
        game->bdraw = json_bool(state, "bdraw", false);
    }
    if (!game->status[0]) snprintf(game->status, sizeof(game->status), "started");
    update_last_move(game);
    cJSON_Delete(root);
    return game->id[0] != '\0';
}

bool lichess_parse_game_state(const char *json, LichessGame *game) {
    if (!game) return false;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;
    char type[32];
    json_string(root, "type", type, sizeof(type));
    if (strcmp(type, "gameState") != 0) {
        cJSON_Delete(root);
        return false;
    }
    cJSON *moves = cJSON_GetObjectItemCaseSensitive(root, "moves");
    if (cJSON_IsString(moves) && moves->valuestring) {
        snprintf(game->moves, sizeof(game->moves), "%s", moves->valuestring);
    }
    game->wtime = json_int(root, "wtime", game->wtime);
    game->btime = json_int(root, "btime", game->btime);
    game->winc = json_int(root, "winc", game->winc);
    game->binc = json_int(root, "binc", game->binc);
    cJSON *status = cJSON_GetObjectItemCaseSensitive(root, "status");
    if (cJSON_IsString(status) && status->valuestring) {
        snprintf(game->status, sizeof(game->status), "%s", status->valuestring);
    }
    cJSON *winner = cJSON_GetObjectItemCaseSensitive(root, "winner");
    if (winner && cJSON_IsString(winner)) {
        snprintf(game->winner, sizeof(game->winner), "%s", winner->valuestring);
    } else if (strcmp(game->status, "started") == 0) {
        game->winner[0] = '\0';
    }
    cJSON *wdraw = cJSON_GetObjectItemCaseSensitive(root, "wdraw");
    cJSON *bdraw = cJSON_GetObjectItemCaseSensitive(root, "bdraw");
    game->wdraw = false;
    game->bdraw = false;
    if (cJSON_IsBool(wdraw)) game->wdraw = cJSON_IsTrue(wdraw);
    if (cJSON_IsBool(bdraw)) game->bdraw = cJSON_IsTrue(bdraw);
    update_last_move(game);
    cJSON_Delete(root);
    return true;
}
