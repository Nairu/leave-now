// Realtime Trains next-generation API (data.rtt.io). Pure functions only, so
// they can be tested under plain node; index.js does the I/O.
//
// RTT's terms: a token must not ship inside a distributed app. Each user enters
// their own token in the app's settings; none is bundled.

var BASE = 'https://data.rtt.io';

var MAX_TRAINS = 6;
var FLAG_CONFIRMED = 1;
var FLAG_BUS = 2;

// Station codes are the 3-letter CRS codes (NMP, EUS, ...).
function validCrs(code) {
  return /^[A-Z]{3}$/.test(code || '');
}

// dir 0 = morning: home station -> work station. dir 1 = evening: the reverse.
function locationUrl(dir, windowMins, home, work) {
  var r = dir === 1 ? { from: work, to: home } : { from: home, to: work };
  var url = BASE + '/gb-nr/location?code=' + r.from + '&filterTo=' + r.to + '&timeTolerance=true';
  if (windowMins) url += '&timeWindow=' + windowMins;
  return url;
}

// Calls you can't board from: set-down only, not advertised, passing.
var NO_BOARDING = { OPERATIONAL_ONLY: 1, ADVERTISED_SET_DOWN: 1 };
var GONE = { CANCELLED: 1, DIVERTED: 1, TERMINATES: 1, PASS: 1 };

function parseServices(json, nowMs) {
  var services = (json && json.services) || [];
  var out = [];
  for (var i = 0; i < services.length; i++) {
    var s = services[i] || {};
    var td = s.temporalData || {};
    var dep = td.departure;
    if (!dep || dep.isCancelled) continue;
    if (td.displayAs && GONE[td.displayAs]) continue;
    var callType = td.realtimeCallType || td.scheduledCallType;
    if (callType && NO_BOARDING[callType]) continue;
    var sm = s.scheduleMetadata || {};
    if (sm.inPassengerService === false) continue;
    if (dep.realtimeActual) continue;            // already left
    if (!dep.scheduleAdvertised) continue;       // not a public departure

    var best = dep.realtimeForecast || dep.realtimeEstimate || dep.scheduleAdvertised;
    var depMs = Date.parse(best);
    var schedMs = Date.parse(dep.scheduleAdvertised);
    if (isNaN(depMs) || depMs < nowMs - 30000) continue;

    var plat = (s.locationMetadata && s.locationMetadata.platform) || {};
    var confirmed = !!plat.actual;
    var platform = String(plat.actual || plat.planned || '').slice(0, 4);
    var bus = sm.modeType === 'REPLACEMENT_BUS' || sm.modeType === 'BUS';
    var delay = isNaN(schedMs) ? 0 : Math.round((depMs - schedMs) / 60000);

    out.push({
      dep: Math.floor(depMs / 1000),
      plat: platform,
      flags: (confirmed ? FLAG_CONFIRMED : 0) | (bus ? FLAG_BUS : 0),
      delay: Math.max(-99, Math.min(99, delay)),
      dest: (s.destination && s.destination[0] && s.destination[0].location &&
             s.destination[0].location.description) || ''
    });
  }
  out.sort(function (a, b) { return a.dep - b.dep; });
  return out.slice(0, MAX_TRAINS);
}

// Builds the AppMessage dict. `keys` is require('message_keys').
function trainsToDict(keys, dir, trains) {
  var d = {};
  d[keys.DIR] = dir;
  d[keys.TRAIN_COUNT] = trains.length;
  for (var i = 0; i < trains.length; i++) {
    d[keys.TRAIN_DEP + i] = trains[i].dep;
    d[keys.TRAIN_PLAT + i] = trains[i].plat;
    d[keys.TRAIN_FLAGS + i] = trains[i].flags;
    d[keys.TRAIN_DELAY + i] = trains[i].delay;
  }
  return d;
}

// ------------------------------------------------------------ alert schedule

function hhmmToMin(v) {
  var m = /^(\d{1,2}):(\d{2})/.exec(v || '');
  if (!m) return null;
  var h = +m[1], mi = +m[2];
  return h > 23 || mi > 59 ? null : h * 60 + mi;
}

// Settings hold Mon..Sun; the watch indexes by struct tm's wday (Sun = 0).
// 7 days x [morning, evening] x [start, end], little-endian uint16 minutes.
function scheduleBytes(schedule) {
  var out = [];
  for (var wd = 0; wd < 7; wd++) {
    var day = (schedule || [])[(wd + 6) % 7] || {};
    var wins = [day.am || [], day.pm || []];
    for (var k = 0; k < 2; k++) {
      var a = hhmmToMin(wins[k][0]), b = hhmmToMin(wins[k][1]);
      if (a === null || b === null || b <= a) { a = 0xFFFF; b = 0xFFFF; }
      out.push(a & 255, a >> 8, b & 255, b >> 8);
    }
  }
  return out;
}

function ymdOf(y, m, d) {
  if (m < 1 || m > 12 || d < 1 || d > 31) return null;
  return y * 10000 + m * 100 + d;
}

// One date or range per line (commas also work): 2026-12-24, 24/12/2026,
// "2026-12-22 to 2027-01-02", "22/12/2026 .. 02/01/2027".
function parseExclusions(text) {
  var DATE = '(\\d{4})-(\\d{1,2})-(\\d{1,2})|(\\d{1,2})/(\\d{1,2})/(\\d{4})';
  var re = new RegExp('(?:' + DATE + ')(?:\\s*(?:to|\\.\\.|\u2013|\u2014|\\s-\\s)\\s*(?:' + DATE + '))?', 'gi');
  var pick = function (m, o) {
    if (m[o + 1]) return ymdOf(+m[o + 1], +m[o + 2], +m[o + 3]);
    if (m[o + 4]) return ymdOf(+m[o + 6], +m[o + 5], +m[o + 4]);
    return null;
  };
  var out = [], m;
  while ((m = re.exec(text || '')) !== null) {
    var lo = pick(m, 0), hi = m[7] || m[10] ? pick(m, 6) : lo;
    if (lo === null || hi === null) continue;
    if (hi < lo) { var t = lo; lo = hi; hi = t; }
    out.push({ lo: lo, hi: hi });
  }
  return out;
}

// Up to 16 ranges that haven't ended yet, as little-endian uint32 pairs. An
// empty list is sent as one impossible range, since an empty byte array may
// not survive AppMessage.
function exclusionBytes(text, todayYmd) {
  var ranges = parseExclusions(text)
    .filter(function (r) { return r.hi >= todayYmd; })
    .sort(function (a, b) { return a.lo - b.lo; })
    .slice(0, 16);
  if (!ranges.length) ranges = [{ lo: 0, hi: 0 }];
  var out = [];
  var u32 = function (v) { out.push(v & 255, (v >>> 8) & 255, (v >>> 16) & 255, (v >>> 24) & 255); };
  ranges.forEach(function (r) { u32(r.lo); u32(r.hi); });
  return out;
}

function todayYmd(date) {
  var d = date || new Date();
  return d.getFullYear() * 10000 + (d.getMonth() + 1) * 100 + d.getDate();
}

module.exports = {
  scheduleBytes: scheduleBytes,
  parseExclusions: parseExclusions,
  exclusionBytes: exclusionBytes,
  todayYmd: todayYmd,
  BASE: BASE,
  locationUrl: locationUrl,
  validCrs: validCrs,
  parseServices: parseServices,
  trainsToDict: trainsToDict,
  FLAG_CONFIRMED: FLAG_CONFIRMED,
  FLAG_BUS: FLAG_BUS
};
