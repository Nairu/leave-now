// Runs the PebbleKit JS under node with Pebble, XHR, localStorage and message_keys mocked.
const assert = require('assert');
const path = require('path');
const Module = require('module');

const KEYS = {}; let k = 10000;
['JS_READY','REQUEST','DIR','STATUS','TRAIN_COUNT'].forEach(n => KEYS[n] = k++);
['TRAIN_DEP','TRAIN_PLAT','TRAIN_FLAGS','TRAIN_DELAY'].forEach(n => { KEYS[n] = k; k += 6; });
['CFG_SEED50_M','CFG_SEED95_M','CFG_SEED50_E','CFG_SEED95_E','CFG_ALLOW_M','CFG_ALLOW_E','CFG_CUTOFF','CFG_HOME','CFG_WORK','CFG_WARN_M','CFG_WARN_E','CFG_SCHEDULE','CFG_EXCLUDE'].forEach(n => KEYS[n] = k++);
const origResolve = Module._resolveFilename;
Module._resolveFilename = function (req, ...a) { return req === 'message_keys' ? 'message_keys' : origResolve.call(this, req, ...a); };
require.cache['message_keys'] = { id: 'message_keys', filename: 'message_keys', loaded: true, exports: KEYS };

const rtt = require('../src/pkjs/rtt');
const now = Date.parse('2026-12-07T07:30:00Z');
const svc = (o) => Object.assign({
  temporalData: { departure: { scheduleAdvertised: '2026-12-07T07:45:00Z' }, displayAs: 'CALL', scheduledCallType: 'ADVERTISED_OPEN' },
  locationMetadata: { platform: { planned: '2' } },
  scheduleMetadata: { inPassengerService: true, modeType: 'TRAIN' },
  destination: [{ location: { description: 'London Euston' } }]
}, o);
const fixture = { systemStatus: { rttCore: 'OK', realtimeNetworkRail: 'OK' }, services: [
  svc({}),                                                                  // planned P2, on time
  svc({ temporalData: { departure: { scheduleAdvertised: '2026-12-07T07:35:00Z', realtimeForecast: '2026-12-07T07:39:00Z' }, displayAs: 'CALL' },
        locationMetadata: { platform: { planned: '1', actual: '3' } } }),  // delayed 4, confirmed P3
  svc({ temporalData: { departure: { scheduleAdvertised: '2026-12-07T07:50:00Z', isCancelled: true }, displayAs: 'CANCELLED' } }),
  svc({ temporalData: { departure: { scheduleAdvertised: '2026-12-07T07:20:00Z', realtimeActual: '2026-12-07T07:21:00Z' } } }), // gone
  svc({ temporalData: { departure: { scheduleInternal: '2026-12-07T07:55:00Z' }, scheduledCallType: 'OPERATIONAL_ONLY' } }),   // not public
  svc({ temporalData: { departure: { scheduleAdvertised: '2026-12-07T08:10:00Z' }, realtimeCallType: 'ADVERTISED_SET_DOWN' } }),
  svc({ temporalData: { departure: { scheduleAdvertised: '2026-12-07T08:20:00Z' } }, scheduleMetadata: { modeType: 'REPLACEMENT_BUS' },
        locationMetadata: {} }),
  svc({ temporalData: { departure: { scheduleAdvertised: '2026-12-07T08:30:00Z' } }, scheduleMetadata: { inPassengerService: false } }),
]};
const t = rtt.parseServices(fixture, now);
assert.deepStrictEqual(t.map(x => [new Date(x.dep * 1000).toISOString().slice(11, 16), x.plat, x.flags, x.delay]), [
  ['07:39', '3', 1, 4], ['07:45', '2', 0, 0], ['08:20', '', 2, 0]]);
assert.deepStrictEqual(rtt.parseServices(null, now), []);
assert.strictEqual(rtt.locationUrl(1, 120, 'NMP', 'EUS'), 'https://data.rtt.io/gb-nr/location?code=EUS&filterTo=NMP&timeTolerance=true&timeWindow=120');
assert.strictEqual(rtt.locationUrl(0, null, 'NMP', 'EUS'), 'https://data.rtt.io/gb-nr/location?code=NMP&filterTo=EUS&timeTolerance=true');
assert.deepStrictEqual(rtt.parseExclusions('24/12/2026, 2027-01-05 .. 2027-01-02, 2026-02-30x, 31/13/2026'),
  [{ lo: 20261224, hi: 20261224 }, { lo: 20270102, hi: 20270105 }, { lo: 20260230, hi: 20260230 }]);
assert.deepStrictEqual(rtt.exclusionBytes('', 20261204), [0,0,0,0,0,0,0,0]);
assert.strictEqual(rtt.scheduleBytes([{ am: ['09:00', '07:00'] }])[4], 255);  // end before start = off
assert.strictEqual(rtt.todayYmd(new Date(2026, 11, 4)), 20261204);
assert(rtt.validCrs('NMP') && !rtt.validCrs('') && !rtt.validCrs('nmp') && !rtt.validCrs('NMPX'));

// ---- index.js end to end
const sent = [], listeners = {}, store = {}, requests = [];
let respond = null;
global.localStorage = { getItem: k => (k in store ? store[k] : null), setItem: (k, v) => { store[k] = String(v); }, removeItem: k => { delete store[k]; } };
global.Pebble = {
  addEventListener: (e, f) => { listeners[e] = f; },
  sendAppMessage: (d, ok) => { sent.push(d); setImmediate(ok); },
  openURL: u => { global.openedUrl = u; }
};
global.XMLHttpRequest = function () {
  const self = this; this.headers = {};
  this.open = (m, u) => { self.url = u; };
  this.setRequestHeader = (h, v) => { self.headers[h] = v; };
  this.send = () => { requests.push(self); setImmediate(() => respond(self)); };
};
require('../src/pkjs/index');
const tick = () => new Promise(r => setTimeout(r, 20));

(async () => {
  listeners.ready();
  await tick();
  assert.strictEqual(sent[0][KEYS.CFG_SEED50_M], 15);
  assert.strictEqual(sent[1][KEYS.JS_READY], 1);

  // nothing configured: stations asked for first
  listeners.appmessage({ payload: { REQUEST: 1, DIR: 0 } });
  await tick();
  assert.match(sent.at(-1)[KEYS.STATUS], /stations/);
  // stations but no token
  store.cfg = JSON.stringify({ home: 'NMP', work: 'EUS' });
  listeners.appmessage({ payload: { REQUEST: 1, DIR: 0 } });
  await tick();
  assert.match(sent.at(-1)[KEYS.STATUS], /token/);

  // settings page round trip
  listeners.showConfiguration();
  const html = decodeURIComponent(global.openedUrl.replace('data:text/html,', ''));
  const script = html.match(/<script>([\s\S]*)<\/script>/)[1];
  const vals = { token: ' tok123 ', home: ' nmp', work: 'eus ', seed50M: '18', seed95M: '25', allowM: '0', seed50E: '12', seed95E: '16', allowE: '4', warnM: '6', warnE: '1', cutoff: '12' };
  vals.d0am0 = '07:00'; vals.d0am1 = '08:30'; vals.d0pm0 = '17:15'; vals.d0pm1 = '18:45';
  vals.exclude = '2026-12-24\n2026-12-28 to 2027-01-01\n2020-01-01';
  const els = {};
  const doc = { getElementById: id => els[id] || (els[id] = { value: vals[id] !== undefined ? vals[id] : '' }) };
  const loc = {};
  new Function('document', 'location', script)(doc, loc);
  els.copy.onclick();                       // Monday copied to Tue-Fri, weekend stays blank
  assert.strictEqual(els.d4pm1.value, '18:45');
  assert.strictEqual(doc.getElementById('d5am0').value, '');
  els.save.onclick();
  assert(loc.href.startsWith('pebblejs://close#'));
  listeners.webviewclosed({ response: loc.href.slice('pebblejs://close#'.length) });
  await tick();
  const cfgMsg = sent.find(d => d[KEYS.CFG_SEED50_M] === 18);
  assert(cfgMsg && cfgMsg[KEYS.CFG_ALLOW_E] === 4 && !('token' in cfgMsg), 'config sent without token');
  assert.strictEqual(cfgMsg[KEYS.CFG_WARN_M], 6); assert.strictEqual(cfgMsg[KEYS.CFG_WARN_E], 1);
  assert.strictEqual(cfgMsg[KEYS.CFG_HOME], 'NMP');
  const sb = cfgMsg[KEYS.CFG_SCHEDULE];
  assert.strictEqual(sb.length, 56);
  const win = (wd, dir, k) => sb[(wd * 4 + dir * 2 + k) * 2] | (sb[(wd * 4 + dir * 2 + k) * 2 + 1] << 8);
  assert.deepStrictEqual([win(1,0,0), win(1,0,1), win(5,1,0), win(5,1,1)], [420, 510, 1035, 1125]); // Mon AM, Fri PM
  assert.strictEqual(win(0, 0, 0), 0xFFFF);                                                          // Sunday off
  assert.strictEqual(win(6, 1, 1), 0xFFFF);                                                          // Saturday off
  const eb = cfgMsg[KEYS.CFG_EXCLUDE];
  const u32 = i => (eb[i] | eb[i+1] << 8 | eb[i+2] << 16 | eb[i+3] << 24) >>> 0;
  assert.deepStrictEqual([eb.length, u32(0), u32(4), u32(8), u32(12)], [16, 20261224, 20261224, 20261228, 20270101]); // 2020 dropped assert.strictEqual(cfgMsg[KEYS.CFG_WORK], 'EUS');
  assert(!Object.values(cfgMsg).includes('tok123'), 'token never reaches the watch');

  // refresh-token flow, 120-min window rejected -> retry without, then data
  respond = (x) => {
    if (x.url.endsWith('/api/get_access_token')) {
      assert.strictEqual(x.headers.Authorization, 'Bearer tok123');
      x.status = 200; x.responseText = JSON.stringify({ token: 'acc', validUntil: new Date(Date.now() + 3600e3).toISOString() });
    } else if (x.url.includes('timeWindow')) { x.status = 400; x.responseText = ''; }
    else { assert.strictEqual(x.headers.Authorization, 'Bearer acc'); x.status = 200; x.responseText = JSON.stringify(fixture); }
    x.onload();
  };
  listeners.appmessage({ payload: { REQUEST: 1, DIR: 1 } });
  await tick();
  const last = sent.at(-1);
  assert.strictEqual(last[KEYS.DIR], 1);
  assert.strictEqual(last[KEYS.TRAIN_COUNT], rtt.parseServices(fixture, Date.now()).length);
  assert(requests.some(r => r.url.includes('code=EUS&filterTo=NMP')));

  // second request reuses cached access token
  const before = requests.length;
  listeners.appmessage({ payload: { REQUEST: 1, DIR: 0 } });
  await tick();
  assert(!requests.slice(before).some(r => r.url.endsWith('get_access_token')));
  // a long-life access token: the swap is refused, so the token is used as-is
  delete store.accessToken;
  respond = (x) => {
    if (x.url.endsWith('/api/get_access_token')) { x.status = 401; x.responseText = ''; }
    else { assert.strictEqual(x.headers.Authorization, 'Bearer tok123'); x.status = 200; x.responseText = JSON.stringify(fixture); }
    x.onload();
  };
  listeners.appmessage({ payload: { REQUEST: 1, DIR: 0 } });
  await tick();
  assert.strictEqual(sent.at(-1)[KEYS.DIR], 0);
  assert(JSON.parse(store.accessToken).direct);

  // a token RTT rejects outright ends in a clear status, after one retry
  respond = (x) => { x.status = 401; x.responseText = ''; x.onload(); };
  listeners.appmessage({ payload: { REQUEST: 1, DIR: 0 } });
  await tick();
  assert.match(sent.at(-1)[KEYS.STATUS], /rejected/);
  console.log('js tests passed');
})().catch(e => { console.error(e); process.exit(1); });
