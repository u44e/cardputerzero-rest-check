/* store.c — saved REST endpoints persistence (flat key=value).
 * Multi-line fields (headers/body) are stored on one physical line with newlines
 * escaped as "\n" (and backslash as "\\"), so the fgets/'='-split loader stays
 * trivial — same shape as the NetTerm term.conf format. */
#include "store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static endpoint_t s_ep[EP_MAX];
static int        s_count = 0;
static int        s_loaded = 0;

static const char *conf_path(void)
{
    const char *p = getenv("RESTCHECK_CONF");
    return (p && *p) ? p : "/sdcard/restcheck.conf";
}

/* Encode newlines/backslashes so a value fits on one config line. */
static void esc_into(char *dst, size_t cap, const char *src)
{
    size_t j = 0;
    for (const char *s = src; *s && j + 2 < cap; s++) {
        if (*s == '\\')      { dst[j++] = '\\'; dst[j++] = '\\'; }
        else if (*s == '\n') { dst[j++] = '\\'; dst[j++] = 'n';  }
        else if (*s == '\r') { /* drop */ }
        else                 dst[j++] = *s;
    }
    dst[j] = 0;
}

/* Reverse of esc_into, writing back into the fixed-size field. */
static void unesc_into(char *dst, size_t cap, const char *src)
{
    size_t j = 0;
    for (const char *s = src; *s && j + 1 < cap; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            dst[j++] = (*s == 'n') ? '\n' : *s;
        } else {
            dst[j++] = *s;
        }
    }
    dst[j] = 0;
}

static void set_field(endpoint_t *e, const char *key, const char *val)
{
    if      (!strcmp(key, "name"))    snprintf(e->name, sizeof(e->name), "%s", val);
    else if (!strcmp(key, "method"))  snprintf(e->method, sizeof(e->method), "%s", val);
    else if (!strcmp(key, "url"))     snprintf(e->url, sizeof(e->url), "%s", val);
    else if (!strcmp(key, "headers")) unesc_into(e->headers, sizeof(e->headers), val);
    else if (!strcmp(key, "body"))    unesc_into(e->body, sizeof(e->body), val);
    else if (!strcmp(key, "expect"))  e->expect = atoi(val);
    else if (!strcmp(key, "insecure")) e->insecure = atoi(val);
}

static endpoint_t *new_ep(const char *name, const char *method, const char *url)
{
    endpoint_t *e = &s_ep[s_count++];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    snprintf(e->method, sizeof(e->method), "%s", method);
    snprintf(e->url, sizeof(e->url), "%s", url);
    return e;
}

static void seed_defaults(void)
{
    s_count = 0;
    new_ep("httpbin GET", "GET", "https://httpbin.org/get");
    endpoint_t *p = new_ep("httpbin POST", "POST", "https://httpbin.org/post");
    snprintf(p->headers, sizeof(p->headers), "Content-Type: application/json");
    snprintf(p->body, sizeof(p->body), "{\n  \"hello\": \"cardputer\"\n}");
    new_ep("status 200", "GET", "https://httpbin.org/status/200");
    new_ep("local API", "GET", "http://127.0.0.1:8000/health");
}

void store_load(void)
{
    if (s_loaded) return;
    s_loaded = 1;

    FILE *f = fopen(conf_path(), "r");
    if (!f) { seed_defaults(); store_save(); return; }

    s_count = 0;
    char line[EP_BODY + 128];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        val[strcspn(val, "\r\n")] = 0;
        if (!strcmp(key, "endpoints")) continue;   /* count is implicit */
        if (key[0] != 'e') continue;               /* keys look like "e3.url" */
        int idx = atoi(key + 1);
        char *dot = strchr(key, '.');
        if (!dot || idx < 0 || idx >= EP_MAX) continue;
        if (idx + 1 > s_count) s_count = idx + 1;
        set_field(&s_ep[idx], dot + 1, val);
    }
    fclose(f);
    if (s_count == 0) { seed_defaults(); store_save(); }
}

int store_save(void)
{
    FILE *f = fopen(conf_path(), "w");
    if (!f) return -1;
    char eh[EP_HEADERS * 2], eb[EP_BODY * 2];
    fprintf(f, "endpoints=%d\n", s_count);
    for (int i = 0; i < s_count; i++) {
        endpoint_t *e = &s_ep[i];
        esc_into(eh, sizeof(eh), e->headers);
        esc_into(eb, sizeof(eb), e->body);
        fprintf(f, "e%d.name=%s\n",     i, e->name);
        fprintf(f, "e%d.method=%s\n",   i, e->method[0] ? e->method : "GET");
        fprintf(f, "e%d.url=%s\n",      i, e->url);
        fprintf(f, "e%d.headers=%s\n",  i, eh);
        fprintf(f, "e%d.body=%s\n",     i, eb);
        fprintf(f, "e%d.expect=%d\n",   i, e->expect);
        fprintf(f, "e%d.insecure=%d\n", i, e->insecure);
    }
    fclose(f);
    return 0;
}

int store_count(void) { return s_count; }

const endpoint_t *store_get(int i)
{
    if (i < 0 || i >= s_count) return NULL;
    return &s_ep[i];
}

endpoint_t *store_mutable(int i)
{
    if (i < 0 || i >= s_count) return NULL;
    return &s_ep[i];
}

int store_add(void)
{
    if (s_count >= EP_MAX) return -1;
    endpoint_t *e = &s_ep[s_count];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "new request");
    snprintf(e->method, sizeof(e->method), "GET");
    snprintf(e->url, sizeof(e->url), "https://");
    return s_count++;
}

void store_delete(int i)
{
    if (i < 0 || i >= s_count) return;
    for (int j = i; j + 1 < s_count; j++) s_ep[j] = s_ep[j + 1];
    s_count--;
}
