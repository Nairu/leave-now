#include "logic.h"

void ring_push(TripRing *r, uint16_t secs) {
  if (r->head >= RING_N) r->head = 0;  // defend against corrupt persist data
  r->secs[r->head] = secs;
  r->head = (uint8_t)((r->head + 1) % RING_N);
  if (r->count < RING_N) r->count++;
}

bool trip_duration_ok(int32_t secs) {
  return secs >= MIN_TRIP_S && secs <= MAX_TRIP_S;
}

// Nearest-rank percentile on a sorted array: index ceil(p*n/100) - 1.
static uint16_t nearest_rank(const uint16_t *sorted, int n, int pct) {
  int idx = (n * pct + 99) / 100 - 1;
  if (idx < 0) idx = 0;
  if (idx >= n) idx = n - 1;
  return sorted[idx];
}

void trip_stats(const TripRing *r, uint16_t seed50, uint16_t seed95, TripStats *out) {
  int n = r->count > RING_N ? RING_N : r->count;
  out->n = (uint8_t)n;

  if (n < SEED_BELOW) {
    out->mode = STATS_SEED;
    out->p50 = seed50;
    out->p95 = seed95 > seed50 ? seed95 : seed50;
    return;
  }

  uint16_t s[RING_N];
  for (int i = 0; i < n; i++) s[i] = r->secs[i];
  for (int i = 1; i < n; i++) {  // insertion sort, n <= 30
    uint16_t v = s[i];
    int j = i - 1;
    while (j >= 0 && s[j] > v) { s[j + 1] = s[j]; j--; }
    s[j + 1] = v;
  }

  out->p50 = nearest_rank(s, n, 50);
  if (n < PCT_FROM) {
    // p95 of under 20 samples is just noise around the max; say so honestly.
    out->mode = STATS_MAX;
    out->p95 = s[n - 1];
  } else {
    out->mode = STATS_PCT;
    out->p95 = nearest_rank(s, n, 95);
  }
  if (out->p95 < out->p50) out->p95 = out->p50;
}

CatchState classify(int32_t now, int32_t dep, const TripStats *st,
                    int32_t allow, int32_t elapsed, int32_t *slack_out) {
  int32_t rem50 = st->p50, rem95 = st->p95;
  if (elapsed >= 0) {
    rem50 = rem50 > elapsed ? rem50 - elapsed : 0;
    rem95 = rem95 > elapsed ? rem95 - elapsed : 0;
  }
  int32_t slack95 = dep - now - rem95 - allow;
  int32_t slack50 = dep - now - rem50 - allow;
  if (slack95 >= 0) { *slack_out = slack95; return CATCH_SAFE; }
  *slack_out = slack50;
  return slack50 >= 0 ? CATCH_RUSH : CATCH_LATE;
}

// ---------------------------------------------------------------- schedule

void schedule_clear(Schedule *s) {
  for (int d = 0; d < 7; d++)
    for (int r = 0; r < 2; r++) s->win[d][r][0] = s->win[d][r][1] = WIN_OFF;
}

bool date_excluded(const Exclusions *ex, uint32_t ymd) {
  int n = ex->n > MAX_EXCL ? MAX_EXCL : ex->n;
  for (int i = 0; i < n; i++)
    if (ymd >= ex->lo[i] && ymd <= ex->hi[i]) return true;
  return false;
}

static bool day_usable(const Exclusions *ex, const AlertState *st, const DayInfo *day, int dir) {
  if (!(st->dir_mask & (1 << dir))) return false;
  if (st->skip_ymd == day->ymd || st->done_ymd[dir] == day->ymd) return false;
  return !date_excluded(ex, day->ymd);
}

static bool window_of(const Schedule *s, const DayInfo *day, int dir, int32_t *start, int32_t *end) {
  uint16_t a = s->win[day->wday % 7][dir][0], b = s->win[day->wday % 7][dir][1];
  if (a == WIN_OFF || b == WIN_OFF || b <= a || b > 24 * 60) return false;
  *start = day->midnight + a * 60;
  *end = day->midnight + b * 60;
  return true;
}

int active_window(const Schedule *s, const Exclusions *ex, const AlertState *st,
                  const DayInfo *today, int32_t now, int32_t *win_end) {
  for (int dir = 0; dir < 2; dir++) {
    int32_t a, b;
    if (!day_usable(ex, st, today, dir) || !window_of(s, today, dir, &a, &b)) continue;
    if (now >= a && now < b) { *win_end = b; return dir; }
  }
  return -1;
}

int next_window_start(const Schedule *s, const Exclusions *ex, const AlertState *st,
                      const DayInfo *days, int n, int32_t now, int32_t *when) {
  int best = -1;
  for (int i = 0; i < n; i++) {
    for (int dir = 0; dir < 2; dir++) {
      int32_t a, b;
      if (!day_usable(ex, st, &days[i], dir) || !window_of(s, &days[i], dir, &a, &b)) continue;
      if (a > now && (best < 0 || a < *when)) { *when = a; best = dir; }
    }
  }
  return best;
}

int32_t alert_time(int32_t dep, const TripStats *stats, int32_t allow, int32_t warn) {
  return dep - stats->p95 - allow - warn;
}
