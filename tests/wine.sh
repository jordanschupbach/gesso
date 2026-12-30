#!/usr/bin/env bash
# Runs a Windows program on Linux: wine.sh PROGRAM.exe [ARGUMENTS...]
# With --prepare, it makes build/wine instead: the folder that Wine needs, which takes
# a while. Each program gets a small copy, so that several can run on different displays.
set -u
export WINEDEBUG=-all
# No questions about parts that are not needed, and no driver for game controllers: Wine's own
# service sometimes crashes while it starts that, and says so among the errors of the program.
export WINEDLLOVERRIDES="mscoree,mshtml,winemenubuilder.exe,winebus.sys="
if [ "$1" = --prepare ]; then
    export WINEPREFIX=$PWD/build/wine HOME=$PWD/build/wine XDG_CACHE_HOME=$PWD/build/wine
    rm -rf "$WINEPREFIX"
    mkdir -p "$WINEPREFIX"
    # Without a debugger, a program that crashes ends at once.
    DISPLAY='' timeout 100 wine wineboot --init > "$WINEPREFIX/log" 2>&1 &&
        DISPLAY='' timeout 20 wine reg delete 'HKLM\Software\Microsoft\Windows NT\CurrentVersion\AeDebug' /v Debugger /f >> "$WINEPREFIX/log" 2>&1 &&
        wineserver -w && exit 0
    cat "$WINEPREFIX/log"
    exit 1
fi
WINEPREFIX=$(mktemp -d)
export WINEPREFIX HOME=$WINEPREFIX XDG_CACHE_HOME=$WINEPREFIX # nothing gets into the real home
trap 'wineserver -k; rm -rf "$WINEPREFIX"' EXIT
trap 'exit 143' INT TERM
cp build/wine/*.reg build/wine/.update-timestamp "$WINEPREFIX"
cp -r build/wine/dosdevices "$WINEPREFIX"
ln -s "$PWD/build/wine/drive_c" "$WINEPREFIX/drive_c"
wine "$@" &
wait $!
