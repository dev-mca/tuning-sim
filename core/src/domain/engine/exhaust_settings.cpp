#include "domain/engine/exhaust_settings.hpp"

namespace simcore {

namespace {

// Shares of the reference back pressure; same assumptions as lab/exhaust_system.py.
constexpr double kPipeShare = 0.25;
constexpr double kFrontSilencerShare = 0.125;

double catalystShare(CatalystType catalyst) noexcept {
    switch (catalyst) {
    case CatalystType::Stock:
        return 0.5;
    case CatalystType::Sport:
        return 0.25;
    case CatalystType::None:
        return 0.0;
    }
    return 0.5;
}

double rearMufflerShare(RearMufflerType muffler) noexcept {
    switch (muffler) {
    case RearMufflerType::Chamber:
        return 0.5;
    case RearMufflerType::Absorption:
        return 0.25;
    case RearMufflerType::Straight:
        return 0.0;
    }
    return 0.25;
}

} // namespace

double ExhaustSystem::restriction() const noexcept {
    return kPipeShare + catalystShare(catalyst) + (frontSilencer ? kFrontSilencerShare : 0.0) +
           rearMufflerShare(rearMuffler);
}

std::string_view catalystName(CatalystType catalyst) noexcept {
    switch (catalyst) {
    case CatalystType::Stock:
        return "stock";
    case CatalystType::Sport:
        return "sport";
    case CatalystType::None:
        return "none";
    }
    return "stock";
}

std::string_view rearMufflerName(RearMufflerType muffler) noexcept {
    switch (muffler) {
    case RearMufflerType::Chamber:
        return "chamber";
    case RearMufflerType::Absorption:
        return "absorption";
    case RearMufflerType::Straight:
        return "straight";
    }
    return "absorption";
}

std::optional<CatalystType> catalystFromName(std::string_view name) noexcept {
    for (const CatalystType type : {CatalystType::Stock, CatalystType::Sport, CatalystType::None}) {
        if (name == catalystName(type)) {
            return type;
        }
    }
    return std::nullopt;
}

std::optional<RearMufflerType> rearMufflerFromName(std::string_view name) noexcept {
    for (const RearMufflerType type :
         {RearMufflerType::Chamber, RearMufflerType::Absorption, RearMufflerType::Straight}) {
        if (name == rearMufflerName(type)) {
            return type;
        }
    }
    return std::nullopt;
}

std::string validateExhaustSettings(const ExhaustSettings& settings) {
    // Written so that NaN fails as well.
    if (!(settings.primaryLength_m >= kMinPrimaryLength_m &&
          settings.primaryLength_m <= kMaxPrimaryLength_m)) {
        return "primaryLength_m must be between 0.25 and 1.25";
    }
    return {};
}

} // namespace simcore
