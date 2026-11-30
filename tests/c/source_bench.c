/* SPDX-License-Identifier: Apache-2.0 */
#include "lvgl.h"
#include "lvglplus_source.h"
#include "lvglplus_ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Track requested live heap bytes during one source load in ASan builds.
 * The single-threaded benchmark enables hooks only around lvp_source_load. */
#ifdef LVP_MEASURE_HEAP
#include <sanitizer/allocator_interface.h>
static size_t live_bytes, peak_bytes;
static int tracking;
void __sanitizer_malloc_hook(const volatile void *ptr, size_t bytes) {
    if (tracking && ptr) {
        live_bytes += bytes;
        if (live_bytes > peak_bytes)
            peak_bytes = live_bytes;
    }
}
void __sanitizer_free_hook(const volatile void *ptr) {
    if (tracking && ptr)
        live_bytes -= __sanitizer_get_allocated_size((const void *)ptr);
}
#endif

static char *read_input(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END)) {
        fclose(f);
        return NULL;
    }
    long size = ftell(f);
    if (size < 0 || size > 8 * 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    char *out = malloc((size_t)size + 1);
    if (out && fread(out, 1, (size_t)size, f) == (size_t)size)
        out[size] = 0;
    else {
        free(out);
        out = NULL;
    }
    fclose(f);
    return out;
}
#ifdef LVP_SOURCE_NATIVE
#include "lvglplus_source_native.h"
static int read_bytes(void *user, char *buf, size_t capacity) {
    FILE *file = user;
    size_t n = fread(buf, 1, capacity, file);
    return ferror(file) ? -1 : (int)n;
}
static lvp_source *load_files(char **paths, char *error, size_t capacity) {
    char *manifest = read_input(paths[0]);
    FILE *ui = fopen(paths[1], "rb"), *model = fopen(paths[2], "rb");
    lvp_source *source = NULL;
    if (manifest && ui && model)
        source = lvp_source_load_readers(manifest, (lvp_source_reader){ui, read_bytes},
                                         (lvp_source_reader){model, read_bytes}, (lvp_source_reader){0}, NULL,
                                         error, capacity);
    else
        snprintf(error, capacity, "cannot read project files");
    if (ui)
        fclose(ui);
    if (model)
        fclose(model);
    free(manifest);
    return source;
}
#endif
static int compare(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}
int main(int argc, char **argv) {
    int stream = 0;
#ifdef LVP_SOURCE_NATIVE
    if (argc == 5 && !strcmp(argv[4], "--files"))
        stream = 1;
#endif
    if (argc != 4 && !stream) {
        fprintf(stderr, "usage: lvp_source_bench manifest ui.xml model.xml\n");
        return 2;
    }
    char *manifest = read_input(argv[1]), *ui_xml = read_input(argv[2]), *model = read_input(argv[3]);
    if (!manifest || !ui_xml || !model)
        return 1;
    enum { samples = 101 };
    double loads[samples], renders[samples];
    lv_init();
    for (unsigned i = 0; i <= samples; i++) {
        char error[256];
        clock_t before = clock();
#ifdef LVP_MEASURE_HEAP
        /* Warm-up covers process-global lazy allocations. */
        live_bytes = peak_bytes = 0;
        tracking = (i == 1);
#endif
        lvp_source *s;
#ifdef LVP_SOURCE_NATIVE
        if (stream)
            s = load_files(argv + 1, error, sizeof(error));
        else
#endif
            s = lvp_source_load(manifest, ui_xml, model, NULL, NULL, error, sizeof(error));
#ifdef LVP_MEASURE_HEAP
        tracking = 0;
        if (i == 1)
            printf("source_peak_bytes=%zu source_retained_bytes=%zu\n", peak_bytes, live_bytes);
#endif
        clock_t loaded = clock();
        if (!s) {
            fprintf(stderr, "%s\n", error);
            return 1;
        }
        lvp_ui *ui = lvp_ui_create(lvp_source_context(s));
        if (!ui)
            return 1;
        lvp_ui_tick(ui, 0);
        clock_t drawn = clock();
        if (i) {
            loads[i - 1] = (loaded - before) * 1e6 / CLOCKS_PER_SEC;
            renders[i - 1] = (drawn - loaded) * 1e6 / CLOCKS_PER_SEC;
        }
        lvp_ui_destroy(ui);
        lvp_source_destroy(s);
    }
    lv_deinit();
    free(manifest);
    free(ui_xml);
    free(model);
    qsort(loads, samples, sizeof(double), compare);
    qsort(renders, samples, sizeof(double), compare);
    printf("samples=%d load_p50_us=%.0f load_p95_us=%.0f first_frame_p50_us=%.0f first_frame_p95_us=%.0f\n",
           samples, loads[50], loads[95], renders[50], renders[95]);
    return 0;
}
