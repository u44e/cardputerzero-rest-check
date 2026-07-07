/* http.c — libcurl request wrapper (synchronous). */
#include "http.h"

#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Growable buffer for curl write callbacks. */
typedef struct { char *p; size_t len, cap; } buf_t;

static int buf_reserve(buf_t *b, size_t extra)
{
    if (b->len + extra + 1 <= b->cap) return 0;
    size_t cap = b->cap ? b->cap : 1024;
    while (cap < b->len + extra + 1) cap *= 2;
    char *np = realloc(b->p, cap);
    if (!np) return -1;
    b->p = np; b->cap = cap;
    return 0;
}

static size_t write_cb(char *data, size_t sz, size_t n, void *ud)
{
    buf_t *b = ud;
    size_t total = sz * n;
    if (buf_reserve(b, total) != 0) return 0;   /* signal error to curl */
    memcpy(b->p + b->len, data, total);
    b->len += total;
    b->p[b->len] = 0;
    return total;
}

void http_global_init(void)    { curl_global_init(CURL_GLOBAL_DEFAULT); }
void http_global_cleanup(void) { curl_global_cleanup(); }

void http_res_free(http_res_t *res)
{
    if (!res) return;
    free(res->resp_headers); res->resp_headers = NULL;
    free(res->resp_body);    res->resp_body = NULL;
}

/* Turn the app's "Key: Value\n..." header block into a curl_slist. */
static struct curl_slist *build_headers(const char *hdrs)
{
    struct curl_slist *list = NULL;
    if (!hdrs || !*hdrs) return NULL;
    char *dup = strdup(hdrs);
    if (!dup) return NULL;
    for (char *line = strtok(dup, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        while (*line == ' ' || *line == '\t') line++;
        if (*line) list = curl_slist_append(list, line);
    }
    free(dup);
    return list;
}

int http_perform(const http_req_t *req, http_res_t *res)
{
    memset(res, 0, sizeof(*res));

    CURL *c = curl_easy_init();
    if (!c) { snprintf(res->err, sizeof(res->err), "curl init failed"); return 0; }

    buf_t body = {0}, head = {0};
    struct curl_slist *hdr = build_headers(req->headers);

    const char *method = req->method[0] ? req->method : "GET";
    long timeout = req->timeout_ms > 0 ? req->timeout_ms : 10000;

    curl_easy_setopt(c, CURLOPT_URL, req->url);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeout);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, timeout);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);           /* thread-safe timeouts */
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");    /* transparent gzip */
    curl_easy_setopt(c, CURLOPT_USERAGENT, "RestCheck/0.1 (CardputerZero)");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, write_cb);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &head);
    if (hdr) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);
    if (req->insecure) {
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
    }
    /* HEAD wants no body; everything else may carry one. */
    if (!strcmp(method, "HEAD")) {
        curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    } else if (req->body[0]) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, req->body);
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)strlen(req->body));
    }

    CURLcode rc = curl_easy_perform(c);

    if (rc == CURLE_OK) {
        long code = 0; double total = 0.0;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        curl_easy_getinfo(c, CURLINFO_TOTAL_TIME, &total);
        res->ok     = 1;
        res->status = code;
        res->ms     = total * 1000.0;
        res->size   = (long)body.len;
        res->resp_headers = head.p ? head.p : strdup("");
        res->resp_body    = body.p ? body.p : strdup("");
        head.p = body.p = NULL;   /* ownership transferred */
    } else {
        snprintf(res->err, sizeof(res->err), "%s", curl_easy_strerror(rc));
        free(head.p);
        free(body.p);
    }

    if (hdr) curl_slist_free_all(hdr);
    curl_easy_cleanup(c);
    return res->ok;
}
