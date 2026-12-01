/* SPDX-License-Identifier: Apache-2.0 */
#ifndef LVGLPLUS_UI_H
#define LVGLPLUS_UI_H
#include "lvglplus.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct lvp_ui lvp_ui;
#define LVP_WIDGET_ABI 1
/* Registry entries and names must outlive every UI. Register before creating any view.
   Return an lv_obj_t from create; LVGL delete events own widget-specific cleanup. */
typedef struct {
    uint32_t abi;
    const char *name;
    void *(*create)(void *parent);
    void (*property)(void *object, const char *name, const char *value);
} lvp_widget_factory;
lvp_result lvp_ui_register_widget(const lvp_widget_factory *factory);
lvp_result lvp_ui_register_font(const char *name, const void *lv_font);
lvp_result lvp_ui_locale(lvp_ui *ui, const char *locale);
/* Restart deterministic animations using the next UI tick as time zero. */
void lvp_ui_restart_animations(lvp_ui *ui);
/* LVGL must be initialized before create. Context and schema must outlive UI. */
lvp_ui *lvp_ui_create(lvp_context *context);
/* Atomically present a borrowed model, or detach on NULL. display is the BSP LVGL display,
 * or NULL for the host pixel renderer. Initialize *view to NULL. */
lvp_result lvp_ui_present(lvp_ui **view, lvp_context *context, void *display);
void lvp_ui_destroy(lvp_ui *ui);
void lvp_ui_tick(lvp_ui *ui, uint64_t now_ms);
const uint8_t *lvp_ui_pixels(const lvp_ui *ui); /* BGRA8888 framebuffer */
uint32_t lvp_ui_width(const lvp_ui *ui);
uint32_t lvp_ui_height(const lvp_ui *ui);
/* Semantic input: platform keys, handlebar adapters and browser share this entry. */
int32_t lvp_ui_action(lvp_ui *ui, const char *action);
void lvp_ui_pointer(lvp_ui *ui, int32_t x, int32_t y, int pressed);
lvp_result lvp_ui_navigate(lvp_ui *ui, const char *page);
int32_t lvp_ui_hit_test(lvp_ui *ui, int32_t x, int32_t y);
lvp_result lvp_ui_bounds(lvp_ui *ui, uint32_t node, int32_t *x, int32_t *y, int32_t *width, int32_t *height);
/* Transactional bundle reload: mount verified resources first. On failure, all old pointers
   remain valid. On success old context subscriptions/adapters are destroyed; reattach app handlers. */
lvp_result lvp_ui_replace(lvp_ui **ui, lvp_context **context, lvp_package **package, const uint8_t *bundle,
                          size_t length, char *error, size_t error_size);
/* Mount pages inside a borrowed LVGL container. Destroy the view before deleting its parent.
 * lvp_ui_present can subsequently replace or unmount this view atomically. */
lvp_ui *lvp_ui_embed(lvp_context *context, void *parent);
/* Borrow an adapter object by schema node ID until the view is replaced or destroyed. */
void *lvp_ui_object(lvp_ui *ui, const char *id);
/* Map a local PNG path to a firmware LVGL image descriptor. Both outlive all views. */
lvp_result lvp_ui_register_image(const char *path, const void *descriptor);
/* Canvas-free firmware path: attach to an application's initialized lv_display. */
lvp_ui *lvp_ui_attach(lvp_context *context, void *lv_display);
#ifdef __cplusplus
}
#endif
#endif
