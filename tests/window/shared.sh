#!/usr/bin/env bash
# Usage: shared.sh PROGRAM wayland|x11 vulkan|opengl
# Checks windows whose frames stay on the GPU: tests/window/shared.cpp. That needs a real GPU for
# the display server too, so for each of them weston runs without a screen, and for X11 Xwayland
# in it. GPUs other than that of the server must still work, in the other way.
set -u
program=$1 backend=$2 api=$3
drivers=/run/opengl-driver # where NixOS has them
export MESA_SHADER_CACHE_DISABLE=true EGL_LOG_LEVEL=fatal
export VK_INSTANCE_LAYERS=${VK_INSTANCE_LAYERS-VK_LAYER_KHRONOS_validation} # which prints to the log
if [ -d $drivers ]; then
    export LD_LIBRARY_PATH=$drivers/lib:${LD_LIBRARY_PATH:-} GBM_BACKENDS_PATH=$drivers/lib/gbm
    export VK_DRIVER_FILES=$(ls $drivers/share/vulkan/icd.d/*.json | grep -v /lvp | paste -sd:)
    vendors=$drivers/share/glvnd/egl_vendor.d
else vendors=/usr/share/glvnd/egl_vendor.d; fi

server() { # VENDOR: the display server uses this driver
    pids=() # not local, since finish() runs after this function
    tmp=$(mktemp -d) || exit 1
    finish() {
        kill "${pids[@]}" 2>/dev/null
        sleep 0.5
        kill -KILL "${pids[@]}" 2>/dev/null # those that are stuck
        wait 2>/dev/null
        rm -rf "$tmp"
    }
    trap finish EXIT
    fail() { echo "FAILED shared frames on $backend with $api, server with ${1##*/}: $2"; tail -n 5 "$tmp"/{weston,xwayland,errors,log} 2>/dev/null; exit 1; }
    # Tries for 8 seconds, or as many as patience says.
    until_ok() { local end=$((SECONDS + ${patience:-8})); while [ $SECONDS -lt $end ]; do "$@" && return; sleep 0.05; done; return 1; }
    export XDG_RUNTIME_DIR=$tmp
    unset DISPLAY WAYLAND_DISPLAY
    __EGL_VENDOR_LIBRARY_FILENAMES=$1 weston --backend=headless --renderer=gl --shell=kiosk --width=1920 --height=1080 --no-config \
        --idle-time=0 --debug --socket=test > "$tmp/weston" 2>&1 &
    weston=$!; pids+=($!)
    until_ok test -S "$tmp/test" || fail "$1" "weston does not start"
    grep -q 'GL renderer: .*llvmpipe' "$tmp/weston" && return # not a GPU
    export WAYLAND_DISPLAY=test
    if [ "$backend" = x11 ]; then
        __EGL_VENDOR_LIBRARY_FILENAMES=$1 Xwayland -displayfd 3 -geometry 1920x1080 -noreset 3> "$tmp/number" 2> "$tmp/xwayland" &
        pids+=($!)
        until_ok test -s "$tmp/number" || fail "$1" "Xwayland does not start"
        export DISPLAY=:$(cat "$tmp/number")
    fi
    mkfifo "$tmp/go"
    exec 4<> "$tmp/go"
    WAYLAND_DISPLAY=$([ "$backend" = wayland ] && echo test || echo not-there) "$program" "$api" "$tmp" < "$tmp/go" > "$tmp/log" 2> "$tmp/errors" &
    local app=$! seen=0 flips=("" flipped)
    pids+=($app)
    lines() { grep -E "^(shared|copied|done)" "$tmp/log"; }
    more() { [ "$(lines | wc -l)" -gt $seen ]; }
    looks_right() {
        rm -f "$tmp"/wayland-screenshot*
        (cd "$tmp" && WAYLAND_DISPLAY=test weston-screenshooter > /dev/null 2>&1)
        # With some drivers, weston's pictures are upside down. The first frame, by the CPU, shows that.
        for flip in "${flips[@]}"; do
            "$program" compare "$tmp/expected.png" "$tmp"/wayland-screenshot*.png $flip > "$tmp/compared" 2>&1 && flips=("$flip") && return
        done
        return 1
    }
    while true; do
        patience=40 until_ok more || fail "$1" "the program is stuck" # the CPU needs a while for large frames if others use it too
        seen=$((seen + 1))
        [ "$(lines | sed -n ${seen}p)" = done ] && break
        until_ok looks_right || fail "$1" "the screen is wrong: $(cat "$tmp/compared")"
        echo "$backend, $api, server with ${1##*/}: $(lines | sed -n ${seen}p), $(cat "$tmp/compared")"
        # Another size in the middle of it
        [ "$backend" = x11 ] && xdotool search --name "gesso shared" windowsize $((700 + seen * 100)) $((500 + seen * 50))
        echo >&4
    done
    wait $app || fail "$1" "exit code $?"
    ! grep -qE 'VUID|Validation Error' "$tmp/log" || fail "$1" "wrong use of Vulkan: $(grep -m 3 VUID "$tmp/log")"
    grep -q "^shared.* display$" "$tmp/log" || fail "$1" "the GPU of the display does not share its frames"
}
failed=0 running=()
for vendor in $vendors/*.json; do (server "$vendor") & running+=($!); done
for p in "${running[@]}"; do wait $p || failed=1; done
exit $failed
