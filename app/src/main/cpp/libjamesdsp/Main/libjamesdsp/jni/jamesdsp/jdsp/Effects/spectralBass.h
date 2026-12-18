#ifndef SPECTRAL_BASS_H
#define SPECTRAL_BASS_H

#include <stddef.h>
#include "eel2/fft.h"

#define SB_FFT_N 1024
#define SB_HOP 64
#define SB_NUM_SLOTS 2
#define SB_YIN_W 200
#define SB_YIN_MAX_TAU 240

typedef struct
{
	double b0, b1, b2, a1, a2;
	double z1, z2;
} SBBiquad;

typedef struct
{
	double re, im;
	double cosW, sinW;
} SBOsc;

typedef struct
{
	int active;
	float freq;
	float freqSmooth;
	float amp;
	float ampSmooth;
	float subGate;
	int phaseCounter;
	int renormCounter;
	SBOsc h2;
	SBOsc h3;
	SBOsc sub;
} SBSlot;

typedef struct
{
	int initialized;
	float fs;

	// User parameters (targets and smoothed values)
	float punchTarget, punchCur;
	float subWeightTarget, subWeightCur;
	float unmaskTarget, unmaskCur;
	float harmonicsTarget, harmonicsCur;
	float excursionTarget, excursionCur;

	// Smoothing coefficients
	float paramAlpha;   // ~20 ms
	float slotAlpha;    // ~18 ms
	float atkFastCoef, relFastCoef;
	float atkSlowCoef, relSlowCoef;
	float atkSubCoef, relSubCoef;

	float atkRms, relRms;
	float atkLim, relLim;

	float vgCoef; // voice gate ~15 ms
	float kgCoef; // kick gate ~8 ms

	// Crossover LR4 biquads: [channel][stage]
	SBBiquad lp[2][2];
	SBBiquad hp[2][2];
	// Unmasking peaking filter (High path)
	SBBiquad peak[2];
	// Excursion guard HPF (Low path)
	SBBiquad exc[2];
	int excActive;
	float lastExcCoeffHz;
	int excursionCounter;

	// Deep sub-shelf
	SBBiquad subShelfL, subShelfR;
	float lastShelfDb;
	int shelfUpdateCnt;

	// Sub-density (upward compression) envelopes
	float envRms, gDensSmooth;

	// Tracked fundamental enhancer
	SBBiquad trackL, trackR;
	float trackedFc, lastTrackFc, lastTrackDb;
	int trackUpdateCnt;

	// Analysis biquads for anti-voice / anti-snare gates
	SBBiquad tbHp, tbLp;   // true bass 30-95 Hz
	SBBiquad vmBp;          // voice mid ~260 Hz
	SBBiquad snHp;          // snap > 1.6 kHz
	float envTrueBass, envVoiceMid, envTrueBassFast, envSnapFast;
	float isVoiceGate, isKickGate;

	// Elliptic sub-mono side HPF
	SBBiquad sideHpf;

	// Low lookahead limiter
	float envLim, gLimSmooth;

	// Lookahead delay buffers: 4 * delayLen floats
	float *delayBuf;
	size_t delayLen;
	size_t delayPos;

	// Envelopes
	float envFast, envSlow, punchEnv;
	float envSub;
	int unmaskCounter;
	float lastUnmaskDb;
	float telemetryPunch;
	float telemetryUnmaskDb;

	// YIN pitch tracker
	float yinF0;
	float bassPitchConf;
	int yinCounter;
	SBOsc yinSubOsc;

	// Pitch tracker (STFT)
	int decimFactor;
	int decimCounter;
	float fsSub;
	int hopCounter;
	float ring[SB_FFT_N];
	int ringPos;
	float hann[SB_FFT_N];
	WDL_FFT_COMPLEX fftBuf[SB_FFT_N];
	float mag[SB_FFT_N / 2 + 1];
	int minBin, maxBin;
	SBSlot slots[SB_NUM_SLOTS];
} SpectralBass;

void SpectralBassInit(SpectralBass *sb, float fs);
void SpectralBassSetSampleRate(SpectralBass *sb, float fs);
void SpectralBassReset(SpectralBass *sb);
void SpectralBassSetParams(SpectralBass *sb, float punch, float subWeight, float unmask, float harmonics, float excursionCutoffHz);
void SpectralBassProcess(SpectralBass *sb, float *bufL, float *bufR, size_t n);
void SpectralBassFree(SpectralBass *sb);

#endif
