#pragma once

#include <algorithm>

namespace vortex::detail {
inline bool clipAxis(double start, double speed, double low, double high,
                     double& entry, double& exit)
{
    if (speed == 0) return start >= low && start <= high;
    const double a = (low - start) / speed, b = (high - start) / speed;
    entry = std::max(entry, std::min(a, b));
    exit = std::min(exit, std::max(a, b));
    return entry <= exit;
}

} // namespace vortex::detail
