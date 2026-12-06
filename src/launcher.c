#include "common.h"
#include <tlhelp32.h>

static wchar_t g_dir[MAX_PATH];
static wchar_t g_gameExe[MAX_PATH];
static wchar_t g_hookDll[MAX_PATH];
static LONGLONG g_gameSize = 0;
static DWORD g_stubPid = 0;

static void GetSelfDir(void)
{
    GetModuleFileNameW(NULL, g_dir, MAX_PATH);
    {
        wchar_t* p = wcsrchr(g_dir, L'\\');
        if (p) *p = 0;
    }
}

static int IniGet(const char* file, const char* section, const char* key, char* out, int outLen)
{
    FILE* f = fopen(file, "rb");
    char line[512];
    char cur[64] = "";
    int found = 0;
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        char* s = line;
        char* e;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '[') {
            char* rb = strchr(s, ']');
            if (rb) {
                int n = (int)(rb - s - 1);
                if (n > 63) n = 63;
                memcpy(cur, s + 1, n);
                cur[n] = 0;
            }
            continue;
        }
        if (*s == ';' || *s == '#' || *s == 0) continue;
        if (_stricmp(cur, section) != 0) continue;
        e = strchr(s, '=');
        if (!e) continue;
        {
            int klen = (int)(e - s);
            int n;
            while (klen > 0 && (s[klen-1] == ' ' || s[klen-1] == '\t')) klen--;
            if ((int)strlen(key) != klen || _strnicmp(s, key, klen) != 0) continue;
            e++;
            while (*e == ' ' || *e == '\t') e++;
            n = (int)strlen(e);
            while (n > 0 && (e[n-1] == '\r' || e[n-1] == '\n' || e[n-1] == ' ' || e[n-1] == '\t')) n--;
            if (n >= outLen) n = outLen - 1;
            memcpy(out, e, n);
            out[n] = 0;
            found = 1;
        }
    }
    fclose(f);
    return found;
}

static int ModuleLoaded(DWORD pid, const wchar_t* name)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    MODULEENTRY32W me;
    int found = 0;
    if (snap == INVALID_HANDLE_VALUE) return 0;
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, name) == 0) { found = 1; break; }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

static int IsSafeDiscStub(const wchar_t* path)
{
    HANDLE hf = CreateFileW(path, GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, 0, NULL);
    char buf[65536];
    DWORD got = 0;
    int ok = 0;
    if (hf == INVALID_HANDLE_VALUE) return 0;
    if (ReadFile(hf, buf, sizeof(buf), &got, NULL) && got > 4) {
        if (buf[0] == 'M' && buf[1] == 'Z') {
            DWORD i;
            for (i = 0; i + 3 < got; i++) {
                if (buf[i] == 'B' && buf[i+1] == 'o' && buf[i+2] == 'G' && buf[i+3] == '_') { ok = 1; break; }
            }
        }
    }
    CloseHandle(hf);
    return ok;
}

static LONGLONG FileSize(const wchar_t* path)
{
    HANDLE hf = CreateFileW(path, GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER sz;
    if (hf == INVALID_HANDLE_VALUE) return -1;
    sz.QuadPart = 0;
    GetFileSizeEx(hf, &sz);
    CloseHandle(hf);
    return sz.QuadPart;
}

typedef struct { DWORD pid; DWORD tick; int done; } PidRec;
static PidRec g_seen[64];
static int g_seenN = 0;

static PidRec* SeenRec(DWORD pid)
{
    int i;
    for (i = 0; i < g_seenN; i++) if (g_seen[i].pid == pid) return &g_seen[i];
    if (g_seenN < 64) { g_seen[g_seenN].pid = pid; g_seen[g_seenN].tick = GetTickCount(); g_seen[g_seenN].done = 0; return &g_seen[g_seenN++]; }
    return NULL;
}

/* scan for the game process (SafeDisc temp copy or the relaunched exe) */
static DWORD FindAndInject(void)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    DWORD found = 0;
    if (snap == INVALID_HANDLE_VALUE) return 0;

    {
        PROCESSENTRY32W pe;
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                wchar_t path[MAX_PATH * 2];
                DWORD pathLen = MAX_PATH * 2;
                HANDLE hp;
                size_t L;

                if (pe.th32ProcessID == GetCurrentProcessId()) continue;

                hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (!hp) continue;
                path[0] = 0;
                if (!QueryFullProcessImageNameW(hp, 0, path, &pathLen)) { CloseHandle(hp); continue; }
                CloseHandle(hp);

                L = wcslen(path);
                {
                    const wchar_t* base = wcsrchr(path, L'\\');
                    int isTemp, isCleanup, isGame;
                    PidRec* rec;
                    base = base ? base + 1 : path;
                    isTemp = (L > 4 && _wcsicmp(path + L - 4, L".tmp") == 0);
                    isCleanup = _wcsicmp(base, L"Cleanup.exe") == 0;
                    isGame = (_wcsicmp(path, g_gameExe) == 0) ||
                             (_wcsicmp(base, L"Sakura3.exe") == 0);
                    if (!isTemp && !isGame && !isCleanup) continue;
                    /* SafeDisc drops its helper as ~xxxxxx.tmp in %TEMP%; it is a
                       small PE with no BoG_ marker, so accept it by name shape. */
                    if (isTemp && base[0] != L'~') continue;
                    if (isGame && pe.th32ProcessID == g_stubPid) continue;

                    rec = SeenRec(pe.th32ProcessID);
                    if (!rec || rec->done) continue;
                    if (GetTickCount() - rec->tick < ((isTemp || isCleanup) ? 40u : 250u)) continue;

                    hp = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                     PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                                     FALSE, pe.th32ProcessID);
                    if (!hp) continue;

                    Logf("found game process pid=%lu %ls", (unsigned long)pe.th32ProcessID, path);
                    if (!ModuleLoaded(pe.th32ProcessID, L"S3Hook.dll")) {
                        if (InjectDll(hp, g_hookDll)) rec->done = 1;
                    } else {
                        rec->done = 1;
                    }
                    CloseHandle(hp);
                    /* Only the real game counts as "found": the SafeDisc helper
                       exits after a few dozen ms and must not end the scan. */
                    if (rec->done && isGame) found = pe.th32ProcessID;
                    if (found) break;
                }
            } while (Process32NextW(snap, &pe));
        }
    }
    CloseHandle(snap);
    return found;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmdLine, int show)
{
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    wchar_t iniPath[MAX_PATH];
    char iniA[MAX_PATH * 2];
    char val[512];
    wchar_t cmd[1024];
    wchar_t cwd[MAX_PATH];
    int monitor = 1, scale = 0, borderless = 0, windowed = 1, logOn = 1, ss = 1;
    DWORD gamePid = 0;
    int i;
    (void)hInst; (void)hPrev; (void)show; (void)cmdLine;

    GetSelfDir();

    /* log goes next to the launcher */
    {
        char logPath[MAX_PATH * 2];
        WideCharToMultiByte(CP_ACP, 0, g_dir, -1, logPath, MAX_PATH, NULL, NULL);
        strcat(logPath, "\\Sakura3.log");
        SetEnvironmentVariableA("SAKURA3_LOG", logPath);
    }
    LogInit();

    wsprintfW(iniPath, L"%s\\Sakura3.ini", g_dir);
    WideCharToMultiByte(CP_ACP, 0, iniPath, -1, iniA, sizeof(iniA), NULL, NULL);

    if (IniGet(iniA, "display", "windowed", val, sizeof(val))) windowed = atoi(val);
    if (IniGet(iniA, "display", "monitor", val, sizeof(val))) monitor = atoi(val);
    if (IniGet(iniA, "display", "scale", val, sizeof(val))) scale = atoi(val);
    if (IniGet(iniA, "display", "borderless", val, sizeof(val))) borderless = atoi(val);
    if (IniGet(iniA, "debug", "log", val, sizeof(val))) logOn = atoi(val);
    if (IniGet(iniA, "render", "ss", val, sizeof(val))) ss = atoi(val);

    wcscpy(cwd, g_dir);
    if (IniGet(iniA, "game", "path", val, sizeof(val)) && val[0]) {
        wchar_t wval[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, val, -1, wval, MAX_PATH);
        if (wval[1] == L':' || wval[0] == L'\\')
            wcscpy(cwd, wval);
        else
            wsprintfW(cwd, L"%s\\%ls", g_dir, wval);
    }
    {
        size_t L = wcslen(cwd);
        while (L > 0 && (cwd[L-1] == L'\\' || cwd[L-1] == L'/')) cwd[--L] = 0;
    }
    {
        wchar_t exeName[MAX_PATH];
        if (IniGet(iniA, "game", "exe", val, sizeof(val)) && val[0])
            MultiByteToWideChar(CP_ACP, 0, val, -1, exeName, MAX_PATH);
        else
            wcscpy(exeName, L"Sakura3.exe");
        wsprintfW(g_gameExe, L"%s\\%ls", cwd, exeName);
    }
    {
        wchar_t full[MAX_PATH];
        if (GetFullPathNameW(g_gameExe, MAX_PATH, full, NULL)) wcscpy(g_gameExe, full);
        if (GetFullPathNameW(cwd, MAX_PATH, full, NULL)) wcscpy(cwd, full);
    }
    wsprintfW(g_hookDll, L"%s\\S3Hook.dll", g_dir);

    Logf("launcher dir: %ls", g_dir);
    Logf("game path: %ls", g_gameExe);

    if (GetFileAttributesW(g_gameExe) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(NULL, L"Sakura3.exe not found.\nCheck [game] path in Sakura3.ini",
                    L"Sakura3 Launcher", MB_ICONERROR);
        return 1;
    }
    if (GetFileAttributesW(g_hookDll) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(NULL, L"S3Hook.dll not found next to the launcher.",
                    L"Sakura3 Launcher", MB_ICONERROR);
        return 1;
    }
    {   /* a missing hdpack dir makes the hook skip its draw path and the game
           stalls on its first 2D scene; make sure the folder always exists */
        wchar_t hd[MAX_PATH];
        wchar_t gd[MAX_PATH];
        wcscpy(gd, g_gameExe);
        {   wchar_t* s = wcsrchr(gd, L'\\');
            if (s) *s = 0;
        }
        wsprintfW(hd, L"%s\\hdpack", gd);
        if (CreateDirectoryW(hd, NULL) || GetLastError() == ERROR_ALREADY_EXISTS)
            Logf("hdpack dir ok: %ls", hd);
        else
            Logf("hdpack dir create failed: %ls err=%lu", hd, (unsigned long)GetLastError());
    }
    g_gameSize = FileSize(g_gameExe);
    Logf("game exe size = %lu%08lu", (unsigned long)(g_gameSize >> 32), (unsigned long)(g_gameSize & 0xffffffff));

    {
        char num[32];
        wsprintfA(num, "%d", windowed);   SetEnvironmentVariableA("SAKURA3_WINDOWED", num);
        wsprintfA(num, "%d", monitor);    SetEnvironmentVariableA("SAKURA3_MONITOR", num);
        wsprintfA(num, "%d", scale);      SetEnvironmentVariableA("SAKURA3_SCALE", num);
        wsprintfA(num, "%d", borderless); SetEnvironmentVariableA("SAKURA3_BORDERLESS", num);
        wsprintfA(num, "%d", ss);         SetEnvironmentVariableA("SAKURA3_SS", num);
        if (!logOn) SetEnvironmentVariableA("SAKURA3_LOG", NULL);
        SetEnvironmentVariableW(L"SAKURA3_HOOK", g_hookDll);
        SetEnvironmentVariableW(L"SAKURA3_GAMEEXE", g_gameExe);
    }
    Logf("config: windowed=%d monitor=%d scale=%d borderless=%d ss=%d", windowed, monitor, scale, borderless, ss);

    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));
    wsprintfW(cmd, L"\"%s\"", g_gameExe);

    if (!CreateProcessW(g_gameExe, cmd, NULL, NULL, FALSE, 0, NULL, cwd, &si, &pi)) {
        Logf("CreateProcess failed err=%lu", (unsigned long)GetLastError());
        MessageBoxW(NULL, L"Failed to start Sakura3.exe", L"Sakura3 Launcher", MB_ICONERROR);
        return 1;
    }
    g_stubPid = pi.dwProcessId;
    Logf("stub started pid=%lu", (unsigned long)pi.dwProcessId);
    CloseHandle(pi.hThread);

    /* Get into the stub before it spawns the SafeDisc temp copy (~90 ms in).
     * The dll then hooks CreateProcessA/W and injects that child while it is
     * still suspended, so the secdrv hooks are live before the first ioctl. */
    {
        int attempt;
        for (attempt = 0; attempt < 8; attempt++) {
            HANDLE hs = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                    PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                                    FALSE, g_stubPid);
            if (hs) {
                Logf("inject into stub pid=%lu (attempt %d)", (unsigned long)g_stubPid, attempt);
                if (InjectDll(hs, g_hookDll)) { CloseHandle(hs); break; }
                CloseHandle(hs);
            } else {
                Logf("cannot open stub pid=%lu err=%lu", (unsigned long)g_stubPid,
                     (unsigned long)GetLastError());
            }
            Sleep(8);
        }
    }

    /* Keep scanning after the game shows up: SafeDisc spawns a fresh helper
       (~xxxxxx.tmp) for the relaunched process, and that one is the process
       that actually opens \\.\SecDrv. */
    {
        DWORD gameTick = 0;
        for (i = 0; i < 6000; i++) {          /* up to 30 s */
            DWORD pid = FindAndInject();
            if (pid) { gamePid = pid; gameTick = GetTickCount(); }
            if (gamePid && GetTickCount() - gameTick > 5000) break;
            Sleep(5);
        }
    }

    if (gamePid) {
        HANDLE hg = OpenProcess(SYNCHRONIZE, FALSE, gamePid);
        Logf("waiting for game pid=%lu", (unsigned long)gamePid);
        if (hg) {
            WaitForSingleObject(hg, INFINITE);
            CloseHandle(hg);
        }
    } else {
        Logf("temp copy not found, waiting on stub");
        WaitForSingleObject(pi.hProcess, 60000);
    }
    Logf("game exited");
    CloseHandle(pi.hProcess);
    return 0;
}
