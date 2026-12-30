// The OpenGL backend, for GPUs without Vulkan 1.3. It needs OpenGL 3.3, and EGL to
// use a GPU without a window.
//
// It draws the tiles of src/gpu/tiles.h, which the shaders read from buffer
// textures. The first row of the target is the top one: OpenGL has it at the
// bottom, but nothing here depends on that. src/vulkan/renderer.cpp explains how
// frames get to windows.
#include "gesso_window.h"
#include "gpu/library.h"
#include "gpu/tiles.h"
#include "opengl/api.h"
#include "opengl/shaders.h"
#include "window/shared.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace gesso {
namespace gl {
namespace {

// Loaded once; all devices share the functions.
struct Library {
    egl::Functions egl = {};
    Functions gl = {};

    Library() {
        auto get = reinterpret_cast<egl::Function (*)(const char *)>(gpu::find_function("libEGL.so.1", "eglGetProcAddress"));
        auto need = [&](const char *name) {
            egl::Function function = get(name);
            if (!function) throw std::runtime_error(std::string("OpenGL: the function ") + name + " is missing");
            return function;
        };
#define X(name, result, arguments) egl.name = reinterpret_cast<result(*) arguments>(need("egl" #name));
        GESSO_EGL_FUNCTIONS(X)
#undef X
#define X(name, result, arguments) egl.name = reinterpret_cast<result(*) arguments>(get("egl" #name));
        GESSO_EGL_SHARING_FUNCTIONS(X)
#undef X
#define X(name, result, arguments) gl.name = reinterpret_cast<result(*) arguments>(need("gl" #name));
        GESSO_GL_FUNCTIONS(X)
#undef X
    }

    static const Library &get() {
        static const Library library;
        return library;
    }

    std::vector<egl::Handle> devices() const {
        int count = 0;
        egl.QueryDevicesEXT(0, nullptr, &count);
        std::vector<egl::Handle> result(static_cast<std::size_t>(count));
        if (count) egl.QueryDevicesEXT(count, result.data(), &count);
        return result;
    }
};

// A context without a window.
class Context {
public:
    // Throws if the device does not have OpenGL 3.3.
    explicit Context(egl::Handle device) : device_(device) {
        // The display is the same object for everybody who uses this device in the
        // program, so it must stay open.
        display_ = egl_.GetPlatformDisplay(egl::PLATFORM_DEVICE_EXT, device, nullptr);
        if (!display_ || !egl_.Initialize(display_, nullptr, nullptr)) throw std::runtime_error("OpenGL: cannot open the device");
        unsigned api = egl_.QueryAPI();
        egl_.BindAPI(egl::OPENGL_API);
        const int wishes[] = {egl::CONTEXT_MAJOR_VERSION, 3, egl::CONTEXT_MINOR_VERSION, 3,
                              egl::CONTEXT_OPENGL_PROFILE_MASK, egl::CONTEXT_OPENGL_CORE_PROFILE_BIT, egl::NONE};
        context_ = egl_.CreateContext(display_, nullptr, nullptr, wishes);
        egl_.BindAPI(api);
        if (!context_) throw std::runtime_error("OpenGL: the device does not have version 3.3");
    }
    ~Context() { egl_.DestroyContext(display_, context_); } // with everything in it
    Context(const Context &) = delete;
    Context &operator=(const Context &) = delete;

    // While this exists, the context is the current one of the thread. Afterwards,
    // it is again the one that the program had.
    class Use {
    public:
        explicit Use(const Context &c) : egl_(c.egl_), own_(c.display_), api_(egl_.QueryAPI()) {
            egl_.BindAPI(egl::OPENGL_API);
            display_ = egl_.GetCurrentDisplay();
            context_ = egl_.GetCurrentContext();
            draw_ = egl_.GetCurrentSurface(egl::DRAW);
            read_ = egl_.GetCurrentSurface(egl::READ);
            if (egl_.MakeCurrent(own_, nullptr, nullptr, c.context_)) return;
            egl_.BindAPI(api_);
            throw std::runtime_error("OpenGL: cannot use the device");
        }
        ~Use() {
            if (context_) egl_.MakeCurrent(display_, draw_, read_, context_);
            else egl_.MakeCurrent(own_, nullptr, nullptr, nullptr);
            egl_.BindAPI(api_);
        }
        Use(const Use &) = delete;
        Use &operator=(const Use &) = delete;

    private:
        const egl::Functions &egl_;
        egl::Handle own_, display_, context_, draw_, read_;
        unsigned api_;
    };

    std::string device_name() const {
        Use use(*this);
        auto *name = reinterpret_cast<const char *>(Library::get().gl.GetString(RENDERER));
        return name ? name : "";
    }

    // Whether the device is the one with this number in /dev/dri.
    bool is_device(std::uint64_t number) const {
        for (int kind : {egl::DRM_RENDER_NODE_FILE_EXT, egl::DRM_DEVICE_FILE_EXT})
            if (number && window::device_number(egl_.QueryDeviceStringEXT(device_, kind)) == number) return true;
        return false;
    }

    // Lets other programs use a texture. The context must be in use.
    std::shared_ptr<window::SharedImage> share(unsigned texture, const std::vector<std::uint64_t> &modifiers) const {
        const char *extensions = egl_.QueryString(display_, egl::EXTENSIONS);
        if (!extensions || !std::strstr(extensions, "EGL_MESA_image_dma_buf_export") || !egl_.ExportDMABUFImageQueryMESA || !egl_.ExportDMABUFImageMESA)
            return nullptr;
        egl::Handle handle = egl_.CreateImage(display_, context_, egl::GL_TEXTURE_2D_, reinterpret_cast<void *>(std::uintptr_t{texture}), nullptr);
        if (!handle) return nullptr;
        int format = 0, count = 0, files[4] = {-1, -1, -1, -1}, strides[4] = {}, offsets[4] = {};
        auto image = std::make_shared<window::SharedImage>();
        if (egl_.ExportDMABUFImageQueryMESA(display_, handle, &format, &count, nullptr) && format == 0x34324241 && count >= 1 && count <= 4) { // AB24
            std::uint64_t modifier[4] = {};
            egl_.ExportDMABUFImageQueryMESA(display_, handle, &format, &count, modifier);
            image->modifier = modifier[0];
            if (std::find(modifiers.begin(), modifiers.end(), modifier[0]) != modifiers.end() &&
                egl_.ExportDMABUFImageMESA(display_, handle, files, strides, offsets))
                for (int i = 0; i < count; i++) // a plane without a file is in the first one
                    image->planes.push_back({files[i] < 0 ? files[0] : files[i], static_cast<std::uint32_t>(offsets[i]), static_cast<std::uint32_t>(strides[i])});
        }
        egl_.DestroyImage(display_, handle);
        return image->planes.empty() || image->planes[0].file < 0 ? nullptr : image;
    }

private:
    const egl::Functions &egl_ = Library::get().egl;
    egl::Handle device_, display_, context_;
};

bool is_software(const std::string &name) {
    return name.find("llvmpipe") != name.npos || name.find("softpipe") != name.npos;
}

// Calls found(context, name) for each device that works, until it returns true.
template <class Found> void find_device(Found found) {
    const Library &library = Library::get();
    std::vector<std::string> cards;
    for (egl::Handle device : library.devices()) {
        // Each driver lists all cards, also those of other drivers. If one works, asking
        // the next driver for the same card only makes it print warnings.
        const char *file = library.egl.QueryDeviceStringEXT(device, egl::DRM_DEVICE_FILE_EXT);
        std::string card = file ? file : ""; // without one, it runs on the CPU
        if (!card.empty() && std::find(cards.begin(), cards.end(), card) != cards.end()) continue;
        std::unique_ptr<Context> context;
        try {
            context = std::make_unique<Context>(device);
        } catch (const std::runtime_error &) {
            continue; // there are also devices that this user may not open
        }
        cards.push_back(card);
        std::string name = context->device_name();
        if (found(context, name)) return;
    }
}

class OpenGLRenderer : public Renderer, private window::FrameSource {
public:
    // On the first device with this name or, if there is a number, on the one that has it.
    explicit OpenGLRenderer(const std::string &device, std::uint64_t number = 0) {
        find_device([&](std::unique_ptr<Context> &context, const std::string &name) {
            if (number ? !context->is_device(number) : device.empty() ? is_software(name) : name.find(device) == name.npos) return false;
            context_ = std::move(context);
            device_ = name;
            return true;
        });
        if (!context_) throw std::runtime_error("OpenGL: no GPU with OpenGL 3.3" + (device.empty() ? "" : " has the name " + device));
        Context::Use use(*context_);
        set_up();
        check("setting up");
    }

    std::string name() const override { return "OpenGL on " + device_; }

    void render(const Scene &scene, Image &onto) override {
        if (onto.pixels.empty()) return;
        Context::Use use(*context_);
        need_target(onto.width, onto.height);
        draw(scene, target_, nullptr, &onto);
        read(target_, onto.pixels.data(), RGBA);
    }

    void show(const Scene &scene, Color background, Window &window) override {
        shown_ = {&scene, background};
        if (window::present_shared(window, *this)) return;
        window.present([&](std::uint32_t *to, bool bgra) {
            Context::Use use(*context_);
            need_target(window.frame().width, window.frame().height);
            draw(scene, target_, &background, nullptr);
            read(target_, to, bgra ? BGRA : RGBA);
        });
    }

private:
    void check(const char *what) {
        if (unsigned error = gl_.GetError())
            throw std::runtime_error(std::string("OpenGL: ") + what + " failed with error " + std::to_string(error));
    }

    unsigned shader(unsigned kind, const char *source) {
        unsigned id = gl_.CreateShader(kind);
        gl_.ShaderSource(id, 1, &source, nullptr);
        gl_.CompileShader(id);
        int ok = 0;
        gl_.GetShaderiv(id, COMPILE_STATUS, &ok);
        if (ok) return id;
        char log[1000] = "";
        gl_.GetShaderInfoLog(id, sizeof log, nullptr, log);
        throw std::runtime_error(std::string("OpenGL: a shader does not compile: ") + log);
    }

    // The context is only for this renderer, so most of its state never changes.
    void set_up() {
        unsigned vertex = shader(VERTEX_SHADER, scene_vert), fragment = shader(FRAGMENT_SHADER, scene_frag);
        unsigned program = gl_.CreateProgram();
        gl_.AttachShader(program, vertex);
        gl_.AttachShader(program, fragment);
        gl_.LinkProgram(program);
        gl_.DeleteShader(vertex);
        gl_.DeleteShader(fragment);
        int ok = 0;
        gl_.GetProgramiv(program, LINK_STATUS, &ok);
        if (!ok) {
            char log[1000] = "";
            gl_.GetProgramInfoLog(program, sizeof log, nullptr, log);
            throw std::runtime_error(std::string("OpenGL: the shaders do not fit together: ") + log);
        }
        gl_.UseProgram(program);
        canvas_ = gl_.GetUniformLocation(program, "canvas");
        origin_ = gl_.GetUniformLocation(program, "origin");
        bgra_ = gl_.GetUniformLocation(program, "bgra");

        const char *names[] = {"tiles", "edges", "shapes", "data", "kept"};
        gl_.GenBuffers(5, buffers_);
        gl_.GenTextures(5, textures_);
        for (int i = 0; i < 5; i++) gl_.Uniform1i(gl_.GetUniformLocation(program, names[i]), i);

        unsigned vertices = 0; // there are none, but this has to exist
        gl_.GenVertexArrays(1, &vertices);
        gl_.BindVertexArray(vertices);
        gl_.Uniform1i(gl_.GetUniformLocation(program, "layer"), 6);
        gl_.Enable(BLEND);
        gl_.Enable(SCISSOR_TEST);
        gl_.Disable(DITHER);
        gl_.GetIntegerv(MAX_TEXTURE_SIZE, &max_size_);
        gl_.GetIntegerv(MAX_TEXTURE_BUFFER_SIZE, &max_texels_);
        tiler_.limit_kept(static_cast<std::uint32_t>(std::min(max_texels_, 1 << 26)));
    }

    struct Target {
        unsigned texture = 0, framebuffer = 0;
        int width = 0, height = 0;
        bool bgra = false; // red and blue are swapped
    };

    void need_target(int width, int height) {
        if (width != target_.width || height != target_.height) create(target_, width, height);
    }

    void create(Target &t, int width, int height) {
        if (std::max(width, height) > max_size_)
            throw std::runtime_error("OpenGL: images can have at most " + std::to_string(max_size_) + " pixels on each side");
        destroy(t);
        gl_.GenTextures(1, &t.texture);
        gl_.ActiveTexture(TEXTURE0 + 5);
        gl_.BindTexture(TEXTURE_2D, t.texture);
        gl_.TexImage2D(TEXTURE_2D, 0, static_cast<int>(RGBA8), width, height, 0, RGBA, UNSIGNED_BYTE, nullptr);
        gl_.TexParameteri(TEXTURE_2D, TEXTURE_MAX_LEVEL, 0); // there are no smaller versions
        gl_.GenFramebuffers(1, &t.framebuffer);
        gl_.BindFramebuffer(FRAMEBUFFER, t.framebuffer);
        gl_.FramebufferTexture2D(FRAMEBUFFER, COLOR_ATTACHMENT0, TEXTURE_2D, t.texture, 0);
        if (gl_.CheckFramebufferStatus(FRAMEBUFFER) != FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("OpenGL: cannot draw into an image");
        t.width = width, t.height = height;
    }

    // For groups. The larger ones of earlier frames can stay.
    void need_layers() {
        const std::size_t count = static_cast<std::size_t>(frame_.layers);
        if (!count) return;
        int width = gpu::layer_side(frame_.layer_width, max_size_), height = gpu::layer_side(frame_.layer_height, max_size_);
        if (!layers_.empty() && (width > layers_[0].width || height > layers_[0].height)) {
            width = std::max(width, layers_[0].width), height = std::max(height, layers_[0].height);
            for (Target &t : layers_) destroy(t);
            layers_.clear();
        } else if (!layers_.empty()) width = layers_[0].width, height = layers_[0].height;
        while (layers_.size() < count) create(layers_.emplace_back(), width, height);
    }

    void destroy(Target &t) {
        gl_.DeleteFramebuffers(1, &t.framebuffer);
        gl_.DeleteTextures(1, &t.texture);
        t = {};
    }

    // Images that the display server can use too.

    std::uint64_t id() const override { return id_; }
    bool uses(std::uint64_t device) const override { return context_->is_device(device); }

    std::shared_ptr<window::SharedImage> create(int width, int height, const std::vector<std::uint64_t> &modifiers) override {
        Context::Use use(*context_);
        for (Shared &s : shared_)
            if (s.image.expired()) destroy(s.target);
        std::erase_if(shared_, [](const Shared &s) { return s.image.expired(); });
        Target t;
        create(t, width, height);
        std::shared_ptr<window::SharedImage> image = context_->share(t.texture, modifiers);
        while (gl_.GetError()) {} // there is still the other way
        if (!image) {
            destroy(t);
            return nullptr;
        }
        image->width = width, image->height = height, image->renderer = id_;
        t.bgra = true;
        shared_.push_back({image, t});
        return image;
    }

    void draw(const window::SharedImage &image) override {
        Context::Use use(*context_);
        for (Shared &s : shared_) {
            if (s.image.lock().get() != &image) continue;
            draw(*shown_.scene, s.target, &shown_.background, nullptr);
            gl_.Finish();
        }
    }

    // One element of data has several texels of the format.
    template <class T> void upload(int unit, const std::vector<T> &data, unsigned format, std::size_t texel_size) {
        std::size_t bytes = data.size() * sizeof(T);
        if (bytes / texel_size > static_cast<std::size_t>(max_texels_)) throw std::runtime_error("OpenGL: the scene is too large");
        gl_.BindBuffer(TEXTURE_BUFFER, buffers_[unit]);
        gl_.BufferData(TEXTURE_BUFFER, static_cast<std::ptrdiff_t>(bytes), data.data(), STREAM_DRAW);
        gl_.ActiveTexture(TEXTURE0 + static_cast<unsigned>(unit));
        gl_.BindTexture(TEXTURE_BUFFER, textures_[unit]);
        gl_.TexBuffer(TEXTURE_BUFFER, format, buffers_[unit]);
    }

    // Writes the new pictures into the buffer that stays from frame to frame.
    void upload_pictures() {
        gl_.BindBuffer(TEXTURE_BUFFER, buffers_[4]);
        if (kept_size_ != frame_.kept_size) {
            gl_.BufferData(TEXTURE_BUFFER, frame_.kept_size * std::ptrdiff_t{4}, nullptr, STATIC_DRAW);
            gl_.ActiveTexture(TEXTURE0 + 4);
            gl_.BindTexture(TEXTURE_BUFFER, textures_[4]);
            gl_.TexBuffer(TEXTURE_BUFFER, R32UI, buffers_[4]);
            kept_size_ = frame_.kept_size;
        }
        for (const gpu::KeptPictures::Upload &u : frame_.uploads) {
            const std::uint32_t sides = static_cast<std::uint32_t>(u.image->width) | static_cast<std::uint32_t>(u.image->height) << 16;
            const std::ptrdiff_t at = u.place * std::ptrdiff_t{4};
            gl_.BufferSubData(TEXTURE_BUFFER, at, 4, &sides);
            gl_.BufferSubData(TEXTURE_BUFFER, at + 4, static_cast<std::ptrdiff_t>(u.image->pixels.size() * 4), u.image->pixels.data());
        }
    }

    // Draws over the background or, without one, over the image. The context must be in use.
    void draw(const Scene &scene, const Target &target, const Color *background, const Image *image) {
        tiler_.build(scene, target.width, target.height, frame_);
        need_layers();
        gl_.BindFramebuffer(FRAMEBUFFER, target.framebuffer);
        gl_.Scissor(0, 0, target.width, target.height);
        gl_.Uniform1i(bgra_, target.bgra);
        if (background) { // rounded as everywhere else
            std::uint32_t color = to_pixel(*background);
            auto part = [&](int shift) { return static_cast<float>(color >> shift & 255) / 255; };
            gl_.ClearColor(part(target.bgra ? 16 : 0), part(8), part(target.bgra ? 0 : 16), part(24));
            gl_.Clear(COLOR_BUFFER_BIT);
        } else {
            gl_.ActiveTexture(TEXTURE0 + 5);
            gl_.BindTexture(TEXTURE_2D, target.texture);
            gl_.TexSubImage2D(TEXTURE_2D, 0, 0, 0, target.width, target.height, RGBA, UNSIGNED_BYTE, image->pixels.data());
        }
        upload_pictures();
        if (!frame_.tiles.empty()) {
            upload(0, frame_.tiles, RG32UI, 8);
            upload(1, frame_.edges, RGBA32F, 16);
            upload(2, frame_.shapes, RGBA32UI, 16);
            upload(3, frame_.data, R32UI, 4);
            gl_.ClearColor(0, 0, 0, 0);
            gl_.ActiveTexture(TEXTURE0 + 6);
            for (const gpu::Pass &pass : frame_.passes) {
                if (pass.area.empty() || (!pass.count && !pass.clear)) continue;
                const Target &to = pass.layer ? layers_[static_cast<std::size_t>(pass.layer - 1)] : target;
                const auto source = static_cast<std::size_t>(pass.source - 1);
                gl_.BindTexture(TEXTURE_2D, !pass.source ? target.texture : source < layers_.size() ? layers_[source].texture : 0);
                gl_.BlendFunc(ONE, pass.replace ? ONE_MINUS_SRC1_ALPHA : ONE_MINUS_SRC_ALPHA);
                gl_.BindFramebuffer(FRAMEBUFFER, to.framebuffer);
                gl_.Viewport(0, 0, to.width, to.height);
                gl_.Scissor(pass.area.left - pass.x, pass.area.top - pass.y, pass.area.width(), pass.area.height());
                gl_.Uniform2f(canvas_, static_cast<float>(to.width), static_cast<float>(to.height));
                gl_.Uniform2f(origin_, static_cast<float>(pass.x), static_cast<float>(pass.y));
                if (pass.clear) gl_.Clear(COLOR_BUFFER_BIT);
                if (pass.count) gl_.DrawArrays(TRIANGLES, static_cast<int>(pass.first * 6), static_cast<int>(pass.count * 6));
            }
            gl_.BindFramebuffer(FRAMEBUFFER, target.framebuffer); // to be read
        }
        check("drawing");
        tiler_.finished();
    }

    void read(const Target &target, std::uint32_t *to, unsigned format) {
        gl_.ReadPixels(0, 0, target.width, target.height, format, UNSIGNED_BYTE, to);
        check("reading an image");
    }

    const Functions &gl_ = Library::get().gl;
    std::unique_ptr<Context> context_;
    std::string device_;
    int canvas_ = -1, origin_ = -1, bgra_ = -1, max_size_ = 0, max_texels_ = 0;
    unsigned buffers_[5] = {}, textures_[5] = {};
    Target target_;
    std::vector<Target> layers_;
    std::uint32_t kept_size_ = 0;
    gpu::Tiler tiler_;
    gpu::Frame frame_;

    struct Shared {
        std::weak_ptr<window::SharedImage> image;
        Target target;
    };
    struct Shown {
        const Scene *scene = nullptr;
        Color background;
    };
    const std::uint64_t id_ = window::new_source_id();
    std::vector<Shared> shared_;
    Shown shown_; // by show()
};

} // namespace
} // namespace gl

std::vector<std::string> opengl_devices() {
    std::vector<std::string> names;
    try {
        gl::find_device([&](std::unique_ptr<gl::Context> &, const std::string &name) {
            names.push_back(name);
            return false;
        });
    } catch (const std::runtime_error &) { // there is no driver
    }
    return names;
}

std::unique_ptr<Renderer> opengl_renderer(const std::string &device) {
    return std::make_unique<gl::OpenGLRenderer>(device);
}

std::unique_ptr<Renderer> window::opengl_renderer_on(std::uint64_t device) { return std::make_unique<gl::OpenGLRenderer>("", device); }

} // namespace gesso
