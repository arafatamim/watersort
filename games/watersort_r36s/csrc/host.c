/*
 * The R36S host's renderer, screen and buttons. The drawing is what
 * `watersort_kit.draw` does, with the same vertices and the same shader.
 *
 * With no window system running, Vulkan drives the screen itself through
 * VK_KHR_display. Otherwise it draws into an image, the pixels are read back,
 * and SDL's renderer shows them: that is much slower on the handheld, but it
 * works on a desktop. The handheld's SDL3 cannot give Vulkan a window.
 *
 * WATERSORT_SHOT=out.ppm saves the screen after two seconds and quits.
 * WATERSORT_WINDOW=1 opens a window instead of taking the whole screen.
 */
#define _DEFAULT_SOURCE
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <vulkan/vulkan.h>

#include "shader_spv.h"

#define FRAMES 2
#define MAX_IMAGES 8
#define STRIDE 96u
/* The same as watersort_kit.BACKDROP_SIZE. */
#define BACKDROP 384u
#define VERTEX_BYTES (2u * 1024u * 1024u)
#define QUIT_BIT 0x80000000u
/* Long enough for a screen to finish arriving. */
#define SHOT_MS 2000u

typedef struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    void *mapped;
    int coherent;
} Buffer;

typedef struct {
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
} Image;

typedef struct {
    VkCommandBuffer commands;
    VkFence done;
    VkSemaphore acquired;
    Buffer vertices;
    /* Its own, so that painting one frame cannot disturb showing another. */
    Image backdrop;
    VkFramebuffer backdrop_target;
    VkDescriptorSet copy;
    /* Without a swapchain, where this frame is drawn, and where its pixels are
     * read from. */
    Image screen;
    VkFramebuffer screen_target;
    Buffer pixels;
    int drawn;
} Frame;

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static SDL_Gamepad *pad;
static uint32_t held, tapped;
static int quitting;

static VkInstance instance;
static VkPhysicalDevice physical;
static VkPhysicalDeviceMemoryProperties memories;
static VkDevice device;
static VkQueue queue;
static uint32_t family;
static VkCommandPool pool;
static VkDescriptorPool descriptors;
static VkDescriptorSetLayout set_layout;
static VkPipelineLayout pipeline_layout;
static VkRenderPass backdrop_pass, screen_pass;
static VkPipeline pipeline;
static VkSampler sampler;
static Image atlas;
static VkDescriptorSet atlas_set;
static Frame frames[FRAMES];
static uint32_t frame_index;
static VkExtent2D extent;
static uint64_t first_draw;
static const char *shot_path;
/* What the screen's images hold. */
static VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;

/* The screen, when Vulkan drives it. */
static int on_display;
static VkSurfaceKHR surface;
static VkSwapchainKHR swapchain;
static uint32_t image_count;
static VkImage images[MAX_IMAGES];
static VkImageView views[MAX_IMAGES];
static VkFramebuffer targets[MAX_IMAGES];
static VkSemaphore rendered[MAX_IMAGES];

static int fail(const char *what, VkResult result) {
    fprintf(stderr, "watersort: %s failed (%d)\n", what, (int)result);
    return 0;
}

#define CHECK(call)                                      \
    do {                                                 \
        VkResult r_ = (call);                            \
        if (r_ != VK_SUCCESS) return fail(#call, r_);    \
    } while (0)

/* The first type with every wanted property, or -1. */
static int memory_type(uint32_t bits, VkMemoryPropertyFlags wanted) {
    for (uint32_t i = 0; i < memories.memoryTypeCount; ++i) {
        if ((bits & (1u << i)) && (memories.memoryTypes[i].propertyFlags & wanted) == wanted) return (int)i;
    }
    return -1;
}

/* A mapped buffer. One the CPU reads is put in cached memory if there is any,
 * since reading uncached memory is many times slower. */
static int make_buffer(Buffer *out, VkDeviceSize size, VkBufferUsageFlags usage) {
    VkBufferCreateInfo info = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = usage};
    CHECK(vkCreateBuffer(device, &info, NULL, &out->buffer));
    VkMemoryRequirements need;
    vkGetBufferMemoryRequirements(device, out->buffer, &need);
    VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    int type = -1;
    if (usage & VK_BUFFER_USAGE_TRANSFER_DST_BIT) {
        type = memory_type(need.memoryTypeBits, visible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    }
    if (type < 0) type = memory_type(need.memoryTypeBits, visible | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (type < 0) return fail("finding mappable memory", VK_ERROR_OUT_OF_DEVICE_MEMORY);
    out->coherent = (memories.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    VkMemoryAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = need.size,
        .memoryTypeIndex = (uint32_t)type,
    };
    CHECK(vkAllocateMemory(device, &alloc, NULL, &out->memory));
    CHECK(vkBindBufferMemory(device, out->buffer, out->memory, 0));
    CHECK(vkMapMemory(device, out->memory, 0, VK_WHOLE_SIZE, 0, &out->mapped));
    return 1;
}

/* Makes CPU writes visible to the GPU, or the other way around. */
static int flush(const Buffer *b) {
    if (b->coherent) return 1;
    VkMappedMemoryRange range = {
        .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = b->memory, .size = VK_WHOLE_SIZE};
    CHECK(vkFlushMappedMemoryRanges(device, 1, &range));
    return 1;
}

static int invalidate(const Buffer *b) {
    if (b->coherent) return 1;
    VkMappedMemoryRange range = {
        .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = b->memory, .size = VK_WHOLE_SIZE};
    CHECK(vkInvalidateMappedMemoryRanges(device, 1, &range));
    return 1;
}

static void drop_buffer(Buffer *b) {
    vkDestroyBuffer(device, b->buffer, NULL);
    vkFreeMemory(device, b->memory, NULL);
    memset(b, 0, sizeof *b);
}

static int make_view(VkImage image, VkFormat fmt, VkImageView *out) {
    VkImageViewCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = fmt,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    CHECK(vkCreateImageView(device, &info, NULL, out));
    return 1;
}

static int make_image(Image *out, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage) {
    VkImageCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = fmt,
        .extent = {w, h, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
    };
    CHECK(vkCreateImage(device, &info, NULL, &out->image));
    VkMemoryRequirements need;
    vkGetImageMemoryRequirements(device, out->image, &need);
    VkMemoryAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = need.size,
        .memoryTypeIndex = (uint32_t)SDL_max(memory_type(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0),
    };
    CHECK(vkAllocateMemory(device, &alloc, NULL, &out->memory));
    CHECK(vkBindImageMemory(device, out->image, out->memory, 0));
    return make_view(out->image, fmt, &out->view);
}

static void drop_image(Image *i) {
    vkDestroyImageView(device, i->view, NULL);
    vkDestroyImage(device, i->image, NULL);
    vkFreeMemory(device, i->memory, NULL);
    memset(i, 0, sizeof *i);
}

static VkDescriptorSet bind_texture(VkImageView view) {
    VkDescriptorSetAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = descriptors,
        .descriptorSetCount = 1,
        .pSetLayouts = &set_layout,
    };
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (vkAllocateDescriptorSets(device, &alloc, &set) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkDescriptorImageInfo texture = {.imageView = view, .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo filter = {.sampler = sampler};
    VkWriteDescriptorSet writes[2] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &texture},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1,
         .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .pImageInfo = &filter},
    };
    vkUpdateDescriptorSets(device, 2, writes, 0, NULL);
    return set;
}

/* Returns whether the instance can reach a display by itself. */
static int has_display_extensions(void) {
    VkExtensionProperties found[64];
    uint32_t count = 64;
    VkResult r = vkEnumerateInstanceExtensionProperties(NULL, &count, found);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) return 0;
    int wanted = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!strcmp(found[i].extensionName, VK_KHR_SURFACE_EXTENSION_NAME)) wanted |= 1;
        if (!strcmp(found[i].extensionName, VK_KHR_DISPLAY_EXTENSION_NAME)) wanted |= 2;
    }
    return wanted == 3;
}

/* Makes the instance and picks the chip. */
static int pick_device(int for_display) {
    static const char *const extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME};
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_0};
    VkInstanceCreateInfo about = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
        .enabledExtensionCount = for_display ? 2 : 0,
        .ppEnabledExtensionNames = extensions,
    };
    CHECK(vkCreateInstance(&about, NULL, &instance));

    VkPhysicalDevice found[8];
    uint32_t count = 8;
    VkResult listed = vkEnumeratePhysicalDevices(instance, &count, found);
    if (listed != VK_SUCCESS && listed != VK_INCOMPLETE) return fail("vkEnumeratePhysicalDevices", listed);
    /* A driver that draws on the processor may be listed too, so it is taken
     * only when there is nothing else. */
    for (uint32_t i = 0; i < count; ++i) {
        VkPhysicalDeviceProperties about_it;
        vkGetPhysicalDeviceProperties(found[i], &about_it);
        int software = about_it.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
        if (physical && software) continue;
        VkQueueFamilyProperties families[16];
        uint32_t n = 16;
        vkGetPhysicalDeviceQueueFamilyProperties(found[i], &n, families);
        for (uint32_t q = 0; q < n; ++q) {
            if (families[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                physical = found[i];
                family = q;
                break;
            }
        }
        if (physical == found[i] && !software) break;
    }
    if (!physical) {
        fprintf(stderr, "watersort: no Vulkan device\n");
        return 0;
    }
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(physical, &properties);
    fprintf(stderr, "watersort: %s, Vulkan %u.%u\n", properties.deviceName,
            VK_VERSION_MAJOR(properties.apiVersion), VK_VERSION_MINOR(properties.apiVersion));
    vkGetPhysicalDeviceMemoryProperties(physical, &memories);
    return 1;
}

/* Takes the first screen the driver can reach, in its preferred mode. Returns
 * 0 if it reaches none, as when another program holds the screen. */
static int open_display(void) {
    VkDisplayPropertiesKHR display;
    uint32_t count = 1;
    VkResult r = vkGetPhysicalDeviceDisplayPropertiesKHR(physical, &count, &display);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !count) return 0;

    VkDisplayModePropertiesKHR modes[32];
    uint32_t mode_count = 32;
    r = vkGetDisplayModePropertiesKHR(physical, display.display, &mode_count, modes);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !mode_count) return 0;

    VkDisplayPlanePropertiesKHR planes[16];
    uint32_t plane_count = 16;
    r = vkGetPhysicalDeviceDisplayPlanePropertiesKHR(physical, &plane_count, planes);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) return 0;
    uint32_t plane = UINT32_MAX;
    for (uint32_t i = 0; i < plane_count && plane == UINT32_MAX; ++i) {
        if (planes[i].currentDisplay && planes[i].currentDisplay != display.display) continue;
        VkDisplayKHR reaches[8];
        uint32_t n = 8;
        r = vkGetDisplayPlaneSupportedDisplaysKHR(physical, i, &n, reaches);
        if (r != VK_SUCCESS && r != VK_INCOMPLETE) continue;
        for (uint32_t k = 0; k < n; ++k) {
            if (reaches[k] == display.display) plane = i;
        }
    }
    if (plane == UINT32_MAX) return 0;

    VkDisplayPlaneCapabilitiesKHR can;
    CHECK(vkGetDisplayPlaneCapabilitiesKHR(physical, modes[0].displayMode, plane, &can));
    VkDisplayPlaneAlphaFlagBitsKHR alpha = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    if (!(can.supportedAlpha & alpha)) alpha = (VkDisplayPlaneAlphaFlagBitsKHR)(can.supportedAlpha & -can.supportedAlpha);
    VkDisplaySurfaceCreateInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR,
        .displayMode = modes[0].displayMode,
        .planeIndex = plane,
        .planeStackIndex = planes[plane].currentStackIndex,
        .transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .globalAlpha = 1.0f,
        .alphaMode = alpha,
        .imageExtent = modes[0].parameters.visibleRegion,
    };
    CHECK(vkCreateDisplayPlaneSurfaceKHR(instance, &info, NULL, &surface));

    VkBool32 presents = VK_FALSE;
    CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(physical, family, surface, &presents));
    VkSurfaceFormatKHR formats[32];
    uint32_t format_count = 32;
    r = vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &format_count, formats);
    if (!presents || (r != VK_SUCCESS && r != VK_INCOMPLETE)) return 0;
    VkFormat chosen = VK_FORMAT_UNDEFINED;
    for (uint32_t i = 0; i < format_count; ++i) {
        VkFormat f = formats[i].format;
        if (f == VK_FORMAT_R8G8B8A8_UNORM || (f == VK_FORMAT_B8G8R8A8_UNORM && !chosen)) chosen = f;
    }
    if (!chosen) return 0;
    format = chosen;
    extent = info.imageExtent;
    fprintf(stderr, "watersort: screen %ux%u, driven by Vulkan\n", extent.width, extent.height);
    return 1;
}

static int make_device(void) {
    static const char *const extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queues = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = family,
        .queueCount = 1,
        .pQueuePriorities = &priority,
    };
    VkDeviceCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &queues,
        .enabledExtensionCount = on_display ? 1 : 0,
        .ppEnabledExtensionNames = extensions,
    };
    CHECK(vkCreateDevice(physical, &info, NULL, &device));
    vkGetDeviceQueue(device, family, 0, &queue);
    return 1;
}

static int make_pass(VkImageLayout final, VkRenderPass *out) {
    VkAttachmentDescription color = {
        .format = format,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = final,
    };
    VkAttachmentReference target = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1,
        .pColorAttachments = &target,
    };
    VkSubpassDependency around[2] = {
        {.srcSubpass = VK_SUBPASS_EXTERNAL, .dstSubpass = 0,
         .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
        /* The next pass, or the copy, reads what this one wrote. */
        {.srcSubpass = 0, .dstSubpass = VK_SUBPASS_EXTERNAL,
         .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
         .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
         .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT},
    };
    VkRenderPassCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &color,
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 2,
        .pDependencies = around,
    };
    CHECK(vkCreateRenderPass(device, &info, NULL, out));
    return 1;
}

static int make_pipeline(void) {
    VkDescriptorSetLayoutBinding bindings[2] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .descriptorCount = 1,
         .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    VkDescriptorSetLayoutCreateInfo sets = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = bindings};
    CHECK(vkCreateDescriptorSetLayout(device, &sets, NULL, &set_layout));
    VkPipelineLayoutCreateInfo layout = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout};
    CHECK(vkCreatePipelineLayout(device, &layout, NULL, &pipeline_layout));

    VkShaderModuleCreateInfo code = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = sizeof(shader_spv),
        .pCode = shader_spv,
    };
    VkShaderModule module;
    CHECK(vkCreateShaderModule(device, &code, NULL, &module));
    VkPipelineShaderStageCreateInfo stages[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = module, .pName = "vs_main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = module, .pName = "fs_main"},
    };
    /* The layout `watersort_kit.encode` writes. */
    VkVertexInputBindingDescription stream = {0, STRIDE, VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attributes[9] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},         {1, 0, VK_FORMAT_R32G32_SFLOAT, 8},
        {2, 0, VK_FORMAT_R32G32_SFLOAT, 16},        {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 24},
        {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 40},  {5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 56},
        {6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 72},  {7, 0, VK_FORMAT_R32_SFLOAT, 88},
        {8, 0, VK_FORMAT_R32_SFLOAT, 92},
    };
    VkPipelineVertexInputStateCreateInfo input = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &stream,
        .vertexAttributeDescriptionCount = 9,
        .pVertexAttributeDescriptions = attributes,
    };
    VkPipelineInputAssemblyStateCreateInfo assembly = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    VkPipelineViewportStateCreateInfo viewport = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo raster = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,
        .lineWidth = 1.0f,
    };
    VkPipelineMultisampleStateCreateInfo samples = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    /* The blending the engine's pipelines use. */
    VkPipelineColorBlendAttachmentState over = {
        .blendEnable = VK_TRUE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = 0xf,
    };
    VkPipelineColorBlendStateCreateInfo blend = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1,
        .pAttachments = &over};
    VkDynamicState moving[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2,
        .pDynamicStates = moving};
    VkGraphicsPipelineCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2,
        .pStages = stages,
        .pVertexInputState = &input,
        .pInputAssemblyState = &assembly,
        .pViewportState = &viewport,
        .pRasterizationState = &raster,
        .pMultisampleState = &samples,
        .pColorBlendState = &blend,
        .pDynamicState = &dynamic,
        .layout = pipeline_layout,
        .renderPass = screen_pass,
    };
    VkResult made = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, NULL, &pipeline);
    vkDestroyShaderModule(device, module, NULL);
    if (made != VK_SUCCESS) return fail("vkCreateGraphicsPipelines", made);
    return 1;
}

static int make_framebuffer(VkRenderPass pass, VkImageView view, uint32_t w, uint32_t h, VkFramebuffer *out) {
    VkFramebufferCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass = pass,
        .attachmentCount = 1,
        .pAttachments = &view,
        .width = w,
        .height = h,
        .layers = 1,
    };
    CHECK(vkCreateFramebuffer(device, &info, NULL, out));
    return 1;
}

static int make_swapchain(void) {
    VkSurfaceCapabilitiesKHR can;
    CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &can));
    /* A third image lets a frame that runs a little long not halve the rate. */
    uint32_t wanted = SDL_max(can.minImageCount, 3u);
    if (can.maxImageCount) wanted = SDL_min(wanted, can.maxImageCount);
    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (shot_path) {
        if (can.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        else shot_path = NULL;
    }
    VkSwapchainCreateInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface,
        .minImageCount = wanted,
        .imageFormat = format,
        .imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = usage,
        .preTransform = can.currentTransform,
        .compositeAlpha = (can.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
            : (VkCompositeAlphaFlagBitsKHR)(can.supportedCompositeAlpha & -can.supportedCompositeAlpha),
        .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE,
    };
    CHECK(vkCreateSwapchainKHR(device, &info, NULL, &swapchain));
    CHECK(vkGetSwapchainImagesKHR(device, swapchain, &image_count, NULL));
    if (image_count > MAX_IMAGES) return fail("counting swapchain images", VK_ERROR_TOO_MANY_OBJECTS);
    CHECK(vkGetSwapchainImagesKHR(device, swapchain, &image_count, images));
    for (uint32_t i = 0; i < image_count; ++i) {
        VkSemaphoreCreateInfo semaphore = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        CHECK(vkCreateSemaphore(device, &semaphore, NULL, &rendered[i]));
        if (!make_view(images[i], format, &views[i])) return 0;
        if (!make_framebuffer(screen_pass, views[i], extent.width, extent.height, &targets[i])) return 0;
    }
    return 1;
}

static int make_frames(void) {
    VkCommandPoolCreateInfo commands = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = family,
    };
    CHECK(vkCreateCommandPool(device, &commands, NULL, &pool));
    VkDescriptorPoolSize sizes[2] = {
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, FRAMES + 1}, {VK_DESCRIPTOR_TYPE_SAMPLER, FRAMES + 1}};
    VkDescriptorPoolCreateInfo sets = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = FRAMES + 1,
        .poolSizeCount = 2,
        .pPoolSizes = sizes,
    };
    CHECK(vkCreateDescriptorPool(device, &sets, NULL, &descriptors));
    /* Linear and wrapping, as the engine's sampler is. */
    VkSamplerCreateInfo filter = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
    };
    CHECK(vkCreateSampler(device, &filter, NULL, &sampler));

    for (int i = 0; i < FRAMES; ++i) {
        Frame *f = &frames[i];
        VkCommandBufferAllocateInfo alloc = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = pool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        CHECK(vkAllocateCommandBuffers(device, &alloc, &f->commands));
        VkFenceCreateInfo fence = {
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
        CHECK(vkCreateFence(device, &fence, NULL, &f->done));
        if (!make_buffer(&f->vertices, VERTEX_BYTES, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)) return 0;
        if (!make_image(&f->backdrop, BACKDROP, BACKDROP, format,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) return 0;
        if (!make_framebuffer(backdrop_pass, f->backdrop.view, BACKDROP, BACKDROP, &f->backdrop_target)) return 0;
        f->copy = bind_texture(f->backdrop.view);
        if (!f->copy) return 0;
        if (on_display) {
            VkSemaphoreCreateInfo semaphore = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            CHECK(vkCreateSemaphore(device, &semaphore, NULL, &f->acquired));
        } else {
            if (!make_image(&f->screen, extent.width, extent.height, format,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) return 0;
            if (!make_framebuffer(screen_pass, f->screen.view, extent.width, extent.height, &f->screen_target)) return 0;
        }
        if ((!on_display || shot_path)
            && !make_buffer(&f->pixels, (VkDeviceSize)extent.width * extent.height * 4u,
                            VK_BUFFER_USAGE_TRANSFER_DST_BIT)) return 0;
    }
    return 1;
}

static int open_screen(void) {
    SDL_WindowFlags flags = getenv("WATERSORT_WINDOW") ? 0 : SDL_WINDOW_FULLSCREEN;
    if (!SDL_CreateWindowAndRenderer("Water Sort", 640, 480, flags, &window, &renderer)) {
        fprintf(stderr, "watersort: no window: %s\n", SDL_GetError());
        return 0;
    }
    SDL_HideCursor();
    SDL_SetRenderVSync(renderer, 1);
    int w = 0, h = 0;
    if (!SDL_GetRenderOutputSize(renderer, &w, &h) || w <= 0 || h <= 0) {
        fprintf(stderr, "watersort: no screen size: %s\n", SDL_GetError());
        return 0;
    }
    extent = (VkExtent2D){(uint32_t)w, (uint32_t)h};
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!texture) {
        fprintf(stderr, "watersort: no texture: %s\n", SDL_GetError());
        return 0;
    }
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
    fprintf(stderr, "watersort: screen %dx%d, %s on %s\n", w, h, SDL_GetRendererName(renderer),
            SDL_GetCurrentVideoDriver());
    return 1;
}

uint32_t wsr_open(void) {
    /* There is no window to have the focus when Vulkan drives the screen. */
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "watersort: SDL: %s\n", SDL_GetError());
        return 0;
    }
    shot_path = getenv("WATERSORT_SHOT");
    int alone = !getenv("WAYLAND_DISPLAY") && !getenv("DISPLAY") && !getenv("WATERSORT_WINDOW")
        && has_display_extensions();
    if (!pick_device(alone)) return 0;
    on_display = alone && open_display();
    if (!on_display) {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            fprintf(stderr, "watersort: SDL: %s\n", SDL_GetError());
            return 0;
        }
        if (!open_screen()) return 0;
    }
    VkImageLayout drawn = on_display ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    return make_device()
        && make_pass(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, &backdrop_pass)
        && make_pass(drawn, &screen_pass)
        && make_pipeline() && (!on_display || make_swapchain()) && make_frames();
}

uint32_t wsr_width(void) { return extent.width; }
uint32_t wsr_height(void) { return extent.height; }

/* Uploads the font atlas, RGBA8, once. */
uint32_t wsr_atlas(const uint8_t *pixels, size_t bytes, uint32_t width, uint32_t height) {
    if (bytes != (size_t)width * height * 4u) return 0;
    Buffer staging = {0};
    if (!make_buffer(&staging, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return 0;
    memcpy(staging.mapped, pixels, bytes);
    if (!flush(&staging)) return 0;
    if (!make_image(&atlas, width, height, VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) return 0;

    VkCommandBuffer commands = frames[0].commands;
    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    CHECK(vkBeginCommandBuffer(commands, &begin));
    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = atlas.image,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                         NULL, 1, &barrier);
    VkBufferImageCopy copy = {
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {width, height, 1}};
    vkCmdCopyBufferToImage(commands, staging.buffer, atlas.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0,
                         NULL, 1, &barrier);
    CHECK(vkEndCommandBuffer(commands));
    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &commands};
    CHECK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
    CHECK(vkQueueWaitIdle(queue));
    drop_buffer(&staging);
    atlas_set = bind_texture(atlas.view);
    return atlas_set != VK_NULL_HANDLE;
}

static void begin_pass(VkCommandBuffer commands, VkRenderPass pass, VkFramebuffer target, VkExtent2D size,
                       VkDeviceSize zero, VkBuffer vertices) {
    VkClearValue clear = {.color = {.float32 = {0.02f, 0.04f, 0.09f, 1.0f}}};
    VkRenderPassBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = pass,
        .framebuffer = target,
        .renderArea = {{0, 0}, size},
        .clearValueCount = 1,
        .pClearValues = &clear,
    };
    vkCmdBeginRenderPass(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport = {0, 0, (float)size.width, (float)size.height, 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, size};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindVertexBuffers(commands, 0, 1, &vertices, &zero);
}

static void use(VkCommandBuffer commands, VkDescriptorSet set) {
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, 1, &set, 0, NULL);
}

/* Copies an image that is ready to be read to where the CPU can read it. */
static void record_read(VkCommandBuffer commands, VkImage image, VkBuffer pixels) {
    VkBufferImageCopy copy = {
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {extent.width, extent.height, 1},
    };
    vkCmdCopyImageToBuffer(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pixels, 1, &copy);
    VkBufferMemoryBarrier readable = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = pixels,
        .size = VK_WHOLE_SIZE,
    };
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1,
                         &readable, 0, NULL);
}

/* Moves a swapchain image between being shown and being copied from. */
static void turn(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);
}

static int shot_due(void) {
    return shot_path && !quitting && SDL_GetTicks() - first_draw >= SHOT_MS;
}

static void write_shot(const Frame *f) {
    if (!invalidate(&f->pixels)) return;
    FILE *file = fopen(shot_path, "wb");
    if (!file) {
        fprintf(stderr, "watersort: cannot write %s\n", shot_path);
        return;
    }
    const uint8_t *pixel = f->pixels.mapped;
    int red = format == VK_FORMAT_B8G8R8A8_UNORM ? 2 : 0;
    fprintf(file, "P6\n%u %u\n255\n", extent.width, extent.height);
    for (uint32_t i = 0; i < extent.width * extent.height; ++i, pixel += 4) {
        uint8_t rgb[3] = {pixel[red], pixel[1], pixel[2 - red]};
        fwrite(rgb, 1, 3, file);
    }
    fclose(file);
}

/* Waits for a frame the GPU was given and has SDL put it on the screen. */
static int show(Frame *f) {
    CHECK(vkWaitForFences(device, 1, &f->done, VK_TRUE, UINT64_MAX));
    if (!invalidate(&f->pixels)) return 0;
    if (!SDL_UpdateTexture(texture, NULL, f->pixels.mapped, (int)extent.width * 4)
        || !SDL_RenderTexture(renderer, texture, NULL, NULL) || !SDL_RenderPresent(renderer)) {
        fprintf(stderr, "watersort: cannot show a frame: %s\n", SDL_GetError());
        return 0;
    }
    if (shot_due()) {
        write_shot(f);
        quitting = 1;
    }
    return 1;
}

/*
 * Draws what `watersort_kit.encode` wrote. Without a swapchain it shows the
 * frame before this one while the GPU draws this one, so that neither waits for
 * the other.
 */
uint32_t wsr_draw(const uint8_t *data, size_t bytes, uint32_t count) {
    if (count < 12 || bytes > VERTEX_BYTES || bytes < (size_t)count * STRIDE) {
        fprintf(stderr, "watersort: cannot draw %u vertices\n", count);
        return 0;
    }
    if (!first_draw) first_draw = SDL_GetTicks();
    Frame *f = &frames[frame_index];
    CHECK(vkWaitForFences(device, 1, &f->done, VK_TRUE, UINT64_MAX));
    memcpy(f->vertices.mapped, data, bytes);
    if (!flush(&f->vertices)) return 0;

    /* Waits here for the screen, which is what paces the game. */
    uint32_t image = 0;
    if (on_display) {
        VkResult got = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, f->acquired, VK_NULL_HANDLE, &image);
        if (got != VK_SUCCESS && got != VK_SUBOPTIMAL_KHR) return (uint32_t)fail("vkAcquireNextImageKHR", got);
    }
    int take = on_display && shot_due();

    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    CHECK(vkBeginCommandBuffer(f->commands, &begin));
    VkExtent2D small = {BACKDROP, BACKDROP};
    begin_pass(f->commands, backdrop_pass, f->backdrop_target, small, 0, f->vertices.buffer);
    use(f->commands, atlas_set);
    vkCmdDraw(f->commands, 6, 1, 0, 0);
    vkCmdEndRenderPass(f->commands);

    VkFramebuffer target = on_display ? targets[image] : f->screen_target;
    begin_pass(f->commands, screen_pass, target, extent, 0, f->vertices.buffer);
    use(f->commands, f->copy);
    vkCmdDraw(f->commands, 6, 1, 6, 0);
    use(f->commands, atlas_set);
    vkCmdDraw(f->commands, count - 12, 1, 12, 0);
    vkCmdEndRenderPass(f->commands);
    if (!on_display) {
        record_read(f->commands, f->screen.image, f->pixels.buffer);
    } else if (take) {
        turn(f->commands, images[image], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        record_read(f->commands, images[image], f->pixels.buffer);
        turn(f->commands, images[image], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    CHECK(vkEndCommandBuffer(f->commands));

    VkPipelineStageFlags at = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &f->commands};
    if (on_display) {
        submit.waitSemaphoreCount = 1;
        submit.pWaitSemaphores = &f->acquired;
        submit.pWaitDstStageMask = &at;
        submit.signalSemaphoreCount = 1;
        submit.pSignalSemaphores = &rendered[image];
    }
    CHECK(vkResetFences(device, 1, &f->done));
    CHECK(vkQueueSubmit(queue, 1, &submit, f->done));
    f->drawn = 1;
    frame_index = (frame_index + 1) % FRAMES;

    if (on_display) {
        VkPresentInfoKHR present = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &rendered[image],
            .swapchainCount = 1,
            .pSwapchains = &swapchain,
            .pImageIndices = &image,
        };
        VkResult shown = vkQueuePresentKHR(queue, &present);
        if (shown != VK_SUCCESS && shown != VK_SUBOPTIMAL_KHR) return (uint32_t)fail("vkQueuePresentKHR", shown);
        if (take) {
            CHECK(vkWaitForFences(device, 1, &f->done, VK_TRUE, UINT64_MAX));
            write_shot(f);
            quitting = 1;
        }
        return 1;
    }
    Frame *before = &frames[frame_index];
    return before->drawn ? (uint32_t)show(before) : 1u;
}

/* By position, so the log shows which way round a handheld's labels are. */
static void log_button(uint8_t button) {
    static const char *const names[] = {"south",  "east",     "west",      "north",         "select",
                                        "guide",  "start",    "left stick", "right stick",  "left shoulder",
                                        "right shoulder", "up", "down", "left", "right"};
    if (button < sizeof names / sizeof *names) fprintf(stderr, "watersort: button %s\n", names[button]);
}

/*
 * Returns a bit for each SDL_GamepadButton that is down or was tapped since the
 * last call, with the top bit set when the game should close. Writes the left
 * stick to `axes`.
 */
uint32_t wsr_poll(float *axes, size_t len) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_EVENT_QUIT:
            quitting = 1;
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            if (!pad) {
                pad = SDL_OpenGamepad(event.gdevice.which);
                if (pad) fprintf(stderr, "watersort: gamepad %s\n", SDL_GetGamepadName(pad));
            }
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (pad && SDL_GetGamepadID(pad) == event.gdevice.which) {
                SDL_CloseGamepad(pad);
                pad = NULL;
                held = tapped = 0;
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (event.gbutton.button < 31) {
                held |= 1u << event.gbutton.button;
                tapped |= 1u << event.gbutton.button;
                log_button(event.gbutton.button);
            }
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            if (event.gbutton.button < 31) held &= ~(1u << event.gbutton.button);
            break;
        default:
            break;
        }
    }
    if (len >= 2) {
        axes[0] = pad ? SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX) / 32767.0f : 0.0f;
        axes[1] = pad ? SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) / 32767.0f : 0.0f;
    }
    uint32_t buttons = held | tapped;
    tapped = 0;
    return buttons | (quitting ? QUIT_BIT : 0u);
}

void wsr_close(void) {
    if (device) {
        vkDeviceWaitIdle(device);
        for (int i = 0; i < FRAMES; ++i) {
            Frame *f = &frames[i];
            vkDestroyFramebuffer(device, f->backdrop_target, NULL);
            drop_image(&f->backdrop);
            drop_buffer(&f->vertices);
            vkDestroyFramebuffer(device, f->screen_target, NULL);
            drop_image(&f->screen);
            drop_buffer(&f->pixels);
            vkDestroySemaphore(device, f->acquired, NULL);
            vkDestroyFence(device, f->done, NULL);
        }
        for (uint32_t i = 0; i < image_count; ++i) {
            vkDestroyFramebuffer(device, targets[i], NULL);
            vkDestroyImageView(device, views[i], NULL);
            vkDestroySemaphore(device, rendered[i], NULL);
        }
        if (swapchain) vkDestroySwapchainKHR(device, swapchain, NULL);
        drop_image(&atlas);
        vkDestroySampler(device, sampler, NULL);
        vkDestroyDescriptorPool(device, descriptors, NULL);
        vkDestroyCommandPool(device, pool, NULL);
        vkDestroyPipeline(device, pipeline, NULL);
        vkDestroyPipelineLayout(device, pipeline_layout, NULL);
        vkDestroyDescriptorSetLayout(device, set_layout, NULL);
        vkDestroyRenderPass(device, backdrop_pass, NULL);
        vkDestroyRenderPass(device, screen_pass, NULL);
        vkDestroyDevice(device, NULL);
    }
    if (surface) vkDestroySurfaceKHR(instance, surface, NULL);
    if (instance) vkDestroyInstance(instance, NULL);
    if (pad) SDL_CloseGamepad(pad);
    if (texture) SDL_DestroyTexture(texture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
}
