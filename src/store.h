/* store.h — saved REST endpoints, flat key=value persistence.
 * File: $RESTCHECK_CONF else /sdcard/restcheck.conf. Seeds examples if missing. */
#ifndef RESTCHECK_STORE_H
#define RESTCHECK_STORE_H

#define EP_MAX        24
#define EP_NAME       40
#define EP_METHOD     8
#define EP_URL        512
#define EP_HEADERS    512     /* "Key: Value" lines, '\n'-separated */
#define EP_BODY       1024

typedef struct {
    char name[EP_NAME];
    char method[EP_METHOD];   /* GET / POST / PUT / PATCH / DELETE / HEAD */
    char url[EP_URL];
    char headers[EP_HEADERS];
    char body[EP_BODY];
    int  expect;              /* expected HTTP status; 0 = any 2xx counts as PASS */
    int  insecure;            /* 1 = skip TLS verification */
} endpoint_t;

void             store_load(void);          /* load (or seed defaults) */
int              store_save(void);          /* 0 ok, -1 fail */
int              store_count(void);
const endpoint_t *store_get(int i);         /* NULL if out of range */
endpoint_t       *store_mutable(int i);     /* for the editor */
int              store_add(void);           /* new blank endpoint -> index, or -1 */
void             store_delete(int i);

#endif /* RESTCHECK_STORE_H */
