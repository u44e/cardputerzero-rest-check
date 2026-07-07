/* jsonfmt.h — pretty-print a response body when it parses as JSON. */
#ifndef RESTCHECK_JSONFMT_H
#define RESTCHECK_JSONFMT_H

/* Returns a malloc'd string the caller must free.
 * If *in parses as JSON, returns an indented rendering and sets *is_json=1.
 * Otherwise returns a copy of *in and sets *is_json=0. Never returns NULL for
 * a non-NULL input (falls back to strdup). */
char *json_pretty(const char *in, int *is_json);

#endif /* RESTCHECK_JSONFMT_H */
