#!/usr/bin/env bash
# Build Leave Now on an Android phone, from plain Termux.
#
#   curl -fsSLo leave-now-build.sh https://raw.githubusercontent.com/Nairu/leave-now/main/scripts/termux-build.sh
#   bash leave-now-build.sh
#
# The Pebble SDK's ARM64 toolchain is built for glibc Linux, not Android, so
# the build runs inside a Debian container (proot-distro). Safe to re-run: every
# step is skipped if it's already done, and the source is pulled fresh.
#
# Environment overrides:
#   LEAVENOW_DISTRO   container name to use (default: an existing Debian one, else "debian")
#   LEAVENOW_REPO     git URL (default: https://github.com/Nairu/leave-now)
#   LEAVENOW_BRANCH   branch (default: main)

set -Eeuo pipefail

REPO="${LEAVENOW_REPO:-https://github.com/Nairu/leave-now}"
BRANCH="${LEAVENOW_BRANCH:-main}"
IMAGE="public.ecr.aws/docker/library/debian:bookworm"  # Docker Hub truncates downloads for some
OUT_DIR="/sdcard/Download"

STAGE="start"
step() { STAGE="$1"; printf '\n\033[1;36m==> %s\033[0m\n' "$1"; }
die() { printf '\n\033[1;31mx %s\033[0m\n' "$1" >&2; exit 1; }
# shellcheck disable=SC2154  # rc is assigned inside the trap string
trap 'rc=$?; printf "\n\033[1;31mx Failed during: %s\n  command: %s (exit %s)\033[0m\n" "$STAGE" "$BASH_COMMAND" "$rc" >&2' ERR

# Everything runs from main(), so `curl ... | bash` reads the whole script
# before any command can swallow the rest of it from stdin.
main() {
  [ -n "${TERMUX_VERSION:-}" ] || [ -d /data/data/com.termux ] ||
    die "Run this in Termux on your phone, not inside the Debian container."

  step "Checking phone storage access"
  if ! touch "$OUT_DIR/.leavenow-write-test" 2>/dev/null; then
    echo "Termux can't write to $OUT_DIR yet. Asking for storage permission:"
    echo "tap Allow on the Android dialog."
    termux-setup-storage
    for _ in $(seq 1 30); do
      touch "$OUT_DIR/.leavenow-write-test" 2>/dev/null && break
      sleep 1
    done
    touch "$OUT_DIR/.leavenow-write-test" 2>/dev/null ||
      die "Still can't write to $OUT_DIR. Run termux-setup-storage, allow it, then re-run this script."
  fi
  rm -f "$OUT_DIR/.leavenow-write-test"

  step "Installing proot-distro"
  if ! command -v proot-distro >/dev/null 2>&1 || ! proot-distro list --quiet >/dev/null 2>&1; then
    # Missing, or too old to know `list --quiet` (that needs proot-distro 5.x).
    pkg update -y
    pkg install -y proot-distro
  else
    echo "already installed"
  fi

  step "Finding or creating the Debian container"
  local distro="${LEAVENOW_DISTRO:-}"
  if [ -z "$distro" ]; then
    distro="$(proot-distro list --quiet 2>/dev/null | grep -iE '^(debian|bookworm|leave-?now)' | head -n1 || true)"
  fi
  if [ -z "$distro" ]; then
    distro="debian"
    proot-distro install "$IMAGE" --name "$distro"
  elif ! proot-distro list --quiet | grep -qx "$distro"; then
    proot-distro install "$IMAGE" --name "$distro"
  else
    echo "using existing container: $distro"
  fi

  step "Building inside '$distro' (first run downloads a few GB; this is slow)"
  # stdin from /dev/null: the container must not read the rest of this script.
  proot-distro login "$distro" -- env \
      LEAVENOW_REPO="$REPO" LEAVENOW_BRANCH="$BRANCH" LEAVENOW_OUT="$OUT_DIR" \
      bash -c "$INNER" </dev/null

  STAGE="done"
  local pbw="$OUT_DIR/leave-now.pbw"
  [ -f "$pbw" ] || die "The build finished but $pbw is missing."
  printf '\n\033[1;32mBuilt: %s\033[0m\n' "$pbw"
  echo "Open it from Files > Downloads (or run: termux-open $pbw) and choose the Pebble app to install it."
}

# Runs inside Debian as root. Kept in a quoted heredoc so nothing is expanded here.
INNER=$(cat <<'INNER_EOF'
set -Eeuo pipefail
STAGE="container start"
step() { STAGE="$1"; printf '\n\033[1;36m  -> %s\033[0m\n' "$1"; }
trap 'rc=$?; printf "\n\033[1;31mx Failed during: %s\n  command: %s (exit %s)\033[0m\n" "$STAGE" "$BASH_COMMAND" "$rc" >&2' ERR
export DEBIAN_FRONTEND=noninteractive
export PATH="$HOME/.local/bin:$PATH"

step "System packages"
# build-essential/python3-dev: some pebble-tool dependencies may have no ARM64
# wheel for this Python and need compiling.
PKGS="python3 python3-venv python3-dev pipx nodejs npm git ca-certificates curl build-essential libffi-dev libfreetype6"
missing=""
for p in $PKGS; do dpkg -s "$p" >/dev/null 2>&1 || missing="$missing $p"; done
if [ -n "$missing" ]; then
  apt-get update
  # shellcheck disable=SC2086
  apt-get install -y --no-install-recommends $missing
else
  echo "already installed"
fi

step "pebble-tool"
if command -v pebble >/dev/null 2>&1; then
  pipx upgrade pebble-tool || true
else
  pipx install pebble-tool
fi
command -v pebble >/dev/null 2>&1 || { echo "pebble is not on PATH after install" >&2; exit 1; }

step "Pebble SDK"
if pebble sdk list 2>/dev/null | grep -q "(active)"; then
  echo "already installed"
else
  # Answers the first-run analytics question. `yes` dies of SIGPIPE when pebble
  # exits, so only pebble's own exit status counts.
  set +o pipefail
  yes 2>/dev/null | pebble sdk install latest
  rc=${PIPESTATUS[1]}
  set -o pipefail
  [ "$rc" -eq 0 ] || { echo "pebble sdk install failed (exit $rc)" >&2; exit "$rc"; }
fi

step "Checking the ARM compiler runs on this phone"
# If no ARM64 toolchain is published, the SDK quietly installs the x86 one,
# which fails here with a confusing error at build time. Catch it now.
gcc_bin="$(find "$HOME/.pebble-sdk" -name arm-none-eabi-gcc -type f 2>/dev/null | head -n1 || true)"
if [ -z "$gcc_bin" ]; then
  echo "warning: couldn't find arm-none-eabi-gcc under ~/.pebble-sdk; carrying on" >&2
elif ! "$gcc_bin" --version >/dev/null 2>&1; then
  echo "The SDK's compiler ($gcc_bin) won't run on this phone: it is probably the x86" >&2
  echo "build, because there's no ARM64 one for this SDK. Build on your NixOS machine instead." >&2
  exit 1
else
  "$gcc_bin" --version | head -n1
fi

step "Source code"
SRC="$HOME/leave-now"
if [ -d "$SRC/.git" ]; then
  git -C "$SRC" fetch --depth 1 origin "$LEAVENOW_BRANCH"
  git -C "$SRC" checkout -q "$LEAVENOW_BRANCH"
  git -C "$SRC" reset -q --hard "origin/$LEAVENOW_BRANCH"
else
  git clone --depth 1 --branch "$LEAVENOW_BRANCH" "$LEAVENOW_REPO" "$SRC"
fi
git -C "$SRC" log -1 --format='at %h: %s'

step "pebble build"
cd "$SRC"
set +o pipefail
yes 2>/dev/null | pebble build
rc=${PIPESTATUS[1]}
set -o pipefail
[ "$rc" -eq 0 ] || { echo "pebble build failed (exit $rc)" >&2; exit "$rc"; }

step "Copying the .pbw to $LEAVENOW_OUT"
pbw=""
for f in build/*.pbw; do [ -f "$f" ] && pbw="$f"; done
[ -n "$pbw" ] || { echo "no .pbw in build/" >&2; exit 1; }
[ -w "$LEAVENOW_OUT" ] || { echo "$LEAVENOW_OUT isn't writable inside the container (is it bound?)" >&2; exit 1; }
cp "$pbw" "$LEAVENOW_OUT/leave-now.pbw"
INNER_EOF
)

main "$@"
