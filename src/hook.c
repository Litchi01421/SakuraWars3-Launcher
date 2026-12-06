#include "common.h"
#include <intrin.h>
#include <psapi.h>
#include <d3d8.h>
#include "MinHook.h"

typedef IDirect3D8* (WINAPI *PFN_Create8)(UINT);

static PFN_Create8 g_realCreate8 = NULL;

static int  g_windowed = 1;
static int  g_monitor = 1;
static int  g_scale = 0;
static int  g_borderless = 0;

static HWND g_hwnd = NULL;
static UINT g_bbW = 640, g_bbH = 480;
static IDirect3D8* g_d3d = NULL;
static IDirect3DDevice8* g_dev = NULL;

#define VT_D3D_COUNT   16
#define VT_DEV_COUNT   97
#define VT_D3D_CREATEDEVICE 15
#define VT_DEV_RESET        14
#define VT_DEV_PRESENT      15

static void** g_origVtD3D = NULL;
static void** g_origVtDev = NULL;
static void*  g_vtD3D[VT_D3D_COUNT];
static void*  g_vtDev[VT_DEV_COUNT];

static HRESULT (STDMETHODCALLTYPE *g_origCreateDevice)(IDirect3D8*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice8**);
static HRESULT (STDMETHODCALLTYPE *g_origPresent)(IDirect3DDevice8*, const RECT*, const RECT*, HWND);
static HRESULT (STDMETHODCALLTYPE *g_origReset)(IDirect3DDevice8*, D3DPRESENT_PARAMETERS*);

static volatile LONG g_layoutDone = 0;
static int g_presentLog = 0;
static DWORD g_firstFrameTick = 0;

static HRESULT STDMETHODCALLTYPE MyCreateDevice(IDirect3D8*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice8**);
static HRESULT STDMETHODCALLTYPE MyPresent(IDirect3DDevice8*, const RECT*, const RECT*, HWND);
static HRESULT STDMETHODCALLTYPE MyReset(IDirect3DDevice8*, D3DPRESENT_PARAMETERS*);

static const char* Wa(const wchar_t* w)
{
    static char bufs[4][512];
    static int idx = 0;
    char* b = bufs[idx++ & 3];
    if (!w) return "(null)";
    WideCharToMultiByte(CP_ACP, 0, w, -1, b, 512, NULL, NULL);
    return b;
}

/* ---------------------------------------------------------------- monitors */

typedef struct {
    HMONITOR h[16];
    int n;
} MONLIST;

static BOOL CALLBACK MonEnumProc(HMONITOR h, HDC dc, LPRECT r, LPARAM lp)
{
    MONLIST* ml = (MONLIST*)lp;
    (void)dc; (void)r;
    if (ml->n < 16) ml->h[ml->n++] = h;
    return TRUE;
}

static HMONITOR PickMonitor(void)
{
    MONLIST ml;
    HMONITOR hm;
    int want;

    ZeroMemory(&ml, sizeof(ml));
    EnumDisplayMonitors(NULL, NULL, MonEnumProc, (LPARAM)&ml);
    if (ml.n == 0) return MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY);

    want = g_monitor - 1;
    if (want < 0) want = 0;
    if (want >= ml.n) want = ml.n - 1;
    hm = ml.h[want];
    return hm;
}

static void LogMonitors(void)
{
    MONLIST ml;
    int i;
    ZeroMemory(&ml, sizeof(ml));
    EnumDisplayMonitors(NULL, NULL, MonEnumProc, (LPARAM)&ml);
    Logf("monitors found: %d", ml.n);
    for (i = 0; i < ml.n; i++) {
        MONITORINFOEXA mi;
        ZeroMemory(&mi, sizeof(mi));
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoA(ml.h[i], (MONITORINFO*)&mi)) {
            Logf("  [%d] %s primary=%d work=(%ld,%ld %ldx%ld)",
                 i + 1, mi.szDevice, (mi.dwFlags & MONITORINFOF_PRIMARY) ? 1 : 0,
                 mi.rcWork.left, mi.rcWork.top,
                 mi.rcWork.right - mi.rcWork.left,
                 mi.rcWork.bottom - mi.rcWork.top);
        }
    }
}

/* ---------------------------------------------------------------- layout */

static void ApplyLayout(int force)
{
    MONITORINFO mi;
    RECT rc;
    DWORD style, ex;
    int scale, cw, ch, ww, wh, x, y;
    RECT adj;
    HMONITOR hm;

    if (!g_hwnd || !IsWindow(g_hwnd)) return;

    hm = PickMonitor();
    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoA(hm, &mi)) return;

    scale = g_scale;
    if (scale <= 0) {
        int sx = (mi.rcWork.right - mi.rcWork.left) / (int)g_bbW;
        int sy = (mi.rcWork.bottom - mi.rcWork.top) / (int)g_bbH;
        scale = sx < sy ? sx : sy;
        if (scale < 1) scale = 1;
    }
    cw = (int)g_bbW * scale;
    ch = (int)g_bbH * scale;

    if (!force && g_layoutDone) {
        GetClientRect(g_hwnd, &rc);
        if (rc.right == cw && rc.bottom == ch) return;
        if (GetTickCount() - g_firstFrameTick > 5000) return;
    }

    style = g_borderless ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    ex = GetWindowLongA(g_hwnd, GWL_EXSTYLE);
    ex &= ~(WS_EX_TOPMOST | WS_EX_TOOLWINDOW);
    ex |= WS_EX_APPWINDOW;

    SetWindowLongA(g_hwnd, GWL_STYLE, style);
    SetWindowLongA(g_hwnd, GWL_EXSTYLE, ex);

    adj.left = 0; adj.top = 0; adj.right = cw; adj.bottom = ch;
    AdjustWindowRectEx(&adj, style, FALSE, ex);
    ww = adj.right - adj.left;
    wh = adj.bottom - adj.top;
    x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - ww) / 2;
    y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - wh) / 2;

    SetWindowPos(g_hwnd, HWND_TOP, x, y, ww, wh,
                 SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
    ShowWindow(g_hwnd, SW_SHOW);
    SetForegroundWindow(g_hwnd);

    Logf("layout: style=0x%lx client=%dx%d scale=%d win=(%d,%d %dx%d) work=(%ld,%ld %ldx%ld)",
         (unsigned long)style, cw, ch, scale, x, y, ww, wh,
         mi.rcWork.left, mi.rcWork.top,
         mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top);

    InterlockedExchange(&g_layoutDone, 1);
}

/* ---------------------------------------------------------------- device */

static void ApplyWindowedParams(D3DPRESENT_PARAMETERS* p)
{
    if (!g_windowed) return;

    if (p->BackBufferWidth)  g_bbW = p->BackBufferWidth;
    if (p->BackBufferHeight) g_bbH = p->BackBufferHeight;

    p->Windowed = TRUE;
    p->FullScreen_RefreshRateInHz = 0;
    p->FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;

    if (p->SwapEffect == D3DSWAPEFFECT_FLIP) p->SwapEffect = D3DSWAPEFFECT_DISCARD;
    if (p->BackBufferCount > 1) p->BackBufferCount = 1;
    p->MultiSampleType = D3DMULTISAMPLE_NONE;

    if (p->BackBufferFormat == D3DFMT_UNKNOWN) p->BackBufferFormat = D3DFMT_X8R8G8B8;
    if (!p->hDeviceWindow) p->hDeviceWindow = g_hwnd;
}

static void HookDeviceObject(IDirect3DDevice8* dev)
{
    if (!dev || g_dev == dev) return;

    g_dev = dev;
    g_origVtDev = *(void***)dev;
    Logf("device vtbl=%08lx present=%08lx reset=%08lx", (unsigned long)g_origVtDev,
         (unsigned long)g_origVtDev[VT_DEV_PRESENT], (unsigned long)g_origVtDev[VT_DEV_RESET]);

    if (MH_CreateHook(g_origVtDev[VT_DEV_PRESENT], (void*)MyPresent, (void**)&g_origPresent) == MH_OK)
        MH_EnableHook(g_origVtDev[VT_DEV_PRESENT]);
    if (MH_CreateHook(g_origVtDev[VT_DEV_RESET], (void*)MyReset, (void**)&g_origReset) == MH_OK)
        MH_EnableHook(g_origVtDev[VT_DEV_RESET]);
    Logf("device Present/Reset hooked at %08lx", (unsigned long)dev);
}

static HRESULT STDMETHODCALLTYPE MyPresent(IDirect3DDevice8* self,
                                           const RECT* src, const RECT* dst,
                                           HWND override_)
{
    if (!g_firstFrameTick) g_firstFrameTick = GetTickCount();
    if (g_presentLog < 3) { g_presentLog++; Logf("Present #%d self=%08lx", g_presentLog, (unsigned long)self); }
    ApplyLayout(0);
    return g_origPresent(self, src, dst, override_);
}

static HRESULT STDMETHODCALLTYPE MyReset(IDirect3DDevice8* self,
                                         D3DPRESENT_PARAMETERS* pp)
{
    D3DPRESENT_PARAMETERS p;
    HRESULT hr;
    if (!pp) return g_origReset(self, pp);
    p = *pp;
    Logf("Reset: %ux%u fmt=%d windowed=%d swapeffect=%d",
         p.BackBufferWidth, p.BackBufferHeight, (int)p.BackBufferFormat,
         (int)p.Windowed, (int)p.SwapEffect);
    ApplyWindowedParams(&p);
    hr = g_origReset(self, &p);
    Logf("Reset -> 0x%08lx", (unsigned long)hr);
    if (SUCCEEDED(hr)) {
        InterlockedExchange(&g_layoutDone, 0);
        g_firstFrameTick = GetTickCount();
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE MyCreateDevice(IDirect3D8* self, UINT adapter,
                                                D3DDEVTYPE type, HWND hFocus,
                                                DWORD flags,
                                                D3DPRESENT_PARAMETERS* pp,
                                                IDirect3DDevice8** ppDev)
{
    D3DPRESENT_PARAMETERS p;
    HRESULT hr;

    Logf("CreateDevice ENTRY self=%08lx vtbl=%08lx ret=%08lx", (unsigned long)self,
         (unsigned long)(self ? *(void**)self : 0), (unsigned long)__builtin_return_address(0));
    if (!pp || IsBadReadPtr(pp, sizeof(D3DPRESENT_PARAMETERS))) {
        Logf("CreateDevice: bad params pointer %08lx -> forward as-is", (unsigned long)pp);
        return g_origCreateDevice(self, adapter, type, hFocus, flags, pp, ppDev);
    }

    p = *pp;
    Logf("CreateDevice: self=%08lx adapter=%u type=%d hwnd=%08lx flags=0x%lx bb=%ux%u fmt=%d windowed=%d swapeffect=%d msaa=%d depth=%d",
         (unsigned long)self, adapter, (int)type, (unsigned long)(hFocus ? hFocus : p.hDeviceWindow), (unsigned long)flags,
         p.BackBufferWidth, p.BackBufferHeight, (int)p.BackBufferFormat,
         (int)p.Windowed, (int)p.SwapEffect, (int)p.MultiSampleType,
         p.EnableAutoDepthStencil ? (int)p.AutoDepthStencilFormat : -1);

    if (!g_hwnd) g_hwnd = hFocus ? hFocus : p.hDeviceWindow;
    if (!p.hDeviceWindow) p.hDeviceWindow = g_hwnd;

    ApplyWindowedParams(&p);

    hr = g_origCreateDevice(self, adapter, type, hFocus, flags, &p, ppDev);
    Logf("CreateDevice -> 0x%08lx dev=%08lx", (unsigned long)hr, (unsigned long)(ppDev ? *ppDev : NULL));

    if (FAILED(hr) && g_windowed) {
        D3DPRESENT_PARAMETERS q = p;
        q.BackBufferFormat = D3DFMT_X8R8G8B8;
        q.BackBufferCount = 1;
        q.SwapEffect = D3DSWAPEFFECT_DISCARD;
        q.MultiSampleType = D3DMULTISAMPLE_NONE;
        if (q.EnableAutoDepthStencil) q.AutoDepthStencilFormat = D3DFMT_D16;
        Logf("CreateDevice retry with X8R8G8B8");
        hr = g_origCreateDevice(self, adapter, type, hFocus, flags, &q, ppDev);
        Logf("CreateDevice retry -> 0x%08lx", (unsigned long)hr);
    }

    if (SUCCEEDED(hr) && ppDev && *ppDev) {
        HookDeviceObject(*ppDev);
        g_firstFrameTick = GetTickCount();
    }
    return hr;
}

static IDirect3D8* WINAPI MyCreate8(UINT sdk)
{
    IDirect3D8* d3d = g_realCreate8(sdk);
    Logf("Direct3DCreate8(%u) -> %08lx", sdk, (unsigned long)d3d);
    if (!d3d) return NULL;

    g_d3d = d3d;
    g_origVtD3D = *(void***)d3d;
    Logf("IDirect3D8 vtbl=%08lx create=%08lx", (unsigned long)g_origVtD3D,
         (unsigned long)g_origVtD3D[VT_D3D_CREATEDEVICE]);
    if (MH_CreateHook(g_origVtD3D[VT_D3D_CREATEDEVICE], (void*)MyCreateDevice, (void**)&g_origCreateDevice) == MH_OK)
        MH_EnableHook(g_origVtD3D[VT_D3D_CREATEDEVICE]);
    Logf("IDirect3D8 CreateDevice code-hooked (%08lx)", (unsigned long)d3d);
    return d3d;
}

/* -------------------------------------------------- SafeDisc secdrv emulation
 * The SafeDisc 3.18 stub opens \\.\SecDrv and issues ioctls to it.  The driver
 * has been blacklisted since KB3086255, so we answer those requests ourselves.
 * Protocol reimplemented from RibShark/SafeDiscShim (GPL-3.0) - the request and
 * response layouts and the five command replies are fixed constants; no disc
 * data is involved and no security mechanism is bypassed.
 */

#define SECDRV_IOCTL_MAIN 0xEF002407u
#define SECDRV_IOCTL_ALT  0xCA002813u

typedef struct {
    DWORD VersionMajor, VersionMinor, VersionPatch;
    DWORD Command;
    DWORD VerificationData[0x100];
    DWORD ExtraDataSize;
    DWORD ExtraData[0x40];
} SECDRV_IN;                    /* 0x514 bytes, matches nInBufferSize */

typedef struct {
    DWORD VersionMajor, VersionMinor, VersionPatch;
    DWORD VerificationData[0x100];
    DWORD ExtraDataSize;
    DWORD ExtraData[0x80];
} SECDRV_OUT;                   /* 0x616 bytes; callers pass 0xC18 */

typedef struct {
    LONG      Status;
    ULONG_PTR Information;
} SECDRV_IOSB;

typedef VOID (NTAPI *SECDRV_APC)(PVOID, PVOID, PVOID);

static void SecdrvVerification(DWORD vd[0x100])
{
    DWORD cur = 0xf367ac7fu;
    int i;

    /* KUSER_SHARED_DATA.TickCountLow, same source the driver used */
    vd[0] = *(volatile DWORD*)0x7ffe0320;
    for (i = 3; i > 0; --i) {
        cur = 0x361962e9u - 0xd5acb1bu * cur;
        vd[i] = cur;
        vd[0] ^= cur;
    }
}

static BOOL SecdrvAnswer(LPVOID inBuf, DWORD inLen, LPVOID outBuf, DWORD outLen)
{
    SECDRV_IN*  in;
    SECDRV_OUT* out;

    if (!inBuf || !outBuf) return FALSE;
    if (inLen != sizeof(SECDRV_IN)) {
        Logf("secdrv: unexpected in-buffer size %lu", (unsigned long)inLen);
        return FALSE;
    }
    if (outLen != sizeof(SECDRV_OUT) && outLen != 0xC18) {
        Logf("secdrv: unexpected out-buffer size %lx", (unsigned long)outLen);
        return FALSE;
    }

    in  = (SECDRV_IN*)inBuf;
    out = (SECDRV_OUT*)outBuf;

    /* report the last driver version that ever shipped */
    out->VersionMajor = 4;
    out->VersionMinor = 3;
    out->VersionPatch = 86;

    switch (in->Command) {
    case 0x3c:                                          /* GetDebugRegisterInfo */
        out->ExtraDataSize = 4;
        out->ExtraData[0] = 0x400;
        break;
    case 0x3d:                                          /* GetIdtInfo */
        out->ExtraDataSize = 4;
        out->ExtraData[0] = 0x2C8;
        break;
    case 0x3e:                                          /* SetupVerification */
        out->ExtraDataSize = 4;
        out->ExtraData[0] = 0x5278d11b;
        break;
    case 0x3f:                                          /* bulk query */
        if (outLen != 0xC18 || in->ExtraData[0] > 0x60) return FALSE;
        out->ExtraDataSize = 4;
        out->ExtraData[0] = 0;
        break;
    case 0x40:
        if (outLen != 0xC18 || !in->ExtraData[0] || !in->ExtraData[1]) return FALSE;
        out->ExtraDataSize = 4;
        out->ExtraData[0] = (in->ExtraData[1] <= 0x80) ? 0x56791283u : 0x587C1284u;
        break;
    case 0x41:
        if (outLen != 0xC18 || !(in->ExtraData[0] & 0xff)) return FALSE;
        out->ExtraDataSize = 4;
        break;
    case 0x42:
        return FALSE;
    case 0x43:
        if (in->ExtraData[0] != 0x98A64100u || in->ExtraData[1] > 7 || in->ExtraData[1] == 4)
            return FALSE;
        out->ExtraDataSize = 4;
        out->ExtraData[0] = 0;
        break;
    default:
        Logf("secdrv: unhandled command %lx", (unsigned long)in->Command);
        return FALSE;
    }

    SecdrvVerification(out->VerificationData);
    return TRUE;
}

typedef HANDLE (WINAPI *PFN_CreateFileA)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES,
                                         DWORD, DWORD, HANDLE);
static PFN_CreateFileA g_origCreateFileA;

static int IsSecdrvName(const char* n)
{
    if (!n) return 0;
    return lstrcmpiA(n, "\\\\.\\Secdrv") == 0 ||
           lstrcmpiA(n, "\\\\.\\Global\\SecDrv") == 0;
}

static volatile LONG g_dbgOpen = 0;
static HANDLE WINAPI MyCreateFileA(LPCSTR name, DWORD access, DWORD share,
                                   LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                   DWORD flags, HANDLE tmpl)
{
    if (IsSecdrvName(name)) {
        /* hand back an ordinary unused handle so the game can CloseHandle it */
        HANDLE h = g_origCreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ, NULL,
                                     CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (InterlockedIncrement(&g_dbgOpen) <= 2)
            Logf("secdrv: device opened locally -> %08lx", (unsigned long)h);
        return h;
    }
    return g_origCreateFileA(name, access, share, sa, disp, flags, tmpl);
}

typedef HANDLE (WINAPI *PFN_CreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES,
                                         DWORD, DWORD, HANDLE);
static PFN_CreateFileW g_origCreateFileW;

static HANDLE WINAPI MyCreateFileW(LPCWSTR name, DWORD access, DWORD share,
                                   LPSECURITY_ATTRIBUTES sa, DWORD disp,
                                   DWORD flags, HANDLE tmpl)
{
    if (name && (lstrcmpiW(name, L"\\\\.\\Secdrv") == 0 ||
                 lstrcmpiW(name, L"\\\\.\\Global\\SecDrv") == 0)) {
        HANDLE h = g_origCreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ, NULL,
                                     CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        Logf("secdrv: \\\\.\\SecDrv opened locally (W) -> %08lx", (unsigned long)h);
        return h;
    }
    return g_origCreateFileW(name, access, share, sa, disp, flags, tmpl);
}

typedef LONG (NTAPI *PFN_NtDeviceIoControlFile)(HANDLE, HANDLE, SECDRV_APC, PVOID,
                                                SECDRV_IOSB*, ULONG, PVOID, ULONG,
                                                PVOID, ULONG);
static PFN_NtDeviceIoControlFile g_origNtDeviceIoControlFile;
static volatile LONG g_ioctlCount = 0;

static volatile LONG g_dbgNt = 0;
static LONG NTAPI MyNtDeviceIoControlFile(HANDLE file, HANDLE event, SECDRV_APC apc,
                                          PVOID ctx, SECDRV_IOSB* iosb, ULONG code,
                                          PVOID inBuf, ULONG inLen,
                                          PVOID outBuf, ULONG outLen)
{
    if (InterlockedIncrement(&g_dbgNt) <= 0)
        Logf("secdrv: NtIO seen code=%08lx", (unsigned long)code);
    if (code == SECDRV_IOCTL_MAIN) {
        LONG n = InterlockedIncrement(&g_ioctlCount);
        BOOL ok = SecdrvAnswer(inBuf, inLen, outBuf, outLen);
        if (n <= 3 || (n % 64) == 0)
            Logf("secdrv: ioctl #%ld cmd=%lx ok=%d in=%lu out=%lx",
                 (long)n, (inLen == sizeof(SECDRV_IN)) ? ((SECDRV_IN*)inBuf)->Command : 0xffffffffu,
                 (int)ok, (unsigned long)inLen, (unsigned long)outLen);
        if (ok) {
            if (iosb) { iosb->Information = outLen; iosb->Status = 0; }
            return 0;
        }
        if (iosb) iosb->Status = (LONG)0xC0000001L;
        return (LONG)0xC0000001L;
    }
    if (code == SECDRV_IOCTL_ALT) {
        if (iosb) iosb->Status = (LONG)0xC0000001L;
        return (LONG)0xC0000001L;
    }
    return g_origNtDeviceIoControlFile(file, event, apc, ctx, iosb, code,
                                       inBuf, inLen, outBuf, outLen);
}

/* kernel32!DeviceIoControl sits above ntdll and is not touched by anyone else,
 * so handling the request here keeps us independent of hook ordering. */
typedef BOOL (WINAPI *PFN_DeviceIoControl)(HANDLE, DWORD, LPVOID, DWORD, LPVOID,
                                           DWORD, LPDWORD, LPOVERLAPPED);
static PFN_DeviceIoControl g_origDeviceIoControl;

static volatile LONG g_dbgDio = 0;
static BOOL WINAPI MyDeviceIoControl(HANDLE h, DWORD code, LPVOID inBuf, DWORD inLen,
                                     LPVOID outBuf, DWORD outLen, LPDWORD ret,
                                     LPOVERLAPPED ov)
{
    if (InterlockedIncrement(&g_dbgDio) <= 0)
        Logf("secdrv: DeviceIoControl seen code=%08lx", (unsigned long)code);
    if (code == SECDRV_IOCTL_MAIN) {
        LONG n = InterlockedIncrement(&g_ioctlCount);
        BOOL ok = SecdrvAnswer(inBuf, inLen, outBuf, outLen);
        if (n <= 3 || (n % 64) == 0)
            Logf("secdrv: DeviceIoControl #%ld cmd=%lx ok=%d in=%lu out=%lx",
                 (long)n, (inLen == sizeof(SECDRV_IN)) ? ((SECDRV_IN*)inBuf)->Command : 0xffffffffu,
                 (int)ok, (unsigned long)inLen, (unsigned long)outLen);
        if (ret) *ret = ok ? outLen : 0;
        if (ok) return TRUE;
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return g_origDeviceIoControl(h, code, inBuf, inLen, outBuf, outLen, ret, ov);
}

/* ---- import table hooks ---------------------------------------------------
 * MinHook patches code pages, so it freezes every thread while enabling a hook.
 * Inside the SafeDisc stub the DRM keeps threads busy in CreateFileA and that
 * freeze deadlocks (reproduced on every run of this build). All SecDrv traffic
 * comes out of drvmgt.dll's import table, so rewriting those pointers is both
 * sufficient and free of thread suspension. */
static int PatchIatOf(HMODULE mod, const char* dllName, const char* funcName,
                      void* detour, void** origHolder)
{
    static int g_dbgPatches = 0;
    BYTE* base = (BYTE*)mod;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS* nt;
    IMAGE_DATA_DIRECTORY dir;
    IMAGE_IMPORT_DESCRIPTOR* imp;
    int hits = 0;

    if (!mod || dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
    dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return 0;

    imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress);
    for (; imp->Name; imp++) {
        const char* dll = (const char*)(base + imp->Name);
        IMAGE_THUNK_DATA* oft;
        IMAGE_THUNK_DATA* ft;
        /* dllName == NULL matches any import descriptor: the SafeDisc code
           reaches kernel32 through api-ms-win-core-* forwarders depending on
           the Windows build, so the module name is not reliable. */
        if (dllName && _stricmp(dll, dllName) != 0) continue;
        oft = (IMAGE_THUNK_DATA*)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk
                                                                 : imp->FirstThunk));
        ft  = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
        for (; oft->u1.AddressOfData; oft++, ft++) {
            IMAGE_IMPORT_BY_NAME* ibn;
            DWORD old;
            if (IMAGE_SNAP_BY_ORDINAL(oft->u1.Ordinal)) continue;
            ibn = (IMAGE_IMPORT_BY_NAME*)(base + oft->u1.AddressOfData);
            if (strcmp((const char*)ibn->Name, funcName) != 0) continue;
            if ((void*)ft->u1.Function == detour) { hits++; continue; }
            if (!VirtualProtect(&ft->u1.Function, sizeof(ULONG_PTR), PAGE_READWRITE, &old))
                continue;
            if (!*origHolder) *origHolder = (void*)ft->u1.Function;
            ft->u1.Function = (ULONG_PTR)detour;
            VirtualProtect(&ft->u1.Function, sizeof(ULONG_PTR), old, &old);
            hits++;
        }
    }
    return hits;
}

/* drvmgt.dll is SafeDisc's driver manager and the only module that talks to
 * \\.\SecDrv. ~xxxxxx.tmp helpers ship their own copy of that logic, and the
 * game exe itself opens the device once the driver manager has handed over. */
static int IsSecdrvHost(const char* moduleName)
{
    static char exeName[MAX_PATH];
    if (!exeName[0]) {
        char full[MAX_PATH];
        char* p;
        if (GetModuleFileNameA(NULL, full, sizeof(full))) {
            p = strrchr(full, '\\');
            lstrcpynA(exeName, p ? p + 1 : full, sizeof(exeName));
        }
    }
    if (_stricmp(moduleName, "drvmgt.dll") == 0) return 1;
    if (moduleName[0] == '~') return 1;
    if (exeName[0] && _stricmp(moduleName, exeName) == 0) return 1;
    return 0;
}

/* CreateProcess is patched too: the SafeDisc stub must not run its helper
 * before our dll is inside it. Defined further down. */
typedef BOOL (WINAPI *PFN_CreateProcessA)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES,
    LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION);
typedef BOOL (WINAPI *PFN_CreateProcessW)(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES,
    LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);
static PFN_CreateProcessA g_origCPA;
static PFN_CreateProcessW g_origCPW;
static BOOL WINAPI MyCreateProcessA(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES,
    BOOL, DWORD, LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION);
static BOOL WINAPI MyCreateProcessW(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES,
    BOOL, DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);

static int InstallSecdrvIat(void)
{
    HMODULE mods[192];
    DWORD need = 0, i, n;
    int total = 0;

    if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need)) return 0;
    n = need / sizeof(HMODULE);
    if (n > 192) n = 192;
    for (i = 0; i < n; i++) {
        char name[MAX_PATH];
        if (!GetModuleBaseNameA(GetCurrentProcess(), mods[i], name, sizeof(name))) continue;
        if (!IsSecdrvHost(name)) continue;
        total += PatchIatOf(mods[i], NULL, "CreateFileA",
                            (void*)MyCreateFileA, (void**)&g_origCreateFileA);
        total += PatchIatOf(mods[i], NULL, "CreateFileW",
                            (void*)MyCreateFileW, (void**)&g_origCreateFileW);
        total += PatchIatOf(mods[i], NULL, "DeviceIoControl",
                            (void*)MyDeviceIoControl, (void**)&g_origDeviceIoControl);
        total += PatchIatOf(mods[i], NULL, "NtDeviceIoControlFile",
                            (void*)MyNtDeviceIoControlFile,
                            (void**)&g_origNtDeviceIoControlFile);
        total += PatchIatOf(mods[i], NULL, "CreateProcessA",
                            (void*)MyCreateProcessA, (void**)&g_origCPA);
        total += PatchIatOf(mods[i], NULL, "CreateProcessW",
                            (void*)MyCreateProcessW, (void**)&g_origCPW);
    }
    return total;
}

/* SafeDisc loads drvmgt.dll (or a fresh ~xxxx.tmp) some time after the process
 * starts, so keep re-scanning imports for a while instead of patching once. */
static DWORD WINAPI IatWatch(LPVOID p)
{
    int i, last = -1;
    (void)p;
    for (i = 0; i < 500; i++) {              /* ~10 s */
        int n = InstallSecdrvIat();
        if (n != last) {
            Logf("secdrv: IAT slots=%d", n);
            last = n;
        }
        Sleep(20);
    }
    return 0;
}

/* ---- loader notification --------------------------------------------------
 * ~df394b.tmp (the SafeDisc decryption module) loads late and starts hammering
 * \\.\SecDrv within a few ms, so a polling rescan is not good enough. Patching
 * its imports inside the loader callback puts us ahead of its first call. */
typedef struct { USHORT Length; USHORT MaximumLength; PWSTR Buffer; } S3_US;
typedef struct {
    ULONG Flags;
    const S3_US* FullDllName;
    const S3_US* BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
} S3_LDR_DLL_DATA;

static int IsSecdrvHostW(const S3_US* us)
{
    char name[MAX_PATH];
    int i, n;
    if (!us || !us->Buffer) return 0;
    n = us->Length / sizeof(WCHAR);
    if (n <= 0 || n >= MAX_PATH) return 0;
    WideCharToMultiByte(CP_ACP, 0, us->Buffer, n, name, sizeof(name) - 1, NULL, NULL);
    name[n] = 0;
    for (i = 0; i < n; i++) if (name[i] >= 'A' && name[i] <= 'Z') name[i] += 32;
    return IsSecdrvHost(name);
}

static VOID NTAPI DllNotify(ULONG reason, const S3_LDR_DLL_DATA* data, PVOID ctx)
{
    (void)ctx;
    if (reason != 1 || !data || !data->DllBase) return;      /* 1 = loaded */
    if (!IsSecdrvHostW(data->BaseDllName)) return;
    PatchIatOf((HMODULE)data->DllBase, NULL, "CreateFileA",
               (void*)MyCreateFileA, (void**)&g_origCreateFileA);
    PatchIatOf((HMODULE)data->DllBase, NULL, "CreateFileW",
               (void*)MyCreateFileW, (void**)&g_origCreateFileW);
    PatchIatOf((HMODULE)data->DllBase, NULL, "DeviceIoControl",
               (void*)MyDeviceIoControl, (void**)&g_origDeviceIoControl);
    PatchIatOf((HMODULE)data->DllBase, NULL, "NtDeviceIoControlFile",
               (void*)MyNtDeviceIoControlFile, (void**)&g_origNtDeviceIoControlFile);
    PatchIatOf((HMODULE)data->DllBase, NULL, "CreateProcessA",
               (void*)MyCreateProcessA, (void**)&g_origCPA);
    PatchIatOf((HMODULE)data->DllBase, NULL, "CreateProcessW",
               (void*)MyCreateProcessW, (void**)&g_origCPW);
}

typedef LONG (NTAPI *PFN_LDR_REGISTER)(ULONG, PVOID, PVOID, PVOID*);
static void RegisterLoaderNotify(void)
{
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    PFN_LDR_REGISTER reg;
    void* cookie = NULL;
    if (!nt) return;
    reg = (PFN_LDR_REGISTER)GetProcAddress(nt, "LdrRegisterDllNotification");
    if (!reg) { Logf("LdrRegisterDllNotification missing"); return; }
    Logf("loader notifications: %08lx", (unsigned long)reg(0, (PVOID)DllNotify, NULL, &cookie));
}

static int IsGameExeName(void)
{
    wchar_t exe[MAX_PATH];
    wchar_t want[MAX_PATH];
    DWORD n;
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    n = GetEnvironmentVariableW(L"SAKURA3_GAMEEXE", want, MAX_PATH);
    if (n > 0) return _wcsicmp(exe, want) == 0;
    {
        wchar_t* base = wcsrchr(exe, L'\\');
        return base && _wcsicmp(base + 1, L"Sakura3.exe") == 0;
    }
}

/* SafeDisc keeps its own copy of the DeviceIoControl pointer inside
 * ~df394b.tmp, taken before our import patch lands, so imports alone cannot
 * cover the real game. Patching the kernel32 entry itself catches both. */
static void InstallSecdrvInline(void)
{
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    void* p;

    p = (void*)GetProcAddress(k32, "DeviceIoControl");
    if (p && MH_CreateHook(p, (void*)MyDeviceIoControl, (void**)&g_origDeviceIoControl) == MH_OK) {
        MH_EnableHook(p);
        Logf("inline DeviceIoControl installed");
    }
    p = (void*)GetProcAddress(nt, "NtDeviceIoControlFile");
    if (p && MH_CreateHook(p, (void*)MyNtDeviceIoControlFile,
                           (void**)&g_origNtDeviceIoControlFile) == MH_OK) {
        MH_EnableHook(p);
        Logf("inline NtDeviceIoControlFile installed");
    }
}

static int IsHelperExeName(void)
{
    wchar_t exe[MAX_PATH];
    wchar_t* base;
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    base = wcsrchr(exe, L'\\');
    return base && base[1] == L'~';
}

static void SignalReady(void){
    wchar_t name[64];
    HANDLE ev;
    wsprintfW(name, L"Local\\S3HOOK_READY_%lu", (unsigned long)GetCurrentProcessId());
    ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
    if (ev) { SetEvent(ev); CloseHandle(ev); }
}

/* -------------------------------------------------------- misc hooks */

static LONG (WINAPI *g_origChangeDisplaySettingsA)(DEVMODEA*, DWORD);
static LONG WINAPI MyChangeDisplaySettingsA(DEVMODEA* dm, DWORD flags)
{
    (void)dm; (void)flags;
    Logf("ChangeDisplaySettingsA suppressed");
    return DISP_CHANGE_SUCCESSFUL;
}

static LONG (WINAPI *g_origChangeDisplaySettingsW)(DEVMODEW*, DWORD);
static LONG WINAPI MyChangeDisplaySettingsW(DEVMODEW* dm, DWORD flags)
{
    char name[64] = "";
    (void)flags;
    if (dm) WideCharToMultiByte(CP_ACP, 0, dm->dmDeviceName, -1, name, sizeof(name), NULL, NULL);
    Logf("ChangeDisplaySettingsW suppressed (%s %lux%lu %luHz)", name,
         dm ? (unsigned long)dm->dmPelsWidth : 0,
         dm ? (unsigned long)dm->dmPelsHeight : 0,
         dm ? (unsigned long)dm->dmDisplayFrequency : 0);
    return DISP_CHANGE_SUCCESSFUL;
}

static BOOL (WINAPI *g_origClipCursor)(const RECT*);
static BOOL WINAPI MyClipCursor(const RECT* r)
{
    (void)r;
    return TRUE;
}

/* -------------------------------------------------------- child injection */

static const wchar_t* g_hookPath = NULL;
static int g_injectedPid[32];
static int g_injectedN = 0;

static int Seen(DWORD pid)
{
    int i;
    for (i = 0; i < g_injectedN; i++) if (g_injectedPid[i] == (int)pid) return 1;
    return 0;
}

static void InjectChild(HANDLE hp, DWORD pid)
{
    if (Seen(pid)) return;
    if (g_injectedN < 32) g_injectedPid[g_injectedN++] = (int)pid;
    if (!g_hookPath) return;
    Logf("child pid=%lu -> inject hook", (unsigned long)pid);
    InjectDll(hp, g_hookPath);
}

static BOOL WINAPI MyCreateProcessW(LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES pa,
    LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags, LPVOID env, LPCWSTR cwd,
    LPSTARTUPINFOW si, LPPROCESS_INFORMATION pi)
{
    DWORD f = flags | CREATE_SUSPENDED;
    BOOL r = g_origCPW(app, cmd, pa, ta, inherit, f, env, cwd, si, pi);
    if (r) {
        Logf("CreateProcessW: %ls", Wa(app ? app : (cmd ? cmd : L"")));
        InjectChild(pi->hProcess, pi->dwProcessId);
        if (!(flags & CREATE_SUSPENDED)) ResumeThread(pi->hThread);
    }
    return r;
}

static BOOL WINAPI MyCreateProcessA(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES pa,
    LPSECURITY_ATTRIBUTES ta, BOOL inherit, DWORD flags, LPVOID env, LPCSTR cwd,
    LPSTARTUPINFOA si, LPPROCESS_INFORMATION pi)
{
    DWORD f = flags | CREATE_SUSPENDED;
    BOOL r = g_origCPA(app, cmd, pa, ta, inherit, f, env, cwd, si, pi);
    if (r) {
        Logf("CreateProcessA: %s", app ? app : (cmd ? cmd : ""));
        InjectChild(pi->hProcess, pi->dwProcessId);
        if (!(flags & CREATE_SUSPENDED)) ResumeThread(pi->hThread);
    }
    return r;
}

/* -------------------------------------------------------- init */

static void TryHookD3D8(void)
{
    HMODULE h;
    void* fn;
    if (g_realCreate8) return;
    h = GetModuleHandleA("d3d8.dll");
    if (!h) return;
    fn = (void*)GetProcAddress(h, "Direct3DCreate8");
    if (!fn) return;
    if (MH_CreateHook(fn, (void*)MyCreate8, (void**)&g_realCreate8) != MH_OK) {
        Logf("MH_CreateHook(Direct3DCreate8) failed");
        return;
    }
    MH_EnableHook(fn);
    Logf("hooked Direct3DCreate8 at %08lx", (unsigned long)fn);
}

static DWORD WINAPI InitThread(LPVOID p)
{
    int i;
    char v[32];
    (void)p;

    LogInit();
    Logf("hook dll attached pid=%lu", (unsigned long)GetCurrentProcessId());

    {
        DWORD n = GetEnvironmentVariableA("SAKURA3_WINDOWED", v, sizeof(v));
        if (n) g_windowed = atoi(v);
        n = GetEnvironmentVariableA("SAKURA3_MONITOR", v, sizeof(v));
        if (n) g_monitor = atoi(v);
        n = GetEnvironmentVariableA("SAKURA3_SCALE", v, sizeof(v));
        if (n) g_scale = atoi(v);
        n = GetEnvironmentVariableA("SAKURA3_BORDERLESS", v, sizeof(v));
        if (n) g_borderless = atoi(v);
        {
            static wchar_t buf[1024];
            n = GetEnvironmentVariableW(L"SAKURA3_HOOK", buf, 1024);
            if (n) g_hookPath = buf;
        }
    }
    Logf("config windowed=%d monitor=%d scale=%d borderless=%d hookpath=%s",
         g_windowed, g_monitor, g_scale, g_borderless, g_hookPath ? Wa(g_hookPath) : "-");
    LogMonitors();

    if (MH_Initialize() != MH_OK) {
        Logf("MH_Initialize failed");
        return 0;
    }

    /* --- stage 1: secdrv emulation, live before the DRM touches the device.
     * Import-table patching, so nothing here suspends other threads. --- */
    {
        int n;
        RegisterLoaderNotify();
        n = InstallSecdrvIat();
        Logf("secdrv: IAT patched, slots=%d", n);
        CreateThread(NULL, 0, IatWatch, NULL, 0, NULL);
        if (IsGameExeName() || IsHelperExeName()) InstallSecdrvInline();
        /* Unblock the injector immediately: the helper process only lives for
           a few hundred ms and the launcher is waiting on this event. */
        SignalReady();
    }

    /* --- stage 2: window / display behaviour --- */
    {
        HMODULE k32 = GetModuleHandleA("kernel32.dll");
        HMODULE u32 = GetModuleHandleA("user32.dll");
        void* p;
        p = (void*)GetProcAddress(k32, "ChangeDisplaySettingsA");
        if (p && MH_CreateHook(p, (void*)MyChangeDisplaySettingsA, (void**)&g_origChangeDisplaySettingsA) == MH_OK) MH_EnableHook(p);
        p = (void*)GetProcAddress(k32, "ChangeDisplaySettingsW");
        if (p && MH_CreateHook(p, (void*)MyChangeDisplaySettingsW, (void**)&g_origChangeDisplaySettingsW) == MH_OK) MH_EnableHook(p);
        p = (void*)GetProcAddress(u32, "ClipCursor");
        if (p && MH_CreateHook(p, (void*)MyClipCursor, (void**)&g_origClipCursor) == MH_OK) MH_EnableHook(p);
        Logf("display hooks installed");
    }

    /* --- stage 3: only the real game needs d3d8 --- */
    if (!IsGameExeName()) {
        Logf("not the game executable, skipping d3d8 hook");
        return 0;
    }

    for (i = 0; i < 12000; i++) {
        TryHookD3D8();
        if (g_realCreate8) break;
        Sleep(1);
    }
    if (!g_realCreate8) Logf("WARNING: Direct3DCreate8 not hooked");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hi, DWORD reason, LPVOID reserved)
{
    (void)reserved; (void)hi;
    if (reason == DLL_PROCESS_ATTACH) {
        CreateThread(NULL, 0, InitThread, NULL, 0, NULL);
    }
    return TRUE;
}
