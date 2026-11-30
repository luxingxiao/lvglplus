#ifndef LVGLPLUS_SOURCE_H
#define LVGLPLUS_SOURCE_H
#include "lvglplus.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct lvp_source lvp_source;
/* Inputs are NUL-terminated UTF-8. Replay may be NULL. Context is borrowed.
 * Destroy any attached renderer before destroying its source. */
lvp_source *lvp_source_load(const char *manifest, const char *ui, const char *model, const char *replay,
                            const lvp_hal *hal, char *error, size_t capacity);
lvp_context *lvp_source_context(lvp_source *source);
lvp_result lvp_source_advance(lvp_source *source, uint64_t now_ms);
void lvp_source_destroy(lvp_source *source);
#ifdef __cplusplus
}
#endif
#endif
