#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
#include "spectralBass.h"

#define SB_PI 3.14159265358979323846
#define SB_Q_BUTTERWORTH 0.7071067811865476
#define SB_CROSSOVER_HZ 140.0
#define SB_DELAY_SEC 0.012f
#define SB_FFT_DENORM 1e-12f

static inline float sb_sanitize_f(float x)
{
	if (!isfinite(x))
		return 0.0f;
	if (fabsf(x) < 1e-25f)
		return 0.0f;
	return x;
}

static inline float sb_clampf(float x, float lo, float hi)
{
	if (!isfinite(x))
		return lo;
	if (x < lo)
		return lo;
	if (x > hi)
		return hi;
	return x;
}

static inline float sb_clamp_param(float x, float lo, float hi)
{
	if (!isfinite(x))
		return lo;
	if (x < lo)
		return lo;
	if (x > hi)
		return hi;
	return x;
}

static inline double sb_biquad_process(SBBiquad *q, double x)
{
	if (!isfinite(x))
		x = 0.0;
	double y = q->b0 * x + q->z1;
	q->z1 = q->b1 * x - q->a1 * y + q->z2;
	q->z2 = q->b2 * x - q->a2 * y;
	if (!isfinite(y))
	{
		y = 0.0;
		q->z1 = 0.0;
		q->z2 = 0.0;
	}
	if (!isfinite(q->z1))
		q->z1 = 0.0;
	if (!isfinite(q->z2))
		q->z2 = 0.0;
	if (fabs(q->z1) < 1e-30)
		q->z1 = 0.0;
	if (fabs(q->z2) < 1e-30)
		q->z2 = 0.0;
	if (fabs(y) < 1e-30)
		y = 0.0;
	return y;
}

static inline void sb_biquad_reset(SBBiquad *q)
{
	q->z1 = 0.0;
	q->z2 = 0.0;
}

static void sb_calc_lowpass(SBBiquad *q, double fs, double fc, double Q)
{
	if (fc < 10.0)
		fc = 10.0;
	if (fc > fs * 0.45)
		fc = fs * 0.45;
	double w0 = 2.0 * SB_PI * fc / fs;
	double cs = cos(w0);
	double sn = sin(w0);
	double alpha = sn / (2.0 * Q);
	double a0 = 1.0 + alpha;
	q->b0 = ((1.0 - cs) * 0.5) / a0;
	q->b1 = (1.0 - cs) / a0;
	q->b2 = ((1.0 - cs) * 0.5) / a0;
	q->a1 = (-2.0 * cs) / a0;
	q->a2 = (1.0 - alpha) / a0;
}

static void sb_calc_highpass(SBBiquad *q, double fs, double fc, double Q)
{
	if (fc < 10.0)
		fc = 10.0;
	if (fc > fs * 0.45)
		fc = fs * 0.45;
	double w0 = 2.0 * SB_PI * fc / fs;
	double cs = cos(w0);
	double sn = sin(w0);
	double alpha = sn / (2.0 * Q);
	double a0 = 1.0 + alpha;
	q->b0 = ((1.0 + cs) * 0.5) / a0;
	q->b1 = (-(1.0 + cs)) / a0;
	q->b2 = ((1.0 + cs) * 0.5) / a0;
	q->a1 = (-2.0 * cs) / a0;
	q->a2 = (1.0 - alpha) / a0;
}

static void sb_calc_bandpass(SBBiquad *q, double fs, double fc, double Q)
{
	if (fc < 10.0)
		fc = 10.0;
	if (fc > fs * 0.45)
		fc = fs * 0.45;
	if (Q < 0.1)
		Q = 0.1;
	double w0 = 2.0 * SB_PI * fc / fs;
	double cs = cos(w0);
	double sn = sin(w0);
	double alpha = sn / (2.0 * Q);
	double a0 = 1.0 + alpha;
	q->b0 = (float)(alpha / a0);
	q->b1 = 0.0;
	q->b2 = (float)(-alpha / a0);
	q->a1 = (float)(-2.0 * cs / a0);
	q->a2 = (float)((1.0 - alpha) / a0);
}

static void sb_calc_peaking(SBBiquad *q, double fs, double fc, double Q, double dBgain)
{
	if (!isfinite(dBgain))
		dBgain = 0.0;
	if (fabs(dBgain) < 1e-6)
	{
		q->b0 = 1.0;
		q->b1 = 0.0;
		q->b2 = 0.0;
		q->a1 = 0.0;
		q->a2 = 0.0;
		return;
	}
	if (fc < 10.0)
		fc = 10.0;
	if (fc > fs * 0.45)
		fc = fs * 0.45;
	double A = pow(10.0, dBgain / 40.0);
	double w0 = 2.0 * SB_PI * fc / fs;
	double cs = cos(w0);
	double sn = sin(w0);
	double alpha = sn / (2.0 * Q);
	double a0 = 1.0 + alpha / A;
	q->b0 = (1.0 + alpha * A) / a0;
	q->b1 = (-2.0 * cs) / a0;
	q->b2 = (1.0 - alpha * A) / a0;
	q->a1 = (-2.0 * cs) / a0;
	q->a2 = (1.0 - alpha / A) / a0;
}

static void sb_biquad_low_shelf(SBBiquad *q, double fc, double slope, double gainDb, double fs)
{
	if (!isfinite(gainDb) || fabs(gainDb) < 1e-4)
	{
		q->b0 = 1.0;
		q->b1 = 0.0;
		q->b2 = 0.0;
		q->a1 = 0.0;
		q->a2 = 0.0;
		return;
	}
	if (fc < 10.0)
		fc = 10.0;
	if (fc > fs * 0.45)
		fc = fs * 0.45;
	if (slope < 0.1)
		slope = 0.1;
	double A = pow(10.0, gainDb / 40.0);
	double w0 = 2.0 * SB_PI * fc / fs;
	double cs = cos(w0);
	double sn = sin(w0);
	double S = slope;
	double alpha = sn / 2.0 * sqrt((A + 1.0 / A) * (1.0 / S - 1.0) + 2.0);
	double sqA = sqrt(A);
	double b0 = A * ((A + 1.0) - (A - 1.0) * cs + 2.0 * sqA * alpha);
	double b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cs);
	double b2 = A * ((A + 1.0) - (A - 1.0) * cs - 2.0 * sqA * alpha);
	double a0 = (A + 1.0) + (A - 1.0) * cs + 2.0 * sqA * alpha;
	double a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cs);
	double a2 = (A + 1.0) + (A - 1.0) * cs - 2.0 * sqA * alpha;
	q->b0 = b0 / a0;
	q->b1 = b1 / a0;
	q->b2 = b2 / a0;
	q->a1 = a1 / a0;
	q->a2 = a2 / a0;
}

static inline void sb_osc_advance(SBOsc *o)
{
	double nr = o->re * o->cosW - o->im * o->sinW;
	double ni = o->re * o->sinW + o->im * o->cosW;
	o->re = nr;
	o->im = ni;
}

static inline void sb_osc_renorm(SBOsc *o)
{
	double r = hypot(o->re, o->im);
	if (!isfinite(r) || r < 1e-12)
	{
		o->re = 1.0;
		o->im = 0.0;
		return;
	}
	o->re /= r;
	o->im /= r;
}

static void sb_osc_reset(SBOsc *o)
{
	o->re = 1.0;
	o->im = 0.0;
	o->cosW = 0.0;
	o->sinW = 0.0;
}

static void sb_update_derived(SpectralBass *sb)
{
	double fs = (double)sb->fs;
	sb->paramAlpha = (float)(1.0 - exp(-1.0 / (0.020 * fs)));
	sb->slotAlpha = (float)(1.0 - exp(-1.0 / (0.018 * fs)));
	sb->atkFastCoef = (float)(1.0 - exp(-1.0 / (0.002 * fs)));
	sb->relFastCoef = (float)(1.0 - exp(-1.0 / (0.040 * fs)));
	sb->atkSlowCoef = (float)(1.0 - exp(-1.0 / (0.045 * fs)));
	sb->relSlowCoef = (float)(1.0 - exp(-1.0 / (0.250 * fs)));
	sb->atkSubCoef = (float)(1.0 - exp(-1.0 / (0.005 * fs)));
	sb->relSubCoef = (float)(1.0 - exp(-1.0 / (0.080 * fs)));

	sb->atkRms = (float)(1.0 - exp(-1.0 / (0.025 * fs)));
	sb->relRms = (float)(1.0 - exp(-1.0 / (0.160 * fs)));
	sb->atkLim = (float)(1.0 - exp(-1.0 / (0.002 * fs)));
	sb->relLim = (float)(exp(-1.0 / (0.080 * fs)));

	sb->vgCoef = (float)(1.0 - exp(-1.0 / (0.015 * fs)));
	sb->kgCoef = (float)(1.0 - exp(-1.0 / (0.008 * fs)));

	for (int ch = 0; ch < 2; ch++)
	{
		for (int st = 0; st < 2; st++)
		{
			sb_calc_lowpass(&sb->lp[ch][st], fs, SB_CROSSOVER_HZ, SB_Q_BUTTERWORTH);
			sb_calc_highpass(&sb->hp[ch][st], fs, SB_CROSSOVER_HZ, SB_Q_BUTTERWORTH);
		}
		sb_calc_peaking(&sb->peak[ch], fs, 190.0, 1.0, 0.0);
	}

	sb_calc_highpass(&sb->tbHp, fs, 30.0, SB_Q_BUTTERWORTH);
	sb_calc_lowpass(&sb->tbLp, fs, 95.0, SB_Q_BUTTERWORTH);
	sb_calc_bandpass(&sb->vmBp, fs, 260.0, 0.8);
	sb_calc_highpass(&sb->snHp, fs, 1600.0, SB_Q_BUTTERWORTH);

	sb_calc_highpass(&sb->sideHpf, fs, 85.0, SB_Q_BUTTERWORTH);

	sb->excActive = 0;
	sb->lastExcCoeffHz = 0.0f;
	if (sb->excursionCur >= 25.0f)
	{
		double fc = (double)sb->excursionCur;
		for (int ch = 0; ch < 2; ch++)
			sb_calc_highpass(&sb->exc[ch], fs, fc, SB_Q_BUTTERWORTH);
		sb->excActive = 1;
		sb->lastExcCoeffHz = sb->excursionCur;
	}

	int df = (int)lroundf(sb->fs / 6000.0f);
	if (df < 1)
		df = 1;
	sb->decimFactor = df;
	sb->fsSub = sb->fs / (float)df;

	int minB = (int)ceilf(28.0f * (float)SB_FFT_N / sb->fsSub);
	int maxB = (int)floorf(135.0f * (float)SB_FFT_N / sb->fsSub);
	if (minB < 1)
		minB = 1;
	if (maxB > SB_FFT_N / 2 - 1)
		maxB = SB_FFT_N / 2 - 1;
	if (maxB < minB)
		maxB = minB;
	sb->minBin = minB;
	sb->maxBin = maxB;
}

static void sb_clear_states(SpectralBass *sb)
{
	for (int ch = 0; ch < 2; ch++)
	{
		for (int st = 0; st < 2; st++)
		{
			sb_biquad_reset(&sb->lp[ch][st]);
			sb_biquad_reset(&sb->hp[ch][st]);
		}
		sb_biquad_reset(&sb->peak[ch]);
		sb_biquad_reset(&sb->exc[ch]);
	}
	sb_biquad_reset(&sb->subShelfL);
	sb_biquad_reset(&sb->subShelfR);
	sb_biquad_reset(&sb->trackL);
	sb_biquad_reset(&sb->trackR);
	sb_biquad_reset(&sb->tbHp);
	sb_biquad_reset(&sb->tbLp);
	sb_biquad_reset(&sb->vmBp);
	sb_biquad_reset(&sb->snHp);
	sb_biquad_reset(&sb->sideHpf);

	if (sb->delayBuf && sb->delayLen > 0)
		memset(sb->delayBuf, 0, sb->delayLen * 4 * sizeof(float));
	sb->delayPos = 0;

	sb->envFast = 0.0f;
	sb->envSlow = 0.0f;
	sb->punchEnv = 0.0f;
	sb->envSub = 0.0f;
	sb->envRms = 0.0f;
	sb->gDensSmooth = 1.0f;
	sb->envLim = 0.0f;
	sb->gLimSmooth = 1.0f;

	sb->envTrueBass = 0.0f;
	sb->envVoiceMid = 0.0f;
	sb->envTrueBassFast = 0.0f;
	sb->envSnapFast = 0.0f;
	sb->isVoiceGate = 1.0f;
	sb->isKickGate = 1.0f;

	sb->unmaskCounter = 0;
	sb->lastUnmaskDb = 0.0f;
	sb->telemetryPunch = 0.0f;
	sb->telemetryUnmaskDb = 0.0f;

	sb->shelfUpdateCnt = 0;
	sb->lastShelfDb = 0.0f;

	sb->trackedFc = 60.0f;
	sb->lastTrackFc = 0.0f;
	sb->lastTrackDb = 0.0f;
	sb->trackUpdateCnt = 0;

	sb->yinF0 = 60.0f;
	sb->bassPitchConf = 0.0f;
	sb->yinCounter = 0;
	sb_osc_reset(&sb->yinSubOsc);

	sb->decimCounter = 0;
	sb->hopCounter = 0;
	sb->ringPos = 0;
	memset(sb->ring, 0, sizeof(sb->ring));
	memset(sb->mag, 0, sizeof(sb->mag));
	for (int s = 0; s < SB_NUM_SLOTS; s++)
	{
		memset(&sb->slots[s], 0, sizeof(sb->slots[s]));
		sb_osc_reset(&sb->slots[s].h2);
		sb_osc_reset(&sb->slots[s].h3);
		sb_osc_reset(&sb->slots[s].sub);
	}
	sb->excursionCounter = 0;
}

void SpectralBassInit(SpectralBass *sb, float fs)
{
	if (!sb)
		return;
	memset(sb, 0, sizeof(SpectralBass));
	WDL_fft_init();
	sb->initialized = 1;
	sb->fs = 0.0f;

	for (int k = 0; k < SB_FFT_N; k++)
		sb->hann[k] = 0.5f * (1.0f - cosf((float)(2.0 * SB_PI * k / SB_FFT_N)));

	sb->punchTarget = sb->punchCur = 0.0f;
	sb->subWeightTarget = sb->subWeightCur = 0.0f;
	sb->unmaskTarget = sb->unmaskCur = 0.0f;
	sb->harmonicsTarget = sb->harmonicsCur = 0.0f;
	sb->excursionTarget = sb->excursionCur = 0.0f;
	sb->gDensSmooth = 1.0f;
	sb->gLimSmooth = 1.0f;
	sb->trackedFc = 60.0f;
	sb->yinF0 = 60.0f;
	sb->isVoiceGate = 1.0f;
	sb->isKickGate = 1.0f;
	for (int s = 0; s < SB_NUM_SLOTS; s++)
	{
		sb_osc_reset(&sb->slots[s].h2);
		sb_osc_reset(&sb->slots[s].h3);
		sb_osc_reset(&sb->slots[s].sub);
	}
	sb_osc_reset(&sb->yinSubOsc);

	if (!isfinite(fs) || fs <= 0.0f)
		fs = 48000.0f;
	SpectralBassSetSampleRate(sb, fs);
}

void SpectralBassSetSampleRate(SpectralBass *sb, float fs)
{
	if (!sb || !sb->initialized)
		return;
	if (!isfinite(fs) || fs <= 0.0f)
		return;

	int newDelay = (int)lroundf(SB_DELAY_SEC * fs);
	if (newDelay < 1)
		newDelay = 1;

	if (sb->fs == fs && sb->delayLen == (size_t)newDelay && sb->delayBuf != NULL)
		return;

	sb->fs = fs;
	if (sb->delayLen != (size_t)newDelay || sb->delayBuf == NULL)
	{
		free(sb->delayBuf);
		sb->delayBuf = NULL;
		sb->delayLen = 0;
		size_t total = (size_t)newDelay * 4;
		float *buf = (float *)malloc(total * sizeof(float));
		if (buf)
		{
			memset(buf, 0, total * sizeof(float));
			sb->delayBuf = buf;
			sb->delayLen = (size_t)newDelay;
		}
	}

	sb_update_derived(sb);
	SpectralBassReset(sb);
}

void SpectralBassReset(SpectralBass *sb)
{
	if (!sb || !sb->initialized)
		return;

	sb->punchCur = sb->punchTarget;
	sb->subWeightCur = sb->subWeightTarget;
	sb->unmaskCur = sb->unmaskTarget;
	sb->harmonicsCur = sb->harmonicsTarget;
	sb->excursionCur = sb->excursionTarget;

	sb_clear_states(sb);

	double fs = (double)sb->fs;
	for (int ch = 0; ch < 2; ch++)
		sb_calc_peaking(&sb->peak[ch], fs, 190.0, 1.0, 0.0);

	if (sb->excursionCur >= 25.0f)
	{
		double fc = (double)sb->excursionCur;
		for (int ch = 0; ch < 2; ch++)
			sb_calc_highpass(&sb->exc[ch], fs, fc, SB_Q_BUTTERWORTH);
		sb->excActive = 1;
		sb->lastExcCoeffHz = sb->excursionCur;
	}
	else
	{
		sb->excActive = 0;
		sb->lastExcCoeffHz = 0.0f;
	}
}

void SpectralBassSetParams(SpectralBass *sb, float punch, float subWeight, float unmask, float harmonics, float excursionCutoffHz)
{
	if (!sb || !sb->initialized)
		return;
	sb->punchTarget = sb_clamp_param(punch, 0.0f, 1.0f);
	sb->subWeightTarget = sb_clamp_param(subWeight, 0.0f, 1.0f);
	sb->unmaskTarget = sb_clamp_param(unmask, 0.0f, 1.0f);
	sb->harmonicsTarget = sb_clamp_param(harmonics, 0.0f, 1.0f);
	sb->excursionTarget = sb_clamp_param(excursionCutoffHz, 0.0f, 500.0f);
}

void SpectralBassFree(SpectralBass *sb)
{
	if (!sb)
		return;
	free(sb->delayBuf);
	sb->delayBuf = NULL;
	sb->delayLen = 0;
	sb->delayPos = 0;
	sb->initialized = 0;
}

static void sb_detect_peaks(SpectralBass *sb)
{
	for (int k = 0; k < SB_FFT_N; k++)
	{
		int rp = sb->ringPos + k;
		if (rp >= SB_FFT_N)
			rp -= SB_FFT_N;
		float s = sb_sanitize_f(sb->ring[rp]);
		sb->fftBuf[k].re = s * sb->hann[k] * (1.0f / (float)SB_FFT_N);
		sb->fftBuf[k].im = 0.0f;
	}

	WDL_fft(sb->fftBuf, SB_FFT_N, 0);

	const int half = SB_FFT_N / 2;
	for (int k = 0; k <= half; k++)
	{
		int idx = WDL_fft_permute(SB_FFT_N, k);
		float re = sb->fftBuf[idx].re;
		float im = sb->fftBuf[idx].im;
		sb->mag[k] = 4.0f * hypotf(re, im);
	}

	float pFreq[SB_NUM_SLOTS] = {0.0f, 0.0f};
	float pAmp[SB_NUM_SLOTS] = {0.0f, 0.0f};
	int nPeaks = 0;

	int lo = sb->minBin;
	if (lo < 2)
		lo = 2;
	int hi = sb->maxBin;
	if (hi > half - 2)
		hi = half - 2;

	for (int k = lo; k <= hi; k++)
	{
		float m = sb->mag[k];
		if (m > 0.002f && m > sb->mag[k - 1] && m >= sb->mag[k + 1])
		{
			float m0 = sb->mag[k - 1] > SB_FFT_DENORM ? sb->mag[k - 1] : SB_FFT_DENORM;
			float m1 = m > SB_FFT_DENORM ? m : SB_FFT_DENORM;
			float m2 = sb->mag[k + 1] > SB_FFT_DENORM ? sb->mag[k + 1] : SB_FFT_DENORM;
			float l0 = logf(m0);
			float l1 = logf(m1);
			float l2 = logf(m2);
			float denom = l0 - 2.0f * l1 + l2;
			float delta = 0.0f;
			if (fabsf(denom) > 1e-12f)
				delta = 0.5f * (l0 - l2) / denom;
			if (delta < -1.0f)
				delta = -1.0f;
			else if (delta > 1.0f)
				delta = 1.0f;

			float freq = ((float)k + delta) * sb->fsSub / (float)SB_FFT_N;
			float amp = expf(l1 - 0.25f * (l0 - l2) * delta);
			if (!isfinite(freq) || !isfinite(amp))
				continue;
			if (freq < 28.0f || freq > 135.0f || amp <= 0.002f)
				continue;

			if (nPeaks < SB_NUM_SLOTS)
			{
				pFreq[nPeaks] = freq;
				pAmp[nPeaks] = amp;
				nPeaks++;
			}
			else
			{
				int minIdx = (pAmp[0] < pAmp[1]) ? 0 : 1;
				if (amp > pAmp[minIdx])
				{
					pFreq[minIdx] = freq;
					pAmp[minIdx] = amp;
				}
			}
		}
	}

	if (nPeaks == 2 && pAmp[0] < pAmp[1])
	{
		float tf = pFreq[0];
		pFreq[0] = pFreq[1];
		pFreq[1] = tf;
		float ta = pAmp[0];
		pAmp[0] = pAmp[1];
		pAmp[1] = ta;
	}

	int matched[SB_NUM_SLOTS] = {0, 0};
	for (int p = 0; p < nPeaks; p++)
	{
		int sBest = -1;
		int matchedExisting = 0;
		float dBest = 1e9f;
		for (int s = 0; s < SB_NUM_SLOTS; s++)
		{
			if (matched[s] || !sb->slots[s].active)
				continue;
			float ratio = pFreq[p] / sb->slots[s].freq;
			if (ratio >= 0.8f && ratio <= 1.2f)
			{
				float d = fabsf(logf(ratio));
				if (d < dBest)
				{
					dBest = d;
					sBest = s;
				}
			}
		}
		if (sBest >= 0)
		{
			matchedExisting = 1;
		}
		else
		{
			for (int s = 0; s < SB_NUM_SLOTS; s++)
			{
				if (matched[s])
					continue;
				if (!sb->slots[s].active)
				{
					sBest = s;
					break;
				}
				if (sBest < 0 || sb->slots[s].ampSmooth < sb->slots[sBest].ampSmooth)
					sBest = s;
			}
		}
		if (sBest < 0)
			continue;

		matched[sBest] = 1;
		SBSlot *sl = &sb->slots[sBest];
		if (!sl->active || !matchedExisting)
		{
			sl->active = 1;
			sl->freq = pFreq[p];
			sl->freqSmooth = pFreq[p];
			sl->amp = pAmp[p];
			sl->ampSmooth = 0.0f;
			sl->subGate = 0.0f;
			sl->phaseCounter = 0;
			sl->renormCounter = 0;
			sb_osc_reset(&sl->h2);
			sb_osc_reset(&sl->h3);
			sb_osc_reset(&sl->sub);
		}
		else
		{
			sl->freq = pFreq[p];
			sl->amp = pAmp[p];
		}
	}

	for (int s = 0; s < SB_NUM_SLOTS; s++)
	{
		if (sb->slots[s].active && !matched[s])
			sb->slots[s].amp = 0.0f;
	}
}

static void sb_run_yin(SpectralBass *sb)
{
	float fsSub = sb->fsSub;
	int tauMin = (int)(fsSub / 115.0f);
	if (tauMin < 4)
		tauMin = 4;
	int tauMax = (int)(fsSub / 30.0f);
	if (tauMax > SB_YIN_MAX_TAU)
		tauMax = SB_YIN_MAX_TAU;
	if (tauMax < tauMin)
		tauMax = tauMin;

	int totalYin = tauMax + SB_YIN_W;
	if (totalYin > SB_FFT_N)
		totalYin = SB_FFT_N;
	if (totalYin < tauMax + 1)
		totalYin = tauMax + 1;

	float yinBuf[SB_YIN_MAX_TAU + SB_YIN_W];
	for (int i = 0; i < totalYin; i++)
	{
		int idx = (sb->ringPos + SB_FFT_N - totalYin + i) & (SB_FFT_N - 1);
		yinBuf[i] = sb_sanitize_f(sb->ring[idx]);
	}

	float cmndfArr[SB_YIN_MAX_TAU + 1];
	cmndfArr[0] = 1.0f;
	float runningSum = 0.0f;
	for (int tau = 1; tau <= tauMax; tau++)
	{
		float sum = 0.0f;
		for (int j = 0; j < SB_YIN_W; j++)
		{
			float delta = yinBuf[tauMax + j] - yinBuf[tauMax - tau + j];
			sum += delta * delta;
		}
		runningSum += sum;
		cmndfArr[tau] = (runningSum > 0.0f) ? (sum * (float)tau / runningSum) : 1.0f;
	}

	int bestTau = tauMin;
	int found = 0;
	for (int tau = tauMin; tau <= tauMax; tau++)
	{
		if (tau > tauMin && tau < tauMax)
		{
			if (cmndfArr[tau] < cmndfArr[tau - 1] && cmndfArr[tau] <= cmndfArr[tau + 1] && cmndfArr[tau] < 0.20f)
			{
				bestTau = tau;
				found = 1;
				break;
			}
		}
	}
	if (!found)
	{
		float minC = cmndfArr[tauMin];
		bestTau = tauMin;
		for (int tau = tauMin + 1; tau <= tauMax; tau++)
		{
			if (cmndfArr[tau] < minC)
			{
				minC = cmndfArr[tau];
				bestTau = tau;
			}
		}
	}

	float delta = 0.0f;
	if (bestTau > tauMin && bestTau < tauMax)
	{
		float a = cmndfArr[bestTau - 1];
		float b = cmndfArr[bestTau];
		float c = cmndfArr[bestTau + 1];
		float denom = a - 2.0f * b + c;
		if (fabsf(denom) > 1e-12f)
			delta = 0.5f * (a - c) / denom;
		delta = sb_clampf(delta, -0.5f, 0.5f);
	}

	float bestTauF = (float)bestTau + delta;
	if (bestTauF < 1.0f)
		bestTauF = 1.0f;
	float f0 = fsSub / bestTauF;
	if (!isfinite(f0))
		f0 = sb->yinF0;
	f0 = sb_clampf(f0, 30.0f, 120.0f);

	float minCmndf = cmndfArr[bestTau];
	float conf = sb_clampf((0.35f - minCmndf) / 0.28f, 0.0f, 1.0f);

	if (conf > 0.3f)
		sb->yinF0 += 0.25f * (f0 - sb->yinF0);
	sb->bassPitchConf += 0.20f * (conf - sb->bassPitchConf);
	if (!isfinite(sb->yinF0))
		sb->yinF0 = 60.0f;
	if (!isfinite(sb->bassPitchConf))
		sb->bassPitchConf = 0.0f;
}

void SpectralBassProcess(SpectralBass *sb, float *bufL, float *bufR, size_t n)
{
	if (!sb || !sb->initialized || !bufL || !bufR)
		return;
	if (!sb->delayBuf || sb->delayLen == 0)
		return;

	const float fs = sb->fs;
	const float paramAlpha = sb->paramAlpha;
	const float slotAlpha = sb->slotAlpha;
	const size_t dlen = sb->delayLen;

	for (size_t i = 0; i < n; i++)
	{
		float inL = sb_sanitize_f(bufL[i]);
		float inR = sb_sanitize_f(bufR[i]);

		// Smooth user parameters (~20 ms)
		sb->punchCur += (sb->punchTarget - sb->punchCur) * paramAlpha;
		sb->subWeightCur += (sb->subWeightTarget - sb->subWeightCur) * paramAlpha;
		sb->unmaskCur += (sb->unmaskTarget - sb->unmaskCur) * paramAlpha;
		sb->harmonicsCur += (sb->harmonicsTarget - sb->harmonicsCur) * paramAlpha;
		sb->excursionCur += (sb->excursionTarget - sb->excursionCur) * paramAlpha;

		// LR4 crossover at 140 Hz
		float lowL = (float)sb_biquad_process(&sb->lp[0][0], (double)inL);
		lowL = (float)sb_biquad_process(&sb->lp[0][1], (double)lowL);
		float lowR = (float)sb_biquad_process(&sb->lp[1][0], (double)inR);
		lowR = (float)sb_biquad_process(&sb->lp[1][1], (double)lowR);

		float highL = (float)sb_biquad_process(&sb->hp[0][0], (double)inL);
		highL = (float)sb_biquad_process(&sb->hp[0][1], (double)highL);
		float highR = (float)sb_biquad_process(&sb->hp[1][0], (double)inR);
		highR = (float)sb_biquad_process(&sb->hp[1][1], (double)highR);

		float lowMono = 0.5f * (lowL + lowR);
		float inMono = 0.5f * (inL + inR);

		// Anti-voice / anti-snare analysis filters
		float trueBass = (float)sb_biquad_process(&sb->tbHp, (double)inMono);
		trueBass = (float)sb_biquad_process(&sb->tbLp, (double)trueBass);
		float voiceMid = (float)sb_biquad_process(&sb->vmBp, (double)inMono);
		float snapBand = (float)sb_biquad_process(&sb->snHp, (double)inMono);

		float atb = fabsf(trueBass);
		float avm = fabsf(voiceMid);
		float atbf = fabsf(trueBass);
		float asb = fabsf(snapBand);

		sb->envTrueBass += (atb - sb->envTrueBass) * (atb > sb->envTrueBass ? 0.05f : 0.005f);
		sb->envVoiceMid += (avm - sb->envVoiceMid) * (avm > sb->envVoiceMid ? 0.05f : 0.005f);
		sb->envTrueBassFast += (atbf - sb->envTrueBassFast) * (atbf > sb->envTrueBassFast ? 0.2f : 0.05f);
		sb->envSnapFast += (asb - sb->envSnapFast) * (asb > sb->envSnapFast ? 0.2f : 0.05f);
		if (!isfinite(sb->envTrueBass)) sb->envTrueBass = 0.0f;
		if (!isfinite(sb->envVoiceMid)) sb->envVoiceMid = 0.0f;
		if (!isfinite(sb->envTrueBassFast)) sb->envTrueBassFast = 0.0f;
		if (!isfinite(sb->envSnapFast)) sb->envSnapFast = 0.0f;

		float bassToMid = sb->envTrueBass / (sb->envVoiceMid + 0.008f);
		float voiceGateTarget = sb_clampf((bassToMid - 0.18f) / 0.30f, 0.0f, 1.0f);
		sb->isVoiceGate += (voiceGateTarget - sb->isVoiceGate) * sb->vgCoef;
		if (!isfinite(sb->isVoiceGate)) sb->isVoiceGate = 1.0f;

		float kickToSnap = sb->envTrueBassFast / (sb->envSnapFast + 0.010f);
		float kickGateTarget = sb_clampf((kickToSnap - 0.25f) / 0.45f, 0.0f, 1.0f);
		sb->isKickGate += (kickGateTarget - sb->isKickGate) * sb->kgCoef;
		if (!isfinite(sb->isKickGate)) sb->isKickGate = 1.0f;

		float absLowMono = fabsf(lowMono);

		// Transient (punch) envelopes use trueBass
		float absPunch = fabsf(trueBass);
		sb->envFast += (absPunch - sb->envFast) * (absPunch > sb->envFast ? sb->atkFastCoef : sb->relFastCoef);
		sb->envSlow += (absPunch - sb->envSlow) * (absPunch > sb->envSlow ? sb->atkSlowCoef : sb->relSlowCoef);
		if (!isfinite(sb->envFast)) sb->envFast = 0.0f;
		if (!isfinite(sb->envSlow)) sb->envSlow = 0.0f;

		float rawPunch = 0.0f;
		if (sb->envFast > 0.002f)
		{
			rawPunch = sb_clampf((sb->envFast - sb->envSlow) / (sb->envSlow + 0.005f), 0.0f, 1.0f);
		}
		rawPunch *= sb->isKickGate;
		sb->punchEnv += 0.015f * (rawPunch - sb->punchEnv);
		if (!isfinite(sb->punchEnv)) sb->punchEnv = 0.0f;

		// Sidechain envelope for unmasking
		sb->envSub += (absLowMono - sb->envSub) * (absLowMono > sb->envSub ? sb->atkSubCoef : sb->relSubCoef);
		if (!isfinite(sb->envSub)) sb->envSub = 0.0f;

		// Sub-density (upward) envelope
		sb->envRms += (absLowMono - sb->envRms) * (absLowMono > sb->envRms ? sb->atkRms : sb->relRms);
		if (!isfinite(sb->envRms)) sb->envRms = 0.0f;
		float targetDens = 1.0f;
		if (sb->envRms > 0.015f)
		{
			targetDens = 1.0f + sb->subWeightCur * 1.15f *
				sb_clampf((0.28f - sb->envRms) / 0.25f, 0.0f, 1.0f) *
				sb_clampf((sb->envRms - 0.015f) / 0.03f, 0.0f, 1.0f);
		}
		sb->gDensSmooth += 0.003f * (targetDens - sb->gDensSmooth);
		if (!isfinite(sb->gDensSmooth)) sb->gDensSmooth = 1.0f;

		// Unmasking update every 32 samples
		if (++sb->unmaskCounter >= 32)
		{
			sb->unmaskCounter = 0;
			float excess = (sb->envSub - 0.02f) / 0.25f;
			if (excess < 0.0f) excess = 0.0f;
			else if (excess > 1.0f) excess = 1.0f;
			float targetDb = -4.2f * sb->unmaskCur * excess;
			if (fabsf(targetDb - sb->lastUnmaskDb) > 0.05f)
			{
				sb->lastUnmaskDb = targetDb;
				sb_calc_peaking(&sb->peak[0], (double)fs, 190.0, 1.0, (double)targetDb);
				sb_calc_peaking(&sb->peak[1], (double)fs, 190.0, 1.0, (double)targetDb);
			}
		}

		// Auto-unmasking peaking filter on High path
		highL = (float)sb_biquad_process(&sb->peak[0], (double)highL);
		highR = (float)sb_biquad_process(&sb->peak[1], (double)highR);

		// Deep sub-shelf update every 32 samples
		if (++sb->shelfUpdateCnt >= 32)
		{
			sb->shelfUpdateCnt = 0;
			float maxShelfDb = (sb->excursionTarget >= 45.0f) ? 4.0f : 7.5f;
			float targetShelfDb = maxShelfDb * sb->subWeightCur;
			if (fabsf(targetShelfDb - sb->lastShelfDb) > 0.05f)
			{
				sb->lastShelfDb = targetShelfDb;
				sb_biquad_low_shelf(&sb->subShelfL, 72.0, 0.85, (double)targetShelfDb, (double)fs);
				sb_biquad_low_shelf(&sb->subShelfR, 72.0, 0.85, (double)targetShelfDb, (double)fs);
			}
		}

		// Tracked fundamental enhancer update
		sb->trackedFc += 0.004f * (sb_clampf(sb->yinF0, 34.0f, 100.0f) - sb->trackedFc);
		if (!isfinite(sb->trackedFc)) sb->trackedFc = 60.0f;
		if (++sb->trackUpdateCnt >= 16)
		{
			sb->trackUpdateCnt = 0;
			float targetTrackDb = 6.0f * sb->subWeightCur * sb->bassPitchConf * sb->isVoiceGate;
			if (targetTrackDb < 0.05f) targetTrackDb = 0.0f;
			if (sb->excursionTarget >= 45.0f) targetTrackDb *= 0.5f;
			if (fabsf(sb->trackedFc - sb->lastTrackFc) > 0.3f || fabsf(targetTrackDb - sb->lastTrackDb) > 0.05f)
			{
				sb->lastTrackFc = sb->trackedFc;
				sb->lastTrackDb = targetTrackDb;
				sb_calc_peaking(&sb->trackL, (double)fs, (double)sb->trackedFc, 1.8, (double)targetTrackDb);
				sb_calc_peaking(&sb->trackR, (double)fs, (double)sb->trackedFc, 1.8, (double)targetTrackDb);
			}
			double w0 = 2.0 * SB_PI * (0.5 * (double)sb->yinF0) / (double)fs;
			sb->yinSubOsc.cosW = cos(w0);
			sb->yinSubOsc.sinW = sin(w0);
		}

		// Pitch tracker: decimate lowMono to ~6000 Hz
		if (++sb->decimCounter >= sb->decimFactor)
		{
			sb->decimCounter = 0;
			sb->ring[sb->ringPos] = sb_sanitize_f(lowMono);
			sb->ringPos++;
			if (sb->ringPos >= SB_FFT_N)
				sb->ringPos = 0;
			if (++sb->yinCounter >= 32)
			{
				sb->yinCounter = 0;
				if (sb->envRms > 0.003f && (sb->subWeightCur > 0.001f || sb->harmonicsCur > 0.001f))
					sb_run_yin(sb);
			}
			if (++sb->hopCounter >= SB_HOP)
			{
				sb->hopCounter = 0;
				if (sb->harmonicsCur > 0.001f || sb->subWeightCur > 0.001f)
					sb_detect_peaks(sb);
			}
		}

		// Pure harmonic/sub oscillators (2 slots)
		float harmSig = 0.0f;
		float subSig = 0.0f;
		for (int s = 0; s < SB_NUM_SLOTS; s++)
		{
			SBSlot *sl = &sb->slots[s];
			if (!sl->active)
				continue;

			sl->freqSmooth += (sl->freq - sl->freqSmooth) * slotAlpha;
			sl->ampSmooth += (sl->amp - sl->ampSmooth) * slotAlpha;
			if (sl->freqSmooth < 15.0f)
				sl->freqSmooth = 15.0f;
			else if (sl->freqSmooth > 450.0f)
				sl->freqSmooth = 450.0f;
			if (sl->ampSmooth < 0.0f)
				sl->ampSmooth = 0.0f;

			if (sl->amp <= 0.0f && sl->ampSmooth < 1e-5f)
			{
				sl->active = 0;
				continue;
			}

			if (sl->phaseCounter <= 0)
			{
				double w0 = 2.0 * SB_PI * (double)sl->freqSmooth / (double)fs;
				sl->h2.cosW = cos(2.0 * w0);
				sl->h2.sinW = sin(2.0 * w0);
				sl->h3.cosW = cos(3.0 * w0);
				sl->h3.sinW = sin(3.0 * w0);
				sl->sub.cosW = cos(0.5 * w0);
				sl->sub.sinW = sin(0.5 * w0);
				sl->phaseCounter = 16;
			}
			sl->phaseCounter--;

			sb_osc_advance(&sl->h2);
			sb_osc_advance(&sl->h3);
			sb_osc_advance(&sl->sub);

			if (++sl->renormCounter >= 64)
			{
				sb_osc_renorm(&sl->h2);
				sb_osc_renorm(&sl->h3);
				sb_osc_renorm(&sl->sub);
				sl->renormCounter = 0;
			}

			float gateTarget = (sl->freq >= 50.0f && sb->excursionTarget < 45.0f) ? 1.0f : 0.0f;
			sl->subGate += (gateTarget - sl->subGate) * slotAlpha;
			if (!isfinite(sl->subGate)) sl->subGate = 0.0f;

			float slotSubRoof = sb_clampf((100.0f - sl->freqSmooth) / 15.0f, 0.0f, 1.0f);
			harmSig += (0.38f * sl->ampSmooth * (float)sl->h2.im + 0.16f * sl->ampSmooth * (float)sl->h3.im) * sb->isVoiceGate;
			subSig += 0.22f * sl->ampSmooth * (float)sl->sub.im * sl->subGate * slotSubRoof;
		}

		// YIN governed sub-octave
		sb_osc_advance(&sb->yinSubOsc);
		// renorm yinSubOsc periodically

		if (sb->trackUpdateCnt == 0)
			sb_osc_renorm(&sb->yinSubOsc);

		float yinSubAmp = sb->envTrueBass * 1.4f;
		float yinSubVal = yinSubAmp * (float)sb->yinSubOsc.im;

		float yinWeight = 0.0f;
		if (sb->yinF0 >= 46.0f && sb->excursionTarget < 45.0f)
			yinWeight = sb->bassPitchConf * sb->isVoiceGate;

		float subRoof = sb_clampf((100.0f - sb->yinF0) / 15.0f, 0.0f, 1.0f);

		float combinedSubSig = yinWeight * subRoof * 0.65f * yinSubVal
			+ (1.0f - sb->bassPitchConf) * sb->isVoiceGate * 0.65f * subSig;

		// Excursion guard HPF update every 16 samples
		if (++sb->excursionCounter >= 16)
		{
			sb->excursionCounter = 0;
			if (sb->excursionCur >= 25.0f)
			{
				if (!sb->excActive)
				{
					sb->excActive = 1;
					sb_biquad_reset(&sb->exc[0]);
					sb_biquad_reset(&sb->exc[1]);
					sb->lastExcCoeffHz = -1.0f;
				}
				if (fabsf(sb->excursionCur - sb->lastExcCoeffHz) > 0.05f)
				{
					double fc = (double)sb->excursionCur;
					sb_calc_highpass(&sb->exc[0], (double)fs, fc, SB_Q_BUTTERWORTH);
					sb_calc_highpass(&sb->exc[1], (double)fs, fc, SB_Q_BUTTERWORTH);
					sb->lastExcCoeffHz = sb->excursionCur;
				}
			}
			else if (sb->excActive)
			{
				sb->excActive = 0;
				sb_biquad_reset(&sb->exc[0]);
				sb_biquad_reset(&sb->exc[1]);
			}
		}

		// boostedLow calculation
		float gainMul = 1.0f + 1.25f * sb->punchCur * sb->punchEnv;
		float baseL = lowL * sb->gDensSmooth * gainMul;
		baseL = (float)sb_biquad_process(&sb->subShelfL, (double)baseL);
		baseL = (float)sb_biquad_process(&sb->trackL, (double)baseL);
		float boostedLowL = baseL + sb->subWeightCur * combinedSubSig;

		float baseR = lowR * sb->gDensSmooth * gainMul;
		baseR = (float)sb_biquad_process(&sb->subShelfR, (double)baseR);
		baseR = (float)sb_biquad_process(&sb->trackR, (double)baseR);
		float boostedLowR = baseR + sb->subWeightCur * combinedSubSig;

		// elliptic sub-mono side HPF
		if (sb->subWeightCur > 0.001f || sb->punchCur > 0.001f)
		{
			float M = 0.5f * (boostedLowL + boostedLowR);
			float S = 0.5f * (boostedLowL - boostedLowR);
			float Sf = (float)sb_biquad_process(&sb->sideHpf, (double)S);
			boostedLowL = M + Sf;
			boostedLowR = M - Sf;
		}

		// lookahead delay: read old, write new (boosted lows)
		size_t pos = sb->delayPos;
		float dLowL = sb->delayBuf[pos];
		float dLowR = sb->delayBuf[dlen + pos];
		float dHighL = sb->delayBuf[2 * dlen + pos];
		float dHighR = sb->delayBuf[3 * dlen + pos];
		sb->delayBuf[pos] = sb_sanitize_f(boostedLowL);
		sb->delayBuf[dlen + pos] = sb_sanitize_f(boostedLowR);
		sb->delayBuf[2 * dlen + pos] = sb_sanitize_f(highL);
		sb->delayBuf[3 * dlen + pos] = sb_sanitize_f(highR);
		sb->delayPos = (pos + 1 >= dlen) ? 0 : pos + 1;

		// Low lookahead limiter
		float pk = fabsf(boostedLowL);
		if (fabsf(boostedLowR) > pk) pk = fabsf(boostedLowR);
		if (fabsf(dLowL) > pk) pk = fabsf(dLowL);
		if (fabsf(dLowR) > pk) pk = fabsf(dLowR);

		if (sb->subWeightCur < 0.001f && sb->punchCur < 0.001f)
		{
			sb->gLimSmooth = 1.0f;
			sb->envLim = 0.0f;
		}
		else
		{
			if (pk > sb->envLim)
				sb->envLim += sb->atkLim * (pk - sb->envLim);
			else
				sb->envLim *= sb->relLim;
			if (!isfinite(sb->envLim)) sb->envLim = 0.0f;
			float gt;
			if (sb->envLim > 0.48f)
				gt = (0.48f + (sb->envLim - 0.48f) / (1.0f + (sb->envLim - 0.48f) * 4.2f)) / sb->envLim;
			else
				gt = 1.0f;
			if (!isfinite(gt)) gt = 1.0f;
			sb->gLimSmooth += 0.025f * (gt - sb->gLimSmooth);
			if (!isfinite(sb->gLimSmooth)) sb->gLimSmooth = 1.0f;
		}

		dLowL *= sb->gLimSmooth;
		dLowR *= sb->gLimSmooth;

		// Excursion guard HPF on processed Low path
		if (sb->excActive)
		{
			dLowL = (float)sb_biquad_process(&sb->exc[0], (double)dLowL);
			dLowR = (float)sb_biquad_process(&sb->exc[1], (double)dLowR);
		}

		float highTrim = 1.0f / (1.0f + 0.16f * sb->subWeightCur + 0.08f * sb->punchCur);

		float outL = dLowL + dHighL * highTrim + sb->harmonicsCur * harmSig;
		float outR = dLowR + dHighR * highTrim + sb->harmonicsCur * harmSig;
		bufL[i] = sb_sanitize_f(outL);
		bufR[i] = sb_sanitize_f(outR);
	}

	sb->telemetryPunch = sb->punchEnv;
	sb->telemetryUnmaskDb = sb->lastUnmaskDb;
}
