// Leave Now: when to leave for your commuter train (any two GB National Rail stations).
//
// Hold Select    start trip ("leaving now") / log it ("at the station")
// Hold Down      cancel the trip in progress
// Up / Down      force direction when no trip: Up = morning (home > work), Down = evening
// Hold Down      (no trip) toggle "not commuting today": no alerts until tomorrow
// Hold Up        toggle "at the station": show every departure with its platform,
//                however soon (also switched on for 30 min when you log an arrival)
// Short Select   just shows a hint, so a stray press does nothing
// Back           exit; a trip in progress keeps timing while the app is closed
//
// Background alerts: on exit the app schedules a wakeup. At the start of an
// alert window the watch opens it briefly to fetch trains (CHECK), then again
// at the warning time for the first catchable train (ALERT), when it buzzes and
// stays open for 3 minutes. Starting a trip ends alerts for that direction today.
#include <pebble.h>
#include "logic.h"

#define MAX_TRAINS 6
#define ROWS 3
#define REFRESH_S 60
#define STALE_S 300

// Persist keys. Bump PK_VERSION_VAL if a struct layout changes.
#define PK_VERSION 1
#define PK_RING_BASE 10     // 10 = morning ring, 11 = evening ring
#define PK_ACTIVE 12
#define PK_CFG 13
#define PK_SCHED 14
#define PK_EXCL 15
#define PK_ALERT 16
#define PK_TRAINS 17
#define PK_FIX_DIRBUG 18    // set once the v0.5 trip-direction cleanup has run
#define PK_VERSION_VAL 1

#define WAKE_NONE 0
#define WAKE_CHECK 1        // window start / re-check: fetch, then close
#define WAKE_ALERT 2        // warning time: buzz if still due
#define WAKE_COOKIE(dir, kind) ((dir) * 10 + (kind))
#define WAKE_TIMEOUT_S 20   // give up waiting for the phone after this
#define ALERT_OPEN_S 180    // an alert stays on screen this long
#define TRAINS_MAX_AGE_S (3 * 3600)
#define AT_STATION_S (30 * 60)  // "at the station" view lasts this long after arriving

enum { VIEW_IDLE, VIEW_TRAVEL, VIEW_STATION };

#define FLAG_CONFIRMED 1    // platform is RTT's actual, not just planned
#define FLAG_BUS 2          // replacement bus

typedef struct {
  int32_t start;
  uint8_t dir;
  uint8_t active;
} ActiveTrip;

typedef struct {
  uint16_t seed50[2], seed95[2];  // seconds
  uint16_t allow[2];              // station-to-platform allowance, seconds
  uint8_t cutoff_hour;            // before this local hour = morning
  char home[4], work[4];          // CRS codes, for the header only
  uint16_t warn[2];               // buzz this long before the safe leave time; 0 = off
} Config;

typedef struct {
  int32_t dep;
  char plat[6];
  uint8_t flags;
  int8_t delay;
} Train;

static Window *s_win;
static Layer *s_canvas;

static TripRing s_rings[2];
static ActiveTrip s_trip;
static Config s_cfg = {
  .seed50 = {15 * 60, 15 * 60},
  .seed95 = {20 * 60, 20 * 60},
  .allow = {0, 3 * 60},
  .cutoff_hour = 13,
  .warn = {5 * 60, 2 * 60},
};

typedef struct {
  uint32_t skip_ymd;              // "not commuting today"
  uint32_t done_ymd[2];           // a trip was started this day, per direction
  int32_t buzzed;                 // scheduled time of the last train we buzzed for
  int32_t arrived_at;             // start of the "at the station" view; 0 = off
  uint8_t arrived_dir;
} AlertMemo;

typedef struct {
  int8_t dir;
  uint8_t count;
  int32_t fetched;
  Train t[MAX_TRAINS];
} SavedTrains;

static Schedule s_sched;
static Exclusions s_excl;
static AlertMemo s_alert;
static int s_wake_mode;
static bool s_wake_launched, s_user_touched;
static time_t s_wake_deadline, s_autoexit;

static Train s_trains[MAX_TRAINS];
static int s_train_count;
static int s_train_dir = -1;      // direction the current list belongs to
static int s_dir_override = -1;
static bool s_js_ready;
static time_t s_last_req, s_last_rx;
static char s_status[40];
static char s_flash[40];
static time_t s_flash_until;

// ---------------------------------------------------------------- persist

static void save_ring(int dir) {
  persist_write_data(PK_RING_BASE + dir, &s_rings[dir], sizeof(TripRing));
}

static void save_trip(void) {
  persist_write_data(PK_ACTIVE, &s_trip, sizeof(s_trip));
}

static void save_alert(void) {
  persist_write_data(PK_ALERT, &s_alert, sizeof(s_alert));
}

static void load_all(void) {
  schedule_clear(&s_sched);
  if (persist_exists(PK_VERSION) && persist_read_int(PK_VERSION) != PK_VERSION_VAL) {
    // Layout changed: start clean rather than misread old bytes.
    for (int k = PK_RING_BASE; k <= PK_TRAINS; k++) persist_delete(k);
  }
  persist_write_int(PK_VERSION, PK_VERSION_VAL);
  for (int d = 0; d < 2; d++) {
    if (persist_exists(PK_RING_BASE + d)) {
      persist_read_data(PK_RING_BASE + d, &s_rings[d], sizeof(TripRing));
      if (s_rings[d].count > RING_N) s_rings[d].count = RING_N;
    }
  }
  if (persist_exists(PK_ACTIVE)) persist_read_data(PK_ACTIVE, &s_trip, sizeof(s_trip));

  // Up to v0.5 every trip was filed as a morning trip (the direction was read
  // after the trip was marked active, so it returned the previous trip's).
  // The morning log mixes both directions and can't be untangled: start over.
  if (!persist_exists(PK_FIX_DIRBUG)) {
    bool had = s_rings[0].count || s_rings[1].count;
    memset(s_rings, 0, sizeof(s_rings));
    persist_delete(PK_RING_BASE);
    persist_delete(PK_RING_BASE + 1);
    persist_write_int(PK_FIX_DIRBUG, 1);
    if (had) {
      snprintf(s_flash, sizeof(s_flash), "Trip log reset (bug fix)");
      s_flash_until = time(NULL) + 15;
    }
  }
  if (persist_exists(PK_CFG)) persist_read_data(PK_CFG, &s_cfg, sizeof(s_cfg));
  if (persist_exists(PK_SCHED)) persist_read_data(PK_SCHED, &s_sched, sizeof(s_sched));
  if (persist_exists(PK_EXCL)) persist_read_data(PK_EXCL, &s_excl, sizeof(s_excl));
  if (s_excl.n > MAX_EXCL) s_excl.n = 0;
  if (persist_exists(PK_ALERT)) persist_read_data(PK_ALERT, &s_alert, sizeof(s_alert));

  // Last train list, so a wakeup with no phone still has something to go on.
  SavedTrains sv;
  if (persist_exists(PK_TRAINS) &&
      persist_read_data(PK_TRAINS, &sv, sizeof(sv)) == (int)sizeof(sv) &&
      sv.count <= MAX_TRAINS && (sv.dir == 0 || sv.dir == 1) &&
      time(NULL) - sv.fetched < TRAINS_MAX_AGE_S) {
    memcpy(s_trains, sv.t, sizeof(s_trains));
    s_train_count = sv.count;
    s_train_dir = sv.dir;
    s_last_rx = sv.fetched;
  }
}

static void save_trains(void) {
  SavedTrains sv;
  memset(&sv, 0, sizeof(sv));
  sv.dir = (int8_t)s_train_dir;
  sv.count = (uint8_t)s_train_count;
  sv.fetched = (int32_t)s_last_rx;
  memcpy(sv.t, s_trains, sizeof(sv.t));
  persist_write_data(PK_TRAINS, &sv, sizeof(sv));
}

// ---------------------------------------------------------------- helpers

static void flash_for(const char *msg, int secs) {
  snprintf(s_flash, sizeof(s_flash), "%s", msg);
  s_flash_until = time(NULL) + secs;
}

static void flash(const char *msg) { flash_for(msg, 4); }

// ---------------------------------------------------------------- calendar

static void day_info(time_t t, DayInfo *d) {
  struct tm *tm = localtime(&t);
  d->midnight = (int32_t)(t - (tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec));
  d->ymd = (uint32_t)((tm->tm_year + 1900) * 10000 + (tm->tm_mon + 1) * 100 + tm->tm_mday);
  d->wday = (uint8_t)tm->tm_wday;
}

static uint32_t today_ymd(void) {
  DayInfo d;
  day_info(time(NULL), &d);
  return d.ymd;
}

static void build_days(time_t now, DayInfo *days, int n) {
  DayInfo d0;
  day_info(now, &d0);
  for (int i = 0; i < n; i++) day_info((time_t)(d0.midnight + i * 86400 + 12 * 3600), &days[i]);
  days[0] = d0;
}

static void alert_state(AlertState *a) {
  a->skip_ymd = s_alert.skip_ymd;
  a->done_ymd[0] = s_alert.done_ymd[0];
  a->done_ymd[1] = s_alert.done_ymd[1];
  a->dir_mask = (uint8_t)((s_cfg.warn[0] ? 1 : 0) | (s_cfg.warn[1] ? 2 : 0));
}

static bool at_station(time_t now) {
  return !s_trip.active && s_alert.arrived_at && now - s_alert.arrived_at < AT_STATION_S &&
         now >= s_alert.arrived_at;
}

static int current_view(time_t now) {
  if (s_trip.active) return VIEW_TRAVEL;
  return at_station(now) ? VIEW_STATION : VIEW_IDLE;
}

// Time-of-day direction, ignoring any trip or station view.
static int dir_by_clock(time_t now) {
  if (s_dir_override >= 0) return s_dir_override;
  struct tm *t = localtime(&now);
  return t->tm_hour < s_cfg.cutoff_hour ? DIR_MORNING : DIR_EVENING;
}

static int current_dir(time_t now) {
  if (s_trip.active) return s_trip.dir;
  if (at_station(now)) return s_alert.arrived_dir;
  if (s_dir_override >= 0) return s_dir_override;
  struct tm *t = localtime(&now);
  return t->tm_hour < s_cfg.cutoff_hour ? DIR_MORNING : DIR_EVENING;
}

static void stats_for(int dir, TripStats *st) {
  trip_stats(&s_rings[dir], s_cfg.seed50[dir], s_cfg.seed95[dir], st);
}

static int32_t tuple_int(const Tuple *t) {
  if (!t) return 0;
  if (t->type == TUPLE_CSTRING) return atoi(t->value->cstring);
  bool sig = t->type == TUPLE_INT;
  switch (t->length) {
    case 1: return sig ? t->value->int8 : t->value->uint8;
    case 2: return sig ? t->value->int16 : t->value->uint16;
    default: return sig ? t->value->int32 : (int32_t)t->value->uint32;
  }
}

static void request_trains(void) {
  if (!s_js_ready) return;
  DictionaryIterator *it;
  if (app_message_outbox_begin(&it) != APP_MSG_OK) return;  // busy: next tick retries
  dict_write_uint8(it, MESSAGE_KEY_REQUEST, 1);
  dict_write_uint8(it, MESSAGE_KEY_DIR, (uint8_t)current_dir(time(NULL)));
  app_message_outbox_send();
  s_last_req = time(NULL);
}

static void set_direction(int dir) {
  if (s_trip.active) { flash("Trip running"); return; }
  if (s_alert.arrived_at) { s_alert.arrived_at = 0; save_alert(); }
  s_dir_override = dir;
  s_train_count = 0;
  s_train_dir = -1;
  request_trains();
  layer_mark_dirty(s_canvas);
}

// ---------------------------------------------------------------- drawing

static void fmt_hhmm(char *buf, size_t n, time_t t) {
  strftime(buf, n, clock_is_24h_style() ? "%H:%M" : "%I:%M", localtime(&t));
}

// Which trains to show, and how catchable each is, for the current view.
// Idle: only trains you can still make from your door. Travelling: everything
// ahead, so you can see the one you're running for. At the station: everything,
// judged only on the walk to the platform.
static int pick_rows(time_t now, int dir, int view, int *idx, CatchState *cs, int32_t *slack) {
  if (s_train_dir != dir) return 0;
  TripStats st;
  stats_for(dir, &st);
  int32_t elapsed = view == VIEW_TRAVEL ? (int32_t)(now - s_trip.start)
                  : view == VIEW_STATION ? 0x3FFFFFFF  /* door-to-station already done */
                  : -1;
  int n = 0;
  for (int i = 0; i < s_train_count && n < ROWS; i++) {
    if (s_trains[i].dep < now) continue;
    CatchState c = classify((int32_t)now, s_trains[i].dep, &st, s_cfg.allow[dir], elapsed, &slack[n]);
    if (c == CATCH_LATE && view == VIEW_IDLE) continue;
    idx[n] = i;
    cs[n] = c;
    n++;
  }
  return n;
}

static void draw_row(GContext *ctx, int y, int w, const Train *tr, CatchState cs,
                     int32_t slack, int view, time_t now) {
  char tbuf[8], pbuf[10], sbuf[28];
  GFont big = fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD);
  GFont mid = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);

  fmt_hhmm(tbuf, sizeof(tbuf), tr->dep);
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, tbuf, big, GRect(6, y - 4, 80, 32),
                     GTextOverflowModeFill, GTextAlignmentLeft, NULL);
  if (tr->delay > 0) {
    char dbuf[8];
    snprintf(dbuf, sizeof(dbuf), "+%d", tr->delay);
    graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(GColorDarkCandyAppleRed, GColorBlack));
    graphics_draw_text(ctx, dbuf, mid, GRect(80, y + 4, 40, 22),
                       GTextOverflowModeFill, GTextAlignmentLeft, NULL);
  }

  if (tr->flags & FLAG_BUS) snprintf(pbuf, sizeof(pbuf), "BUS");
  else if (tr->plat[0]) snprintf(pbuf, sizeof(pbuf), "P%s%s", tr->plat,
                                 (tr->flags & FLAG_CONFIRMED) ? "" : "?");
  else snprintf(pbuf, sizeof(pbuf), "P-");
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, pbuf, big, GRect(w - 86, y - 4, 80, 32),
                     GTextOverflowModeFill, GTextAlignmentRight, NULL);

  int mins = (int)(slack / 60);
  int to_go = (int)((tr->dep - now) / 60);
  GColor bg, fg;
  if (view == VIEW_STATION) {
    // Only the walk to the platform matters now.
    if (cs == CATCH_SAFE) {
      bg = PBL_IF_COLOR_ELSE(GColorIslamicGreen, GColorBlack);
      fg = GColorWhite;
      if (to_go == 0) snprintf(sbuf, sizeof(sbuf), "Departing now");
      else snprintf(sbuf, sizeof(sbuf), "Departs in %d min", to_go);
    } else {
      bg = PBL_IF_COLOR_ELSE(GColorChromeYellow, GColorWhite);
      fg = GColorBlack;
      snprintf(sbuf, sizeof(sbuf), to_go ? "Run!  %d min" : "Run!  departing", to_go);
    }
  } else switch (cs) {
    case CATCH_SAFE:
      bg = PBL_IF_COLOR_ELSE(GColorIslamicGreen, GColorBlack);
      fg = GColorWhite;
      if (view == VIEW_TRAVEL) snprintf(sbuf, sizeof(sbuf), "On track  +%d min", mins);
      else if (mins == 0) snprintf(sbuf, sizeof(sbuf), "LEAVE NOW");
      else snprintf(sbuf, sizeof(sbuf), "Leave in %d min", mins);
      break;
    case CATCH_RUSH:
      bg = PBL_IF_COLOR_ELSE(GColorChromeYellow, GColorWhite);
      fg = GColorBlack;
      snprintf(sbuf, sizeof(sbuf), view == VIEW_TRAVEL ? "At risk  50/50" : "RUSH  50/50");
      break;
    default:
      bg = PBL_IF_COLOR_ELSE(GColorDarkCandyAppleRed, GColorWhite);
      fg = PBL_IF_COLOR_ELSE(GColorWhite, GColorBlack);
      snprintf(sbuf, sizeof(sbuf), "Won't make it");
      break;
  }
  GRect pill = GRect(4, y + 28, w - 8, 22);
  graphics_context_set_fill_color(ctx, bg);
  graphics_fill_rect(ctx, pill, 4, GCornersAll);
  if (!PBL_IF_COLOR_ELSE(true, false) && cs != CATCH_SAFE) {
    graphics_context_set_stroke_color(ctx, GColorBlack);
    graphics_draw_round_rect(ctx, pill, 4);
  }
  graphics_context_set_text_color(ctx, fg);
  graphics_draw_text(ctx, sbuf, mid, GRect(pill.origin.x, pill.origin.y - 3, pill.size.w, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
}

static void canvas_update(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  int w = b.size.w, h = b.size.h;
  time_t now = time(NULL);
  int dir = current_dir(now);
  int view = current_view(now);
  TripStats st;
  stats_for(dir, &st);
  int32_t elapsed = s_trip.active ? (int32_t)(now - s_trip.start) : -1;
  char buf[48];

  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, b, 0, GCornerNone);

  // Header
  graphics_context_set_fill_color(ctx, view == VIEW_TRAVEL ? PBL_IF_COLOR_ELSE(GColorDukeBlue, GColorBlack)
                                    : view == VIEW_STATION ? PBL_IF_COLOR_ELSE(GColorIslamicGreen, GColorBlack)
                                    : GColorBlack);
  graphics_fill_rect(ctx, GRect(0, 0, w, 30), 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorWhite);
  if (view == VIEW_TRAVEL) {
    snprintf(buf, sizeof(buf), "EN ROUTE %d:%02d", (int)(elapsed / 60), (int)(elapsed % 60));
  } else if (view == VIEW_STATION) {
    const char *here = dir == DIR_MORNING ? s_cfg.home : s_cfg.work;
    snprintf(buf, sizeof(buf), "AT %s", here[0] ? here : "STATION");
  } else {
    if (!s_cfg.home[0] || !s_cfg.work[0]) snprintf(buf, sizeof(buf), "Set stations");
    else if (dir == DIR_MORNING) snprintf(buf, sizeof(buf), "%s > %s", s_cfg.home, s_cfg.work);
    else snprintf(buf, sizeof(buf), "%s > %s", s_cfg.work, s_cfg.home);
  }
  graphics_draw_text(ctx, buf, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                     GRect(6, -1, w - 60, 28), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentLeft, NULL);
  fmt_hhmm(buf, sizeof(buf), now);
  graphics_draw_text(ctx, buf, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(w - 56, 3, 50, 22), GTextOverflowModeFill, GTextAlignmentRight, NULL);

  // Trains
  const int row_h = 54;
  int idx[ROWS];
  CatchState cs[ROWS];
  int32_t slack[ROWS];
  int shown = pick_rows(now, dir, view, idx, cs, slack);
  for (int r = 0; r < shown; r++) draw_row(ctx, 34 + r * row_h, w, &s_trains[idx[r]], cs[r], slack[r], view, now);
  if (!shown) {
    const char *msg = !s_js_ready ? "Waiting for phone..."
                      : s_status[0] ? s_status
                      : s_train_dir != dir ? "Loading trains..."
                      : view == VIEW_STATION ? "No more departures" : "No catchable trains";
    graphics_context_set_text_color(ctx, GColorBlack);
    graphics_draw_text(ctx, msg, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(6, 80, w - 12, 50), GTextOverflowModeWordWrap,
                       GTextAlignmentCenter, NULL);
    graphics_draw_text(ctx, "Data: Realtime Trains", fonts_get_system_font(FONT_KEY_GOTHIC_14),
                       GRect(6, 150, w - 12, 18), GTextOverflowModeFill,
                       GTextAlignmentCenter, NULL);
  }

  // Footer: your stats, then status / flash
  GFont small = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  const char *mode = st.mode == STATS_SEED ? "seeded" : (st.mode == STATS_MAX ? "p95=max" : "p95");
  snprintf(buf, sizeof(buf), "p50 %d:%02d  %s %d:%02d  n=%d",
           st.p50 / 60, st.p50 % 60, mode, st.p95 / 60, st.p95 % 60, st.n);
  graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(GColorDarkGray, GColorBlack));
  graphics_draw_text(ctx, buf, small, GRect(4, h - 34, w - 8, 16), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentLeft, NULL);

  const char *line2;
  if (s_flash_until > now) line2 = s_flash;
  else if (s_status[0]) line2 = s_status;
  else if (s_last_rx && now - s_last_rx > STALE_S) line2 = "Train data stale";
  else if (s_trip.active) line2 = "Hold Sel=arrived  Hold Dn=cancel";
  else if (view == VIEW_STATION) line2 = "At station view  Hold Up=exit";
  else if (s_alert.skip_ymd == today_ymd()) line2 = "Alerts off today (hold Down)";
  else line2 = "Hold Select: leaving now";
  graphics_draw_text(ctx, line2, small, GRect(4, h - 18, w - 8, 16), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentLeft, NULL);
}

// ---------------------------------------------------------------- input

// Every trip action is a hold, so a stray press can't start, log or cancel one.
// Short presses of Select and Down only show a hint.

// Any press means someone is looking: stop a wakeup-launched app closing itself.
static void touched(void) {
  s_user_touched = true;
  s_autoexit = 0;
}

static void select_long(ClickRecognizerRef r, void *ctx) {
  touched();
  time_t now = time(NULL);
  if (!s_trip.active) {
    // Work out the direction first: once the trip is active, current_dir()
    // returns the trip's own (stale) direction.
    s_trip.dir = (uint8_t)dir_by_clock(now);
    s_trip.start = (int32_t)now;
    s_trip.active = 1;
    s_alert.arrived_at = 0;
    save_trip();
    s_alert.done_ymd[s_trip.dir] = today_ymd();  // you're going: no more alerts this way today
    save_alert();
    vibes_short_pulse();
    flash("Trip started");
  } else {
    int32_t dur = (int32_t)now - s_trip.start;
    char msg[40];
    if (trip_duration_ok(dur)) {
      ring_push(&s_rings[s_trip.dir], (uint16_t)dur);
      save_ring(s_trip.dir);
      snprintf(msg, sizeof(msg), "Logged %d:%02d", (int)(dur / 60), (int)(dur % 60));
      vibes_double_pulse();
      s_alert.arrived_at = (int32_t)now;  // you're at the station: show what's leaving
      s_alert.arrived_dir = s_trip.dir;
      save_alert();
    } else {
      snprintf(msg, sizeof(msg), "Discarded (%d min)", (int)(dur / 60));
    }
    flash(msg);
    s_trip.active = 0;
    save_trip();
  }
  layer_mark_dirty(s_canvas);
}

static void select_click(ClickRecognizerRef r, void *ctx) {
  touched();
  flash(s_trip.active ? "Hold Select to log arrival" : "Hold Select to start trip");
  layer_mark_dirty(s_canvas);
}

static void down_long(ClickRecognizerRef r, void *ctx) {
  touched();
  uint32_t today = today_ymd();
  if (s_trip.active) {
    if (s_alert.done_ymd[s_trip.dir] == today) s_alert.done_ymd[s_trip.dir] = 0;  // not going after all
    save_alert();
    s_trip.active = 0;
    save_trip();
    vibes_short_pulse();
    flash("Trip cancelled");
  } else {
    s_alert.skip_ymd = (s_alert.skip_ymd == today) ? 0 : today;
    save_alert();
    vibes_short_pulse();
    flash(s_alert.skip_ymd ? "No alerts today" : "Alerts back on today");
  }
  layer_mark_dirty(s_canvas);
}

static void up_click(ClickRecognizerRef r, void *ctx) {
  touched();
  set_direction(DIR_MORNING);
}

static void up_long(ClickRecognizerRef r, void *ctx) {
  touched();
  if (s_trip.active) { flash("Trip running"); return; }
  time_t now = time(NULL);
  if (at_station(now)) {
    s_alert.arrived_at = 0;
    flash("Left station view");
  } else {
    s_alert.arrived_dir = (uint8_t)current_dir(now);
    s_alert.arrived_at = (int32_t)now;
    flash("At the station");
  }
  save_alert();
  vibes_short_pulse();
  request_trains();
  layer_mark_dirty(s_canvas);
}

static void down_click(ClickRecognizerRef r, void *ctx) {
  touched();
  if (s_trip.active) {
    flash("Hold Down to cancel trip");
    layer_mark_dirty(s_canvas);
  } else {
    set_direction(DIR_EVENING);
  }
}

static void click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
  window_long_click_subscribe(BUTTON_ID_SELECT, 700, select_long, NULL);
  window_single_click_subscribe(BUTTON_ID_UP, up_click);
  window_long_click_subscribe(BUTTON_ID_UP, 700, up_long, NULL);
  window_single_click_subscribe(BUTTON_ID_DOWN, down_click);
  window_long_click_subscribe(BUTTON_ID_DOWN, 700, down_long, NULL);
}

// ---------------------------------------------------------------- tick / buzz

static void maybe_buzz(time_t now) {
  if (s_trip.active || s_wake_mode != WAKE_NONE || at_station(now)) return;
  int dir = current_dir(now);
  if (s_train_dir != dir) return;
  TripStats st;
  stats_for(dir, &st);
  for (int i = 0; i < s_train_count; i++) {
    if (s_trains[i].dep < now) continue;
    int32_t slack;
    CatchState cs = classify((int32_t)now, s_trains[i].dep, &st, s_cfg.allow[dir], -1, &slack);
    if (cs != CATCH_SAFE) continue;  // first train you can still safely make
    // Key on the scheduled time, so a train whose expected time slips doesn't buzz twice.
    int32_t sched = s_trains[i].dep - s_trains[i].delay * 60;
    if (s_cfg.warn[dir] && slack <= s_cfg.warn[dir] && s_alert.buzzed != sched) {
      s_alert.buzzed = sched;
      save_alert();
      vibes_double_pulse();
    }
    return;
  }
}

// ---------------------------------------------------------------- wakeups

static void schedule_at(time_t when, int32_t cookie) {
  // Another app's wakeup within a minute makes this fail: nudge and retry.
  for (int i = 0; i < 4; i++) {
    if (wakeup_schedule(when + i * 60, cookie, false) >= 0) return;
  }
}

// Called on every exit: leave exactly one wakeup behind for the next thing to do.
static void schedule_next(void) {
  wakeup_cancel_all();
  time_t now = time(NULL);
  DayInfo days[8];
  build_days(now, days, 8);
  AlertState as;
  alert_state(&as);

  int32_t win_end;
  int dir = active_window(&s_sched, &s_excl, &as, &days[0], (int32_t)now, &win_end);
  if (dir >= 0) {
    bool fresh = s_train_dir == dir && s_last_rx && now - s_last_rx < 15 * 60;
    if (!fresh) {
      if (now + 5 * 60 < win_end) { schedule_at(now + 5 * 60, WAKE_COOKIE(dir, WAKE_CHECK)); return; }
    } else {
      TripStats st;
      stats_for(dir, &st);
      for (int i = 0; i < s_train_count; i++) {
        const Train *tr = &s_trains[i];
        if (tr->dep <= now) continue;
        if (tr->dep - tr->delay * 60 == s_alert.buzzed) continue;  // already told you
        int32_t at = alert_time(tr->dep, &st, s_cfg.allow[dir], s_cfg.warn[dir]);
        if (at + s_cfg.warn[dir] < now) continue;                   // can't safely make it
        if (at < now + 60) at = (int32_t)now + 60;
        if (at < win_end) { schedule_at(at, WAKE_COOKIE(dir, WAKE_ALERT)); return; }
        break;
      }
    }
  }

  int32_t when;
  int next = next_window_start(&s_sched, &s_excl, &as, days, 8, (int32_t)now, &when);
  if (next >= 0) schedule_at(when, WAKE_COOKIE(next, WAKE_CHECK));
}

static void quit_if_unattended(void) {
  if (s_wake_launched && !s_user_touched) window_stack_pop_all(false);
}

static void start_wake(int32_t cookie) {
  int dir = (int)(cookie / 10), kind = (int)(cookie % 10);
  if (dir < 0 || dir > 1 || (kind != WAKE_CHECK && kind != WAKE_ALERT)) return;
  s_wake_mode = kind;
  s_dir_override = dir;
  s_wake_deadline = time(NULL) + WAKE_TIMEOUT_S;
  request_trains();
}

// Wakeup fired while the app was already open.
static void wakeup_handler(WakeupId id, int32_t cookie) {
  start_wake(cookie);
}

// Fresh trains arrived (or the phone never answered): act on the wakeup.
static void evaluate_wake(bool offline) {
  int mode = s_wake_mode;
  s_wake_mode = WAKE_NONE;
  time_t now = time(NULL);
  int dir = s_dir_override;
  if (mode == WAKE_ALERT && s_train_dir == dir) {
    TripStats st;
    stats_for(dir, &st);
    for (int i = 0; i < s_train_count; i++) {
      const Train *tr = &s_trains[i];
      if (tr->dep < now) continue;
      int32_t slack;
      if (classify((int32_t)now, tr->dep, &st, s_cfg.allow[dir], -1, &slack) != CATCH_SAFE) continue;
      int32_t sched = tr->dep - tr->delay * 60;
      if (sched != s_alert.buzzed && slack <= s_cfg.warn[dir] + 90) {
        s_alert.buzzed = sched;
        save_alert();
        vibes_long_pulse();
        flash_for(offline ? "Leave soon (phone offline)" : "Time to leave!", 60);
        if (s_wake_launched && !s_user_touched) s_autoexit = now + ALERT_OPEN_S;
        layer_mark_dirty(s_canvas);
        return;
      }
      break;  // not due yet (delayed) or already told: reschedule on exit
    }
  }
  quit_if_unattended();
}

static void tick(struct tm *t, TimeUnits changed) {
  time_t now = time(NULL);
  if (now - s_last_req >= REFRESH_S) request_trains();
  if (s_wake_mode != WAKE_NONE && now >= s_wake_deadline) evaluate_wake(true);
  if (s_autoexit && now >= s_autoexit) quit_if_unattended();
  maybe_buzz(now);
  layer_mark_dirty(s_canvas);
}

// ---------------------------------------------------------------- messages

static void apply_config(DictionaryIterator *it) {
  const uint32_t k50[2] = {MESSAGE_KEY_CFG_SEED50_M, MESSAGE_KEY_CFG_SEED50_E};
  const uint32_t k95[2] = {MESSAGE_KEY_CFG_SEED95_M, MESSAGE_KEY_CFG_SEED95_E};
  const uint32_t kal[2] = {MESSAGE_KEY_CFG_ALLOW_M, MESSAGE_KEY_CFG_ALLOW_E};
  const uint32_t kwn[2] = {MESSAGE_KEY_CFG_WARN_M, MESSAGE_KEY_CFG_WARN_E};
  bool any = false;
  Tuple *t;
  for (int d = 0; d < 2; d++) {
    if ((t = dict_find(it, k50[d]))) { s_cfg.seed50[d] = (uint16_t)(tuple_int(t) * 60); any = true; }
    if ((t = dict_find(it, k95[d]))) { s_cfg.seed95[d] = (uint16_t)(tuple_int(t) * 60); any = true; }
    if ((t = dict_find(it, kal[d]))) { s_cfg.allow[d] = (uint16_t)(tuple_int(t) * 60); any = true; }
    if ((t = dict_find(it, kwn[d]))) { s_cfg.warn[d] = (uint16_t)(tuple_int(t) * 60); any = true; }
  }
  if ((t = dict_find(it, MESSAGE_KEY_CFG_CUTOFF))) { s_cfg.cutoff_hour = (uint8_t)tuple_int(t); any = true; }
  if ((t = dict_find(it, MESSAGE_KEY_CFG_HOME)) && t->type == TUPLE_CSTRING) {
    snprintf(s_cfg.home, sizeof(s_cfg.home), "%s", t->value->cstring); any = true;
  }
  if ((t = dict_find(it, MESSAGE_KEY_CFG_WORK)) && t->type == TUPLE_CSTRING) {
    snprintf(s_cfg.work, sizeof(s_cfg.work), "%s", t->value->cstring); any = true;
  }
  if (any) persist_write_data(PK_CFG, &s_cfg, sizeof(s_cfg));

  // 7 days x 2 directions x (start, end), little-endian uint16 minutes; 0xFFFF = off
  if ((t = dict_find(it, MESSAGE_KEY_CFG_SCHEDULE)) && t->type == TUPLE_BYTE_ARRAY &&
      t->length == 7 * 2 * 2 * 2) {
    const uint8_t *b = t->value->data;
    for (int d = 0; d < 7; d++)
      for (int r = 0; r < 2; r++)
        for (int k = 0; k < 2; k++, b += 2) s_sched.win[d][r][k] = (uint16_t)(b[0] | (b[1] << 8));
    persist_write_data(PK_SCHED, &s_sched, sizeof(s_sched));
  }
  // up to 16 (from, to) pairs of little-endian uint32 YYYYMMDD
  if ((t = dict_find(it, MESSAGE_KEY_CFG_EXCLUDE)) && t->type == TUPLE_BYTE_ARRAY) {
    const uint8_t *b = t->value->data;
    int n = t->length / 8;
    if (n > MAX_EXCL) n = MAX_EXCL;
    s_excl.n = (uint8_t)n;
    for (int i = 0; i < n; i++, b += 8) {
      s_excl.lo[i] = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
      s_excl.hi[i] = (uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
    }
    persist_write_data(PK_EXCL, &s_excl, sizeof(s_excl));
  }
}

static void inbox(DictionaryIterator *it, void *ctx) {
  Tuple *t;
  apply_config(it);

  if ((t = dict_find(it, MESSAGE_KEY_STATUS))) {
    snprintf(s_status, sizeof(s_status), "%s", t->value->cstring);
  }

  if ((t = dict_find(it, MESSAGE_KEY_TRAIN_COUNT))) {
    int dir = (int)tuple_int(dict_find(it, MESSAGE_KEY_DIR));
    if (dir == current_dir(time(NULL))) {  // drop answers for a direction we've left
      int n = (int)tuple_int(t);
      if (n > MAX_TRAINS) n = MAX_TRAINS;
      for (int i = 0; i < n; i++) {
        Train *tr = &s_trains[i];
        tr->dep = tuple_int(dict_find(it, MESSAGE_KEY_TRAIN_DEP + i));
        Tuple *p = dict_find(it, MESSAGE_KEY_TRAIN_PLAT + i);
        snprintf(tr->plat, sizeof(tr->plat), "%s", (p && p->type == TUPLE_CSTRING) ? p->value->cstring : "");
        tr->flags = (uint8_t)tuple_int(dict_find(it, MESSAGE_KEY_TRAIN_FLAGS + i));
        tr->delay = (int8_t)tuple_int(dict_find(it, MESSAGE_KEY_TRAIN_DELAY + i));
      }
      s_train_count = n;
      s_train_dir = dir;
      s_last_rx = time(NULL);
      save_trains();
      if (!dict_find(it, MESSAGE_KEY_STATUS)) s_status[0] = '\0';
      if (s_wake_mode != WAKE_NONE) evaluate_wake(false);
    }
  }

  if (dict_find(it, MESSAGE_KEY_JS_READY)) {
    s_js_ready = true;
    request_trains();
  }
  layer_mark_dirty(s_canvas);
}

// ---------------------------------------------------------------- lifecycle

static void win_load(Window *w) {
  Layer *root = window_get_root_layer(w);
  s_canvas = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_canvas, canvas_update);
  layer_add_child(root, s_canvas);
}

static void win_unload(Window *w) {
  layer_destroy(s_canvas);
}

static void init(void) {
  load_all();
  if (s_trip.active && time(NULL) - s_trip.start > MAX_TRIP_S) {
    s_trip.active = 0;  // forgot the second tap last time
    save_trip();
    flash("Old trip discarded");
  }

  s_win = window_create();
  window_set_click_config_provider(s_win, click_config);
  window_set_window_handlers(s_win, (WindowHandlers){ .load = win_load, .unload = win_unload });
  window_stack_push(s_win, true);

  wakeup_service_subscribe(wakeup_handler);
  if (launch_reason() == APP_LAUNCH_WAKEUP) {
    WakeupId id;
    int32_t cookie;
    if (wakeup_get_launch_event(&id, &cookie)) {
      s_wake_launched = true;
      start_wake(cookie);
    }
  }

  app_message_register_inbox_received(inbox);
  app_message_open(512, 64);
  tick_timer_service_subscribe(SECOND_UNIT, tick);
}

static void deinit(void) {
  schedule_next();
  tick_timer_service_unsubscribe();
  window_destroy(s_win);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
  return 0;
}
