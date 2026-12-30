// The small part of Vulkan 1.3 that gesso uses, so that it does not need the
// headers of Vulkan. Names are those of Vulkan without Vk or VK_. Only what is
// not 0 is named. `make test-vulkan` compares everything here with the real headers.
#pragma once
#include <cstdint>

namespace gesso::vk {

using Flags = std::uint32_t;
using Flags2 = std::uint64_t;
using Enum = std::int32_t;
using Bool32 = std::uint32_t;
using DeviceSize = std::uint64_t;
using DeviceAddress = std::uint64_t;
using Handle = std::uint64_t;    // of objects that belong to a device
using Instance = struct Instance_ *;
using PhysicalDevice = struct PhysicalDevice_ *;
using Device = struct Device_ *;
using Queue = struct Queue_ *;
using CommandBuffer = struct CommandBuffer_ *;
static_assert(sizeof(void *) == 8);

constexpr std::uint32_t api_version_1_3 = 1u << 22 | 3u << 12;

constexpr Enum FORMAT_R8G8B8A8_UNORM = 37;
constexpr Enum FORMAT_B8G8R8A8_UNORM = 44;
constexpr Enum PHYSICAL_DEVICE_TYPE_CPU = 4;
constexpr Enum IMAGE_TYPE_2D = 1;
constexpr Enum IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT = 1000158000;
constexpr Enum IMAGE_VIEW_TYPE_2D = 1;
constexpr Enum IMAGE_LAYOUT_GENERAL = 1;
constexpr Enum IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL = 2;
constexpr Enum IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL = 5;
constexpr Enum IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL = 6;
constexpr Enum IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL = 7;
constexpr Enum BLEND_FACTOR_ONE = 1;
constexpr Enum BLEND_FACTOR_ONE_MINUS_SRC_ALPHA = 7;
constexpr Enum BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA = 18;
constexpr Enum DYNAMIC_STATE_VIEWPORT = 0;
constexpr Enum DYNAMIC_STATE_SCISSOR = 1;
constexpr Enum PRIMITIVE_TOPOLOGY_TRIANGLE_LIST = 3;
constexpr Enum DESCRIPTOR_TYPE_SAMPLED_IMAGE = 2;
constexpr Enum PIPELINE_BIND_POINT_GRAPHICS = 0;
constexpr Enum ATTACHMENT_LOAD_OP_LOAD = 0;
constexpr Enum ATTACHMENT_LOAD_OP_CLEAR = 1;
constexpr Flags SAMPLE_COUNT_1_BIT = 1;
constexpr Flags IMAGE_USAGE_TRANSFER_SRC_BIT = 1;
constexpr Flags IMAGE_USAGE_TRANSFER_DST_BIT = 2;
constexpr Flags IMAGE_USAGE_SAMPLED_BIT = 4;
constexpr Flags IMAGE_USAGE_COLOR_ATTACHMENT_BIT = 16;
constexpr Flags IMAGE_ASPECT_COLOR_BIT = 1;
constexpr Flags IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT = 0x80;
constexpr Flags FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT = 0x100;
constexpr Flags EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT = 0x200;
constexpr Flags QUEUE_FAMILY_IGNORED = 0xffffffff;
constexpr Flags QUEUE_FAMILY_FOREIGN_EXT = 0xfffffffd;
constexpr Flags MEMORY_PROPERTY_DEVICE_LOCAL_BIT = 1;
constexpr Flags MEMORY_PROPERTY_HOST_VISIBLE_BIT = 2;
constexpr Flags MEMORY_PROPERTY_HOST_COHERENT_BIT = 4;
constexpr Flags MEMORY_PROPERTY_HOST_CACHED_BIT = 8;
constexpr Flags MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT = 2;
constexpr Flags QUEUE_GRAPHICS_BIT = 1;
constexpr Flags SHADER_STAGE_VERTEX_BIT = 1;
constexpr Flags SHADER_STAGE_FRAGMENT_BIT = 16;
constexpr Flags BUFFER_USAGE_TRANSFER_SRC_BIT = 1;
constexpr Flags BUFFER_USAGE_TRANSFER_DST_BIT = 2;
constexpr Flags BUFFER_USAGE_STORAGE_BUFFER_BIT = 0x20;
constexpr Flags BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT = 0x20000;
constexpr Flags COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT = 2;
constexpr Flags COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT = 1;
constexpr Flags2 PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT = 0x80;
constexpr Flags2 PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT = 0x400;
constexpr Flags2 PIPELINE_STAGE_2_HOST_BIT = 0x4000;
constexpr Flags2 PIPELINE_STAGE_2_COPY_BIT = 0x100000000;
constexpr Flags2 ACCESS_2_COLOR_ATTACHMENT_READ_BIT = 0x80;
constexpr Flags2 ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT = 0x100;
constexpr Flags2 ACCESS_2_TRANSFER_READ_BIT = 0x800;
constexpr Flags2 ACCESS_2_TRANSFER_WRITE_BIT = 0x1000;
constexpr Flags2 ACCESS_2_HOST_READ_BIT = 0x2000;
constexpr Flags2 ACCESS_2_SHADER_SAMPLED_READ_BIT = 0x100000000;
constexpr Flags2 ACCESS_2_SHADER_STORAGE_READ_BIT = 0x200000000;

struct Offset2D { std::int32_t x, y; };
struct Extent2D { std::uint32_t width, height; };
struct Offset3D { std::int32_t x, y, z; };
struct Extent3D { std::uint32_t width, height, depth; };
struct Rect2D { Offset2D offset; Extent2D extent; };
struct Viewport { float x, y, width, height, minDepth, maxDepth; };
struct MemoryType { Flags propertyFlags; std::uint32_t heapIndex; };
struct MemoryHeap { DeviceSize size; Flags flags; };
struct MemoryRequirements { DeviceSize size, alignment; std::uint32_t memoryTypeBits; };
struct ImageSubresourceRange { Flags aspectMask; std::uint32_t baseMipLevel, levelCount, baseArrayLayer, layerCount; };
struct ImageSubresourceLayers { Flags aspectMask; std::uint32_t mipLevel, baseArrayLayer, layerCount; };
struct BufferImageCopy {
    DeviceSize bufferOffset = {};
    std::uint32_t bufferRowLength = {}, bufferImageHeight = {};
    ImageSubresourceLayers imageSubresource = {};
    Offset3D imageOffset = {};
    Extent3D imageExtent = {};
};
struct BufferCopy { DeviceSize srcOffset, dstOffset, size; };
struct ImageSubresource { Flags aspectMask; std::uint32_t mipLevel, arrayLayer; };
struct SubresourceLayout { DeviceSize offset, size, rowPitch, arrayPitch, depthPitch; };
struct ExtensionProperties { char extensionName[256]; std::uint32_t specVersion; };
struct FormatProperties { Flags linearTilingFeatures, optimalTilingFeatures, bufferFeatures; };
struct ImageFormatProperties {
    Extent3D maxExtent;
    std::uint32_t maxMipLevels, maxArrayLayers;
    Flags sampleCounts;
    DeviceSize maxResourceSize;
};
struct DrmFormatModifierPropertiesEXT {
    std::uint64_t drmFormatModifier;
    std::uint32_t drmFormatModifierPlaneCount;
    Flags drmFormatModifierTilingFeatures;
};
struct PushConstantRange { Flags stageFlags; std::uint32_t offset, size; };
struct DescriptorSetLayoutBinding {
    std::uint32_t binding = {};
    Enum descriptorType = {};
    std::uint32_t descriptorCount = {};
    Flags stageFlags = {};
    const Handle *pImmutableSamplers = {};
};
struct DescriptorPoolSize { Enum type; std::uint32_t descriptorCount; };
struct DescriptorImageInfo { Handle sampler, imageView; Enum imageLayout; };
struct QueueFamilyProperties {
    Flags queueFlags;
    std::uint32_t queueCount, timestampValidBits;
    Extent3D minImageTransferGranularity;
};
struct PhysicalDeviceMemoryProperties {
    std::uint32_t memoryTypeCount;
    MemoryType memoryTypes[32];
    std::uint32_t memoryHeapCount;
    MemoryHeap memoryHeaps[16];
};
struct PhysicalDeviceProperties {
    std::uint32_t apiVersion, driverVersion, vendorID, deviceID;
    Enum deviceType;
    char deviceName[256];
    std::uint8_t pipelineCacheUUID[16];
    alignas(8) std::uint32_t limits[126]; // a structure; [1] is maxImageDimension2D
    std::uint32_t sparseProperties[5];    // a structure
};

// From here on, all structures begin with their type.
struct ApplicationInfo {
    Enum sType = 0;
    const void *pNext = {};
    const char *pApplicationName = {};
    std::uint32_t applicationVersion = {};
    const char *pEngineName = {};
    std::uint32_t engineVersion = {}, apiVersion = {};
};
struct InstanceCreateInfo {
    Enum sType = 1;
    const void *pNext = {};
    Flags flags = {};
    const ApplicationInfo *pApplicationInfo = {};
    std::uint32_t enabledLayerCount = {};
    const char *const *ppEnabledLayerNames = {};
    std::uint32_t enabledExtensionCount = {};
    const char *const *ppEnabledExtensionNames = {};
};
struct DeviceQueueCreateInfo {
    Enum sType = 2;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t queueFamilyIndex = {}, queueCount = {};
    const float *pQueuePriorities = {};
};
struct PhysicalDeviceFeatures {
    Bool32 robustBufferAccess = {}, fullDrawIndexUint32 = {}, imageCubeArray = {}, independentBlend = {};
    Bool32 geometryShader = {}, tessellationShader = {}, sampleRateShading = {}, dualSrcBlend = {}, logicOp = {};
    Bool32 multiDrawIndirect = {}, drawIndirectFirstInstance = {}, depthClamp = {}, depthBiasClamp = {};
    Bool32 fillModeNonSolid = {}, depthBounds = {}, wideLines = {}, largePoints = {}, alphaToOne = {};
    Bool32 multiViewport = {}, samplerAnisotropy = {}, textureCompressionETC2 = {}, textureCompressionASTC_LDR = {};
    Bool32 textureCompressionBC = {}, occlusionQueryPrecise = {}, pipelineStatisticsQuery = {};
    Bool32 vertexPipelineStoresAndAtomics = {}, fragmentStoresAndAtomics = {};
    Bool32 shaderTessellationAndGeometryPointSize = {}, shaderImageGatherExtended = {};
    Bool32 shaderStorageImageExtendedFormats = {}, shaderStorageImageMultisample = {};
    Bool32 shaderStorageImageReadWithoutFormat = {}, shaderStorageImageWriteWithoutFormat = {};
    Bool32 shaderUniformBufferArrayDynamicIndexing = {}, shaderSampledImageArrayDynamicIndexing = {};
    Bool32 shaderStorageBufferArrayDynamicIndexing = {}, shaderStorageImageArrayDynamicIndexing = {};
    Bool32 shaderClipDistance = {}, shaderCullDistance = {}, shaderFloat64 = {}, shaderInt64 = {}, shaderInt16 = {};
    Bool32 shaderResourceResidency = {}, shaderResourceMinLod = {}, sparseBinding = {}, sparseResidencyBuffer = {};
    Bool32 sparseResidencyImage2D = {}, sparseResidencyImage3D = {}, sparseResidency2Samples = {};
    Bool32 sparseResidency4Samples = {}, sparseResidency8Samples = {}, sparseResidency16Samples = {};
    Bool32 sparseResidencyAliased = {}, variableMultisampleRate = {}, inheritedQueries = {};
};
struct DeviceCreateInfo {
    Enum sType = 3;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t queueCreateInfoCount = {};
    const DeviceQueueCreateInfo *pQueueCreateInfos = {};
    std::uint32_t enabledLayerCount = {};
    const char *const *ppEnabledLayerNames = {};
    std::uint32_t enabledExtensionCount = {};
    const char *const *ppEnabledExtensionNames = {};
    const void *pEnabledFeatures = {};
};
struct PhysicalDeviceBufferDeviceAddressFeatures {
    Enum sType = 1000257000;
    void *pNext = {};
    Bool32 bufferDeviceAddress = {}, bufferDeviceAddressCaptureReplay = {}, bufferDeviceAddressMultiDevice = {};
};
struct PhysicalDeviceDynamicRenderingFeatures {
    Enum sType = 1000044003;
    void *pNext = {};
    Bool32 dynamicRendering = {};
};
struct PhysicalDeviceSynchronization2Features {
    Enum sType = 1000314007;
    void *pNext = {};
    Bool32 synchronization2 = {};
};
struct SubmitInfo {
    Enum sType = 4;
    const void *pNext = {};
    std::uint32_t waitSemaphoreCount = {};
    const Handle *pWaitSemaphores = {};
    const Flags *pWaitDstStageMask = {};
    std::uint32_t commandBufferCount = {};
    const CommandBuffer *pCommandBuffers = {};
    std::uint32_t signalSemaphoreCount = {};
    const Handle *pSignalSemaphores = {};
};
struct MemoryAllocateInfo {
    Enum sType = 5;
    const void *pNext = {};
    DeviceSize allocationSize = {};
    std::uint32_t memoryTypeIndex = {};
};
struct MemoryAllocateFlagsInfo {
    Enum sType = 1000060000;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t deviceMask = {};
};
struct FenceCreateInfo {
    Enum sType = 8;
    const void *pNext = {};
    Flags flags = {};
};
struct BufferCreateInfo {
    Enum sType = 12;
    const void *pNext = {};
    Flags flags = {};
    DeviceSize size = {};
    Flags usage = {};
    Enum sharingMode = {};
    std::uint32_t queueFamilyIndexCount = {};
    const std::uint32_t *pQueueFamilyIndices = {};
};
struct BufferDeviceAddressInfo {
    Enum sType = 1000244001;
    const void *pNext = {};
    Handle buffer = {};
};
struct ImageCreateInfo {
    Enum sType = 14;
    const void *pNext = {};
    Flags flags = {};
    Enum imageType = {}, format = {};
    Extent3D extent = {};
    std::uint32_t mipLevels = {}, arrayLayers = {};
    Flags samples = {};
    Enum tiling = {};
    Flags usage = {};
    Enum sharingMode = {};
    std::uint32_t queueFamilyIndexCount = {};
    const std::uint32_t *pQueueFamilyIndices = {};
    Enum initialLayout = {};
};
struct ImageViewCreateInfo {
    Enum sType = 15;
    const void *pNext = {};
    Flags flags = {};
    Handle image = {};
    Enum viewType = {}, format = {};
    Enum components[4] = {};
    ImageSubresourceRange subresourceRange = {};
};
struct ShaderModuleCreateInfo {
    Enum sType = 16;
    const void *pNext = {};
    Flags flags = {};
    std::size_t codeSize = {};
    const std::uint32_t *pCode = {};
};
struct PipelineShaderStageCreateInfo {
    Enum sType = 18;
    const void *pNext = {};
    Flags flags = {}, stage = {};
    Handle module = {};
    const char *pName = {};
    const void *pSpecializationInfo = {};
};
struct PipelineVertexInputStateCreateInfo {
    Enum sType = 19;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t vertexBindingDescriptionCount = {};
    const void *pVertexBindingDescriptions = {};
    std::uint32_t vertexAttributeDescriptionCount = {};
    const void *pVertexAttributeDescriptions = {};
};
struct PipelineInputAssemblyStateCreateInfo {
    Enum sType = 20;
    const void *pNext = {};
    Flags flags = {};
    Enum topology = {};
    Bool32 primitiveRestartEnable = {};
};
struct PipelineViewportStateCreateInfo {
    Enum sType = 22;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t viewportCount = {};
    const Viewport *pViewports = {};
    std::uint32_t scissorCount = {};
    const Rect2D *pScissors = {};
};
struct PipelineRasterizationStateCreateInfo {
    Enum sType = 23;
    const void *pNext = {};
    Flags flags = {};
    Bool32 depthClampEnable = {}, rasterizerDiscardEnable = {};
    Enum polygonMode = {};
    Flags cullMode = {};
    Enum frontFace = {};
    Bool32 depthBiasEnable = {};
    float depthBiasConstantFactor = {}, depthBiasClamp = {}, depthBiasSlopeFactor = {}, lineWidth = {};
};
struct PipelineMultisampleStateCreateInfo {
    Enum sType = 24;
    const void *pNext = {};
    Flags flags = {}, rasterizationSamples = {};
    Bool32 sampleShadingEnable = {};
    float minSampleShading = {};
    const std::uint32_t *pSampleMask = {};
    Bool32 alphaToCoverageEnable = {}, alphaToOneEnable = {};
};
struct PipelineColorBlendAttachmentState {
    Bool32 blendEnable = {};
    Enum srcColorBlendFactor = {}, dstColorBlendFactor = {}, colorBlendOp = {}, srcAlphaBlendFactor = {}, dstAlphaBlendFactor = {}, alphaBlendOp = {};
    Flags colorWriteMask = {};
};
struct PipelineColorBlendStateCreateInfo {
    Enum sType = 26;
    const void *pNext = {};
    Flags flags = {};
    Bool32 logicOpEnable = {};
    Enum logicOp = {};
    std::uint32_t attachmentCount = {};
    const PipelineColorBlendAttachmentState *pAttachments = {};
    float blendConstants[4] = {};
};
struct PipelineDynamicStateCreateInfo {
    Enum sType = 27;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t dynamicStateCount = {};
    const Enum *pDynamicStates = {};
};
struct GraphicsPipelineCreateInfo {
    Enum sType = 28;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t stageCount = {};
    const PipelineShaderStageCreateInfo *pStages = {};
    const PipelineVertexInputStateCreateInfo *pVertexInputState = {};
    const PipelineInputAssemblyStateCreateInfo *pInputAssemblyState = {};
    const void *pTessellationState = {};
    const PipelineViewportStateCreateInfo *pViewportState = {};
    const PipelineRasterizationStateCreateInfo *pRasterizationState = {};
    const PipelineMultisampleStateCreateInfo *pMultisampleState = {};
    const void *pDepthStencilState = {};
    const PipelineColorBlendStateCreateInfo *pColorBlendState = {};
    const PipelineDynamicStateCreateInfo *pDynamicState = {};
    Handle layout = {}, renderPass = {};
    std::uint32_t subpass = {};
    Handle basePipelineHandle = {};
    std::int32_t basePipelineIndex = {};
};
struct PipelineLayoutCreateInfo {
    Enum sType = 30;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t setLayoutCount = {};
    const Handle *pSetLayouts = {};
    std::uint32_t pushConstantRangeCount = {};
    const PushConstantRange *pPushConstantRanges = {};
};
struct DescriptorSetLayoutCreateInfo {
    Enum sType = 32;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t bindingCount = {};
    const DescriptorSetLayoutBinding *pBindings = {};
};
struct DescriptorPoolCreateInfo {
    Enum sType = 33;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t maxSets = {}, poolSizeCount = {};
    const DescriptorPoolSize *pPoolSizes = {};
};
struct DescriptorSetAllocateInfo {
    Enum sType = 34;
    const void *pNext = {};
    Handle descriptorPool = {};
    std::uint32_t descriptorSetCount = {};
    const Handle *pSetLayouts = {};
};
struct WriteDescriptorSet {
    Enum sType = 35;
    const void *pNext = {};
    Handle dstSet = {};
    std::uint32_t dstBinding = {}, dstArrayElement = {}, descriptorCount = {};
    Enum descriptorType = {};
    const DescriptorImageInfo *pImageInfo = {};
    const void *pBufferInfo = {}, *pTexelBufferView = {};
};
struct PipelineRenderingCreateInfo {
    Enum sType = 1000044002;
    const void *pNext = {};
    std::uint32_t viewMask = {}, colorAttachmentCount = {};
    const Enum *pColorAttachmentFormats = {};
    Enum depthAttachmentFormat = {}, stencilAttachmentFormat = {};
};
struct CommandPoolCreateInfo {
    Enum sType = 39;
    const void *pNext = {};
    Flags flags = {};
    std::uint32_t queueFamilyIndex = {};
};
struct CommandBufferAllocateInfo {
    Enum sType = 40;
    const void *pNext = {};
    Handle commandPool = {};
    Enum level = {};
    std::uint32_t commandBufferCount = {};
};
struct CommandBufferBeginInfo {
    Enum sType = 42;
    const void *pNext = {};
    Flags flags = {};
    const void *pInheritanceInfo = {};
};
struct RenderingAttachmentInfo {
    Enum sType = 1000044001;
    const void *pNext = {};
    Handle imageView = {};
    Enum imageLayout = {};
    Flags resolveMode = {};
    Handle resolveImageView = {};
    Enum resolveImageLayout = {}, loadOp = {}, storeOp = {};
    float clearValue[4] = {};
};
struct RenderingInfo {
    Enum sType = 1000044000;
    const void *pNext = {};
    Flags flags = {};
    Rect2D renderArea = {};
    std::uint32_t layerCount = {}, viewMask = {}, colorAttachmentCount = {};
    const RenderingAttachmentInfo *pColorAttachments = {};
    const void *pDepthAttachment = {}, *pStencilAttachment = {};
};
struct MemoryBarrier2 {
    Enum sType = 1000314000;
    const void *pNext = {};
    Flags2 srcStageMask = {}, srcAccessMask = {}, dstStageMask = {}, dstAccessMask = {};
};
struct ImageMemoryBarrier2 {
    Enum sType = 1000314002;
    const void *pNext = {};
    Flags2 srcStageMask = {}, srcAccessMask = {}, dstStageMask = {}, dstAccessMask = {};
    Enum oldLayout = {}, newLayout = {};
    std::uint32_t srcQueueFamilyIndex = {}, dstQueueFamilyIndex = {};
    Handle image = {};
    ImageSubresourceRange subresourceRange = {};
};
struct DependencyInfo {
    Enum sType = 1000314003;
    const void *pNext = {};
    Flags dependencyFlags = {};
    std::uint32_t memoryBarrierCount = {};
    const MemoryBarrier2 *pMemoryBarriers = {};
    std::uint32_t bufferMemoryBarrierCount = {};
    const void *pBufferMemoryBarriers = {};
    std::uint32_t imageMemoryBarrierCount = {};
    const ImageMemoryBarrier2 *pImageMemoryBarriers = {};
};

// For images that other programs can use too.
struct PhysicalDeviceProperties2 {
    Enum sType = 1000059001;
    void *pNext = {};
    PhysicalDeviceProperties properties = {};
};
struct PhysicalDeviceDrmPropertiesEXT {
    Enum sType = 1000353000;
    void *pNext = {};
    Bool32 hasPrimary = {}, hasRender = {};
    std::int64_t primaryMajor = {}, primaryMinor = {}, renderMajor = {}, renderMinor = {};
};
struct FormatProperties2 {
    Enum sType = 1000059002;
    void *pNext = {};
    FormatProperties formatProperties = {};
};
struct DrmFormatModifierPropertiesListEXT {
    Enum sType = 1000158000;
    void *pNext = {};
    std::uint32_t drmFormatModifierCount = {};
    DrmFormatModifierPropertiesEXT *pDrmFormatModifierProperties = {};
};
struct PhysicalDeviceImageFormatInfo2 {
    Enum sType = 1000059004;
    const void *pNext = {};
    Enum format = {}, type = {}, tiling = {};
    Flags usage = {}, flags = {};
};
struct PhysicalDeviceExternalImageFormatInfo {
    Enum sType = 1000071000;
    const void *pNext = {};
    Flags handleType = {};
};
struct PhysicalDeviceImageDrmFormatModifierInfoEXT {
    Enum sType = 1000158002;
    const void *pNext = {};
    std::uint64_t drmFormatModifier = {};
    Enum sharingMode = {};
    std::uint32_t queueFamilyIndexCount = {};
    const std::uint32_t *pQueueFamilyIndices = {};
};
struct ImageFormatProperties2 {
    Enum sType = 1000059003;
    void *pNext = {};
    ImageFormatProperties imageFormatProperties = {};
};
struct ExternalMemoryImageCreateInfo {
    Enum sType = 1000072001;
    const void *pNext = {};
    Flags handleTypes = {};
};
struct ImageDrmFormatModifierListCreateInfoEXT {
    Enum sType = 1000158003;
    const void *pNext = {};
    std::uint32_t drmFormatModifierCount = {};
    const std::uint64_t *pDrmFormatModifiers = {};
};
struct ImageDrmFormatModifierPropertiesEXT {
    Enum sType = 1000158005;
    void *pNext = {};
    std::uint64_t drmFormatModifier = {};
};
struct ExportMemoryAllocateInfo {
    Enum sType = 1000072002;
    const void *pNext = {};
    Flags handleTypes = {};
};
struct MemoryDedicatedAllocateInfo {
    Enum sType = 1000127001;
    const void *pNext = {};
    Handle image = {}, buffer = {};
};
struct MemoryGetFdInfoKHR {
    Enum sType = 1000074002;
    const void *pNext = {};
    Handle memory = {};
    Flags handleType = {};
};

// The functions: X(name, result, arguments). The allocator is always null.
using Allocator = const void *;
using Function = void (*)();
#define GESSO_VK_INSTANCE_FUNCTIONS(X)                                                                           \
    X(DestroyInstance, void, (Instance, Allocator))                                                              \
    X(EnumeratePhysicalDevices, Enum, (Instance, std::uint32_t *, PhysicalDevice *))                             \
    X(GetPhysicalDeviceProperties, void, (PhysicalDevice, PhysicalDeviceProperties *))                           \
    X(GetPhysicalDeviceFeatures, void, (PhysicalDevice, PhysicalDeviceFeatures *))                               \
    X(GetPhysicalDeviceMemoryProperties, void, (PhysicalDevice, PhysicalDeviceMemoryProperties *))               \
    X(GetPhysicalDeviceQueueFamilyProperties, void, (PhysicalDevice, std::uint32_t *, QueueFamilyProperties *))  \
    X(GetPhysicalDeviceProperties2, void, (PhysicalDevice, PhysicalDeviceProperties2 *))                         \
    X(GetPhysicalDeviceFormatProperties2, void, (PhysicalDevice, Enum, FormatProperties2 *))                     \
    X(GetPhysicalDeviceImageFormatProperties2, Enum, (PhysicalDevice, const PhysicalDeviceImageFormatInfo2 *, ImageFormatProperties2 *)) \
    X(EnumerateDeviceExtensionProperties, Enum, (PhysicalDevice, const char *, std::uint32_t *, ExtensionProperties *)) \
    X(GetDeviceProcAddr, Function, (Device, const char *))                                                       \
    X(GetImageSubresourceLayout, void, (Device, Handle, const ImageSubresource *, SubresourceLayout *))          \
    X(CreateDevice, Enum, (PhysicalDevice, const DeviceCreateInfo *, Allocator, Device *))                       \
    X(DestroyDevice, void, (Device, Allocator))                                                                  \
    X(DeviceWaitIdle, Enum, (Device))                                                                            \
    X(GetDeviceQueue, void, (Device, std::uint32_t, std::uint32_t, Queue *))                                     \
    X(QueueSubmit, Enum, (Queue, std::uint32_t, const SubmitInfo *, Handle))                                     \
    X(AllocateMemory, Enum, (Device, const MemoryAllocateInfo *, Allocator, Handle *))                           \
    X(FreeMemory, void, (Device, Handle, Allocator))                                                             \
    X(MapMemory, Enum, (Device, Handle, DeviceSize, DeviceSize, Flags, void **))                                 \
    X(CreateBuffer, Enum, (Device, const BufferCreateInfo *, Allocator, Handle *))                               \
    X(DestroyBuffer, void, (Device, Handle, Allocator))                                                          \
    X(GetBufferMemoryRequirements, void, (Device, Handle, MemoryRequirements *))                                 \
    X(BindBufferMemory, Enum, (Device, Handle, Handle, DeviceSize))                                              \
    X(GetBufferDeviceAddress, DeviceAddress, (Device, const BufferDeviceAddressInfo *))                          \
    X(CreateImage, Enum, (Device, const ImageCreateInfo *, Allocator, Handle *))                                 \
    X(DestroyImage, void, (Device, Handle, Allocator))                                                           \
    X(GetImageMemoryRequirements, void, (Device, Handle, MemoryRequirements *))                                  \
    X(BindImageMemory, Enum, (Device, Handle, Handle, DeviceSize))                                               \
    X(CreateImageView, Enum, (Device, const ImageViewCreateInfo *, Allocator, Handle *))                         \
    X(DestroyImageView, void, (Device, Handle, Allocator))                                                       \
    X(CreateFence, Enum, (Device, const FenceCreateInfo *, Allocator, Handle *))                                 \
    X(DestroyFence, void, (Device, Handle, Allocator))                                                           \
    X(ResetFences, Enum, (Device, std::uint32_t, const Handle *))                                                \
    X(WaitForFences, Enum, (Device, std::uint32_t, const Handle *, Bool32, std::uint64_t))                       \
    X(CreateShaderModule, Enum, (Device, const ShaderModuleCreateInfo *, Allocator, Handle *))                   \
    X(DestroyShaderModule, void, (Device, Handle, Allocator))                                                    \
    X(CreatePipelineLayout, Enum, (Device, const PipelineLayoutCreateInfo *, Allocator, Handle *))               \
    X(DestroyPipelineLayout, void, (Device, Handle, Allocator))                                                  \
    X(CreateDescriptorSetLayout, Enum, (Device, const DescriptorSetLayoutCreateInfo *, Allocator, Handle *))     \
    X(DestroyDescriptorSetLayout, void, (Device, Handle, Allocator))                                             \
    X(CreateDescriptorPool, Enum, (Device, const DescriptorPoolCreateInfo *, Allocator, Handle *))               \
    X(DestroyDescriptorPool, void, (Device, Handle, Allocator))                                                  \
    X(AllocateDescriptorSets, Enum, (Device, const DescriptorSetAllocateInfo *, Handle *))                       \
    X(UpdateDescriptorSets, void, (Device, std::uint32_t, const WriteDescriptorSet *, std::uint32_t, const void *)) \
    X(CreateGraphicsPipelines, Enum,                                                                             \
      (Device, Handle, std::uint32_t, const GraphicsPipelineCreateInfo *, Allocator, Handle *))                  \
    X(DestroyPipeline, void, (Device, Handle, Allocator))                                                        \
    X(CreateCommandPool, Enum, (Device, const CommandPoolCreateInfo *, Allocator, Handle *))                     \
    X(DestroyCommandPool, void, (Device, Handle, Allocator))                                                     \
    X(AllocateCommandBuffers, Enum, (Device, const CommandBufferAllocateInfo *, CommandBuffer *))                \
    X(BeginCommandBuffer, Enum, (CommandBuffer, const CommandBufferBeginInfo *))                                 \
    X(EndCommandBuffer, Enum, (CommandBuffer))                                                                   \
    X(CmdPipelineBarrier2, void, (CommandBuffer, const DependencyInfo *))                                        \
    X(CmdCopyBuffer, void, (CommandBuffer, Handle, Handle, std::uint32_t, const BufferCopy *))              \
    X(CmdCopyBufferToImage, void, (CommandBuffer, Handle, Handle, Enum, std::uint32_t, const BufferImageCopy *)) \
    X(CmdCopyImageToBuffer, void, (CommandBuffer, Handle, Enum, Handle, std::uint32_t, const BufferImageCopy *)) \
    X(CmdBeginRendering, void, (CommandBuffer, const RenderingInfo *))                                           \
    X(CmdEndRendering, void, (CommandBuffer))                                                                    \
    X(CmdBindPipeline, void, (CommandBuffer, Enum, Handle))                                                      \
    X(CmdBindDescriptorSets, void,                                                                               \
      (CommandBuffer, Enum, Handle, std::uint32_t, std::uint32_t, const Handle *, std::uint32_t, const std::uint32_t *)) \
    X(CmdSetViewport, void, (CommandBuffer, std::uint32_t, std::uint32_t, const Viewport *))                     \
    X(CmdSetScissor, void, (CommandBuffer, std::uint32_t, std::uint32_t, const Rect2D *))                        \
    X(CmdPushConstants, void, (CommandBuffer, Handle, Flags, std::uint32_t, std::uint32_t, const void *))        \
    X(CmdDraw, void, (CommandBuffer, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t))

// Those that only some devices have. They are null if this one does not.
#define GESSO_VK_SHARING_FUNCTIONS(X)                                                                            \
    X(GetMemoryFdKHR, Enum, (Device, const MemoryGetFdInfoKHR *, int *))                                         \
    X(GetImageDrmFormatModifierPropertiesEXT, Enum, (Device, Handle, ImageDrmFormatModifierPropertiesEXT *))

struct Functions {
#define X(name, result, arguments) result(*name) arguments;
    GESSO_VK_INSTANCE_FUNCTIONS(X)
    GESSO_VK_SHARING_FUNCTIONS(X)
#undef X
};

} // namespace gesso::vk
