#include "Profiler.h"
#include "../Engine/VulkanEngine.h"
#include "imgui.h"
#include <algorithm>
#include <cstdio>

Profiler &Profiler::Get() {
    static Profiler instance;
    return instance;
}

// ---------------------------------------------------------------- GPU setup

void Profiler::InitGpu(VulkanEngine *engine) {
    m_Engine = engine;
    VkPhysicalDevice gpu = engine->GetPhysicalDevice();

    uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &familyCount, families.data());
    const uint32_t validBits = families[engine->GetGraphicsQueueFamily()].timestampValidBits;
    if (validBits == 0) return;   // no timestamps on this queue: CPU timings only
    m_ValidMask = validBits >= 64 ? ~0ull : ((1ull << validBits) - 1);

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(gpu, &props);
    m_NsPerTick = props.limits.timestampPeriod;

    VkQueryPoolCreateInfo qi{ VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = MAX_MARKS * MAX_SLOTS;
    vkCreateQueryPool(engine->GetDevice(), &qi, nullptr, &m_QueryPool);

    // Queries must be reset before their first use
    VkCommandBuffer cmd = engine->BeginSingleTimeCommands();
    vkCmdResetQueryPool(cmd, m_QueryPool, 0, qi.queryCount);
    engine->EndSingleTimeCommands(cmd);
}

void Profiler::ShutdownGpu() {
    if (m_QueryPool) vkDestroyQueryPool(m_Engine->GetDevice(), m_QueryPool, nullptr);
    m_QueryPool = VK_NULL_HANDLE;
    m_GpuActive = false;
}

// ---------------------------------------------------------------- collection

void Profiler::Push(std::unordered_map<std::string, Series> &map, std::vector<std::string> &order, const std::string &name, float ms) {
    auto it = map.find(name);
    if (it == map.end()) {
        it = map.emplace(name, Series{}).first;
        order.push_back(name);
    }
    it->second.frameSum += ms;
}

void Profiler::CloseFrame(std::unordered_map<std::string, Series> &map) {
    for (auto &[name, s] : map) {
        s.values[m_Head] = s.frameSum;
        s.frameSum = 0.0f;
    }
}

void Profiler::BeginFrame() {
    auto now = std::chrono::steady_clock::now();
    if (m_FrameCount > 0) {
        m_FrameMs[m_Head] = std::chrono::duration<float, std::milli>(now - m_FrameStart).count();

        // Slow-frame log: when the game bogs down the profiler window is unusable, so print the breakdown.
        // CPU numbers are this frame's; GPU numbers are the latest that came back (a frame or two older).
        constexpr float SLOW_FRAME_MS = 250.0f;
        if (m_FrameMs[m_Head] > SLOW_FRAME_MS) {
            std::printf("[Profiler] slow frame %d: %.1f ms\n  CPU:", m_FrameCount, m_FrameMs[m_Head]);
            for (const std::string &name : m_CpuOrder) {
                float ms = m_Cpu[name].frameSum;
                if (ms >= 1.0f) std::printf(" [%s %.1f]", name.c_str(), ms);
            }
            std::printf("\n  GPU:");
            for (const std::string &name : m_GpuOrder) {
                float ms = m_Gpu[name].frameSum;
                if (ms >= 1.0f) std::printf(" [%s %.1f]", name.c_str(), ms);
            }
            std::printf("\n");
            std::fflush(stdout);
        }

        CloseFrame(m_Cpu);
        float gpuTotal = 0.0f;
        for (auto &[name, s] : m_Gpu) gpuTotal += s.frameSum;
        m_GpuTotal[m_Head] = gpuTotal;
        CloseFrame(m_Gpu);
        m_Head = (m_Head + 1) % HISTORY;
    }
    m_FrameStart = now;
    m_FrameCount++;
}

void Profiler::AddCpu(const char *name, double ms) { Push(m_Cpu, m_CpuOrder, name, (float)ms); }

void Profiler::GpuFrameBegin(VkCommandBuffer cmd, uint32_t frameIndex) {
    m_GpuActive = false;
    if (!m_QueryPool) return;
    m_Slot = frameIndex % MAX_SLOTS;
    const uint32_t base = m_Slot * MAX_MARKS;
    std::vector<const char *> &names = m_SlotNames[m_Slot];

    // This slot's previous frame has finished (its fence was just waited on): collect its results
    if (!names.empty()) {
        uint64_t ticks[MAX_MARKS];
        const uint32_t count = uint32_t(names.size()) + 1;
        VkResult r = vkGetQueryPoolResults(m_Engine->GetDevice(), m_QueryPool, base, count, sizeof(ticks), ticks,
                                           sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
        if (r == VK_SUCCESS) {
            for (uint32_t i = 1; i < count; i++) {
                const uint64_t delta = (ticks[i] - ticks[i - 1]) & m_ValidMask;
                Push(m_Gpu, m_GpuOrder, names[i - 1], float(double(delta) * m_NsPerTick * 1e-6));
            }
        }
        names.clear();
    }

    vkCmdResetQueryPool(cmd, m_QueryPool, base, MAX_MARKS);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_QueryPool, base);
    m_GpuActive = true;
}

void Profiler::GpuMark(VkCommandBuffer cmd, const char *name) {
    if (!m_GpuActive) return;
    std::vector<const char *> &names = m_SlotNames[m_Slot];
    if (names.size() + 1 >= MAX_MARKS) return;
    names.push_back(name);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_QueryPool, m_Slot * MAX_MARKS + uint32_t(names.size()));
}

// ---------------------------------------------------------------- UI

namespace {
// Average over the last n frames and max over the whole history of a ring buffer whose newest value is at newest
void Stats(const float *values, int count, int newest, int n, float &avg, float &max) {
    double sum = 0.0;
    max = 0.0f;
    for (int i = 0; i < count; i++) {
        const float v = values[(newest - i + count) % count];
        if (i < n) sum += v;
        max = std::max(max, v);
    }
    avg = float(sum / n);
}
} // namespace

void Profiler::DrawSection(const char *title, std::unordered_map<std::string, Series> &map, const std::vector<std::string> &order,
                           float graphMax) {
    const int newest = (m_Head - 1 + HISTORY) % HISTORY;
    ImGui::SeparatorText(title);
    if (!ImGui::BeginTable(title, 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
    ImGui::TableSetupColumn("Section", ImGuiTableColumnFlags_WidthFixed, 170.0f);
    ImGui::TableSetupColumn("avg ms", ImGuiTableColumnFlags_WidthFixed, 55.0f);
    ImGui::TableSetupColumn("max ms", ImGuiTableColumnFlags_WidthFixed, 55.0f);
    ImGui::TableSetupColumn("history");
    ImGui::TableHeadersRow();
    for (const std::string &name : order) {
        const Series &s = map[name];
        float avg, max;
        Stats(s.values, HISTORY, newest, 60, avg, max);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(name.c_str());
        ImGui::TableNextColumn();
        // Highlight the expensive ones
        ImVec4 col = avg > 4.0f ? ImVec4(1.0f, 0.4f, 0.35f, 1.0f) : avg > 1.5f ? ImVec4(1.0f, 0.85f, 0.3f, 1.0f) : ImVec4(0.85f, 0.85f, 0.85f, 1.0f);
        ImGui::TextColored(col, "%.2f", avg);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", max);
        ImGui::TableNextColumn();
        ImGui::PushID(name.c_str());
        ImGui::PlotLines("##h", s.values, HISTORY, m_Head, nullptr, 0.0f, graphMax, ImVec2(-1.0f, 18.0f));
        ImGui::PopID();
    }
    ImGui::EndTable();
}

void Profiler::DrawWindow() {
    if (!m_Visible) return;
    const int newest = (m_Head - 1 + HISTORY) % HISTORY;

    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(560, 640), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Profiler (F3)", &m_Visible)) {
        ImGui::End();
        return;
    }

    float frameAvg, frameMax, gpuAvg, gpuMax;
    Stats(m_FrameMs, HISTORY, newest, 60, frameAvg, frameMax);
    Stats(m_GpuTotal, HISTORY, newest, 60, gpuAvg, gpuMax);
    ImGui::Text("Frame %.2f ms (%.0f fps)   worst %.1f ms", frameAvg, frameAvg > 0 ? 1000.0f / frameAvg : 0.0f, frameMax);
    if (m_QueryPool) ImGui::Text("GPU busy %.2f ms   worst %.1f ms", gpuAvg, gpuMax);
    else ImGui::TextDisabled("GPU timestamps not supported on this queue");

    // Fixed scales so spikes are easy to compare: 33 ms (30 fps) tall
    const float scale = std::max(33.3f, frameMax);
    char overlay[64];
    std::snprintf(overlay, sizeof(overlay), "frame ms (top = %.0f)", scale);
    ImGui::PlotLines("##frame", m_FrameMs, HISTORY, m_Head, overlay, 0.0f, scale, ImVec2(-1.0f, 70.0f));
    std::snprintf(overlay, sizeof(overlay), "GPU ms (top = %.0f)", scale);
    ImGui::PlotLines("##gpu", m_GpuTotal, HISTORY, m_Head, overlay, 0.0f, scale, ImVec2(-1.0f, 70.0f));

    DrawSection("CPU", m_Cpu, m_CpuOrder, 16.0f);
    if (m_QueryPool) DrawSection("GPU", m_Gpu, m_GpuOrder, 16.0f);
    ImGui::TextDisabled("avg = last 60 frames, max = last %d. Graph rows top out at 16 ms.", HISTORY);
    ImGui::End();
}
