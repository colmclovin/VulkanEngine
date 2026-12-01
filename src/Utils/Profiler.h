#pragma once
#include <vulkan/vulkan.h>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class VulkanEngine;

// Per-frame CPU and GPU timings with history, shown in an ImGui window (F3).
//
// CPU: PROFILE_CPU("name") times the rest of the enclosing scope; the same name used several times in a frame adds up.
// GPU: GpuFrameBegin at the start of the frame's command buffer, then GpuMark(cmd, "name") after each piece of
//      work; a mark's time is the GPU time since the previous mark. Results are read back MAX_FRAMES_IN_FLIGHT
//      frames later (when that frame's fence has been waited on), so they never stall.
class Profiler {
public:
    static Profiler &Get();

    void InitGpu(VulkanEngine *engine);
    void ShutdownGpu();

    void BeginFrame();   // once per main-loop iteration, before any PROFILE_CPU of that frame
    void AddCpu(const char *name, double ms);

    // Call right after the frame's fence wait (BeginFrame's pre-render callback is fine)
    void GpuFrameBegin(VkCommandBuffer cmd, uint32_t frameIndex);
    void GpuMark(VkCommandBuffer cmd, const char *name);

    void DrawWindow();
    bool &Visible() { return m_Visible; }

private:
    static constexpr int HISTORY = 300;
    static constexpr uint32_t MAX_MARKS = 32;
    static constexpr uint32_t MAX_SLOTS = 3;   // >= MAX_FRAMES_IN_FLIGHT

    struct Series {
        float values[HISTORY] = {};
        float frameSum = 0.0f;   // accumulates during the current frame
        int lastFrame = -1;      // last frame index that got a value (to drop stale sections)
    };
    void Push(std::unordered_map<std::string, Series> &map, std::vector<std::string> &order, const std::string &name, float ms);
    void CloseFrame(std::unordered_map<std::string, Series> &map);
    void DrawSection(const char *title, std::unordered_map<std::string, Series> &map, const std::vector<std::string> &order,
                     float graphMax);

    bool m_Visible = false;
    int m_Head = 0;   // history index of the frame being collected
    int m_FrameCount = 0;
    std::chrono::steady_clock::time_point m_FrameStart{};
    float m_FrameMs[HISTORY] = {};

    std::unordered_map<std::string, Series> m_Cpu, m_Gpu;
    std::vector<std::string> m_CpuOrder, m_GpuOrder;   // first-seen order, for a stable display
    float m_GpuTotal[HISTORY] = {};

    // GPU timestamps
    VulkanEngine *m_Engine = nullptr;
    VkQueryPool m_QueryPool = VK_NULL_HANDLE;
    double m_NsPerTick = 1.0;
    uint64_t m_ValidMask = ~0ull;
    uint32_t m_Slot = 0;
    bool m_GpuActive = false;
    std::vector<const char *> m_SlotNames[MAX_SLOTS];   // names of marks 1..n written into each slot
};

struct CpuProfileScope {
    const char *name;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    explicit CpuProfileScope(const char *n) : name(n) {}
    ~CpuProfileScope() {
        Profiler::Get().AddCpu(name, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
};
#define PROFILE_CONCAT2(a, b) a##b
#define PROFILE_CONCAT(a, b) PROFILE_CONCAT2(a, b)
#define PROFILE_CPU(name) CpuProfileScope PROFILE_CONCAT(_profScope, __LINE__)(name)
