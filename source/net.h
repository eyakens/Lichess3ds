#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <stddef.h>

#define NET_BASE_URL "https://lichess.org"

typedef struct {
    int status;
    char error[256];
    char *body;
    size_t body_len;
} NetResponse;

void net_init(void);
void net_exit(void);
void net_set_token(const char *token);
void net_url_encode(const char *input, char *output, size_t output_size);

/* Performs a blocking request.  Returns false only on transport failure.
 * HTTP errors are reported through response->status and response->error. */
bool net_request(const char *method, const char *path, const char *form_body,
                 const char *accept, NetResponse *response);
void net_response_free(NetResponse *response);

/* Non-blocking request driven from the main loop.  Only one may be active.
 * net_request_async_poll returns true once and fills the response; the caller
 * owns the response body and must free it with net_response_free. */
bool net_request_async_start(const char *method, const char *path,
                             const char *form_body, const char *accept);
bool net_request_async_poll(NetResponse *response);
bool net_request_async_busy(void);
void net_request_async_cancel(void);

typedef struct NdjsonStream NdjsonStream;

NdjsonStream *ndjson_start(const char *method, const char *path, const char *form_body,
                           const char *accept);
void ndjson_stop(NdjsonStream *stream);
void ndjson_free(NdjsonStream *stream);
bool ndjson_pop(NdjsonStream *stream, char *out, size_t out_size);
bool ndjson_finished(NdjsonStream *stream);
bool ndjson_connected(NdjsonStream *stream);
int ndjson_status(NdjsonStream *stream);
const char *ndjson_error(NdjsonStream *stream);

#endif
