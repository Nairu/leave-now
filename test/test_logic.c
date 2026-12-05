#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "logic.h"

static TripRing ring_of(const uint16_t *v, int n) {
  TripRing r; memset(&r, 0, sizeof r);
  for (int i = 0; i < n; i++) ring_push(&r, v[i]);
  return r;
}

int main(void) {
  TripStats st;
  // < 5 trips: seeds
  uint16_t few[] = {600, 700};
  TripRing r = ring_of(few, 2);
  trip_stats(&r, 900, 1200, &st);
  assert(st.mode == STATS_SEED && st.p50 == 900 && st.p95 == 1200 && st.n == 2);
  // seed95 < seed50 gets clamped up
  trip_stats(&r, 900, 600, &st);
  assert(st.p95 == 900);

  // 5..19 trips: median + max
  uint16_t ten[] = {1000, 900, 1100, 950, 1050, 980, 1020, 1500, 990, 1010};
  r = ring_of(ten, 10);
  trip_stats(&r, 0, 0, &st);
  assert(st.mode == STATS_MAX && st.p95 == 1500);
  assert(st.p50 == 1000);  // sorted: 900 950 980 990 1000 ... nearest-rank idx 4

  // >= 20: real nearest-rank p95; ring keeps only last 30
  TripRing big; memset(&big, 0, sizeof big);
  for (int i = 1; i <= 40; i++) ring_push(&big, (uint16_t)(i * 10));  // keeps 110..400
  assert(big.count == 30);
  trip_stats(&big, 0, 0, &st);
  assert(st.mode == STATS_PCT && st.n == 30);
  assert(st.p50 == 250);   // idx ceil(15)-1 = 14 -> 110+140
  assert(st.p95 == 390);   // idx ceil(28.5)-1 = 28 -> 110+280

  // durations
  assert(!trip_duration_ok(30) && trip_duration_ok(60) && trip_duration_ok(5400) && !trip_duration_ok(5401));

  // classify, idle: p50 15m, p95 20m, allowance 3m, train in 30m
  TripStats s2 = {900, 1200, 10, STATS_MAX};
  int32_t slack;
  assert(classify(0, 1800, &s2, 180, -1, &slack) == CATCH_SAFE && slack == 420);   // leave in 7
  assert(classify(0, 1200, &s2, 180, -1, &slack) == CATCH_RUSH && slack == 120);   // only p50 works
  assert(classify(0, 1000, &s2, 180, -1, &slack) == CATCH_LATE);
  // travelling 10 min: remaining p50 5m, p95 10m; train in 14m
  assert(classify(0, 840, &s2, 180, 600, &slack) == CATCH_SAFE && slack == 60);
  // travelling longer than p95: remaining clamps to 0
  assert(classify(0, 200, &s2, 180, 1500, &slack) == CATCH_SAFE && slack == 20);
  // corrupt head index is survivable
  TripRing bad; memset(&bad, 0, sizeof bad); bad.head = 200; ring_push(&bad, 5);
  assert(bad.secs[0] == 5 && bad.head == 1);
  // ---- schedule
  Schedule sc; schedule_clear(&sc);
  for (int wd = 1; wd <= 5; wd++) {           // Mon-Fri
    sc.win[wd][DIR_MORNING][0] = 7 * 60; sc.win[wd][DIR_MORNING][1] = 9 * 60;
    sc.win[wd][DIR_EVENING][0] = 17 * 60; sc.win[wd][DIR_EVENING][1] = 19 * 60;
  }
  Exclusions ex; memset(&ex, 0, sizeof ex);
  ex.n = 1; ex.lo[0] = 20261209; ex.hi[0] = 20261209;   // Wed 9 Dec off
  AlertState as; memset(&as, 0, sizeof as); as.dir_mask = 3;
  // Mon 7 Dec 2026 .. Mon 14 Dec, midnight at fake epoch base 0
  DayInfo days[8];
  uint32_t ymds[8] = {20261207,20261208,20261209,20261210,20261211,20261212,20261213,20261214};
  for (int i = 0; i < 8; i++) { days[i].midnight = i * 86400; days[i].ymd = ymds[i]; days[i].wday = (uint8_t)((1 + i) % 7); }
  int32_t when = 0, end = 0;
  // Mon 06:00 -> next is Mon 07:00 morning
  assert(next_window_start(&sc, &ex, &as, days, 8, 6 * 3600, &when) == DIR_MORNING && when == 7 * 3600);
  // Mon 08:00 is inside the morning window
  assert(active_window(&sc, &ex, &as, &days[0], 8 * 3600, &end) == DIR_MORNING && end == 9 * 3600);
  // Mon 10:00 -> next is Mon 17:00 evening
  assert(next_window_start(&sc, &ex, &as, days, 8, 10 * 3600, &when) == DIR_EVENING && when == 17 * 3600);
  // morning trip done Monday: no morning window, evening still on
  as.done_ymd[DIR_MORNING] = 20261207;
  assert(active_window(&sc, &ex, &as, &days[0], 8 * 3600, &end) == -1);
  assert(next_window_start(&sc, &ex, &as, days, 8, 6 * 3600, &when) == DIR_EVENING && when == 17 * 3600);
  as.done_ymd[DIR_MORNING] = 0;
  // Tue 20:00 -> Wed excluded -> Thu 07:00
  assert(next_window_start(&sc, &ex, &as, days, 8, 86400 + 20 * 3600, &when) == DIR_MORNING && when == 3 * 86400 + 7 * 3600);
  // Fri 20:00 -> weekend off -> Mon 14th 07:00
  assert(next_window_start(&sc, &ex, &as, days, 8, 4 * 86400 + 20 * 3600, &when) == DIR_MORNING && when == 7 * 86400 + 7 * 3600);
  // skip today (Mon) kills both Monday windows
  as.skip_ymd = 20261207;
  assert(next_window_start(&sc, &ex, &as, days, 8, 6 * 3600, &when) == DIR_MORNING && when == 86400 + 7 * 3600);
  as.skip_ymd = 0;
  // evening alerts disabled (warn = 0) -> mask
  as.dir_mask = 1;
  assert(next_window_start(&sc, &ex, &as, days, 8, 10 * 3600, &when) == DIR_MORNING && when == 86400 + 7 * 3600);
  // nothing configured
  Schedule none; schedule_clear(&none);
  assert(next_window_start(&none, &ex, &as, days, 8, 0, &when) == -1);
  // alert time: dep 08:13, p95 20m, allowance 0, warn 5m -> 07:48
  TripStats s3 = {900, 1200, 10, STATS_MAX};
  assert(alert_time(8 * 3600 + 13 * 60, &s3, 0, 300) == 7 * 3600 + 48 * 60);
  puts("logic tests passed");
  return 0;
}
