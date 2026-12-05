// Self-contained settings page, opened as a data: URL (no hosting, no Clay).
// It returns its values through pebblejs://close#<json>.

var DAY_NAMES = ['Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat', 'Sun'];

// Runs inside the settings page. Kept as a real function (not a string) so it
// gets syntax-checked; html() embeds its source.
function pageScript() {
  var $ = function (i) { return document.getElementById(i); };
  var KEYS = ['am0', 'am1', 'pm0', 'pm1'];
  $('copy').onclick = function () {
    for (var d = 1; d < 5; d++) {
      for (var k = 0; k < KEYS.length; k++) $('d' + d + KEYS[k]).value = $('d0' + KEYS[k]).value;
    }
  };
  $('save').onclick = function () {
    var g = function (i) { return $(i).value; };
    var n = function (i) { var v = parseInt(g(i), 10); return isNaN(v) ? 0 : v; };
    var s = function (i) { return g(i).trim().toUpperCase(); };
    var sched = [];
    for (var d = 0; d < 7; d++) {
      sched.push({ am: [g('d' + d + 'am0'), g('d' + d + 'am1')],
                   pm: [g('d' + d + 'pm0'), g('d' + d + 'pm1')] });
    }
    var c = {
      token: g('token').trim(), home: s('home'), work: s('work'),
      seed50M: n('seed50M'), seed95M: n('seed95M'), allowM: n('allowM'), warnM: n('warnM'),
      seed50E: n('seed50E'), seed95E: n('seed95E'), allowE: n('allowE'), warnE: n('warnE'),
      cutoff: n('cutoff'), schedule: sched, exclude: g('exclude')
    };
    location.href = 'pebblejs://close#' + encodeURIComponent(JSON.stringify(c));
  };
}

function html(cfg) {
  var esc = function (v) {
    return String(v === undefined || v === null ? '' : v)
      .replace(/&/g, '&amp;').replace(/"/g, '&quot;').replace(/</g, '&lt;');
  };
  var num = function (id, label, v, hint) {
    return '<label>' + label + '<input type="number" inputmode="numeric" min="0" max="120" id="' + id +
      '" value="' + esc(v) + '"></label>' + (hint ? '<p class="h">' + hint + '</p>' : '');
  };
  var crs = function (id, label, v, ph) {
    return '<label>' + label + '<input id="' + id + '" maxlength="3" autocapitalize="characters" ' +
      'autocomplete="off" spellcheck="false" placeholder="' + ph + '" value="' + esc(v) + '"></label>';
  };
  var time = function (id, v) {
    return '<input type="time" id="' + id + '" value="' + esc(v) + '">';
  };

  var sched = cfg.schedule || [];
  var grid = '<div class="grid"><span></span><span class="h">From</span><span class="h">To</span>';
  for (var d = 0; d < 7; d++) {
    var day = sched[d] || {};
    var am = day.am || ['', ''], pm = day.pm || ['', ''];
    grid += '<span class="dl">' + DAY_NAMES[d] + ' AM</span>' + time('d' + d + 'am0', am[0]) + time('d' + d + 'am1', am[1]) +
            '<span class="dl">' + DAY_NAMES[d] + ' PM</span>' + time('d' + d + 'pm0', pm[0]) + time('d' + d + 'pm1', pm[1]);
  }
  grid += '</div>';

  return '<!DOCTYPE html><html><head><meta charset="utf-8">' +
    '<meta name="viewport" content="width=device-width,initial-scale=1">' +
    '<style>body{font:16px -apple-system,Roboto,sans-serif;margin:16px;background:#111;color:#eee}' +
    'h2{font-size:15px;margin:24px 0 4px;color:#9cf;text-transform:uppercase;letter-spacing:.05em}' +
    'label{display:block;margin:10px 0 2px}input,select,textarea{display:block;width:100%;box-sizing:border-box;' +
    'padding:10px;margin-top:4px;font-size:16px;background:#222;color:#eee;border:1px solid #444;border-radius:6px}' +
    '.h{font-size:13px;color:#999;margin:2px 0 8px}button{width:100%;padding:14px;margin:24px 0;font-size:17px;' +
    'background:#2a7;color:#fff;border:0;border-radius:8px}button.sec{background:#333;margin:8px 0;padding:10px;font-size:15px}' +
    '.grid{display:grid;grid-template-columns:4.2em 1fr 1fr;gap:4px 6px;align-items:center}' +
    '.grid input{margin:0;padding:6px}.dl{font-size:14px;color:#ccc}</style></head><body>' +

    '<h2>Realtime Trains</h2>' +
    '<label>API token<input id="token" autocomplete="off" autocapitalize="off" spellcheck="false" value="' +
    esc(cfg.token) + '"></label>' +
    '<p class="h">Get your own free personal token at api-portal.rtt.io. It stays on your phone ' +
    'and is never sent to the watch.</p>' +

    '<h2>Stations</h2>' +
    crs('home', 'Home station code', cfg.home, 'e.g. NMP for Northampton') +
    crs('work', 'Work station code', cfg.work, 'e.g. EUS for London Euston') +
    '<p class="h">3-letter National Rail codes. Morning = home &rarr; work, evening = work &rarr; home.</p>' +

    '<h2>Morning: home &rarr; station</h2>' +
    num('seed50M', 'Typical door-to-station (min)', cfg.seed50M, 'Used until you have logged 5 trips.') +
    num('seed95M', 'Bad-day door-to-station (min)', cfg.seed95M) +
    num('allowM', 'Station-to-platform allowance (min)', cfg.allowM,
        'If you tap at the platform, 0. If you tap at the entrance, the walk.') +
    num('warnM', 'Buzz this long before you must leave (min)', cfg.warnM, '0 turns morning alerts off.') +

    '<h2>Evening: office &rarr; station</h2>' +
    num('seed50E', 'Typical door-to-station (min)', cfg.seed50E, 'Used until you have logged 5 trips.') +
    num('seed95E', 'Bad-day door-to-station (min)', cfg.seed95E) +
    num('allowE', 'Station-to-platform allowance (min)', cfg.allowE,
        'At big termini the platform is unknown when you arrive, so tap on the concourse and cover the walk here.') +
    num('warnE', 'Buzz this long before you must leave (min)', cfg.warnE, '0 turns evening alerts off.') +

    '<h2>Alert windows</h2>' +
    '<p class="h">When the watch should wake up and buzz by itself, without the app open. ' +
    'Leave a day blank for no alerts that day. Starting a trip stops alerts for that direction until tomorrow.</p>' +
    grid +
    '<button class="sec" id="copy" type="button">Copy Monday to Tue&ndash;Fri</button>' +

    '<h2>No alerts on</h2>' +
    '<textarea id="exclude" rows="4" placeholder="2026-12-24&#10;2026-12-22 to 2027-01-02">' + esc(cfg.exclude) +
    '</textarea>' +
    '<p class="h">Holidays and work-from-home days: one date or range per line, as 2026-12-24 or ' +
    '24/12/2026, ranges as &ldquo;A to B&rdquo;. For a last-minute day off, hold Down on the watch.</p>' +

    '<h2>Direction</h2>' +
    num('cutoff', 'Evening starts at hour (0-23)', cfg.cutoff, 'When you open the app yourself, before this it assumes you are leaving home.') +

    '<button id="save">Save</button>' +
    '<p class="h">Train data from <a style="color:#9cf" href="https://www.realtimetrains.co.uk">Realtime Trains</a>.</p>' +
    '<script>(' + pageScript.toString() + ')();</script>' +
    '</body></html>';
}

module.exports = { html: html, DAY_NAMES: DAY_NAMES };
