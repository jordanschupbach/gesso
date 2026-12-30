# Turns src/vulkan/api.h into a program that compiles only if everything in it
# is as in the real headers of Vulkan.
BEGIN { print "#include <vulkan/vulkan.h>\n#include <cstddef>\n#include \"vulkan/api.h\"\n#include \"alike.h\"\nnamespace g = gesso::vk;" }
function same(a, b) { printf "static_assert(%s == %s);\n", a, b }
/^constexpr (Enum|Flags2?) [A-Z]/ { same("(long long)g::" $3, "(long long)VK_" $3); constants++ }
/^struct [A-Z][A-Za-z0-9]* \{/ {
    name = $2
    if (name == "Functions") next
    same("sizeof(g::" name ")", "sizeof(Vk" name ")"); structs++
    inside = 1
}
inside {
    line = $0
    sub(/\/\/.*/, "", line); sub(/^struct [A-Za-z0-9]* \{/, "", line); sub(/^\};|; *\};$/, "", line)
    n = split(line, part, ";")
    for (i = 1; i <= n; i++) {
        m = split(part[i], field, ",")
        for (k = 1; k <= m; k++) {
            f = field[k]
            sub(/=.*/, "", f); gsub(/\[[^]]*\]/, "", f); sub(/[ \t]+$/, "", f); sub(/.*[ *]/, "", f)
            if (f == "") continue
            same("offsetof(g::" name ", " f ")", "offsetof(Vk" name ", " f ")")
            same("sizeof(g::" name "::" f ")", "sizeof(Vk" name "::" f ")"); fields++
            if (f == "sType") {
                type = name; vendor = ""
                if (match(type, /(EXT|KHR)$/)) { vendor = "_" substr(type, RSTART); type = substr(type, 1, RSTART - 1) }
                gsub(/[A-Z]|[0-9]+/, "_&", type); sub(/^_/, "", type)
                same("g::" name "{}.sType", "VK_STRUCTURE_TYPE_" toupper(type) vendor)
            }
        }
    }
    if (/^\};/ || /^struct .*\};$/) inside = 0
}
# Functions: the same number of arguments, each of the same size, and the result.
/^    X\([A-Z][A-Za-z0-9]*, / { name = $1; sub(/^X\(/, "", name); sub(/,$/, "", name); print "CHECK_FUNCTION(g::Functions::" name ", PFN_vk" name ");"; functions++ }
END {
    same("offsetof(VkPhysicalDeviceProperties, limits) + 4", "offsetof(VkPhysicalDeviceProperties, limits.maxImageDimension2D)")
    printf "// %d constants, %d structures, %d fields, %d functions\nint main() {}\n", constants, structs, fields, functions
}
