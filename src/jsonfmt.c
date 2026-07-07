/* jsonfmt.c — JSON pretty-printer built on the vendored cJSON. */
#include "jsonfmt.h"
#include "cJSON.h"

#include <stdlib.h>
#include <string.h>

static char *dup_or_empty(const char *s)
{
    char *r = strdup(s ? s : "");
    return r;
}

char *json_pretty(const char *in, int *is_json)
{
    if (is_json) *is_json = 0;
    if (!in) return dup_or_empty("");

    cJSON *root = cJSON_Parse(in);
    if (!root) return dup_or_empty(in);         /* not JSON: passthrough */

    char *pretty = cJSON_Print(root);           /* indented, malloc'd by cJSON */
    cJSON_Delete(root);
    if (!pretty) return dup_or_empty(in);

    /* cJSON_Print uses its own allocator (default malloc here) — hand it back as
     * a plain malloc'd buffer the caller frees. */
    if (is_json) *is_json = 1;
    return pretty;
}
