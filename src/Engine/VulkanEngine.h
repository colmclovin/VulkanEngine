#pragma once
#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#include <vector>
#include <optional>
#include <string>
#include <glm/glm.hpp>
#include <functional>

class VulkanEngine {
public:
    VulkanEngine(); //constructor
    ~VulkanEngine(); //destructor

    void Init(const char *appName = "Vulkan App", uint32_t width = 1280, uint32_t height = 720);
    void Shutdown();

    // BeginFrame starts the SCENE pass: an off-screen color + depth target at the render-scale resolution.
    // BeginUIPass stretches the scene onto the window and starts the full-resolution UI pass (no depth).
    // EndFrame calls BeginUIPass itself if nothing did, so a frame without UI still reaches the screen.
    bool BeginFrame(const std::function<void(VkCommandBuffer)>& preRenderPass = nullptr);
    void BeginUIPass();
    void EndFrame();

    // Fraction of the window resolution the 3D scene renders at (0.5 - 1.0). Applied at the next BeginFrame.
    void SetRenderScale(float scale);
    float GetRenderScale() const { return m_RenderScale; }
    // Size of the scene target: use this (not GetSwapChainExtent) for viewports/scissors in the scene pass
    VkExtent2D GetRenderExtent() const { return m_RenderExtent; }
    bool ShouldClose() const;
    void PollEvents() const;

    void ToggleFullscreen();
    bool IsFullscreen() const { return m_IsFullScreen; }
    // Getters for device and resources
    VkInstance GetInstance() const { return m_Instance; }
    VkPhysicalDevice GetPhysicalDevice() const { return m_PhysicalDevice; }
    VkDevice GetDevice() const { return m_Device; }
    VkQueue GetGraphicsQueue() const { return m_GraphicsQueue; }
    VkQueue GetPresentQueue() const { return m_PresentQueue; }
    VkCommandPool GetCommandPool() const { return m_CommandPool; }
    VkRenderPass GetRenderPass() const { return m_RenderPass; }
    VkExtent2D GetSwapChainExtent() const { return m_SwapChainExtent; }
    VkFormat GetSwapChainFormat() const { return m_SwapChainImageFormat; }
    GLFWwindow *GetWindow() const { return m_Window; }
    uint32_t GetGraphicsQueueFamily() { return FindQueueFamilies(m_PhysicalDevice).graphicsFamily.value(); }  // NEW
    VkCommandBuffer GetCurrentCommandBuffer() const;
    uint32_t GetCurrentFrameIndex() const { return m_CurrentFrame; }
    uint32_t GetCurrentImageIndex() const { return m_CurrentImageIndex; }
    uint32_t GetSwapChainImageCount() const;
    VkFormat GetDepthFormat() const { return m_DepthFormat; }
    VkImageView GetDepthImageView() const { return m_DepthImageView; }
    float GetScrollDelta() const { return m_ScrollDelta; }
    void ChainScrollCallback();
    void SetClearColor(glm::vec4 color) { m_ClearColor = color; }
    void ResetScrollDelta() { m_ScrollDelta = 0.0f; }
    void WaitIdle() const { vkDeviceWaitIdle(m_Device); }
    // Utility functions for creating resources
    void CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                      VkMemoryPropertyFlags properties,
                      VkBuffer &buffer, VkDeviceMemory &bufferMemory);

    void CopyBuffer(VkBuffer srcBuffer, VkBuffer dstBuffer, VkDeviceSize size);

    uint32_t FindMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties);

    VkCommandBuffer BeginSingleTimeCommands();
    void EndSingleTimeCommands(VkCommandBuffer commandBuffer);
    static void FramebufferResizeCallback(GLFWwindow* window, int width, int height);
    VkShaderModule CreateShaderModule(const std::vector<char> &code);
    std::vector<char> ReadFile(const std::string &filename);
    void CopyBufferRegion(VkBuffer srcBuffer, VkBuffer dstBuffer, VkDeviceSize size, VkDeviceSize srcOffset, VkDeviceSize dstOffset);

    struct PendingDestruction {
        VkBuffer buffer;
        VkDeviceMemory memory;
        int framesRemaining;   // counts down; destroy once it hits 0
    };

    std::vector<PendingDestruction> m_PendingDestructions;

    void QueueBufferDestruction(VkBuffer buffer, VkDeviceMemory memory) {
        m_PendingDestructions.push_back({ buffer, memory, MAX_FRAMES_IN_FLIGHT });
    }

    void ProcessPendingDestructions() {   // call once per frame, e.g. at the start of BeginFrame
        for (auto it = m_PendingDestructions.begin(); it != m_PendingDestructions.end(); ) {
            it->framesRemaining--;
            if (it->framesRemaining <= 0) {
                vkDestroyBuffer(m_Device, it->buffer, nullptr);
                vkFreeMemory(m_Device, it->memory, nullptr);
                it = m_PendingDestructions.erase(it);
            }
            else {
                ++it;
            }
        }
    }


private:
    glm::vec4 m_ClearColor = glm::vec4(0.45f, 0.65f, 0.85f, 1.0f);
    //GLFW variables
    GLFWwindow *m_Window = nullptr;
    uint32_t m_WindowWidth = 1280;
    uint32_t m_WindowHeight = 720;
    int m_WindowedX = 100, m_WindowedY = 100; // remember windowed position/size to restore
    int m_WindowedWidth = 1280, m_WindowedHeight = 720;
    bool m_FramebufferResized = false;
    bool m_IsFullScreen = false;
    float m_ScrollDelta = 0.0f;
    GLFWscrollfun m_PreviousScrollCallback = nullptr;
    static GLFWscrollfun s_ImGuiScrollCallback;
    //Vulkan variables
    VkInstance m_Instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_DebugMessenger = VK_NULL_HANDLE;
    VkPhysicalDevice m_PhysicalDevice = VK_NULL_HANDLE;
    VkDevice m_Device = VK_NULL_HANDLE;
    VkQueue m_GraphicsQueue = VK_NULL_HANDLE;
    VkQueue m_PresentQueue = VK_NULL_HANDLE;
    VkSurfaceKHR m_Surface = VK_NULL_HANDLE;
    
    // Swapchain
    VkSwapchainKHR m_SwapChain = VK_NULL_HANDLE;
    std::vector<VkImage> m_SwapChainImages;
    std::vector<VkImageView> m_SwapChainImageViews;
    std::vector<VkFramebuffer> m_SwapChainFramebuffers;
    VkFormat m_SwapChainImageFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D m_SwapChainExtent{};

    // Command buffers
    VkCommandPool m_CommandPool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> m_CommandBuffers;

    // Render pass
    VkRenderPass m_RenderPass = VK_NULL_HANDLE;

    // Synchronization
    std::vector<VkSemaphore> m_ImageAvailableSemaphores;
    std::vector<VkSemaphore> m_RenderFinishedSemaphores;
    std::vector<VkFence> m_InFlightFences;
    uint32_t m_CurrentFrame = 0;
    uint32_t m_CurrentImageIndex = 0;

    VkImage m_DepthImage = VK_NULL_HANDLE;
    VkDeviceMemory m_DepthImageMemory = VK_NULL_HANDLE;
    VkImageView m_DepthImageView = VK_NULL_HANDLE;
    VkFormat m_DepthFormat = VK_FORMAT_D32_SFLOAT;

    // Off-screen scene color target (render scale); depth above is the same size
    VkImage m_SceneColorImage = VK_NULL_HANDLE;
    VkDeviceMemory m_SceneColorMemory = VK_NULL_HANDLE;
    VkImageView m_SceneColorView = VK_NULL_HANDLE;
    VkExtent2D m_RenderExtent{};
    float m_RenderScale = 1.0f;
    float m_PendingRenderScale = 1.0f;
    bool m_InUIPass = false;
    VkFilter m_UpscaleFilter = VK_FILTER_LINEAR;




    static constexpr int MAX_FRAMES_IN_FLIGHT = 2;

    // Validation layers
    const std::vector<const char *> m_ValidationLayers = {
        "VK_LAYER_KHRONOS_validation"
    };

    const std::vector<const char *> m_DeviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME
    };

#ifdef NDEBUG
    const bool m_EnableValidationLayers = false;
#else
    const bool m_EnableValidationLayers = true;
#endif

    // Init functions
    void CreateWindow(const char *title);
    void CreateInstance(const char *appName);
    void SetupDebugMessenger();
    void CreateSurface();
    void PickPhysicalDevice();
    void CreateLogicalDevice();
    void CreateSwapChain();
    void RecreateSwapChain();
    void CleanupSwapChain();
    void CreateImageViews();
    void CreateCommandPool();
    void CreateCommandBuffers();
    void CreateSyncObjects();
    void CreateDepthResources();
    void CreateSceneTargets();     // computes m_RenderExtent, then creates the depth + scene color images
    void DestroySceneTargets();



    //void transitionImageLayout(VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout);
    // Helper structures
    struct QueueFamilyIndices {
        std::optional<uint32_t> graphicsFamily;
        std::optional<uint32_t> presentFamily;

        bool isComplete() const {
            return graphicsFamily.has_value() && presentFamily.has_value();
        }
    };

    struct SwapChainSupportDetails {
        VkSurfaceCapabilitiesKHR capabilities;
        std::vector<VkSurfaceFormatKHR> formats;
        std::vector<VkPresentModeKHR> presentModes;
    };

    // Helper functions
    bool CheckValidationLayerSupport();
    std::vector<const char *> GetRequiredExtensions();
    bool IsDeviceSuitable(VkPhysicalDevice device);
    QueueFamilyIndices FindQueueFamilies(VkPhysicalDevice device);
    bool CheckDeviceExtensionSupport(VkPhysicalDevice device);
    SwapChainSupportDetails QuerySwapChainSupport(VkPhysicalDevice device);
    VkSurfaceFormatKHR ChooseSwapSurfaceFormat(const std::vector<VkSurfaceFormatKHR> &availableFormats);
    VkPresentModeKHR ChooseSwapPresentMode(const std::vector<VkPresentModeKHR> &availablePresentModes);
    VkExtent2D ChooseSwapExtent(const VkSurfaceCapabilitiesKHR &capabilities);

    // Debug callback
    static VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(
            VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
            VkDebugUtilsMessageTypeFlagsEXT messageType,
            const VkDebugUtilsMessengerCallbackDataEXT *pCallbackData,
            void *pUserData);

    // Static helper for creating debug messenger
    static VkResult CreateDebugUtilsMessengerEXT(VkInstance instance,
                                                 const VkDebugUtilsMessengerCreateInfoEXT *pCreateInfo,
                                                 const VkAllocationCallbacks *pAllocator,
                                                 VkDebugUtilsMessengerEXT *pDebugMessenger);

    static void DestroyDebugUtilsMessengerEXT(VkInstance instance,
                                              VkDebugUtilsMessengerEXT debugMessenger,
                                              const VkAllocationCallbacks *pAllocator);

 
};