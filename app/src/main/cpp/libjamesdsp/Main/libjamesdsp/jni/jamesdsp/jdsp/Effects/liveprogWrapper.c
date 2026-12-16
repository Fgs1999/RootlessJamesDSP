#include <pthread.h>
static pthread_mutex_t eel_host_mutex;
static pthread_once_t eel_host_mutex_once = PTHREAD_ONCE_INIT;
static void eel_host_mutex_init(void)
{
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&eel_host_mutex, &attr);
	pthread_mutexattr_destroy(&attr);
}
void NSEEL_HOSTSTUB_EnterMutex() { pthread_once(&eel_host_mutex_once, eel_host_mutex_init); pthread_mutex_lock(&eel_host_mutex); }
void NSEEL_HOSTSTUB_LeaveMutex() { pthread_once(&eel_host_mutex_once, eel_host_mutex_init); pthread_mutex_unlock(&eel_host_mutex); }
#include "../jdsp_header.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
void LiveProgConstructor(JamesDSPLib *jdsp)
{
	LiveProg *pg = &jdsp->eel;
    pg->active = 1;
	pg->compileSucessfully = 0;
	pg->codehandleInit = 0;
	pg->codehandleBlock = 0;
	pg->codehandleProcess = 0;
	pg->vm = NSEEL_VM_alloc(); // create virtual machine
	pg->vmFs = NSEEL_VM_regvar(pg->vm, "srate");
	*pg->vmFs = jdsp->fs;
	pg->input1 = NSEEL_VM_regvar(pg->vm, "spl0");
	pg->input2 = NSEEL_VM_regvar(pg->vm, "spl1");
	pg->dcBlockVar = NSEEL_VM_regvar(pg->vm, "dcblock");
	*pg->dcBlockVar = 0.0f;
	pg->dcX1[0] = pg->dcX1[1] = 0.0f;
	pg->dcY1[0] = pg->dcY1[1] = 0.0f;
}
void LiveProgDestructor(JamesDSPLib *jdsp)
{
	if (jdsp->eel.vm)
	{
		NSEEL_code_free(jdsp->eel.codehandleInit);
		NSEEL_code_free(jdsp->eel.codehandleBlock);
		NSEEL_code_free(jdsp->eel.codehandleProcess);
		NSEEL_VM_free(jdsp->eel.vm);
	}
}
void LiveProgEnable(JamesDSPLib *jdsp)
{
	*jdsp->eel.vmFs = jdsp->fs;
	jdsp->eel.dcX1[0] = jdsp->eel.dcX1[1] = 0.0f;
	jdsp->eel.dcY1[0] = jdsp->eel.dcY1[1] = 0.0f;
	jdsp->liveprogEnabled = 1;
}
void LiveProgDisable(JamesDSPLib *jdsp)
{
	jdsp->liveprogEnabled = 0;
}
int LiveProgLoadCode(JamesDSPLib *jdsp, char *codeTextInit, char *codeTextBlock, char *codeTextProcess)
{
	LiveProg *pg = &jdsp->eel;
	pg->compileSucessfully = 0;
	compileContext *ctx = (compileContext*)pg->vm;
	NSEEL_VM_freevars(pg->vm);
	NSEEL_init_memRegion(pg->vm);
	memset(ctx->ram_state, 0, sizeof(ctx->ram_state));
	pg->vmFs = NSEEL_VM_regvar(pg->vm, "srate");
	*pg->vmFs = jdsp->fs;
	pg->input1 = NSEEL_VM_regvar(pg->vm, "spl0");
	pg->input2 = NSEEL_VM_regvar(pg->vm, "spl1");
	pg->dcBlockVar = NSEEL_VM_regvar(pg->vm, "dcblock");
	*pg->dcBlockVar = 0.0f;
	pg->dcX1[0] = pg->dcX1[1] = 0.0f;
	pg->dcY1[0] = pg->dcY1[1] = 0.0f;
	if (pg->codehandleInit)
	{
		NSEEL_code_free(pg->codehandleInit);
		pg->codehandleInit = 0;
	}
	if (pg->codehandleBlock)
	{
		NSEEL_code_free(pg->codehandleBlock);
		pg->codehandleBlock = 0;
	}
	if (pg->codehandleProcess)
	{
		NSEEL_code_free(pg->codehandleProcess);
		pg->codehandleProcess = 0;
	}
	ctx->functions_common = 0;
	pg->codehandleInit = NSEEL_code_compile_ex(pg->vm, codeTextInit, 0, 1);
	if (!pg->codehandleInit)
	{
		pg->compileSucessfully = 0;
		return -1;
	}
	NSEEL_code_execute(pg->codehandleInit);
	if (codeTextBlock && codeTextBlock[0])
	{
		pg->codehandleBlock = NSEEL_code_compile(pg->vm, codeTextBlock, 0);
		if (!pg->codehandleBlock)
		{
			pg->compileSucessfully = 0;
			return -3;
		}
	}
	pg->codehandleProcess = NSEEL_code_compile(pg->vm, codeTextProcess, 0);
	if (pg->codehandleInit && pg->codehandleProcess)
	{
		if (pg->codehandleProcess)
			pg->compileSucessfully = 1;
		else
			pg->compileSucessfully = 0;
	}
	else
	{
		pg->compileSucessfully = 0;
		return -3;
	}
	return 1;
}
const char* checkErrorCode(int errCode)
{
	switch (errCode)
	{
	case 0:
		return "@init section not found";
	case -1:
		return "Syntax error at @init section";
	case -2:
		return "@sample section not found";
	case -3:
		return "Syntax error at @sample section";
	default:
		return "No syntax errors detected";
	}
}
int LiveProgStringParser(JamesDSPLib *jdsp, char *eelCode)
{
	if (!eelCode) return 0;
	jdsp_lock(jdsp);
	size_t strLen = strlen(eelCode);
	if (strLen > (1 << 20)) strLen = (1 << 20);

	const char *kInit = strstr(eelCode, "@init");
	const char *kBlock = strstr(eelCode, "@block");
	const char *kSample = strstr(eelCode, "@sample");
	if (!kInit)
	{
		jdsp_unlock(jdsp);
		return 0;
	}
	if (!kSample)
	{
		jdsp_unlock(jdsp);
		return -2;
	}

	/* Collect present sections sorted by position. */
	const char *keys[3] = { kInit, kBlock, kSample };
	int has[3] = { 1, kBlock ? 1 : 0, 1 };
	int idx[3] = { 0, 1, 2 };
	for (int a = 0; a < 3; a++)
		for (int b = a + 1; b < 3; b++)
			if (has[idx[a]] && has[idx[b]] && keys[idx[a]] > keys[idx[b]])
			{
				int t = idx[a]; idx[a] = idx[b]; idx[b] = t;
			}

	int presentIdx[3]; int pc = 0;
	for (int i = 0; i < 3; i++)
		if (has[idx[i]]) presentIdx[pc++] = idx[i];

	char *bufInit = (char*)calloc(strLen + 1, 1);
	char *bufBlock = (char*)calloc(strLen + 1, 1);
	char *bufSample = (char*)calloc(strLen + 1, 1);
	if (!bufInit || !bufBlock || !bufSample)
	{
		free(bufInit); free(bufBlock); free(bufSample);
		jdsp_unlock(jdsp);
		return -3;
	}

	for (int p = 0; p < pc; p++)
	{
		int si = presentIdx[p];
		int kwlen = (si == 0) ? 5 : (si == 1 ? 6 : 7);
		const char *start = keys[si] + kwlen;
		if (*start == ' ' || *start == '\t' || *start == '\n' || *start == '\r') start++;
		const char *end;
		if (p + 1 < pc)
			end = keys[presentIdx[p + 1]];
		else
			end = eelCode + strLen;
		size_t len = (size_t)(end - start);
		if (len > strLen) len = strLen;
		char *dst = (si == 0) ? bufInit : (si == 1 ? bufBlock : bufSample);
		memcpy(dst, start, len);
		dst[len] = '\0';
	}

	int errorMsg = LiveProgLoadCode(jdsp, bufInit, bufBlock, bufSample);
	free(bufInit); free(bufBlock); free(bufSample);
	jdsp_unlock(jdsp);
	return errorMsg;
}
static inline float lp_flush(float v)
{
	if (isnan(v) || isinf(v)) return 0.0f;
	if (v > -1.17549435e-38f && v < 1.17549435e-38f) return 0.0f;
	return v;
}
void LiveProgProcess(JamesDSPLib *jdsp, size_t n)
{
	LiveProg *eel = &jdsp->eel;
    if (eel->compileSucessfully && eel->active)
	{
		if (eel->codehandleBlock)
			NSEEL_code_execute(eel->codehandleBlock);
		/* DC blocker coefficient (one-pole high-pass ~5 Hz). */
		float dcR = 1.0f - (2.0f * 3.14159265f * 5.0f / jdsp->fs);
		if (dcR < 0.9f) dcR = 0.9f;
		if (dcR > 0.9999f) dcR = 0.9999f;
		int applyDc = (eel->dcBlockVar && *eel->dcBlockVar != 0.0f);
		struct timespec tsStart;
		clock_gettime(CLOCK_MONOTONIC, &tsStart);
		for (size_t i = 0; i < n; i++)
		{
			*eel->input1 = jdsp->tmpBuffer[0][i];
			*eel->input2 = jdsp->tmpBuffer[1][i];
			NSEEL_code_execute(eel->codehandleProcess);
			float o0 = lp_flush(*eel->input1);
			float o1 = lp_flush(*eel->input2);
			if (applyDc)
			{
				float y0 = o0 - eel->dcX1[0] + dcR * eel->dcY1[0];
				eel->dcX1[0] = o0;
				eel->dcY1[0] = y0;
				o0 = y0;
				float y1 = o1 - eel->dcX1[1] + dcR * eel->dcY1[1];
				eel->dcX1[1] = o1;
				eel->dcY1[1] = y1;
				o1 = y1;
			}
				jdsp->tmpBuffer[0][i] = o0;
			jdsp->tmpBuffer[1][i] = o1;
		}
		/* Watchdog: disable script if it took too long. */
		struct timespec tsEnd;
		clock_gettime(CLOCK_MONOTONIC, &tsEnd);
		double elapsed = (tsEnd.tv_sec - tsStart.tv_sec) + (tsEnd.tv_nsec - tsStart.tv_nsec) / 1e9;
		if (elapsed > 0.005)
		{
			eel->active = 0;
			eel->compileSucessfully = 0;
		}
	}
}
