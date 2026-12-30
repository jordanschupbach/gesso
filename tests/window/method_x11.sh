#!/usr/bin/env bash
# Usage: method_x11.sh WINDOW
# Runs tests/window/window.cpp with the input method fcitx5 on an X server that nobody sees, and
# types a word that fcitx5 replaces. Then fcitx5 hangs, and the window must go on without it.
set -u
tmp=$(mktemp -d)
pids=()
finish() {
    for p in "${pids[@]}"; do kill "$p" 2>/dev/null; kill -CONT "$p" 2>/dev/null; done
    wait 2>/dev/null
    rm -rf "$tmp"
}
trap finish EXIT
until_ok() { local end=$((SECONDS + 10)); while ((SECONDS < end)); do "$@" && return; sleep 0.05; done; return 1; }
fail() {
    echo "FAILED input method on x11: $*"
    tail -n 20 "$tmp"/{log,errors,fcitx} 2>/dev/null
    exit 1
}
unset WAYLAND_DISPLAY XAUTHORITY LC_ALL XDG_DATA_DIRS
export HOME=$tmp XDG_RUNTIME_DIR=$tmp XDG_CONFIG_HOME=$tmp/config XDG_DATA_HOME=$tmp/data XDG_CACHE_HOME=$tmp/cache
export GESSO_RENDERER=cpu LANG=C.UTF-8 XMODIFIERS=@im=fcitx
mkdir -p "$tmp"/config/fcitx5/conf "$tmp"/data/fcitx5/data/quickphrase.d
echo "UseOnTheSpot=True" > "$tmp/config/fcitx5/conf/xim.conf" # the window shows what is composed
echo "nihon 日本" > "$tmp/data/fcitx5/data/quickphrase.d/test.mb"
Xvfb -displayfd 3 -screen 0 640x480x24 -nolisten tcp -noreset 3> "$tmp/number" 2> "$tmp/xvfb" &
pids+=($!)
until_ok test -s "$tmp/number" || fail "Xvfb does not start"
export DISPLAY=:$(cat "$tmp/number")
cat > "$tmp/bus.conf" <<END
<busconfig><type>session</type><listen>unix:path=$tmp/bus</listen>
<policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy></busconfig>
END
dbus-daemon --nofork --config-file="$tmp/bus.conf" 2> "$tmp/bus-errors" &
pids+=($!)
until_ok test -S "$tmp/bus" || fail "dbus-daemon does not start"
export DBUS_SESSION_BUS_ADDRESS=unix:path=$tmp/bus
fcitx5 --disable=wayland,waylandim,notifications > "$tmp/fcitx" 2>&1 &
method=$!
pids+=($method)
serves() { xprop -root XIM_SERVERS 2> /dev/null | grep -q '@server=fcitx'; }
until_ok serves || fail "fcitx5 does not start"

touch "$tmp/log"
"$1" "$tmp/pasted" types >> "$tmp/log" 2> "$tmp/errors" & # appends, since the log is emptied below
pids+=($!)
focused() { xdotool search --name "gesso test" windowfocus 2> /dev/null; grep -qx focus "$tmp/log"; }
until_ok focused || fail "no focus"
has() { grep -qxF "$1" "$tmp/log"; }
# The input method can still be connecting. Without it, this types nothing.
begins() { xdotool key super+grave key n; sleep 0.1; grep -q '^composition .*n' "$tmp/log" || { xdotool key Escape; false; }; }
until_ok begins || fail "nothing is composed"
: > "$tmp/log"
xdotool key i key h key o key n key space
until_ok has "text 日本" || fail "no text"
grep -q '^composition .*nihon' "$tmp/log" || fail "it does not tell what is composed"
[ "$(grep -E '^(text|composition|key)' "$tmp/log" | tail -n 2 | tr '\n' '|')" = "composition  -1|text 日本|" ] || fail "wrong events at the end"
grep -qE '^(text|key_down) (i|23|n|49)$' "$tmp/log" && fail "keys that the input method has used arrive too"
: > "$tmp/log"
xdotool key x key Return
until_ok has "key_up 28" || fail "no key that the input method does not want"
[ "$(sed -n 's/^text //p' "$tmp/log")" = x ] || fail "a key is typed twice, or not at all"
: > "$tmp/log"
kill -STOP $method
xdotool key b
until_ok has "text b" || fail "the window hangs with the input method"
xdotool key c
until_ok has "text c" || fail "no keys without the input method"
[ -s "$tmp/errors" ] && fail "it printed errors"
echo "input method on x11: ok"
