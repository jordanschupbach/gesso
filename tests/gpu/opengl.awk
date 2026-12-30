# Turns src/opengl/api.h into a program that compiles only if everything in it is
# as in the real headers of OpenGL and EGL.
BEGIN { print "#define EGL_NO_X11\n#include <EGL/egl.h>\n#include <EGL/eglext.h>\n#include <GL/glcorearb.h>\n#include \"opengl/api.h\"\n#include \"alike.h\"" }
/^namespace gesso::/ { api = $2; sub(/.*::/, "", api) }
/^constexpr / {
    real = $3; sub(/_$/, "", real) # one name would otherwise be that of a macro
    printf "static_assert((long long)gesso::%s::%s == (long long)%s_%s);\n", api, $3, toupper(api), real
    constants++
}
/^    X\([A-Z]/ {
    name = $1; gsub(/^X\(|,$/, "", name)
    printf "CHECK_FUNCTION(gesso::%s::Functions::%s, PFN%s%sPROC);\n", api, name, toupper(api), toupper(name)
    functions++
}
END { printf "// %d constants, %d functions\nint main() {}\n", constants, functions }
