// Minimal host stub of the Pebble API surface main.c uses. Type-checks only.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
typedef struct { int16_t x, y; } GPoint;
typedef struct { int16_t w, h; } GSize;
typedef struct { GPoint origin; GSize size; } GRect;
#define GRect(x, y, w, h) ((GRect){{(x), (y)}, {(w), (h)}})
typedef union { uint8_t argb; } GColor;
#define GColorBlack ((GColor){0xC0})
#define GColorWhite ((GColor){0xFF})
#define GColorIslamicGreen ((GColor){0xC8})
#define GColorChromeYellow ((GColor){0xF8})
#define GColorDarkCandyAppleRed ((GColor){0xE0})
#define GColorDukeBlue ((GColor){0xC2})
#define GColorDarkGray ((GColor){0xD5})
#define PBL_IF_COLOR_ELSE(a, b) (a)
typedef enum { GCornerNone = 0, GCornersAll = 15 } GCornerMask;
typedef enum { GTextOverflowModeWordWrap, GTextOverflowModeTrailingEllipsis, GTextOverflowModeFill } GTextOverflowMode;
typedef enum { GTextAlignmentLeft, GTextAlignmentCenter, GTextAlignmentRight } GTextAlignment;
typedef struct GTextAttributes GTextAttributes;
typedef struct GContext GContext;
typedef struct FontInfo *GFont;
#define FONT_KEY_GOTHIC_14 "RESOURCE_ID_GOTHIC_14"
#define FONT_KEY_GOTHIC_18_BOLD "RESOURCE_ID_GOTHIC_18_BOLD"
#define FONT_KEY_GOTHIC_24_BOLD "RESOURCE_ID_GOTHIC_24_BOLD"
#define FONT_KEY_GOTHIC_28_BOLD "RESOURCE_ID_GOTHIC_28_BOLD"
GFont fonts_get_system_font(const char *key);
void graphics_context_set_fill_color(GContext *, GColor);
void graphics_context_set_stroke_color(GContext *, GColor);
void graphics_context_set_text_color(GContext *, GColor);
void graphics_fill_rect(GContext *, GRect, uint16_t, GCornerMask);
void graphics_draw_round_rect(GContext *, GRect, uint16_t);
void graphics_draw_text(GContext *, const char *, GFont, GRect, GTextOverflowMode, GTextAlignment, GTextAttributes *);
typedef struct Layer Layer;
typedef void (*LayerUpdateProc)(Layer *, GContext *);
Layer *layer_create(GRect);
void layer_destroy(Layer *);
GRect layer_get_bounds(const Layer *);
void layer_set_update_proc(Layer *, LayerUpdateProc);
void layer_add_child(Layer *, Layer *);
void layer_mark_dirty(Layer *);
typedef struct Window Window;
typedef void (*WindowHandler)(Window *);
typedef struct { WindowHandler load, appear, disappear, unload; } WindowHandlers;
Window *window_create(void);
void window_destroy(Window *);
Layer *window_get_root_layer(const Window *);
void window_set_window_handlers(Window *, WindowHandlers);
void window_stack_push(Window *, bool);
typedef void *ClickRecognizerRef;
typedef void (*ClickHandler)(ClickRecognizerRef, void *);
typedef void (*ClickConfigProvider)(void *);
typedef enum { BUTTON_ID_BACK, BUTTON_ID_UP, BUTTON_ID_SELECT, BUTTON_ID_DOWN } ButtonId;
void window_set_click_config_provider(Window *, ClickConfigProvider);
void window_single_click_subscribe(ButtonId, ClickHandler);
void window_long_click_subscribe(ButtonId, uint16_t, ClickHandler, ClickHandler);
typedef enum { SECOND_UNIT = 1, MINUTE_UNIT = 2 } TimeUnits;
typedef void (*TickHandler)(struct tm *, TimeUnits);
void tick_timer_service_subscribe(TimeUnits, TickHandler);
void tick_timer_service_unsubscribe(void);
typedef enum { TUPLE_BYTE_ARRAY, TUPLE_CSTRING, TUPLE_UINT, TUPLE_INT } TupleType;
typedef struct __attribute__((__packed__)) {
  uint32_t key; TupleType type:8; uint16_t length;
  union { uint8_t data[0]; char cstring[0]; uint8_t uint8; uint16_t uint16; uint32_t uint32;
          int8_t int8; int16_t int16; int32_t int32; } value[];
} Tuple;
typedef struct DictionaryIterator DictionaryIterator;
Tuple *dict_find(const DictionaryIterator *, const uint32_t);
int dict_write_uint8(DictionaryIterator *, const uint32_t, const uint8_t);
typedef enum { APP_MSG_OK = 0 } AppMessageResult;
typedef void (*AppMessageInboxReceived)(DictionaryIterator *, void *);
AppMessageResult app_message_open(uint32_t, uint32_t);
AppMessageResult app_message_outbox_begin(DictionaryIterator **);
AppMessageResult app_message_outbox_send(void);
void *app_message_register_inbox_received(AppMessageInboxReceived);
bool persist_exists(uint32_t);
int persist_read_data(uint32_t, void *, size_t);
int persist_write_data(uint32_t, const void *, size_t);
int32_t persist_read_int(uint32_t);
int persist_write_int(uint32_t, int32_t);
int persist_delete(uint32_t);
bool clock_is_24h_style(void);
void vibes_short_pulse(void);
void vibes_double_pulse(void);
void app_event_loop(void);
// message_keys.auto.h equivalents
extern uint32_t MESSAGE_KEY_JS_READY, MESSAGE_KEY_REQUEST, MESSAGE_KEY_DIR, MESSAGE_KEY_STATUS,
  MESSAGE_KEY_TRAIN_COUNT, MESSAGE_KEY_TRAIN_DEP, MESSAGE_KEY_TRAIN_PLAT, MESSAGE_KEY_TRAIN_FLAGS,
  MESSAGE_KEY_TRAIN_DELAY, MESSAGE_KEY_CFG_SEED50_M, MESSAGE_KEY_CFG_SEED95_M, MESSAGE_KEY_CFG_SEED50_E,
  MESSAGE_KEY_CFG_SEED95_E, MESSAGE_KEY_CFG_ALLOW_M, MESSAGE_KEY_CFG_ALLOW_E, MESSAGE_KEY_CFG_CUTOFF, MESSAGE_KEY_CFG_HOME, MESSAGE_KEY_CFG_WORK, MESSAGE_KEY_CFG_WARN_M, MESSAGE_KEY_CFG_WARN_E,
  MESSAGE_KEY_CFG_SCHEDULE, MESSAGE_KEY_CFG_EXCLUDE;
void vibes_long_pulse(void);
void window_stack_pop_all(const bool animated);
typedef int32_t WakeupId;
typedef void (*WakeupHandler)(WakeupId wakeup_id, int32_t cookie);
WakeupId wakeup_schedule(time_t timestamp, int32_t cookie, bool notify_if_missed);
void wakeup_cancel_all(void);
void wakeup_service_subscribe(WakeupHandler handler);
bool wakeup_get_launch_event(WakeupId *wakeup_id, int32_t *cookie);
typedef enum { APP_LAUNCH_SYSTEM, APP_LAUNCH_USER, APP_LAUNCH_PHONE, APP_LAUNCH_WAKEUP } AppLaunchReason;
AppLaunchReason launch_reason(void);
