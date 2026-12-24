#pragma once

// Exhaust pulse shapes computed by the 0D cylinder model (docs/research.md §7.5): valve mass
// flow from EVO to EVC over speed and load. In a pipe without reflections the pressure at the
// valve is proportional to this flow (p = c * mdot / A), so it can feed the waveguides directly.

#include <cstddef>
#include <vector>

namespace simcore::acoustic {

struct PulseShapeTable {
    double duration_deg = 0.0; // EVO to EVC
    std::vector<double> speedBins_rpm;
    std::vector<double> loadBins; // manifold pressure / ambient pressure
    std::size_t points = 0;       // per shape, equally spaced, both ends included
    std::vector<float> values;    // [load][speed][point], peak 1

    [[nodiscard]] bool empty() const noexcept { return values.empty(); }
};

} // namespace simcore::acoustic
