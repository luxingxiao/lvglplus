/* SPDX-License-Identifier: Apache-2.0 */
#ifndef LVGLPLUS_A2UI_H
#define LVGLPLUS_A2UI_H
#include "lvglplus.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LVP_A2UI_CATALOG "urn:lvglplus:a2ui:mcu:1"
#define LVP_A2UI_MAX_FRAME 16384
typedef struct lvp_a2ui lvp_a2ui;
typedef struct {
    uint16_t width, height;
    void *user;
    /* On success detach the old view before returning. NULL must synchronously unmount it and succeed.
     * On failure keep the old view. Context ownership stays with the session. */
    int (*present)(void *user, lvp_context *next);
    /* Return an RFC 3339 wall-clock timestamp (e.g. from RTC/SNTP). */
    const char *(*timestamp)(void *user);
    /* Copy or enqueue synchronously. Metadata is a separate transport attachment.
     * All calls are on the UI thread. Do not reenter the session from callbacks. */
    int (*send)(void *user, const char *message, const char *metadata);
} lvp_a2ui_config;
/* Static metadata for transport negotiation. */
const char *lvp_a2ui_capabilities_metadata(void);
lvp_a2ui *lvp_a2ui_create(const lvp_a2ui_config *config);
/* One complete UTF-8 JSON envelope per call. Unresolved forward references
 * are retained until a subsequent update completes the component tree. */
lvp_result lvp_a2ui_receive(lvp_a2ui *session, const char *json, size_t bytes, char *error, size_t capacity);
void lvp_a2ui_destroy(lvp_a2ui *session);
#ifdef __cplusplus
}
#endif
#endif
