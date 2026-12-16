void NSEEL_HOSTSTUB_EnterMutex() { }
void NSEEL_HOSTSTUB_LeaveMutex() { }
#include "../jdsp_header.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
void LiveProgConstructor(JamesDSPLib *jdsp)
{
	LiveProg *pg = &jdsp->eel;
    pg->active = 1;
	pg->compileSucessfully = 0;
	pg->codehandleInit = 0;
	pg->codehandleProcess = 0;
	pg->vm = NSEEL_VM_alloc(); // create virtual machine
	pg->vmFs = NSEEL_VM_regvar(pg->vm, "srate");
	*pg->vmFs = jdsp->fs;
	pg->input1 = NSEEL_VM_regvar(pg->vm, "spl0");
	pg->input2 = NSEEL_VM_regvar(pg->vm, "spl1");
}
void LiveProgDestructor(JamesDSPLib *jdsp)
{
	if (jdsp->eel.vm)
	{
		NSEEL_code_free(jdsp->eel.codehandleInit);
		NSEEL_code_free(jdsp->eel.codehandleProcess);
		NSEEL_VM_free(jdsp->eel.vm);
	}
}
void LiveProgEnable(JamesDSPLib *jdsp)
{
	*jdsp->eel.vmFs = jdsp->fs;
	jdsp->liveprogEnabled = 1;
}
void LiveProgDisable(JamesDSPLib *jdsp)
{
	jdsp->liveprogEnabled = 0;
}
int LiveProgLoadCode(JamesDSPLib *jdsp, char *codeTextInit, char *codeTextProcess)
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
	if (pg->codehandleInit)
	{
		NSEEL_code_free(pg->codehandleInit);
		pg->codehandleInit = 0;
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
	const char *initRaw = strstr(eelCode, "@init");
	if (!initRaw)
	{
		jdsp_unlock(jdsp);
		return 0;
	}
	const char *processRaw = strstr(eelCode, "@sample");
	if (!processRaw)
	{
		jdsp_unlock(jdsp);
		return -2;
	}
	/* pointers just past the keywords (and one optional separator) */
	const char *initSeg = initRaw + 5;
	if (*initSeg == ' ' || *initSeg == '\t' || *initSeg == '\n' || *initSeg == '\r') initSeg++;
	const char *processSeg = processRaw + 7;
	if (*processSeg == ' ' || *processSeg == '\t' || *processSeg == '\n' || *processSeg == '\r') processSeg++;

	if (strLen > (1 << 20)) strLen = (1 << 20);
	char *codeTextInit = (char*)calloc(strLen + 1, 1);
	char *codeTextProcess = (char*)calloc(strLen + 1, 1);
	if (!codeTextInit || !codeTextProcess)
	{
		free(codeTextInit);
		free(codeTextProcess);
		jdsp_unlock(jdsp);
		return -3;
	}
	int errorMsg = 1;
	if (initRaw < processRaw)
	{
		/* @init before @sample */
		size_t initLen = (size_t)(processRaw - initSeg);
		if (initLen > strLen) initLen = strLen;
		memcpy(codeTextInit, initSeg, initLen);
		codeTextInit[initLen] = '\0';
		size_t procLen = strlen(processSeg);
		if (procLen > strLen) procLen = strLen;
		memcpy(codeTextProcess, processSeg, procLen);
		codeTextProcess[procLen] = '\0';
		errorMsg = LiveProgLoadCode(jdsp, codeTextInit, codeTextProcess);
	}
	else
	{
		/* @sample before @init */
		size_t procLen = (size_t)(initRaw - processSeg);
		if (procLen > strLen) procLen = strLen;
		memcpy(codeTextProcess, processSeg, procLen);
		codeTextProcess[procLen] = '\0';
		size_t initLen = strlen(initSeg);
		if (initLen > strLen) initLen = strLen;
		memcpy(codeTextInit, initSeg, initLen);
		codeTextInit[initLen] = '\0';
		errorMsg = LiveProgLoadCode(jdsp, codeTextInit, codeTextProcess);
	}
	free(codeTextInit);
	free(codeTextProcess);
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
		for (size_t i = 0; i < n; i++)
		{
			*eel->input1 = jdsp->tmpBuffer[0][i];
			*eel->input2 = jdsp->tmpBuffer[1][i];
			NSEEL_code_execute(eel->codehandleProcess);
			jdsp->tmpBuffer[0][i] = lp_flush(*eel->input1);
			jdsp->tmpBuffer[1][i] = lp_flush(*eel->input2);
		}
	}
}
