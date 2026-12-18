#ifndef ACBRE_CONFIG_H
#define ACBRE_CONFIG_H

#include <cstdint>
#include "acbre_status.h"

namespace acbre {

// Public controls. All values are normalized in [0.0, 1.0].
// Defaults are configuration defaults, not an acoustic calibration.
struct AcbreConfig {
    float amount;
    float depth;
    float punch;
    float harmonics;
};

inline AcbreConfig defaultConfig() noexcept {
    AcbreConfig c;
    c.amount = 0.0f;
    c.depth = 0.5f;
    c.punch = 0.5f;
    c.harmonics = 0.5f;
    return c;
}

// Validates all four fields. Rejects NaN, infinity and out-of-range values.
AcbreStatus validateConfig(const AcbreConfig& config) noexcept;

} // namespace acbre

#endif // ACBRE_CONFIG_H
