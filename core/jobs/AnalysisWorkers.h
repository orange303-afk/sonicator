#pragma once
#include <algorithm>

namespace sonicator {
// Runtime CPU budget for analysis only. Custom remains a separate 1..8 preference.
int availableAnalysisWorkers() noexcept;
constexpr int analysisWorkerLimit(int requested, int available) noexcept
{
    return std::clamp(requested, 1, std::max(1, available));
}
inline int analysisWorkerLimit(int requested) noexcept
{
    return analysisWorkerLimit(requested, availableAnalysisWorkers());
}
// On older multi-group Windows systems a thread initially sees only one group.
void prepareAnalysisWorker(int ordinal) noexcept;
}
