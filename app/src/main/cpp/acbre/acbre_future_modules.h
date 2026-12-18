#ifndef ACBRE_FUTURE_MODULES_H
#define ACBRE_FUTURE_MODULES_H

#include <cstdint>

namespace acbre {

// Module identifiers for the future architecture. None of these modules is
// implemented in the skeleton phase.
enum class AcbreModule : uint32_t {
    BassEventIntelligence = 0,
    DynamicBassEngine = 1,
    HarmonicReconstructionEngine = 2,
    SubharmonicReconstructionEngine = 3,
    FundamentalRestorationEngine = 4,
    UnifiedSynthesisVoiceManager = 5,
    StereoIntegrityEngine = 6,
    OutputIntegrityManager = 7
};

// The future USVM must not model both contribution classes with one voice type.
// 1. ReinforceWaveform: DBE boosts an existing filtered waveform (v_dyn).
// 2. SinusoidalVoice: HRE/SRE/FRE synthesize sinusoidal partials or
//    subharmonic voices with their own frequency, phase and amplitude state.
// The budget and conflict rules may differ per class.
enum class AcbreContributionKind : uint32_t {
    ReinforceWaveform = 0,
    SinusoidalVoice = 1
};

} // namespace acbre

#endif // ACBRE_FUTURE_MODULES_H
