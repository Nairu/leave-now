// Simulates the watch app's wakeup flow on the desktop: main.c is compiled
// against an in-memory fake of the Pebble APIs, with a controllable clock.
// Build: gcc -std=gnu99 -Itest/stub -Isrc/c test/sim_main.c src/c/logic.c -o /tmp/sim
#include <assert.h>
#include <pebble.h>

static time_t g_now;
static time_t fake_time(time_t *t) { if (t) *t = g_now; return g_now; }
#define time(x) fake_time(x)
#define main app_main
#include "../src/c/main.c"
#undef main
#undef time

// ---------------------------------------------------------------- fakes
uint32_t MESSAGE_KEY_JS_READY = 1, MESSAGE_KEY_REQUEST = 2, MESSAGE_KEY_DIR = 3, MESSAGE_KEY_STATUS = 4,
  MESSAGE_KEY_TRAIN_COUNT = 5, MESSAGE_KEY_TRAIN_DEP = 10, MESSAGE_KEY_TRAIN_PLAT = 20,
  MESSAGE_KEY_TRAIN_FLAGS = 30, MESSAGE_KEY_TRAIN_DELAY = 40, MESSAGE_KEY_CFG_SEED50_M = 50,
  MESSAGE_KEY_CFG_SEED95_M = 51, MESSAGE_KEY_CFG_SEED50_E = 52, MESSAGE_KEY_CFG_SEED95_E = 53,
  MESSAGE_KEY_CFG_ALLOW_M = 54, MESSAGE_KEY_CFG_ALLOW_E = 55, MESSAGE_KEY_CFG_CUTOFF = 56,
  MESSAGE_KEY_CFG_HOME = 57, MESSAGE_KEY_CFG_WORK = 58, MESSAGE_KEY_CFG_WARN_M = 59,
  MESSAGE_KEY_CFG_WARN_E = 60, MESSAGE_KEY_CFG_SCHEDULE = 61, MESSAGE_KEY_CFG_EXCLUDE = 62;

static struct { uint32_t key; int len; uint8_t data[512]; bool used; } g_persist[32];
static int find_slot(uint32_t k, bool make) {
  for (int i = 0; i < 32; i++) if (g_persist[i].used && g_persist[i].key == k) return i;
  if (!make) return -1;
  for (int i = 0; i < 32; i++) if (!g_persist[i].used) { g_persist[i].used = true; g_persist[i].key = k; return i; }
  return -1;
}
bool persist_exists(uint32_t k) { return find_slot(k, false) >= 0; }
int persist_read_data(uint32_t k, void *b, size_t n) {
  int i = find_slot(k, false); if (i < 0) return -1;
  int m = (int)n < g_persist[i].len ? (int)n : g_persist[i].len; memcpy(b, g_persist[i].data, m); return m;
}
int persist_write_data(uint32_t k, const void *b, size_t n) {
  assert(n <= 256);  // Pebble's per-key limit
  int i = find_slot(k, true); memcpy(g_persist[i].data, b, n); g_persist[i].len = (int)n; return (int)n;
}
int32_t persist_read_int(uint32_t k) { int32_t v = 0; persist_read_data(k, &v, 4); return v; }
int persist_write_int(uint32_t k, int32_t v) { return persist_write_data(k, &v, 4); }
int persist_delete(uint32_t k) { int i = find_slot(k, false); if (i >= 0) g_persist[i].used = false; return 0; }

static time_t g_wake_at; static int32_t g_wake_cookie; static int g_wake_count;
WakeupId wakeup_schedule(time_t ts, int32_t cookie, bool n) { g_wake_at = ts; g_wake_cookie = cookie; g_wake_count++; return 1; }
void wakeup_cancel_all(void) { g_wake_at = 0; g_wake_cookie = 0; g_wake_count = 0; }
void wakeup_service_subscribe(WakeupHandler h) {}
static AppLaunchReason g_reason; static int32_t g_launch_cookie;
bool wakeup_get_launch_event(WakeupId *id, int32_t *c) { *c = g_launch_cookie; return true; }
AppLaunchReason launch_reason(void) { return g_reason; }

static int g_short, g_double, g_long, g_requests; static bool g_popped;
void vibes_short_pulse(void) { g_short++; }
void vibes_double_pulse(void) { g_double++; }
void vibes_long_pulse(void) { g_long++; }
void window_stack_pop_all(const bool a) { g_popped = true; }

struct DictionaryIterator { int n; Tuple *t[40]; };
static DictionaryIterator g_out;
Tuple *dict_find(const DictionaryIterator *it, const uint32_t k) {
  for (int i = 0; i < it->n; i++) if (it->t[i]->key == k) return it->t[i];
  return NULL;
}
int dict_write_uint8(DictionaryIterator *it, const uint32_t k, const uint8_t v) { return 0; }
AppMessageResult app_message_outbox_begin(DictionaryIterator **it) { *it = &g_out; return APP_MSG_OK; }
AppMessageResult app_message_outbox_send(void) { g_requests++; return APP_MSG_OK; }
AppMessageResult app_message_open(uint32_t a, uint32_t b) { return APP_MSG_OK; }
void *app_message_register_inbox_received(AppMessageInboxReceived cb) { return NULL; }

GFont fonts_get_system_font(const char *k) { return NULL; }
void graphics_context_set_fill_color(GContext *c, GColor x) {}
void graphics_context_set_stroke_color(GContext *c, GColor x) {}
void graphics_context_set_text_color(GContext *c, GColor x) {}
void graphics_fill_rect(GContext *c, GRect r, uint16_t a, GCornerMask m) {}
void graphics_draw_round_rect(GContext *c, GRect r, uint16_t a) {}
void graphics_draw_text(GContext *c, const char *t, GFont f, GRect r, GTextOverflowMode o, GTextAlignment a, GTextAttributes *x) {}
Layer *layer_create(GRect r) { return (Layer *)1; }
void layer_destroy(Layer *l) {}
GRect layer_get_bounds(const Layer *l) { return GRect(0, 0, 200, 228); }
void layer_set_update_proc(Layer *l, LayerUpdateProc p) {}
void layer_add_child(Layer *a, Layer *b) {}
void layer_mark_dirty(Layer *l) {}
Window *window_create(void) { return (Window *)1; }
void window_destroy(Window *w) {}
Layer *window_get_root_layer(const Window *w) { return (Layer *)1; }
void window_set_window_handlers(Window *w, WindowHandlers h) { h.load(w); }
void window_stack_push(Window *w, bool a) {}
void window_set_click_config_provider(Window *w, ClickConfigProvider p) {}
void window_single_click_subscribe(ButtonId b, ClickHandler h) {}
void window_long_click_subscribe(ButtonId b, uint16_t d, ClickHandler h, ClickHandler u) {}
void tick_timer_service_subscribe(TimeUnits u, TickHandler h) {}
void tick_timer_service_unsubscribe(void) {}
bool clock_is_24h_style(void) { return true; }
void app_event_loop(void) {}

// ---------------------------------------------------------------- helpers
static Tuple *mk_int(uint32_t k, int32_t v) {
  Tuple *t = calloc(1, sizeof(Tuple) + 8); t->key = k; t->type = TUPLE_INT; t->length = 4; t->value->int32 = v; return t;
}
static Tuple *mk_str(uint32_t k, const char *s) {
  Tuple *t = calloc(1, sizeof(Tuple) + 16); t->key = k; t->type = TUPLE_CSTRING; t->length = (uint16_t)(strlen(s) + 1);
  strcpy(t->value->cstring, s); return t;
}
static Tuple *mk_bytes(uint32_t k, const uint8_t *b, int n) {
  Tuple *t = calloc(1, sizeof(Tuple) + n); t->key = k; t->type = TUPLE_BYTE_ARRAY; t->length = (uint16_t)n;
  memcpy(t->value->data, b, n); return t;
}

// Base: Mon 7 Dec 2026 00:00 UTC (TZ=UTC for the test).
#define MON 1796601600
#define AT(day, h, m) ((time_t)(MON + (day) * 86400 + (h) * 3600 + (m) * 60))

static void reset_session(void) {
  s_wake_mode = WAKE_NONE; s_wake_launched = s_user_touched = false; s_autoexit = 0;
  s_js_ready = false; s_dir_override = -1; s_train_count = 0; s_train_dir = -1; s_last_rx = 0; s_last_req = 0;
  memset(&s_trip, 0, sizeof s_trip); memset(&s_alert, 0, sizeof s_alert);
  memset(&s_cfg, 0, sizeof s_cfg);
  s_cfg.seed50[0] = s_cfg.seed50[1] = 15 * 60; s_cfg.seed95[0] = s_cfg.seed95[1] = 20 * 60;
  s_cfg.allow[1] = 3 * 60; s_cfg.cutoff_hour = 13; s_cfg.warn[0] = 5 * 60; s_cfg.warn[1] = 2 * 60;
  memset(&s_rings, 0, sizeof s_rings);
  g_popped = false; g_short = g_double = g_long = g_requests = 0;
}

static void launch(AppLaunchReason why, int32_t cookie) {
  reset_session();
  g_reason = why; g_launch_cookie = cookie;
  init();
}

static void send_config(void) {
  uint8_t sched[56];
  for (int wd = 0; wd < 7; wd++) for (int r = 0; r < 2; r++) {
    uint16_t a = WIN_OFF, b = WIN_OFF;
    if (wd >= 1 && wd <= 5) { a = r ? 17 * 60 : 7 * 60; b = r ? 19 * 60 : 9 * 60; }
    uint8_t *p = &sched[(wd * 4 + r * 2) * 2];
    p[0] = a & 255; p[1] = a >> 8; p[2] = b & 255; p[3] = b >> 8;
  }
  uint8_t ex[8] = {0};
  uint32_t wed = 20261209;
  for (int i = 0; i < 4; i++) { ex[i] = (wed >> (8 * i)) & 255; ex[4 + i] = (wed >> (8 * i)) & 255; }
  DictionaryIterator it = { .n = 4, .t = { mk_bytes(MESSAGE_KEY_CFG_SCHEDULE, sched, 56), mk_bytes(MESSAGE_KEY_CFG_EXCLUDE, ex, 8),
                                            mk_int(MESSAGE_KEY_CFG_WARN_M, 5), mk_int(MESSAGE_KEY_CFG_WARN_E, 2) } };
  inbox(&it, NULL);
}

static void js_ready(void) {
  DictionaryIterator it = { .n = 1, .t = { mk_int(MESSAGE_KEY_JS_READY, 1) } };
  inbox(&it, NULL);
}

static void send_trains(int dir, int n, const time_t *deps, const int *delays) {
  DictionaryIterator it = { .n = 0 };
  it.t[it.n++] = mk_int(MESSAGE_KEY_DIR, dir);
  it.t[it.n++] = mk_int(MESSAGE_KEY_TRAIN_COUNT, n);
  for (int i = 0; i < n; i++) {
    it.t[it.n++] = mk_int(MESSAGE_KEY_TRAIN_DEP + i, (int32_t)deps[i]);
    it.t[it.n++] = mk_str(MESSAGE_KEY_TRAIN_PLAT + i, "2");
    it.t[it.n++] = mk_int(MESSAGE_KEY_TRAIN_DELAY + i, delays ? delays[i] : 0);
  }
  inbox(&it, NULL);
}

int main(void) {
  setenv("TZ", "UTC", 1); tzset();

  // A v0.5 install: trips in the morning log only. The first v0.6 launch clears it.
  TripRing old; memset(&old, 0, sizeof old); ring_push(&old, 1100); ring_push(&old, 700);
  persist_write_data(PK_RING_BASE, &old, sizeof old);
  g_now = AT(-1, 19, 0);
  launch(APP_LAUNCH_USER, 0);
  assert(s_rings[0].count == 0 && !persist_exists(PK_RING_BASE) && persist_exists(PK_FIX_DIRBUG));
  assert(strcmp(s_flash, "Trip log reset (bug fix)") == 0);
  deinit();

  // Sunday evening: set up; on exit the next wakeup is Monday 07:00 morning CHECK.
  g_now = AT(-1, 20, 0);
  launch(APP_LAUNCH_USER, 0);
  send_config();
  deinit();
  assert(g_wake_at == AT(0, 7, 0) && g_wake_cookie == WAKE_COOKIE(DIR_MORNING, WAKE_CHECK));

  // Monday 07:00: CHECK wakeup. Phone answers, trains 07:33, 07:52 (p95 20m, warn 5m).
  g_now = AT(0, 7, 0);
  launch(APP_LAUNCH_WAKEUP, WAKE_COOKIE(DIR_MORNING, WAKE_CHECK));
  assert(s_dir_override == DIR_MORNING);
  js_ready();
  assert(g_requests == 1);
  time_t deps[3] = {AT(0, 7, 33), AT(0, 7, 52), AT(0, 8, 13)};
  send_trains(DIR_MORNING, 3, deps, NULL);
  assert(g_popped && g_long == 0);                      // silent: fetched and closed
  deinit();
  assert(g_wake_at == AT(0, 7, 8) && g_wake_cookie == WAKE_COOKIE(DIR_MORNING, WAKE_ALERT));  // 07:33-20-5

  // 07:08 ALERT: still on time -> long buzz, stays open, closes after 3 min.
  g_now = AT(0, 7, 8);
  launch(APP_LAUNCH_WAKEUP, WAKE_COOKIE(DIR_MORNING, WAKE_ALERT));
  js_ready();
  send_trains(DIR_MORNING, 3, deps, NULL);
  assert(g_long == 1 && !g_popped && s_autoexit == AT(0, 7, 11));
  g_now = AT(0, 7, 11); tick(NULL, SECOND_UNIT);
  assert(g_popped && g_double == 0);                    // no second buzz from the in-app check
  deinit();
  assert(g_wake_at == AT(0, 7, 27) && g_wake_cookie == WAKE_COOKIE(DIR_MORNING, WAKE_ALERT));  // next: 07:52

  // 07:27 ALERT, but the 07:52 is now 6 min late: no buzz, rescheduled for 07:33.
  g_now = AT(0, 7, 27);
  launch(APP_LAUNCH_WAKEUP, WAKE_COOKIE(DIR_MORNING, WAKE_ALERT));
  js_ready();
  time_t late[2] = {AT(0, 7, 58), AT(0, 8, 13)}; int dl[2] = {6, 0};
  send_trains(DIR_MORNING, 2, late, dl);
  assert(g_long == 0 && g_popped);
  deinit();
  assert(g_wake_at == AT(0, 7, 33) && g_wake_cookie == WAKE_COOKIE(DIR_MORNING, WAKE_ALERT));

  // 07:33 ALERT: buzz, and this time you start the trip -> no more morning alerts today.
  g_now = AT(0, 7, 33);
  launch(APP_LAUNCH_WAKEUP, WAKE_COOKIE(DIR_MORNING, WAKE_ALERT));
  js_ready();
  send_trains(DIR_MORNING, 2, late, dl);
  assert(g_long == 1);
  select_long(NULL, NULL);
  assert(s_trip.active && s_alert.done_ymd[DIR_MORNING] == 20261207 && s_autoexit == 0);
  deinit();
  assert(g_wake_at == AT(0, 17, 0) && g_wake_cookie == WAKE_COOKIE(DIR_EVENING, WAKE_CHECK));

  // Tuesday: you hold Down at 06:50 = not commuting today -> next is Thursday (Wed excluded).
  g_now = AT(1, 6, 50);
  launch(APP_LAUNCH_USER, 0);
  s_trip.active = 0;
  down_long(NULL, NULL);
  assert(s_alert.skip_ymd == 20261208);
  deinit();
  assert(g_wake_at == AT(3, 7, 0) && g_wake_cookie == WAKE_COOKIE(DIR_MORNING, WAKE_CHECK));

  // Thursday 07:00 CHECK with no phone: after 20 s it closes and re-checks in 5 min.
  g_now = AT(3, 7, 0);
  launch(APP_LAUNCH_WAKEUP, WAKE_COOKIE(DIR_MORNING, WAKE_CHECK));
  s_train_dir = -1; s_train_count = 0;                  // nothing fresh to go on
  g_now = AT(3, 7, 0) + 21; tick(NULL, SECOND_UNIT);
  assert(g_popped);
  deinit();
  assert(g_wake_at == AT(3, 7, 0) + 21 + 300 && g_wake_cookie == WAKE_COOKIE(DIR_MORNING, WAKE_CHECK));

  // Friday night: next is Monday 07:00, the weekend has no windows.
  g_now = AT(4, 20, 0);
  launch(APP_LAUNCH_USER, 0);
  deinit();
  assert(g_wake_at == AT(7, 7, 0));

  // A user opening the app themselves is never closed on them.
  g_now = AT(7, 7, 30);
  launch(APP_LAUNCH_USER, 0);
  js_ready();
  time_t d2[1] = {AT(7, 8, 0)};
  send_trains(DIR_MORNING, 1, d2, NULL);
  tick(NULL, SECOND_UNIT);
  assert(!g_popped);

  // ---- direction bug: an evening trip after a morning one is an evening trip
  g_now = AT(8, 7, 40);
  launch(APP_LAUNCH_USER, 0);
  select_long(NULL, NULL);                               // leave home
  assert(s_trip.dir == DIR_MORNING);
  g_now = AT(8, 7, 58);
  select_long(NULL, NULL);                               // at Northampton: logged
  assert(s_rings[DIR_MORNING].count == 1 && s_rings[DIR_EVENING].count == 0);
  deinit();
  g_now = AT(8, 17, 30);
  launch(APP_LAUNCH_USER, 0);
  assert(s_rings[DIR_MORNING].count == 1);               // cleanup ran once, not again
  select_long(NULL, NULL);                               // leave the office
  assert(s_trip.dir == DIR_EVENING && current_dir(g_now) == DIR_EVENING);
  js_ready();
  time_t ev[3] = {AT(8, 17, 52), AT(8, 17, 54), AT(8, 18, 20)};
  send_trains(DIR_EVENING, 3, ev, NULL);
  g_now = AT(8, 17, 50);
  select_long(NULL, NULL);                               // on the Euston concourse: logged
  assert(s_rings[DIR_EVENING].count == 1 && s_rings[DIR_MORNING].count == 1);

  // ---- at the station: imminent trains stay visible, with only the walk counted
  assert(current_view(g_now) == VIEW_STATION && current_dir(g_now) == DIR_EVENING);
  int idx[ROWS]; CatchState cs[ROWS]; int32_t sl[ROWS];
  int n = pick_rows(g_now, DIR_EVENING, VIEW_STATION, idx, cs, sl);
  assert(n == 3 && idx[0] == 0 && cs[0] == CATCH_LATE);  // 2 min away, 3 min walk: "Run!"
  assert(cs[1] == CATCH_SAFE && sl[1] == 60);            // 4 min away: "Departs in 4"
  // the old behaviour (idle view) would have hidden both 17:52 and 17:54
  n = pick_rows(g_now, DIR_EVENING, VIEW_IDLE, idx, cs, sl);
  assert(n == 1 && idx[0] == 2);
  // no leave-now buzz while at the station
  int before = g_double; maybe_buzz(g_now); assert(g_double == before);
  // it lapses after 30 minutes, and Hold Up turns it on and off by hand
  g_now = AT(8, 18, 21);
  assert(current_view(g_now) == VIEW_IDLE);
  up_long(NULL, NULL);
  assert(current_view(g_now) == VIEW_STATION);
  up_long(NULL, NULL);
  assert(current_view(g_now) == VIEW_IDLE);

  puts("wakeup simulation passed");
  return 0;
}
