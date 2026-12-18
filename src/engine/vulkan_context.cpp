#include "engine/vulkan_context.h"

#include <GLFW/glfw3.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

#include "engine/platform_window.h"
#include "engine/scene.h"
#include "terrain/chunked_terrain.h"
#include "terrain/terrain_config.h"

// Embedded SPIR-V (generated at build time by cmake/spv_to_header.cmake).
#include "terrain_frag_spv.h"
#include "terrain_vert_spv.h"

namespace demo {
namespace {

[[noreturn]] void vulkanFail(const char* what) {
    throw std::runtime_error(std::string("Vulkan: ") + what);
}

template <typename T>
void checkResult(T result, const char* what) {
    if (result != vk::Result::eSuccess) vulkanFail(what);
}

bool isNull(vk::SwapchainKHR h)   { return static_cast<VkSwapchainKHR>(h) == VK_NULL_HANDLE; }
bool isNull(vk::ImageView h)      { return static_cast<VkImageView>(h) == VK_NULL_HANDLE; }
bool isNull(vk::Image h)          { return static_cast<VkImage>(h) == VK_NULL_HANDLE; }
bool isNull(vk::Buffer h)         { return static_cast<VkBuffer>(h) == VK_NULL_HANDLE; }
bool isNull(vk::DeviceMemory h)   { return static_cast<VkDeviceMemory>(h) == VK_NULL_HANDLE; }
bool isNull(vk::Pipeline h)       { return static_cast<VkPipeline>(h) == VK_NULL_HANDLE; }
bool isNull(vk::ShaderModule h)   { return static_cast<VkShaderModule>(h) == VK_NULL_HANDLE; }
bool isNull(vk::RenderPass h)     { return static_cast<VkRenderPass>(h) == VK_NULL_HANDLE; }
bool isNull(vk::PipelineLayout h) { return static_cast<VkPipelineLayout>(h) == VK_NULL_HANDLE; }
bool isNull(vk::DescriptorSetLayout h) { return static_cast<VkDescriptorSetLayout>(h) == VK_NULL_HANDLE; }
bool isNull(vk::DescriptorPool h) { return static_cast<VkDescriptorPool>(h) == VK_NULL_HANDLE; }
bool isNull(vk::CommandPool h)    { return static_cast<VkCommandPool>(h) == VK_NULL_HANDLE; }
bool isNull(vk::Semaphore h)      { return static_cast<VkSemaphore>(h) == VK_NULL_HANDLE; }
bool isNull(vk::Fence h)          { return static_cast<VkFence>(h) == VK_NULL_HANDLE; }

} // namespace

VulkanContext::~VulkanContext() {
    if (static_cast<VkDevice>(device_) == VK_NULL_HANDLE) return; // never initialized
    device_.waitIdle();

    for (auto fb : framebuffers_) device_.destroyFramebuffer(fb);
    framebuffers_.clear();
    destroyDepthResources();
    destroyMsaaResources();

    if (!isNull(pipeline_))       { device_.destroyPipeline(pipeline_); pipeline_ = vk::Pipeline(VK_NULL_HANDLE); }
    if (!isNull(vertModule_))     { device_.destroyShaderModule(vertModule_); vertModule_ = vk::ShaderModule(VK_NULL_HANDLE); }
    if (!isNull(fragModule_))     { device_.destroyShaderModule(fragModule_); fragModule_ = vk::ShaderModule(VK_NULL_HANDLE); }
    if (!isNull(descriptorPool_)) { device_.destroyDescriptorPool(descriptorPool_); descriptorPool_ = vk::DescriptorPool(VK_NULL_HANDLE); }
    if (!isNull(commandPool_))    { device_.destroyCommandPool(commandPool_); commandPool_ = vk::CommandPool(VK_NULL_HANDLE); }
    for (auto s : imageAvailableSemaphores_) if (!isNull(s)) device_.destroySemaphore(s);
    for (auto s : renderFinishedSemaphores_) if (!isNull(s)) device_.destroySemaphore(s);
    for (auto f : inFlightFences_)           if (!isNull(f)) device_.destroyFence(f);

    auto unmapFree = [this](vk::DeviceMemory mem, void* mapped) {
        if (isNull(mem)) return;
        if (mapped) device_.unmapMemory(mem);
        device_.freeMemory(mem);
    };
    for (size_t i = 0; i < uboMemories_.size(); ++i) {
        if (!isNull(uboBuffers_[i])) device_.destroyBuffer(uboBuffers_[i]);
        unmapFree(uboMemories_[i], uboMapped_[i]);
    }
    for (PendingChunk& p : pendingChunks_) freeChunkGpu(p.g);
    pendingChunks_.clear();
    for (GpuChunk& g : gpuChunks_) freeChunkGpu(g);
    gpuChunks_.clear();

    if (!isNull(renderPass_))     { device_.destroyRenderPass(renderPass_); renderPass_ = vk::RenderPass(VK_NULL_HANDLE); }
    if (!isNull(pipelineLayout_)) { device_.destroyPipelineLayout(pipelineLayout_); pipelineLayout_ = vk::PipelineLayout(VK_NULL_HANDLE); }
    if (!isNull(descriptorSetLayout_)) {
        device_.destroyDescriptorSetLayout(descriptorSetLayout_);
        descriptorSetLayout_ = vk::DescriptorSetLayout(VK_NULL_HANDLE);
    }

    for (auto v : swapChainViews_) if (!isNull(v)) device_.destroyImageView(v);
    swapChainViews_.clear();
    if (!isNull(swapChain_)) { device_.destroySwapchainKHR(swapChain_); swapChain_ = vk::SwapchainKHR(VK_NULL_HANDLE); }

    // NOTE: the VkDevice/VkInstance/VkSurfaceKHR are intentionally left to
    // process-exit cleanup; destroying them here buys nothing for a demo and
    // avoids ordering hazards with GLFW's teardown.
}

// ---------------------------------------------------------------------------
// init / frame
// ---------------------------------------------------------------------------

void VulkanContext::init(PlatformWindow& window, const TerrainConfig& cfg) {
    window_ = &window;
    cfg_    = &cfg;

    msaaSamples_ = vk::SampleCountFlagBits::e1;

    createInstanceAndSurface(window);
    pickPhysicalDevice();

    // MSAA: highest sample count the device supports for BOTH color and depth
    // framebuffers. 1 = off, and the resolve path is then skipped entirely.
    if (cfg.enableMSAA) {
        const auto lim       = physicalDevice_.getProperties().limits;
        const auto supported = lim.framebufferColorSampleCounts & lim.framebufferDepthSampleCounts;
        for (const auto s : {vk::SampleCountFlagBits::e32, vk::SampleCountFlagBits::e16,
                             vk::SampleCountFlagBits::e8,  vk::SampleCountFlagBits::e4,
                             vk::SampleCountFlagBits::e2}) {
            if (supported & s) { msaaSamples_ = s; break; }
        }
    }
    std::printf("msaa         : %ux\n", static_cast<int>(msaaSamples_));

    createLogicalDevice();
    querySurfaceDetails();

    int w = 0, h = 0;
    window.getFramebufferSize(w, h);
    if (w <= 0 || h <= 0) { w = cfg.windowWidth; h = cfg.windowHeight; }

    createSwapChain(static_cast<uint32_t>(w), static_cast<uint32_t>(h), vk::SwapchainKHR(VK_NULL_HANDLE));
    lastRequestedWidth_  = static_cast<uint32_t>(w);
    lastRequestedHeight_ = static_cast<uint32_t>(h);

    createDepthResources();
    createMsaaResources();
    createRenderPass();
    createDescriptorResources();
    createPipeline();
    createCommandResources();
    createSyncObjects();
    createFramebuffers();
}

void VulkanContext::drawFrame(const SceneUBO& scene) {
    int w = 0, h = 0;
    window_->getFramebufferSize(w, h);
    if (w <= 0 || h <= 0) {
        window_->pollEvents(); // iconified: nothing to render into
        return;
    }

    if (needsRecreate_ ||
        static_cast<uint32_t>(w) != lastRequestedWidth_ ||
        static_cast<uint32_t>(h) != lastRequestedHeight_) {
        needsRecreate_ = false;
        recreateSwapChain(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    }

    // Wait for this frame's slot to be free, then reuse it.
    checkResult(device_.waitForFences(1, &inFlightFences_[currentFrame_], VK_TRUE,
                                      std::numeric_limits<uint64_t>::max()),
                "waitForFences");
    checkResult(device_.resetFences(1, &inFlightFences_[currentFrame_]), "resetFences");

    // Push scene uniforms (persistent host-coherent mapping).
    std::memcpy(uboMapped_[currentFrame_], &scene, sizeof(SceneUBO));

    uint32_t imageIndex = 0;
    const vk::Result acquired = device_.acquireNextImageKHR(
        swapChain_, std::numeric_limits<uint64_t>::max(),
        imageAvailableSemaphores_[currentFrame_], vk::Fence(VK_NULL_HANDLE), &imageIndex);

    if (acquired == vk::Result::eSuboptimalKHR || acquired == vk::Result::eErrorOutOfDateKHR) {
        needsRecreate_ = true; // e.g. resize happened mid-flight; rebuild next frame
        return;
    }
    if (acquired == vk::Result::eTimeout) return; // GPU behind; skip this frame
    checkResult(acquired, "acquireNextImageKHR");

    // Sky == fog color; the shader outputs gamma-encoded color to a UNORM
    // surface, so the clear color must be gamma-encoded too.
    const glm::vec3 skySrgb = glm::pow(glm::vec3(scene.fog), glm::vec3(1.0f / 2.2f));
    recordCommandBuffer(imageIndex, skySrgb);

    vk::SubmitInfo submit{};
    submit.waitSemaphoreCount   = 1;
    submit.pWaitSemaphores      = &imageAvailableSemaphores_[currentFrame_];
    submit.pWaitDstStageMask    = &waitStage_;
    submit.commandBufferCount   = 1;
    submit.pCommandBuffers      = &commandBuffers_[currentFrame_];
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores    = &renderFinishedSemaphores_[currentFrame_];
    checkResult(graphicsQueue_.submit(1, &submit, inFlightFences_[currentFrame_]), "queueSubmit");

    vk::PresentInfoKHR present{};
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores    = &renderFinishedSemaphores_[currentFrame_];
    present.swapchainCount     = 1;
    present.pSwapchains        = &swapChain_;
    present.pImageIndices      = &imageIndex;
    const vk::Result presented = graphicsQueue_.presentKHR(&present);
    if (presented == vk::Result::eErrorOutOfDateKHR || presented == vk::Result::eSuboptimalKHR) {
        needsRecreate_ = true;
    } else {
        checkResult(presented, "presentKHR");
    }

    currentFrame_ = (currentFrame_ + 1) % kFramesInFlight;
}

// ---------------------------------------------------------------------------
// setup phases
// ---------------------------------------------------------------------------

void VulkanContext::createInstanceAndSurface(PlatformWindow& window) {
    uint32_t extCount = 0;
    const char* const* glfwExts = glfwGetRequiredInstanceExtensions(&extCount);
    if (glfwExts == nullptr || extCount == 0) vulkanFail("glfwGetRequiredInstanceExtensions");

    std::vector<const char*> extensions(glfwExts, glfwExts + extCount);

    // DEBUG: what does GLFW wants the instance to carry?
    std::printf("instance extensions:");
    for (uint32_t i = 0; i < extCount; ++i) std::printf(" %s", extensions[i]);
    std::printf("\n");

    vk::ApplicationInfo app{};
    app.pApplicationName   = "Dirt Pad Demo";
    app.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app.pEngineName        = "SmoothTerrainDemo";
    app.engineVersion      = VK_MAKE_VERSION(1, 0, 0);
    // apiVersion left at 0: bind to the highest version the device supports.

    vk::InstanceCreateInfo ici{};
    ici.pApplicationInfo             = &app;
    ici.enabledExtensionCount        = static_cast<uint32_t>(extensions.size());
    ici.ppEnabledExtensionNames      = extensions.data();

    instance_ = vk::createInstance(ici);

    VkSurfaceKHR rawSurface = VK_NULL_HANDLE;
    // NOTE: GLFW 3.5 returns VkResult from glfwCreateWindowSurface (VK_SUCCESS == 0),
    // NOT GLFW_TRUE. Comparing against GLFW_TRUE misreads success as failure!
    const VkResult surfaceResult =
        glfwCreateWindowSurface(static_cast<VkInstance>(instance_), window.handle(), nullptr, &rawSurface);
    if (surfaceResult != VK_SUCCESS) {
        const char* desc = nullptr;
        glfwGetError(&desc);
        throw std::runtime_error(std::string("glfwCreateWindowSurface failed: VkResult ") +
                                 std::to_string(static_cast<int>(surfaceResult)) +
                                 (desc ? std::string(": ") + desc : std::string()));
    }
    surface_ = vk::SurfaceKHR(rawSurface);
}

void VulkanContext::pickPhysicalDevice() {
    const auto devices = instance_.enumeratePhysicalDevices();
    if (devices.empty()) vulkanFail("no Vulkan physical devices");

    physicalDevice_ = devices[0];
    for (const auto& d : devices) {
        if (d.getProperties().deviceType == vk::PhysicalDeviceType::eDiscreteGpu) {
            physicalDevice_ = d;
            break; // prefer discrete GPU (this demo targets one; iGPU works too)
        }
    }
}

void VulkanContext::createLogicalDevice() {
    const auto families = physicalDevice_.getQueueFamilyProperties();
    if (families.empty()) vulkanFail("no queue families");

    uint32_t gfx = UINT32_MAX;
    uint32_t pres = UINT32_MAX;
    for (uint32_t i = 0; i < families.size(); ++i) {
        if (!(families[i].queueFlags & vk::QueueFlagBits::eGraphics)) continue;
        if (gfx == UINT32_MAX) gfx = i;
        if (pres == UINT32_MAX && physicalDevice_.getSurfaceSupportKHR(i, surface_)) pres = i;
    }
    if (pres == UINT32_MAX) { // separate present-capable family
        for (uint32_t i = 0; i < families.size(); ++i) {
            if (physicalDevice_.getSurfaceSupportKHR(i, surface_)) { pres = i; break; }
        }
    }
    if (gfx == UINT32_MAX || pres == UINT32_MAX) vulkanFail("no suitable queue family");
    graphicsFamily_ = gfx;
    presentFamily_  = pres;

    float priority = 1.0f;
    std::vector<vk::DeviceQueueCreateInfo> queues;
    vk::DeviceQueueCreateInfo q{};
    q.queueFamilyIndex = graphicsFamily_;
    q.queueCount       = 1;
    q.pQueuePriorities = &priority;
    queues.push_back(q);
    if (presentFamily_ != graphicsFamily_) {
        q.queueFamilyIndex = presentFamily_;
        queues.push_back(q);
    }

    // NOTE: VK_KHR_swapchain is a preprocessor GUARD macro (= 1) in the Vulkan
    // headers — "Do not pass it to API calls." The actual extension name string
    // is VK_KHR_SWAPCHAIN_EXTENSION_NAME. Passing the guard here would silently
    // build a vector(size=1) of nullptrs (braced-init picks vector(size_type)!),
    // leaving the swapchain extension un-enabled -> NULL dispatch -> crash.
    std::vector<const char*> deviceExtensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    vk::DeviceCreateInfo dci{};
    dci.queueCreateInfoCount     = static_cast<uint32_t>(queues.size());
    dci.pQueueCreateInfos        = queues.data();
    dci.enabledExtensionCount    = static_cast<uint32_t>(deviceExtensions.size());
    dci.ppEnabledExtensionNames  = deviceExtensions.data();

    device_ = physicalDevice_.createDevice(dci);
    graphicsQueue_ = device_.getQueue(graphicsFamily_, 0);
}

void VulkanContext::querySurfaceDetails() {
    const auto formats = physicalDevice_.getSurfaceFormatsKHR(surface_);
    if (formats.empty()) vulkanFail("no surface formats");
    surfaceFormat_ = formats[0];
    for (const auto& f : formats) {
        if (f.format == vk::Format::eB8G8R8A8Unorm) { surfaceFormat_ = f; break; }
    }

    const auto modes = physicalDevice_.getSurfacePresentModesKHR(surface_);
    if (modes.empty()) vulkanFail("no present modes");
    // FIFO (vsync) is always supported; mailbox lowers latency where available.
    presentMode_ = static_cast<vk::PresentModeKHR>(VK_PRESENT_MODE_FIFO_KHR);
    for (const auto m : modes) {
        if (static_cast<uint32_t>(m) == static_cast<uint32_t>(VK_PRESENT_MODE_MAILBOX_KHR)) {
            presentMode_ = static_cast<vk::PresentModeKHR>(VK_PRESENT_MODE_MAILBOX_KHR);
            break;
        }
    }
}

void VulkanContext::createSwapChain(uint32_t width, uint32_t height, vk::SwapchainKHR oldSwapChain) {
    const auto caps = physicalDevice_.getSurfaceCapabilitiesKHR(surface_);

    uint32_t desired = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && desired > caps.maxImageCount) desired = caps.maxImageCount;

    vk::Extent2D extent{};
    extent.width  = width;
    extent.height = height;
    if (caps.currentExtent.width != 0xFFFFFFFFu) {
        extent = caps.currentExtent;
    } else {
        extent.width  = std::clamp(width,  caps.minImageExtent.width,  caps.maxImageExtent.width);
        extent.height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    swapExtent_ = extent;

    std::array<uint32_t, 2> familyIndices{graphicsFamily_, presentFamily_};

    vk::SwapchainCreateInfoKHR sci{};
    sci.surface         = surface_;
    sci.minImageCount   = desired;
    sci.imageFormat     = surfaceFormat_.format;
    sci.imageColorSpace = surfaceFormat_.colorSpace;
    sci.imageExtent     = extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage      = vk::ImageUsageFlagBits::eColorAttachment;
    if (graphicsFamily_ != presentFamily_) {
        sci.imageSharingMode      = vk::SharingMode::eConcurrent;
        sci.queueFamilyIndexCount = 2;
        sci.pQueueFamilyIndices   = familyIndices.data();
    } else {
        sci.imageSharingMode      = vk::SharingMode::eExclusive;
        sci.queueFamilyIndexCount = 0;
        sci.pQueueFamilyIndices   = nullptr;
    }
    sci.preTransform   = caps.currentTransform;
    // compositeAlpha stays 0 == VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
    sci.presentMode    = presentMode_;
    sci.oldSwapchain   = oldSwapChain;

    swapChain_ = device_.createSwapchainKHR(sci);
    if (isNull(swapChain_)) {
        vulkanFail("vkCreateSwapchainKHR returned a null swapchain "
                   "(is VK_KHR_SWAPCHAIN_EXTENSION_NAME enabled on the device?)");
    }

    const auto images = device_.getSwapchainImagesKHR(swapChain_);
    swapChainImages_ = images;
    swapChainViews_.clear();
    swapChainViews_.reserve(images.size());
    for (const auto image : images) {
        vk::ImageViewCreateInfo vi{};
        vi.image     = image;
        vi.viewType  = vk::ImageViewType::e2D;
        vi.format    = surfaceFormat_.format;
        vi.subresourceRange.aspectMask     = vk::ImageAspectFlagBits::eColor;
        vi.subresourceRange.baseMipLevel   = 0;
        vi.subresourceRange.levelCount     = 1;
        vi.subresourceRange.baseArrayLayer = 0;
        vi.subresourceRange.layerCount     = 1;
        swapChainViews_.push_back(device_.createImageView(vi));
    }
}

void VulkanContext::createDepthResources() {
    vk::ImageCreateInfo ii{};
    ii.imageType   = vk::ImageType::e2D;
    ii.format      = vk::Format::eD32Sfloat;
    ii.extent.width  = swapExtent_.width;
    ii.extent.height = swapExtent_.height;
    ii.extent.depth  = 1;
    ii.mipLevels    = 1;
    ii.arrayLayers  = 1;
    ii.samples      = msaaSamples_;
    ii.tiling       = vk::ImageTiling::eOptimal;
    ii.usage        = vk::ImageUsageFlagBits::eDepthStencilAttachment;
    ii.sharingMode  = vk::SharingMode::eExclusive;
    ii.initialLayout = vk::ImageLayout::eUndefined;
    depthImage_ = device_.createImage(ii);

    const auto req = device_.getImageMemoryRequirements(depthImage_);
    vk::MemoryAllocateInfo mai{};
    mai.allocationSize  = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal);
    depthMemory_ = device_.allocateMemory(mai);
    device_.bindImageMemory(depthImage_, depthMemory_, 0);

    vk::ImageViewCreateInfo vi{};
    vi.image     = depthImage_;
    vi.viewType  = vk::ImageViewType::e2D;
    vi.format    = vk::Format::eD32Sfloat;
    vi.subresourceRange.aspectMask     = vk::ImageAspectFlagBits::eDepth;
    vi.subresourceRange.baseMipLevel   = 0;
    vi.subresourceRange.levelCount     = 1;
    vi.subresourceRange.baseArrayLayer = 0;
    vi.subresourceRange.layerCount     = 1;
    depthView_ = device_.createImageView(vi);
}

void VulkanContext::createMsaaResources() {
    if (!usingMsaa()) return;

    vk::ImageCreateInfo ii{};
    ii.imageType   = vk::ImageType::e2D;
    ii.format      = surfaceFormat_.format;
    ii.extent.width  = swapExtent_.width;
    ii.extent.height = swapExtent_.height;
    ii.extent.depth  = 1;
    ii.mipLevels    = 1;
    ii.arrayLayers  = 1;
    ii.samples      = msaaSamples_;
    ii.tiling       = vk::ImageTiling::eOptimal;
    // COLOR_ATTACHMENT for the render pass, TRANSFER_SRC for the resolve read.
    ii.usage        = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc;
    ii.sharingMode  = vk::SharingMode::eExclusive;
    ii.initialLayout = vk::ImageLayout::eUndefined;
    msaaColorImage_ = device_.createImage(ii);

    const auto req = device_.getImageMemoryRequirements(msaaColorImage_);
    vk::MemoryAllocateInfo mai{};
    mai.allocationSize  = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal);
    msaaColorMemory_ = device_.allocateMemory(mai);
    device_.bindImageMemory(msaaColorImage_, msaaColorMemory_, 0);

    vk::ImageViewCreateInfo vi{};
    vi.image     = msaaColorImage_;
    vi.viewType  = vk::ImageViewType::e2D;
    vi.format    = surfaceFormat_.format;
    vi.subresourceRange.aspectMask     = vk::ImageAspectFlagBits::eColor;
    vi.subresourceRange.baseMipLevel   = 0;
    vi.subresourceRange.levelCount     = 1;
    vi.subresourceRange.baseArrayLayer = 0;
    vi.subresourceRange.layerCount     = 1;
    msaaColorView_ = device_.createImageView(vi);
}

void VulkanContext::destroyMsaaResources() {
    if (!isNull(msaaColorView_))   { device_.destroyImageView(msaaColorView_); msaaColorView_ = vk::ImageView(VK_NULL_HANDLE); }
    if (!isNull(msaaColorImage_))  { device_.destroyImage(msaaColorImage_); msaaColorImage_ = vk::Image(VK_NULL_HANDLE); }
    if (!isNull(msaaColorMemory_)) { device_.freeMemory(msaaColorMemory_); msaaColorMemory_ = vk::DeviceMemory(VK_NULL_HANDLE); }
}

void VulkanContext::destroyDepthResources() {
    if (!isNull(depthView_))   { device_.destroyImageView(depthView_); depthView_ = vk::ImageView(VK_NULL_HANDLE); }
    if (!isNull(depthImage_))  { device_.destroyImage(depthImage_); depthImage_ = vk::Image(VK_NULL_HANDLE); }
    if (!isNull(depthMemory_)) { device_.freeMemory(depthMemory_); depthMemory_ = vk::DeviceMemory(VK_NULL_HANDLE); }
}

void VulkanContext::createRenderPass() {
    std::vector<vk::AttachmentDescription> attachments(2);

    auto& color = attachments[0];
    color.format         = surfaceFormat_.format;
    color.samples        = msaaSamples_;
    color.loadOp         = vk::AttachmentLoadOp::eClear;
    color.storeOp        = vk::AttachmentStoreOp::eStore;
    color.stencilLoadOp  = vk::AttachmentLoadOp::eDontCare;
    color.stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
    color.initialLayout  = vk::ImageLayout::eUndefined;
    // With MSAA the color attachment is our own multisampled image: end in
    // TRANSFER_SRC_OPTIMAL so recordCommandBuffer can resolve it onto the
    // swapchain image. Without MSAA we render straight into the swapchain
    // image and end in PRESENT_SRC.
    color.finalLayout    = usingMsaa() ? vk::ImageLayout::eTransferSrcOptimal
                                       : vk::ImageLayout::ePresentSrcKHR;

    auto& depth = attachments[1];
    depth.format         = vk::Format::eD32Sfloat;
    depth.samples        = msaaSamples_;
    depth.loadOp         = vk::AttachmentLoadOp::eClear;
    depth.storeOp        = vk::AttachmentStoreOp::eDontCare;
    depth.stencilLoadOp  = vk::AttachmentLoadOp::eDontCare;
    depth.stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
    depth.initialLayout  = vk::ImageLayout::eUndefined;
    depth.finalLayout    = vk::ImageLayout::eDepthStencilAttachmentOptimal;

    std::vector<vk::AttachmentReference> refs(2);
    refs[0].attachment = 0;
    refs[0].layout     = vk::ImageLayout::eColorAttachmentOptimal;
    refs[1].attachment = 1;
    refs[1].layout     = vk::ImageLayout::eDepthStencilAttachmentOptimal;

    vk::SubpassDescription subpass{};
    subpass.pipelineBindPoint    = vk::PipelineBindPoint::eGraphics;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments    = refs.data();
    subpass.pDepthStencilAttachment = &refs[1];

    // No subpass dependencies: all cross-frame / cross-queue ordering is
    // handled by the acquire/present semaphores and the in-flight fences.

    vk::RenderPassCreateInfo rci{};
    rci.attachmentCount = static_cast<uint32_t>(attachments.size());
    rci.pAttachments    = attachments.data();
    rci.subpassCount    = 1;
    rci.pSubpasses      = &subpass;
    rci.dependencyCount = 0;
    rci.pDependencies   = nullptr;

    renderPass_ = device_.createRenderPass(rci);
}

void VulkanContext::createDescriptorResources() {
    // Per-frame-in-flight UBOs, persistently mapped (host coherent: no flush needed).
    uboBuffers_.resize(kFramesInFlight);
    uboMemories_.resize(kFramesInFlight);
    uboMapped_.resize(kFramesInFlight);
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        uboBuffers_[i] = createMappedBuffer(sizeof(SceneUBO), vk::BufferUsageFlagBits::eUniformBuffer,
                                            nullptr, uboMemories_[i], uboMapped_[i]);
    }

    vk::DescriptorSetLayoutBinding binding{};
    binding.binding         = 0;
    binding.descriptorType  = vk::DescriptorType::eUniformBuffer;
    binding.descriptorCount = 1;
    // Both stages read this UBO; vertex-only stageFlags left the fragment
    // stage's binding undefined (driver handed it zeros -> black terrain).
    binding.stageFlags      = vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment;

    vk::DescriptorSetLayoutCreateInfo dlci{};
    dlci.bindingCount = 1;
    dlci.pBindings    = &binding;
    descriptorSetLayout_ = device_.createDescriptorSetLayout(dlci);

    vk::DescriptorPoolSize poolSize{};
    poolSize.type            = vk::DescriptorType::eUniformBuffer;
    poolSize.descriptorCount = kFramesInFlight;

    vk::DescriptorPoolCreateInfo dpci{};
    dpci.maxSets       = kFramesInFlight;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes    = &poolSize;
    descriptorPool_ = device_.createDescriptorPool(dpci);

    descriptorSets_.resize(kFramesInFlight);
    vk::DescriptorSetAllocateInfo dai{};
    dai.descriptorPool     = descriptorPool_;
    dai.descriptorSetCount = kFramesInFlight;
    // NOTE: pSetLayouts must point to an ARRAY of descriptorSetCount handles.
    // Taking the address of the single member (&descriptorSetLayout_) made the
    // driver read one past it into adjacent memory -> NULL-deref segfault in
    // libnvidia-glcore inside vkAllocateDescriptorSets.
    std::array<vk::DescriptorSetLayout, kFramesInFlight> setLayouts{};
    setLayouts.fill(descriptorSetLayout_);
    dai.pSetLayouts = setLayouts.data();
    checkResult(device_.allocateDescriptorSets(&dai, descriptorSets_.data()), "allocateDescriptorSets");

    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        vk::DescriptorBufferInfo bufferInfo{};
        bufferInfo.buffer = uboBuffers_[i];
        bufferInfo.offset = 0;
        bufferInfo.range  = sizeof(SceneUBO);

        vk::WriteDescriptorSet write{};
        write.dstSet           = descriptorSets_[i];
        write.descriptorCount  = 1;
        write.descriptorType   = vk::DescriptorType::eUniformBuffer;
        write.pBufferInfo      = &bufferInfo;

        device_.updateDescriptorSets(1, &write, 0, nullptr);
    }
}

void VulkanContext::createPipeline() {
    vk::ShaderModuleCreateInfo vsmci{};
    vsmci.codeSize = terrain_vert_spv_LEN;
    vsmci.pCode    = reinterpret_cast<const uint32_t*>(terrain_vert_spv);
    vertModule_ = device_.createShaderModule(vsmci);

    vk::ShaderModuleCreateInfo fsmci{};
    fsmci.codeSize = terrain_frag_spv_LEN;
    fsmci.pCode    = reinterpret_cast<const uint32_t*>(terrain_frag_spv);
    fragModule_ = device_.createShaderModule(fsmci);

    vk::PipelineLayoutCreateInfo plci{};
    plci.setLayoutCount = 1;
    plci.pSetLayouts    = &descriptorSetLayout_;
    pipelineLayout_ = device_.createPipelineLayout(plci);

    std::array<vk::VertexInputBindingDescription, 1> bindings{};
    bindings[0].binding   = 0;
    bindings[0].stride    = sizeof(MeshVertex);
    bindings[0].inputRate = vk::VertexInputRate::eVertex;

    std::array<vk::VertexInputAttributeDescription, 3> attrs{};
    attrs[0].location = 0; attrs[0].binding = 0;
    attrs[0].format   = vk::Format::eR32G32B32Sfloat;  // position is a vec3!
    attrs[0].offset   = offsetof(MeshVertex, position);
    attrs[1].location = 1; attrs[1].binding = 0;
    attrs[1].format   = vk::Format::eR32G32B32Sfloat;
    attrs[1].offset   = offsetof(MeshVertex, normal);
    attrs[2].location = 2; attrs[2].binding = 0;
    attrs[2].format   = vk::Format::eR32G32B32Sfloat;
    attrs[2].offset   = offsetof(MeshVertex, color);

    vk::PipelineVertexInputStateCreateInfo vi{};
    vi.vertexBindingDescriptionCount   = 1;
    vi.pVertexBindingDescriptions      = bindings.data();
    vi.vertexAttributeDescriptionCount = 3;
    vi.pVertexAttributeDescriptions    = attrs.data();

    vk::PipelineInputAssemblyStateCreateInfo ia{};
    ia.topology               = vk::PrimitiveTopology::eTriangleList;
    ia.primitiveRestartEnable = VK_FALSE;

    // Dynamic viewport/scissor (swapchain-sized); initial values below are
    // placeholders that the per-frame state overrides.
    vk::Viewport defaultViewport{};
    defaultViewport.width  = 1.0f;
    defaultViewport.height = 1.0f;
    defaultViewport.maxDepth = 1.0f;
    vk::Rect2D defaultScissor{};
    defaultScissor.extent.width  = 1;
    defaultScissor.extent.height = 1;

    std::array<vk::DynamicState, 2> dynamicStates{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    // NOTE: this Vulkan-headers version moved dynamic state OUT of the viewport
    // struct into its own create-info, hung off GraphicsPipelineCreateInfo.pDynamicState.
    vk::PipelineDynamicStateCreateInfo dynState{};
    dynState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynState.pDynamicStates    = dynamicStates.data();

    vk::PipelineViewportStateCreateInfo vp{};
    vp.viewportCount    = 1;
    vp.pViewports       = &defaultViewport;
    vp.scissorCount     = 1;
    vp.pScissors        = &defaultScissor;

    vk::PipelineRasterizationStateCreateInfo rs{};
    rs.polygonMode       = vk::PolygonMode::eFill;
    rs.cullMode          = vk::CullModeFlagBits::eNone; // heightfield + skirt: keep it simple
    rs.frontFace         = vk::FrontFace::eCounterClockwise;
    rs.lineWidth         = 1.0f;
    rs.depthClampEnable  = VK_FALSE;
    rs.rasterizerDiscardEnable = VK_FALSE;

    vk::PipelineMultisampleStateCreateInfo ms{};
    ms.rasterizationSamples = msaaSamples_;
    ms.sampleShadingEnable  = VK_FALSE;
    ms.minSampleShading     = 1.0f;

    vk::PipelineDepthStencilStateCreateInfo ds{};
    ds.depthTestEnable     = VK_TRUE;
    ds.depthWriteEnable    = VK_TRUE;
    ds.depthCompareOp      = vk::CompareOp::eLess;
    ds.depthBoundsTestEnable = VK_FALSE;
    ds.stencilTestEnable   = VK_FALSE;

    vk::PipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_FALSE;
    blend.colorWriteMask = vk::ColorComponentFlagBits::eR
                         | vk::ColorComponentFlagBits::eG
                         | vk::ColorComponentFlagBits::eB
                         | vk::ColorComponentFlagBits::eA;

    vk::PipelineColorBlendStateCreateInfo cb{};
    cb.attachmentCount = 1;
    cb.pAttachments    = &blend;

    std::array<vk::PipelineShaderStageCreateInfo, 2> stages{};
    stages[0].stage  = vk::ShaderStageFlagBits::eVertex;
    stages[0].module = vertModule_;
    stages[0].pName  = "main";
    stages[1].stage  = vk::ShaderStageFlagBits::eFragment;
    stages[1].module = fragModule_;
    stages[1].pName  = "main";

    vk::GraphicsPipelineCreateInfo gp{};
    gp.stageCount          = static_cast<uint32_t>(stages.size());
    gp.pStages             = stages.data();
    gp.pVertexInputState   = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState      = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState   = &ms;
    gp.pDepthStencilState  = &ds;
    gp.pColorBlendState    = &cb;
    gp.pDynamicState       = &dynState;
    gp.layout              = pipelineLayout_;
    gp.renderPass          = renderPass_;
    gp.subpass             = 0;

    checkResult(device_.createGraphicsPipelines(vk::PipelineCache(VK_NULL_HANDLE), 1, &gp, nullptr, &pipeline_),
                "createGraphicsPipeline");
}

void VulkanContext::createCommandResources() {
    vk::CommandPoolCreateInfo cpci{};
    cpci.queueFamilyIndex = graphicsFamily_;
    commandPool_ = device_.createCommandPool(cpci);

    commandBuffers_.resize(kFramesInFlight);
    vk::CommandBufferAllocateInfo cai{};
    cai.commandPool        = commandPool_;
    cai.level              = vk::CommandBufferLevel::ePrimary;
    cai.commandBufferCount = kFramesInFlight;
    checkResult(device_.allocateCommandBuffers(&cai, commandBuffers_.data()), "allocateCommandBuffers");
}

void VulkanContext::createSyncObjects() {
    imageAvailableSemaphores_.resize(kFramesInFlight);
    renderFinishedSemaphores_.resize(kFramesInFlight);
    inFlightFences_.resize(kFramesInFlight);

    vk::SemaphoreCreateInfo sci{};
    vk::FenceCreateInfo fci{};
    fci.flags = vk::FenceCreateFlagBits::eSignaled; // so the first waitForFences doesn't block

    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        imageAvailableSemaphores_[i] = device_.createSemaphore(sci);
        renderFinishedSemaphores_[i] = device_.createSemaphore(sci);
        inFlightFences_[i]           = device_.createFence(fci);
    }
}

// ---------------------------------------------------------------------------
// Chunk GPU sync
// ---------------------------------------------------------------------------
void VulkanContext::freeChunkGpu(GpuChunk& g) {
    for (uint32_t s = 0; s < kChunkSlots; ++s) {
        if (!isNull(g.vtx[s])) device_.destroyBuffer(g.vtx[s]);
        if (!isNull(g.idx[s])) device_.destroyBuffer(g.idx[s]);
    }
    if (g.vtxMapped) device_.unmapMemory(g.vtxMem);
    if (!isNull(g.vtxMem)) device_.freeMemory(g.vtxMem);
    if (g.idxMapped) device_.unmapMemory(g.idxMem);
    if (!isNull(g.idxMem)) device_.freeMemory(g.idxMem);
    g = GpuChunk{};
}

void VulkanContext::allocHostMemory(size_t size, vk::DeviceMemory& mem,
                                    void*& mapped) const {
    // No buffer to ask for requirements: accept any host-coherent type.
    vk::MemoryAllocateInfo mai{};
    mai.allocationSize  = size;
    mai.memoryTypeIndex = findMemoryType(0xFFFFFFFFu,
                                         vk::MemoryPropertyFlagBits::eHostVisible
                                       | vk::MemoryPropertyFlagBits::eHostCoherent);
    mem    = device_.allocateMemory(mai);
    mapped = device_.mapMemory(mem, 0, size);
}

vk::Buffer VulkanContext::createBoundBuffer(vk::DeviceMemory mem, size_t offset,
                                            size_t size,
                                            vk::BufferUsageFlagBits usage) const {
    vk::BufferCreateInfo bci{};
    bci.size        = size;
    bci.usage       = usage;
    bci.sharingMode = vk::SharingMode::eExclusive;
    vk::Buffer buffer = device_.createBuffer(bci);
    device_.bindBufferMemory(buffer, mem, offset);
    return buffer;
}

void VulkanContext::syncChunks(const std::vector<ChunkGpuRef>& refs,
                               const std::vector<uint32_t>& releasedIds) {
    ++chunkFrame_;

    // Free pending chunks whose in-flight window has passed.
    for (size_t i = 0; i < pendingChunks_.size();) {
        if (pendingChunks_[i].dueFrame <= chunkFrame_) {
            freeChunkGpu(pendingChunks_[i].g);
            pendingChunks_.erase(pendingChunks_.begin() + static_cast<long>(i));
        } else {
            ++i;
        }
    }

    // Evicted chunks: hand their buffers to the pending list. Retire three
    // frames out, not two: drawFrame(F) waits on frame F-2's fence at RECORD
    // time, i.e. after this frame's syncChunks — so a buffer retired at N and
    // freed at sync(N+2) could still be read by frame N's in-flight draw.
    // sync(N+3) runs after drawFrame(N+2)'s fence wait: frame N is complete.
    for (const uint32_t id : releasedIds) {
        if (id < gpuChunks_.size() && !isNull(gpuChunks_[id].vtx[0])) {
            pendingChunks_.push_back({gpuChunks_[id], chunkFrame_ + 3});
            gpuChunks_[id] = GpuChunk{};
        }
    }

    drawList_.clear();
    drawList_.reserve(refs.size());
    for (const ChunkGpuRef& ref : refs) {
        if (ref.id >= gpuChunks_.size()) gpuChunks_.resize(ref.id + 1);
        GpuChunk& g = gpuChunks_[ref.id];

        if (g.revision != ref.revision) {
            const size_t vbytes = ref.vertices->size() * sizeof(MeshVertex);
            const size_t ibytes = ref.indices->size() * sizeof(uint32_t);
            const uint32_t slot = ref.revision % kChunkSlots;
            // Grow-only: reallocate the three-slot mapping only when a finer
            // LOD outgrows the current capacity (a chunk usually grows once,
            // coarse -> fine, as the camera approaches, then stays).
            if (isNull(g.vtx[0]) || vbytes > g.vtxSlotCap || ibytes > g.idxSlotCap) {
                if (!isNull(g.vtx[0])) {
                    // Old buffers may still be referenced by in-flight frames:
                    // retire them three frames out (see the eviction note above).
                    pendingChunks_.push_back({g, chunkFrame_ + 3});
                    g = GpuChunk{};
                }
                g.vtxSlotCap = vbytes;
                g.idxSlotCap = ibytes;
                allocHostMemory(g.vtxSlotCap * kChunkSlots, g.vtxMem, g.vtxMapped);
                allocHostMemory(g.idxSlotCap * kChunkSlots, g.idxMem, g.idxMapped);
                for (uint32_t s = 0; s < kChunkSlots; ++s) {
                    g.vtx[s] = createBoundBuffer(g.vtxMem, s * g.vtxSlotCap,
                                                 g.vtxSlotCap, vk::BufferUsageFlagBits::eVertexBuffer);
                    g.idx[s] = createBoundBuffer(g.idxMem, s * g.idxSlotCap,
                                                 g.idxSlotCap, vk::BufferUsageFlagBits::eIndexBuffer);
                }
            }
            // Write this revision's mesh into its slot. No VkBuffer or
            // VkDeviceMemory is created or freed here: a rebuild is one memcpy.
            std::memcpy(static_cast<char*>(g.vtxMapped) + slot * g.vtxSlotCap,
                        ref.vertices->data(), vbytes);
            std::memcpy(static_cast<char*>(g.idxMapped) + slot * g.idxSlotCap,
                        ref.indices->data(), ibytes);
            g.indexCount[slot] = static_cast<uint32_t>(ref.indices->size());
            g.revision         = ref.revision;
        }
        const uint32_t slot = ref.revision % kChunkSlots;
        drawList_.push_back(DrawItem{g.vtx[slot], g.idx[slot], g.indexCount[slot]});
    }
}

void VulkanContext::createFramebuffers() {
    framebuffers_.clear();
    framebuffers_.reserve(swapChainViews_.size());
    for (const auto view : swapChainViews_) {
        // MSAA renders into our own multisampled image; the swapchain view is
        // only the resolve target (and the color attachment when MSAA is off).
        const vk::ImageView colorView = usingMsaa() ? msaaColorView_ : view;
        std::array<vk::ImageView, 2> attachments{colorView, depthView_};
        vk::FramebufferCreateInfo fi{};
        fi.renderPass      = renderPass_;
        fi.attachmentCount = static_cast<uint32_t>(attachments.size());
        fi.pAttachments    = attachments.data();
        fi.width           = swapExtent_.width;
        fi.height          = swapExtent_.height;
        fi.layers          = 1;
        framebuffers_.push_back(device_.createFramebuffer(fi));
    }
}

void VulkanContext::recreateSwapChain(uint32_t width, uint32_t height) {
    device_.waitIdle();

    for (auto fb : framebuffers_) device_.destroyFramebuffer(fb);
    framebuffers_.clear();
    destroyDepthResources();
    destroyMsaaResources();

    // Create the new swapchain referencing the old one (driver-side migration),
    // then release the old one.
    const auto oldViews = std::move(swapChainViews_);
    const auto oldSwapChain = swapChain_;
    swapChainViews_.clear();

    createSwapChain(width, height, oldSwapChain);
    createDepthResources();
    createMsaaResources();
    createFramebuffers();

    for (auto v : oldViews) if (!isNull(v)) device_.destroyImageView(v);
    if (!isNull(oldSwapChain)) device_.destroySwapchainKHR(oldSwapChain);

    lastRequestedWidth_  = width;
    lastRequestedHeight_ = height;
}

// ---------------------------------------------------------------------------
// recording
// ---------------------------------------------------------------------------

void VulkanContext::recordCommandBuffer(uint32_t imageIndex, const glm::vec3& clearSrgb) {
    vk::CommandBuffer cb = commandBuffers_[currentFrame_];
    cb.reset();

    vk::CommandBufferBeginInfo beginInfo{};
    (void)cb.begin(beginInfo);

    vk::Viewport viewport{};
    viewport.x = 0.0f;
    // NOTE: on this machine (NVIDIA 620.85.02 + X11) the driver's NDC->window
    // y mapping is inverted relative to the Vulkan spec (NDC +y lands at the
    // window bottom). A viewport with negative height anchored at the bottom
    // cancels the quirk; verified against CPU-projected landmark vertices via
    // a temporary GPU readback. On a spec-conformant driver, flip this back.
    viewport.y = static_cast<float>(swapExtent_.height);
    viewport.width  = static_cast<float>(swapExtent_.width);
    viewport.height = -static_cast<float>(swapExtent_.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    cb.setViewport(0, viewport);

    vk::Rect2D scissor{};
    scissor.offset.x = 0;
    scissor.offset.y = 0;
    scissor.extent   = swapExtent_;
    cb.setScissor(0, scissor);

    vk::ClearColorValue clearColor(clearSrgb.r, clearSrgb.g, clearSrgb.b, 1.0f);
    vk::ClearDepthStencilValue clearDepth{};
    clearDepth.depth   = 1.0f;
    clearDepth.stencil = 0;

    vk::ClearValue clears[2]{};
    clears[0].setColor(clearColor);
    clears[1].setDepthStencil(clearDepth);

    vk::RenderPassBeginInfo rpbi{};
    rpbi.renderPass       = renderPass_;
    rpbi.framebuffer      = framebuffers_[imageIndex];
    rpbi.renderArea.extent = swapExtent_;
    rpbi.clearValueCount  = 2;
    rpbi.pClearValues     = clears;

    cb.beginRenderPass(rpbi, vk::SubpassContents::eInline);
    cb.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline_);
    cb.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipelineLayout_, 0, 1,
                          &descriptorSets_[currentFrame_], 0, nullptr);
    // One draw call per visible chunk (frustum-culled, per-chunk LOD).
    const vk::DeviceSize offsets[1] = {0};
    for (const DrawItem& d : drawList_) {
        cb.bindVertexBuffers(0, 1, &d.vtx, offsets);
        cb.bindIndexBuffer(d.idx, 0, vk::IndexType::eUint32);
        cb.drawIndexed(d.indexCount, 1, 0, 0, 0);
    }
    cb.endRenderPass();

    // MSAA resolve: the render pass wrote a multisampled color attachment;
    // resolve it down onto the (single-sampled) swapchain image before the
    // frame is presented. Layout dance: the attachment ends in TRANSFER_SRC,
    // the swapchain image goes UNDEFINED -> TRANSFER_DST -> PRESENT_SRC.
    if (usingMsaa()) {
        const vk::Image swapImage = swapChainImages_[imageIndex];

        vk::ImageMemoryBarrier srcBar{};
        srcBar.sType               = vk::StructureType::eImageMemoryBarrier;
        srcBar.srcAccessMask       = vk::AccessFlagBits::eColorAttachmentWrite;
        srcBar.dstAccessMask       = vk::AccessFlagBits::eTransferRead;
        srcBar.oldLayout           = vk::ImageLayout::eTransferSrcOptimal;
        srcBar.newLayout           = vk::ImageLayout::eTransferSrcOptimal;
        srcBar.srcQueueFamilyIndex = vk::QueueFamilyIgnored;
        srcBar.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
        srcBar.image               = msaaColorImage_;
        srcBar.subresourceRange    = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput,
                           vk::PipelineStageFlagBits::eTransfer,
                           vk::DependencyFlags(), 0, nullptr, 0, nullptr, 1, &srcBar);

        vk::ImageMemoryBarrier dstBar{};
        dstBar.sType               = vk::StructureType::eImageMemoryBarrier;
        dstBar.srcAccessMask       = vk::AccessFlagBits{};
        dstBar.dstAccessMask       = vk::AccessFlagBits::eTransferWrite;
        dstBar.oldLayout           = vk::ImageLayout::eUndefined;
        dstBar.newLayout           = vk::ImageLayout::eTransferDstOptimal;
        dstBar.srcQueueFamilyIndex = vk::QueueFamilyIgnored;
        dstBar.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
        dstBar.image               = swapImage;
        dstBar.subresourceRange    = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe,
                           vk::PipelineStageFlagBits::eTransfer,
                           vk::DependencyFlags(), 0, nullptr, 0, nullptr, 1, &dstBar);

        vk::ImageResolve resolve{};
        resolve.srcSubresource = {vk::ImageAspectFlagBits::eColor, 0, 0, 1};
        resolve.dstSubresource = resolve.srcSubresource;
        resolve.extent.width   = swapExtent_.width;
        resolve.extent.height  = swapExtent_.height;
        resolve.extent.depth   = 1;
        std::vector<vk::ImageResolve> resolves{resolve};
        cb.resolveImage(msaaColorImage_, vk::ImageLayout::eTransferSrcOptimal,
                        swapImage, vk::ImageLayout::eTransferDstOptimal, resolves);

        vk::ImageMemoryBarrier presentBar{};
        presentBar.sType               = vk::StructureType::eImageMemoryBarrier;
        presentBar.srcAccessMask       = vk::AccessFlagBits::eTransferWrite;
        presentBar.dstAccessMask       = vk::AccessFlagBits{};
        presentBar.oldLayout           = vk::ImageLayout::eTransferDstOptimal;
        presentBar.newLayout           = vk::ImageLayout::ePresentSrcKHR;
        presentBar.srcQueueFamilyIndex = vk::QueueFamilyIgnored;
        presentBar.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
        presentBar.image               = swapImage;
        presentBar.subresourceRange    = {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
        cb.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                           vk::PipelineStageFlagBits::eTopOfPipe,
                           vk::DependencyFlags(), 0, nullptr, 0, nullptr, 1, &presentBar);
    }

    (void)cb.end();
}

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

vk::Buffer VulkanContext::createMappedBuffer(size_t size, vk::BufferUsageFlagBits usage,
                                             const void* initialData,
                                             vk::DeviceMemory& outMemory, void*& outMapped) const {
    vk::BufferCreateInfo bci{};
    bci.size        = size;
    bci.usage       = usage;
    bci.sharingMode = vk::SharingMode::eExclusive;
    vk::Buffer buffer = device_.createBuffer(bci);

    const auto req = device_.getBufferMemoryRequirements(buffer);
    vk::MemoryAllocateInfo mai{};
    mai.allocationSize  = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
                                         vk::MemoryPropertyFlagBits::eHostVisible
                                       | vk::MemoryPropertyFlagBits::eHostCoherent);
    outMemory = device_.allocateMemory(mai);
    device_.bindBufferMemory(buffer, outMemory, 0);
    outMapped = device_.mapMemory(outMemory, 0, size);
    if (initialData != nullptr && size > 0) std::memcpy(outMapped, initialData, size);
    return buffer;
}

uint32_t VulkanContext::findMemoryType(uint32_t typeBits, vk::MemoryPropertyFlags props) const {
    const auto memProps = physicalDevice_.getMemoryProperties();
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) == 0) continue;
        if ((memProps.memoryTypes[i].propertyFlags & props) == props) return i;
    }
    vulkanFail("findMemoryType: no matching memory type");
}

} // namespace demo
