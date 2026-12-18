#include "acbre_config.h"

#include <cmath>

namespace acbre {

namespace {

bool validNormalized(float value) noexcept {
    return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
}

} // namespace

AcbreStatus validateConfig(const AcbreConfig& config) noexcept {
    if (!validNormalized(config.amount) ||
        !validNormalized(config.depth) ||
        !validNormalized(config.punch) ||
        !validNormalized(config.harmonics)) {
        return AcbreStatus::INVALID_ARGUMENT;
    }
    return AcbreStatus::OK;
}

} // namespace acbre
