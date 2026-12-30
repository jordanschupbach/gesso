#include "gpu/library.h"
#include <stdexcept>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace gesso::gpu {

void *find_function(const char *library, const char *name) {
#ifdef _WIN32
    // Only from the folder of the system: next to the program could be anything.
    HMODULE handle = LoadLibraryExA(library, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    void *function = handle ? reinterpret_cast<void *>(GetProcAddress(handle, name)) : nullptr;
#else
    void *handle = dlopen(library, RTLD_NOW | RTLD_LOCAL); // the same one each time
    void *function = handle ? dlsym(handle, name) : nullptr;
#endif
    if (!function) throw std::runtime_error(std::string("cannot load ") + (handle ? name : library));
    return function;
}

} // namespace gesso::gpu
