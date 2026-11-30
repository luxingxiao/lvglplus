/* SPDX-License-Identifier: Apache-2.0 */
#ifndef LVGLPLUS_SOURCE_NATIVE_H
#define LVGLPLUS_SOURCE_NATIVE_H
#include "lvglplus_source.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Return the byte count, zero at EOF, or -1 on I/O failure. */
typedef struct {
    void *user;
    int (*read)(void *user, char *dst, size_t capacity);
} lvp_source_reader;
/* XML readers are consumed during load. Optional JSONL reader (and its user)
 * must remain usable until EOF or source destruction. Files belong to caller. */
lvp_source *lvp_source_load_readers(const char *manifest, lvp_source_reader ui, lvp_source_reader model,
                                    lvp_source_reader replay, const lvp_hal *hal, char *error,
                                    size_t capacity);
#ifdef __cplusplus
}
#endif
#endif
