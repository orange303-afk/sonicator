#include "AnalysisWorkers.h"
#include <juce_core/juce_core.h>
#include <thread>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <bit>
#elif JUCE_LINUX
 #include <sched.h>
#endif

namespace sonicator {
namespace {
int detectWorkers() noexcept
{
   #if JUCE_WINDOWS
    const auto total = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (GetActiveProcessorGroupCount() == 1)
    {
        DWORD_PTR allowed = 0, system = 0;
        if (GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system) && allowed)
            return std::popcount(allowed);
    }
    if (total) return (int) total;
   #elif JUCE_LINUX
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof(allowed), &allowed) == 0 && CPU_COUNT(&allowed) > 0)
        return CPU_COUNT(&allowed);
   #endif
    return (int) std::max(1u, std::thread::hardware_concurrency());
}
}

int availableAnalysisWorkers() noexcept
{
    static const int workers = detectWorkers();
    return workers;
}

void prepareAnalysisWorker(int ordinal) noexcept
{
   #if JUCE_WINDOWS
    if (GetActiveProcessorGroupCount() <= 1
        || juce::SystemStats::getOperatingSystemType() >= juce::SystemStats::Windows11) return;
    // Leave scheduling within each group to Windows. Use the actual active masks,
    // including partially populated groups, rather than assuming 64 CPUs per group.
    static const auto groups = []
    {
        std::vector<GROUP_AFFINITY> masks;
        DWORD bytes = 0;
        GetLogicalProcessorInformationEx(RelationGroup, nullptr, &bytes);
        if (!bytes) return masks;
        juce::HeapBlock<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX> info;
        info.malloc(1 + bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX));
        if (info.get() && GetLogicalProcessorInformationEx(RelationGroup, info.get(), &bytes))
            for (WORD i = 0; i < info->Group.ActiveGroupCount; ++i)
                masks.push_back({ info->Group.GroupInfo[i].ActiveProcessorMask, i, {} });
        return masks;
    }();
    for (const auto& group : groups)
    {
        ordinal -= std::popcount(group.Mask);
        if (ordinal >= 0) continue;
        SetThreadGroupAffinity(GetCurrentThread(), &group, nullptr);
        break;
    }
   #else
    (void) ordinal;
   #endif
}
}
