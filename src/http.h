/* http.h — thin libcurl wrapper for RestCheck.
 * A single synchronous perform() (safe to call off the UI thread); main.c wraps
 * it in a worker thread and polls the result from an lv_timer. */
#ifndef RESTCHECK_HTTP_H
#define RESTCHECK_HTTP_H

#define HTTP_MAX_URL     512
#define HTTP_MAX_HDRS    1024
#define HTTP_MAX_BODY    4096

typedef struct {
    char method[8];               /* GET / POST / PUT / PATCH / DELETE / HEAD */
    char url[HTTP_MAX_URL];
    char headers[HTTP_MAX_HDRS];  /* request headers, one "Key: Value" per line */
    char body[HTTP_MAX_BODY];     /* request body (empty = none) */
    long timeout_ms;              /* total timeout; 0 = default (10000) */
    int  insecure;                /* 1 = skip TLS verification (self-signed test hosts) */
} http_req_t;

typedef struct {
    int    ok;                    /* 1 = transport succeeded (got a response) */
    long   status;                /* HTTP status code (0 if !ok) */
    double ms;                    /* round-trip latency in milliseconds */
    long   size;                  /* response body length in bytes */
    char   err[160];              /* human-readable error when !ok */
    char  *resp_headers;          /* malloc'd, NUL-terminated (caller frees) */
    char  *resp_body;             /* malloc'd, NUL-terminated (caller frees) */
} http_res_t;

void http_global_init(void);
void http_global_cleanup(void);

/* Perform *req synchronously, filling *res. Returns res->ok. On success the
 * caller owns res->resp_headers / res->resp_body and must http_res_free(res). */
int  http_perform(const http_req_t *req, http_res_t *res);
void http_res_free(http_res_t *res);

#endif /* RESTCHECK_HTTP_H */
