#pragma once
//
// VulkanContext — all Vulkan state and the frame loop for the demo.
//
// Single graphics queue, one render pass (color + depth, optional 4x MSAA),
// one descriptor set per frame in flight (a 160-byte SceneUBO), one pipeline.
// The terrain is one big indexed draw call; chunking/streaming comes later
// (see README "Roadmap").
//
// Written against Vulkan-Hpp (vulkan.hpp). Requires exceptions-enabled mode
// (the default) for the convenience overloads.
//

#include <vulkan/vulkan.hpp>

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace demo {

class PlatformWindow;
class TerrainMesh;
struct TerrainConfig;
struct SceneUBO;

class VulkanContext {
public:
    VulkanContext() = default;
    ~VulkanContext();

    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    // Create instance/device/swapchain/pipeline and upload the mesh.
    void init(PlatformWindow& window, const TerrainConfig& cfg, const TerrainMesh& mesh);

    // Acquire -> record -> submit -> present. Handles window resizes.
    void drawFrame(const SceneUBO& scene);

private:
    static constexpr uint32_t kFramesInFlight = 2;

    // --- setup phases ---
    void createInstanceAndSurface(PlatformWindow& window);
    void pickPhysicalDevice();
    void createLogicalDevice();
    void querySurfaceDetails();
    void createSwapChain(uint32_t width, uint32_t height, vk::SwapchainKHR oldSwapChain);
    void createDepthResources();
    void destroyDepthResources();
    void createMsaaResources();
    void destroyMsaaResources();
    // True when the frame renders into an intermediate multisampled color
    // image that gets resolved onto the swapchain image afterwards.
    bool usingMsaa() const { return msaaSamples_ != vk::SampleCountFlagBits::e1; }
    void createRenderPass();
    void createDescriptorResources();
    void createPipeline();
    void createCommandResources();
    void createSyncObjects();
    void createMeshBuffers(const TerrainMesh& mesh);
    void createFramebuffers();
    void recreateSwapChain(uint32_t width, uint32_t height);
    void recordCommandBuffer(uint32_t imageIndex, const glm::vec3& clearSrgb);

    // --- helpers ---
    vk::Buffer createMappedBuffer(size_t size, vk::BufferUsageFlagBits usage,
                                  const void* initialData,
                                  vk::DeviceMemory& outMemory, void*& outMapped) const;
    uint32_t findMemoryType(uint32_t typeBits, vk::MemoryPropertyFlags props) const;

    PlatformWindow*       window_ = nullptr;
    const TerrainConfig*  cfg_    = nullptr;

    // --- core objects ---
    vk::Instance       instance_{VK_NULL_HANDLE};
    vk::SurfaceKHR     surface_{VK_NULL_HANDLE};
    vk::PhysicalDevice physicalDevice_{VK_NULL_HANDLE};
    vk::Device         device_{VK_NULL_HANDLE};
    vk::Queue          graphicsQueue_{VK_NULL_HANDLE};
    uint32_t           graphicsFamily_ = 0;
    uint32_t           presentFamily_  = 0;

    // --- swapchain ---
    vk::SurfaceFormatKHR surfaceFormat_{};
    vk::PresentModeKHR   presentMode_{};
    vk::Extent2D         swapExtent_{};
    uint32_t             lastRequestedWidth_  = 0;
    uint32_t             lastRequestedHeight_ = 0;
    bool                 needsRecreate_ = false;
    vk::SwapchainKHR     swapChain_{VK_NULL_HANDLE};
    std::vector<vk::Image> swapChainImages_;
    std::vector<vk::ImageView> swapChainViews_;
    std::vector<vk::Framebuffer> framebuffers_;

    // --- depth ---
    vk::Image        depthImage_{VK_NULL_HANDLE};
    vk::DeviceMemory depthMemory_{VK_NULL_HANDLE};
    vk::ImageView    depthView_{VK_NULL_HANDLE};

    // --- pipeline ---
    vk::RenderPass     renderPass_{VK_NULL_HANDLE};
    vk::PipelineLayout pipelineLayout_{VK_NULL_HANDLE};
    vk::Pipeline       pipeline_{VK_NULL_HANDLE};
    vk::ShaderModule   vertModule_{VK_NULL_HANDLE};
    vk::ShaderModule   fragModule_{VK_NULL_HANDLE};
    vk::SampleCountFlagBits msaaSamples_ = vk::SampleCountFlagBits::e1;
    vk::Image        msaaColorImage_{VK_NULL_HANDLE};
    vk::DeviceMemory msaaColorMemory_{VK_NULL_HANDLE};
    vk::ImageView    msaaColorView_{VK_NULL_HANDLE};

    // --- descriptors ---
    vk::DescriptorSetLayout descriptorSetLayout_{VK_NULL_HANDLE};
    vk::DescriptorPool      descriptorPool_{VK_NULL_HANDLE};
    std::vector<vk::DescriptorSet> descriptorSets_;
    std::vector<vk::Buffer>        uboBuffers_;
    std::vector<vk::DeviceMemory>  uboMemories_;
    std::vector<void*>             uboMapped_;

    // --- commands / sync ---
    vk::CommandPool commandPool_{VK_NULL_HANDLE};
    std::vector<vk::CommandBuffer> commandBuffers_;
    std::vector<vk::Semaphore>     imageAvailableSemaphores_;
    std::vector<vk::Semaphore>     renderFinishedSemaphores_;
    std::vector<vk::Fence>         inFlightFences_;
    uint32_t                       currentFrame_ = 0;
    vk::PipelineStageFlags         waitStage_ = vk::PipelineStageFlagBits::eColorAttachmentOutput;

    // --- terrain geometry ---
    vk::Buffer       vertexBuffer_{VK_NULL_HANDLE};
    vk::DeviceMemory vertexMemory_{VK_NULL_HANDLE};
    void*            vertexMapped_ = nullptr;
    vk::Buffer       indexBuffer_{VK_NULL_HANDLE};
    vk::DeviceMemory indexMemory_{VK_NULL_HANDLE};
    void*            indexMapped_ = nullptr;
    uint32_t         vertexCount_ = 0;
    uint32_t         indexCount_  = 0;
};

} // namespace demo
