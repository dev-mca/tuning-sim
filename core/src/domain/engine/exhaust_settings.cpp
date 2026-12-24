#include "domain/engine/exhaust_settings.hpp"

namespace simcore {

std::string validateExhaustSettings(const ExhaustSettings& settings) {
    // Written so that NaN fails as well.
    if (!(settings.primaryLength_m >= kMinPrimaryLength_m &&
          settings.primaryLength_m <= kMaxPrimaryLength_m)) {
        return "primaryLength_m must be between 0.25 and 1.25";
    }
    return {};
}

} // namespace simcore
