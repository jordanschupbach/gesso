// The small part of OpenGL 3.3 and EGL 1.5 that gesso uses, so that it does not
// need their headers. Names are those of the headers without GL_, gl, EGL_ or egl.
// `make test-opengl` compares everything here with the real headers.
#pragma once
#include <cstddef>
#include <cstdint>

namespace gesso::egl {

using Handle = void *; // a display, a device or a context
using Function = void (*)();

constexpr int NONE = 0x3038;
constexpr int CONTEXT_MAJOR_VERSION = 0x3098;
constexpr int CONTEXT_MINOR_VERSION = 0x30FB;
constexpr int CONTEXT_OPENGL_PROFILE_MASK = 0x30FD;
constexpr int CONTEXT_OPENGL_CORE_PROFILE_BIT = 1;
constexpr int OPENGL_API = 0x30A2;
constexpr int DRAW = 0x3059;
constexpr int READ = 0x305A;
constexpr int PLATFORM_DEVICE_EXT = 0x313F;
constexpr int DRM_DEVICE_FILE_EXT = 0x3233;
constexpr int DRM_RENDER_NODE_FILE_EXT = 0x3377;
constexpr int EXTENSIONS = 0x3055;
constexpr int GL_TEXTURE_2D_ = 0x30B1;

// X(name, result, arguments)
#define GESSO_EGL_FUNCTIONS(X)                                                    \
    X(QueryDevicesEXT, unsigned, (int, void **, int *))                           \
    X(QueryDeviceStringEXT, const char *, (void *, int))                          \
    X(GetPlatformDisplay, void *, (unsigned, void *, const std::intptr_t *))      \
    X(Initialize, unsigned, (void *, int *, int *))                               \
    X(BindAPI, unsigned, (unsigned))                                              \
    X(QueryAPI, unsigned, ())                                                     \
    X(CreateContext, void *, (void *, void *, void *, const int *))               \
    X(DestroyContext, unsigned, (void *, void *))                                 \
    X(MakeCurrent, unsigned, (void *, void *, void *, void *))                    \
    X(GetCurrentContext, void *, ())                                              \
    X(GetCurrentDisplay, void *, ())                                              \
    X(GetCurrentSurface, void *, (int))                                           \
    X(QueryString, const char *, (void *, int))                                   \
    X(CreateImage, void *, (void *, void *, unsigned, void *, const std::intptr_t *)) \
    X(DestroyImage, unsigned, (void *, void *))

// Those of an extension. They are null if there is none like that.
#define GESSO_EGL_SHARING_FUNCTIONS(X)                                            \
    X(ExportDMABUFImageQueryMESA, unsigned, (void *, void *, int *, int *, std::uint64_t *)) \
    X(ExportDMABUFImageMESA, unsigned, (void *, void *, int *, int *, int *))

struct Functions {
#define X(name, result, arguments) result(*name) arguments;
    GESSO_EGL_FUNCTIONS(X)
    GESSO_EGL_SHARING_FUNCTIONS(X)
#undef X
};

} // namespace gesso::egl

namespace gesso::gl {

constexpr unsigned COLOR_BUFFER_BIT = 0x4000;
constexpr unsigned TRIANGLES = 4;
constexpr unsigned ONE = 1;
constexpr unsigned ONE_MINUS_SRC_ALPHA = 0x0303;
constexpr unsigned ONE_MINUS_SRC1_ALPHA = 0x88FB;
constexpr unsigned DITHER = 0x0BD0;
constexpr unsigned BLEND = 0x0BE2;
constexpr unsigned SCISSOR_TEST = 0x0C11;
constexpr unsigned MAX_TEXTURE_SIZE = 0x0D33;
constexpr unsigned TEXTURE_2D = 0x0DE1;
constexpr unsigned UNSIGNED_BYTE = 0x1401;
constexpr unsigned RGBA = 0x1908;
constexpr unsigned RENDERER = 0x1F01;
constexpr unsigned RGBA8 = 0x8058;
constexpr unsigned BGRA = 0x80E1;
constexpr unsigned R32UI = 0x8236;
constexpr unsigned RG32UI = 0x823C;
constexpr unsigned TEXTURE0 = 0x84C0;
constexpr unsigned RGBA32F = 0x8814;
constexpr unsigned TEXTURE_MAX_LEVEL = 0x813D;
constexpr unsigned STREAM_DRAW = 0x88E0;
constexpr unsigned STATIC_DRAW = 0x88E4;
constexpr unsigned FRAGMENT_SHADER = 0x8B30;
constexpr unsigned VERTEX_SHADER = 0x8B31;
constexpr unsigned COMPILE_STATUS = 0x8B81;
constexpr unsigned LINK_STATUS = 0x8B82;
constexpr unsigned TEXTURE_BUFFER = 0x8C2A;
constexpr unsigned MAX_TEXTURE_BUFFER_SIZE = 0x8C2B;
constexpr unsigned FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr unsigned COLOR_ATTACHMENT0 = 0x8CE0;
constexpr unsigned FRAMEBUFFER = 0x8D40;
constexpr unsigned RGBA32UI = 0x8D70;

#define GESSO_GL_FUNCTIONS(X)                                                                         \
    X(GetError, unsigned, ())                                                                         \
    X(Finish, void, ())                                                                               \
    X(GetString, const unsigned char *, (unsigned))                                                   \
    X(GetIntegerv, void, (unsigned, int *))                                                           \
    X(Enable, void, (unsigned))                                                                       \
    X(Disable, void, (unsigned))                                                                      \
    X(BlendFunc, void, (unsigned, unsigned))                                                          \
    X(Viewport, void, (int, int, int, int))                                                           \
    X(Scissor, void, (int, int, int, int))                                                            \
    X(ClearColor, void, (float, float, float, float))                                                 \
    X(Clear, void, (unsigned))                                                                        \
    X(DrawArrays, void, (unsigned, int, int))                                                         \
    X(ReadPixels, void, (int, int, int, int, unsigned, unsigned, void *))                             \
    X(GenTextures, void, (int, unsigned *))                                                           \
    X(DeleteTextures, void, (int, const unsigned *))                                                  \
    X(BindTexture, void, (unsigned, unsigned))                                                        \
    X(ActiveTexture, void, (unsigned))                                                                \
    X(TexImage2D, void, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))        \
    X(TexSubImage2D, void, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *))     \
    X(TexParameteri, void, (unsigned, unsigned, int))                                                 \
    X(TexBuffer, void, (unsigned, unsigned, unsigned))                                                \
    X(GenBuffers, void, (int, unsigned *))                                                            \
    X(BindBuffer, void, (unsigned, unsigned))                                                         \
    X(BufferData, void, (unsigned, std::ptrdiff_t, const void *, unsigned))                           \
    X(BufferSubData, void, (unsigned, std::ptrdiff_t, std::ptrdiff_t, const void *))                  \
    X(GenFramebuffers, void, (int, unsigned *))                                                       \
    X(DeleteFramebuffers, void, (int, const unsigned *))                                              \
    X(BindFramebuffer, void, (unsigned, unsigned))                                                    \
    X(FramebufferTexture2D, void, (unsigned, unsigned, unsigned, unsigned, int))                      \
    X(CheckFramebufferStatus, unsigned, (unsigned))                                                   \
    X(GenVertexArrays, void, (int, unsigned *))                                                       \
    X(BindVertexArray, void, (unsigned))                                                              \
    X(CreateShader, unsigned, (unsigned))                                                             \
    X(ShaderSource, void, (unsigned, int, const char *const *, const int *))                          \
    X(CompileShader, void, (unsigned))                                                                \
    X(GetShaderiv, void, (unsigned, unsigned, int *))                                                 \
    X(GetShaderInfoLog, void, (unsigned, int, int *, char *))                                         \
    X(DeleteShader, void, (unsigned))                                                                 \
    X(CreateProgram, unsigned, ())                                                                    \
    X(AttachShader, void, (unsigned, unsigned))                                                       \
    X(LinkProgram, void, (unsigned))                                                                  \
    X(GetProgramiv, void, (unsigned, unsigned, int *))                                                \
    X(GetProgramInfoLog, void, (unsigned, int, int *, char *))                                        \
    X(UseProgram, void, (unsigned))                                                                   \
    X(GetUniformLocation, int, (unsigned, const char *))                                              \
    X(Uniform1i, void, (int, int))                                                                    \
    X(Uniform2f, void, (int, float, float))

struct Functions {
#define X(name, result, arguments) result(*name) arguments;
    GESSO_GL_FUNCTIONS(X)
#undef X
};

} // namespace gesso::gl
