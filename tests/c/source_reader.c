/* SPDX-License-Identifier: Apache-2.0 */
#include "lvglplus_source_native.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *bytes;
    size_t available, chunk;
    int eof;
} stream;

static int read_chunk(void *user, char *dst, size_t capacity) {
    stream *s = user;
    size_t n = s->available;
    if (!n)
        return s->eof;
    if (n > capacity)
        n = capacity;
    if (n > s->chunk)
        n = s->chunk;
    memcpy(dst, s->bytes, n);
    s->bytes += n;
    s->available -= n;
    return (int)n;
}
#define REQUIRE(test)                                                                                        \
    do {                                                                                                     \
        if (!(test)) {                                                                                       \
            fprintf(stderr, "failed at line %d: %s\n", __LINE__, #test);                                     \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
int main(void) {
    const char *manifest =
        "{\"formatVersion\":1,\"lvglVersion\":\"9.5.0\",\"targets\":[{\"width\":24,\"height\":32}]}";
    const char *ui =
        "<dashboard version='1'><page id='home'><panel bg='#000000' bgEnd='#334455' gradientDirection='vertical' clip='true'>"
        "<text text='A &amp; B 界面'/></panel></page></dashboard>";
    const char *model = "<model version='1'><signal name='n' type='integer'/></model>";
    const char *records = "\r\n{\"atMs\":0,\"values\":{\"n\":1}}\r\n{\"atMs\":5,\"values\":{\"n\":2},"
                          "\"qualities\":{\"n\":\"stale\"},\"timestamps\":{\"n\":4}}";
    stream inputs[] = {
        {ui, strlen(ui), 1, 0}, {model, strlen(model), 2, 0}, {records, strlen(records), 3, 0}};
    lvp_source_reader readers[] = {{inputs, read_chunk}, {inputs + 1, read_chunk}, {inputs + 2, read_chunk}};
    char error[128];
    lvp_source *source =
        lvp_source_load_readers(manifest, readers[0], readers[1], readers[2], NULL, error, sizeof(error));
    REQUIRE(source && inputs[2].available > 0);
    REQUIRE(lvp_source_advance(source, 0) == LVP_OK);
    const lvp_value *v = lvp_get(lvp_source_context(source), 0);
    REQUIRE(v && v->number == 1);
    REQUIRE(lvp_source_advance(source, 5) == LVP_OK);
    REQUIRE(v->number == 2 && v->quality == LVP_STALE && v->timestamp_ms == 4);
    REQUIRE(lvp_source_advance(source, 1) == LVP_RANGE);
    inputs[1] = (stream){model, strlen(model) / 2, 3, -1};
    REQUIRE(
        !lvp_source_load_readers(manifest, readers[0], readers[1], readers[2], NULL, error, sizeof(error)));
    REQUIRE(strstr(error, "reader failed") && v->number == 2);
    lvp_source_destroy(source);
    return 0;
}
