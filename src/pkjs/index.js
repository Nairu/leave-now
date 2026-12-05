var keys = require('message_keys');
var rtt = require('./rtt');
var configPage = require('./config_page');

var DEFAULTS = {
  token: '',
  home: '', work: '',
  seed50M: 15, seed95M: 20, allowM: 0,
  seed50E: 15, seed95E: 20, allowE: 3,
  warnM: 5, warnE: 2,
  schedule: [], exclude: '',
  cutoff: 13
};

// ------------------------------------------------------------ settings

function loadCfg() {
  var cfg = {};
  var saved = {};
  try { saved = JSON.parse(localStorage.getItem('cfg') || '{}'); } catch (e) { saved = {}; }
  for (var k in DEFAULTS) cfg[k] = saved.hasOwnProperty(k) ? saved[k] : DEFAULTS[k];
  return cfg;
}

function saveCfg(cfg) {
  localStorage.setItem('cfg', JSON.stringify(cfg));
  localStorage.removeItem('accessToken');  // token may have changed
}

function cfgToDict(cfg) {
  var d = {};
  d[keys.CFG_SEED50_M] = cfg.seed50M;
  d[keys.CFG_SEED95_M] = cfg.seed95M;
  d[keys.CFG_ALLOW_M] = cfg.allowM;
  d[keys.CFG_SEED50_E] = cfg.seed50E;
  d[keys.CFG_SEED95_E] = cfg.seed95E;
  d[keys.CFG_ALLOW_E] = cfg.allowE;
  d[keys.CFG_CUTOFF] = cfg.cutoff;
  d[keys.CFG_HOME] = cfg.home;
  d[keys.CFG_WORK] = cfg.work;
  d[keys.CFG_WARN_M] = cfg.warnM;
  d[keys.CFG_WARN_E] = cfg.warnE;
  d[keys.CFG_SCHEDULE] = rtt.scheduleBytes(cfg.schedule);
  d[keys.CFG_EXCLUDE] = rtt.exclusionBytes(cfg.exclude, rtt.todayYmd());
  return d;
}

// ------------------------------------------------------------ outbox queue
// AppMessages must go one at a time; overlapping sends fail.

var queue = [];
var sending = false;

function send(dict) {
  queue.push({ dict: dict, tries: 0 });
  pump();
}

function pump() {
  if (sending || !queue.length) return;
  sending = true;
  var item = queue[0];
  Pebble.sendAppMessage(item.dict, function () {
    queue.shift();
    sending = false;
    pump();
  }, function () {
    sending = false;
    if (++item.tries >= 3) queue.shift();
    setTimeout(pump, 500);
  });
}

function status(msg) {
  var d = {};
  d[keys.STATUS] = msg;
  send(d);
}

// ------------------------------------------------------------ HTTP

function get(url, token, cb) {
  var xhr = new XMLHttpRequest();
  xhr.open('GET', url, true);
  xhr.setRequestHeader('Authorization', 'Bearer ' + token);
  xhr.setRequestHeader('Accept', 'application/json');
  xhr.timeout = 10000;
  xhr.onload = function () {
    var body = null;
    if (xhr.status === 200) {
      try { body = JSON.parse(xhr.responseText); } catch (e) { return cb('Bad JSON from RTT'); }
    }
    cb(null, xhr.status, body);
  };
  xhr.onerror = function () { cb('No network'); };
  xhr.ontimeout = function () { cb('RTT timed out'); };
  xhr.send();
}

// RTT hands out either a refresh token (swap it for a short-lived access token)
// or a long-life access token (use as-is). Rather than make users say which,
// try the swap; if RTT refuses, treat the token as an access token.
function accessToken(cfg, cb) {
  if (!cfg.token) return cb('Set RTT token in app settings');

  var cached = null;
  try { cached = JSON.parse(localStorage.getItem('accessToken') || 'null'); } catch (e) { cached = null; }
  if (cached && cached.direct) return cb(null, cfg.token);
  if (cached && Date.parse(cached.validUntil) - Date.now() > 120000) return cb(null, cached.token);

  get(rtt.BASE + '/api/get_access_token', cfg.token, function (err, code, body) {
    if (err) return cb(err);
    if (code === 200 && body && body.token) {
      localStorage.setItem('accessToken', JSON.stringify({ token: body.token, validUntil: body.validUntil }));
      return cb(null, body.token);
    }
    localStorage.setItem('accessToken', JSON.stringify({ direct: true }));
    cb(null, cfg.token);
  });
}

// ------------------------------------------------------------ trains

function fetchTrains(dir, retried) {
  var cfg = loadCfg();
  if (!rtt.validCrs(cfg.home) || !rtt.validCrs(cfg.work)) return status('Set stations in app settings');
  accessToken(cfg, function (err, token) {
    if (err) return status(err);
    var tryWindow = function (windowMins) {
      get(rtt.locationUrl(dir, windowMins, cfg.home, cfg.work), token, function (err2, code, body) {
        if (err2) return status(err2);
        if (code === 400 && windowMins) return tryWindow(null);  // token may not allow 120 min
        if (code === 401 && !retried) {
          localStorage.removeItem('accessToken');
          return fetchTrains(dir, true);
        }
        if (code === 401 || code === 403) return status('RTT rejected token (' + code + ')');
        if (code !== 200 && code !== 204) return status('RTT error ' + code);

        var trains = code === 204 ? [] : rtt.parseServices(body, Date.now());
        var dict = rtt.trainsToDict(keys, dir, trains);
        var sys = body && body.systemStatus;
        if (sys && (sys.rttCore !== 'OK' || sys.realtimeNetworkRail !== 'OK')) {
          dict[keys.STATUS] = 'RTT degraded: times may be off';
        }
        send(dict);
      });
    };
    tryWindow(120);
  });
}

// ------------------------------------------------------------ events

Pebble.addEventListener('ready', function () {
  send(cfgToDict(loadCfg()));
  var d = {};
  d[keys.JS_READY] = 1;
  send(d);
});

Pebble.addEventListener('appmessage', function (e) {
  var p = e.payload || {};
  if (p.REQUEST !== undefined || p[keys.REQUEST] !== undefined) {
    var dir = p.DIR !== undefined ? p.DIR : p[keys.DIR];
    fetchTrains(dir === 1 ? 1 : 0, false);
  }
});

Pebble.addEventListener('showConfiguration', function () {
  Pebble.openURL('data:text/html,' + encodeURIComponent(configPage.html(loadCfg())));
});

Pebble.addEventListener('webviewclosed', function (e) {
  if (!e || !e.response) return;
  var raw = e.response;
  var parsed = null;
  try { parsed = JSON.parse(raw); } catch (err) {
    try { parsed = JSON.parse(decodeURIComponent(raw)); } catch (err2) { parsed = null; }
  }
  if (!parsed) return;
  var cfg = loadCfg();
  for (var k in DEFAULTS) if (parsed.hasOwnProperty(k)) cfg[k] = parsed[k];
  saveCfg(cfg);
  send(cfgToDict(cfg));
  status('Settings saved');
  var again = {};
  again[keys.JS_READY] = 1;  // makes the watch fetch now instead of within 60s
  send(again);
});
