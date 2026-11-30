/* SPDX-License-Identifier: Apache-2.0 */
#include "lvgl.h"
#include "lvglplus_ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef LVP_GENERATED
#include "ui_gen.h"
#endif
static const char *option(int argc, char **argv, const char *key) {
    int i;
    for (i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], key))
            return argv[i + 1];
    return NULL;
}
#ifdef LVP_SOURCE_ENGINE
#include "lvglplus_source.h"

static char *read_source(const char *path) {
    if (!path)
        return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        perror(path);
        return NULL;
    }
    char *data = NULL;
    long size;
    if (fseek(fp, 0, SEEK_END) == 0 && (size = ftell(fp)) >= 0 && size <= 8 * 1024 * 1024 &&
        fseek(fp, 0, SEEK_SET) == 0 && (data = malloc((size_t)size + 1))) {
        if (fread(data, 1, size, fp) == (size_t)size && !memchr(data, 0, size))
            data[size] = 0;
        else {
            free(data);
            data = NULL;
        }
    }
    fclose(fp);
    return data;
}

#ifdef LVP_SOURCE_NATIVE
#include "lvglplus_source_native.h"
static int file_read(void *user, char *buf, size_t cap) {
    FILE *f = user;
    size_t n = fread(buf, 1, cap, f);
    return ferror(f) ? -1 : (int)n;
}
static lvp_source_reader open_reader(const char *path) {
    FILE *file = path ? fopen(path, "rb") : NULL;
    if (path && !file)
        perror(path);
    return (lvp_source_reader){file, file ? file_read : NULL};
}
#endif
static lvp_source *load_files(int argc, char **argv, FILE **replay_stream) {
    const char *replay_path = option(argc, argv, "--replay");
    char *manifest = read_source(option(argc, argv, "--manifest"));
    char error[512] = "Expected readable --manifest, --ui, --model and optional --replay";
    lvp_source *source = NULL;
#ifdef LVP_SOURCE_NATIVE
    lvp_source_reader ui = open_reader(option(argc, argv, "--ui"));
    lvp_source_reader model = open_reader(option(argc, argv, "--model"));
    lvp_source_reader replay = open_reader(replay_path);
    if (manifest && ui.read && model.read && (!replay_path || replay.read))
        source = lvp_source_load_readers(manifest, ui, model, replay, NULL, error, sizeof(error));
    if (ui.user)
        fclose(ui.user);
    if (model.user)
        fclose(model.user);
    if (source)
        *replay_stream = replay.user;
    else if (replay.user)
        fclose(replay.user);
#else
    (void)replay_stream;
    char *ui = read_source(option(argc, argv, "--ui"));
    char *model = read_source(option(argc, argv, "--model"));
    char *replay = read_source(replay_path);
    if (manifest && ui && model && (!replay_path || replay))
        source = lvp_source_load(manifest, ui, model, replay, NULL, error, sizeof(error));
    free(ui);
    free(model);
    free(replay);
#endif
    if (!source)
        fprintf(stderr, "%s\n", error);
    free(manifest);
    return source;
}
#endif
int main(int argc, char **argv) {
    const char *path = option(argc, argv, "--package"), *output = option(argc, argv, "--out"),
               *updates = option(argc, argv, "--updates"), *at = option(argc, argv, "--at"),
               *tree = option(argc, argv, "--tree");
    const lvp_schema *schema = NULL;
    lvp_package *package = NULL;
    lvp_context *context = NULL;
    lvp_ui *ui = NULL;
    int status = 1;
    uint64_t now = at ? (uint64_t)strtoull(at, NULL, 10) : 0;
    uint32_t i;
#ifdef LVP_SOURCE_ENGINE
    FILE *replay_stream = NULL;
    lvp_source *source = NULL;
    if (option(argc, argv, "--manifest")) {
        if (path || !(source = load_files(argc, argv, &replay_stream)))
            return 2;
        context = lvp_source_context(source);
        schema = lvp_get_schema(context);
    } else
#endif
        if (path) {
        FILE *f = fopen(path, "rb");
        long size;
        uint8_t *data;
        char error[256];
        if (!f) {
            perror(path);
            return 1;
        }
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        rewind(f);
        if (size < 0 || size > 8 * 1024 * 1024) {
            fclose(f);
            return 1;
        }
        data = malloc((size_t)size);
        if (!data || fread(data, 1, (size_t)size, f) != (size_t)size) {
            fclose(f);
            free(data);
            return 1;
        }
        fclose(f);
        package = lvp_package_load(data, (size_t)size, error, sizeof(error));
        free(data);
        if (!package) {
            fprintf(stderr, "%s\n", error);
            return 1;
        }
        schema = lvp_package_schema(package);
    }
#ifdef LVP_GENERATED
    else
        schema = &LVP_SCHEMA;
#endif
    if (!schema) {
        fprintf(stderr, "Pass --package file.lvp or build with LVP_UI_DIR\n");
        return 2;
    }
    lv_init();
#ifdef LVP_FONTS
    extern void lvp_register_project_fonts(void);
    lvp_register_project_fonts();
#endif
#ifdef LVP_CUSTOM
    {
        extern void lvp_register_custom_widgets(void);
        lvp_register_custom_widgets();
    }
#endif
#ifdef LVP_SOURCE_ENGINE
    if (!source)
#endif
        context = lvp_create(schema, NULL);
    if (!context) {

        goto cleanup;
    }
    if (updates) {
        FILE *f = fopen(updates, "rb");
        char line[2048];
        if (!f) {
            perror(updates);

            goto cleanup;
        }
        lvp_batch_begin(context);
        while (fgets(line, sizeof(line), f)) {
            char *name = line, *value = strchr(line, '\t'), *q;
            int32_t index;
            lvp_result result;
            if (!value) {
                fprintf(stderr, "Invalid update\n");
                fclose(f);
                goto cleanup;
            }
            *value++ = 0;
            q = strchr(value, '\t');
            if (q)
                *q++ = 0;
            index = lvp_find(context, name);
            if (index < 0 || !value || !q) {
                fprintf(stderr, "Invalid update\n");
                fclose(f);
                goto cleanup;
            }
            if (schema->signals[index].type == LVP_STRING)
                result = lvp_set_string(context, (uint32_t)index, value, now, (lvp_quality)atoi(q));
            else
                result =
                    lvp_set_number(context, (uint32_t)index, strtod(value, NULL), now, (lvp_quality)atoi(q));
            if (result != LVP_OK) {
                fprintf(stderr, "Rejected update %s: %d\n", name, result);
                fclose(f);
                goto cleanup;
            }
        }
        fclose(f);
        lvp_batch_end(context);
    }
    ui = lvp_ui_create(context);
    if (!ui) {

        goto cleanup;
    }
#ifdef LVP_SOURCE_ENGINE
    if (source && lvp_source_advance(source, 0) != LVP_OK)
        goto cleanup;
#endif
    lvp_ui_tick(ui, 0);
    {
        const char *steps = option(argc, argv, "--steps");
        if (steps) {
            FILE *file = fopen(steps, "rb");
            char line[512];
            uint64_t previous = 0;
            if (!file) {

                status = 2;
                goto cleanup;
            }
            while (fgets(line, sizeof(line), file)) {
                char *value = strchr(line, '\t');
                int ok = 0;
                if (value) {
                    *value++ = 0;
                    value[strcspn(value, "\r\n")] = 0;
                    if (!strcmp(line, "tick")) {
                        char *end;
                        unsigned long long at = strtoull(value, &end, 10);
                        if (value[0] >= '0' && value[0] <= '9' && !*end && at >= previous) {
#ifdef LVP_SOURCE_ENGINE
                            if (source && lvp_source_advance(source, at) != LVP_OK)
                                goto cleanup;
#endif
                            lvp_ui_tick(ui, (uint64_t)at);
                            previous = (uint64_t)at;
                            ok = 1;
                        }
                    } else if (!strcmp(line, "command")) {
                        int32_t id = lvp_command(context, value);
                        ok = id > 0 && lvp_command_state(context, (uint32_t)id) != LVP_COMMAND_FAILED;
                    } else if (!strcmp(line, "number")) {
                        char *arg = strchr(value, '\t');
                        if (arg) {
                            *arg++ = 0;
                            char *end;
                            double number = strtod(arg, &end);
                            if (end != arg && !*end && isfinite(number)) {
                                int32_t id = lvp_command_number(context, value, number);
                                ok = id > 0 && lvp_command_state(context, (uint32_t)id) != LVP_COMMAND_FAILED;
                            }
                        }
                    } else if (!strcmp(line, "input")) {
                        int32_t id = lvp_ui_action(ui, value);
                        ok = id > 0 && lvp_command_state(context, (uint32_t)id) != LVP_COMMAND_FAILED;
                    }
                }
                if (!ok) {
                    fprintf(stderr, "Invalid or failed deterministic step\n");
                    fclose(file);

                    status = 2;
                    goto cleanup;
                }
            }
            fclose(file);
            if (now < previous)
                now = previous;
        }
    }
#ifdef LVP_SOURCE_ENGINE
    if (source && lvp_source_advance(source, now) != LVP_OK)
        goto cleanup;
#endif
    lvp_ui_tick(ui, now);
    if (output) {
        FILE *f = fopen(output, "wb");
        const uint8_t *pixels = lvp_ui_pixels(ui);
        size_t p, total = (size_t)schema->width * schema->height;
        if (!f) {
            perror(output);
            goto cleanup;
        }
        fprintf(f, "P6\n%u %u\n255\n", schema->width, schema->height);
        for (p = 0; p < total; p++) {
            uint8_t rgb[] = {pixels[p * 4 + 2], pixels[p * 4 + 1], pixels[p * 4]};
            fwrite(rgb, 1, 3, f);
        }
        fclose(f);
    }
    if (tree) {
        FILE *f = fopen(tree, "wb");
        if (!f)
            goto cleanup;
        for (i = 0; i < schema->node_count; i++) {
            int32_t x, y, w, h;
            lvp_ui_bounds(ui, i, &x, &y, &w, &h);
            fprintf(f, "%s\t%u\t%d\t%d\t%d\t%d\n", schema->nodes[i].id, schema->nodes[i].kind, x, y, w, h);
        }
        fclose(f);
    }
    for (i = 0; i < schema->signal_count; i++) {
        const lvp_value *v = lvp_get(context, i);
        printf("%s\t%.12g\t%u\t%s\n", schema->signals[i].name, v->number, v->quality, v->text);
    }
    status = 0;
cleanup:
    lvp_ui_destroy(ui);
#ifdef LVP_SOURCE_ENGINE
    if (replay_stream)
        fclose(replay_stream);
    if (source)
        lvp_source_destroy(source);
    else
#endif
    {
        lvp_destroy(context);
        lvp_package_free(package);
    }
    lv_deinit();
    return status;
}
