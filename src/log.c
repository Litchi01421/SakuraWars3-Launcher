#include "common.h"

static HANDLE g_hLog = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_cs;
static int g_ready = 0;

void LogInit(void)
{
    char path[MAX_PATH * 2];
    DWORD n = GetEnvironmentVariableA("SAKURA3_LOG", path, sizeof(path));
    if (n == 0 || n >= sizeof(path)) {
        char tmp[MAX_PATH];
        DWORD t = GetTempPathA(MAX_PATH, tmp);
        if (t == 0) tmp[0] = 0;
        wsprintfA(path, "%sSakura3Hook.log", tmp);
    }
    InitializeCriticalSection(&g_cs);
    g_hLog = CreateFileA(path, FILE_APPEND_DATA,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    g_ready = 1;
    Logf("==== log start pid=%lu ====", (unsigned long)GetCurrentProcessId());
}

void Logf(const char* fmt, ...)
{
    char buf[2048];
    int n;
    DWORD w;
    SYSTEMTIME st;
    va_list ap;

    if (!g_ready || g_hLog == INVALID_HANDLE_VALUE) return;

    GetLocalTime(&st);
    n = wsprintfA(buf, "[%02u:%02u:%02u.%03u p%lu] ",
                  st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                  (unsigned long)GetCurrentProcessId());
    va_start(ap, fmt);
    n += wvsprintfA(buf + n, fmt, ap);
    va_end(ap);
    buf[n++] = '\r';
    buf[n++] = '\n';

    /* No lock on purpose: MinHook suspends arbitrary threads while installing
       hooks, and a detour frozen inside a lock would deadlock the installer.
       The file is opened with FILE_APPEND_DATA, so each WriteFile stays atomic. */
    WriteFile(g_hLog, buf, (DWORD)n, &w, NULL);
}

int EnvInt(const char* name, int def)
{
    char v[64];
    DWORD n = GetEnvironmentVariableA(name, v, sizeof(v));
    if (n == 0) return def;
    return atoi(v);
}

int InjectDll(HANDLE hProc, const wchar_t* dllPath)
{
    SIZE_T bytes = (wcslen(dllPath) + 1) * sizeof(wchar_t);
    void* remote = NULL;
    HANDLE th = NULL;
    HANDLE ev = NULL;
    wchar_t evName[64];
    DWORD pid;
    HMODULE k32;
    void* loadLib;
    DWORD waited;

    pid = GetProcessId(hProc);
    wsprintfW(evName, L"Local\\S3HOOK_READY_%lu", (unsigned long)pid);
    ev = CreateEventW(NULL, TRUE, FALSE, evName);

    remote = VirtualAllocEx(hProc, NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        Logf("inject: VirtualAllocEx failed err=%lu", (unsigned long)GetLastError());
        if (ev) CloseHandle(ev);
        return 0;
    }
    if (!WriteProcessMemory(hProc, remote, dllPath, bytes, NULL)) {
        Logf("inject: WriteProcessMemory failed err=%lu", (unsigned long)GetLastError());
        VirtualFreeEx(hProc, remote, 0, MEM_RELEASE);
        if (ev) CloseHandle(ev);
        return 0;
    }
    k32 = GetModuleHandleA("kernel32.dll");
    loadLib = (void*)GetProcAddress(k32, "LoadLibraryW");
    th = CreateRemoteThread(hProc, NULL, 0, (LPTHREAD_START_ROUTINE)loadLib, remote, 0, NULL);
    if (!th) {
        Logf("inject: CreateRemoteThread failed err=%lu", (unsigned long)GetLastError());
        VirtualFreeEx(hProc, remote, 0, MEM_RELEASE);
        if (ev) CloseHandle(ev);
        return 0;
    }
    waited = WaitForSingleObject(th, 8000);
    if (waited != WAIT_OBJECT_0) {
        Logf("inject: remote thread timeout");
        CloseHandle(th);
        if (ev) CloseHandle(ev);
        return 0;
    }
    CloseHandle(th);

    /* the dll only calls SetEvent once its secdrv hooks are live, so a caller
     * that suspended the process may resume it knowing the hooks are in place */
    if (ev) {
        waited = WaitForSingleObject(ev, 5000);
        CloseHandle(ev);
        if (waited != WAIT_OBJECT_0)
            Logf("inject: dll did not signal readiness within 5 s (pid=%lu)", (unsigned long)pid);
    }
    Logf("inject: ok pid=%lu -> %ls", (unsigned long)pid, dllPath);
    return 1;
}
