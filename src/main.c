/* main.c — RestCheck: a REST API verification tool for the M5CardputerZero.
 *
 * Screens (320x170, keypad-driven — same host ABI as NetTerm):
 *   LIST    saved endpoints; Enter=send, e=edit, n=new, d=delete, a=run-all
 *   EDITOR  name / method / url / headers / body / expect / tls
 *   SENDING transient "in flight" overlay
 *   RESP    status + latency + response headers + pretty(JSON) body, scrollable
 *   CHECK   run every endpoint, live PASS/FAIL summary
 *
 * HTTP runs on a worker thread; an lv_timer polls the shared result and updates
 * the UI on the LVGL thread (LVGL is single-threaded). */
#include <lvgl.h>
#include <cz_app.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#include "store.h"
#include "http.h"
#include "jsonfmt.h"

/* ---------------- palette ---------------- */
#define COL_BG     0x14141E
#define COL_TITLE  0x3AD8FF
#define COL_TEXT   0xECECF2
#define COL_DIM    0xA2A2C0
#define COL_HILITE 0x2C2C52
#define COL_GREEN  0x4CD96A
#define COL_RED    0xFF6B6B
#define COL_AMBER  0xFFB82E
#define COL_CYAN   0x3AD8FF

#define SCR_W 320
#define SCR_H 170

enum { SCR_LIST, SCR_EDITOR, SCR_SENDING, SCR_RESP, SCR_CHECK, SCR_MLEDIT };

/* editor fields */
enum { F_NAME, F_METHOD, F_URL, F_HEADERS, F_BODY, F_EXPECT, F_TLS, F_COUNT };
static const char *FIELD_LBL[F_COUNT] = {
    "Name", "Method", "URL", "Headers", "Body", "Expect", "TLS verify"
};
static const char *METHODS[] = { "GET", "POST", "PUT", "PATCH", "DELETE", "HEAD" };
#define N_METHODS 6

static lv_obj_t   *g_root;
static lv_group_t *g_grp;
static lv_obj_t   *g_cap;
static int         g_scr = SCR_LIST;

static int  g_sel = 0;         /* selected endpoint in the list */
static int  g_top = 0;         /* first visible list row (scroll window) */

/* editor state */
static int  g_edit_idx = 0;
static int  g_field = 0;
static int  g_editing = 0;
static char g_ebuf[EP_BODY];
static int  g_ml_field = 0;     /* field being edited on the multi-line screen */
static lv_obj_t *g_ml_ta;       /* the multi-line textarea */

/* response view */
static lv_obj_t *g_scroll;     /* scrollable container on RESP / CHECK */

/* ---------------- async HTTP job ---------------- */
typedef struct {
    long status; double ms; long size; int ok; int pass; char err[160];
} check_row_t;

static struct {
    pthread_t       th;
    pthread_mutex_t mtx;
    int             active;     /* a worker exists / running */
    int             is_check;   /* 0 = single send, 1 = run-all */
    /* single-send */
    http_req_t      req;
    http_res_t      res;
    int             single_done;
    int             single_ep;  /* endpoint index sent (for expect/name) */
    /* run-all */
    int             total;
    int             done_count;
    check_row_t     rows[EP_MAX];
} g_job = { .mtx = PTHREAD_MUTEX_INITIALIZER };

static lv_timer_t *g_poll;

static void show_list(void);
static void show_editor(int idx);
static void show_mledit(int field);
static void show_response(void);
static void show_check(void);
extern void key_cb(lv_event_t *e);

/* ---------------- helpers ---------------- */
static const lv_font_t *F_UI    = &lv_font_montserrat_14;
static const lv_font_t *F_SMALL = &lv_font_montserrat_12;
static const lv_font_t *F_MONO  = &lv_font_unscii_8;

static lv_obj_t *mklabel(const lv_font_t *f, uint32_t color, int x, int y, const char *txt)
{
    lv_obj_t *l = lv_label_create(g_root);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_pos(l, x, y);
    lv_label_set_text(l, txt);
    return l;
}

static lv_obj_t *mkrect(uint32_t color, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(g_root);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, x, y);
    return o;
}

static uint32_t method_color(const char *m)
{
    if (!strcmp(m, "GET"))    return COL_GREEN;
    if (!strcmp(m, "POST"))   return COL_AMBER;
    if (!strcmp(m, "DELETE")) return COL_RED;
    return COL_CYAN;
}

static void clear_root(void)
{
    lv_obj_clean(g_root);
    g_scroll = NULL;
    /* the key-capture object must survive lv_obj_clean, so recreate it */
    g_cap = lv_obj_create(g_root);
    lv_obj_set_size(g_cap, 1, 1);
    lv_obj_set_pos(g_cap, -10, -10);
    lv_obj_remove_flag(g_cap, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_cap, key_cb, LV_EVENT_KEY, NULL);
    if (g_grp) {
        lv_group_add_obj(g_grp, g_cap);
        lv_group_focus_obj(g_cap);
    }
}

static void title_bar(const char *title, const char *right)
{
    mkrect(COL_HILITE, 0, 0, SCR_W, 17);
    mklabel(F_UI, COL_TITLE, 4, 1, title);
    if (right) {
        lv_obj_t *r = mklabel(F_SMALL, COL_DIM, 0, 2, right);
        lv_obj_update_layout(r);   /* force auto-size before we right-align it */
        lv_obj_set_pos(r, SCR_W - (int)lv_obj_get_width(r) - 4, 2);
    }
}

static void footer(const char *hint)
{
    mkrect(COL_HILITE, 0, SCR_H - 13, SCR_W, 13);
    mklabel(F_SMALL, COL_DIM, 4, SCR_H - 13, hint);
}

/* ---------------- endpoint -> request ---------------- */
static void ep_to_req(const endpoint_t *e, http_req_t *req)
{
    memset(req, 0, sizeof(*req));
    snprintf(req->method, sizeof(req->method), "%s", e->method[0] ? e->method : "GET");
    snprintf(req->url, sizeof(req->url), "%s", e->url);
    snprintf(req->headers, sizeof(req->headers), "%s", e->headers);
    snprintf(req->body, sizeof(req->body), "%s", e->body);
    req->timeout_ms = 10000;
    req->insecure = e->insecure;
}

static int status_pass(const endpoint_t *e, int ok, long status)
{
    if (!ok) return 0;
    if (e->expect > 0) return status == e->expect;
    return status >= 200 && status < 300;
}

/* ---------------- worker threads ---------------- */
static void *send_worker(void *arg)
{
    (void)arg;
    http_req_t req;
    pthread_mutex_lock(&g_job.mtx);
    req = g_job.req;
    pthread_mutex_unlock(&g_job.mtx);

    http_res_t res;
    http_perform(&req, &res);

    pthread_mutex_lock(&g_job.mtx);
    g_job.res = res;
    g_job.single_done = 1;
    pthread_mutex_unlock(&g_job.mtx);
    return NULL;
}

static void *check_worker(void *arg)
{
    (void)arg;
    int total;
    pthread_mutex_lock(&g_job.mtx);
    total = g_job.total;
    pthread_mutex_unlock(&g_job.mtx);

    for (int i = 0; i < total; i++) {
        const endpoint_t *e = store_get(i);
        http_req_t req; http_res_t res;
        ep_to_req(e, &req);
        http_perform(&req, &res);

        check_row_t row = {0};
        row.ok = res.ok;
        row.status = res.status;
        row.ms = res.ms;
        row.size = res.size;
        row.pass = status_pass(e, res.ok, res.status);
        if (!res.ok) snprintf(row.err, sizeof(row.err), "%s", res.err);
        http_res_free(&res);

        pthread_mutex_lock(&g_job.mtx);
        g_job.rows[i] = row;
        g_job.done_count = i + 1;
        pthread_mutex_unlock(&g_job.mtx);
    }
    return NULL;
}

static void start_send(int ep_idx)
{
    const endpoint_t *e = store_get(ep_idx);
    if (!e || g_job.active) return;
    http_res_free(&g_job.res);          /* release the previous response, if any */
    pthread_mutex_lock(&g_job.mtx);
    g_job.active = 1; g_job.is_check = 0; g_job.single_done = 0;
    g_job.single_ep = ep_idx;
    memset(&g_job.res, 0, sizeof(g_job.res));
    ep_to_req(e, &g_job.req);
    pthread_mutex_unlock(&g_job.mtx);
    g_scr = SCR_SENDING;
    clear_root();
    title_bar("RestCheck", NULL);
    mklabel(F_UI, COL_TEXT, 10, 60, "Sending...");
    mklabel(F_MONO, COL_DIM, 10, 82, e->url);
    pthread_create(&g_job.th, NULL, send_worker, NULL);
}

static void start_check(void)
{
    if (g_job.active || store_count() == 0) return;
    pthread_mutex_lock(&g_job.mtx);
    g_job.active = 1; g_job.is_check = 1;
    g_job.total = store_count();
    g_job.done_count = 0;
    memset(g_job.rows, 0, sizeof(g_job.rows));
    pthread_mutex_unlock(&g_job.mtx);
    pthread_create(&g_job.th, NULL, check_worker, NULL);
    show_check();
}

/* ---------------- list ---------------- */
#define LIST_ROWS 10
#define ROW_H     14
#define LIST_Y0   20

static void show_list(void)
{
    g_scr = SCR_LIST;
    clear_root();
    int n = store_count();
    if (g_sel >= n) g_sel = n ? n - 1 : 0;
    if (g_sel < g_top) g_top = g_sel;
    if (g_sel >= g_top + LIST_ROWS) g_top = g_sel - LIST_ROWS + 1;

    char cnt[16]; snprintf(cnt, sizeof(cnt), "%d reqs", n);
    title_bar("RestCheck", cnt);

    if (n == 0) {
        mklabel(F_SMALL, COL_DIM, 10, 60, "No requests. Press 'n' to add one.");
    }
    for (int r = 0; r < LIST_ROWS; r++) {
        int i = g_top + r;
        if (i >= n) break;
        const endpoint_t *e = store_get(i);
        int y = LIST_Y0 + r * ROW_H;
        if (i == g_sel) mkrect(COL_HILITE, 0, y - 1, SCR_W, ROW_H);
        char m[10]; snprintf(m, sizeof(m), "%-6s", e->method[0] ? e->method : "GET");
        mklabel(F_MONO, method_color(e->method), 4, y + 2, m);
        lv_obj_t *nm = mklabel(F_SMALL, i == g_sel ? COL_TEXT : COL_DIM, 52, y, e->name);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
        lv_obj_set_width(nm, SCR_W - 56);
    }
    footer("Enter:send  e:edit  n:new  d:del  a:all");
}

/* ---------------- editor ---------------- */
static void field_value(const endpoint_t *e, int f, char *out, size_t cap)
{
    switch (f) {
    case F_NAME:    snprintf(out, cap, "%s", e->name); break;
    case F_METHOD:  snprintf(out, cap, "%s", e->method[0] ? e->method : "GET"); break;
    case F_URL:     snprintf(out, cap, "%s", e->url); break;
    case F_HEADERS: snprintf(out, cap, "%s", e->headers[0] ? e->headers : "(none)"); break;
    case F_BODY:    snprintf(out, cap, "%s", e->body[0] ? e->body : "(none)"); break;
    case F_EXPECT:  if (e->expect > 0) snprintf(out, cap, "%d", e->expect);
                    else snprintf(out, cap, "any 2xx"); break;
    case F_TLS:     snprintf(out, cap, "%s", e->insecure ? "off (insecure)" : "on"); break;
    default:        out[0] = 0;
    }
}

static void show_editor(int idx)
{
    g_scr = SCR_EDITOR;
    g_edit_idx = idx;
    clear_root();
    const endpoint_t *e = store_get(idx);
    if (!e) { show_list(); return; }

    title_bar(g_editing ? "Editing field" : "Edit request", NULL);

    int y = 20;
    for (int f = 0; f < F_COUNT; f++) {
        if (f == g_field) mkrect(COL_HILITE, 0, y - 1, SCR_W, 18);
        mklabel(F_SMALL, f == g_field ? COL_CYAN : COL_DIM, 4, y, FIELD_LBL[f]);

        char val[EP_BODY];
        if (g_editing && f == g_field) {
            char tmp[EP_BODY + 2];
            snprintf(tmp, sizeof(tmp), "%s_", g_ebuf);   /* '_' = cursor */
            snprintf(val, sizeof(val), "%s", tmp);
        } else {
            field_value(e, f, val, sizeof(val));
        }
        /* collapse newlines for the one-line field preview */
        for (char *p = val; *p; p++) if (*p == '\n') *p = ' ';

        lv_obj_t *v = mklabel(F_SMALL, COL_TEXT, 92, y, val);
        lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
        lv_obj_set_width(v, SCR_W - 96);
        y += 18;
    }

    if (g_editing)
        footer("type to edit  Enter:ok  ESC:cancel");
    else
        footer("Enter:edit  s:save  g:send  ESC:back");
}

/* ---------------- multi-line field editor (headers / body) ----------------
 * A full-screen lv_textarea so Enter inserts a newline, arrows move the cursor,
 * and ESC commits the whole buffer back to the field. */
static void ml_key_cb(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    if (k != LV_KEY_ESC) return;                 /* let the textarea handle the rest */
    endpoint_t *ep = store_mutable(g_edit_idx);
    if (ep) {
        const char *txt = lv_textarea_get_text(g_ml_ta);
        if (g_ml_field == F_HEADERS) snprintf(ep->headers, sizeof(ep->headers), "%s", txt);
        else                         snprintf(ep->body, sizeof(ep->body), "%s", txt);
        store_save();
    }
    g_field = g_ml_field;
    show_editor(g_edit_idx);                     /* clear_root re-focuses g_cap */
}

static void show_mledit(int field)
{
    g_scr = SCR_MLEDIT;
    g_ml_field = field;
    clear_root();
    const endpoint_t *e = store_get(g_edit_idx);
    if (!e) { show_list(); return; }

    title_bar(field == F_HEADERS ? "Edit headers" : "Edit body", NULL);

    g_ml_ta = lv_textarea_create(g_root);
    lv_obj_set_pos(g_ml_ta, 0, 18);
    lv_obj_set_size(g_ml_ta, SCR_W, SCR_H - 18 - 13);
    lv_obj_set_style_bg_color(g_ml_ta, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_border_width(g_ml_ta, 0, 0);
    lv_obj_set_style_radius(g_ml_ta, 0, 0);
    lv_obj_set_style_text_font(g_ml_ta, F_MONO, 0);
    lv_obj_set_style_text_color(g_ml_ta, lv_color_hex(COL_TEXT), 0);
    lv_textarea_set_one_line(g_ml_ta, false);
    lv_textarea_set_max_length(g_ml_ta, field == F_HEADERS ? EP_HEADERS - 1 : EP_BODY - 1);
    lv_textarea_set_text(g_ml_ta, field == F_HEADERS ? e->headers : e->body);
    lv_obj_add_event_cb(g_ml_ta, ml_key_cb, LV_EVENT_KEY, NULL);
    lv_group_add_obj(g_grp, g_ml_ta);
    lv_group_focus_obj(g_ml_ta);                 /* keypad now drives the textarea */

    footer("Enter:newline  arrows:move  ESC:done");
}

/* ---------------- response ---------------- */
static char *build_resp_text(const http_res_t *res)
{
    /* headers block + blank line + pretty body */
    int is_json = 0;
    char *pretty = json_pretty(res->resp_body ? res->resp_body : "", &is_json);
    size_t hlen = res->resp_headers ? strlen(res->resp_headers) : 0;
    size_t plen = pretty ? strlen(pretty) : 0;
    char *out = malloc(hlen + plen + 8);
    if (!out) { free(pretty); return strdup("(out of memory)"); }
    out[0] = 0;
    if (hlen) { strcat(out, res->resp_headers); strcat(out, "\n"); }
    if (pretty) strcat(out, pretty);
    free(pretty);
    return out;
}

static void show_response(void)
{
    g_scr = SCR_RESP;
    clear_root();

    /* g_job.res is owned by us now (worker finished) */
    const endpoint_t *e = store_get(g_job.single_ep);
    http_res_t *res = &g_job.res;

    char head[80];
    uint32_t col;
    if (!res->ok) {
        col = COL_RED;
        snprintf(head, sizeof(head), "ERR  %s", res->err);
    } else {
        int pass = status_pass(e, res->ok, res->status);
        col = pass ? COL_GREEN : COL_RED;
        snprintf(head, sizeof(head), "%s  %ld", pass ? "PASS" : "FAIL", res->status);
    }
    mkrect(COL_HILITE, 0, 0, SCR_W, 17);
    mklabel(F_UI, col, 4, 1, head);
    if (res->ok) {
        char meta[48];
        snprintf(meta, sizeof(meta), "%.0fms  %ldB", res->ms, res->size);
        lv_obj_t *m = mklabel(F_SMALL, COL_DIM, 0, 2, meta);
        lv_obj_update_layout(m);
        lv_obj_set_pos(m, SCR_W - (int)lv_obj_get_width(m) - 4, 2);
    }

    g_scroll = lv_obj_create(g_root);
    lv_obj_set_pos(g_scroll, 0, 18);
    lv_obj_set_size(g_scroll, SCR_W, SCR_H - 18 - 13);
    lv_obj_set_style_bg_color(g_scroll, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_border_width(g_scroll, 0, 0);
    lv_obj_set_style_radius(g_scroll, 0, 0);
    lv_obj_set_style_pad_all(g_scroll, 3, 0);
    lv_obj_set_scroll_dir(g_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_scroll, LV_SCROLLBAR_MODE_AUTO);

    char *text = res->ok ? build_resp_text(res) : strdup(res->err[0] ? res->err : "(no response)");
    lv_obj_t *body = lv_label_create(g_scroll);
    lv_obj_set_style_text_font(body, F_MONO, 0);
    lv_obj_set_style_text_color(body, lv_color_hex(COL_TEXT), 0);
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(body, SCR_W - 12);
    lv_label_set_text(body, text ? text : "");
    free(text);

    footer("Up/Down:scroll  ESC:back");
}

/* ---------------- run-all check ---------------- */
static void show_check(void)
{
    g_scr = SCR_CHECK;
    clear_root();

    pthread_mutex_lock(&g_job.mtx);
    int total = g_job.total, done = g_job.done_count;
    check_row_t rows[EP_MAX];
    memcpy(rows, g_job.rows, sizeof(rows));
    pthread_mutex_unlock(&g_job.mtx);

    int passed = 0;
    for (int i = 0; i < done; i++) if (rows[i].pass) passed++;

    char t[24]; snprintf(t, sizeof(t), "%d/%d", done, total);
    title_bar("Run All", t);

    g_scroll = lv_obj_create(g_root);
    lv_obj_set_pos(g_scroll, 0, 18);
    lv_obj_set_size(g_scroll, SCR_W, SCR_H - 18 - 13);
    lv_obj_set_style_bg_color(g_scroll, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_border_width(g_scroll, 0, 0);
    lv_obj_set_style_pad_all(g_scroll, 2, 0);
    lv_obj_set_scroll_dir(g_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_scroll, LV_SCROLLBAR_MODE_AUTO);

    int y = 0;
    for (int i = 0; i < total; i++) {
        const endpoint_t *e = store_get(i);
        lv_obj_t *nm = lv_label_create(g_scroll);
        lv_obj_set_style_text_font(nm, F_SMALL, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(COL_TEXT), 0);
        lv_obj_set_pos(nm, 2, y);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
        lv_obj_set_width(nm, 150);
        lv_label_set_text(nm, e->name);

        lv_obj_t *st = lv_label_create(g_scroll);
        lv_obj_set_style_text_font(st, F_SMALL, 0);
        lv_obj_set_pos(st, 158, y);
        char s[48];
        if (i >= done) {
            lv_obj_set_style_text_color(st, lv_color_hex(COL_DIM), 0);
            snprintf(s, sizeof(s), "...");
        } else if (!rows[i].ok) {
            lv_obj_set_style_text_color(st, lv_color_hex(COL_RED), 0);
            snprintf(s, sizeof(s), "ERR %.20s", rows[i].err);
        } else {
            lv_obj_set_style_text_color(st, lv_color_hex(rows[i].pass ? COL_GREEN : COL_RED), 0);
            snprintf(s, sizeof(s), "%s %ld  %.0fms",
                     rows[i].pass ? "PASS" : "FAIL", rows[i].status, rows[i].ms);
        }
        lv_label_set_text(st, s);
        y += 15;
    }

    char f[40];
    if (done >= total) snprintf(f, sizeof(f), "%d/%d passed   ESC:back", passed, total);
    else               snprintf(f, sizeof(f), "running %d/%d ...", done, total);
    footer(f);
}

/* ---------------- job polling timer ---------------- */
static void poll_cb(lv_timer_t *t)
{
    (void)t;
    if (!g_job.active) return;

    pthread_mutex_lock(&g_job.mtx);
    int is_check = g_job.is_check;
    int single_done = g_job.single_done;
    int done = g_job.done_count, total = g_job.total;
    pthread_mutex_unlock(&g_job.mtx);

    if (!is_check) {
        if (single_done) {
            pthread_join(g_job.th, NULL);
            g_job.active = 0;
            show_response();              /* consumes g_job.res */
        }
    } else {
        if (g_scr == SCR_CHECK) show_check();   /* live refresh */
        if (done >= total) {
            pthread_join(g_job.th, NULL);
            g_job.active = 0;
        }
    }
}

/* ---------------- key handling ---------------- */
static void editor_commit(void)
{
    endpoint_t *e = store_mutable(g_edit_idx);
    if (!e) { g_editing = 0; return; }
    switch (g_field) {
    case F_NAME:    snprintf(e->name, sizeof(e->name), "%s", g_ebuf); break;
    case F_URL:     snprintf(e->url, sizeof(e->url), "%s", g_ebuf); break;
    case F_HEADERS: snprintf(e->headers, sizeof(e->headers), "%s", g_ebuf); break;
    case F_BODY:    snprintf(e->body, sizeof(e->body), "%s", g_ebuf); break;
    case F_EXPECT:  e->expect = atoi(g_ebuf); break;
    default: break;
    }
    g_editing = 0;
}

static void editor_begin_edit(void)
{
    endpoint_t *e = store_mutable(g_edit_idx);
    if (!e) return;
    /* method / tls are toggles, not text */
    if (g_field == F_METHOD) {
        int cur = 0;
        for (int i = 0; i < N_METHODS; i++) if (!strcmp(e->method, METHODS[i])) cur = i;
        snprintf(e->method, sizeof(e->method), "%s", METHODS[(cur + 1) % N_METHODS]);
        return;
    }
    if (g_field == F_TLS) { e->insecure = !e->insecure; return; }
    /* text fields: seed the edit buffer */
    if (g_field == F_EXPECT) {
        if (e->expect > 0) snprintf(g_ebuf, sizeof(g_ebuf), "%d", e->expect);
        else g_ebuf[0] = 0;
    } else {
        switch (g_field) {
        case F_NAME:    snprintf(g_ebuf, sizeof(g_ebuf), "%s", e->name); break;
        case F_URL:     snprintf(g_ebuf, sizeof(g_ebuf), "%s", e->url); break;
        case F_HEADERS: snprintf(g_ebuf, sizeof(g_ebuf), "%s", e->headers); break;
        case F_BODY:    snprintf(g_ebuf, sizeof(g_ebuf), "%s", e->body); break;
        }
    }
    g_editing = 1;
}

static void key_list(uint32_t k)
{
    int n = store_count();
    switch (k) {
    case LV_KEY_UP:    if (g_sel > 0) g_sel--; show_list(); break;
    case LV_KEY_DOWN:  if (g_sel < n - 1) g_sel++; show_list(); break;
    case LV_KEY_ENTER: if (n) start_send(g_sel); break;
    case 'e': if (n) { g_field = 0; g_editing = 0; show_editor(g_sel); } break;
    case 'n': {
        int idx = store_add();
        if (idx >= 0) { store_save(); g_sel = idx; g_field = 0; g_editing = 0; show_editor(idx); }
        break;
    }
    case 'd': if (n) { store_delete(g_sel); store_save(); show_list(); } break;
    case 'a': start_check(); break;
    default: break;
    }
}

static void key_editor(uint32_t k)
{
    if (g_editing) {
        if (k == LV_KEY_ENTER)          { editor_commit(); store_save(); show_editor(g_edit_idx); }
        else if (k == LV_KEY_ESC)       { g_editing = 0; show_editor(g_edit_idx); }
        else if (k == LV_KEY_BACKSPACE) {
            size_t l = strlen(g_ebuf); if (l) g_ebuf[l - 1] = 0; show_editor(g_edit_idx);
        } else if (k >= 0x20 && k < 0x7f) {
            size_t l = strlen(g_ebuf);
            if (l + 1 < sizeof(g_ebuf)) { g_ebuf[l] = (char)k; g_ebuf[l + 1] = 0; }
            show_editor(g_edit_idx);
        }
        return;
    }
    switch (k) {
    case LV_KEY_UP:    if (g_field > 0) g_field--; show_editor(g_edit_idx); break;
    case LV_KEY_DOWN:  if (g_field < F_COUNT - 1) g_field++; show_editor(g_edit_idx); break;
    case LV_KEY_LEFT:
    case LV_KEY_RIGHT:
        if (g_field == F_METHOD || g_field == F_TLS) { editor_begin_edit(); show_editor(g_edit_idx); }
        break;
    case LV_KEY_ENTER:
        if (g_field == F_HEADERS || g_field == F_BODY) { show_mledit(g_field); break; }
        editor_begin_edit(); show_editor(g_edit_idx); break;
    case 's': store_save(); show_list(); break;
    case 'g': store_save(); start_send(g_edit_idx); break;
    case LV_KEY_ESC: show_list(); break;
    default: break;
    }
}

static void scroll_by(int dy)
{
    if (g_scroll) lv_obj_scroll_by(g_scroll, 0, dy, LV_ANIM_OFF);
}

void key_cb(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    uint32_t kc = (k & 0x20000000u) ? (k & 0xFFu) : k;   /* strip Alt tag for nav */

    switch (g_scr) {
    case SCR_LIST:   key_list(kc); break;
    case SCR_EDITOR: key_editor(k); break;
    case SCR_RESP:
        if (kc == LV_KEY_UP)        scroll_by(-24);
        else if (kc == LV_KEY_DOWN) scroll_by(24);
        else if (kc == LV_KEY_LEFT) scroll_by(-120);
        else if (kc == LV_KEY_RIGHT)scroll_by(120);
        else if (kc == LV_KEY_ESC || kc == LV_KEY_ENTER) show_list();
        break;
    case SCR_CHECK:
        if (kc == LV_KEY_UP)        scroll_by(-24);
        else if (kc == LV_KEY_DOWN) scroll_by(24);
        else if ((kc == LV_KEY_ESC || kc == LV_KEY_ENTER) && !g_job.active) show_list();
        break;
    case SCR_SENDING: default: break;   /* keys ignored while in flight */
    }
}

/* ---------------- ABI entry points ---------------- */
void app_main(lv_obj_t *parent)
{
    g_root = parent;
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_set_style_bg_color(parent, lv_color_hex(COL_BG), 0);
    lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLLABLE);

    /* bind the host keypad indev to our group */
    g_grp = lv_group_create();
    for (lv_indev_t *id = lv_indev_get_next(NULL); id; id = lv_indev_get_next(id))
        if (lv_indev_get_type(id) == LV_INDEV_TYPE_KEYPAD) lv_indev_set_group(id, g_grp);

    http_global_init();
    store_load();
    show_list();
    g_poll = lv_timer_create(poll_cb, 80, NULL);

#if defined(RESTCHECK_TEST_HOOKS)
    const char *as = getenv("AUTO_SCREEN");
    if (as) {
        if      (!strcmp(as, "editor")) { g_field = 0; show_editor(0); }
        else if (!strcmp(as, "check"))  start_check();
    }
    const char * send = getenv("AUTO_SEND");
    if (send) start_send(atoi(send));
#endif
}

void app_event(int type, void *data)
{
    (void)data;
    if (type == CZ_EV_EXIT_REQUEST) {
        if (g_job.active) { pthread_join(g_job.th, NULL); g_job.active = 0; }
        http_res_free(&g_job.res);
        store_save();
        http_global_cleanup();
    } else if (type == CZ_EV_SIDE_KEY) {
        if (g_scr == SCR_LIST) start_check();      /* SIDE = quick run-all */
        else if (!g_job.active) show_list();
    }
}
