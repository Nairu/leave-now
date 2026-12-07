# Leave Now

A Pebble Time 2 app that tells you when to leave for your commuter train,
using your own logged door-to-station times. Works for any pair of GB National Rail stations.

## Build (Nix)

```sh
nix develop          # pebble tool, ARM toolchain, emulator (via pebble.nix)
pebble sdk install latest
pebble build
pebble install --emulator emery     # or: --phone <phone-ip>
```

Use pebble.nix's binary cache (`cachix use pebble`), or the first `nix develop`
compiles QEMU and V8 from source.

## Build on your phone (Termux)

From plain Termux (not inside a proot shell):

```sh
curl -fsSLo leave-now-build.sh https://raw.githubusercontent.com/Nairu/leave-now/main/scripts/termux-build.sh
bash leave-now-build.sh
```

It asks for storage access if Termux doesn't have it, installs `proot-distro` and a Debian
bookworm container (from `public.ecr.aws`, since Docker Hub downloads can get cut off), then
inside Debian installs Python, Node and `pebble-tool`, the Pebble SDK, pulls this repo and runs
`pebble build`. The result lands in `Download/leave-now.pbw`; open it with the Pebble app.

Re-run the same command to rebuild after changes: finished steps are skipped and the source is
pulled fresh. Set `LEAVENOW_DISTRO=<name>` to use a different existing container.

Caveats: proot is slow, and the first run downloads a few GB (Debian packages, the SDK and its
toolchain) and can take 20+ minutes. Only `pebble build` is set up; the emulator isn't. If a step
fails, the script names it; re-running usually gets past network hiccups.

## Setup (each user)

1. Get your own token at https://api-portal.rtt.io (free for personal use).
2. In the Pebble app, open Leave Now's settings. Enter the token (refresh or long-life access
   token, the app works out which), your home and work station codes (e.g. NMP / EUS), starting
   guesses for your door-to-station times, and how early each direction should buzz.

## Use

| Button | Does |
|---|---|
| Hold Select | Start the trip ("leaving now"). Hold again at the station to log it. |
| Hold Down | Cancel the trip in progress. |
| Up / Down | With no trip running: force the morning (home > work) or evening (work > home) route. Otherwise the route comes from the time of day. |
| Short Select | Only shows a hint, so a stray press does nothing. |
| Hold Down (no trip) | "Not commuting today": no alerts until tomorrow. Hold again to undo. |
| Hold Up | "At the station" view: every departure with its platform, however soon, judged only on the walk to the platform. Turns on by itself for 30 min when you log an arrival. Hold again to leave it. |
| Back | Exit. A trip in progress keeps timing while the app is closed. |

Where to press the second time: wherever you set the matching "station-to-platform"
allowance for. At a small station, tap on the platform and set the allowance to 0. At a big
terminus like Euston, the platform isn't known when you walk in, so tap on the concourse and
let the allowance cover the walk.

The colour of each row:

- **Green**: you'll make it at your p95 time. Shows "Leave in N" or "LEAVE NOW".
  The watch double-buzzes a set time before the last safe moment: a separate setting per
  direction, 0 for off. Only while the app is open.
- **Amber**: you'll only make it at your p50 time, so it's 50/50.
- **Red**: you won't make it. Shown only during a trip.

Stats: until you've logged 5 trips, the app uses your seeded guesses. From 5 to 19 trips,
p95 is your slowest trip. From 20 trips on, it's a real nearest-rank p95 over your last
30 trips in that direction. Trips shorter than 1 min or longer than 90 min are thrown away.

Platform `P3` is RTT's actual platform. `P3?` is only the planned platform.

## Alerts without the app open

In settings, give each day a morning and/or evening **alert window** (blank = none), and list
any dates to skip (holidays, work-from-home days). Then:

1. At the start of a window the watch opens Leave Now for a few seconds to fetch trains, then
   closes again.
2. At your warning time for the first train you can safely catch, it opens again, re-checks
   the times, and buzzes (one long pulse). It stays on screen for 3 minutes, so you can hold
   Select to start the trip straight away.
3. If the train is now delayed, it doesn't buzz and tries again at the new time. If you let a
   train go, it moves on to the next one.
4. Starting a trip ends alerts for that direction for the day. Holding Down on the watch skips
   the whole day.

If the phone can't be reached, it re-checks every 5 minutes, and at alert time it uses the
last train times it fetched (and says so). The watch's own Quiet Time can still silence the buzz.

## Layout

- `src/c/logic.[ch]`: stats and classification. Pure C, unit-tested on the desktop.
- `src/c/main.c`: UI, timing, storage, AppMessage.
- `src/pkjs/rtt.js`: RTT URL building and response parsing. Pure, tested under node.
- `src/pkjs/index.js`: settings, token refresh, fetching, message queue.
- `src/pkjs/config_page.js`: settings page served as a data: URL (no hosting needed).
- `test/`: run `gcc -std=c99 -Isrc/c test/test_logic.c src/c/logic.c -o /tmp/t && /tmp/t`,
  `node test/test_js.cjs`, and the wakeup simulation (main.c against fake Pebble APIs):
  `gcc -std=gnu99 -Itest/stub -Isrc/c test/sim_main.c src/c/logic.c -o /tmp/sim && /tmp/sim`.

No token ships in the app: each user brings their own. RTT's terms forbid bundling a token
in a distributed app and expect end-user apps to go through a server-side proxy. Before
publishing, check with RTT (hello@realtimetrains.com) that bring-your-own-token is acceptable.
