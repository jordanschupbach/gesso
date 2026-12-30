// The Direct3D 12 backend, for Windows 10 and later.
//
// It draws the tiles of src/gpu/tiles.h like the Vulkan backend, into an image of the GPU that
// is then copied to memory. For windows, that is one of the images of a swap chain if possible,
// which the system shows without a copy.
#include "gesso_window.h"
#include <stdexcept>

#ifndef _WIN32
namespace gesso {
std::vector<std::string> direct3d_devices() { return {}; }
std::unique_ptr<Renderer> direct3d_renderer(const std::string &) { throw std::runtime_error("Direct3D 12: only Windows has it"); }
} // namespace gesso
#else

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIDL_EXPLICIT_AGGREGATE_RETURNS // for the headers of MinGW, see start_of()
#include "direct3d/shaders.h"
#include "gpu/library.h"
#include "gpu/tiles.h"
#include "window/shared.h"
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

namespace gesso {
namespace d3d {
namespace {

void check(HRESULT result, const char *what) {
    if (result >= 0) return;
    char number[20];
    std::snprintf(number, sizeof number, "%08lx", static_cast<unsigned long>(result));
    throw std::runtime_error(std::string("Direct3D 12: ") + what + " failed with error " + number);
}

// Owns an object of the system.
template <class T> class Com {
public:
    Com() = default;
    ~Com() { reset(); }
    Com(Com &&other) noexcept : object_(std::exchange(other.object_, nullptr)) {}
    Com &operator=(Com &&other) noexcept {
        std::swap(object_, other.object_);
        return *this;
    }
    T *operator->() const { return object_; }
    T *get() const { return object_; }
    explicit operator bool() const { return object_; }
    void reset() {
        if (T *old = std::exchange(object_, nullptr)) old->Release();
    }
    T **address() { // for functions that create one
        reset();
        return &object_;
    }
    void **untyped() { return reinterpret_cast<void **>(address()); }

private:
    T *object_ = nullptr;
};

struct Functions {
    using CreateFactory = HRESULT(WINAPI *)(UINT, REFIID, void **);
    CreateFactory create_factory;
    PFN_D3D12_CREATE_DEVICE create_device;
    PFN_D3D12_SERIALIZE_ROOT_SIGNATURE serialize_root_signature;

    static const Functions &get() {
        static const Functions functions = {
            reinterpret_cast<CreateFactory>(gpu::find_function("dxgi.dll", "CreateDXGIFactory2")),
            reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(gpu::find_function("d3d12.dll", "D3D12CreateDevice")),
            reinterpret_cast<PFN_D3D12_SERIALIZE_ROOT_SIGNATURE>(gpu::find_function("d3d12.dll", "D3D12SerializeRootSignature")),
        };
        return functions;
    }
};

// Calls found(device, name, is_software) for each device that works, until it returns true.
template <class Found> void find_device(Found found) {
    const Functions &f = Functions::get();
    Com<IDXGIFactory4> factory;
    check(f.create_factory(0, __uuidof(IDXGIFactory4), factory.untyped()), "looking for devices");
    Com<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, adapter.address()) >= 0; i++) {
        DXGI_ADAPTER_DESC1 about = {};
        Com<ID3D12Device> device;
        if (adapter->GetDesc1(&about) < 0) continue;
        if (f.create_device(adapter.get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), device.untyped()) < 0) continue;
        D3D12_FEATURE_DATA_SHADER_MODEL shaders = {D3D_SHADER_MODEL_6_0}; // the language of shaders.h
        if (device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaders, sizeof shaders) < 0 ||
            shaders.HighestShaderModel < D3D_SHADER_MODEL_6_0)
            continue;
        char name[3 * std::size(about.Description)] = "";
        WideCharToMultiByte(CP_UTF8, 0, about.Description, -1, name, sizeof name, nullptr, nullptr);
        if (found(device, std::string(name), (about.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)) return;
    }
}

// Functions of objects that return a structure are called differently by Microsoft's
// compiler and by those that follow GCC, for which MinGW changes the declaration.
D3D12_CPU_DESCRIPTOR_HANDLE start_of(ID3D12DescriptorHeap *heap) {
#ifdef __MINGW32__
    D3D12_CPU_DESCRIPTOR_HANDLE handle;
    heap->GetCPUDescriptorHandleForHeapStart(&handle);
    return handle;
#else
    return heap->GetCPUDescriptorHandleForHeapStart();
#endif
}
D3D12_GPU_DESCRIPTOR_HANDLE gpu_start_of(ID3D12DescriptorHeap *heap) {
#ifdef __MINGW32__
    D3D12_GPU_DESCRIPTOR_HANDLE handle;
    heap->GetGPUDescriptorHandleForHeapStart(&handle);
    return handle;
#else
    return heap->GetGPUDescriptorHandleForHeapStart();
#endif
}

constexpr UINT64 round_up(UINT64 n, UINT64 step) { return (n + step - 1) / step * step; }

class Direct3DRenderer : public Renderer {
public:
    explicit Direct3DRenderer(const std::string &wish) {
        find_device([&](Com<ID3D12Device> &device, const std::string &name, bool is_software) {
            if (wish.empty() ? is_software : name.find(wish) == name.npos) return false;
            device_ = std::move(device);
            name_ = name;
            return true;
        });
        if (!device_) throw std::runtime_error("Direct3D 12: no GPU that can be used" + (wish.empty() ? "" : " has the name " + wish));

        D3D12_COMMAND_QUEUE_DESC queue = {};
        queue.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        check(device_->CreateCommandQueue(&queue, __uuidof(ID3D12CommandQueue), queue_.untyped()), "creating a queue");
        check(device_->CreateCommandAllocator(queue.Type, __uuidof(ID3D12CommandAllocator), allocator_.untyped()), "creating an allocator");
        check(device_->CreateCommandList(0, queue.Type, allocator_.get(), nullptr, __uuidof(ID3D12GraphicsCommandList), list_.untyped()),
              "creating a command list");
        check(list_->Close(), "closing a command list");
        check(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), fence_.untyped()), "creating a fence");
        create_signature();
        for (bool bgra : {false, true}) for (bool replaces : {false, true}) create_pipeline(bgra, replaces);
    }

    std::string name() const override { return "Direct3D 12 on " + name_; }

    void render(const Scene &scene, Image &onto) override {
        if (onto.pixels.empty()) return;
        need_target(onto.width, onto.height, false);
        draw(scene, target_, nullptr, &onto, onto.pixels.data());
    }

    void show(const Scene &scene, Color background, Window &window) override {
        auto directly = [&](const std::shared_ptr<window::Surface> &surface, int width, int height) {
            Chain *chain = chain_for(surface, width, height);
            if (!chain) return false;
            draw(scene, chain->images[chain->chain->GetCurrentBackBufferIndex()], &background, nullptr, nullptr);
            check(chain->chain->Present(0, 0), "showing a frame"); // the window waits for the screen
            return true;
        };
        if (window::present_on_surface(window, id_, directly)) return;
        window.present([&](std::uint32_t *to, bool bgra) {
            need_target(window.frame().width, window.frame().height, bgra);
            draw(scene, target_, &background, nullptr, to);
        });
    }

private:
    static DXGI_FORMAT format(bool bgra) { return bgra ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM; }

    // What the shaders get: the size of the canvas, its origin and the first vertex, the five buffers, and the source.
    void create_signature() {
        D3D12_ROOT_PARAMETER parameters[7] = {};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants.Num32BitValues = 5;
        for (UINT i = 0; i < 5; i++) {
            parameters[1 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            parameters[1 + i].Descriptor.ShaderRegister = i;
        }
        D3D12_DESCRIPTOR_RANGE layer = {};
        layer.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        layer.NumDescriptors = 1;
        layer.BaseShaderRegister = 5;
        parameters[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[6].DescriptorTable.NumDescriptorRanges = 1;
        parameters[6].DescriptorTable.pDescriptorRanges = &layer;
        D3D12_ROOT_SIGNATURE_DESC about = {};
        about.NumParameters = 7;
        about.pParameters = parameters;
        Com<ID3DBlob> code, error;
        check(Functions::get().serialize_root_signature(&about, D3D_ROOT_SIGNATURE_VERSION_1, code.address(), error.address()),
              "preparing the parameters");
        check(device_->CreateRootSignature(0, code->GetBufferPointer(), code->GetBufferSize(), __uuidof(ID3D12RootSignature),
                                           signature_.untyped()), "creating the parameters");
    }

    void create_pipeline(bool bgra, bool replaces) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC about = {};
        about.pRootSignature = signature_.get();
        about.VS = {scene_vert, sizeof scene_vert};
        if (replaces) about.PS = {scene_replacing_frag, sizeof scene_replacing_frag};
        else about.PS = {scene_frag, sizeof scene_frag};
        D3D12_RENDER_TARGET_BLEND_DESC &blend = about.BlendState.RenderTarget[0];
        blend.BlendEnable = TRUE;
        blend.SrcBlend = blend.SrcBlendAlpha = D3D12_BLEND_ONE;
        blend.DestBlend = blend.DestBlendAlpha = replaces ? D3D12_BLEND_INV_SRC1_ALPHA : D3D12_BLEND_INV_SRC_ALPHA;
        blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        blend.LogicOp = D3D12_LOGIC_OP_NOOP;
        blend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        about.SampleMask = UINT_MAX;
        about.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        about.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        about.RasterizerState.DepthClipEnable = TRUE;
        about.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        about.NumRenderTargets = 1;
        about.RTVFormats[0] = format(bgra);
        about.SampleDesc.Count = 1;
        check(device_->CreateGraphicsPipelineState(&about, __uuidof(ID3D12PipelineState), pipelines_[replaces][bgra].untyped()), "creating a pipeline");
    }

    Com<ID3D12Resource> create(D3D12_HEAP_TYPE where, const D3D12_RESOURCE_DESC &about, D3D12_RESOURCE_STATES state) {
        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = where;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        Com<ID3D12Resource> result;
        check(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &about, state, nullptr, __uuidof(ID3D12Resource), result.untyped()),
              "getting memory");
        return result;
    }

    struct Buffer {
        Com<ID3D12Resource> resource;
        UINT64 size = 0;
    };
    // Makes a buffer large enough, for the GPU to read from or to write to.
    void need(Buffer &buffer, UINT64 size, bool to_read) {
        if (buffer.size >= size) return;
        size = std::max(size, buffer.size * 2);
        buffer = {};
        buffer.resource = create(to_read ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK, bytes(size),
                                 to_read ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST);
        buffer.size = size;
    }
    static D3D12_RESOURCE_DESC bytes(UINT64 size) { // a buffer
        D3D12_RESOURCE_DESC about = {};
        about.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        about.Width = size;
        about.Height = about.DepthOrArraySize = about.MipLevels = 1;
        about.SampleDesc.Count = 1;
        about.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        return about;
    }

    struct Target {
        Com<ID3D12Resource> image;
        int width = 0, height = 0;
        bool bgra = false;
        D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_RENDER_TARGET; // between frames
    };

    void need_target(int width, int height, bool bgra) {
        if (!fits(target_, width, height, bgra)) create(target_, width, height, bgra);
    }

    static bool fits(const Target &t, int width, int height, bool bgra) {
        return t.image && width == t.width && height == t.height && bgra == t.bgra;
    }

    void create(Target &t, int width, int height, bool bgra) {
        if (std::max(width, height) > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION)
            throw std::runtime_error("Direct3D 12: images can have at most " + std::to_string(D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION) +
                                     " pixels on each side");
        t = {};
        D3D12_RESOURCE_DESC about = {};
        about.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        about.Width = static_cast<UINT64>(width);
        about.Height = static_cast<UINT>(height);
        about.DepthOrArraySize = about.MipLevels = 1;
        about.Format = format(bgra);
        about.SampleDesc.Count = 1;
        about.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        t.image = create(D3D12_HEAP_TYPE_DEFAULT, about, t.state);
        t.width = width, t.height = height, t.bgra = bgra;
    }

    Com<ID3D12DescriptorHeap> create_heap(D3D12_DESCRIPTOR_HEAP_TYPE type, std::size_t size, D3D12_DESCRIPTOR_HEAP_FLAGS flags) {
        D3D12_DESCRIPTOR_HEAP_DESC about = {};
        about.Type = type;
        about.NumDescriptors = static_cast<UINT>(size);
        about.Flags = flags;
        Com<ID3D12DescriptorHeap> heap;
        check(device_->CreateDescriptorHeap(&about, __uuidof(ID3D12DescriptorHeap), heap.untyped()), "creating a descriptor heap");
        return heap;
    }

    // For groups. There is one more, of a single pixel, since the shader can always read the
    // source of a pass. Larger ones of earlier frames can stay.
    void need_layers(bool bgra) {
        const std::size_t count = static_cast<std::size_t>(frame_.layers);
        constexpr int limit = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
        int width = gpu::layer_side(frame_.layer_width, limit), height = gpu::layer_side(frame_.layer_height, limit);
        if (!layers_.empty()) {
            const Target &first = layers_[0];
            if (!count || (layers_.size() > count && first.width >= width && first.height >= height && first.bgra == bgra)) return;
            if (layers_.size() > 1) width = std::max(width, first.width), height = std::max(height, first.height);
        }
        layers_.clear();
        layers_.resize(count + 1);
        views_ = create_heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, count + 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE); // of the target, then the layers
        textures_ = create_heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, count + 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE); // of the layers, then the target
        for (std::size_t i = 0; i <= count; i++) {
            if (i < count) create(layers_[i], width, height, bgra);
            else create(layers_[i], 1, 1, bgra);
            if (i < count) device_->CreateRenderTargetView(layers_[i].image.get(), nullptr, view(i + 1));
            describe(i, layers_[i]);
        }
    }

    void describe(std::size_t i, const Target &target) { // so that the shader can read it
        D3D12_CPU_DESCRIPTOR_HANDLE texture = start_of(textures_.get());
        texture.ptr += i * device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        device_->CreateShaderResourceView(target.image.get(), nullptr, texture);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE view(std::size_t i) {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = start_of(views_.get());
        handle.ptr += i * device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        return handle;
    }

    // The images that the system shows in a window.
    struct Chain {
        std::weak_ptr<window::Surface> surface;
        Com<IDXGISwapChain3> chain;
        Target images[2];
    };

    // Null if that is not possible.
    Chain *chain_for(const std::shared_ptr<window::Surface> &surface, int width, int height) {
        std::erase_if(chains_, [](const Chain &c) { return c.surface.expired(); });
        auto found = std::find_if(chains_.begin(), chains_.end(), [&](const Chain &c) { return c.surface.lock() == surface; });
        if (found == chains_.end()) {
            DXGI_SWAP_CHAIN_DESC1 about = {};
            about.Width = static_cast<UINT>(width);
            about.Height = static_cast<UINT>(height);
            about.Format = format(true);
            about.SampleDesc.Count = 1;
            about.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            about.BufferCount = 2;
            about.Scaling = DXGI_SCALING_NONE; // while the window is larger than the last frame
            about.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            about.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            auto window = static_cast<HWND>(surface->window);
            Com<IDXGIFactory4> factory;
            Com<IDXGISwapChain1> first;
            Chain chain;
            chain.surface = surface;
            if (Functions::get().create_factory(0, __uuidof(IDXGIFactory4), factory.untyped()) < 0 ||
                factory->CreateSwapChainForHwnd(queue_.get(), window, &about, nullptr, nullptr, first.address()) < 0 ||
                first->QueryInterface(__uuidof(IDXGISwapChain3), chain.chain.untyped()) < 0)
                return nullptr;
            factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
            chains_.push_back(std::move(chain));
            found = chains_.end() - 1;
        } else if (found->images[0].width == width && found->images[0].height == height) return &*found;
        else {
            for (Target &t : found->images) t = {}; // nothing may use them while the size changes
            check(found->chain->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0), "changing the size");
        }
        for (UINT i = 0; i < 2; i++) {
            Target &t = found->images[i];
            check(found->chain->GetBuffer(i, __uuidof(ID3D12Resource), t.image.untyped()), "getting an image of the window");
            t.width = width, t.height = height, t.bgra = true, t.state = D3D12_RESOURCE_STATE_PRESENT;
        }
        return &*found;
    }

    void use(ID3D12Resource *resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = resource;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = before;
        barrier.Transition.StateAfter = after;
        list_->ResourceBarrier(1, &barrier);
    }

    // Writes the new pictures into the buffer that stays from frame to frame.
    void upload_pictures() {
        if (kept_.size != frame_.kept_size * UINT64{4}) {
            kept_ = {};
            kept_.resource = create(D3D12_HEAP_TYPE_DEFAULT, bytes(frame_.kept_size * UINT64{4}), D3D12_RESOURCE_STATE_COMMON);
            kept_.size = frame_.kept_size * UINT64{4};
        }
        if (frame_.uploads.empty()) return;
        UINT64 size = 0;
        for (const gpu::KeptPictures::Upload &u : frame_.uploads) size += (u.image->pixels.size() + 1) * 4;
        need(new_pictures_, size, true);
        void *memory = nullptr;
        const D3D12_RANGE nothing = {0, 0};
        check(new_pictures_.resource->Map(0, &nothing, &memory), "writing pictures");
        UINT64 at = 0;
        for (const gpu::KeptPictures::Upload &u : frame_.uploads) {
            const std::size_t part = u.image->pixels.size() * 4;
            const std::uint32_t sides = static_cast<std::uint32_t>(u.image->width) | static_cast<std::uint32_t>(u.image->height) << 16;
            auto *to = static_cast<unsigned char *>(memory) + at;
            std::memcpy(to, &sides, 4);
            std::memcpy(to + 4, u.image->pixels.data(), part);
            list_->CopyBufferRegion(kept_.resource.get(), u.place * UINT64{4}, new_pictures_.resource.get(), at, part + 4);
            at += part + 4;
        }
        new_pictures_.resource->Unmap(0, nullptr);
        // It is in its common state between frames, which changes by itself when it is used.
        use(kept_.resource.get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }

    // Draws over the background or, without one, over the image. The result also goes to memory if
    // there is some for it.
    void draw(const Scene &scene, const Target &target, const Color *background, const Image *image, std::uint32_t *to) {
        const int width = target.width, height = target.height;
        tiler_.build(scene, width, height, frame_, to != nullptr); // the images of windows cannot be read
        need_layers(target.bgra);
        if (frame_.reads_target) describe(layers_.size(), target);
        auto rows = static_cast<std::size_t>(height), row = static_cast<std::size_t>(width) * 4;
        UINT64 pitch = round_up(row, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT), all_rows = pitch * rows;
        if (to) need(pixels_, all_rows, false);

        // Everything that the GPU reads is in one buffer: the image and then the four parts.
        UINT64 start[4], size = image ? all_rows : 0;
        auto place = [&](int i, const auto &part) { start[i] = size, size += round_up(part.size() * sizeof part[0], 16); };
        place(0, frame_.tiles), place(1, frame_.edges), place(2, frame_.shapes), place(3, frame_.data);
        need(data_, size + 16, true); // so that also the address of an empty part is valid
        void *memory = nullptr;
        const D3D12_RANGE nothing = {0, 0};
        check(data_.resource->Map(0, &nothing, &memory), "writing data");
        auto *data = static_cast<unsigned char *>(memory);
        if (image)
            for (std::size_t y = 0; y < rows; y++) std::memcpy(data + y * pitch, reinterpret_cast<const unsigned char *>(image->pixels.data()) + y * row, row);
        auto copy = [&](int i, const auto &part) {
            if (!part.empty()) std::memcpy(data + start[i], part.data(), part.size() * sizeof part[0]);
        };
        copy(0, frame_.tiles), copy(1, frame_.edges), copy(2, frame_.shapes), copy(3, frame_.data);
        data_.resource->Unmap(0, nullptr);

        check(allocator_->Reset(), "starting a frame");
        check(list_->Reset(allocator_.get(), pipelines_[0][target.bgra].get()), "starting a frame");
        auto use_target = [&](D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
            if (before != after) use(target.image.get(), before, after);
        };
        use_target(target.state, D3D12_RESOURCE_STATE_RENDER_TARGET);
        upload_pictures();
        D3D12_TEXTURE_COPY_LOCATION in_target = {}, in_buffer = {};
        in_target.pResource = target.image.get();
        in_target.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        in_buffer.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        in_buffer.PlacedFootprint.Footprint = {format(target.bgra), static_cast<UINT>(width), static_cast<UINT>(height), 1, static_cast<UINT>(pitch)};

        device_->CreateRenderTargetView(target.image.get(), nullptr, view(0));
        if (background) { // rounded as everywhere else
            std::uint32_t color = to_pixel(*background);
            auto part = [&](int shift) { return static_cast<float>(color >> shift & 255) / 255; };
            const float parts[] = {part(0), part(8), part(16), part(24)};
            list_->ClearRenderTargetView(view(0), parts, 0, nullptr);
        } else {
            in_buffer.pResource = data_.resource.get();
            use_target(D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST);
            list_->CopyTextureRegion(&in_target, 0, 0, 0, &in_buffer, nullptr);
            use_target(D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        if (!frame_.tiles.empty()) {
            ID3D12DescriptorHeap *heaps[] = {textures_.get()};
            list_->SetDescriptorHeaps(1, heaps);
            list_->SetGraphicsRootSignature(signature_.get());
            for (UINT i = 0; i < 4; i++) list_->SetGraphicsRootShaderResourceView(1 + i, data_.resource->GetGPUVirtualAddress() + start[i]);
            list_->SetGraphicsRootShaderResourceView(5, (kept_.size ? kept_ : data_).resource->GetGPUVirtualAddress());
            list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            auto change = [&](Target &layer, D3D12_RESOURCE_STATES state) {
                if (layer.state != state) use(layer.image.get(), layer.state, state);
                layer.state = state;
            };
            D3D12_RESOURCE_STATES target_state = D3D12_RESOURCE_STATE_RENDER_TARGET;
            auto change_target = [&](D3D12_RESOURCE_STATES state) { use_target(std::exchange(target_state, state), state); };
            for (const gpu::Pass &pass : frame_.passes) {
                if (pass.area.empty() || (!pass.count && !pass.clear)) continue;
                const auto layer = static_cast<std::size_t>(pass.layer);
                // Without groups above it, a pass has no source; then the last one will do.
                const auto source = pass.source ? std::min(static_cast<std::size_t>(pass.source - 1), layers_.size() - 1) : layers_.size();
                const Target &onto = layer ? layers_[layer - 1] : target;
                if (layer) change(layers_[layer - 1], D3D12_RESOURCE_STATE_RENDER_TARGET);
                else change_target(D3D12_RESOURCE_STATE_RENDER_TARGET);
                if (pass.source) change(layers_[source], D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                else change_target(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                const D3D12_CPU_DESCRIPTOR_HANDLE to_layer = view(layer);
                const D3D12_RECT area = {pass.area.left - pass.x, pass.area.top - pass.y, pass.area.right - pass.x, pass.area.bottom - pass.y};
                const float constants[] = {static_cast<float>(onto.width), static_cast<float>(onto.height), static_cast<float>(pass.x), static_cast<float>(pass.y)};
                const D3D12_VIEWPORT viewport = {0, 0, constants[0], constants[1], 0, 1};
                const float nothing_yet[4] = {};
                if (pass.clear) list_->ClearRenderTargetView(to_layer, nothing_yet, 1, &area);
                if (!pass.count) continue;
                D3D12_GPU_DESCRIPTOR_HANDLE texture = gpu_start_of(textures_.get());
                texture.ptr += source * device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                list_->SetGraphicsRootDescriptorTable(6, texture);
                list_->SetPipelineState(pipelines_[pass.replace][target.bgra].get());
                list_->SetGraphicsRoot32BitConstants(0, 4, constants, 0);
                list_->SetGraphicsRoot32BitConstant(0, pass.first * 6, 4);
                list_->RSSetViewports(1, &viewport);
                list_->RSSetScissorRects(1, &area);
                list_->OMSetRenderTargets(1, &to_layer, FALSE, nullptr);
                list_->DrawInstanced(pass.count * 6, 1, 0, 0);
            }
            change_target(D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        if (to) {
            in_buffer.pResource = pixels_.resource.get();
            use_target(D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            list_->CopyTextureRegion(&in_buffer, 0, 0, 0, &in_target, nullptr);
            use_target(D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        use_target(D3D12_RESOURCE_STATE_RENDER_TARGET, target.state);
        check(list_->Close(), "preparing a frame");

        ID3D12CommandList *lists[] = {list_.get()};
        queue_->ExecuteCommandLists(1, lists);
        check(queue_->Signal(fence_.get(), ++frames_), "drawing");
        check(fence_->SetEventOnCompletion(frames_, nullptr), "waiting for the GPU"); // without an event, it waits right here
        check(device_->GetDeviceRemovedReason(), "drawing");

        new_pictures_ = {};
        tiler_.finished();
        if (!to) return;
        const D3D12_RANGE read = {0, static_cast<SIZE_T>(all_rows)};
        check(pixels_.resource->Map(0, &read, &memory), "reading the pixels");
        for (std::size_t y = 0; y < rows; y++) std::memcpy(to + y * static_cast<std::size_t>(width), static_cast<unsigned char *>(memory) + y * pitch, row);
        pixels_.resource->Unmap(0, &nothing);
    }

    // Every frame is finished before draw() returns, so nothing here is in use when it goes.
    std::string name_;
    Com<ID3D12Device> device_;
    Com<ID3D12CommandQueue> queue_;
    Com<ID3D12CommandAllocator> allocator_;
    Com<ID3D12GraphicsCommandList> list_;
    Com<ID3D12Fence> fence_;
    UINT64 frames_ = 0;
    Com<ID3D12DescriptorHeap> views_, textures_;
    Com<ID3D12RootSignature> signature_;
    Com<ID3D12PipelineState> pipelines_[2][2]; // whether they replace pixels, and whether red and blue are swapped
    Target target_;
    std::vector<Target> layers_;
    const std::uint64_t id_ = window::new_source_id();
    std::vector<Chain> chains_;
    Buffer data_, pixels_;
    Buffer kept_, new_pictures_; // the pictures that stay, and on their way there
    gpu::Tiler tiler_;
    gpu::Frame frame_;
};

} // namespace
} // namespace d3d

std::vector<std::string> direct3d_devices() {
    std::vector<std::string> names;
    try {
        d3d::find_device([&](d3d::Com<ID3D12Device> &, const std::string &name, bool) {
            names.push_back(name);
            return false;
        });
    } catch (const std::runtime_error &) { // there is no driver
    }
    return names;
}

std::unique_ptr<Renderer> direct3d_renderer(const std::string &device) { return std::make_unique<d3d::Direct3DRenderer>(device); }

} // namespace gesso
#endif
