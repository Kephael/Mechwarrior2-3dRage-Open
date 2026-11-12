#include "mech2/vulkan_renderer.hpp"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace mech2 {
namespace {

const std::uint32_t kTriangleVert[] = {
#include "triangle.vert.inc"
};
const std::uint32_t kTriangleFrag[] = {
#include "triangle.frag.inc"
};
const std::uint32_t kLayerVert[] = {
#include "layer.vert.inc"
};
const std::uint32_t kLayerFrag[] = {
#include "layer.frag.inc"
};

void check(VkResult result, const char* what) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string("Vulkan: ") + what + " failed (VkResult " + std::to_string(result) + ")");
}

bool has_extension(VkPhysicalDevice device, const char* name) {
    std::uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, available.data());
    return std::any_of(available.begin(), available.end(), [name](const VkExtensionProperties& extension) {
        return std::strcmp(extension.extensionName, name) == 0;
    });
}

bool drives_a_screen(VkPhysicalDevice device) {
    if (!has_extension(device, VK_EXT_PHYSICAL_DEVICE_DRM_EXTENSION_NAME)) return false;
    VkPhysicalDeviceDrmPropertiesEXT drm{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    properties.pNext = &drm;
    vkGetPhysicalDeviceProperties2(device, &properties);
    return drm.hasPrimary && drm_card_has_screen("/sys/dev/char/" + std::to_string(drm.primaryMajor) + ':' +
                                                 std::to_string(drm.primaryMinor));
}

// One vertex as the shaders read it: C3D_VTCF's fields reordered, plus the texture slot and
// the ATI3DCIF state bits.
struct GpuVertex {
    float x, y, z, w, s, t, r, g, b, a;
    std::uint32_t texture, flags;
};
static_assert(sizeof(GpuVertex) == 48);

enum : std::uint32_t { kPerspective = 1, kBilinear = 2, kMasked = 4, kDecal = 8, kTextured = 16 };
constexpr std::uint32_t kLayerSlots = 16;        // Descriptor slots 0..15: the frame's CPU layers.
constexpr std::uint32_t kDescriptorCount = 16384; // Layers, then textures.
constexpr VkFormat kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
constexpr float kDepthScale = 4294967296.0f; // The shaders store depth * 2^-32.

struct Push {
    float inverse_width, inverse_height;
    std::uint32_t layer, unused;
};

struct Buffer {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkDeviceSize size{};
    void* mapped{};
    bool coherent{true};
};

struct ImageResource {
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
    int width{}, height{};
};

} // namespace

struct VulkanRenderer::Impl {
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    std::uint32_t queue_family{};
    VkPhysicalDeviceMemoryProperties memory_properties{};
    std::string name;
    bool conservative{}; // VK_EXT_conservative_rasterization: every touched pixel reaches the shader.

    std::optional<VulkanPresentTarget> target;
    VkSurfaceKHR surface{};
    VkSwapchainKHR swapchain{};
    VkFormat swapchain_format{};
    VkExtent2D swapchain_extent{};
    std::vector<VkImage> swapchain_images;
    bool swapchain_stale{true};

    VkCommandPool command_pool{};
    VkCommandBuffer command{};
    VkFence fence{};
    VkSemaphore acquired{}, rendered{};

    VkDescriptorSetLayout set_layout{};
    VkDescriptorPool descriptor_pool{};
    VkDescriptorSet descriptor_set{};
    VkPipelineLayout pipeline_layout{};
    VkRenderPass pass_clear{}, pass_load{};
    std::array<VkPipeline, 4> triangle_pipelines{}; // Bit 0 depth test, bit 1 alpha blend.
    VkPipeline layer_pipeline{};

    ImageResource color, depth;
    VkFramebuffer framebuffer{};
    std::array<ImageResource, kLayerSlots> layers;
    int width{}, height{};

    enum class Kind { Draw, Layer, ClearDepth, Fill };
    struct Command {
        Kind kind{};
        std::uint32_t pipeline{}, first{}, count{}, slot{};
        std::array<int, 4> bounds{};
        std::array<std::uint8_t, 3> color{}; // Fill
    };
    struct Upload {
        VkImage image{};
        int x{}, y{}, w{}, h{};
        VkDeviceSize offset{};
    };
    std::vector<GpuVertex> vertices;
    std::vector<Command> commands;
    std::vector<Upload> uploads;
    std::vector<std::uint8_t> staging;
    std::uint32_t next_layer{};
    bool submitted_this_frame{};

    Buffer vertex_buffer, staging_buffer, readback_buffer;

    struct Texture {
        ImageResource image;
        std::uint32_t slot{};
        const void* data{};
        std::size_t size{};
    };
    std::unordered_map<const Image*, Texture> textures;
    std::vector<ImageResource> retired;
    std::uint32_t next_slot{kLayerSlots};
    Stats stats;
    // MW2_VULKAN_STATS: per-frame means every 120 frames (what a frame costs the GPU path).
    const bool report_stats = std::getenv("MW2_VULKAN_STATS") != nullptr;
    Stats reported;
    std::uint64_t frames{};
    std::chrono::steady_clock::time_point report_start = std::chrono::steady_clock::now();

    explicit Impl(const VulkanPresentTarget* present) {
        if (present) target = *present;
        try {
            create_instance();
            if (target) {
                const auto raw = target->create_surface(reinterpret_cast<void*>(instance));
                if (!raw) throw std::runtime_error("Vulkan: the window gave no surface");
                surface = reinterpret_cast<VkSurfaceKHR>(raw);
            }
            pick_device();
            create_device();
            create_shared_objects();
        } catch (...) {
            destroy(); // A throwing constructor runs no destructor.
            throw;
        }
    }

    ~Impl() { destroy(); }

    void destroy() {
        if (device) vkDeviceWaitIdle(device);
        for (auto& [image, texture] : textures) destroy_image(texture.image);
        textures.clear();
        for (auto& image : retired) destroy_image(image);
        retired.clear();
        destroy_frame_targets();
        destroy_buffer(vertex_buffer);
        destroy_buffer(staging_buffer);
        destroy_buffer(readback_buffer);
        if (device) {
            for (auto pipeline : triangle_pipelines) vkDestroyPipeline(device, pipeline, nullptr);
            vkDestroyPipeline(device, layer_pipeline, nullptr);
            vkDestroyRenderPass(device, pass_clear, nullptr);
            vkDestroyRenderPass(device, pass_load, nullptr);
            vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
            vkDestroyDescriptorPool(device, descriptor_pool, nullptr);
            vkDestroyDescriptorSetLayout(device, set_layout, nullptr);
            vkDestroySemaphore(device, acquired, nullptr);
            vkDestroySemaphore(device, rendered, nullptr);
            vkDestroyFence(device, fence, nullptr);
            vkDestroyCommandPool(device, command_pool, nullptr);
            if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        device = VK_NULL_HANDLE;
        if (instance) {
            if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
            vkDestroyInstance(instance, nullptr);
        }
        surface = VK_NULL_HANDLE;
        instance = VK_NULL_HANDLE;
    }

    // ---- Setup -----------------------------------------------------------------------------

    void create_instance() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "mech2";
        app.pEngineName = "mech2";
        app.apiVersion = VK_API_VERSION_1_2;
        std::vector<const char*> extensions;
        if (target)
            for (const auto& extension : target->instance_extensions) extensions.push_back(extension.c_str());
        std::vector<const char*> layer_names;
        if (const char* validation = std::getenv("MW2_VULKAN_VALIDATION"); validation && *validation == '1') {
            std::uint32_t count = 0;
            vkEnumerateInstanceLayerProperties(&count, nullptr);
            std::vector<VkLayerProperties> available(count);
            vkEnumerateInstanceLayerProperties(&count, available.data());
            for (const auto& layer : available)
                if (std::strcmp(layer.layerName, "VK_LAYER_KHRONOS_validation") == 0)
                    layer_names.push_back("VK_LAYER_KHRONOS_validation");
        }
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        // macOS: the loader lists MoltenVK, a layered implementation, only when asked to.
        {
            std::uint32_t count = 0;
            vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
            std::vector<VkExtensionProperties> available(count);
            vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
            for (const auto& extension : available)
                if (std::strcmp(extension.extensionName, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME) == 0) {
                    extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
                    info.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
                }
        }
        info.pApplicationInfo = &app;
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        info.enabledLayerCount = static_cast<std::uint32_t>(layer_names.size());
        info.ppEnabledLayerNames = layer_names.data();
        check(vkCreateInstance(&info, nullptr, &instance), "vkCreateInstance");
    }

    bool suitable(VkPhysicalDevice candidate, std::uint32_t& family) const {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(candidate, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_2) return false;
        VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        features.pNext = &v12;
        vkGetPhysicalDeviceFeatures2(candidate, &features);
        if (!v12.runtimeDescriptorArray || !v12.shaderSampledImageArrayNonUniformIndexing ||
            !v12.descriptorBindingPartiallyBound || !v12.descriptorBindingSampledImageUpdateAfterBind ||
            !v12.descriptorBindingVariableDescriptorCount)
            return false;
        if (properties.limits.maxDescriptorSetSampledImages < 64) return false;
        std::uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());
        for (std::uint32_t i = 0; i < count; ++i) {
            if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
            if (surface) {
                VkBool32 present = VK_FALSE;
                vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &present);
                if (!present) continue;
            }
            family = i;
            return true;
        }
        return false;
    }

    void pick_device() {
        std::uint32_t count = 0;
        check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "vkEnumeratePhysicalDevices");
        std::vector<VkPhysicalDevice> devices(count);
        check(vkEnumeratePhysicalDevices(instance, &count, devices.data()), "vkEnumeratePhysicalDevices");
        const char* wanted = std::getenv("MW2_VULKAN_DEVICE");
        int best_score = -1;
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t family = 0;
            if (!suitable(devices[i], family)) continue;
            VkPhysicalDeviceProperties properties;
            vkGetPhysicalDeviceProperties(devices[i], &properties);
            int score = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 4
                      : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 0;
            // Between equals a window goes to the GPU driving the screens: from any other GPU
            // each frame has to be copied across to reach them.
            if (surface && drives_a_screen(devices[i])) ++score;
            if (wanted && *wanted) {
                const std::string text = wanted;
                const bool index_match = text.find_first_not_of("0123456789") == std::string::npos &&
                                         std::stoul(text) == i;
                if (index_match || std::string(properties.deviceName).find(text) != std::string::npos) score = 100;
            }
            if (score > best_score) {
                best_score = score;
                physical = devices[i];
                queue_family = family;
                name = properties.deviceName;
            }
        }
        if (!physical) throw std::runtime_error("Vulkan: no GPU with descriptor indexing" +
                                                std::string(surface ? " that can present to the window" : ""));
        vkGetPhysicalDeviceMemoryProperties(physical, &memory_properties);
    }

    void create_device() {
        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queue_info.queueFamilyIndex = queue_family;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &priority;
        VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        v12.runtimeDescriptorArray = VK_TRUE;
        v12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
        v12.descriptorBindingPartiallyBound = VK_TRUE;
        v12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
        v12.descriptorBindingVariableDescriptorCount = VK_TRUE;
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        features.pNext = &v12;
        std::vector<const char*> extensions;
        if (surface) extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        // MW2_VULKAN_NO_CONSERVATIVE=1 takes the path of a device without the extension
        // (MoltenVK), so that path can be run on one that has it.
        const char* plain = std::getenv("MW2_VULKAN_NO_CONSERVATIVE");
        if (!(plain && *plain == '1') && has_extension(physical, VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME)) {
            extensions.push_back(VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME);
            conservative = true;
        }
        // A device that offers VK_KHR_portability_subset must have it enabled (MoltenVK).
        if (has_extension(physical, "VK_KHR_portability_subset")) extensions.push_back("VK_KHR_portability_subset");
        VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        info.pNext = &features;
        info.queueCreateInfoCount = 1;
        info.pQueueCreateInfos = &queue_info;
        info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        check(vkCreateDevice(physical, &info, nullptr, &device), "vkCreateDevice");
        vkGetDeviceQueue(device, queue_family, 0, &queue);
    }

    VkShaderModule shader(const std::uint32_t* code, std::size_t bytes) {
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = bytes;
        info.pCode = code;
        VkShaderModule module{};
        check(vkCreateShaderModule(device, &info, nullptr, &module), "vkCreateShaderModule");
        return module;
    }

    VkRenderPass render_pass(bool clear) {
        std::array<VkAttachmentDescription, 2> attachments{};
        for (auto& attachment : attachments) {
            attachment.samples = VK_SAMPLE_COUNT_1_BIT;
            attachment.loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachment.initialLayout = clear ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            attachment.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        }
        attachments[0].format = kColorFormat;
        attachments[1].format = kDepthFormat;
        VkAttachmentReference color_reference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference depth_reference{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color_reference;
        subpass.pDepthStencilAttachment = &depth_reference;
        std::array<VkSubpassDependency, 2> dependencies{};
        dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[0].dstSubpass = 0;
        dependencies[0].srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT |
                                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        dependencies[1].srcSubpass = 0;
        dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dependencies[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dependencies[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        info.attachmentCount = static_cast<std::uint32_t>(attachments.size());
        info.pAttachments = attachments.data();
        info.subpassCount = 1;
        info.pSubpasses = &subpass;
        info.dependencyCount = static_cast<std::uint32_t>(dependencies.size());
        info.pDependencies = dependencies.data();
        VkRenderPass pass{};
        check(vkCreateRenderPass(device, &info, nullptr, &pass), "vkCreateRenderPass");
        return pass;
    }

    VkPipeline pipeline(VkShaderModule vertex, VkShaderModule fragment, bool triangles, bool depth_test, bool blend) {
        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex;
        stages[0].pName = "main";
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment;
        stages[1].pName = "main";
        VkVertexInputBindingDescription binding{0, sizeof(GpuVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        // Only the position: the fragment shader reads the whole triangle from binding 1.
        const std::array<VkVertexInputAttributeDescription, 1> attributes{{
            {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GpuVertex, x)},
        }};
        VkPipelineVertexInputStateCreateInfo vertex_input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        if (triangles) {
            vertex_input.vertexBindingDescriptionCount = 1;
            vertex_input.pVertexBindingDescriptions = &binding;
            vertex_input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
            vertex_input.pVertexAttributeDescriptions = attributes.data();
        }
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.0f;
        VkPipelineRasterizationConservativeStateCreateInfoEXT conservative_state{
            VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_CONSERVATIVE_STATE_CREATE_INFO_EXT};
        conservative_state.conservativeRasterizationMode = VK_CONSERVATIVE_RASTERIZATION_MODE_OVERESTIMATE_EXT;
        if (triangles && conservative) raster.pNext = &conservative_state;
        VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        // ATI3DCIF gets no Z state: with the test off triangles draw in submission order and
        // still record depth (SoftwareFramebuffer::set_depth_test); with it on, a pixel
        // passes when its depth is not greater than the stored one.
        VkPipelineDepthStencilStateCreateInfo depth_state{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth_state.depthTestEnable = triangles ? VK_TRUE : VK_FALSE;
        depth_state.depthWriteEnable = triangles ? VK_TRUE : VK_FALSE;
        depth_state.depthCompareOp = depth_test ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_ALWAYS;
        VkPipelineColorBlendAttachmentState attachment{};
        attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                                    VK_COLOR_COMPONENT_A_BIT;
        if (blend) {
            attachment.blendEnable = VK_TRUE;
            attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            attachment.colorBlendOp = VK_BLEND_OP_ADD;
            attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            attachment.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blending.attachmentCount = 1;
        blending.pAttachments = &attachment;
        const std::array<VkDynamicState, 2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamic_states.size());
        dynamic.pDynamicStates = dynamic_states.data();
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.stageCount = static_cast<std::uint32_t>(stages.size());
        info.pStages = stages.data();
        info.pVertexInputState = &vertex_input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &multisample;
        info.pDepthStencilState = &depth_state;
        info.pColorBlendState = &blending;
        info.pDynamicState = &dynamic;
        info.layout = pipeline_layout;
        info.renderPass = pass_clear;
        VkPipeline result{};
        check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &result), "vkCreateGraphicsPipelines");
        return result;
    }

    void create_shared_objects() {
        VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_info.queueFamilyIndex = queue_family;
        check(vkCreateCommandPool(device, &pool_info, nullptr, &command_pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = command_pool;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(device, &allocate, &command), "vkAllocateCommandBuffers");
        VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vkCreateFence(device, &fence_info, nullptr, &fence), "vkCreateFence");
        VkSemaphoreCreateInfo semaphore_info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        check(vkCreateSemaphore(device, &semaphore_info, nullptr, &acquired), "vkCreateSemaphore");
        check(vkCreateSemaphore(device, &semaphore_info, nullptr, &rendered), "vkCreateSemaphore");

        // Shaders only fetch texels (texelFetch, no filtering hardware), so the set holds no
        // sampler: the vertex buffer and the image array.
        std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
        bindings[0].binding = 1; // The frame's vertices, read per fragment.
        bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[0].descriptorCount = 1;
        bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        // The variable-count texture array must have the highest binding number.
        bindings[1].binding = 2;
        bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        bindings[1].descriptorCount = kDescriptorCount;
        bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        const std::array<VkDescriptorBindingFlags, 2> binding_flags{
            0, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
                   VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT};
        VkDescriptorSetLayoutBindingFlagsCreateInfo flags_info{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
        flags_info.bindingCount = static_cast<std::uint32_t>(binding_flags.size());
        flags_info.pBindingFlags = binding_flags.data();
        VkDescriptorSetLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layout_info.pNext = &flags_info;
        layout_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
        layout_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        layout_info.pBindings = bindings.data();
        check(vkCreateDescriptorSetLayout(device, &layout_info, nullptr, &set_layout), "vkCreateDescriptorSetLayout");
        const std::array<VkDescriptorPoolSize, 2> sizes{{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
                                                         {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kDescriptorCount}}};
        VkDescriptorPoolCreateInfo descriptor_pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        descriptor_pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
        descriptor_pool_info.maxSets = 1;
        descriptor_pool_info.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
        descriptor_pool_info.pPoolSizes = sizes.data();
        check(vkCreateDescriptorPool(device, &descriptor_pool_info, nullptr, &descriptor_pool), "vkCreateDescriptorPool");
        const std::uint32_t variable_count = kDescriptorCount;
        VkDescriptorSetVariableDescriptorCountAllocateInfo variable{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO};
        variable.descriptorSetCount = 1;
        variable.pDescriptorCounts = &variable_count;
        VkDescriptorSetAllocateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        set_info.pNext = &variable;
        set_info.descriptorPool = descriptor_pool;
        set_info.descriptorSetCount = 1;
        set_info.pSetLayouts = &set_layout;
        check(vkAllocateDescriptorSets(device, &set_info, &descriptor_set), "vkAllocateDescriptorSets");

        VkPushConstantRange push_range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
        VkPipelineLayoutCreateInfo pipeline_layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pipeline_layout_info.setLayoutCount = 1;
        pipeline_layout_info.pSetLayouts = &set_layout;
        pipeline_layout_info.pushConstantRangeCount = 1;
        pipeline_layout_info.pPushConstantRanges = &push_range;
        check(vkCreatePipelineLayout(device, &pipeline_layout_info, nullptr, &pipeline_layout), "vkCreatePipelineLayout");

        pass_clear = render_pass(true);
        pass_load = render_pass(false);
        const auto triangle_vertex = shader(kTriangleVert, sizeof(kTriangleVert));
        const auto triangle_fragment = shader(kTriangleFrag, sizeof(kTriangleFrag));
        const auto layer_vertex = shader(kLayerVert, sizeof(kLayerVert));
        const auto layer_fragment = shader(kLayerFrag, sizeof(kLayerFrag));
        for (std::uint32_t i = 0; i < 4; ++i)
            triangle_pipelines[i] = pipeline(triangle_vertex, triangle_fragment, true, (i & 1) != 0, (i & 2) != 0);
        layer_pipeline = pipeline(layer_vertex, layer_fragment, false, false, false);
        for (auto module : {triangle_vertex, triangle_fragment, layer_vertex, layer_fragment})
            vkDestroyShaderModule(device, module, nullptr);
        ensure_vertex_buffer(sizeof(GpuVertex) * 3);
    }

    // ---- Resources -------------------------------------------------------------------------

    std::uint32_t memory_type(std::uint32_t bits, VkMemoryPropertyFlags wanted) const {
        if (const auto found = find_memory_type(bits, wanted)) return *found;
        throw std::runtime_error("Vulkan: no suitable memory type");
    }

    std::optional<std::uint32_t> find_memory_type(std::uint32_t bits, VkMemoryPropertyFlags wanted) const {
        for (std::uint32_t i = 0; i < memory_properties.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (memory_properties.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
        return std::nullopt;
    }

    // Returns whether the buffer was (re)created. A new buffer can come back with the handle
    // value of the one just destroyed, so callers cannot compare handles to notice.
    // A buffer the CPU reads (read_back) takes host-cached memory when there is any: the first
    // host-visible coherent type is write-combined, and reading a frame back from it byte by
    // byte cost 80 ms (NVIDIA: types 0x6 before 0xe).
    bool ensure_buffer(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage, bool read_back = false) {
        if (buffer.size >= size && buffer.buffer) return false;
        destroy_buffer(buffer);
        size = std::max<VkDeviceSize>(size + size / 2, 64 * 1024);
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        check(vkCreateBuffer(device, &info, nullptr, &buffer.buffer), "vkCreateBuffer");
        VkMemoryRequirements requirements;
        vkGetBufferMemoryRequirements(device, buffer.buffer, &requirements);
        VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocate.allocationSize = requirements.size;
        constexpr VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
        constexpr VkMemoryPropertyFlags coherent = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        constexpr VkMemoryPropertyFlags cached = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        std::optional<std::uint32_t> type;
        if (read_back) {
            type = find_memory_type(requirements.memoryTypeBits, visible | coherent | cached);
            if (!type) type = find_memory_type(requirements.memoryTypeBits, visible | cached);
        }
        if (!type) type = memory_type(requirements.memoryTypeBits, visible | coherent);
        allocate.memoryTypeIndex = *type;
        buffer.coherent = (memory_properties.memoryTypes[*type].propertyFlags & coherent) != 0;
        check(vkAllocateMemory(device, &allocate, nullptr, &buffer.memory), "vkAllocateMemory");
        check(vkBindBufferMemory(device, buffer.buffer, buffer.memory, 0), "vkBindBufferMemory");
        check(vkMapMemory(device, buffer.memory, 0, VK_WHOLE_SIZE, 0, &buffer.mapped), "vkMapMemory");
        buffer.size = size;
        return true;
    }

    // The vertex buffer doubles as the fragment shader's storage buffer (binding 1).
    void ensure_vertex_buffer(VkDeviceSize bytes) {
        if (!ensure_buffer(vertex_buffer, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT))
            return;
        VkDescriptorBufferInfo buffer_info{vertex_buffer.buffer, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = descriptor_set;
        write.dstBinding = 1;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &buffer_info;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    }

    void destroy_buffer(Buffer& buffer) {
        if (!device) return;
        if (buffer.buffer) vkDestroyBuffer(device, buffer.buffer, nullptr);
        if (buffer.memory) vkFreeMemory(device, buffer.memory, nullptr);
        buffer = {};
    }

    ImageResource create_image(int w, int h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect) {
        ImageResource image;
        image.width = w;
        image.height = h;
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        check(vkCreateImage(device, &info, nullptr, &image.image), "vkCreateImage");
        VkMemoryRequirements requirements;
        vkGetImageMemoryRequirements(device, image.image, &requirements);
        VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocate.allocationSize = requirements.size;
        allocate.memoryTypeIndex = memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkAllocateMemory(device, &allocate, nullptr, &image.memory), "vkAllocateMemory");
        check(vkBindImageMemory(device, image.image, image.memory, 0), "vkBindImageMemory");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = image.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = format;
        view.subresourceRange = {aspect, 0, 1, 0, 1};
        check(vkCreateImageView(device, &view, nullptr, &image.view), "vkCreateImageView");
        return image;
    }

    void destroy_image(ImageResource& image) {
        if (!device) return;
        if (image.view) vkDestroyImageView(device, image.view, nullptr);
        if (image.image) vkDestroyImage(device, image.image, nullptr);
        if (image.memory) vkFreeMemory(device, image.memory, nullptr);
        image = {};
    }

    void write_descriptor(std::uint32_t slot, VkImageView view) {
        VkDescriptorImageInfo image_info{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = descriptor_set;
        write.dstBinding = 2;
        write.dstArrayElement = slot;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        write.pImageInfo = &image_info;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    }

    void destroy_frame_targets() {
        if (!device) return;
        if (framebuffer) vkDestroyFramebuffer(device, framebuffer, nullptr);
        framebuffer = VK_NULL_HANDLE;
        destroy_image(color);
        destroy_image(depth);
        for (auto& layer : layers) destroy_image(layer);
        width = height = 0;
    }

    void create_frame_targets(int w, int h) {
        vkDeviceWaitIdle(device);
        destroy_frame_targets();
        color = create_image(w, h, kColorFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        depth = create_image(w, h, kDepthFormat,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        const std::array<VkImageView, 2> views{color.view, depth.view};
        VkFramebufferCreateInfo info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        info.renderPass = pass_clear;
        info.attachmentCount = static_cast<std::uint32_t>(views.size());
        info.pAttachments = views.data();
        info.width = static_cast<std::uint32_t>(w);
        info.height = static_cast<std::uint32_t>(h);
        info.layers = 1;
        check(vkCreateFramebuffer(device, &info, nullptr, &framebuffer), "vkCreateFramebuffer");
        for (std::uint32_t slot = 0; slot < kLayerSlots; ++slot) {
            layers[slot] = create_image(w, h, kColorFormat,
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
            write_descriptor(slot, layers[slot].view);
        }
        width = w;
        height = h;
    }

    // ---- Swapchain -------------------------------------------------------------------------

    void create_swapchain() {
        vkDeviceWaitIdle(device);
        VkSurfaceCapabilitiesKHR capabilities;
        check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &capabilities), "surface capabilities");
        if (!(capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT))
            throw std::runtime_error("Vulkan: the window's images cannot be blitted to");
        std::uint32_t count = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, nullptr);
        std::vector<VkSurfaceFormatKHR> formats(count);
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, formats.data());
        if (formats.empty()) throw std::runtime_error("Vulkan: the window offers no formats");
        VkSurfaceFormatKHR chosen = formats.front();
        for (const auto& format : formats) {
            VkFormatProperties properties;
            vkGetPhysicalDeviceFormatProperties(physical, format.format, &properties);
            if (!(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT)) continue;
            // The frame's bytes are the game's palette values: an UNORM target shows them as is.
            if (format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_R8G8B8A8_UNORM) {
                chosen = format;
                break;
            }
        }
        vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &count, nullptr);
        std::vector<VkPresentModeKHR> modes(count);
        vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &count, modes.data());
        // The game loop paces itself; presentation should not block it.
        VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
        for (const auto preferred : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::find(modes.begin(), modes.end(), preferred) != modes.end()) {
                mode = preferred;
                break;
            }
        VkExtent2D extent = capabilities.currentExtent;
        if (extent.width == std::numeric_limits<std::uint32_t>::max()) {
            const auto [w, h] = target->drawable_size();
            extent = {static_cast<std::uint32_t>(std::max(1, w)), static_cast<std::uint32_t>(std::max(1, h))};
        }
        extent.width = std::clamp(extent.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
        extent.height = std::clamp(extent.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
        std::uint32_t images = capabilities.minImageCount + 1;
        if (capabilities.maxImageCount) images = std::min(images, capabilities.maxImageCount);
        VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        if (!(capabilities.supportedCompositeAlpha & alpha))
            for (const auto candidate : {VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                                         VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
                if (capabilities.supportedCompositeAlpha & candidate) {
                    alpha = candidate;
                    break;
                }
        VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        info.surface = surface;
        info.minImageCount = images;
        info.imageFormat = chosen.format;
        info.imageColorSpace = chosen.colorSpace;
        info.imageExtent = extent;
        info.imageArrayLayers = 1;
        info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.preTransform = capabilities.currentTransform;
        info.compositeAlpha = alpha;
        info.presentMode = mode;
        info.clipped = VK_TRUE;
        info.oldSwapchain = swapchain;
        VkSwapchainKHR created{};
        check(vkCreateSwapchainKHR(device, &info, nullptr, &created), "vkCreateSwapchainKHR");
        if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
        swapchain = created;
        swapchain_format = chosen.format;
        swapchain_extent = extent;
        vkGetSwapchainImagesKHR(device, swapchain, &count, nullptr);
        swapchain_images.resize(count);
        vkGetSwapchainImagesKHR(device, swapchain, &count, swapchain_images.data());
        swapchain_stale = false;
    }

    // ---- Recording -------------------------------------------------------------------------

    std::uint32_t texture_slot(const Image* image) {
        const auto found = textures.find(image);
        if (found != textures.end() && found->second.data == image->pixels.data() &&
            found->second.size == image->pixels.size() && found->second.image.width == image->width &&
            found->second.image.height == image->height)
            return found->second.slot;
        if (found != textures.end()) { // The Image was replaced in place: a new upload.
            retired.push_back(found->second.image);
            textures.erase(found);
        }
        if (next_slot >= kDescriptorCount) throw std::runtime_error("Vulkan: texture slots exhausted");
        Texture texture;
        texture.slot = next_slot++;
        texture.data = image->pixels.data();
        texture.size = image->pixels.size();
        texture.image = create_image(image->width, image->height, kColorFormat,
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        write_descriptor(texture.slot, texture.image.view);
        // RGBA: alpha 0 marks the texels sample_texture masks (alpha_clear), 255 elsewhere.
        const auto offset = staging.size();
        const bool masks = image->alpha_clear.size() == image->pixels.size();
        staging.resize(offset + image->pixels.size() * 4);
        for (std::size_t i = 0; i < image->pixels.size(); ++i) {
            staging[offset + i * 4 + 0] = image->pixels[i].r;
            staging[offset + i * 4 + 1] = image->pixels[i].g;
            staging[offset + i * 4 + 2] = image->pixels[i].b;
            staging[offset + i * 4 + 3] = masks && image->alpha_clear[i] ? 0 : 255;
        }
        uploads.push_back({texture.image.image, 0, 0, image->width, image->height, offset});
        ++stats.textures;
        stats.texture_bytes += image->pixels.size() * 4;
        return textures.emplace(image, texture).first->second.slot;
    }

    void add_triangle(const C3dVertex& v0, const C3dVertex& v1, const C3dVertex& v2,
                      const FramebufferTriangleState& state) {
        std::uint32_t slot = 0;
        std::uint32_t flags = (state.perspective_uv ? kPerspective : 0u) | (state.bilinear_filter ? kBilinear : 0u) |
                              (state.texel_alpha ? kMasked : 0u) | (state.decal_bias ? kDecal : 0u);
        if (state.texture && state.texture->width > 0 && state.texture->height > 0 &&
            state.texture->pixels.size() == static_cast<std::size_t>(state.texture->width) * state.texture->height) {
            slot = texture_slot(state.texture);
            flags |= kTextured;
        }
        const std::uint32_t pipeline_index = (state.depth_test ? 1u : 0u) | (state.alpha_blend ? 2u : 0u);
        const auto first = static_cast<std::uint32_t>(vertices.size());
        for (const auto* v : {&v0, &v1, &v2})
            vertices.push_back({v->x, v->y, v->z, v->w, v->s, v->t, v->r, v->g, v->b, v->a, slot, flags});
        if (!commands.empty() && commands.back().kind == Kind::Draw && commands.back().pipeline == pipeline_index)
            commands.back().count += 3;
        else
            commands.push_back({Kind::Draw, pipeline_index, first, 3, 0, {}});
        ++stats.triangles;
    }

    void add_layer(std::span<const std::uint8_t> rgb, std::span<const std::uint8_t> coverage,
                   const std::array<int, 4>& bounds) {
        if (next_layer >= kLayerSlots) submit(false, false, false, {}, {}); // Reuse the slots.
        const std::uint32_t slot = next_layer++;
        const int x0 = std::clamp(bounds[0], 0, width - 1), y0 = std::clamp(bounds[1], 0, height - 1);
        const int x1 = std::clamp(bounds[2], x0, width - 1), y1 = std::clamp(bounds[3], y0, height - 1);
        const int w = x1 - x0 + 1, h = y1 - y0 + 1;
        const auto offset = staging.size();
        staging.resize(offset + static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
        auto* out = staging.data() + offset;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const auto pixel = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
                out[0] = rgb[pixel * 3];
                out[1] = rgb[pixel * 3 + 1];
                out[2] = rgb[pixel * 3 + 2];
                out[3] = coverage[pixel] ? 255 : 0;
                out += 4;
            }
        uploads.push_back({layers[slot].image, x0, y0, w, h, offset});
        commands.push_back({Kind::Layer, 0, 0, 0, slot, {x0, y0, x1, y1}});
        ++stats.layers;
    }

    // ---- Submission ------------------------------------------------------------------------

    void barrier(VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
                 VkAccessFlags src_access, VkAccessFlags dst_access, VkPipelineStageFlags src_stage,
                 VkPipelineStageFlags dst_stage) {
        VkImageMemoryBarrier info{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        info.srcAccessMask = src_access;
        info.dstAccessMask = dst_access;
        info.oldLayout = from;
        info.newLayout = to;
        info.srcQueueFamilyIndex = info.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        info.image = image;
        info.subresourceRange = {aspect, 0, 1, 0, 1};
        vkCmdPipelineBarrier(command, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &info);
    }

    // Executes everything recorded: uploads, then the frame's draws and layers in order. It can
    // also read the colour and depth back, or blit the frame to the window and present it.
    void submit(bool read_color, bool read_depth, bool present, std::span<std::uint8_t> rgb_out,
                std::span<float> depth_out) {
        std::uint32_t image_index = 0;
        bool presenting = present && surface;
        if (presenting) {
            const auto [dw, dh] = target->drawable_size();
            if (dw <= 0 || dh <= 0) {
                presenting = false; // Minimised: nothing to show.
            } else {
                if (swapchain_stale || !swapchain || static_cast<std::uint32_t>(dw) != swapchain_extent.width ||
                    static_cast<std::uint32_t>(dh) != swapchain_extent.height)
                    create_swapchain();
                VkResult acquired_result =
                    vkAcquireNextImageKHR(device, swapchain, std::numeric_limits<std::uint64_t>::max(), acquired,
                                          VK_NULL_HANDLE, &image_index);
                if (acquired_result == VK_ERROR_OUT_OF_DATE_KHR) {
                    create_swapchain();
                    acquired_result = vkAcquireNextImageKHR(device, swapchain, std::numeric_limits<std::uint64_t>::max(),
                                                            acquired, VK_NULL_HANDLE, &image_index);
                }
                if (acquired_result == VK_SUBOPTIMAL_KHR) swapchain_stale = true;
                else if (acquired_result != VK_SUCCESS) check(acquired_result, "vkAcquireNextImageKHR");
            }
        }

        const VkDeviceSize vertex_bytes = vertices.size() * sizeof(GpuVertex);
        if (vertex_bytes) {
            ensure_vertex_buffer(vertex_bytes);
            std::memcpy(vertex_buffer.mapped, vertices.data(), vertex_bytes);
        }
        if (!staging.empty()) {
            ensure_buffer(staging_buffer, staging.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            std::memcpy(staging_buffer.mapped, staging.data(), staging.size());
        }
        const VkDeviceSize pixels = static_cast<VkDeviceSize>(width) * static_cast<VkDeviceSize>(height);
        if (read_color || read_depth) ensure_buffer(readback_buffer, pixels * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);

        check(vkResetCommandBuffer(command, 0), "vkResetCommandBuffer");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(command, &begin), "vkBeginCommandBuffer");

        for (const auto& upload : uploads) {
            barrier(upload.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy region{};
            region.bufferOffset = upload.offset;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageOffset = {upload.x, upload.y, 0};
            region.imageExtent = {static_cast<std::uint32_t>(upload.w), static_cast<std::uint32_t>(upload.h), 1};
            vkCmdCopyBufferToImage(command, staging_buffer.buffer, upload.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                                   &region);
            barrier(upload.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        }

        std::array<VkClearValue, 2> clears{};
        clears[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
        clears[1].depthStencil = {1.0f, 0};
        VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        pass.renderPass = submitted_this_frame ? pass_load : pass_clear;
        pass.framebuffer = framebuffer;
        pass.renderArea = {{0, 0}, {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)}};
        pass.clearValueCount = static_cast<std::uint32_t>(clears.size());
        pass.pClearValues = clears.data();
        vkCmdBeginRenderPass(command, &pass, VK_SUBPASS_CONTENTS_INLINE);
        const VkViewport viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        const VkRect2D full{{0, 0}, {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)}};
        vkCmdSetViewport(command, 0, 1, &viewport);
        vkCmdSetScissor(command, 0, 1, &full);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, 1, &descriptor_set, 0,
                                nullptr);
        Push push{1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height), 0, 0};
        vkCmdPushConstants(command, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(Push), &push);
        if (vertex_bytes) {
            const VkDeviceSize zero = 0;
            vkCmdBindVertexBuffers(command, 0, 1, &vertex_buffer.buffer, &zero);
        }
        VkPipeline bound{};
        for (const auto& entry : commands) {
            if (entry.kind == Kind::Draw) {
                if (bound != triangle_pipelines[entry.pipeline]) {
                    bound = triangle_pipelines[entry.pipeline];
                    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, bound);
                }
                vkCmdDraw(command, entry.count, 1, entry.first, 0);
                ++stats.draws;
            } else if (entry.kind == Kind::Layer) {
                if (bound != layer_pipeline) {
                    bound = layer_pipeline;
                    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, bound);
                }
                const VkRect2D scissor{{entry.bounds[0], entry.bounds[1]},
                                       {static_cast<std::uint32_t>(entry.bounds[2] - entry.bounds[0] + 1),
                                        static_cast<std::uint32_t>(entry.bounds[3] - entry.bounds[1] + 1)}};
                vkCmdSetScissor(command, 0, 1, &scissor);
                push.layer = entry.slot;
                vkCmdPushConstants(command, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                   0, sizeof(Push), &push);
                vkCmdDraw(command, 3, 1, 0, 0);
                vkCmdSetScissor(command, 0, 1, &full);
            } else if (entry.kind == Kind::Fill) {
                // UNORM: k / 255 converts back to k exactly.
                VkClearAttachment clear{VK_IMAGE_ASPECT_COLOR_BIT, 0, {}};
                clear.clearValue.color = {{entry.color[0] / 255.0f, entry.color[1] / 255.0f, entry.color[2] / 255.0f, 1.0f}};
                const VkClearRect rect{{{entry.bounds[0], entry.bounds[1]},
                                        {static_cast<std::uint32_t>(entry.bounds[2] - entry.bounds[0] + 1),
                                         static_cast<std::uint32_t>(entry.bounds[3] - entry.bounds[1] + 1)}}, 0, 1};
                vkCmdClearAttachments(command, 1, &clear, 1, &rect);
            } else {
                VkClearAttachment clear{VK_IMAGE_ASPECT_DEPTH_BIT, 0, {}};
                clear.clearValue.depthStencil = {1.0f, 0};
                const VkClearRect rect{full, 0, 1};
                vkCmdClearAttachments(command, 1, &clear, 1, &rect);
            }
        }
        vkCmdEndRenderPass(command);

        if (read_color || read_depth) {
            if (read_color) {
                VkBufferImageCopy region{};
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                region.imageExtent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
                vkCmdCopyImageToBuffer(command, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                       readback_buffer.buffer, 1, &region);
            }
            if (read_depth) {
                VkBufferImageCopy region{};
                region.bufferOffset = pixels * 4;
                region.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
                region.imageExtent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), 1};
                vkCmdCopyImageToBuffer(command, depth.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                       readback_buffer.buffer, 1, &region);
            }
            VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0,
                                 nullptr, 0, nullptr);
        }
        if (presenting) {
            const VkImage target_image = swapchain_images[image_index];
            barrier(target_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            // A frame of another aspect than the window (a fullscreen --resolution) keeps its
            // shape: the rest of the image is cleared to black.
            const VkClearColorValue black{};
            const VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(command, target_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &whole);
            const double fit = std::min(static_cast<double>(swapchain_extent.width) / width,
                                        static_cast<double>(swapchain_extent.height) / height);
            const auto fit_w = static_cast<std::int32_t>(std::lround(width * fit));
            const auto fit_h = static_cast<std::int32_t>(std::lround(height * fit));
            const auto fit_x = (static_cast<std::int32_t>(swapchain_extent.width) - fit_w) / 2;
            const auto fit_y = (static_cast<std::int32_t>(swapchain_extent.height) - fit_h) / 2;
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.srcOffsets[1] = {width, height, 1};
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            blit.dstOffsets[0] = {fit_x, fit_y, 0};
            blit.dstOffsets[1] = {fit_x + fit_w, fit_y + fit_h, 1};
            vkCmdBlitImage(command, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target_image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
            barrier(target_image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        }
        check(vkEndCommandBuffer(command), "vkEndCommandBuffer");

        const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo submit_info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit_info.commandBufferCount = 1;
        submit_info.pCommandBuffers = &command;
        if (presenting) {
            submit_info.waitSemaphoreCount = 1;
            submit_info.pWaitSemaphores = &acquired;
            submit_info.pWaitDstStageMask = &wait_stage;
            submit_info.signalSemaphoreCount = 1;
            submit_info.pSignalSemaphores = &rendered;
        }
        check(vkQueueSubmit(queue, 1, &submit_info, fence), "vkQueueSubmit");
        if (presenting) {
            VkPresentInfoKHR present_info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
            present_info.waitSemaphoreCount = 1;
            present_info.pWaitSemaphores = &rendered;
            present_info.swapchainCount = 1;
            present_info.pSwapchains = &swapchain;
            present_info.pImageIndices = &image_index;
            const VkResult presented = vkQueuePresentKHR(queue, &present_info);
            if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) swapchain_stale = true;
            else check(presented, "vkQueuePresentKHR");
        }
        // A frame takes milliseconds; a fence still unsignalled after 10 s means the device has
        // stopped, and an error says so where an unbounded wait would freeze the program.
        const VkResult waited = vkWaitForFences(device, 1, &fence, VK_TRUE, 10'000'000'000ull);
        if (waited == VK_TIMEOUT) throw std::runtime_error("Vulkan: the GPU did not finish a frame within 10 s");
        check(waited, "vkWaitForFences");
        check(vkResetFences(device, 1, &fence), "vkResetFences");
        ++stats.submissions;
        if ((read_color || read_depth) && !readback_buffer.coherent) {
            const VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, readback_buffer.memory, 0,
                                            VK_WHOLE_SIZE};
            check(vkInvalidateMappedMemoryRanges(device, 1, &range), "vkInvalidateMappedMemoryRanges");
        }

        if (read_color) {
            const auto* in = static_cast<const std::uint8_t*>(readback_buffer.mapped);
            for (VkDeviceSize i = 0; i < pixels; ++i) {
                rgb_out[i * 3] = in[i * 4];
                rgb_out[i * 3 + 1] = in[i * 4 + 1];
                rgb_out[i * 3 + 2] = in[i * 4 + 2];
            }
        }
        if (read_depth) {
            const auto* in = reinterpret_cast<const float*>(static_cast<const std::uint8_t*>(readback_buffer.mapped) + pixels * 4);
            for (VkDeviceSize i = 0; i < pixels; ++i)
                depth_out[i] = in[i] >= 1.0f ? std::numeric_limits<float>::infinity() : in[i] * kDepthScale;
        }
        vertices.clear();
        commands.clear();
        uploads.clear();
        staging.clear();
        next_layer = 0;
        submitted_this_frame = true;
        for (auto& image : retired) destroy_image(image);
        retired.clear();
    }

    void report() {
        if (!report_stats || ++frames % 120 != 0) return;
        const auto now = std::chrono::steady_clock::now();
        const double n = 120.0, ms = std::chrono::duration<double, std::milli>(now - report_start).count() / n;
        const auto mean = [&](std::uint64_t Stats::*field) { return static_cast<double>(stats.*field - reported.*field) / n; };
        std::fprintf(stderr, "vulkan: %.2f ms/frame, per frame %.0f triangles %.1f draws %.1f layers %.2f read-backs "
                     "%.2f submissions %.2f texture uploads (%.1f KiB); %zu textures cached\n",
                     ms, mean(&Stats::triangles), mean(&Stats::draws), mean(&Stats::layers), mean(&Stats::read_backs),
                     mean(&Stats::submissions), mean(&Stats::textures), mean(&Stats::texture_bytes) / 1024.0,
                     textures.size());
        reported = stats;
        report_start = now;
    }

    void begin(int w, int h) {
        if (w <= 0 || h <= 0) throw std::invalid_argument("Vulkan: empty frame");
        report();
        if (w != width || h != height) create_frame_targets(w, h);
        if (next_slot + 4096 > kDescriptorCount) { // Start the texture cache over before it fills.
            vkDeviceWaitIdle(device);
            for (auto& [image, texture] : textures) destroy_image(texture.image);
            textures.clear();
            next_slot = kLayerSlots;
        }
        vertices.clear();
        commands.clear();
        uploads.clear();
        staging.clear();
        next_layer = 0;
        submitted_this_frame = false;
    }
};

bool drm_card_has_screen(const std::filesystem::path& card) {
    std::error_code error;
    for (std::filesystem::directory_iterator entry(card, error), end; !error && entry != end; entry.increment(error)) {
        std::ifstream status(entry->path() / "status");
        std::string state;
        if (status >> state && state == "connected") return true;
    }
    return false;
}

VulkanRenderer::VulkanRenderer(const VulkanPresentTarget* target) : impl_(std::make_unique<Impl>(target)) {}
VulkanRenderer::~VulkanRenderer() = default;

std::string VulkanRenderer::device_name() const { return impl_->name; }
bool VulkanRenderer::pixel_exact() const { return impl_->conservative; }

void VulkanRenderer::begin_frame(int width, int height) { impl_->begin(width, height); }

void VulkanRenderer::triangle(const C3dVertex& v0, const C3dVertex& v1, const C3dVertex& v2,
                              const FramebufferTriangleState& state) {
    impl_->add_triangle(v0, v1, v2, state);
}

void VulkanRenderer::layer(std::span<const std::uint8_t> rgb, std::span<const std::uint8_t> coverage,
                           const std::array<int, 4>& bounds) {
    impl_->add_layer(rgb, coverage, bounds);
}

void VulkanRenderer::clear_depth() {
    impl_->commands.push_back({Impl::Kind::ClearDepth, 0, 0, 0, 0, {}});
    ++impl_->stats.depth_clears;
}

void VulkanRenderer::fill(const std::array<int, 4>& rect, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    const int x0 = std::clamp(rect[0], 0, impl_->width - 1), y0 = std::clamp(rect[1], 0, impl_->height - 1);
    const int x1 = std::clamp(rect[2], x0, impl_->width - 1), y1 = std::clamp(rect[3], y0, impl_->height - 1);
    impl_->commands.push_back({Impl::Kind::Fill, 0, 0, 0, 0, {x0, y0, x1, y1}, {r, g, b}});
}

void VulkanRenderer::read_back(std::span<std::uint8_t> rgb, std::span<float> depth) {
    ++impl_->stats.read_backs;
    impl_->submit(true, true, false, rgb, depth);
}

void VulkanRenderer::present() {
    if (!impl_->surface) throw std::logic_error("Vulkan: present without a window");
    impl_->submit(false, false, true, {}, {});
}

void VulkanRenderer::finish(std::span<std::uint8_t> rgb) { impl_->submit(true, false, false, rgb, {}); }

void VulkanRenderer::present_picture(int width, int height, std::span<const std::uint8_t> rgb) {
    impl_->begin(width, height);
    const std::vector<std::uint8_t> coverage(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 1);
    impl_->add_layer(rgb, coverage, {0, 0, width - 1, height - 1});
    present();
}

const VulkanRenderer::Stats& VulkanRenderer::stats() const noexcept { return impl_->stats; }

} // namespace mech2
