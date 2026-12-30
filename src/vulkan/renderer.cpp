// The Vulkan backend.
//
// The GPU draws the tiles of src/gpu/tiles.h into an image of its own, which is
// then copied to memory that the CPU can read. For windows that is a detour, so
// if possible, it draws into images that the display server can use directly:
// src/window/shared.h. The usual way needs objects of libwayland or libxcb.
#include "gesso_window.h"
#include "gpu/library.h"
#include "gpu/tiles.h"
#include "vulkan/shaders.h"
#include "vulkan/api.h"
#include "window/shared.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace gesso {
namespace vk {
namespace {

void check(Enum result, const char *what) {
    if (result < 0) throw std::runtime_error(std::string("Vulkan: ") + what + " failed with error " + std::to_string(result));
}

// The loader of the system, which finds the drivers.
using GetInstanceProcAddr = Function (*)(Instance, const char *);
GetInstanceProcAddr load() {
#ifdef _WIN32
    const char *file = "vulkan-1.dll";
#elif defined __APPLE__
    const char *file = "libvulkan.1.dylib";
#else
    const char *file = "libvulkan.so.1";
#endif
    return reinterpret_cast<GetInstanceProcAddr>(gpu::find_function(file, "vkGetInstanceProcAddr"));
}

// The instance and all functions.
class Library {
public:
    Library() {
        GetInstanceProcAddr get = load();
        auto create = reinterpret_cast<Enum (*)(const InstanceCreateInfo *, Allocator, Instance *)>(get(nullptr, "vkCreateInstance"));
        if (!create) throw std::runtime_error("Vulkan: the loader does not work");
        ApplicationInfo application = {.pEngineName = "gesso", .apiVersion = api_version_1_3};
        InstanceCreateInfo info = {.pApplicationInfo = &application};
        check(create(&info, nullptr, &instance_), "creating an instance");
        const char *missing = nullptr;
#define X(name, result, arguments)                                                  \
        f.name = reinterpret_cast<result(*) arguments>(get(instance_, "vk" #name)); \
        if (!f.name) missing = #name;
        GESSO_VK_INSTANCE_FUNCTIONS(X)
#undef X
        if (!missing) return;
        if (f.DestroyInstance) f.DestroyInstance(instance_, nullptr);
        throw std::runtime_error(std::string("Vulkan: the function ") + missing + " is missing");
    }
    ~Library() { f.DestroyInstance(instance_, nullptr); }
    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;

    struct Found {
        PhysicalDevice device;
        PhysicalDeviceProperties properties;
        std::uint32_t family; // of queues that can draw
    };
    std::vector<Found> devices() const {
        std::uint32_t count = 0;
        check(f.EnumeratePhysicalDevices(instance_, &count, nullptr), "looking for devices");
        std::vector<PhysicalDevice> all(count);
        if (count) check(f.EnumeratePhysicalDevices(instance_, &count, all.data()), "looking for devices");
        std::vector<Found> result;
        for (PhysicalDevice device : all) {
            Found found = {device, {}, 0};
            f.GetPhysicalDeviceProperties(device, &found.properties);
            if (found.properties.apiVersion < api_version_1_3) continue;
            std::uint32_t families = 0;
            f.GetPhysicalDeviceQueueFamilyProperties(device, &families, nullptr);
            std::vector<QueueFamilyProperties> family(families);
            f.GetPhysicalDeviceQueueFamilyProperties(device, &families, family.data());
            while (found.family < families && !(family[found.family].queueFlags & QUEUE_GRAPHICS_BIT)) found.family++;
            if (found.family < families) result.push_back(found);
        }
        return result;
    }

    Functions f = {};

private:
    Instance instance_ = nullptr;
};

struct Buffer {
    Handle buffer = 0, memory = 0;
    DeviceSize size = 0;
    void *data = nullptr; // for the CPU
    DeviceAddress address = 0;
};

struct Target {
    Handle image = 0, memory = 0, view = 0;
    int width = 0, height = 0;
    Enum format = 0;
};

struct Layer : Target {
    Handle set = 0;  // so that the shader can read it
    Enum layout = 0; // what it is ready for
};

class VulkanRenderer : public Renderer, private window::FrameSource {
public:
    // On the first device with this name or, if there is a number, on the one that has it.
    explicit VulkanRenderer(const std::string &device, std::uint64_t number = 0) {
        try {
            choose_device(device, number);
            create_device();
            create_pipelines();
        } catch (...) {
            destroy();
            throw;
        }
    }
    ~VulkanRenderer() override { destroy(); }
    VulkanRenderer(const VulkanRenderer &) = delete;
    VulkanRenderer &operator=(const VulkanRenderer &) = delete;

    std::string name() const override { return std::string("Vulkan on ") + properties_.deviceName; }

    void render(const Scene &scene, Image &onto) override {
        if (onto.pixels.empty()) return;
        std::size_t bytes = onto.pixels.size() * sizeof onto.pixels[0];
        need_pixels(bytes);
        std::memcpy(pixels_.data, onto.pixels.data(), bytes);
        need_target(onto.width, onto.height, FORMAT_R8G8B8A8_UNORM);
        draw(scene, target_, nullptr, true);
        std::memcpy(onto.pixels.data(), pixels_.data, bytes);
    }

    void show(const Scene &scene, Color background, Window &window) override {
        shown_ = {&scene, background};
        if (window::present_shared(window, *this)) return;
        window.present([&](std::uint32_t *to, bool bgra) {
            int width = window.frame().width, height = window.frame().height;
            std::size_t bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * sizeof *to;
            need_pixels(bytes);
            need_target(width, height, bgra ? FORMAT_B8G8R8A8_UNORM : FORMAT_R8G8B8A8_UNORM);
            draw(scene, target_, &background, true);
            std::memcpy(to, pixels_.data, bytes);
        });
    }

private:
    // Setting up.

    // The first one that is a real GPU, or the first whose name contains the text.
    void choose_device(const std::string &text, std::uint64_t number) {
        for (const Library::Found &found : library_.devices()) {
            physical_ = found.device;
            find_files();
            if (number ? !uses(number) : text.empty() ? found.properties.deviceType == PHYSICAL_DEVICE_TYPE_CPU
                             : !std::strstr(found.properties.deviceName, text.c_str()))
                continue;
            properties_ = found.properties;
            family_ = found.family;
            f_.GetPhysicalDeviceMemoryProperties(physical_, &memory_);
            return;
        }
        throw std::runtime_error("Vulkan: no GPU with Vulkan 1.3" + (text.empty() ? "" : " has the name " + text));
    }

    void create_device() {
        // All devices with Vulkan 1.3 have these features.
        PhysicalDeviceBufferDeviceAddressFeatures address = {.bufferDeviceAddress = 1};
        PhysicalDeviceDynamicRenderingFeatures rendering = {.pNext = &address, .dynamicRendering = 1};
        PhysicalDeviceSynchronization2Features synchronization = {.pNext = &rendering, .synchronization2 = 1};
        const float priority = 1;
        DeviceQueueCreateInfo queue = {.queueFamilyIndex = family_, .queueCount = 1, .pQueuePriorities = &priority};
        // This one is optional, but only some GPUs of phones do not have it.
        PhysicalDeviceFeatures all, needed = {};
        f_.GetPhysicalDeviceFeatures(physical_, &all);
        needed.dualSrcBlend = all.dualSrcBlend;
        can_replace_ = all.dualSrcBlend;
        DeviceCreateInfo info = {.pNext = &synchronization, .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue, .pEnabledFeatures = &needed};
        const char *sharing[] = {"VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf", "VK_EXT_image_drm_format_modifier",
                                 "VK_EXT_queue_family_foreign"};
        const bool shares = have(sharing);
        if (shares) info.enabledExtensionCount = std::size(sharing), info.ppEnabledExtensionNames = sharing;
        check(f_.CreateDevice(physical_, &info, nullptr, &device_), "opening the device");
        if (shares) find_sharing();
        f_.GetDeviceQueue(device_, family_, 0, &queue_);

        CommandPoolCreateInfo pool = {.flags = COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = family_};
        check(f_.CreateCommandPool(device_, &pool, nullptr, &pool_), "creating a command pool");
        CommandBufferAllocateInfo commands = {.commandPool = pool_, .commandBufferCount = 1};
        check(f_.AllocateCommandBuffers(device_, &commands, &commands_), "creating a command buffer");
        FenceCreateInfo fence = {};
        check(f_.CreateFence(device_, &fence, nullptr, &fence_), "creating a fence");
    }

    // The numbers of the device in /dev/dri.
    void find_files() {
        files_[0] = files_[1] = 0;
        const char *needed[] = {"VK_EXT_physical_device_drm"};
        if (!have(needed)) return;
        PhysicalDeviceDrmPropertiesEXT files;
        PhysicalDeviceProperties2 properties = {.pNext = &files};
        f_.GetPhysicalDeviceProperties2(physical_, &properties);
        auto number = [](std::int64_t major, std::int64_t minor) {
            return window::device_number(static_cast<std::uint64_t>(major), static_cast<std::uint64_t>(minor));
        };
        if (files.hasPrimary) files_[0] = number(files.primaryMajor, files.primaryMinor);
        if (files.hasRender) files_[1] = number(files.renderMajor, files.renderMinor);
    }

    template <std::size_t n> bool have(const char *const (&extensions)[n]) {
        std::uint32_t count = 0;
        f_.EnumerateDeviceExtensionProperties(physical_, nullptr, &count, nullptr);
        std::vector<ExtensionProperties> all(count);
        if (count) f_.EnumerateDeviceExtensionProperties(physical_, nullptr, &count, all.data());
        return std::all_of(extensions, extensions + n, [&](const char *name) {
            return std::any_of(all.begin(), all.end(), [&](const ExtensionProperties &e) { return !std::strcmp(e.extensionName, name); });
        });
    }

    // Everything that is needed for images that the display server can use too.
    void find_sharing() {
        bool all = true;
#define X(name, result, arguments)                                                                 \
        f_.name = reinterpret_cast<result(*) arguments>(f_.GetDeviceProcAddr(device_, "vk" #name)); \
        all &= f_.name != nullptr;
        GESSO_VK_SHARING_FUNCTIONS(X)
#undef X
        if (!all) return; // then there are no modifiers either
        DrmFormatModifierPropertiesListEXT list;
        FormatProperties2 format = {.pNext = &list};
        f_.GetPhysicalDeviceFormatProperties2(physical_, FORMAT_B8G8R8A8_UNORM, &format);
        std::vector<DrmFormatModifierPropertiesEXT> found(list.drmFormatModifierCount);
        list.pDrmFormatModifierProperties = found.data();
        f_.GetPhysicalDeviceFormatProperties2(physical_, FORMAT_B8G8R8A8_UNORM, &format);
        for (const DrmFormatModifierPropertiesEXT &m : found)
            if (m.drmFormatModifierTilingFeatures & FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT && m.drmFormatModifierPlaneCount <= 4) modifiers_.push_back(m);
    }

    template <std::size_t n> Handle shader(const std::uint32_t (&code)[n]) {
        ShaderModuleCreateInfo info = {.codeSize = sizeof code, .pCode = code};
        Handle module = 0;
        check(f_.CreateShaderModule(device_, &info, nullptr, &module), "loading a shader");
        return module;
    }

    // One for each order of the colors, and for each way to blend.
    void create_pipelines() {
        PushConstantRange range = {SHADER_STAGE_VERTEX_BIT | SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Constants)};
        DescriptorSetLayoutBinding layer = {.descriptorType = DESCRIPTOR_TYPE_SAMPLED_IMAGE, .descriptorCount = 1,
                                            .stageFlags = SHADER_STAGE_FRAGMENT_BIT};
        DescriptorSetLayoutCreateInfo set = {.bindingCount = 1, .pBindings = &layer};
        check(f_.CreateDescriptorSetLayout(device_, &set, nullptr, &set_layout_), "creating a descriptor set layout");
        PipelineLayoutCreateInfo layout = {.setLayoutCount = 1, .pSetLayouts = &set_layout_, .pushConstantRangeCount = 1, .pPushConstantRanges = &range};
        check(f_.CreatePipelineLayout(device_, &layout, nullptr, &layout_), "creating a pipeline layout");
        vertex_ = shader(scene_vert);
        fragment_ = shader(scene_frag);
        PipelineShaderStageCreateInfo stages[] = {
            {.stage = SHADER_STAGE_VERTEX_BIT, .module = vertex_, .pName = "main"},
            {.stage = SHADER_STAGE_FRAGMENT_BIT, .module = fragment_, .pName = "main"}};
        PipelineVertexInputStateCreateInfo input = {}; // the shader reads the tiles itself
        PipelineInputAssemblyStateCreateInfo assembly = {.topology = PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        PipelineViewportStateCreateInfo viewport = {.viewportCount = 1, .scissorCount = 1};
        PipelineRasterizationStateCreateInfo raster = {.lineWidth = 1};
        PipelineMultisampleStateCreateInfo samples = {.rasterizationSamples = SAMPLE_COUNT_1_BIT};
        const Enum states[] = {DYNAMIC_STATE_VIEWPORT, DYNAMIC_STATE_SCISSOR};
        PipelineDynamicStateCreateInfo dynamic = {.dynamicStateCount = 2, .pDynamicStates = states};
        for (int i = 0; i < 4; i++) {
            const bool bgra = i & 1, replaces = i & 2;
            // Without the feature, what is translucent stays visible below. That is only seen in groups.
            const Enum rest = replaces && can_replace_ ? BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA : BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            PipelineColorBlendAttachmentState over = {1, BLEND_FACTOR_ONE, rest, 0, BLEND_FACTOR_ONE, rest, 0, 15};
            PipelineColorBlendStateCreateInfo blend = {.attachmentCount = 1, .pAttachments = &over};
            Enum format = bgra ? FORMAT_B8G8R8A8_UNORM : FORMAT_R8G8B8A8_UNORM;
            PipelineRenderingCreateInfo rendering = {.colorAttachmentCount = 1, .pColorAttachmentFormats = &format};
            GraphicsPipelineCreateInfo info = {.pNext = &rendering, .stageCount = 2, .pStages = stages,
                                               .pVertexInputState = &input, .pInputAssemblyState = &assembly,
                                               .pViewportState = &viewport, .pRasterizationState = &raster,
                                               .pMultisampleState = &samples, .pColorBlendState = &blend,
                                               .pDynamicState = &dynamic, .layout = layout_};
            check(f_.CreateGraphicsPipelines(device_, 0, 1, &info, nullptr, &pipelines_[replaces][bgra]), "creating a pipeline");
        }
    }

    void destroy() {
        if (!device_) return;
        f_.DeviceWaitIdle(device_);
        destroy(pixels_);
        destroy(data_);
        destroy(kept_);
        destroy(new_pictures_);
        destroy(target_);
        destroy_layers();
        for (Shared &s : shared_) destroy(s.target);
        for (const auto &both : pipelines_)
            for (Handle pipeline : both) f_.DestroyPipeline(device_, pipeline, nullptr);
        f_.DestroyShaderModule(device_, vertex_, nullptr);
        f_.DestroyShaderModule(device_, fragment_, nullptr);
        f_.DestroyPipelineLayout(device_, layout_, nullptr);
        f_.DestroyDescriptorSetLayout(device_, set_layout_, nullptr);
        f_.DestroyFence(device_, fence_, nullptr);
        f_.DestroyCommandPool(device_, pool_, nullptr);
        f_.DestroyDevice(device_, nullptr);
    }

    // Memory.

    // The first type that has all of the best properties, or else all of those needed.
    std::uint32_t memory_type(std::uint32_t allowed, Flags best, Flags needed) {
        for (Flags wanted : {best, needed})
            for (std::uint32_t i = 0; i < memory_.memoryTypeCount; i++)
                if (allowed >> i & 1 && (memory_.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
        throw std::runtime_error("Vulkan: the device has no suitable memory");
    }

    static constexpr Flags for_cpu = MEMORY_PROPERTY_HOST_VISIBLE_BIT | MEMORY_PROPERTY_HOST_COHERENT_BIT;
    void create(Buffer &b, DeviceSize size, Flags usage, Flags best, Flags needed = for_cpu) {
        destroy(b);
        BufferCreateInfo info = {.size = size, .usage = usage};
        check(f_.CreateBuffer(device_, &info, nullptr, &b.buffer), "creating a buffer");
        MemoryRequirements needs;
        f_.GetBufferMemoryRequirements(device_, b.buffer, &needs);
        bool addressed = usage & BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        MemoryAllocateFlagsInfo flags = {.flags = MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
        MemoryAllocateInfo memory = {.pNext = addressed ? &flags : nullptr, .allocationSize = needs.size,
                                     .memoryTypeIndex = memory_type(needs.memoryTypeBits, needed | best, needed)};
        check(f_.AllocateMemory(device_, &memory, nullptr, &b.memory), "allocating memory");
        check(f_.BindBufferMemory(device_, b.buffer, b.memory, 0), "binding memory");
        if (needed & for_cpu) check(f_.MapMemory(device_, b.memory, 0, ~DeviceSize{0}, 0, &b.data), "mapping memory");
        if (addressed) {
            BufferDeviceAddressInfo address = {.buffer = b.buffer};
            b.address = f_.GetBufferDeviceAddress(device_, &address);
        }
        b.size = size;
    }

    void destroy(Buffer &b) {
        f_.DestroyBuffer(device_, b.buffer, nullptr);
        f_.FreeMemory(device_, b.memory, nullptr);
        b = {};
    }

    // Sharing is a list of structures for an image that is shared.
    void create(Target &t, int width, int height, Enum format, const void *sharing = nullptr) {
        std::uint32_t limit = properties_.limits[1];
        if (static_cast<std::uint32_t>(std::max(width, height)) > limit)
            throw std::runtime_error("Vulkan: images can have at most " + std::to_string(limit) + " pixels on each side");
        destroy(t);
        ImageCreateInfo info = {
            .pNext = sharing, .imageType = IMAGE_TYPE_2D, .format = format,
            .extent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1},
            .mipLevels = 1, .arrayLayers = 1, .samples = SAMPLE_COUNT_1_BIT, .tiling = sharing ? IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT : 0,
            .usage = IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (sharing ? 0 : IMAGE_USAGE_TRANSFER_SRC_BIT | IMAGE_USAGE_TRANSFER_DST_BIT | IMAGE_USAGE_SAMPLED_BIT)};
        check(f_.CreateImage(device_, &info, nullptr, &t.image), "creating an image");
        MemoryRequirements needs;
        f_.GetImageMemoryRequirements(device_, t.image, &needs);
        MemoryDedicatedAllocateInfo alone = {.image = t.image};
        ExportMemoryAllocateInfo exported = {.pNext = &alone, .handleTypes = EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
        MemoryAllocateInfo memory = {.pNext = sharing ? &exported : nullptr, .allocationSize = needs.size,
                                     .memoryTypeIndex = memory_type(needs.memoryTypeBits, MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0)};
        check(f_.AllocateMemory(device_, &memory, nullptr, &t.memory), "allocating memory");
        check(f_.BindImageMemory(device_, t.image, t.memory, 0), "binding memory");
        ImageViewCreateInfo view = {.image = t.image, .viewType = IMAGE_VIEW_TYPE_2D, .format = format,
                                    .subresourceRange = {IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        check(f_.CreateImageView(device_, &view, nullptr, &t.view), "creating an image view");
        t.width = width, t.height = height, t.format = format;
    }

    void need_target(int width, int height, Enum format) {
        if (width != target_.width || height != target_.height || format != target_.format) create(target_, width, height, format);
    }

    // For groups. There is one more, of a single pixel, since the shader can always read the
    // source of a pass. Larger ones of earlier frames can stay.
    void need_layers(Enum format) {
        const std::size_t count = static_cast<std::size_t>(frame_.layers);
        const int limit = static_cast<int>(properties_.limits[1]);
        int width = gpu::layer_side(frame_.layer_width, limit), height = gpu::layer_side(frame_.layer_height, limit);
        if (!layers_.empty()) {
            const Layer &first = layers_[0];
            if (!count || (layers_.size() > count && first.width >= width && first.height >= height && first.format == format)) return;
            if (layers_.size() > 1) width = std::max(width, first.width), height = std::max(height, first.height);
        }
        destroy_layers();
        const auto sets = static_cast<std::uint32_t>(count + 2);
        DescriptorPoolSize size = {DESCRIPTOR_TYPE_SAMPLED_IMAGE, sets};
        DescriptorPoolCreateInfo pool = {.maxSets = sets, .poolSizeCount = 1, .pPoolSizes = &size};
        check(f_.CreateDescriptorPool(device_, &pool, nullptr, &descriptors_), "creating a descriptor pool");
        for (std::size_t i = 0; i <= count; i++) {
            Layer &layer = layers_.emplace_back();
            create(layer, i < count ? width : 1, i < count ? height : 1, format);
            layer.set = create_set();
            describe(layer.set, layer);
        }
        target_set_ = create_set();
    }

    Handle create_set() {
        DescriptorSetAllocateInfo info = {.descriptorPool = descriptors_, .descriptorSetCount = 1, .pSetLayouts = &set_layout_};
        Handle set = 0;
        check(f_.AllocateDescriptorSets(device_, &info, &set), "creating a descriptor set");
        return set;
    }

    void describe(Handle set, const Target &target) {
        DescriptorImageInfo image = {0, target.view, IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        WriteDescriptorSet write = {.dstSet = set, .descriptorCount = 1, .descriptorType = DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &image};
        f_.UpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }

    void destroy_layers() {
        for (Layer &layer : layers_) destroy(layer);
        layers_.clear();
        f_.DestroyDescriptorPool(device_, descriptors_, nullptr); // and the sets
        descriptors_ = 0;
    }

    // Images that the display server can use too.

    std::uint64_t id() const override { return id_; }
    bool uses(std::uint64_t device) const override { return device && (device == files_[0] || device == files_[1]); }

    // Whether images of this kind can be that large, and be shared.
    bool possible(std::uint64_t modifier, int width, int height) {
        PhysicalDeviceImageDrmFormatModifierInfoEXT arrangement = {.drmFormatModifier = modifier};
        PhysicalDeviceExternalImageFormatInfo external = {.pNext = &arrangement, .handleType = EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
        PhysicalDeviceImageFormatInfo2 info = {.pNext = &external, .format = FORMAT_B8G8R8A8_UNORM, .type = IMAGE_TYPE_2D,
                                               .tiling = IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT, .usage = IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
        ImageFormatProperties2 properties;
        return f_.GetPhysicalDeviceImageFormatProperties2(physical_, &info, &properties) == 0 &&
               properties.imageFormatProperties.maxExtent.width >= static_cast<std::uint32_t>(width) &&
               properties.imageFormatProperties.maxExtent.height >= static_cast<std::uint32_t>(height);
    }

    std::shared_ptr<window::SharedImage> create(int width, int height, const std::vector<std::uint64_t> &wanted) override {
        for (Shared &s : shared_)
            if (s.image.expired()) destroy(s.target);
        std::erase_if(shared_, [](const Shared &s) { return s.image.expired(); });

        std::vector<std::uint64_t> modifiers;
        for (const DrmFormatModifierPropertiesEXT &m : modifiers_)
            if (std::find(wanted.begin(), wanted.end(), m.drmFormatModifier) != wanted.end() && possible(m.drmFormatModifier, width, height))
                modifiers.push_back(m.drmFormatModifier);
        if (modifiers.empty()) return nullptr;

        Target t;
        try {
            ImageDrmFormatModifierListCreateInfoEXT list = {.drmFormatModifierCount = static_cast<std::uint32_t>(modifiers.size()),
                                                            .pDrmFormatModifiers = modifiers.data()};
            ExternalMemoryImageCreateInfo external = {.pNext = &list, .handleTypes = EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
            create(t, width, height, FORMAT_B8G8R8A8_UNORM, &external);

            auto image = std::make_shared<window::SharedImage>();
            image->width = width, image->height = height, image->renderer = id_;
            ImageDrmFormatModifierPropertiesEXT chosen;
            check(f_.GetImageDrmFormatModifierPropertiesEXT(device_, t.image, &chosen), "sharing an image");
            image->modifier = chosen.drmFormatModifier;
            int file = -1;
            MemoryGetFdInfoKHR get = {.memory = t.memory, .handleType = EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
            check(f_.GetMemoryFdKHR(device_, &get, &file), "sharing an image");
            image->planes.push_back({file, 0, 0}); // which now belongs to the image
            auto about = std::find_if(modifiers_.begin(), modifiers_.end(), [&](const auto &m) { return m.drmFormatModifier == image->modifier; });
            if (about == modifiers_.end()) throw std::runtime_error("Vulkan: an image with an unknown arrangement");
            image->planes.resize(about->drmFormatModifierPlaneCount, image->planes[0]);
            for (std::size_t i = 0; i < image->planes.size(); i++) {
                ImageSubresource plane = {IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT << i, 0, 0};
                SubresourceLayout layout;
                f_.GetImageSubresourceLayout(device_, t.image, &plane, &layout);
                image->planes[i].offset = static_cast<std::uint32_t>(layout.offset);
                image->planes[i].stride = static_cast<std::uint32_t>(layout.rowPitch);
            }
            shared_.push_back({image, t});
            return image;
        } catch (const std::runtime_error &) { // there is still the other way
            destroy(t);
            return nullptr;
        }
    }

    void draw(const window::SharedImage &image) override {
        for (Shared &s : shared_)
            if (s.image.lock().get() == &image) return draw(*shown_.scene, s.target, &shown_.background, false);
    }

    void destroy(Target &t) {
        f_.DestroyImageView(device_, t.view, nullptr);
        f_.DestroyImage(device_, t.image, nullptr);
        f_.FreeMemory(device_, t.memory, nullptr);
        t = {};
    }

    void need_pixels(std::size_t bytes) {
        if (pixels_.size < bytes)
            create(pixels_, bytes, BUFFER_USAGE_TRANSFER_SRC_BIT | BUFFER_USAGE_TRANSFER_DST_BIT, MEMORY_PROPERTY_HOST_CACHED_BIT);
    }

    // What the shaders get: src/gpu/shaders/scene.glsl.
    struct Constants {
        DeviceAddress tiles, edges, shapes, data, kept;
        float width, height; // of what is drawn into
        float x, y;          // the place of its first pixel
    };

    Constants upload() {
        auto aligned = [](std::size_t n) { return (n + 15) / 16 * 16; };
        std::size_t tiles = aligned(frame_.tiles.size() * sizeof frame_.tiles[0]);
        std::size_t edges = aligned(frame_.edges.size() * sizeof frame_.edges[0]);
        std::size_t shapes = aligned(frame_.shapes.size() * sizeof frame_.shapes[0]);
        std::size_t ramps = aligned(frame_.data.size() * sizeof frame_.data[0]);
        std::size_t all = tiles + edges + shapes + ramps;
        if (data_.size < all)
            create(data_, std::max<std::size_t>(all * 2, 1 << 16),
                   BUFFER_USAGE_STORAGE_BUFFER_BIT | BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        auto put = [&](std::size_t at, const auto &from) {
            if (!from.empty()) std::memcpy(static_cast<char *>(data_.data) + at, from.data(), from.size() * sizeof from[0]);
            return data_.address + at;
        };
        return {put(0, frame_.tiles), put(tiles, frame_.edges), put(tiles + edges, frame_.shapes),
                put(tiles + edges + shapes, frame_.data), kept_.address, 0, 0, 0, 0};
    }

    // Writes the new pictures into the buffer that stays from frame to frame.
    void upload_pictures() {
        if (kept_.size != frame_.kept_size * DeviceSize{4})
            create(kept_, frame_.kept_size * DeviceSize{4},
                   BUFFER_USAGE_STORAGE_BUFFER_BIT | BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | BUFFER_USAGE_TRANSFER_DST_BIT,
                   MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        if (frame_.uploads.empty()) return;
        DeviceSize bytes = 0;
        for (const gpu::KeptPictures::Upload &u : frame_.uploads) bytes += (u.image->pixels.size() + 1) * 4;
        create(new_pictures_, bytes, BUFFER_USAGE_TRANSFER_SRC_BIT, 0);
        std::vector<BufferCopy> copies;
        DeviceSize at = 0;
        for (const gpu::KeptPictures::Upload &u : frame_.uploads) {
            const DeviceSize size = u.image->pixels.size() * 4;
            auto *to = static_cast<char *>(new_pictures_.data) + at;
            const std::uint32_t sides = static_cast<std::uint32_t>(u.image->width) | static_cast<std::uint32_t>(u.image->height) << 16;
            std::memcpy(to, &sides, 4);
            std::memcpy(to + 4, u.image->pixels.data(), size);
            copies.push_back({at, u.place * DeviceSize{4}, size + 4});
            at += size + 4;
        }
        f_.CmdCopyBuffer(commands_, new_pictures_.buffer, kept_.buffer, static_cast<std::uint32_t>(copies.size()), copies.data());
        MemoryBarrier2 written = {.srcStageMask = PIPELINE_STAGE_2_COPY_BIT, .srcAccessMask = ACCESS_2_TRANSFER_WRITE_BIT,
                                  .dstStageMask = PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .dstAccessMask = ACCESS_2_SHADER_STORAGE_READ_BIT};
        DependencyInfo info = {.memoryBarrierCount = 1, .pMemoryBarriers = &written};
        f_.CmdPipelineBarrier2(commands_, &info);
    }

    // Drawing.

    // Changes what the image is used for, and waits for the last use.
    void use(const Target &target, Enum from, Enum to, Flags2 stage_from, Flags2 access_from, Flags2 stage_to, Flags2 access_to,
             bool give_away = false) {
        ImageMemoryBarrier2 barrier = {.srcStageMask = stage_from, .srcAccessMask = access_from,
                                       .dstStageMask = stage_to, .dstAccessMask = access_to,
                                       .oldLayout = from, .newLayout = to,
                                       .srcQueueFamilyIndex = give_away ? family_ : QUEUE_FAMILY_IGNORED,
                                       .dstQueueFamilyIndex = give_away ? QUEUE_FAMILY_FOREIGN_EXT : QUEUE_FAMILY_IGNORED, .image = target.image,
                                       .subresourceRange = {IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        DependencyInfo info = {.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier};
        f_.CmdPipelineBarrier2(commands_, &info);
    }

    // Draws over the background or, without one, over what is in pixels_. The result
    // goes to pixels_, or stays in the target for the display server.
    void draw(const Scene &scene, const Target &target, const Color *background, bool to_pixels) {
        const int width = target.width, height = target.height;
        tiler_.build(scene, width, height, frame_, to_pixels); // the others cannot be read
        need_layers(target.format);
        if (frame_.reads_target) describe(target_set_, target);

        CommandBufferBeginInfo begin = {.flags = COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        check(f_.BeginCommandBuffer(commands_, &begin), "recording commands");
        upload_pictures();
        Constants constants = upload();
        Rect2D area = {{0, 0}, {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)}};
        BufferImageCopy whole = {.imageSubresource = {IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                 .imageExtent = {area.extent.width, area.extent.height, 1}};
        constexpr Flags2 drawing = PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, copying = PIPELINE_STAGE_2_COPY_BIT;
        constexpr Flags2 draw_access = ACCESS_2_COLOR_ATTACHMENT_READ_BIT | ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        if (background) {
            use(target, 0, IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, drawing, draw_access);
        } else {
            use(target, 0, IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 0, copying, ACCESS_2_TRANSFER_WRITE_BIT);
            f_.CmdCopyBufferToImage(commands_, pixels_.buffer, target.image, IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &whole);
            use(target, IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, copying,
                ACCESS_2_TRANSFER_WRITE_BIT, drawing, draw_access);
        }

        RenderingAttachmentInfo attachment = {.imageView = target.view, .imageLayout = IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                              .loadOp = background ? ATTACHMENT_LOAD_OP_CLEAR : ATTACHMENT_LOAD_OP_LOAD};
        if (background) { // rounded as everywhere else
            std::uint32_t color = to_pixel(*background);
            for (int i = 0; i < 4; i++) attachment.clearValue[i] = static_cast<float>(color >> 8 * i & 255) / 255;
        }
        constexpr Enum drawn = IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, readable = IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        constexpr Flags2 reading = PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        Enum target_layout = drawn;
        for (std::size_t i = 0; i < frame_.passes.size(); i++) {
            const gpu::Pass &pass = frame_.passes[i];
            if (i && (pass.area.empty() || (!pass.count && !pass.clear))) continue;
            Layer *layer = pass.layer ? &layers_[static_cast<std::size_t>(pass.layer - 1)] : nullptr;
            const Target &to = layer ? *layer : target;
            Enum &layout = layer ? layer->layout : target_layout;
            // Without groups above it, a pass has no source; then the last one will do.
            Layer *from = pass.source ? &layers_[std::min(static_cast<std::size_t>(pass.source - 1), layers_.size() - 1)] : nullptr;
            const Target &source = from ? *from : target;
            Enum &source_layout = from ? from->layout : target_layout;
            // What was in the layer does not matter if it is cleared, but the last use has to be over.
            if (i) use(to, pass.clear ? 0 : layout, drawn, drawing | reading, ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, drawing, draw_access);
            layout = drawn;
            if (source_layout != readable)
                use(source, std::exchange(source_layout, readable), readable, drawing, ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, reading, ACCESS_2_SHADER_SAMPLED_READ_BIT);

            if (i) {
                attachment.imageView = to.view;
                attachment.loadOp = pass.clear ? ATTACHMENT_LOAD_OP_CLEAR : ATTACHMENT_LOAD_OP_LOAD;
                std::fill(std::begin(attachment.clearValue), std::end(attachment.clearValue), 0.0f);
            }
            const Area &a = pass.area;
            Rect2D part = {{a.left - pass.x, a.top - pass.y}, {static_cast<std::uint32_t>(a.width()), static_cast<std::uint32_t>(a.height())}};
            constants.width = static_cast<float>(to.width), constants.height = static_cast<float>(to.height);
            constants.x = static_cast<float>(pass.x), constants.y = static_cast<float>(pass.y);
            Viewport viewport = {0, 0, constants.width, constants.height, 0, 1};
            RenderingInfo rendering = {.renderArea = part, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &attachment};
            f_.CmdBeginRendering(commands_, &rendering);
            f_.CmdSetViewport(commands_, 0, 1, &viewport);
            f_.CmdSetScissor(commands_, 0, 1, &part);
            f_.CmdPushConstants(commands_, layout_, SHADER_STAGE_VERTEX_BIT | SHADER_STAGE_FRAGMENT_BIT, 0, sizeof constants, &constants);
            f_.CmdBindDescriptorSets(commands_, PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, from ? &from->set : &target_set_, 0, nullptr);
            f_.CmdBindPipeline(commands_, PIPELINE_BIND_POINT_GRAPHICS, pipelines_[pass.replace][target.format == FORMAT_B8G8R8A8_UNORM]);
            if (pass.count) f_.CmdDraw(commands_, pass.count * 6, 1, pass.first * 6, 0);
            f_.CmdEndRendering(commands_);
        }
        if (target_layout != drawn) use(target, target_layout, drawn, reading, 0, drawing, draw_access);

        if (to_pixels) {
            use(target, IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, drawing, draw_access, copying,
                ACCESS_2_TRANSFER_READ_BIT);
            f_.CmdCopyImageToBuffer(commands_, target.image, IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pixels_.buffer, 1, &whole);
            MemoryBarrier2 read = {.srcStageMask = copying, .srcAccessMask = ACCESS_2_TRANSFER_WRITE_BIT,
                                   .dstStageMask = PIPELINE_STAGE_2_HOST_BIT, .dstAccessMask = ACCESS_2_HOST_READ_BIT};
            DependencyInfo info = {.memoryBarrierCount = 1, .pMemoryBarriers = &read};
            f_.CmdPipelineBarrier2(commands_, &info);
        } else use(target, IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, IMAGE_LAYOUT_GENERAL, drawing, draw_access, 0, 0, true);
        check(f_.EndCommandBuffer(commands_), "recording commands");

        SubmitInfo submit = {.commandBufferCount = 1, .pCommandBuffers = &commands_};
        check(f_.QueueSubmit(queue_, 1, &submit, fence_), "drawing");
        check(f_.WaitForFences(device_, 1, &fence_, 1, ~std::uint64_t{0}), "waiting for the GPU");
        check(f_.ResetFences(device_, 1, &fence_), "waiting for the GPU");
        destroy(new_pictures_);
        tiler_.finished();
    }

    Library library_;
    Functions &f_ = library_.f;
    PhysicalDevice physical_ = nullptr;
    PhysicalDeviceProperties properties_ = {};
    PhysicalDeviceMemoryProperties memory_ = {};
    std::uint32_t family_ = 0; // of the queue
    Device device_ = nullptr;
    Queue queue_ = nullptr;
    Handle pool_ = 0, fence_ = 0, layout_ = 0, vertex_ = 0, fragment_ = 0, set_layout_ = 0, descriptors_ = 0;
    Handle pipelines_[2][2] = {}; // whether they replace pixels, and whether red and blue are swapped
    bool can_replace_ = false;
    CommandBuffer commands_ = nullptr;

    gpu::Tiler tiler_;
    gpu::Frame frame_;
    Buffer data_;   // the frame, for the shaders
    Buffer pixels_; // to and from the image
    Buffer kept_, new_pictures_; // the pictures that stay, and on their way there
    Target target_;
    Handle target_set_ = 0; // as Layer::set, but only up to date if the frame needs it
    std::vector<Layer> layers_;

    struct Shared {
        std::weak_ptr<window::SharedImage> image;
        Target target;
    };
    struct Shown {
        const Scene *scene = nullptr;
        Color background;
    };
    const std::uint64_t id_ = window::new_source_id();
    std::uint64_t files_[2] = {}; // the numbers of the GPU in /dev/dri
    std::vector<DrmFormatModifierPropertiesEXT> modifiers_;
    std::vector<Shared> shared_;
    Shown shown_; // by show()
};

} // namespace
} // namespace vk

std::vector<std::string> vulkan_devices() {
    std::vector<std::string> names;
    try {
        for (const vk::Library::Found &found : vk::Library().devices()) names.push_back(found.properties.deviceName);
    } catch (const std::runtime_error &) { // there is no driver
    }
    return names;
}

std::unique_ptr<Renderer> vulkan_renderer(const std::string &device) {
    return std::make_unique<vk::VulkanRenderer>(device);
}

std::unique_ptr<Renderer> window::vulkan_renderer_on(std::uint64_t device) { return std::make_unique<vk::VulkanRenderer>("", device); }

} // namespace gesso
