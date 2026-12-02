#include "net.h"

#include <3ds.h>
#include <curl/curl.h>
#include <malloc.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "i18n.h"
#include "vendor/cJSON.h"

#define MAX_BODY (2 * 1024 * 1024)
#define STREAM_QUEUE_LEN 64
#define STREAM_LINE_LEN 16384
#define STREAM_STACK (96 * 1024)
#define SOC_BUFFER_SIZE (1024 * 1024)
#define SOC_BUFFER_ALIGN 0x1000

static char g_token[160];
static bool g_net_ready;
static bool g_soc_ready;
static u32 *g_soc_buffer;
static CURL *g_easy;
static char g_init_error[128];

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} BodyBuffer;

typedef struct {
    CURL *easy;
    CURLM *multi;
    struct curl_slist *headers;
    BodyBuffer body;
    char form[512];
    char error_buffer[CURL_ERROR_SIZE];
    char failure[256];
    bool active;
} AsyncRequest;

static AsyncRequest g_async;

static size_t body_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    BodyBuffer *buffer = (BodyBuffer *)userdata;
    size_t amount = size * nmemb;
    if (buffer->len + amount > MAX_BODY) return 0;
    if (buffer->len + amount + 1 > buffer->cap) {
        size_t cap = buffer->cap ? buffer->cap : 4096;
        while (cap < buffer->len + amount + 1) cap *= 2;
        char *data = (char *)realloc(buffer->data, cap);
        if (!data) return 0;
        buffer->data = data;
        buffer->cap = cap;
    }
    memcpy(buffer->data + buffer->len, ptr, amount);
    buffer->len += amount;
    buffer->data[buffer->len] = '\0';
    return amount;
}

static struct curl_slist *build_headers(const char *accept, bool form) {
    struct curl_slist *headers = NULL;
    char line[256];
    if (g_token[0]) {
        snprintf(line, sizeof(line), "Authorization: Bearer %s", g_token);
        headers = curl_slist_append(headers, line);
    }
    snprintf(line, sizeof(line), "Accept: %s", accept ? accept : "application/json");
    headers = curl_slist_append(headers, line);
    headers = curl_slist_append(headers, "User-Agent: Lichess3DS/1.0 (Nintendo 3DS)");
    if (form) headers = curl_slist_append(headers, "Content-Type: application/x-www-form-urlencoded");
    return headers;
}

static void configure_easy(CURL *easy, const char *method, const char *path, const char *form_body,
                           const char *accept, struct curl_slist **out_headers) {
    char url[512];
    if (strncmp(path, "http", 4) == 0) {
        snprintf(url, sizeof(url), "%s", path);
    } else {
        snprintf(url, sizeof(url), "%s%s", NET_BASE_URL, path);
    }
    bool is_post = method && strcmp(method, "POST") == 0;
    bool form = is_post && form_body != NULL;
    struct curl_slist *headers = build_headers(accept, form);
    *out_headers = headers;

    curl_easy_setopt(easy, CURLOPT_URL, url);
    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(easy, CURLOPT_USERAGENT, "Lichess3DS/1.0 (Nintendo 3DS)");
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(easy, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    if (is_post) {
        curl_easy_setopt(easy, CURLOPT_POST, 1L);
        curl_easy_setopt(easy, CURLOPT_POSTFIELDS, form_body ? form_body : "");
        curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE, (long)(form_body ? strlen(form_body) : 0));
    }
}

void net_init(void) {
    if (g_net_ready) return;

    g_soc_buffer = (u32 *)memalign(SOC_BUFFER_ALIGN, SOC_BUFFER_SIZE);
    if (!g_soc_buffer) {
        snprintf(g_init_error, sizeof(g_init_error), S("Не хватило памяти для SOC", "Not enough memory for SOC", "Не вистачило пам'яті для SOC"));
        return;
    }
    Result result = socInit(g_soc_buffer, SOC_BUFFER_SIZE);
    if (R_FAILED(result)) {
        snprintf(g_init_error, sizeof(g_init_error), S("Ошибка socInit: 0x%08lX", "socInit error: 0x%08lX", "Помилка socInit: 0x%08lX"),
                 (unsigned long)result);
        free(g_soc_buffer);
        g_soc_buffer = NULL;
        return;
    }
    g_soc_ready = true;

    CURLcode code = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (code != CURLE_OK) {
        snprintf(g_init_error, sizeof(g_init_error), S("Ошибка curl_global_init: %s", "curl_global_init error: %s", "Помилка curl_global_init: %s"),
                 curl_easy_strerror(code));
        socExit();
        g_soc_ready = false;
        free(g_soc_buffer);
        g_soc_buffer = NULL;
        return;
    }
    g_init_error[0] = '\0';
    g_net_ready = true;
}

void net_exit(void) {
    net_request_async_cancel();
    if (g_async.easy) {
        curl_easy_cleanup(g_async.easy);
        g_async.easy = NULL;
    }
    if (g_async.multi) {
        curl_multi_cleanup(g_async.multi);
        g_async.multi = NULL;
    }
    if (g_easy) {
        curl_easy_cleanup(g_easy);
        g_easy = NULL;
    }
    if (g_net_ready) {
        curl_global_cleanup();
        g_net_ready = false;
    }
    if (g_soc_ready) {
        socExit();
        g_soc_ready = false;
    }
    free(g_soc_buffer);
    g_soc_buffer = NULL;
}

void net_set_token(const char *token) {
    snprintf(g_token, sizeof(g_token), "%s", token ? token : "");
}

void net_url_encode(const char *input, char *output, size_t output_size) {
    static const char hex[] = "0123456789ABCDEF";
    size_t out = 0;
    if (!output || output_size == 0) return;
    if (!input) {
        output[0] = '\0';
        return;
    }
    for (const unsigned char *p = (const unsigned char *)input; *p && out + 4 < output_size; p++) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
            (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            output[out++] = (char)*p;
        } else {
            output[out++] = '%';
            output[out++] = hex[*p >> 4];
            output[out++] = hex[*p & 15];
        }
    }
    output[out] = '\0';
}

static void copy_api_error(NetResponse *response) {
    if (!response->body || response->body_len == 0) return;
    cJSON *root = cJSON_Parse(response->body);
    if (!root) return;
    cJSON *error = cJSON_GetObjectItemCaseSensitive(root, "error");
    if (cJSON_IsString(error) && error->valuestring) {
        snprintf(response->error, sizeof(response->error), "%s", error->valuestring);
    } else {
        cJSON *message = cJSON_GetObjectItemCaseSensitive(root, "message");
        if (cJSON_IsString(message) && message->valuestring) {
            snprintf(response->error, sizeof(response->error), "%s", message->valuestring);
        }
    }
    cJSON_Delete(root);
}

bool net_request(const char *method, const char *path, const char *form_body,
                 const char *accept, NetResponse *response) {
    if (!response) return false;
    memset(response, 0, sizeof(*response));
    if (!g_net_ready) {
        net_init();
        if (!g_net_ready) {
            snprintf(response->error, sizeof(response->error), S("Ошибка инициализации сети: %s", "Network init error: %s", "Помилка ініціалізації мережі: %s"),
                     g_init_error[0] ? g_init_error : S("неизвестная ошибка", "unknown error", "невідома помилка"));
            return false;
        }
    }

    if (!g_easy) {
        g_easy = curl_easy_init();
        if (!g_easy) {
            snprintf(response->error, sizeof(response->error), S("Не удалось инициализировать curl", "Could not initialize curl", "Не вдалося ініціалізувати curl"));
            return false;
        }
    } else {
        curl_easy_reset(g_easy);
    }
    CURL *easy = g_easy;
    struct curl_slist *headers = NULL;
    configure_easy(easy, method, path, form_body, accept, &headers);

    BodyBuffer body = {0};
    char error_buffer[CURL_ERROR_SIZE];
    error_buffer[0] = '\0';
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, body_write_cb);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(easy, CURLOPT_ERRORBUFFER, error_buffer);
    curl_easy_setopt(easy, CURLOPT_TIMEOUT, 25L);

    CURLcode result = curl_easy_perform(easy);
    long status = 0;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
    response->status = (int)status;
    response->body = body.data;
    response->body_len = body.len;

    if (result != CURLE_OK) {
        snprintf(response->error, sizeof(response->error), S("Сеть: %s", "Network: %s", "Мережа: %s"),
                 error_buffer[0] ? error_buffer : curl_easy_strerror(result));
        curl_slist_free_all(headers);
        return false;
    }
    if (status >= 400) {
        copy_api_error(response);
        if (!response->error[0]) snprintf(response->error, sizeof(response->error), S("Ошибка HTTP %ld", "HTTP error %ld", "Помилка HTTP %ld"), status);
    } else if (status == 0) {
        snprintf(response->error, sizeof(response->error), S("Сервер не ответил", "Server did not respond", "Сервер не відповів"));
        curl_slist_free_all(headers);
        return false;
    }

    curl_slist_free_all(headers);
    return true;
}

void net_response_free(NetResponse *response) {
    if (!response) return;
    free(response->body);
    response->body = NULL;
    response->body_len = 0;
}

static void async_free_headers(void) {
    if (g_async.headers) {
        curl_slist_free_all(g_async.headers);
        g_async.headers = NULL;
    }
}

static void async_free_body(void) {
    free(g_async.body.data);
    memset(&g_async.body, 0, sizeof(g_async.body));
}

static void async_finish(NetResponse *response, const char *transport_error) {
    long status = 0;
    if (g_async.easy) curl_easy_getinfo(g_async.easy, CURLINFO_RESPONSE_CODE, &status);

    if (response) {
        memset(response, 0, sizeof(*response));
        response->status = (int)status;
        response->body = g_async.body.data;
        response->body_len = g_async.body.len;
        if (transport_error && transport_error[0]) {
            snprintf(response->error, sizeof(response->error), "%s", transport_error);
        } else if (status >= 400) {
            copy_api_error(response);
            if (!response->error[0]) {
                snprintf(response->error, sizeof(response->error), S("Ошибка HTTP %ld", "HTTP error %ld", "Помилка HTTP %ld"), status);
            }
        } else if (status == 0) {
            snprintf(response->error, sizeof(response->error), S("Сервер не ответил", "Server did not respond", "Сервер не відповів"));
        }
    }

    g_async.body.data = NULL;
    g_async.body.len = 0;
    g_async.body.cap = 0;
    if (g_async.multi && g_async.easy) {
        curl_multi_remove_handle(g_async.multi, g_async.easy);
    }
    async_free_headers();
    g_async.active = false;
}

bool net_request_async_start(const char *method, const char *path,
                             const char *form_body, const char *accept) {
    if (g_async.active) return false;
    if (!g_net_ready) {
        net_init();
        if (!g_net_ready) return false;
    }

    if (!g_async.easy) {
        g_async.easy = curl_easy_init();
    } else {
        curl_easy_reset(g_async.easy);
    }
    if (!g_async.easy) return false;
    if (!g_async.multi) {
        g_async.multi = curl_multi_init();
    }
    if (!g_async.multi) return false;

    async_free_headers();
    async_free_body();
    g_async.error_buffer[0] = '\0';
    g_async.failure[0] = '\0';
    snprintf(g_async.form, sizeof(g_async.form), "%s", form_body ? form_body : "");

    configure_easy(g_async.easy, method, path,
                   g_async.form[0] ? g_async.form : NULL, accept, &g_async.headers);
    curl_easy_setopt(g_async.easy, CURLOPT_WRITEFUNCTION, body_write_cb);
    curl_easy_setopt(g_async.easy, CURLOPT_WRITEDATA, &g_async.body);
    curl_easy_setopt(g_async.easy, CURLOPT_ERRORBUFFER, g_async.error_buffer);
    curl_easy_setopt(g_async.easy, CURLOPT_TIMEOUT, 25L);

    CURLMcode mc = curl_multi_add_handle(g_async.multi, g_async.easy);
    if (mc != CURLM_OK) {
        async_free_headers();
        return false;
    }

    g_async.active = true;
    int running = 0;
    mc = curl_multi_perform(g_async.multi, &running);
    if (mc != CURLM_OK && mc != CURLM_CALL_MULTI_PERFORM) {
        snprintf(g_async.failure, sizeof(g_async.failure), S("Ошибка curl_multi: %s", "curl_multi error: %s", "Помилка curl_multi: %s"),
                 curl_multi_strerror(mc));
    }
    return true;
}

bool net_request_async_poll(NetResponse *response) {
    if (!response || !g_async.active) return false;

    if (g_async.failure[0]) {
        async_finish(response, g_async.failure);
        return true;
    }

    int running = 0;
    CURLMcode mc = curl_multi_perform(g_async.multi, &running);
    if (mc != CURLM_OK && mc != CURLM_CALL_MULTI_PERFORM) {
        snprintf(g_async.failure, sizeof(g_async.failure), S("Ошибка curl_multi: %s", "curl_multi error: %s", "Помилка curl_multi: %s"),
                 curl_multi_strerror(mc));
        async_finish(response, g_async.failure);
        return true;
    }

    CURLMsg *message = NULL;
    int messages_left = 0;
    CURLcode result = CURLE_OK;
    bool done = false;
    while ((message = curl_multi_info_read(g_async.multi, &messages_left)) != NULL) {
        if (message->msg == CURLMSG_DONE && message->easy_handle == g_async.easy) {
            result = message->data.result;
            done = true;
            break;
        }
    }
    if (!done) return false;

    char transport[320] = {0};
    if (result != CURLE_OK) {
        snprintf(transport, sizeof(transport), S("Сеть: %s", "Network: %s", "Мережа: %s"),
                 g_async.error_buffer[0] ? g_async.error_buffer : curl_easy_strerror(result));
    }
    async_finish(response, transport);
    return true;
}

bool net_request_async_busy(void) {
    return g_async.active;
}

void net_request_async_cancel(void) {
    if (!g_async.active) return;
    if (g_async.multi && g_async.easy) {
        curl_multi_remove_handle(g_async.multi, g_async.easy);
    }
    async_free_headers();
    async_free_body();
    g_async.error_buffer[0] = '\0';
    g_async.failure[0] = '\0';
    g_async.active = false;
}

struct NdjsonStream {
    Thread thread;
    LightLock lock;
    char *lines[STREAM_QUEUE_LEN];
    int head;
    int tail;
    int count;
    volatile bool stop;
    volatile bool finished;
    volatile bool connected;
    volatile int status;
    char error[256];
    char method[8];
    char path[256];
    char body[512];
    char accept[64];
    char line_buffer[STREAM_LINE_LEN];
    size_t line_len;
};

static void stream_push_line(NdjsonStream *stream, const char *line) {
    if (!line || !line[0]) return;
    char *copy = strdup(line);
    if (!copy) return;
    LightLock_Lock(&stream->lock);
    if (stream->count == STREAM_QUEUE_LEN) {
        free(stream->lines[stream->head]);
        stream->head = (stream->head + 1) % STREAM_QUEUE_LEN;
        stream->count--;
    }
    stream->lines[stream->tail] = copy;
    stream->tail = (stream->tail + 1) % STREAM_QUEUE_LEN;
    stream->count++;
    LightLock_Unlock(&stream->lock);
}

static size_t stream_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    NdjsonStream *stream = (NdjsonStream *)userdata;
    size_t amount = size * nmemb;
    stream->connected = true;
    for (size_t i = 0; i < amount; i++) {
        char c = ptr[i];
        if (c == '\n' || c == '\r') {
            if (stream->line_len > 0) {
                stream->line_buffer[stream->line_len] = '\0';
                stream_push_line(stream, stream->line_buffer);
                stream->line_len = 0;
            }
        } else if (stream->line_len + 1 < sizeof(stream->line_buffer)) {
            stream->line_buffer[stream->line_len++] = c;
        }
    }
    return amount;
}

static void stream_thread(void *arg) {
    NdjsonStream *stream = (NdjsonStream *)arg;
    CURL *easy = curl_easy_init();
    if (!easy) {
        snprintf(stream->error, sizeof(stream->error), S("Не удалось инициализировать curl", "Could not initialize curl", "Не вдалося ініціалізувати curl"));
        stream->finished = true;
        return;
    }
    struct curl_slist *headers = NULL;
    configure_easy(easy, stream->method, stream->path, stream->body[0] ? stream->body : NULL,
                   stream->accept, &headers);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, stream_write_cb);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, stream);
    curl_easy_setopt(easy, CURLOPT_TIMEOUT, 0L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 15L);

    CURLM *multi = curl_multi_init();
    if (!multi) {
        snprintf(stream->error, sizeof(stream->error), S("Не удалось инициализировать curl_multi", "Could not initialize curl_multi", "Не вдалося ініціалізувати curl_multi"));
        curl_slist_free_all(headers);
        curl_easy_cleanup(easy);
        stream->finished = true;
        return;
    }
    curl_multi_add_handle(multi, easy);

    int running = 0;
    CURLMcode mc = curl_multi_perform(multi, &running);
    while (!stream->stop && running) {
        if (mc != CURLM_OK && mc != CURLM_CALL_MULTI_PERFORM) {
            snprintf(stream->error, sizeof(stream->error), S("Ошибка curl_multi: %s", "curl_multi error: %s", "Помилка curl_multi: %s"), curl_multi_strerror(mc));
            break;
        }
        int numfds = 0;
        curl_multi_wait(multi, NULL, 0, 500, &numfds);
        mc = curl_multi_perform(multi, &running);
    }

    CURLMsg *message = NULL;
    int messages_left = 0;
    while ((message = curl_multi_info_read(multi, &messages_left)) != NULL) {
        if (message->msg == CURLMSG_DONE && message->data.result != CURLE_OK) {
            snprintf(stream->error, sizeof(stream->error), S("Сеть: %s", "Network: %s", "Мережа: %s"),
                     curl_easy_strerror(message->data.result));
        }
    }

    long status = 0;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
    stream->status = (int)status;
    if (status >= 400 && !stream->error[0]) {
        snprintf(stream->error, sizeof(stream->error), S("Ошибка HTTP %ld", "HTTP error %ld", "Помилка HTTP %ld"), status);
    }

    curl_multi_remove_handle(multi, easy);
    curl_easy_cleanup(easy);
    curl_multi_cleanup(multi);
    curl_slist_free_all(headers);
    stream->finished = true;
}

NdjsonStream *ndjson_start(const char *method, const char *path, const char *form_body,
                           const char *accept) {
    NdjsonStream *stream = (NdjsonStream *)calloc(1, sizeof(*stream));
    if (!stream) return NULL;
    LightLock_Init(&stream->lock);
    snprintf(stream->method, sizeof(stream->method), "%s", method ? method : "GET");
    snprintf(stream->path, sizeof(stream->path), "%s", path ? path : "/");
    snprintf(stream->body, sizeof(stream->body), "%s", form_body ? form_body : "");
    snprintf(stream->accept, sizeof(stream->accept), "%s", accept ? accept : "application/x-ndjson");
    stream->thread = threadCreate(stream_thread, stream, STREAM_STACK, 0x30, -2, false);
    if (!stream->thread) {
        free(stream);
        return NULL;
    }
    return stream;
}

void ndjson_stop(NdjsonStream *stream) {
    if (!stream || !stream->thread) return;
    stream->stop = true;
    threadJoin(stream->thread, U64_MAX);
    threadFree(stream->thread);
    stream->thread = NULL;
}

void ndjson_free(NdjsonStream *stream) {
    if (!stream) return;
    ndjson_stop(stream);
    for (int i = 0; i < STREAM_QUEUE_LEN; i++) free(stream->lines[i]);
    free(stream);
}

bool ndjson_pop(NdjsonStream *stream, char *out, size_t out_size) {
    if (!stream || !out || out_size == 0) return false;
    bool result = false;
    LightLock_Lock(&stream->lock);
    if (stream->count > 0) {
        char *line = stream->lines[stream->head];
        snprintf(out, out_size, "%s", line);
        free(line);
        stream->lines[stream->head] = NULL;
        stream->head = (stream->head + 1) % STREAM_QUEUE_LEN;
        stream->count--;
        result = true;
    }
    LightLock_Unlock(&stream->lock);
    return result;
}

bool ndjson_finished(NdjsonStream *stream) {
    return !stream || stream->finished;
}

bool ndjson_connected(NdjsonStream *stream) {
    return stream && stream->connected && !stream->finished;
}

int ndjson_status(NdjsonStream *stream) {
    return stream ? stream->status : 0;
}

const char *ndjson_error(NdjsonStream *stream) {
    return (stream && stream->error[0]) ? stream->error : NULL;
}
