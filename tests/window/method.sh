#!/usr/bin/env bash
# Usage: method.sh WINDOW METHOD
# Runs tests/window/window.cpp and an input method in sway, which nobody sees, and looks at what
# the window gets from it.
set -u
tmp=$(mktemp -d)
pids=()
finish() {
    for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done
    wait 2>/dev/null
    rm -rf "$tmp"
}
trap finish EXIT
export XDG_RUNTIME_DIR=$tmp GESSO_RENDERER=cpu
until_ok() { local end=$((SECONDS + 10)); while ((SECONDS < end)); do "$@" && return; sleep 0.05; done; return 1; }
fail() {
    echo "FAILED input method on wayland: $*"
    tail -n 20 "$tmp"/{log,errors,method,sway} 2>/dev/null
    exit 1
}
printf 'output HEADLESS-1 resolution 640x480 position 0 0 scale 2\nxwayland disable\n' > "$tmp/config"
env -u DISPLAY -u WAYLAND_DISPLAY WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 sway -c "$tmp/config" > "$tmp/sway" 2>&1 &
pids+=($!)
listens() { WAYLAND_DISPLAY=$(cd "$tmp" && ls | grep -m1 '^wayland-[0-9]*$'); }
until_ok listens || fail "sway does not start"
export WAYLAND_DISPLAY
"$2" > "$tmp/method" 2>&1 &
pids+=($!)
"$1" "$tmp/pasted" types > "$tmp/log" 2> "$tmp/errors" &
pids+=($!)
until_ok grep -qx 'text 日本' "$tmp/log" || fail "no text"
[ "$(grep -E '^(text|composition)' "$tmp/log")" = $'composition 日ほ 3\ncomposition  -1\ntext 日本' ] || fail "wrong events"
echo "input method on wayland: ok"
