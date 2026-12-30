#!/usr/bin/env bash
# Usage: run.sh PROGRAM x11|wayland|windows cpu|vulkan|opengl|direct3d
# Runs PROGRAM on a display server that nobody sees, uses its mouse and keyboard,
# and looks at the screen. For Wayland, weston runs as a window of that server.
set -u
RUNNER=${RUNNER:-} # what runs the program, if it is not for this system
program=$1 backend=$2
export GESSO_RENDERER=$3
export MESA_SHADER_CACHE_DISABLE=true # it complains if there is no home
if [ "$3" != cpu ]; then
    export VK_DRIVER_FILES=${GESSO_VULKAN_SOFTWARE:?} __EGL_VENDOR_LIBRARY_FILENAMES=${GESSO_OPENGL_SOFTWARE:?}
    export EGL_LOG_LEVEL=fatal # Mesa warns about cards that need another driver
    GESSO_RENDERER=$3
    [ "$3" = direct3d ] || GESSO_RENDERER+=:llvmpipe
fi
tmp=$(mktemp -d)
pids=()
finish() {
    for p in "${pids[@]}"; do kill "$p" 2>/dev/null; kill -CONT "$p" 2>/dev/null; done # some may be stopped
    wait 2>/dev/null
    rm -rf "$tmp"
}
trap finish EXIT
fail() {
    echo "FAILED window on $backend with the $GESSO_RENDERER renderer: $*"
    echo "--- events:"; cat "$tmp/log"
    echo "--- errors:"; tail -n 5 "$tmp/errors" "$tmp/weston" 2>/dev/null
    exit 1
}
# until_ok COMMAND...: tries for some seconds, with the number of the try in i
patience=8
until_ok() { local end=$((SECONDS + patience)); for ((i = 0; SECONDS < end; i++)); do "$@" && return; sleep 0.05; done; return 1; }

# The server takes a secret, as real ones do: any host, any display.
export XAUTHORITY=$tmp/authority
printf '\xff\xff\0\0\0\0\0\x12MIT-MAGIC-COOKIE-1\0\x10gesso-test-12345' > "$XAUTHORITY"
Xvfb -displayfd 3 -screen 0 640x480x24 -fbdir "$tmp" -nolisten tcp -noreset -auth "$XAUTHORITY" 3> "$tmp/number" 2> "$tmp/xvfb" &
pids+=($!)
touch "$tmp/log" "$tmp/errors"
until_ok test -s "$tmp/number" || fail "Xvfb does not start"
export DISPLAY=:$(cat "$tmp/number")
export XDG_RUNTIME_DIR=$tmp WAYLAND_DISPLAY=not-there # which must lead to X11
width=320 height=240
if [ "$backend" = wayland ]; then
    setxkbmap de || fail "setxkbmap" # weston takes the layout from the server when it starts
    # The kiosk shell makes windows as large as the screen, which has 2 pixels for each unit.
    width=640 height=480
    weston --backend=x11 --renderer=pixman --shell=kiosk --width=320 --height=240 --scale=2 --no-config \
        --idle-time=0 --socket=wayland-test > "$tmp/weston" 2>&1 &
    weston=$!
    pids+=($!)
    until_ok test -S "$tmp/wayland-test" || fail "weston does not start"
    export WAYLAND_DISPLAY=wayland-test
fi

# number OFFSET: 32 bits of the screen's file, whose header has the high byte first
number() { echo $((16#$(od -An -tx1 -j "$1" -N 4 "$tmp/Xvfb_screen0" | tr -d ' \n'))); }
# pixel X Y COLOR: is this the color there?
pixel() {
    local start=$(($(number 0) + $(number 76) * 12 + (y0 + $2) * $(number 48) + (x0 + $1) * 4))
    [ "$(od -An -tx1 -j $start -N 3 "$tmp/Xvfb_screen0" | tr -d ' \n')" = "$3" ] # blue, green, red
}
colors() { # WIDTH HEIGHT
    until_ok pixel 5 5 0000ff || fail "no red at the top left"
    until_ok pixel $(($1 - 5)) 5 00ff00 || fail "no green at the top right"
    until_ok pixel 5 $(($2 - 5)) ff0000 || fail "no blue at the bottom left"
    until_ok pixel $(($1 - 5)) $(($2 - 5)) 996633 || fail "wrong color at the bottom right"
}
logged() { tr -d '\r' < "$tmp/log" | grep -qx "$1"; }
heard() {
    logged "$1" && return
    # Wine sometimes holds back a message until the next one, so the mouse moves there and back.
    if [ "$backend" = windows ] && [ $((i % 10)) = 9 ]; then
        eval "$(xdotool getmouselocation --shell)"
        xdotool mousemove $((x0 + 30)) $((y0 + 30)) mousemove $X $Y
    fi
    return 1
}
expect() { until_ok heard "$1" || fail "no event '$1'"; }

x0=0 y0=0 # where the window is on the screen
if [ "$backend" = windows ]; then
    jwm -display "$DISPLAY" > "$tmp/jwm" 2>&1 & # Wine relies on a window manager
    pids+=($!)
fi
$RUNNER "$program" "$tmp/pasted" >> "$tmp/log" 2> "$tmp/errors" &
app=$!
pids+=($app)
patience=40 # a busy computer can take long to start Wine
expect "resize $width $height"
expect shown
patience=8
frames=$(tr -d '\r' < "$tmp/log" | sed -n 's/^frames //p' | head -1) # whether they stay on the GPU
if [ "$backend" = windows ]; then
    sleep 0.2 # it may still be moving
    eval "$(xdotool search --name "gesso test" getwindowgeometry --shell | grep -E '^[XY]=[0-9]+$')"
    x0=$X y0=$Y
    xdotool mousemove 630 470 # not on what is looked at below
fi
colors $width $height
[ "$backend" = x11 ] && xdotool search --name "gesso test" windowfocus # which nobody else does there
expect focus

xdotool mousemove $((x0 + 50)) $((y0 + 60))
expect "move 50 60"
xdotool mousemove $((x0 + 100)) $((y0 + 70)) click 1 click 3
expect "button_down 0 100 70"
expect "button_up 0 100 70"
expect "button_up 2 100 70"
xdotool click 5 click 4
expect "scroll 0 1"
expect "scroll 0 -1"
xdotool keydown a sleep 0.8 keyup a key Escape
expect "key_down 30"
expect "key_up 30"
expect "key_up 1"
if [ "$backend" = windows ]; then # which has its own numbers for these
    xdotool key Left key Shift_R
    expect "key_up 105"
    expect "key_up 54"
    for last in Shift_L Shift_R; do # both at once, for which there is only one message at the end
        : > "$tmp/log"
        first=Shift_R; [ $last = Shift_R ] && first=Shift_L
        xdotool keydown Shift_L keydown Shift_R keyup $first keyup $last
        expect "key_up 42"
        expect "key_up 54"
    done
    xdotool keydown a sleep 0.8 keyup a # for what follows
fi
[ "$(grep -c 'key_down 30' "$tmp/log")" = 1 ] || fail "a key that is held is pressed again"
expect "key_repeat 30"
[ "$(grep -c 'text a' "$tmp/log")" -gt 2 ] || fail "a key that is held is not typed again"

if [ "$backend" != wayland ]; then # where the window covers everything
    xdotool mousemove $((x0 + 600)) $((y0 + 440))
    expect leave
    : > "$tmp/log"
    # Wine tells nothing if the pointer comes back to the same place.
    [ "$backend" = windows ] && { xdotool mousemove $((x0 + 90)) $((y0 + 70)); sleep 0.1; }
    xdotool mousemove $((x0 + 100)) $((y0 + 70)) # also if it comes back to the same place
    expect "move 100 70"
    xdotool mousedown 1 mousemove $((x0 + 600)) $((y0 + 440))
    sleep 0.2
    logged leave && fail "the pointer leaves while a button is down"
    xdotool mouseup 1
    expect leave
    xdotool mousemove $((x0 + 100)) $((y0 + 70))
fi

# types KEYS... EXPECTED: keys by their numbers in X11, held together
types() {
    local keys=("${@:1:$#-1}") i
    : > "$tmp/log" # the program appends to it
    for ((i = 0; i < ${#keys[@]}; i++)); do xdotool keydown "${keys[i]}"; done
    for ((i--; i >= 0; i--)); do xdotool keyup "${keys[i]}"; done
    expect "key_up $((keys[0] - 8))"
    [ "$(tr -d '\r' < "$tmp/log" | sed -n 's/^text //p')" = "${*: -1}" ] || fail "keys ${keys[*]} did not type '${*: -1}'"
}
shift=50 control=37 alt=64 alt_gr=108 caps_lock=66
types 38 a
types $shift 38 A
types $control 54 ""
types $alt 38 ""
types 36 "" # Enter
# shortcut KEY CHARACTER: what the key means together with Control
shortcut() {
    : > "$tmp/log"
    xdotool keydown $control key "$1" keyup $control
    expect "key_up $(($1 - 8))"
    logged "shortcut $(printf %d "'$2")" || fail "Control and key $1 is not the shortcut $2"
}
shortcut 54 c
[ "$backend" = wayland ] || shortcut 20 - # US
if [ "$backend" != windows ]; then
    [ "$backend" = x11 ] && { setxkbmap de || fail "setxkbmap"; } # while the window is open
    types 29 z
    types 48 ä
    types $shift 48 Ä
    types $alt_gr 24 @
    types $caps_lock ""
    types 48 Ä
    types $caps_lock ""
    types 49 "" # a dead ^
    types 26 ê
    shortcut 29 z
    shortcut 61 -
fi
if [ "$backend" = x11 ]; then
    setxkbmap ru
    types 54 с # not a Latin c
    shortcut 54 c
    shortcut 60 .
    setxkbmap -layout ru,us -variant ,dvorak
    shortcut 31 c
    shortcut 54 j
    setxkbmap fr
    shortcut 24 a
    setxkbmap de
fi

# The clipboard, together with a program of others. copied writes what they get, copy FILE is
# the other direction. Wine passes on what is on the clipboard of the X server,
# but Wine 11 only does so once the X server tells it anything, such as
# that the keyboard layout has been set.
if [ "$backend" = wayland ]; then
    copied() { timeout 5 wl-paste --no-newline; }
    copy() { wl-copy --type 'text/plain;charset=utf-8' < "$1" > "$tmp/wl-copy" 2>&1; }
else
    copied() {
        [ "$backend" = windows ] && { setxkbmap us; sleep 0.1; }
        timeout 5 xclip -o -selection clipboard -t UTF8_STRING
    }
    copy() { xclip -i -selection clipboard -t UTF8_STRING "$1" > "$tmp/xclip" 2>&1; }
fi
press() {
    : > "$tmp/log"
    xdotool key "$1"
    # On Wayland, wl-copy and wl-paste open a window for a moment, which may get the key instead.
    for ((n = 0; n < 7; n++)); do
        [ "$backend" = wayland ] || break
        for ((i = 0; i < 20; i++)); do heard "key_up $(($1 - 8))" && return; sleep 0.05; done
        xdotool key "$1"
    done
    expect "key_up $(($1 - 8))"
}
gets() { copied > "$tmp/copied" 2> "$tmp/copied-errors"; cmp -s "$1" "$tmp/copied"; }
pastes() { press 73; expect pasted; cmp -s "$1" "$tmp/pasted"; }
printf 'Grüße, 1 €\nund 😀' > "$tmp/short"
seq -f 'Zeile %.0f: ä€' 1 160000 > "$tmp/long" # 3 MB, which X11 only passes in parts
printf 'von außen\n\n€\n' > "$tmp/other"
: > "$tmp/empty"
until_ok pastes "$tmp/empty" || fail "there is something on the clipboard at the start"
press 71 # copies the short text
[ "$backend" = windows ] && expect "lines end as on Windows" # which Wine hides from others
until_ok gets "$tmp/short" || fail "others do not get the text"
pastes "$tmp/short" || fail "it does not get its own text"
press 72
until_ok gets "$tmp/long" || fail "others do not get the long text"
pastes "$tmp/long" || fail "it does not get its own long text"
if [ "$backend" = wayland ]; then # somebody stops reading in the middle
    copied 2> /dev/null | head -c 10 > "$tmp/copied"
    until_ok gets "$tmp/long" || fail "a program that stops reading disturbs the clipboard"
fi
sed 's/$/\r/' "$tmp/other" > "$tmp/other-lines" # as on Windows
# Wine misses that there is a new text if the window reads the clipboard at that moment.
passes() { copy "$1"; [ "$backend" = windows ] && sleep 0.2; pastes "$2"; }
until_ok passes "$tmp/other-lines" "$tmp/other" || fail "it does not get the text of others"
until_ok passes "$tmp/long" "$tmp/long" || fail "it does not get the long text of others"
press 71 # and back again
until_ok gets "$tmp/short" || fail "others do not get the text the second time"
if [ "$backend" = x11 ]; then
    # Somebody asks for the text and is gone before the answer.
    for key in 71 72; do
        press $key
        kill -STOP $app
        xclip -o -selection clipboard > /dev/null 2>&1 & asks=$!
        sleep 0.2
        kill -KILL $asks; wait $asks 2> /dev/null
        kill -CONT $app
        until_ok gets "$tmp/$([ $key = 71 ] && echo short || echo long)" || fail "a program that is gone disturbs the clipboard"
    done
    # Somebody has the clipboard but does not answer.
    xclip -quiet -i -selection clipboard "$tmp/other" > /dev/null 2>&1 & silent=$!
    pids+=($silent)
    until_ok pastes "$tmp/other" || fail "it does not get the text of a program in the foreground"
    kill -STOP $silent
    pastes "$tmp/empty" || fail "it gets text from a program that does not answer"
    kill -CONT $silent
    until_ok pastes "$tmp/other" || fail "it does not get the text once the program answers again"
    kill $silent; wait $silent 2> /dev/null
    until_ok pastes "$tmp/empty" || fail "it gets the text of a program that is gone"
fi

press 76
expect cursors
if [ "$backend" != wayland ]; then
    titled() { xdotool search --name "gesso test later" > /dev/null; }
    until_ok titled || fail "it has not changed its title"
fi
press 95
expect woken
xdotool key 96 # whose release goes to the second window
if [ "$backend" = wayland ]; then expect "windows 1"; else expect "windows 2"; fi # there it hides the first one
sleep 0.2
[ "$backend" = x11 ] && xdotool search --name "gesso test" windowfocus

if [ "$backend" = windows ]; then # for the others there are method.sh and method_x11.sh
    press 67
    expect "object 0 12 0"
    press 69
    expect "composition 日ほ 6" # Wine puts the cursor at the end
    expect "composition  -1"
    expect "text 日本"
    press 70
    press 69
    expect "text 日本"
    press 70
fi

# Several renderers in one window
for key in "74 563412" "75 214365"; do
    press ${key% *}
    expect shown
    until_ok pixel 25 25 ${key#* } || fail "the screen does not show what the last renderer draws"
    colors $width $height
done

if [ "$backend" != wayland ]; then # for which method.sh does this
    press 68
    xdotool search --name "gesso test" windowsize 400 300
    expect "resize 400 300"
    colors 400 300
    [ "$backend" = x11 ] && { jwm -display "$DISPLAY" > "$tmp/jwm" 2>&1 & pids+=($!); }
    asks() { # only once if it works, since the second time closes the window
        xdotool search --name "gesso test" windowquit
        for ((n = 0; n < 40; n++)); do logged "asks to close" && return; sleep 0.05; done
        return 1
    } 2> /dev/null
    until_ok asks || fail "it does not ask before it closes"
    logged closed && fail "it closes although it asks"
    managed() { xdotool search --name "gesso test" windowquit; logged closed; } 2> /dev/null
    until_ok managed || fail "it does not close"
else
    kill "$weston" # the window must notice
    expect closed
fi
wait $app || fail "exit code $?"
# Mesa says this about cards that need another driver, whatever its log level is.
grep -qv "^pci id for fd " "$tmp/errors" && fail "it printed errors"
echo "window on $backend with the $GESSO_RENDERER renderer: ok, frames are $frames"
