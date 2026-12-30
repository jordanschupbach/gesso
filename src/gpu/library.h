// The libraries of the graphics drivers, which are only looked for when needed.
#pragma once

namespace gesso::gpu {

// The address of a function. Throws std::runtime_error if the library or the
// function is not there. Libraries stay loaded for as long as the program runs.
void *find_function(const char *library, const char *name);

} // namespace gesso::gpu
