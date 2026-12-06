#pragma once
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

void LogInit(void);
void Logf(const char* fmt, ...);
int  EnvInt(const char* name, int def);

/* Inject S3Hook.dll (full path) into an already-open process. Returns 1 on success. */
int InjectDll(HANDLE hProc, const wchar_t* dllPath);
