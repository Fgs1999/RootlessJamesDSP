#include "acbre_engine.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <vector>

namespace acbre {


constexpr uint32_t kMinSampleRate = 8000u;
constexpr uint32_t kMaxSampleRate = 384000u;
constexpr uint32_t kMaxPreparedFrames = 1048576u;

bool rangesOverlap(const float* a, size_t aCount,
                   const float* b, size_t bCount) noexcept {
    const uintptr_t aBegin = reinterpret_cast<uintptr_t>(a);
    const uintptr_t aEnd = aBegin + aCount * sizeof(float);
    const uintptr_t bBegin = reinterpret_cast<uintptr_t>(b);
    const uintptr_t bEnd = bBegin + bCount * sizeof(float);
    return aBegin < bEnd && bBegin < aEnd;
}

bool validInputOutputPair(const float* in, float* out, size_t frames) noexcept {
    if (in == out) return true;
    return !rangesOverlap(in, frames, out, frames);
}

// ---- DSP helpers ----

void fftInPlace(std::complex<double>* a, size_t n) {
    if (n <= 1) return;
    // bit reversal
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        double ang = -2.0 * M_PI / (double)len;
        std::complex<double> wlen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (size_t j = 0; j < len / 2; ++j) {
                std::complex<double> u = a[i + j];
                std::complex<double> v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

// real FFT: returns rfft complex size n/2+1
std::vector<std::complex<double>> rfft(const float* x, size_t n) {
    size_t N = 1;
    while (N < n) N <<= 1;
    if (N < n) N <<= 1;
    // pad to power of two (>= n)
    std::vector<std::complex<double>> buf(N, std::complex<double>(0.0, 0.0));
    for (size_t i = 0; i < n && i < N; ++i) buf[i] = std::complex<double>(x[i], 0.0);
    fftInPlace(buf.data(), N);
    std::vector<std::complex<double>> out(N / 2 + 1);
    for (size_t i = 0; i <= N / 2; ++i) out[i] = buf[i];
    return out;
}

// lowpass 2nd order biquad (Butterworth-ish)
struct Biquad { float b0,b1,b2,a1,a2; float z1,z2; };
void initLowpass(Biquad& q, float fc, float fs) {
    float w0 = 2.0f * (float)M_PI * fc / fs;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float alpha = sinw / (float)M_SQRT2; // Q=1/sqrt2
    float a0 = 1.0f + alpha;
    q.b0 = (1.0f - cosw) / 2.0f / a0;
    q.b1 = (1.0f - cosw) / a0;
    q.b2 = (1.0f - cosw) / 2.0f / a0;
    q.a1 = -2.0f * cosw / a0;
    q.a2 = (1.0f - alpha) / a0;
    q.z1 = q.z2 = 0.0f;
}
float processBiquad(Biquad& q, float x) {
    float y = q.b0 * x + q.z1;
    q.z1 = q.b1 * x - q.a1 * y + q.z2;
    q.z2 = q.b2 * x - q.a2 * y;
    return y;
}
void resetBiquad(Biquad& q) { q.z1 = q.z2 = 0.0f; }

void initHighpass(Biquad& q, float fc, float fs) {
    float w0 = 2.0f * (float)M_PI * fc / fs;
    float cosw = std::cos(w0);
    float sinw = std::sin(w0);
    float alpha = sinw / (float)M_SQRT2;
    float a0 = 1.0f + alpha;
    q.b0 = (1.0f + cosw) / 2.0f / a0;
    q.b1 = -(1.0f + cosw) / a0;
    q.b2 = (1.0f + cosw) / 2.0f / a0;
    q.a1 = -2.0f * cosw / a0;
    q.a2 = (1.0f - alpha) / a0;
    q.z1 = q.z2 = 0.0f;
}


// ---- Impl ----

struct AcbreEngine::Impl {
    float fs = 48000.0f;
    size_t maxFrames = 0;
    size_t fftN = 0;
    // BEI history
    std::vector<float> history;
    size_t pos = 0, filled = 0;
    float f0_prev = 0.0f; bool has_f0_prev = false;
    float periodicity_prev = 0.0f;
    int classification = 0; // 0 unknown,1 kick,2 sustained
    bool transient = false;
    float energy_prev = 0.0f;
    uint32_t event_id_counter = 0;
    uint32_t current_event_id = 0;
    bool has_event_id = false;
    // DBE
    float g = 1.0f;
    float E_ref = 0.0f; bool E_ref_set = false;
    float E_target = 0.0f;
    float g_max_db = 6.0f;
    // HRE
    int K_max = 4; // default harmonics 0.5 -> 1+3.5=4.5 ->4? python max(1,int(1+h*7)) = 1+3=4
    float f_limit = 2000.0f;
    float p_decay = 0.75f; // 1-0.5*0.5
    float A_min = 1e-3f;
    // SRE
    bool sre_enable_second = false;
    float sre_phase = 0.0f; bool sre_phase_set = false;
    uint32_t sre_last_event = 0; bool sre_has_last = false;
    int sre_active_frames = 0;
    // FRE
    float theta_weak = 0.3f, theta_suff = 0.8f;
    // USVM phase (unused, kept for compatibility)
    // scratch mono is now the preallocated `mono` buffer below
    // lowpass biquad for DBE (reset per block? python sosfilt per block with state? scipy sosfilt is not stateful across calls in this usage; each call filters whole block from zero state. We'll reset per block)

    // Preallocated DSP buffers (sized in prepare()). No allocation in process().
    std::vector<float> mono;
    std::vector<float> xL;
    std::vector<float> xR;
    std::vector<float> x_lp;
    std::vector<float> v_dbe;
    std::vector<float> v_hre;
    std::vector<float> v_sre;
    std::vector<float> v_fre;
    std::vector<float> v_total;
    std::vector<float> v_final;
    std::vector<float> vL;
    std::vector<float> vR;
    std::vector<float> vLp;
    std::vector<float> vRp;
    std::vector<float> yL;
    std::vector<float> yR;
    std::vector<float> scratch;
    std::vector<float> fftIn;
    std::vector<std::complex<double>> fftBuf;
    std::vector<std::complex<double>> X;
    std::vector<double> freqs;

    // BEI scratch
    std::vector<float> beiW;     // 512
    std::vector<float> beiWW;    // up to 8192
    std::vector<float> beiD;     // tau_max+1
    std::vector<float> beiCmnd;  // tau_max+1
    std::vector<float> beiVals;  // nvals

    // Phase tracking fixed arrays
    static constexpr size_t kPhaseCap = 64;
    float hrePhaseFreq[kPhaseCap];
    float hrePhaseVal[kPhaseCap];
    size_t hrePhaseCount = 0;

    // motor tracking
    float* motorPtrs[4];
    float motorE[4];
    int motorCount = 0;
};

AcbreEngine::AcbreEngine() noexcept
    : state_(AcbreState::Uninitialized),
      config_(defaultConfig()),
      configSeq_(0u),
      configMutex_(),
      processState_(1ULL << 63),
      sampleRate_(0u),
      maxFrames_(0u),
      channels_(0u),
      sampleFormat_(AcbreSampleFormat::Float32),
      diagnostics_{} {
    impl_ = new (std::nothrow) Impl();
    diagnostics_.state = state_;
    diagnostics_.lastStatus = AcbreStatus::OK;
}

AcbreEngine::~AcbreEngine() {
    delete impl_;
    impl_ = nullptr;
}

void AcbreEngine::fail(AcbreStatus status) noexcept {
    diagnostics_.validationErrors++;
    diagnostics_.lastStatus = status;
    diagnostics_.state = state_;
}

AcbreStatus AcbreEngine::initialize() noexcept {
    if (state_ == AcbreState::Initialized || state_ == AcbreState::Prepared) {
        return AcbreStatus::OK;
    }
    state_ = AcbreState::Initialized;
    config_ = defaultConfig();
    configSeq_.store(0u, std::memory_order_release);
    processState_.store(1ULL << 63, std::memory_order_release);
    sampleRate_ = 0u;
    maxFrames_ = 0u;
    channels_ = 0u;
    sampleFormat_ = AcbreSampleFormat::Float32;
    diagnostics_.preparedSampleRate = 0u;
    diagnostics_.preparedMaxFrames = 0u;
    diagnostics_.state = state_;
    diagnostics_.lastStatus = AcbreStatus::OK;
    if (impl_) {
        impl_->history.assign(16384, 0.0f);
        impl_->pos = 0; impl_->filled = 0;
        impl_->has_f0_prev = false; impl_->periodicity_prev = 0.0f;
        impl_->classification = 0; impl_->transient = false; impl_->energy_prev = 0.0f;
        impl_->event_id_counter = 0; impl_->has_event_id = false;
        impl_->g = 1.0f; impl_->E_ref_set = false;
        impl_->hrePhaseCount = 0;
        impl_->sre_phase_set = false; impl_->sre_has_last = false; impl_->sre_active_frames = 0;
    }
    return AcbreStatus::OK;
}

AcbreStatus AcbreEngine::prepare(const AcbrePrepareParams& params) noexcept {
    if (state_ != AcbreState::Initialized && state_ != AcbreState::Prepared) {
        fail(AcbreStatus::NOT_INITIALIZED);
        return AcbreStatus::NOT_INITIALIZED;
    }
    if (params.channels != 2u) { fail(AcbreStatus::UNSUPPORTED_CHANNELS); return AcbreStatus::UNSUPPORTED_CHANNELS; }
    if (params.sampleFormat != AcbreSampleFormat::Float32) { fail(AcbreStatus::UNSUPPORTED_FORMAT); return AcbreStatus::UNSUPPORTED_FORMAT; }
    if (params.sampleRate < kMinSampleRate || params.sampleRate > kMaxSampleRate) { fail(AcbreStatus::INVALID_ARGUMENT); return AcbreStatus::INVALID_ARGUMENT; }
    if (params.maxFrames == 0u || params.maxFrames > kMaxPreparedFrames) { fail(AcbreStatus::INVALID_ARGUMENT); return AcbreStatus::INVALID_ARGUMENT; }

    sampleRate_ = params.sampleRate;
    maxFrames_ = params.maxFrames;
    channels_ = params.channels;
    sampleFormat_ = params.sampleFormat;
    state_ = AcbreState::Prepared;
    diagnostics_.preparedSampleRate = sampleRate_;
    diagnostics_.preparedMaxFrames = maxFrames_;
    diagnostics_.state = state_;
    diagnostics_.lastStatus = AcbreStatus::OK;
    if (impl_) {
        impl_->fs = (float)sampleRate_;
        impl_->maxFrames = maxFrames_;
        size_t N = 1;
        while (N < maxFrames_) N <<= 1;
        if (N < maxFrames_) N <<= 1;
        if (N < 1) N = 1;
        impl_->fftN = N;
        const size_t mf = maxFrames_;
        auto sz = [mf](std::vector<float>& v){ v.assign(mf, 0.0f); };
        sz(impl_->mono); sz(impl_->xL); sz(impl_->xR); sz(impl_->x_lp);
        sz(impl_->v_dbe); sz(impl_->v_hre); sz(impl_->v_sre); sz(impl_->v_fre);
        sz(impl_->v_total); sz(impl_->v_final); sz(impl_->vL); sz(impl_->vR);
        sz(impl_->vLp); sz(impl_->vRp); sz(impl_->yL); sz(impl_->yR);
        sz(impl_->scratch); sz(impl_->fftIn);
        impl_->fftBuf.assign(N, std::complex<double>(0.0,0.0));
        impl_->X.assign(N/2+1, std::complex<double>(0.0,0.0));
        impl_->freqs.assign(N/2+1, 0.0);
        impl_->beiW.assign(512, 0.0f);
        impl_->beiWW.assign(8192, 0.0f);
        impl_->beiD.assign(4097, 0.0f);
        impl_->beiCmnd.assign(4097, 0.0f);
        impl_->beiVals.assign(4097, 0.0f);
        if (impl_->history.size() != 16384) impl_->history.assign(16384, 0.0f);
    }
    return AcbreStatus::OK;
}

AcbreStatus AcbreEngine::setConfig(const AcbreConfig& config) noexcept {
    if (state_ != AcbreState::Initialized && state_ != AcbreState::Prepared) {
        fail(AcbreStatus::NOT_INITIALIZED);
        return AcbreStatus::NOT_INITIALIZED;
    }
    std::lock_guard<std::mutex> lock(configMutex_);
    const AcbreStatus validation = validateConfig(config);
    if (validation != AcbreStatus::OK) { fail(validation); return validation; }

    const uint32_t seq = configSeq_.load(std::memory_order_relaxed);
    configSeq_.store(seq + 1u, std::memory_order_release);
    config_ = config;
    configSeq_.store(seq + 2u, std::memory_order_release);

    diagnostics_.configUpdates++;
    diagnostics_.lastStatus = AcbreStatus::OK;
    diagnostics_.state = state_;
    applyConfigToDsp(config);
    return AcbreStatus::OK;
}

AcbreConfig AcbreEngine::config() const noexcept {
    AcbreConfig result{};
    uint32_t before = 0u;
    uint32_t after = 0u;
    do {
        before = configSeq_.load(std::memory_order_acquire);
        if (before & 1u) continue;
        result = config_;
        after = configSeq_.load(std::memory_order_acquire);
    } while (before != after || (before & 1u));
    return result;
}

void AcbreEngine::applyConfigToDsp(const AcbreConfig& config) noexcept {
    if (!impl_) return;
    impl_->g_max_db = 6.0f * config.amount;
    impl_->sre_enable_second = (config.depth > 0.8f);
    impl_->K_max = std::max(1, (int)(1 + config.harmonics * 7));
    impl_->p_decay = 1.0f - 0.5f * config.harmonics;
    impl_->f_limit = std::min(0.45f * impl_->fs, 1200.0f + config.harmonics * 800.0f);
}

void AcbreEngine::resetDspState() noexcept {
    if (!impl_) return;
    impl_->pos = 0; impl_->filled = 0;
    std::fill(impl_->history.begin(), impl_->history.end(), 0.0f);
    impl_->has_f0_prev = false; impl_->periodicity_prev = 0.0f;
    impl_->classification = 0; impl_->transient = false; impl_->energy_prev = 0.0f;
    impl_->event_id_counter = 0; impl_->has_event_id = false;
    impl_->g = 1.0f; impl_->E_ref_set = false;
    impl_->hrePhaseCount = 0;
    impl_->sre_phase_set = false; impl_->sre_has_last = false; impl_->sre_active_frames = 0;
}

AcbreStatus AcbreEngine::reset() noexcept {
    if (state_ != AcbreState::Initialized && state_ != AcbreState::Prepared) {
        fail(AcbreStatus::NOT_INITIALIZED);
        return AcbreStatus::NOT_INITIALIZED;
    }
    resetDspState();
    diagnostics_.lastStatus = AcbreStatus::OK;
    diagnostics_.state = state_;
    return AcbreStatus::OK;
}

AcbreStatus AcbreEngine::release() noexcept {
    while ((processState_.load(std::memory_order_acquire) & 0x00000000FFFFFFFFULL) != 0u) {
    }
    state_ = AcbreState::Uninitialized;
    config_ = defaultConfig();
    configSeq_.store(0u, std::memory_order_release);
    sampleRate_ = 0u;
    maxFrames_ = 0u;
    channels_ = 0u;
    sampleFormat_ = AcbreSampleFormat::Float32;
    diagnostics_.preparedSampleRate = 0u;
    diagnostics_.preparedMaxFrames = 0u;
    diagnostics_.state = state_;
    diagnostics_.lastStatus = AcbreStatus::OK;
    resetDspState();
    return AcbreStatus::OK;
}

void AcbreEngine::shutdown() noexcept {
    uint64_t current = processState_.load(std::memory_order_acquire);
    while ((current >> 63) == 1u) {
        const uint64_t desired = current & 0x00000000FFFFFFFFULL;
        if (processState_.compare_exchange_weak(current, desired,
                                            std::memory_order_acq_rel,
                                            std::memory_order_acquire)) {
            break;
        }
    }
    while ((processState_.load(std::memory_order_acquire) & 0x00000000FFFFFFFFULL) != 0u) {
    }
}

AcbreState AcbreEngine::state() const noexcept { return state_; }
AcbreDiagnostics AcbreEngine::diagnostics() const noexcept {
    AcbreDiagnostics copy = diagnostics_;
    copy.state = state_;
    return copy;
}

// ---- BEI helpers ----

static float nsdf(const float* x, size_t W, int tau) {
    if (tau >= (int)W) return 0.0f;
    double num = 0.0, den1 = 0.0, den2 = 0.0;
    for (size_t i = 0; i + tau < W; ++i) {
        num += (double)x[i] * (double)x[i+tau];
        den1 += (double)x[i] * (double)x[i];
        den2 += (double)x[i+tau] * (double)x[i+tau];
    }
    double den = den1 + den2;
    if (den <= 0.0) return 0.0f;
    return (float)(2.0 * num / den);
}




// yin
void yinDetect(const float* x, size_t W, float fs, float fmin, float fmax, float& f0out, float& perout) {
    f0out = 0.0f; perout = 0.0f;
    int tau_min = (int)std::floor(fs / fmax);
    int tau_max = (int)std::ceil(fs / fmin);
    if (tau_max > (int)(W/2)) tau_max = (int)(W/2);
    if (tau_max <= tau_min) return;
    std::vector<float> d(tau_max+1, 0.0f);
    for (int tau = 1; tau <= tau_max; ++tau) {
        double s = 0.0;
        for (size_t i = 0; i + tau < W; ++i) {
            float diff = x[i] - x[i+tau];
            s += (double)diff*diff;
        }
        d[tau] = (float)s;
    }
    std::vector<float> cmnd(tau_max+1, 1.0f);
    double running = 0.0;
    for (int tau = 1; tau <= tau_max; ++tau) {
        running += d[tau];
        if (running > 0.0) cmnd[tau] = (float)(d[tau] * tau / running);
        else cmnd[tau] = 1.0f;
    }
    int tau_star = -1;
    for (int tau = tau_min; tau < tau_max; ++tau) {
        if (cmnd[tau] < 0.15f && cmnd[tau] < cmnd[tau+1] && (tau == tau_min || cmnd[tau] <= cmnd[tau-1])) {
            tau_star = tau; break;
        }
    }
    if (tau_star < 0) {
        int idx = tau_min;
        float mn = cmnd[tau_min];
        for (int t = tau_min+1; t <= tau_max; ++t) { if (cmnd[t] < mn) { mn = cmnd[t]; idx = t; } }
        tau_star = idx;
    }
    if (tau_star < 1) return;
    float tau_est = (float)tau_star;
    if (tau_star >= 1 && tau_star < tau_max) {
        float a = cmnd[tau_star-1], b = cmnd[tau_star], c = cmnd[tau_star+1];
        float denom = a - 2*b + c;
        if (denom != 0.0f) tau_est = tau_star + (a - c)/(2.0f*denom);
    }
    if (tau_est <= 0.0f) return;
    f0out = fs / tau_est;
    float mn = cmnd[tau_min];
    for (int t = tau_min; t <= tau_max; ++t) if (cmnd[t] < mn) mn = cmnd[t];
    perout = 1.0f - mn;
}

// mpm
void mpmDetect(const float* x, size_t W, float fs, float fmin, float fmax, float& f0out, float& perout) {
    f0out = 0.0f; perout = 0.0f;
    int tau_min = (int)std::floor(fs / fmax);
    int tau_max = (int)std::ceil(fs / fmin);
    if (tau_max > (int)(W-1)) tau_max = (int)(W-1);
    if (tau_max <= tau_min) return;
    int nvals = tau_max - tau_min + 1;
    std::vector<float> vals(nvals);
    for (int i = 0; i < nvals; ++i) vals[i] = nsdf(x, W, tau_min + i);
    // peaks
    std::vector<std::pair<int,float>> peaks;
    for (int i = 1; i < nvals-1; ++i) {
        if (vals[i] > vals[i-1] && vals[i] >= vals[i+1]) peaks.push_back({i + tau_min, vals[i]});
    }
    int tau_star; float peak_val;
    if (peaks.empty()) {
        int idx = 0; float mx = vals[0];
        for (int i = 1; i < nvals; ++i) if (vals[i] > mx) { mx = vals[i]; idx = i; }
        tau_star = idx + tau_min; peak_val = vals[idx];
    } else {
        float maxv = peaks[0].second;
        for (auto& p : peaks) if (p.second > maxv) maxv = p.second;
        float thresh = 0.9f * maxv;
        std::vector<std::pair<int,float>> cand;
        for (auto& p : peaks) if (p.second >= thresh) cand.push_back(p);
        if (cand.empty()) cand.push_back(*std::max_element(peaks.begin(), peaks.end(), [](const std::pair<int,float>&a,const std::pair<int,float>&b){return a.second<b.second;}));
        // min tau
        auto mn = cand[0];
        for (auto& p : cand) if (p.first < mn.first) mn = p;
        tau_star = mn.first; peak_val = mn.second;
    }
    float tau_est = (float)tau_star;
    if (tau_star > tau_min && tau_star < tau_max) {
        float a = nsdf(x, W, tau_star-1);
        float b = nsdf(x, W, tau_star);
        float c = nsdf(x, W, tau_star+1);
        float denom = a - 2*b + c;
        if (denom != 0.0f) tau_est = tau_star + (a - c)/(2.0f*denom);
    }
    if (tau_est <= 0.0f) return;
    f0out = fs / tau_est;
    perout = peak_val;
}

// lowpass in-place using biquad
void lowpassBlock(float* x, size_t n, float fs) {
    Biquad q; initLowpass(q, 120.0f, fs);
    for (size_t i = 0; i < n; ++i) x[i] = processBiquad(q, x[i]);
    // second order: apply twice? scipy butter(2) is 2nd order already (one biquad). ok
}

// dc remove highpass
void dcRemoveBlock(float* x, size_t n, float fs) {
    Biquad q; initHighpass(q, 5.0f, fs);
    for (size_t i = 0; i < n; ++i) x[i] = processBiquad(q, x[i]);
}



// BEI analyze for current history, returns event pointer (stored in out params)
struct BeiResult { bool has; float f0; float periodicity; int classification; bool transient; uint32_t event_id; char band; };

BeiResult beiAnalyze(AcbreEngine::Impl* impl, float fs) {
    BeiResult res{false,0,0,0,false,0,' '};
    // energy
    size_t Nw = 512;
    if (impl->filled < Nw) return res;
    // window last Nw
    std::vector<float> w(Nw);
    size_t start = (impl->pos + 16384 - Nw) % 16384;
    for (size_t i = 0; i < Nw; ++i) w[i] = impl->history[(start + i) % 16384];
    float energy = 0.0f;
    for (size_t i = 0; i < Nw; ++i) energy += w[i]*w[i];
    energy /= (float)Nw;
    float dE = energy - impl->energy_prev;
    bool transient = (dE > 0.01f) && (energy > 1e-5f);
    impl->transient = transient;
    impl->energy_prev = energy;

    // try bands
    struct Band { const char* name; float flo,fhi; int N,hop; };
    Band bands[3] = {{"A",20,60,8192,2048},{"B",60,120,4096,1024},{"C",120,250,2048,512}};
    float bestP = -1.0f; int bestIdx = -1; (void)bestIdx;
    float bestF = 0.0f; char bestBand = 'A';
    for (int bi = 0; bi < 3; ++bi) {
        int NN = bands[bi].N;
        if (impl->filled < (size_t)NN) continue;
        std::vector<float> ww(NN);
        size_t st = (impl->pos + 16384 - NN) % 16384;
        for (int i = 0; i < NN; ++i) ww[i] = impl->history[(st + i) % 16384];
        float fy, py, fm, pm;
        yinDetect(ww.data(), NN, fs, bands[bi].flo, bands[bi].fhi, fy, py);
        mpmDetect(ww.data(), NN, fs, bands[bi].flo, bands[bi].fhi, fm, pm);
        // yin
        if (fy > 0 && py > bestP) { bestP = py; bestF = fy; bestIdx = bi; bestBand = bands[bi].name[0]; }
        if (fm > 0 && pm > bestP) { bestP = pm; bestF = fm; bestIdx = bi; bestBand = bands[bi].name[0]; }
    }
    if (bestIdx < 0) { impl->classification = 0; return res; }
    if (bestP < 0.7f) { impl->classification = 0; return res; }
    float f = bestF; float p = bestP;
    if (impl->has_f0_prev) {
        if (p < 0.7f * impl->periodicity_prev) { f = impl->f0_prev; p = impl->periodicity_prev; }
        if (impl->f0_prev > 0 && std::fabs(f - impl->f0_prev)/impl->f0_prev > 0.05f && p <= impl->periodicity_prev + 0.1f) {
            f = impl->f0_prev;
        }
    }
    int cls = 0; // unknown
    if (transient && energy > 1e-4f) cls = 1; // kick
    else cls = 2; // sustained
    impl->f0_prev = f; impl->has_f0_prev = true;
    impl->periodicity_prev = p;
    impl->classification = cls;
    if (!impl->has_event_id) { impl->event_id_counter++; impl->current_event_id = impl->event_id_counter; impl->has_event_id = true; }
    res.has = true;
    res.f0 = f; res.periodicity = p; res.classification = cls; res.transient = transient; res.event_id = impl->current_event_id; res.band = bestBand;
    return res;
}





AcbreStatus AcbreEngine::process(const AcbreProcessContext& context,
                                 const float* inLeft,
                                 const float* inRight,
                                 float* outLeft,
                                 float* outRight) noexcept {
    if ((processState_.load(std::memory_order_acquire) >> 63) == 0u) {
        return AcbreStatus::NOT_INITIALIZED;
    }
    if (state_ == AcbreState::Uninitialized) { fail(AcbreStatus::NOT_INITIALIZED); return AcbreStatus::NOT_INITIALIZED; }
    if (state_ == AcbreState::Error) { fail(AcbreStatus::INTERNAL_ERROR); return AcbreStatus::INTERNAL_ERROR; }
    if (state_ != AcbreState::Prepared) { fail(AcbreStatus::NOT_PREPARED); return AcbreStatus::NOT_PREPARED; }
    if (context.sampleRate != sampleRate_) { fail(AcbreStatus::INVALID_ARGUMENT); return AcbreStatus::INVALID_ARGUMENT; }
    const AcbreStatus contextStatus = validateProcessContext(context);
    if (contextStatus != AcbreStatus::OK) { fail(contextStatus); return contextStatus; }
    if (context.frames > maxFrames_) { fail(AcbreStatus::BUFFER_ERROR); return AcbreStatus::BUFFER_ERROR; }

    const uint32_t frames = context.frames;
    if (frames == 0u) {
        diagnostics_.processCalls++;
        diagnostics_.lastStatus = AcbreStatus::OK;
        diagnostics_.state = state_;
        return AcbreStatus::OK;
    }
    if (inLeft == nullptr || inRight == nullptr || outLeft == nullptr || outRight == nullptr) {
        fail(AcbreStatus::BUFFER_ERROR); return AcbreStatus::BUFFER_ERROR;
    }
    const size_t n = static_cast<size_t>(frames);
    if (outLeft != outRight && rangesOverlap(outLeft, n, outRight, n)) { fail(AcbreStatus::BUFFER_ERROR); return AcbreStatus::BUFFER_ERROR; }
    if (!validInputOutputPair(inLeft, outLeft, n) ||
        !validInputOutputPair(inLeft, outRight, n) ||
        !validInputOutputPair(inRight, outLeft, n) ||
        !validInputOutputPair(inRight, outRight, n)) {
        fail(AcbreStatus::BUFFER_ERROR); return AcbreStatus::BUFFER_ERROR;
    }

    while (true) {
        uint64_t current = processState_.load(std::memory_order_acquire);
        if ((current >> 63) == 0u) {
            return AcbreStatus::NOT_INITIALIZED;
        }
        const uint64_t desired = current + 1u;
        if (processState_.compare_exchange_weak(current, desired,
                                            std::memory_order_acq_rel,
                                            std::memory_order_acquire)) {
            break;
        }
    }
    struct ActiveProcessGuard {
        std::atomic<uint64_t>* state;
        ~ActiveProcessGuard() {
            uint64_t current = state->load(std::memory_order_acquire);
            while (true) {
                if ((current & 0x00000000FFFFFFFFULL) == 0u) break;
                const uint64_t desired = current - 1u;
                if (state->compare_exchange_weak(current, desired,
                                             std::memory_order_acq_rel,
                                             std::memory_order_acquire)) {
                    break;
                }
            }
        }
    } processGuard{&processState_};

    AcbreConfig config{};
    uint32_t before = 0u;
    uint32_t after = 0u;
    do {
        before = configSeq_.load(std::memory_order_acquire);
        if (before & 1u) continue;
        config = config_;
        after = configSeq_.load(std::memory_order_acquire);
    } while (before != after || (before & 1u));

    if (impl_) applyConfigToDsp(config);

    const float amount = config.amount;

    if (amount <= 1e-9f) {
        if (inLeft != outLeft) std::memcpy(outLeft, inLeft, n * sizeof(float));
        if (inRight != outRight) std::memcpy(outRight, inRight, n * sizeof(float));
        diagnostics_.processCalls++;
        diagnostics_.framesProcessed += n;
        diagnostics_.bypassedFrames += n;
        diagnostics_.lastStatus = AcbreStatus::OK;
        diagnostics_.state = state_;
        return AcbreStatus::OK;
    }

    if (!impl_) { fail(AcbreStatus::INTERNAL_ERROR); return AcbreStatus::INTERNAL_ERROR; }
    Impl* im = impl_;

    float* xL = im->xL.data();
    float* xR = im->xR.data();
    float* mono = im->mono.data();
    for (size_t i = 0; i < n; ++i) { xL[i] = inLeft[i]; xR[i] = inRight[i]; mono[i] = (xL[i]+xR[i])*0.5f; }

    for (size_t i = 0; i < n; ++i) {
        im->history[im->pos] = mono[i];
        im->pos = (im->pos + 1) % 16384;
        if (im->filled < 16384) im->filled++;
    }
    BeiResult ev = beiAnalyze(im, im->fs);

    // DBE
    float* x_lp = im->x_lp.data();
    std::memcpy(x_lp, mono, n * sizeof(float));
    lowpassBlock(x_lp, n, im->fs);
    float E_abs = 0.0f;
    for (size_t i = 0; i < n; ++i) E_abs += x_lp[i]*x_lp[i];
    E_abs = E_abs/(float)n + 1e-12f;
    if (!im->E_ref_set) { im->E_ref = E_abs; im->E_ref_set = true; }
    float alpha_r = 1.0f - std::exp(-(float)n/(im->fs*5.0f));
    im->E_ref = (1.0f-alpha_r)*im->E_ref + alpha_r*E_abs;
    im->E_target = std::max(1e-4f, im->E_ref);
    float g_target = 1.0f;
    if (E_abs >= 1e-5f) {
        float g_raw = std::sqrt(im->E_target/E_abs);
        float g_db = 20.0f*std::log10(std::max(g_raw,1e-12f));
        if (g_db < 0) g_db = 0;
        if (g_db > im->g_max_db) g_db = im->g_max_db;
        g_target = std::pow(10.0f, g_db/20.0f);
    }
    float alpha = (g_target > im->g) ? (1.0f - std::exp(-(float)n/(im->fs*0.005f))) : (1.0f - std::exp(-(float)n/(im->fs*0.05f)));
    im->g = im->g + alpha*(g_target - im->g);

    float punch = config.punch;
    float v_dyn_gain = (im->g - 1.0f);
    if (punch > 0.0f && im->transient) v_dyn_gain *= (1.0f + punch);

    float* v_dbe = im->v_dbe.data();
    for (size_t i = 0; i < n; ++i) v_dbe[i] = v_dyn_gain * x_lp[i];

    im->K_max = std::max(1, (int)(1 + config.harmonics*7));
    im->p_decay = 1.0f - 0.5f*config.harmonics;
    im->f_limit = std::min(0.45f*im->fs, 1200.0f + config.harmonics*800.0f);
    im->sre_enable_second = (config.depth > 0.8f);

    float f0 = ev.has ? ev.f0 : 0.0f;
    float periodicity = ev.has ? ev.periodicity : 0.0f;
    int classification = ev.has ? ev.classification : 0;
    uint32_t event_id = ev.has ? ev.event_id : 0;

    if (ev.has) {
        diagnostics_.detectedEvents++;
        diagnostics_.lastF0MilliHz = (uint32_t)std::lround(f0*1000.0f);
        diagnostics_.lastPeriodicityMilli = (uint32_t)std::lround(periodicity*1000.0f);
    }

    // HRE
    float* v_hre = im->v_hre.data();
    for (size_t i = 0; i < n; ++i) v_hre[i] = 0.0f;
    bool hre_active = false;
    if (f0 > 0.0f) {
        size_t N = 1; while (N < n) N <<= 1;
        if (N < n) { N <<= 1; } if (N < 1) { N = 1; }
        float* buf = im->fftIn.data();
        for (size_t i = 0; i < N; ++i) buf[i] = 0.0f;
        for (size_t i = 0; i < n; ++i) buf[i] = mono[i];
        for (size_t i = 0; i < n; ++i) {
            float w = 0.5f*(1.0f - std::cos(2.0f*(float)M_PI*i/(float)(n>1?n-1:1)));
            buf[i] *= w;
        }
        std::complex<double>* X = im->X.data();
        for (size_t i = 0; i < N; ++i) im->fftBuf[i] = std::complex<double>(buf[i], 0.0);
        fftInPlace(im->fftBuf.data(), N);
        for (size_t i = 0; i <= N/2; ++i) X[i] = im->fftBuf[i];
        double* freqs = im->freqs.data();
        for (size_t i = 0; i <= N/2; ++i) freqs[i] = i*(double)im->fs/N;
        double sumw = 0;
        for (size_t i = 0; i < n; ++i) sumw += 0.5*(1-std::cos(2*M_PI*i/(n>1?n-1:1)));
        double scale = 2.0/(sumw>0?sumw:1.0);
        float measAmp[9]; float measPhase[9];
        for (int i = 0; i < 9; ++i) { measAmp[i]=0.0f; measPhase[i]=0.0f; }
        for (int k = 1; k <= im->K_max; ++k) {
            float fk = k*f0;
            if (fk > im->f_limit) break;
            size_t idx = 0; double best = 1e18;
            for (size_t i = 0; i <= N/2; ++i) if (std::fabs(freqs[i]-fk) < best) { best = std::fabs(freqs[i]-fk); idx = i; }
            measAmp[k] = (float)(std::abs(X[idx])*scale);
            measPhase[k] = (float)std::arg(X[idx]);
        }
        float base_amp = 0.1f;
        for (int kk = 1; kk <= im->K_max; ++kk) if (measAmp[kk] >= im->A_min) { base_amp = measAmp[kk]; break; }
        if (base_amp == 0.1f && measAmp[1] > 0) base_amp = measAmp[1];
        float genFreq[8], genAmp[8], genPhase[8];
        int genCount = 0;
        for (int k = 1; k <= im->K_max; ++k) {
            float fk = k*f0;
            if (fk > im->f_limit) break;
            float A_meas = measAmp[k];
            if (A_meas >= im->A_min) continue;
            float A_target = base_amp * std::pow((float)k, -im->p_decay);
            float A_gen = A_target - A_meas;
            if (A_gen <= 0) continue;
            float phase0 = measPhase[k];
            float ph = phase0;
            bool found = false;
            for (size_t pi = 0; pi < im->hrePhaseCount; ++pi) {
                if (std::fabs(im->hrePhaseFreq[pi] - fk) < 1e-3f) {
                    im->hrePhaseVal[pi] += 0.1f*(phase0 - im->hrePhaseVal[pi]);
                    ph = im->hrePhaseVal[pi]; found = true; break;
                }
            }
            if (!found && im->hrePhaseCount < Impl::kPhaseCap) {
                im->hrePhaseFreq[im->hrePhaseCount] = fk;
                im->hrePhaseVal[im->hrePhaseCount] = phase0;
                im->hrePhaseCount++;
                ph = phase0;
            }
            if (genCount < 8) {
                genFreq[genCount] = fk; genAmp[genCount] = A_gen; genPhase[genCount] = ph; genCount++;
            }
        }
        if (genCount > 0) {
            hre_active = true;
            for (int gi = 0; gi < genCount; ++gi) {
                float fk = genFreq[gi], a = genAmp[gi], ph0 = genPhase[gi];
                for (size_t i = 0; i < n; ++i) {
                    float t = (float)i/im->fs;
                    v_hre[i] += a * std::sin(2.0f*(float)M_PI*fk*t + ph0);
                }
            }
        }
    }

    // SRE
    float* v_sre = im->v_sre.data();
    for (size_t i = 0; i < n; ++i) v_sre[i] = 0.0f;
    bool sre_active = false;
    if (config.depth >= 0.1f && f0 > 0.0f && classification == 2 && periodicity >= 0.7f) {
        if (im->sre_has_last && im->sre_last_event != event_id) {
            im->sre_active_frames = 0; im->sre_phase_set = false;
        }
        im->sre_last_event = event_id; im->sre_has_last = true;
        im->sre_active_frames++;
        if (im->sre_active_frames >= 5) {
            sre_active = true;
            float* x_lp2 = im->scratch.data();
            std::memcpy(x_lp2, mono, n * sizeof(float));
            lowpassBlock(x_lp2, n, im->fs);
            float env = 0.0f;
            for (size_t i = 0; i < n; ++i) env += x_lp2[i]*x_lp2[i];
            env = std::sqrt(env/(float)n + 1e-12f);
            float A_sub = 0.5f*env*config.depth;
            float sinr=0, cosr=0;
            for (size_t i = 0; i < n; ++i) { float t=(float)i/im->fs; sinr += x_lp2[i]*std::sin(2*M_PI*f0*t); cosr += x_lp2[i]*std::cos(2*M_PI*f0*t); }
            float phi0 = std::atan2(sinr, cosr);
            float opts[2] = { phi0/2.0f, phi0/2.0f + (float)M_PI };
            float best = opts[0]; float bestcorr = -1e9f;
            for (int o = 0; o < 2; ++o) {
                float* sub = im->fftIn.data();
                for (size_t i = 0; i < n; ++i) { float t=(float)i/im->fs; sub[i] = std::sin(2*M_PI*(f0/2.0f)*t + opts[o]); }
                float mx2=0,ms=0;
                for (size_t i=0;i<n;++i){mx2+=x_lp2[i];ms+=sub[i];}
                mx2/=n;ms/=n;
                float num2=0,dl2=0,dr2=0;
                for (size_t i=0;i<n;++i){float a=x_lp2[i]-mx2;float b=sub[i]-ms;num2+=a*b;dl2+=a*a;dr2+=b*b;}
                float corr2 = (dl2>0&&dr2>0)? num2/std::sqrt(dl2*dr2) : 0.0f;
                if (std::isnan(corr2)) corr2 = 0.0f;
                if (corr2 > bestcorr) { bestcorr = corr2; best = opts[o]; }
            }
            if (!im->sre_phase_set) { im->sre_phase = best; im->sre_phase_set = true; }
            else {
                im->sre_phase += (float)M_PI*(float)n/im->fs*f0;
                im->sre_phase += 0.1f*(best - im->sre_phase);
            }
            for (size_t i = 0; i < n; ++i) {
                float t = (float)i/im->fs;
                float v = A_sub * std::sin(2.0f*(float)M_PI*(f0/2.0f)*t + im->sre_phase);
                if (im->sre_enable_second) v += (A_sub*0.3f)*std::sin(2.0f*(float)M_PI*(f0/4.0f)*t + im->sre_phase/2.0f);
                v_sre[i] = v;
            }
        }
    }

    // FRE
    float* v_fre = im->v_fre.data();
    for (size_t i = 0; i < n; ++i) v_fre[i] = 0.0f;
    bool fre_active = false;
    if (f0 > 0.0f && periodicity >= 0.7f) {
        size_t N = 1; while (N < n) N <<= 1;
        if (N < n) { N <<= 1; } if (N < 1) { N = 1; }
        float* buf = im->fftIn.data();
        for (size_t i = 0; i < N; ++i) buf[i] = 0.0f;
        for (size_t i = 0; i < n; ++i) buf[i] = mono[i];
        for (size_t i = 0; i < n; ++i) {
            float w = 0.5f*(1.0f - std::cos(2.0f*(float)M_PI*i/(float)(n>1?n-1:1)));
            buf[i] *= w;
        }
        std::complex<double>* X = im->X.data();
        for (size_t i = 0; i < N; ++i) im->fftBuf[i] = std::complex<double>(buf[i], 0.0);
        fftInPlace(im->fftBuf.data(), N);
        for (size_t i = 0; i <= N/2; ++i) X[i] = im->fftBuf[i];
        double* freqs = im->freqs.data();
        for (size_t i = 0; i <= N/2; ++i) freqs[i] = i*(double)im->fs/N;
        double sumw = 0;
        for (size_t i = 0; i < n; ++i) sumw += 0.5*(1-std::cos(2*M_PI*i/(n>1?n-1:1)));
        double scale = 2.0/(sumw>0?sumw:1.0);
        auto nearestAmp = [&](float target)->float {
            size_t idx = 0; double best = 1e18;
            for (size_t i = 0; i <= N/2; ++i) if (std::fabs(freqs[i]-target) < best) { best = std::fabs(freqs[i]-target); idx = i; }
            return (float)(std::abs(X[idx])*scale);
        };
        float A0 = nearestAmp(f0);
        float A1 = nearestAmp(2*f0);
        float amp_gen = 0.0f; bool gen = false;
        if (A1 > 0 && A0 >= im->theta_suff*A1) {
        } else if (periodicity < 0.8f) {
        } else if (A0 > 0 && A1 > 0 && A0 < im->theta_weak*A1) {
            amp_gen = (im->theta_weak*A1 - A0)*0.5f; gen = true;
        } else if (A0 <= 1e-6f && A1 > 0) {
            amp_gen = 0.5f*A1; gen = true;
        }
        if (gen && amp_gen > 0) {
            fre_active = true;
            for (size_t i = 0; i < n; ++i) {
                float t = (float)i/im->fs;
                v_fre[i] = amp_gen * std::sin(2.0f*(float)M_PI*f0*t);
            }
        }
    }

    im->motorCount = 0;
    im->motorPtrs[im->motorCount++] = v_dbe;
    if (hre_active) im->motorPtrs[im->motorCount++] = v_hre;
    if (sre_active) im->motorPtrs[im->motorCount++] = v_sre;
    if (fre_active) im->motorPtrs[im->motorCount++] = v_fre;

    float E_x = 0.0f;
    for (size_t i = 0; i < n; ++i) E_x += mono[i]*mono[i];
    E_x /= (float)n;
    float* v_total = im->v_total.data();
    for (size_t i = 0; i < n; ++i) v_total[i] = 0.0f;
    float E[4];
    for (int m = 0; m < im->motorCount; ++m) {
        float e = 0.0f;
        for (size_t i = 0; i < n; ++i) e += im->motorPtrs[m][i]*im->motorPtrs[m][i];
        E[m] = e/(float)n;
        for (size_t i = 0; i < n; ++i) v_total[i] += im->motorPtrs[m][i];
    }
    float cov = 0.0f;
    for (size_t i = 0; i < n; ++i) cov += mono[i]*v_total[i];
    cov /= (float)n;
    float energy_vtotal = 0.0f;
    for (size_t i = 0; i < n; ++i) energy_vtotal += v_total[i]*v_total[i];
    energy_vtotal /= (float)n;
    float E_y_est = E_x + energy_vtotal + 2.0f*cov;
    float B_total = amount * 0.25f * E_x;
    float B_used = 0.0f;
    for (int m = 0; m < im->motorCount; ++m) B_used += E[m];
    float scale = 1.0f;
    if (B_used > B_total && B_used > 0) scale = std::sqrt(B_total/B_used);
    if (B_used*scale > B_total*(1.0f-0.10f) && B_total > 0)
        scale = std::min(scale, std::sqrt(B_total*(1.0f-0.10f)/std::max(B_used,1e-12f)));
    float E_y_limit = E_x*(1.0f+0.3f);
    if (E_y_est > E_y_limit && E_y_est > 0) {
        float so = std::sqrt(E_y_limit/E_y_est);
        scale = std::min(scale, so);
    }
    for (int m = 0; m < im->motorCount; ++m)
        for (size_t i = 0; i < n; ++i) im->motorPtrs[m][i] *= scale;

    float* v_final = im->v_final.data();
    for (size_t i = 0; i < n; ++i) v_final[i] = 0.0f;
    for (int m = 0; m < im->motorCount; ++m)
        for (size_t i = 0; i < n; ++i) v_final[i] += im->motorPtrs[m][i];

    float El=0, Er=0;
    for (size_t i=0;i<n;++i){El+=xL[i]*xL[i];Er+=xR[i]*xR[i];}
    El/=n;Er/=n;
    float mxl=0,mxr=0;
    for (size_t i=0;i<n;++i){mxl+=xL[i];mxr+=xR[i];}
    mxl/=n;mxr/=n;
    float numc=0,dlc=0,drc=0;
    for (size_t i=0;i<n;++i){float a=xL[i]-mxl;float b=xR[i]-mxr;numc+=a*b;dlc+=a*a;drc+=b*b;}
    float corr = (dlc>0&&drc>0)? numc/std::sqrt(dlc*drc) : 0.0f;
    if (std::isnan(corr)) corr = 0.0f;
    float ild = 0.0f;
    if (Er > 0) ild = 10.0f*std::log10(El/Er);
    int mode = 0;
    if (corr > 0.8f && std::fabs(ild) < 2.0f) mode = 0;
    else if (corr < 0.5f || std::fabs(ild) >= 2.0f) mode = 1;
    else mode = (corr >= 0.65f) ? 0 : 1;

    float* vL = im->vL.data();
    float* vR = im->vR.data();
    if (mode == 0) {
        for (size_t i=0;i<n;++i){vL[i]=v_final[i]*0.5f;vR[i]=v_final[i]*0.5f;}
    } else {
        float ml=0,mr2=0;
        for (size_t i=0;i<n;++i){ml+=xL[i];mr2+=xR[i];}
        ml/=n;mr2/=n;
        float vl=0,vr=0;
        for (size_t i=0;i<n;++i){vl+=(xL[i]-ml)*(xL[i]-ml);vr+=(xR[i]-mr2)*(xR[i]-mr2);}
        float sl=std::sqrt(vl/n)+1e-12f; float sr=std::sqrt(vr/n)+1e-12f;
        float tot=sl+sr;
        for (size_t i=0;i<n;++i){vL[i]=v_final[i]*(sl/tot);vR[i]=v_final[i]*(sr/tot);}
    }

    float* vLp = im->vLp.data();
    float* vRp = im->vRp.data();
    std::memcpy(vLp, vL, n * sizeof(float));
    std::memcpy(vRp, vR, n * sizeof(float));
    dcRemoveBlock(vLp, n, im->fs);
    dcRemoveBlock(vRp, n, im->fs);
    float H = std::pow(10.0f, -3.0f/20.0f);
    auto applyHeadroom = [&](float* v, const float* x, float* yout) {
        for (size_t i=0;i<n;++i) yout[i]=x[i]+v[i];
        float peak=0;
        for (size_t i=0;i<n;++i) if (std::fabs(yout[i])>peak) peak=std::fabs(yout[i]);
        float sc=1.0f;
        if (peak > H && peak > 0) { sc = H/peak; for (size_t i=0;i<n;++i) v[i]*=sc; for (size_t i=0;i<n;++i) yout[i]=x[i]+v[i]; }
    };
    float* yL = im->yL.data();
    float* yR = im->yR.data();
    applyHeadroom(vLp, xL, yL);
    applyHeadroom(vRp, xR, yR);

    for (size_t i = 0; i < n; ++i) outLeft[i] = yL[i];
    for (size_t i = 0; i < n; ++i) outRight[i] = yR[i];

    diagnostics_.processCalls++;
    diagnostics_.framesProcessed += n;
    diagnostics_.activeFrames += n;
    diagnostics_.lastStatus = AcbreStatus::OK;
    diagnostics_.state = state_;
    return AcbreStatus::OK;
}

void AcbreEngine::processChunk(const float* inLeft,
                      const float* inRight,
                      float* outLeft,
                      float* outRight,
                      uint32_t frames) noexcept {
    (void)inLeft; (void)inRight; (void)outLeft; (void)outRight; (void)frames;
}

} // namespace acbre
