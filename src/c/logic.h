#pragma once
// Pure logic: no pebble.h, so it can be unit-tested on a desktop compiler.
#include <stdint.h>
#include <stdbool.h>

#define RING_N 30            // keep the last 30 trips per direction
#define MIN_TRIP_S 60        // shorter than this = mis-tap, discard
#define MAX_TRIP_S (90 * 60) // longer than this = forgot the second tap, discard
#define SEED_BELOW 5         // fewer trips than this: use your seeded guesses
#define PCT_FROM 20          // from this many trips: real p95 (below: slowest trip)

enum { DIR_MORNING = 0, DIR_EVENING = 1 };

typedef struct {
  uint8_t count;             // valid samples, <= RING_N
  uint8_t head;              // next write index
  uint16_t secs[RING_N];     // door-to-station durations, seconds
} TripRing;

typedef enum { STATS_SEED, STATS_MAX, STATS_PCT } StatsMode;

typedef struct {
  uint16_t p50, p95;         // seconds
  uint8_t n;
  StatsMode mode;
} TripStats;

typedef enum { CATCH_SAFE, CATCH_RUSH, CATCH_LATE } CatchState;

void ring_push(TripRing *r, uint16_t secs);
void trip_stats(const TripRing *r, uint16_t seed50, uint16_t seed95, TripStats *out);
bool trip_duration_ok(int32_t secs);

// elapsed < 0 means "not travelling yet". *slack_out gets seconds to spare at
// the bound that decided the state (p95 for SAFE, p50 otherwise).
CatchState classify(int32_t now, int32_t dep, const TripStats *st,
                    int32_t allow, int32_t elapsed, int32_t *slack_out);

// ---------------------------------------------------------------- schedule
// Alert windows: per weekday (Sun = 0, as in struct tm) and direction, minutes
// since local midnight. WIN_OFF = no window that day.
#define WIN_OFF 0xFFFF
#define MAX_EXCL 16

typedef struct {
  uint16_t win[7][2][2];       // [wday][dir][0 = start, 1 = end]
} Schedule;

typedef struct {
  uint8_t n;
  uint32_t lo[MAX_EXCL], hi[MAX_EXCL];  // inclusive YYYYMMDD ranges
} Exclusions;

typedef struct {
  int32_t midnight;            // epoch seconds of local midnight
  uint32_t ymd;                // YYYYMMDD
  uint8_t wday;                // 0 = Sunday
} DayInfo;

typedef struct {
  uint32_t skip_ymd;           // "not commuting today" date, both directions
  uint32_t done_ymd[2];        // date a trip was started, per direction
  uint8_t dir_mask;            // bit per direction: alerts enabled at all
} AlertState;

void schedule_clear(Schedule *s);
bool date_excluded(const Exclusions *ex, uint32_t ymd);

// Direction whose window contains `now` on `today` (and isn't excluded, skipped
// or done), or -1. Sets *win_end. Morning wins if both overlap.
int active_window(const Schedule *s, const Exclusions *ex, const AlertState *st,
                  const DayInfo *today, int32_t now, int32_t *win_end);

// Earliest window start strictly after `now` across days[0..n-1]; -1 if none.
int next_window_start(const Schedule *s, const Exclusions *ex, const AlertState *st,
                      const DayInfo *days, int n, int32_t now, int32_t *when);

// When to buzz so that you have `warn` seconds left before the safe leave time.
int32_t alert_time(int32_t dep, const TripStats *stats, int32_t allow, int32_t warn);
