#!/usr/bin/env bash
# Usage: run.sh PROGRAM vulkan|opengl|direct3d software|gpu,
# run.sh headers vulkan|opengl,
# or run.sh shaders
# The environment comes from flake.nix: the real headers, and for "software"
# drivers that run on the CPU.
set -u
RUNNER=${RUNNER:-} # what runs the program, if it is not for this system
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAILED $*"; exit 1; }

case $1 in
headers)
    awk -f "tests/gpu/$2.awk" "src/$2/api.h" > "$tmp/check.cpp"
    g++ -std=c++20 -Isrc -Itests/gpu -I"${GESSO_GPU_HEADERS:?}" -fsyntax-only "$tmp/check.cpp" 2> "$tmp/errors" ||
        { grep -E 'error|note' "$tmp/errors" | head -20; fail "src/$2/api.h differs from the real headers"; }
    echo "src/$2/api.h: ok, $(sed -n 's|^// \([0-9].*\)|\1|p' "$tmp/check.cpp")" ;;
shaders)
    make -s shaders SHADERS_TO="$tmp" > "$tmp/log" || { cat "$tmp/log"; fail "the shaders do not compile"; }
    for api in vulkan opengl direct3d; do
        cmp "$tmp/$api/shaders.h" src/$api/shaders.h || fail "src/$api/shaders.h is old: run make shaders"
    done
    echo "shaders: ok" ;;
*)
    names=()
    if [ "$3" = software ]; then
        export VK_DRIVER_FILES=${GESSO_VULKAN_SOFTWARE:?} __EGL_VENDOR_LIBRARY_FILENAMES=${GESSO_OPENGL_SOFTWARE:?}
        export MESA_SHADER_CACHE_DISABLE=true # it complains if there is no home
        names=(llvmpipe)
    fi
    # Drivers leak a little when they start. For Vulkan, the layer reports what is
    # not destroyed here.
    export ASAN_OPTIONS=detect_leaks=0
    export VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation VK_KHRONOS_VALIDATION_VALIDATE_SYNC=1
    export MESA_DEBUG=1 # reports wrong use of OpenGL
    export EGL_LOG_LEVEL=fatal # Mesa warns about cards that need another driver
    if [ "$2" = direct3d ]; then
        # Wine wants a display even though nothing is shown, and gives GPUs names of its own.
        # So each one is tested by letting the Vulkan below see only its driver.
        Xvfb -displayfd 3 -nolisten tcp 3> "$tmp/display" 2> /dev/null &
        trap "kill $!; rm -rf \"$tmp\"" EXIT
        for ((i = 0; i < 100; i++)); do [ -s "$tmp/display" ] && break; sleep 0.05; done
        DISPLAY=:$(cat "$tmp/display")
        export DISPLAY
        names=()
        drivers=("${GESSO_VULKAN_SOFTWARE:?}")
        [ "$3" = gpu ] && drivers=(/run/opengl-driver/share/vulkan/icd.d/{nvidia,radeon,intel}_icd*.json /usr/share/vulkan/icd.d/{nvidia,radeon,intel}_icd*.json)
        for driver in "${drivers[@]}"; do
            [ -e "$driver" ] || continue
            echo "-- $(basename "$driver")"
            VK_DRIVER_FILES=$driver timeout 60 $RUNNER "$1" direct3d || { status=$?; echo "exit code $status"; }
        done > "$tmp/log" 2>&1
        ! grep -q "^exit code" "$tmp/log"
    else
        $RUNNER "$1" "$2" "${names[@]}" > "$tmp/log" 2>&1
    fi
    status=$?
    cat "$tmp/log"
    [ $status = 0 ] || fail "$2 on $3: exit code $status"
    ! grep -qiE 'validation|VUID|SYNC-|Mesa: .*error' "$tmp/log" || fail "$2 on $3: wrong use of the driver"
    echo "$2 on $3: ok" ;;
esac
