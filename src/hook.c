#include "common.h"
#include <io.h>
#include <intrin.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <d3d8.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include "MinHook.h"
static void SpAttach(HWND h);
static HANDLE g_mainThread = NULL;
static int   g_kbPulse = 0;
static BYTE  g_pulseKey = 0x1C;
static BOOL  (WINAPI* g_origGetKbState)(PBYTE);
static SHORT (WINAPI* g_origGetAsyncKeyState)(int);
static BOOL  WINAPI MyGetKbState(PBYTE);
static SHORT WINAPI MyGetAsyncKeyState(int);
static LONG   g_spLeft = 0;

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
#define VT_DEV_SETTEXTURE   61
#define VT_DEV_CREATETEXTURE 20
#define VT_DEV_DRAWPRIM     70
#define VT_DEV_DRAWPRIMUP   72
#define VT_DEV_BEGINSCENE   34
#define VT_DEV_ENDSCENE     35
#define VT_DEV_SETSTREAM    83
#define VT_DEV_SETVIEWPORT  40
#define VT_DEV_GETVIEWPORT  41
#define VT_DEV_GETBACKBUFFER 16
#define VT_DEV_CREATEIMGSURF 27
#define VT_DEV_COPYRECTS     28
#define VT_DEV_SETINDICES    85
#define VT_DEV_DRAWIDX       71
#define VT_DEV_DRAWIDXUP     73

/* ---- G1: geometric supersampling for the 2D layer ---- */
static int   g_ss = 1;              /* 1 = native 640x480, 4 = 2560x1920 */
static void* g_ssBuf = NULL;
static UINT  g_ssBufCap = 0;
static int   g_ssDrawsScaled = 0;
static int   g_grabLog = 0;
static char  g_hdDir[MAX_PATH];
static int   g_hdOn = 0;
static int   g_creatingHd = 0;

static void** g_origVtD3D = NULL;
static void** g_origVtDev = NULL;
static void*  g_vtD3D[VT_D3D_COUNT];
static void*  g_vtDev[VT_DEV_COUNT];

static HRESULT (STDMETHODCALLTYPE *g_origCreateDevice)(IDirect3D8*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice8**);
static HRESULT (STDMETHODCALLTYPE *g_origPresent)(IDirect3DDevice8*, const RECT*, const RECT*, HWND);
static HRESULT (STDMETHODCALLTYPE *g_origReset)(IDirect3DDevice8*, D3DPRESENT_PARAMETERS*);
static HRESULT (STDMETHODCALLTYPE *g_origSetTexture)(IDirect3DDevice8*, DWORD, IDirect3DBaseTexture8*);

/* ---- texture capture (asset archaeology) ---------------------------------
   The BPV1 atlas stores its tiles compressed; instead of reversing the codec
   we let the engine decompress them and grab the surface right before it is
   bound for drawing. One file per unique texture, raw pixels + a text index. */
static char  g_texEnFile[MAX_PATH];
static int   g_texEnabled = 0;
static int   g_texN = 0;
static int   g_seenN = 0;
static long  g_stCalls = 0, g_stLockFail = 0, g_stSkipType = 0, g_stFlat = 0;
static unsigned long g_lastPtr = 0;

/* every texture the game ever created, kept alive so we can snapshot it later */
static IDirect3DTexture8* g_reg[1024];
static int  g_regBatch[1024];
static int  g_regN = 0;
static long g_frame = 0;
static int  g_batch = 0;
static DWORD g_lastCreate = 0;

static int BatchOf(unsigned long ptr)
{
    int i;
    for (i = 0; i < g_regN; i++)
        if ((unsigned long)g_reg[i] == ptr) return g_regBatch[i];
    return 0;
}
static void* g_texSeen[4096];
static char  g_texDir[MAX_PATH] = {0};
static char  g_gameDir[MAX_PATH] = {0};

/* a texture whose every pixel equals the first one carries no art */
static int IsFlat(const void* bits, long pitch, UINT w, UINT h, int bpp)
{
    const unsigned char* p = (const unsigned char*)bits;
    unsigned char f[4];
    UINT x, y;
    int k;
    if (!p || pitch <= 0) return 0;
    for (k = 0; k < bpp; k++) f[k] = p[k];
    for (y = 0; y < h; y++) {
        const unsigned char* row = p + (size_t)pitch * y;
        for (x = 0; x < w * (UINT)bpp; x += bpp) {
            for (k = 0; k < bpp; k++)
                if (row[x + k] != f[k]) return 0;
        }
    }
    return 1;
}

static void InitTexDir(void)
{
    HMODULE hm = NULL;
    char path[MAX_PATH];
    char mk[MAX_PATH];
    char* p;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            (LPCSTR)(void*)&InitTexDir, &hm)) return;
    if (!GetModuleFileNameA(hm, path, MAX_PATH)) return;
    p = strrchr(path, '\\');
    if (!p) return;
    *p = 0;
    _snprintf(g_texDir, MAX_PATH, "%s\\texdump", path);
    _snprintf(g_gameDir, MAX_PATH, "%s", path);
    g_gameDir[MAX_PATH - 1] = 0;
    g_texDir[MAX_PATH - 1] = 0;
    CreateDirectoryA(g_texDir, NULL);
    _snprintf(g_texEnFile, MAX_PATH, "%s\\texdump.enable", path);
    g_texEnFile[MAX_PATH - 1] = 0;
    _snprintf(mk, MAX_PATH, "%s\\texdump.enable", path);
    mk[MAX_PATH - 1] = 0;
    g_texEnabled = (GetFileAttributesA(mk) != INVALID_FILE_ATTRIBUTES);
    _snprintf(g_hdDir, MAX_PATH, "%s\\hdpack", path);
    g_hdDir[MAX_PATH - 1] = 0;
    g_hdOn = (g_hdDir[0] && GetFileAttributesA(g_hdDir) != INVALID_FILE_ATTRIBUTES);
    Logf("texdump: enabled=%d dir=%s hdpack=%d", g_texEnabled, g_texDir, g_hdOn);
}

static void WriteRaw(const char* prefix, UINT w, UINT h, DWORD fmt, DWORD pool, long pitch, const void* bits, int batch)
{
    char path[MAX_PATH];
    FILE* f;
    _snprintf(path, MAX_PATH, "%s\\%s%03d_%ux%u_f%lu.raw", g_texDir, prefix, g_texN, w, h, (unsigned long)fmt);
    path[MAX_PATH - 1] = 0;
    f = fopen(path, "wb");
    if (f) { fwrite(bits, 1, (size_t)pitch * h, f); fclose(f); }
    _snprintf(path, MAX_PATH, "%s\\index.txt", g_texDir);
    path[MAX_PATH - 1] = 0;
    f = fopen(path, "ab");
    if (f) {
        fprintf(f, "%03d %s%ux%u fmt=%lu pool=%lu pitch=%ld ptr=%08lx batch=%d\n", g_texN, prefix, w, h,
                (unsigned long)fmt, (unsigned long)pool, pitch, g_lastPtr, batch);
        fclose(f);
    }
    g_texN++;
    if ((g_texN % 50) == 0)
        Logf("texdump: %d files, %ld flat skipped, %ld lockfail", g_texN, g_stFlat, g_stLockFail);
}

static void DumpTexture(IDirect3DDevice8* self, IDirect3DBaseTexture8* bt)
{
    IDirect3DTexture8* t;
    D3DSURFACE_DESC desc;
    IDirect3DSurface8* surf = NULL;
    D3DLOCKED_RECT lr;
    int i;

    if (!bt || g_texN >= 800) return;
    if (bt->lpVtbl->GetType(bt) != D3DRTYPE_TEXTURE) { g_stSkipType++; return; }
    for (i = 0; i < g_seenN; i++)
        if (g_texSeen[i] == (void*)bt) return;
    if (g_seenN < 4096) g_texSeen[g_seenN++] = (void*)bt;

    t = (IDirect3DTexture8*)bt;
    if (FAILED(t->lpVtbl->GetLevelDesc(t, 0, &desc))) return;
    if (desc.Width == 0 || desc.Height == 0) return;
    if (desc.Width > 2048 || desc.Height > 2048) return;

    if (FAILED(t->lpVtbl->GetSurfaceLevel(t, 0, &surf)) || !surf) return;

    if (SUCCEEDED(surf->lpVtbl->LockRect(surf, &lr, NULL, 0))) {
        if (IsFlat(lr.pBits, lr.Pitch, desc.Width, desc.Height,
                   (desc.Format == 23 || desc.Format == 25 || desc.Format == 26) ? 2 : 4)) {
            g_stFlat++;
        } else {
            g_lastPtr = (unsigned long)bt;
            WriteRaw("t", desc.Width, desc.Height, desc.Format, desc.Pool, lr.Pitch, lr.pBits, BatchOf((unsigned long)bt));
        }
        surf->lpVtbl->UnlockRect(surf);
    } else {
        /* D3DPOOL_DEFAULT is not lockable: bounce it through a system surface */
        IDirect3DSurface8* img = NULL;
        g_stLockFail++;
        if (g_stLockFail <= 3)
            Logf("texdump: lock failed %ux%u fmt=%lu pool=%lu", desc.Width, desc.Height,
                 (unsigned long)desc.Format, (unsigned long)desc.Pool);
        if (SUCCEEDED(self->lpVtbl->CreateImageSurface(self, desc.Width, desc.Height,
                                                       desc.Format, &img)) && img) {
            if (SUCCEEDED(self->lpVtbl->CopyRects(self, surf, NULL, 0, img, NULL)) &&
                SUCCEEDED(img->lpVtbl->LockRect(img, &lr, NULL, 0))) {
                if (!IsFlat(lr.pBits, lr.Pitch, desc.Width, desc.Height,
                            (desc.Format == 23 || desc.Format == 25 || desc.Format == 26) ? 2 : 4)) {
                    g_lastPtr = (unsigned long)bt;
                    WriteRaw("t", desc.Width, desc.Height, desc.Format, desc.Pool, lr.Pitch, lr.pBits, BatchOf((unsigned long)bt));
                } else
                    g_stFlat++;
                img->lpVtbl->UnlockRect(img);
            }
            img->lpVtbl->Release(img);
        }
    }
    surf->lpVtbl->Release(surf);
}

static HRESULT (STDMETHODCALLTYPE* g_origCreateTexture)(IDirect3DDevice8*, UINT, UINT, UINT,
                                                        DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture8**);
static long g_ctCalls = 0;

/* registry globals live further up, next to the texdump state */

static HRESULT STDMETHODCALLTYPE MyCreateTexture(IDirect3DDevice8* self, UINT w, UINT h, UINT levels,
                                                 DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                                                 IDirect3DTexture8** tex)
{
    HRESULT hr = g_origCreateTexture(self, w, h, levels, usage, fmt, pool, tex);
    g_ctCalls++;
    if (g_creatingHd) return hr;   /* our own HD tiles must not enter the registry */
    if (SUCCEEDED(hr) && tex && *tex && g_regN < 1024 && pool != D3DPOOL_DEFAULT) {
        DWORD now = GetTickCount();
        if (g_lastCreate == 0 || (DWORD)(now - g_lastCreate) > 50) g_batch++;
        g_lastCreate = now;
        (*tex)->lpVtbl->AddRef(*tex);
        g_regBatch[g_regN] = g_batch;
        g_reg[g_regN++] = *tex;
    }
    if (g_texEnabled && g_ctCalls <= 200 && SUCCEEDED(hr))
        Logf("CreateTexture %ux%u lv=%u fmt=%lu pool=%lu use=%08lx", w, h, levels,
             (unsigned long)fmt, (unsigned long)pool, (unsigned long)usage);
    return hr;
}

/* snapshot every live texture; triggered by the presence of texdump.snap */
static FILE* g_rec = NULL;
static int   g_recArm = 0;
static long  g_frameStart = 0;
static int   g_recSkip = 0;
static int   g_recSkipLog = 0;
static int   g_recHold = 0;
static int   g_bestDraws = 0;
static long  g_bestStart = 0;
static long  g_bestEnd = 0;
static int   g_eOk = 0, g_eFail = 0;
/* ---------------- draw census (debug) ---------------- */
static int g_censusN = 0;
static int g_censusOn = -1;

static void CensusLog(int kind, DWORD fvf, UINT pc, UINT nv)
{
    if (g_censusOn < 0) {
        char p[MAX_PATH];
        _snprintf(p, MAX_PATH, "%s\\..\\drawlog.on", g_texDir);
        p[MAX_PATH - 1] = 0;
        g_censusOn = (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES);
    }
    if (!g_censusOn || g_censusN >= 1200) return;
    g_censusN++;
    Logf("census: kind=%d fvf=%08lx pc=%u nv=%u", kind, (unsigned long)fvf, pc, nv);
}

static int   g_frameDraws = 0;
static IDirect3DBaseTexture8* g_curTex = NULL;

/* ---- HD pack: 4x replacement tiles (hdpack\<key>.raw) ---- */
typedef struct {
    unsigned long tex;
    int q0, q1, q2, q3;
    IDirect3DTexture8* hd;
    int tried;
    unsigned bytes;
    DWORD used;
} HdCache;

static HdCache* g_hdc = NULL;
static int g_hdcN = 0, g_hdcCap = 0;
static int g_hdHits = 0, g_hdMiss = 0;
static unsigned long long g_hdBytes = 0;
static unsigned long long g_hdBudget = 0;   /* set from [render] hdbudget_mb */
static DWORD g_hdClock = 0;

static unsigned int Fnv1aBytes(const void* p, size_t n)
{
    const unsigned char* b = (const unsigned char*)p;
    unsigned int h = 2166136261u;
    size_t i;
    for (i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

static IDirect3DTexture8* g_hdOwned[256];
static int g_hdOwnedN = 0;
static int g_hashWhy = 0;
static unsigned long g_hashFmt = 0;
static unsigned long g_hashPool = 0;
static unsigned int HashTexture(IDirect3DBaseTexture8* bt)
{
    IDirect3DTexture8* t = (IDirect3DTexture8*)bt;
    IDirect3DSurface8* s = NULL;
    D3DSURFACE_DESC d;
    D3DLOCKED_RECT lr;
    unsigned int h = 0;
    if (!t) { g_hashWhy = 1; return 0; }
    if (FAILED(t->lpVtbl->GetSurfaceLevel(t, 0, &s)) || !s) { g_hashWhy = 2; return 0; }
    if (FAILED(s->lpVtbl->GetDesc(s, &d))) { g_hashWhy = 3; s->lpVtbl->Release(s); return 0; }
    g_hashFmt = d.Format; g_hashPool = d.Pool;
    if (d.Pool == D3DPOOL_DEFAULT) { g_hashWhy = 4; s->lpVtbl->Release(s); return 0; }
    { int k; for (k = 0; k < g_hdOwnedN; k++) if (g_hdOwned[k] == t) { g_hashWhy = 5; s->lpVtbl->Release(s); return 0; } }
    if (FAILED(s->lpVtbl->LockRect(s, &lr, NULL, D3DLOCK_READONLY))) { g_hashWhy = 6; s->lpVtbl->Release(s); return 0; }
    g_hashWhy = 7; h = Fnv1aBytes(lr.pBits, (size_t)lr.Pitch * d.Height);
    s->lpVtbl->UnlockRect(s);
    s->lpVtbl->Release(s);
    return h;
}

static IDirect3DTexture8* LoadHdRaw(IDirect3DDevice8* dev, unsigned int key)
{
    char path[MAX_PATH];
    FILE* f;
    unsigned int hdr[2];
    IDirect3DTexture8* t = NULL;
    if (!dev || !g_hdOn) return NULL;
    _snprintf(path, MAX_PATH, "%s\\%08x.raw", g_hdDir, key);
    path[MAX_PATH - 1] = 0;
    f = fopen(path, "rb");
    if (!f) return NULL;
    if (fread(hdr, 8, 1, f) != 1 || hdr[0] == 0 || hdr[1] == 0 || hdr[0] > 4096 || hdr[1] > 4096) { fclose(f); return NULL; }
    g_creatingHd = 1;
    if (SUCCEEDED(dev->lpVtbl->CreateTexture(dev, hdr[0], hdr[1], 1, 0, D3DFMT_A8R8G8B8,
                                             D3DPOOL_MANAGED, &t)) && t) {
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(t->lpVtbl->LockRect(t, 0, &lr, NULL, 0))) {
            unsigned int y;
            if (lr.Pitch == (int)(hdr[0] * 4)) {
                if (fread(lr.pBits, (size_t)hdr[0] * 4, hdr[1], f) != hdr[1]) {
                    memset(lr.pBits, 0, (size_t)hdr[0] * 4 * hdr[1]);
                }
            } else {
                for (y = 0; y < hdr[1]; y++)
                    fread((BYTE*)lr.pBits + (size_t)y * lr.Pitch, 1, hdr[0] * 4, f);
            }
            t->lpVtbl->UnlockRect(t, 0);
        }
    }
    if (t && g_hdOwnedN < 256) g_hdOwned[g_hdOwnedN++] = t;
    g_creatingHd = 0;
    fclose(f);
    return t;
}

static void HdClearCache(void)
{
    int i;
    for (i = 0; i < g_hdcN; i++) if (g_hdc[i].hd) g_hdc[i].hd->lpVtbl->Release(g_hdc[i].hd);
    free(g_hdc);
    g_hdc = NULL;
    g_hdcN = g_hdcCap = 0;
}

/* drop the HD cache when <game>\hdreload appears (lets us swap packs without restarting) */
static void HdCheckReload(void)
{
    char mk[MAX_PATH];
    if (!g_hdDir[0]) return;
    _snprintf(mk, MAX_PATH, "%s\\..\\hdreload", g_hdDir);
    mk[MAX_PATH - 1] = 0;
    if (GetFileAttributesA(mk) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileA(mk);
    HdClearCache();
    g_hdHits = 0;
    Logf("hd: cache cleared by hdreload");
}
static unsigned long g_hdLp[256];
static DWORD g_hdLpT[256];
static int g_hdLpC[256];
static int g_hdLpN = 0;
static int g_hdSkip = 0;

/* at most one content-hash per texture per 400ms: keeps live video textures
   from being locked every frame (that stalls the movie decoder) */
static int HdRateOk(unsigned long tex)
{
    /* 256-slot hashed throttle table: a miss just recycles the slot, so a
       scene with thousands of live textures never starves the real tiles
       (the old "table full -> refuse" rule blacklisted every late texture). */
    int slot;
    DWORD now = GetTickCount();
    slot = (int)((tex >> 4) & 255);
    if (g_hdLp[slot] != tex) {
        g_hdLp[slot] = tex;
        g_hdLpT[slot] = now;
        g_hdLpC[slot] = 1;
        return 1;
    }
    if ((DWORD)(now - g_hdLpT[slot]) < 400) {
        if (g_hdLpC[slot] >= 4) { g_hdSkip++; return 0; }
        g_hdLpC[slot]++;
    } else {
        g_hdLpT[slot] = now;
        g_hdLpC[slot] = 1;
    }
    return 1;
}

/* cached texture dimensions (for the 1:1 texel:pixel test) */
static int TexWH(unsigned long tex, int* pw, int* ph)
{
    static unsigned long cTex[64];
    static int cW[64], cH[64];
    static int cN = 0;
    int i;
    IDirect3DTexture8* t = (IDirect3DTexture8*)tex;
    IDirect3DSurface8* s = NULL;
    D3DSURFACE_DESC d;
    for (i = 0; i < cN; i++) if (cTex[i] == tex) { *pw = cW[i]; *ph = cH[i]; return 1; }
    if (!t) return 0;
    if (FAILED(t->lpVtbl->GetSurfaceLevel(t, 0, &s)) || !s) return 0;
    if (FAILED(s->lpVtbl->GetDesc(s, &d))) { s->lpVtbl->Release(s); return 0; }
    s->lpVtbl->Release(s);
    cTex[cN & 63] = tex; cW[cN & 63] = (int)d.Width; cH[cN & 63] = (int)d.Height; cN++;
    *pw = (int)d.Width; *ph = (int)d.Height;
    return 1;
}

static unsigned int g_lastKey = 0;
static int g_probeLog = 0;

/* keep the HD tile set inside a VRAM budget: drop least-recently-used tiles.
   evicted entries keep tried=0 so a later draw reloads them from disk. */
static void HdEvict(unsigned need)
{
    while (g_hdBudget && (g_hdBytes + need) > g_hdBudget) {
        int i, best = -1;
        DWORD oldest = 0xffffffffu;
        for (i = 0; i < g_hdcN; i++) {
            if (g_hdc[i].hd && g_hdc[i].bytes && g_hdc[i].used < oldest) { oldest = g_hdc[i].used; best = i; }
        }
        if (best < 0) break;
        g_hdc[best].hd->lpVtbl->Release(g_hdc[best].hd);
        g_hdBytes -= g_hdc[best].bytes;
        g_hdc[best].hd = NULL;
        g_hdc[best].bytes = 0;
        g_hdc[best].tried = 0;
    }
}
static IDirect3DTexture8* HdLookup(IDirect3DDevice8* dev, unsigned long tex,
                                   float u0, float v0, float u1, float v1)
{
    int q0, q1, q2, q3, i;
    unsigned int h, key;
    HdCache* slot;
    if (!g_hdOn || !dev || !tex) return NULL;
    /* a rect covering (almost) the whole texture is a full-tile draw:
       normalise the half-texel overshoot so one pack key serves every
       full-tile use of that texture, whatever the game UV convention is. */
    if (u0 < 0.02f && v0 < 0.02f && u1 > 0.98f && v1 > 0.98f) {
        u0 = 0.0f; v0 = 0.0f; u1 = 1.0f; v1 = 1.0f;
    }
    q0 = (int)(u0 * 4096.0f + 0.5f);
    q1 = (int)(v0 * 4096.0f + 0.5f);
    q2 = (int)(u1 * 4096.0f + 0.5f);
    q3 = (int)(v1 * 4096.0f + 0.5f);
    for (i = g_hdcN - 1; i >= 0; i--) {
        if (g_hdc[i].tex == tex && g_hdc[i].q0 == q0 && g_hdc[i].q1 == q1 &&
            g_hdc[i].q2 == q2 && g_hdc[i].q3 == q3) {
            g_hdc[i].used = ++g_hdClock;
            if (g_hdc[i].tried) return g_hdc[i].hd;
            return NULL;
        }
    }
    if (!g_hdc) {
        g_hdcCap = 1024;
        g_hdc = (HdCache*)calloc(g_hdcCap, sizeof(HdCache));
        if (!g_hdc) { g_hdcCap = 0; return NULL; }
    }
    if (g_hdcN >= g_hdcCap) {
        if (g_hdcCap >= 16384) return NULL;
        g_hdcCap *= 2;
        {
            HdCache* p = (HdCache*)realloc(g_hdc, (size_t)g_hdcCap * sizeof(HdCache));
            if (!p) return NULL;
            g_hdc = p;
        }
    }
    slot = &g_hdc[g_hdcN++];
    slot->tex = tex;
    slot->q0 = q0; slot->q1 = q1; slot->q2 = q2; slot->q3 = q3;
    slot->tried = 1;
    slot->hd = NULL;

    if (!HdRateOk(tex)) return NULL;
    h = HashTexture((IDirect3DBaseTexture8*)tex);
    if (!h) { g_hdMiss++; return NULL; }
    {
        int qv[4];
        qv[0] = q0; qv[1] = q1; qv[2] = q2; qv[3] = q3;
        key = Fnv1aBytes(qv, sizeof(qv)) ^ (h * 16777619u);
    g_lastKey = key;
    }
    key &= 0x7fffffff;
    HdEvict(0);
    slot->hd = LoadHdRaw(dev, key);
    slot->used = ++g_hdClock;
    if (slot->hd) {
        D3DSURFACE_DESC hd;
        IDirect3DSurface8* hs = NULL;
        slot->bytes = 0;
        if (SUCCEEDED(slot->hd->lpVtbl->GetSurfaceLevel(slot->hd, 0, &hs)) && hs) {
            if (SUCCEEDED(hs->lpVtbl->GetDesc(hs, &hd))) slot->bytes = (unsigned)(hd.Width * hd.Height * 4);
            hs->lpVtbl->Release(hs);
        }
        g_hdBytes += slot->bytes;
    }
    if (slot->hd) {
        g_hdHits++;
        if (g_hdHits == 1) Logf("hd: first replacement bound (key=%08x tex=%08lx)", key, tex);
    } else {
        g_hdMiss++;
    }
    return slot->hd;
}

/* emit a 2D draw: scaled by g_ss, optional HD texture swap */
static UINT PrimVertexCount(D3DPRIMITIVETYPE pt, UINT pc);
static HRESULT (STDMETHODCALLTYPE* g_origDrawPrimUp)(IDirect3DDevice8*, D3DPRIMITIVETYPE, UINT, const void*, UINT);

static int g_swapLog = 0;
static HRESULT Emit2D(IDirect3DDevice8* self, D3DPRIMITIVETYPE pt, UINT pc,
                      const void* v, UINT stride, DWORD fvf, UINT uvOff)
{
    UINT nv = PrimVertexCount(pt, pc);
    size_t need = (size_t)nv * stride;
    IDirect3DTexture8* hd = NULL;
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    int remap = 0;
    UINT i;

    if (!g_ssBuf || need > g_ssBufCap || nv == 0 || nv > 8192) { g_eFail++; return E_FAIL; }

    if (g_hdOn && g_curTex && (nv == 4 || (pt == D3DPT_TRIANGLELIST && pc == 2 && nv == 6))) {
        const float* a = (const float*)((const BYTE*)v + uvOff);
        float qx0, qx1, qy0, qy1, span;
        int tw = 0, th = 0;
        qx0 = qx1 = *(const float*)((const BYTE*)v);
        qy0 = qy1 = *(const float*)((const BYTE*)v + 4);
        for (i = 1; i < nv; i++) {
            const float* pv = (const float*)((const BYTE*)v + (size_t)i * stride);
            if (pv[0] < qx0) qx0 = pv[0];
            if (pv[0] > qx1) qx1 = pv[0];
            if (pv[1] < qy0) qy0 = pv[1];
            if (pv[1] > qy1) qy1 = pv[1];
        }
        span = (qx1 - qx0) > (qy1 - qy0) ? (qx1 - qx0) : (qy1 - qy0);
        u0 = u1 = a[0]; v0 = v1 = a[1];
        for (i = 1; i < nv; i++) {
            const float* b = (const float*)((const BYTE*)v + (size_t)i * stride + uvOff);
            if (b[0] < u0) u0 = b[0];
            if (b[0] > u1) u1 = b[0];
            if (b[1] < v0) v0 = b[1];
            if (b[1] > v1) v1 = b[1];
        }
        /* substitute only when the quad maps 1 texel : 1 pixel (tile art);
           video frames and stretched quads keep the original texture */
        if (span >= 8.0f && TexWH((unsigned long)g_curTex, &tw, &th) &&
            (qx1 - qx0) <= tw + 1.0f && (qx1 - qx0) >= tw - 1.0f &&
            (qy1 - qy0) <= th + 1.0f && (qy1 - qy0) >= th - 1.0f) {
            hd = HdLookup(self, (unsigned long)g_curTex, u0, v0, u1, v1);
            if (g_hdOn && g_probeLog < 40) { g_probeLog++; Logf("probe: tex=%08lx %dx%d quad=%dx%d uv=%d,%d-%d,%d key=%08x hit=%d why=%d fmt=%lu pool=%lu", (unsigned long)g_curTex, tw, th, (int)(qx1 - qx0 + 0.5f), (int)(qy1 - qy0 + 0.5f), (int)(u0 * 1000.f), (int)(v0 * 1000.f), (int)(u1 * 1000.f), (int)(v1 * 1000.f), g_lastKey, hd ? 1 : 0, g_hashWhy, g_hashFmt, g_hashPool); }
            if (hd) remap = !((u1 - u0) > 0.9f && (v1 - v0) > 0.9f);
            if (hd) {
                g_swapLog++;
                if (g_swapLog <= 80)
                    Logf("hd swap: tex=%08lx %dx%d quad=%dx%d at %d,%d uv=%d,%d-%d,%d", (unsigned long)g_curTex, tw, th, (int)(qx1 - qx0 + 0.5f), (int)(qy1 - qy0 + 0.5f), (int)qx0, (int)qy0, (int)(u0 * 1000.f), (int)(v0 * 1000.f), (int)(u1 * 1000.f), (int)(v1 * 1000.f));
            }
        }
    }

    memcpy(g_ssBuf, v, need);
    for (i = 0; i < nv; i++) {
        BYTE* p = (BYTE*)g_ssBuf + (size_t)i * stride;
        float* f = (float*)p;
        f[0] *= (float)g_ss;
        f[1] *= (float)g_ss;
        if (hd && remap) {
            float* uv = (float*)(p + uvOff);
            if (u1 != u0) uv[0] = (uv[0] - u0) / (u1 - u0);
            if (v1 != v0) uv[1] = (uv[1] - v0) / (v1 - v0);
        }
    }
    if (hd) g_origSetTexture(self, 0, (IDirect3DBaseTexture8*)hd);
    {
        HRESULT hr = g_origDrawPrimUp(self, pt, pc, g_ssBuf, stride);
        if (hd) g_origSetTexture(self, 0, g_curTex);
        if (SUCCEEDED(hr)) g_eOk++; else g_eFail++;
        return hr;
    }
}

static UINT PrimVertexCount(D3DPRIMITIVETYPE pt, UINT pc)
{
    if (pt == D3DPT_TRIANGLELIST) return pc * 3;
    if (pt == D3DPT_TRIANGLESTRIP || pt == D3DPT_TRIANGLEFAN) return pc + 2;
    return pc;
}


/* G1: copy XYZRHW vertices with x,y multiplied by g_ss; NULL = draw unchanged */
static const void* SsScaleVertices(const void* src, UINT nv, UINT stride, DWORD fvf)
{
    UINT need, i;
    if (g_ss <= 1 || !src || !nv || !stride) return NULL;
    if (!(fvf & D3DFVF_XYZRHW)) return NULL;
    need = nv * stride;
    if (!g_ssBuf || need > g_ssBufCap) return NULL;
    memcpy(g_ssBuf, src, need);
    for (i = 0; i < nv; i++) {
        float* f = (float*)((BYTE*)g_ssBuf + (size_t)i * stride);
        f[0] *= (float)g_ss;
        f[1] *= (float)g_ss;
    }
    if (!g_ssDrawsScaled) {
        g_ssDrawsScaled = 1;
        Logf("ss: first scaled draw nv=%u stride=%u fvf=%08lx", nv, stride, (unsigned long)fvf);
    }
    return g_ssBuf;
}

/* G1: dump the whole back buffer as a 32-bit BMP (used for 2560x1920 captures) */
static void GrabBmp(IDirect3DDevice8* dev, const char* tag)
{
    IDirect3DSurface8* bb = NULL;
    IDirect3DSurface8* img = NULL;
    D3DSURFACE_DESC d;
    D3DLOCKED_RECT lr;
    char dir[MAX_PATH], path[MAX_PATH];
    static int seq = 0;

    if (!dev) return;
    if (FAILED(dev->lpVtbl->GetBackBuffer(dev, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    if (FAILED(bb->lpVtbl->GetDesc(bb, &d))) { bb->lpVtbl->Release(bb); return; }
    if (FAILED(dev->lpVtbl->CreateImageSurface(dev, d.Width, d.Height, d.Format, &img)) || !img) {
        bb->lpVtbl->Release(bb);
        return;
    }
    if (SUCCEEDED(dev->lpVtbl->CopyRects(dev, bb, NULL, 0, img, NULL)) &&
        SUCCEEDED(img->lpVtbl->LockRect(img, &lr, NULL, D3DLOCK_READONLY))) {
        _snprintf(dir, MAX_PATH, "%s\\..\\grab", g_texDir);
        dir[MAX_PATH - 1] = 0;
        CreateDirectoryA(dir, NULL);
        seq++;
        _snprintf(path, MAX_PATH, "%s\\%s_%03d_%ux%u.bmp", dir, tag, seq, d.Width, d.Height);
        path[MAX_PATH - 1] = 0;
        {
            BITMAPFILEHEADER fh;
            BITMAPINFOHEADER ih;
            FILE* f = fopen(path, "wb");
            if (f) {
                int rowbytes = (int)d.Width * 4;
                int y;
                ZeroMemory(&fh, sizeof(fh));
                ZeroMemory(&ih, sizeof(ih));
                fh.bfType = 0x4D42;
                fh.bfOffBits = sizeof(fh) + sizeof(ih);
                fh.bfSize = fh.bfOffBits + (DWORD)rowbytes * d.Height;
                ih.biSize = sizeof(ih);
                ih.biWidth = (LONG)d.Width;
                ih.biHeight = (LONG)d.Height;
                ih.biPlanes = 1;
                ih.biBitCount = 32;
                ih.biCompression = BI_RGB;
                ih.biSizeImage = (DWORD)rowbytes * d.Height;
                fwrite(&fh, sizeof(fh), 1, f);
                fwrite(&ih, sizeof(ih), 1, f);
                for (y = (int)d.Height - 1; y >= 0; y--)
                    fwrite((BYTE*)lr.pBits + (size_t)y * lr.Pitch, 1, rowbytes, f);
                fclose(f);
                Logf("grab: %s %ux%u pitch=%ld", path, d.Width, d.Height, lr.Pitch);
            }
        }
        img->lpVtbl->UnlockRect(img);
    }
    img->lpVtbl->Release(img);
    bb->lpVtbl->Release(bb);
}

static void CheckGrab(IDirect3DDevice8* dev)
{
    char mk[MAX_PATH];
    DWORD tick;
    if (!g_texEnabled) return;
    _snprintf(mk, MAX_PATH, "%s\\..\\grab.once", g_texDir);
    mk[MAX_PATH - 1] = 0;
    if (GetFileAttributesA(mk) != INVALID_FILE_ATTRIBUTES) {
        DeleteFileA(mk);
        GrabBmp(dev, "once");
        return;
    }
    _snprintf(mk, MAX_PATH, "%s\\..\\grab.live", g_texDir);
    mk[MAX_PATH - 1] = 0;
    if (GetFileAttributesA(mk) != INVALID_FILE_ATTRIBUTES) {
        tick = GetTickCount();
        if (tick - g_grabLog > 1000) {
            g_grabLog = tick;
            GrabBmp(dev, "live");
        }
    }
}

static void FvfOffsets(DWORD fvf, UINT* posOff, UINT* texOff, UINT* texCount)
{
    UINT o = 0;
    *posOff = 0;
    if (fvf & D3DFVF_XYZRHW) o += 16; else if (fvf & D3DFVF_XYZ) o += 12;
    if (fvf & D3DFVF_NORMAL) o += 12;
    if (fvf & D3DFVF_PSIZE) o += 4;
    if (fvf & D3DFVF_DIFFUSE) o += 4;
    if (fvf & D3DFVF_SPECULAR) o += 4;
    *texOff = o;
    *texCount = (fvf >> 8) & 0xF;
}

static void RecDrawUp(DWORD primType, UINT primCount, const void* vb, UINT stride, DWORD fvf)
{
    UINT posOff, texOff, texCount, nv, i;
    const unsigned char* p = (const unsigned char*)vb;
    if (!g_rec || !g_recArm || !p) return;
    g_frameDraws++;
    FvfOffsets(fvf, &posOff, &texOff, &texCount);
    nv = (primType == D3DPT_TRIANGLELIST) ? primCount * 3
       : (primType == D3DPT_TRIANGLESTRIP || primType == D3DPT_TRIANGLEFAN) ? primCount + 2 : primCount;
    if (nv > 4096) nv = 4096;
    fprintf(g_rec, "UP %lu %u %u %08lx %08lx %u %u %u\n", (unsigned long)primType, primCount,
            stride, (unsigned long)fvf, (unsigned long)g_curTex, nv, posOff, texOff);
    for (i = 0; i < nv; i++) {
        const unsigned char* v = p + (size_t)stride * i;
        float x = 0, y = 0, u = 0, vv = 0;
        memcpy(&x, v + posOff, 4);
        memcpy(&y, v + posOff + 4, 4);
        if (texCount > 0) { memcpy(&u, v + texOff, 4); memcpy(&vv, v + texOff + 4, 4); }
        fprintf(g_rec, "V %.2f %.2f %.6f %.6f\n", x, y, u, vv);
    }
    fprintf(g_rec, "E\n");
}

static void RecCheckArm(void)
{
    char mk[MAX_PATH], f[MAX_PATH];
    _snprintf(mk, MAX_PATH, "%s\\..\\texdump.rec", g_texDir);
    mk[MAX_PATH - 1] = 0;
    if (GetFileAttributesA(mk) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileA(mk);
    CreateDirectoryA(g_texDir, NULL);
    if (g_rec) { fclose(g_rec); g_rec = NULL; }
    _snprintf(f, MAX_PATH, "%s\\draws.txt", g_texDir);
    f[MAX_PATH - 1] = 0;
    g_rec = fopen(f, "ab");
    if (!g_rec) return;
    g_frameStart = ftell(g_rec);
    if (g_frameStart < 0) g_frameStart = 0;
    g_frameDraws = 0;
    {
        char sk[MAX_PATH];
        FILE* fs;
        _snprintf(sk, MAX_PATH, "%s\\..\\texdump.hold", g_texDir);
        sk[MAX_PATH - 1] = 0;
        g_recHold = 0;
        fs = fopen(sk, "rb");
        if (fs) { if (fscanf(fs, "%d", &g_recHold) != 1) g_recHold = 0; fclose(fs); DeleteFileA(sk); }
        if (g_recHold < 0) g_recHold = 0;
        if (g_recHold > 600) g_recHold = 600;
        g_bestDraws = 0; g_bestStart = 0; g_bestEnd = 0;
    }
    g_recArm = 1;
    Logf("rec: armed (hold=%d)", g_recHold);
}

static void SnapshotAll(IDirect3DDevice8* self)
{
    int i;
    IDirect3DSurface8* surf = NULL;
    D3DLOCKED_RECT lr;
    D3DSURFACE_DESC desc;
    int taken = 0;

    Logf("texdump: snapshot of %d registered textures", g_regN);
    for (i = 0; i < g_regN; i++) {
        IDirect3DTexture8* t = g_reg[i];
        if (!t) continue;
        if (FAILED(t->lpVtbl->GetLevelDesc(t, 0, &desc))) continue;
        if (desc.Width == 0 || desc.Height == 0 || desc.Width > 2048 || desc.Height > 2048) continue;
        if (FAILED(t->lpVtbl->GetSurfaceLevel(t, 0, &surf)) || !surf) continue;
        if (SUCCEEDED(surf->lpVtbl->LockRect(surf, &lr, NULL, 0))) {
            if (!IsFlat(lr.pBits, lr.Pitch, desc.Width, desc.Height,
                        (desc.Format == 23 || desc.Format == 25 || desc.Format == 26) ? 2 : 4))
                { g_lastPtr = (unsigned long)t; WriteRaw("s", desc.Width, desc.Height, desc.Format, desc.Pool, lr.Pitch, lr.pBits, BatchOf((unsigned long)t)); taken++; }
            surf->lpVtbl->UnlockRect(surf);
        } else {
            IDirect3DSurface8* img = NULL;
            g_stLockFail++;
            if (SUCCEEDED(self->lpVtbl->CreateImageSurface(self, desc.Width, desc.Height,
                                                           desc.Format, &img)) && img) {
                if (SUCCEEDED(self->lpVtbl->CopyRects(self, surf, NULL, 0, img, NULL)) &&
                    SUCCEEDED(img->lpVtbl->LockRect(img, &lr, NULL, 0))) {
                    if (!IsFlat(lr.pBits, lr.Pitch, desc.Width, desc.Height,
                                (desc.Format == 23 || desc.Format == 25 || desc.Format == 26) ? 2 : 4))
                        { g_lastPtr = (unsigned long)t; WriteRaw("s", desc.Width, desc.Height, desc.Format, desc.Pool, lr.Pitch, lr.pBits, BatchOf((unsigned long)t)); taken++; }
                    img->lpVtbl->UnlockRect(img);
                }
                img->lpVtbl->Release(img);
            }
        }
        surf->lpVtbl->Release(surf);
        surf = NULL;
    }
    Logf("texdump: snapshot wrote %d textures", taken);
}

static void CheckSnap(IDirect3DDevice8* self)
{
    char mk[MAX_PATH];
    _snprintf(mk, MAX_PATH, "%s\\..\\texdump.snap", g_texDir);
    mk[MAX_PATH - 1] = 0;
    if (GetFileAttributesA(mk) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileA(mk);
    SnapshotAll(self);
}

static HRESULT STDMETHODCALLTYPE MySetTexture(IDirect3DDevice8* self, DWORD stage,
                                              IDirect3DBaseTexture8* tex)
{
    HRESULT hr = g_origSetTexture(self, stage, tex);
    g_stCalls++;
    if (stage == 0) g_curTex = tex;
    if (g_stCalls == 1) Logf("SetTexture hook is live (stage=%lu tex=%08lx)", (unsigned long)stage, (unsigned long)tex);
    if (g_texEnabled && stage == 0) DumpTexture(self, tex);
    return hr;
}

/* ---- draw recorder: one armed frame per texdump.rec marker ---- */
static HRESULT (STDMETHODCALLTYPE* g_origBeginScene)(IDirect3DDevice8*);
static HRESULT (STDMETHODCALLTYPE* g_origEndScene)(IDirect3DDevice8*);
static HRESULT (STDMETHODCALLTYPE* g_origDrawPrim)(IDirect3DDevice8*, D3DPRIMITIVETYPE, UINT, UINT);
static HRESULT (STDMETHODCALLTYPE* g_origDrawPrimUp)(IDirect3DDevice8*, D3DPRIMITIVETYPE, UINT, const void*, UINT);

static void KeepBestFrame(void)
{
    long len;
    char* buf;
    if (!g_rec || g_bestDraws <= 0 || g_bestEnd <= g_bestStart) return;
    len = g_bestEnd - g_bestStart;
    buf = (char*)malloc((size_t)len);
    if (!buf) return;
    fflush(g_rec);
    fseek(g_rec, g_bestStart, SEEK_SET);
    if (fread(buf, 1, (size_t)len, g_rec) != (size_t)len) { free(buf); return; }
    fseek(g_rec, g_bestStart, SEEK_SET);
    fwrite(buf, 1, (size_t)len, g_rec);
    fflush(g_rec);
    _chsize(_fileno(g_rec), g_bestStart + len);
    fseek(g_rec, g_bestStart + len, SEEK_SET);
    free(buf);
}

static HRESULT STDMETHODCALLTYPE MyBeginScene(IDirect3DDevice8* self)
{
    if (!g_recArm) RecCheckArm();
    if (g_recArm && g_rec) fprintf(g_rec, "FRAME_BEGIN\n");
    return g_origBeginScene(self);
}

static HRESULT STDMETHODCALLTYPE MyEndScene(IDirect3DDevice8* self)
{
    HRESULT hr = g_origEndScene(self);
    if (g_recArm && g_rec) {
        long end = ftell(g_rec);
        int keep = (g_frameDraws > 0 && g_frameDraws > g_bestDraws);
        if (g_recHold > 0) {
            /* collect window: keep only the richest frame seen */
            if (keep) {
                fprintf(g_rec, "FRAME_END\n");
                fflush(g_rec);
                g_bestDraws = g_frameDraws;
                g_bestStart = g_frameStart;
                g_bestEnd = ftell(g_rec);
            } else {
                fflush(g_rec);
                _chsize(_fileno(g_rec), g_frameStart);
                fseek(g_rec, g_frameStart, SEEK_SET);
            }
            g_recHold--;
            g_frameDraws = 0;
            g_frameStart = ftell(g_rec);
            if (g_recHold == 0) {
                KeepBestFrame();
                g_recArm = 0;
                Logf("rec: hold done, best=%d draws", g_bestDraws);
            }
        } else if (g_frameDraws < 1) {
            /* nothing worth keeping (static screen, no redraw): roll back, stay armed */
            fflush(g_rec);
            _chsize(_fileno(g_rec), g_frameStart);
            fseek(g_rec, g_frameStart, SEEK_SET);
            g_frameDraws = 0;
        } else {
            fprintf(g_rec, "FRAME_END\n");
            fflush(g_rec);
            g_recArm = 0;
            Logf("rec: frame captured (%d draws)", g_frameDraws);
        }
        (void)end;
    }
    return hr;
}

static HRESULT STDMETHODCALLTYPE MyDrawPrimitiveUp(IDirect3DDevice8* self, D3DPRIMITIVETYPE pt,
                                                   UINT pc, const void* vb, UINT stride)
{
    if (g_recArm || g_censusOn != 0) { DWORD f_ = 0; self->lpVtbl->GetVertexShader(self, &f_); CensusLog(2, f_, pc, PrimVertexCount(pt, pc)); }
    if (g_recArm) {
        DWORD fvf = 0;
        self->lpVtbl->GetVertexShader(self, &fvf);
        RecDrawUp((DWORD)pt, pc, vb, stride, fvf);
    }
    if (g_hdOn || g_ss > 1) {
        DWORD fvf2 = 0;
        UINT posOff, uvOff, texCount;
        self->lpVtbl->GetVertexShader(self, &fvf2);
        if ((fvf2 & D3DFVF_XYZRHW) && vb) {
            HRESULT hr2;
            FvfOffsets(fvf2, &posOff, &uvOff, &texCount);
            hr2 = Emit2D(self, pt, pc, vb, stride, fvf2, uvOff);
            if (SUCCEEDED(hr2)) return hr2;
        }
    }
    return g_origDrawPrimUp(self, pt, pc, vb, stride);
}

static HRESULT (STDMETHODCALLTYPE* g_origSetStream)(IDirect3DDevice8*, UINT, IDirect3DVertexBuffer8*, UINT);
static IDirect3DVertexBuffer8* g_vb0 = NULL;
static UINT g_vb0Stride = 0;

static HRESULT STDMETHODCALLTYPE MySetStreamSource(IDirect3DDevice8* self, UINT stream,
                                                   IDirect3DVertexBuffer8* vb, UINT stride)
{
    if (stream == 0) { g_vb0 = vb; g_vb0Stride = stride; }
    return g_origSetStream(self, stream, vb, stride);
}

static HRESULT (STDMETHODCALLTYPE* g_origSetViewport)(IDirect3DDevice8*, const D3DVIEWPORT8*);


/* ---------------- indexed 2D draws (menus / battles) ---------------- */
static IDirect3DIndexBuffer8* g_ib = NULL;
static UINT  g_ibBase = 0;
static void* g_gather = NULL;
static UINT  g_gatherCap = 0;
static int   g_idxLog = 0;
static int   g_idxDraws = 0;

static HRESULT (STDMETHODCALLTYPE* g_origSetIndices)(IDirect3DDevice8*, IDirect3DIndexBuffer8*, UINT);
static HRESULT (STDMETHODCALLTYPE* g_origDrawIndexed)(IDirect3DDevice8*, D3DPRIMITIVETYPE, UINT, UINT, UINT, UINT);
static HRESULT (STDMETHODCALLTYPE* g_origDrawIndexedUp)(IDirect3DDevice8*, D3DPRIMITIVETYPE, UINT, UINT, UINT,
                                                        const void*, D3DFORMAT, const void*, UINT);

static HRESULT STDMETHODCALLTYPE MySetIndices(IDirect3DDevice8* self, IDirect3DIndexBuffer8* ib, UINT base)
{
    g_ib = ib;
    g_ibBase = base;
    return g_origSetIndices(self, ib, base);
}

/* gather the indexed vertices into a linear array; returns vertex count or 0 */
static UINT GatherIndexed(const void* idxData, D3DFORMAT idxFmt, UINT startIndex,
                          UINT primCount, D3DPRIMITIVETYPE pt, UINT minVertex,
                          const void* vbData, UINT numVerts, UINT stride)
{
    UINT ic = PrimVertexCount(pt, primCount);
    UINT i;
    if (!g_gather || (size_t)ic * stride > g_gatherCap) return 0;
    for (i = 0; i < ic; i++) {
        UINT vi;
        if (idxFmt == D3DFMT_INDEX32) vi = ((const unsigned int*)idxData)[startIndex + i];
        else vi = ((const unsigned short*)idxData)[startIndex + i];
        if (vi >= numVerts) return 0;
        memcpy((BYTE*)g_gather + (size_t)i * stride, (const BYTE*)vbData + (size_t)vi * stride, stride);
    }
    (void)minVertex;
    return ic;
}

static HRESULT STDMETHODCALLTYPE MyDrawIndexed(IDirect3DDevice8* self, D3DPRIMITIVETYPE pt,
                                               UINT minIndex, UINT numVerts, UINT startIndex, UINT primCount)
{
    DWORD fvf = 0;
    { static DWORD f_ = 0; if (g_censusOn != 0) { self->lpVtbl->GetVertexShader(self, &f_); } CensusLog(3, f_, primCount, PrimVertexCount(pt, primCount)); }
    self->lpVtbl->GetVertexShader(self, &fvf);
    if (g_texEnabled && !g_idxLog) {
        g_idxLog = 1;
        Logf("indexed draw: pt=%lu min=%u nv=%u start=%u pc=%u fvf=%08lx vb=%08lx ib=%08lx stride=%u",
             (unsigned long)pt, minIndex, numVerts, startIndex, primCount, (unsigned long)fvf,
             (unsigned long)g_vb0, (unsigned long)g_ib, g_vb0Stride);
    }
    if ((g_ss > 1 || g_hdOn) && g_vb0 && g_ib && g_vb0Stride && (fvf & D3DFVF_XYZRHW)) {
        UINT ic = PrimVertexCount(pt, primCount);
        void* idxData = NULL;
        void* vbData = NULL;
        if (ic && ic <= 4096 &&
            SUCCEEDED(g_ib->lpVtbl->Lock(g_ib, startIndex * 2, ic * 2, (BYTE**)&idxData, D3DLOCK_READONLY)) && idxData) {
            if (SUCCEEDED(g_vb0->lpVtbl->Lock(g_vb0, (g_ibBase + minIndex) * g_vb0Stride,
                                              numVerts * g_vb0Stride, (BYTE**)&vbData, D3DLOCK_READONLY)) && vbData) {
                UINT got = GatherIndexed(idxData, D3DFMT_INDEX16, 0, primCount, pt, minIndex, vbData, numVerts, g_vb0Stride);
                HRESULT hr2 = E_FAIL;
                if (got) {
                    UINT posOff, uvOff, texCount;
                    FvfOffsets(fvf, &posOff, &uvOff, &texCount);
                    if (g_rec && g_recArm) RecDrawUp((DWORD)pt, primCount, g_gather, g_vb0Stride, fvf);
                    hr2 = Emit2D(self, pt, primCount, g_gather, g_vb0Stride, fvf, uvOff);
                }
                g_vb0->lpVtbl->Unlock(g_vb0);
                g_ib->lpVtbl->Unlock(g_ib);
                if (got) {
                    g_idxDraws++;
                    if (SUCCEEDED(hr2)) return hr2;
                }
            } else {
                g_ib->lpVtbl->Unlock(g_ib);
            }
        }
    }
    return g_origDrawIndexed(self, pt, minIndex, numVerts, startIndex, primCount);
}

static HRESULT STDMETHODCALLTYPE MyDrawIndexedUp(IDirect3DDevice8* self, D3DPRIMITIVETYPE pt,
                                                 UINT minVertex, UINT numVerts, UINT primCount,
                                                 const void* idxData, D3DFORMAT idxFmt,
                                                 const void* vbData, UINT stride)
{
    DWORD fvf = 0;
    { static DWORD f_ = 0; if (g_censusOn != 0) { self->lpVtbl->GetVertexShader(self, &f_); } CensusLog(4, f_, primCount, PrimVertexCount(pt, primCount)); }
    self->lpVtbl->GetVertexShader(self, &fvf);
    if ((g_ss > 1 || g_hdOn) && vbData && idxData && stride && (fvf & D3DFVF_XYZRHW)) {
        UINT got = GatherIndexed(idxData, idxFmt, 0, primCount, pt, minVertex, vbData, numVerts, stride);
        if (got) {
            UINT posOff, uvOff, texCount;
            HRESULT hr2;
            FvfOffsets(fvf, &posOff, &uvOff, &texCount);
            hr2 = Emit2D(self, pt, primCount, g_gather, stride, fvf, uvOff);
            if (SUCCEEDED(hr2)) return hr2;
        }
    }
    return g_origDrawIndexedUp(self, pt, minVertex, numVerts, primCount, idxData, idxFmt, vbData, stride);
}

static HRESULT STDMETHODCALLTYPE MySetViewport(IDirect3DDevice8* self, const D3DVIEWPORT8* vp)
{
    if (g_ss > 1 && vp && vp->Width && vp->Height && vp->Width <= 640 && vp->Height <= 480) {
        D3DVIEWPORT8 v = *vp;
        v.X *= (DWORD)g_ss;
        v.Y *= (DWORD)g_ss;
        v.Width *= (DWORD)g_ss;
        v.Height *= (DWORD)g_ss;
        return g_origSetViewport(self, &v);
    }
    return g_origSetViewport(self, vp);
}

static HRESULT STDMETHODCALLTYPE MyDrawPrimitive(IDirect3DDevice8* self, D3DPRIMITIVETYPE pt,
                                                 UINT svb, UINT pc)
{
    DWORD fvf = 0;
    UINT nv = PrimVertexCount(pt, pc);
    void* data = NULL;

    if (!nv || nv > 8192) return g_origDrawPrim(self, pt, svb, pc);
    self->lpVtbl->GetVertexShader(self, &fvf);

    /* G1/G2: 2D path -> re-emit as DrawPrimitiveUP with scaled positions + HD tiles */
    if ((g_ss > 1 || g_hdOn) && g_vb0 && (fvf & D3DFVF_XYZRHW) && g_vb0Stride) {
        if (SUCCEEDED(g_vb0->lpVtbl->Lock(g_vb0, svb * g_vb0Stride, nv * g_vb0Stride,
                                          (BYTE**)&data, D3DLOCK_READONLY)) && data) {
            HRESULT hr2 = E_FAIL;
            if (g_rec && g_recArm) {
                fprintf(g_rec, "DP %lu %u %u %08lx %08lx %u\n", (unsigned long)pt, svb, pc,
                        (unsigned long)fvf, (unsigned long)g_curTex, nv);
                RecDrawUp((DWORD)pt, pc, data, g_vb0Stride, fvf);
            }
            {
                UINT posOff, uvOff, texCount;
                FvfOffsets(fvf, &posOff, &uvOff, &texCount);
                hr2 = Emit2D(self, pt, pc, data, g_vb0Stride, fvf, uvOff);
            }
            g_vb0->lpVtbl->Unlock(g_vb0);
            if (SUCCEEDED(hr2)) return hr2;
        }
    }

    if (g_rec && g_recArm && g_vb0) {
        if (SUCCEEDED(g_vb0->lpVtbl->Lock(g_vb0, svb * g_vb0Stride,
                                          nv * g_vb0Stride, (BYTE**)&data, D3DLOCK_READONLY)) && data) {
            fprintf(g_rec, "DP %lu %u %u %08lx %08lx %u\n", (unsigned long)pt, svb, pc,
                    (unsigned long)fvf, (unsigned long)g_curTex, nv);
            RecDrawUp((DWORD)pt, pc, data, g_vb0Stride, fvf);
            g_vb0->lpVtbl->Unlock(g_vb0);
        }
    }
    return g_origDrawPrim(self, pt, svb, pc);
}

static volatile LONG g_layoutDone = 0;
static int g_presentLog = 0;
static DWORD g_firstFrameTick = 0;

static HRESULT STDMETHODCALLTYPE MyCreateDevice(IDirect3D8*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice8**);

/* ================= DirectInput auto-driver =================
   Keyboard input injected via keybd_event never reaches a DirectInput8 device
   that was acquired exclusively, which is why the game ignored every synthetic
   key press. Instead we borrow dinput8's own IDirectInputDevice8 vtable (each
   class has exactly one) and rewrite the 256-byte keyboard state the game reads
   every frame. The plan comes from <game>\drive.txt:

       # key=scancode, hold=ms, gap=ms
       key=1C hold=120 gap=1500      ; Enter
       gap=180000                    ; wait 3 min (the OP movie)
       key=1C hold=120 gap=2000
*/
typedef HRESULT (WINAPI *DInput8Create_t)(HINSTANCE, DWORD, const void*, void**, void*);
static HRESULT (STDMETHODCALLTYPE *g_origGetDevState)(void*, DWORD, void*);
static HRESULT (STDMETHODCALLTYPE *g_origGetDevData)(void*, DWORD, void*, DWORD*, DWORD);
static HRESULT (STDMETHODCALLTYPE *g_origGetDevStateW)(void*, DWORD, void*);
static HRESULT (STDMETHODCALLTYPE *g_origGetDevDataW)(void*, DWORD, void*, DWORD*, DWORD);
static int g_pollKb = 0, g_pollMouse = 0, g_pollData = 0;
static int g_pollKbState = 0, g_pollAsync = 0;
typedef struct { BYTE key, down; DWORD t; } EvRec;
static EvRec g_ev[32];
static int   g_evN = 0;

typedef struct { int key, hold, gap; } DriveStep;
static DriveStep g_drive[128];
static int  g_driveN = 0, g_driveIdx = 0, g_driveLoop = 0, g_driveArmed = 0, g_drivePhase = 0;
static volatile LONG g_driveReady = 1;
static DWORD g_driveT = 0;
static int  g_driveLog = 0;
static BYTE g_pulseVk = 0;
static int  g_btnPulse = 0;

static void DriveClickCenter(void)
{
    RECT rc;
    POINT pt;
    if (!g_hwnd) return;
    if (!GetClientRect(g_hwnd, &rc)) return;
    pt.x = (rc.right - rc.left) / 2;
    pt.y = (rc.bottom - rc.top) / 2;
    ClientToScreen(g_hwnd, &pt);
    SetCursorPos(pt.x, pt.y);
}

static void DriveLoad(void)
{
    char path[MAX_PATH], line[256];
    FILE* f;
    g_driveReady = 0; g_driveN = 0; g_driveIdx = 0; g_driveLoop = 0; g_drivePhase = 0;
    { FILE* sp_ = fopen("D:\\Sakura3green-test\\Sakura3green\\sp.on", "r"); if (sp_) { fclose(sp_); g_spLeft = 30; } }
    _snprintf(path, MAX_PATH, "%s\\drive.txt", g_gameDir);
    path[MAX_PATH - 1] = 0;
    f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f) && g_driveN < 128) {
        char* s = line;
        int key = -1, hold = 80, gap = 500;
        if (strstr(line, "loop=1")) { g_driveLoop = 1; continue; }
        if (line[0] == '#' || line[0] == ';' || line[0] == '\n' || line[0] == '\r') continue;
        {
            char* k = strstr(s, "key=");
            char* h = strstr(s, "hold=");
            char* gg = strstr(s, "gap=");
            if (k) key = (int)strtol(k + 4, NULL, 16);
            if (h) hold = atoi(h + 5);
            if (gg) gap = atoi(gg + 4);
        }
        if (key < 0 && !strstr(line, "gap=")) continue;
        g_drive[g_driveN].key = key;
        g_drive[g_driveN].hold = hold;
        g_drive[g_driveN].gap = gap;
        g_driveN++;
    }
    fclose(f);
    g_driveArmed = g_driveN > 0;
    g_driveT = GetTickCount();
    g_drivePhase = 0;
    Logf("drive: %d steps loaded (loop=%d)", g_driveN, g_driveLoop);
    g_driveReady = 1;
}

static DWORD WINAPI DriveReloadThread(LPVOID p)
{
    (void)p;
    for (;;) {
        char path[MAX_PATH];
        FILE* f;
        Sleep(500);
        _snprintf(path, MAX_PATH, "%s\\drive.reload", g_gameDir);
        path[MAX_PATH - 1] = 0;
        f = fopen(path, "r");
        if (!f) continue;
        fclose(f);
        DeleteFileA(path);
        DriveLoad();
        Logf("drive: hot reload done steps=%d", g_driveN);
    }
    return 0;
}

/* called from the GetDeviceState detour for every keyboard poll */
static void DriveTick(BYTE* kb)
{
    DWORD now;
    if (!g_driveArmed || !kb || !g_driveReady) return;
    now = GetTickCount();
    if (g_driveIdx >= g_driveN) {
        if (!g_driveLoop) { g_driveArmed = 0; return; }
        g_driveIdx = 0; g_driveT = now; g_drivePhase = 0;
    }
    {
        DriveStep* s = &g_drive[g_driveIdx];
        if (g_drivePhase == 0) {                       /* waiting out the gap */
            if ((DWORD)(now - g_driveT) >= (DWORD)s->gap) {
                g_driveT = now; g_drivePhase = 1;
                if (s->key >= 0 && s->key < 256) {
                    kb[s->key] = (BYTE)(0x80 | (kb[s->key] & 0x7f));
                }
                if (g_driveLog < 60) { g_driveLog++; Logf("drive: step %d key=%02x hold=%d", g_driveIdx, s->key, s->hold); }
                    if (s->key >= 0 && s->key < 256) { if (g_evN < 32) { g_ev[g_evN].key = (BYTE)s->key; g_ev[g_evN].down = 0x80; g_ev[g_evN].t = now; g_evN++; } g_kbPulse = 1; g_pulseKey = (BYTE)s->key; }
                /* postmsg disabled: DInput path is authoritative */
            }
        } else {                                       /* holding */
                if (s->key == 0x100) { g_btnPulse = 1; g_kbPulse = 0; } else if (s->key == 0x200) { DriveClickCenter(); g_btnPulse = 1; g_kbPulse = 0; } else if (s->key >= 0 && s->key < 256) { kb[s->key] = (BYTE)(0x80 | (kb[s->key] & 0x7f)); g_pulseVk = (BYTE)MapVirtualKeyA((UINT)s->key, MAPVK_VSC_TO_VK); }
            if ((DWORD)(now - g_driveT) >= (DWORD)s->hold) {
                if (s->key == 0x100 || s->key == 0x200) { g_btnPulse = 0; } else if (s->key >= 0 && s->key < 256) { if (g_evN < 32) { g_ev[g_evN].key = (BYTE)s->key; g_ev[g_evN].down = 0x00; g_ev[g_evN].t = now; g_evN++; } g_kbPulse = 0; }
                /* postmsg disabled: DInput path is authoritative */
                g_driveIdx++; g_drivePhase = 0; g_driveT = now;
                if (g_driveIdx >= g_driveN && g_driveLoop) { g_driveIdx = 0; g_driveT = now; }
            }
        }
    }
}

/* The attract/title screens never poll DirectInput, so a plan driven only from
   the GetDeviceState detour never advances there. Run the same state machine on
   its own 16 ms clock so every input path (DInput, GetKeyboardState,
   GetAsyncKeyState) sees the pulse at the same time. */
static DWORD WINAPI DriveThread(LPVOID p)
{
    BYTE dummy[256];
    (void)p;
    for (;;) {
        Sleep(16);
        if (!g_driveArmed || !g_driveReady) continue;
        memset(dummy, 0, sizeof(dummy));
        DriveTick(dummy);
    }
    return 0;
}

static BOOL WINAPI MyGetKbState(PBYTE kbs){
    BOOL r = g_origGetKbState(kbs);
    g_pollKbState++;
    if (g_pollKbState <= 5 || (g_pollKbState % 2000) == 0)
        Logf("poll: GetKeyboardState #%d pulse=%d vk=%02x", g_pollKbState, g_kbPulse ? 1 : 0, g_pulseVk);
    if (r && kbs && g_kbPulse && g_pulseVk) kbs[g_pulseVk] |= 0x80;
    return r;
}

static SHORT WINAPI MyGetAsyncKeyState(int vk)
{
    g_pollAsync++;
    if (g_pollAsync <= 12 || (g_pollAsync % 2000) == 0)
        Logf("poll: GetAsyncKeyState #%d vk=%02x", g_pollAsync, vk & 0xff);
    if (g_kbPulse && g_pulseVk && vk == (int)g_pulseVk) return (SHORT)0x8001;
    return g_origGetAsyncKeyState(vk);
}

/* shared post-processing for both the A and the W device vtable detours */
static void PostPollAll(DWORD cb, void* data)
{
    if (cb == 256) {
        g_pollKb++;
        if (g_pollKb == 1 || (g_pollKb % 600) == 0) Logf("poll: kbd #%d", g_pollKb);
        if (data) DriveTick((BYTE*)data);
    } else if (cb == 20 || cb == 24) {             /* DIMOUSESTATE / DIMOUSESTATE2 */
        g_pollMouse++;
        if (g_pollMouse == 1 || (g_pollMouse % 600) == 0) Logf("poll: mouse #%d", g_pollMouse);
        DriveTick(NULL);
        if (data && (g_kbPulse || g_btnPulse)) ((BYTE*)data)[12] |= 0x80;
    }
}

static void PostDataAll(DWORD cb, void* data, DWORD* n, DWORD flags)
{
    g_pollData++;
    if (g_pollData == 1 || (g_pollData % 300) == 0)
        Logf("poll: devdata #%d n=%d flags=%08lx", g_pollData, n ? (int)*n : -1, (unsigned long)flags);
    DriveTick(NULL);
    if (data && n && *n == 0 && g_evN > 0 && cb >= sizeof(DIDEVICEOBJECTDATA) && !(flags & DIGDD_PEEK)) {
        DIDEVICEOBJECTDATA* e = (DIDEVICEOBJECTDATA*)data;
        int cap = (int)(cb / sizeof(DIDEVICEOBJECTDATA)), i;
        if (cap > g_evN) cap = g_evN;
        for (i = 0; i < cap; i++) {
            e[i].dwOfs = g_ev[i].key;
            e[i].dwData = g_ev[i].down;
            e[i].dwTimeStamp = g_ev[i].t;
            e[i].dwSequence = (DWORD)(i + 1);
        }
        *n = (DWORD)cap;
        memmove(g_ev, g_ev + cap, (size_t)(g_evN - cap) * sizeof(EvRec));
        g_evN -= cap;
    }
}

static HRESULT STDMETHODCALLTYPE MyGetDevState(void* self, DWORD cb, void* data)
{
    HRESULT hr = g_origGetDevState(self, cb, data);
    if (SUCCEEDED(hr)) PostPollAll(cb, data);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MyGetDevStateW(void* self, DWORD cb, void* data)
{
    HRESULT hr = g_origGetDevStateW(self, cb, data);
    if (SUCCEEDED(hr)) PostPollAll(cb, data);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MyGetDevData(void* self, DWORD cb, void* data, DWORD* n, DWORD flags)
{
    HRESULT hr = g_origGetDevData(self, cb, data, n, flags);
    if (SUCCEEDED(hr)) PostDataAll(cb, data, n, flags);
    return hr;
}

static HRESULT STDMETHODCALLTYPE MyGetDevDataW(void* self, DWORD cb, void* data, DWORD* n, DWORD flags)
{
    HRESULT hr = g_origGetDevDataW(self, cb, data, n, flags);
    if (SUCCEEDED(hr)) PostDataAll(cb, data, n, flags);
    return hr;
}

static void DriveInstall(void)
{
    /* GUIDs spelled out locally so the build needs no uuid lib. */
    static const GUID k_iid_di8  = {0xBF798030,0x483A,0x4DA2,{0xAA,0x99,0x5D,0x64,0xED,0x36,0x97,0x00}};
    static const GUID k_guid_kbd = {0x6F1D2B61,0xD5A0,0x11CF,{0xBF,0xC7,0x44,0x45,0x53,0x54,0x00,0x00}};
    HMODULE h;
    DInput8Create_t cr;
    HRESULT hr;
    void* di = NULL;
    IDirectInput8A* d = NULL;
    static int once = 0;
    if (once) return;
    once = 1;
    DriveLoad();
    CreateThread(NULL, 0, DriveReloadThread, NULL, 0, NULL);
    CreateThread(NULL, 0, DriveThread, NULL, 0, NULL);
    /* The input hooks are installed unconditionally: a plan can arrive later by
       hot reload, and a plan that cannot be delivered is useless. */
    h = LoadLibraryA("dinput8.dll");
    if (!h) { Logf("drive: no dinput8"); return; }
    cr = (DInput8Create_t)GetProcAddress(h, "DirectInput8Create");
    if (!cr) { Logf("drive: no DirectInput8Create"); return; }
    hr = cr(GetModuleHandleA(NULL), DIRECTINPUT_VERSION, (const void*)&k_iid_di8, &di, NULL);
    if (SUCCEEDED(hr) && di) {
        void* dev = NULL;
        d = (IDirectInput8A*)di;
        hr = d->lpVtbl->CreateDevice(d, &k_guid_kbd, (IDirectInputDevice8A**)&dev, NULL);
        if (SUCCEEDED(hr) && dev) {
            void** vt = *(void***)dev;
            if (MH_CreateHook(vt[9], (void*)MyGetDevState, (void**)&g_origGetDevState) == MH_OK) {
                MH_EnableHook(vt[9]);
                Logf("drive: kbd GetDeviceState hooked vt=%08lx", (unsigned long)vt[9]);
            } else Logf("drive: hook failed");
            MH_CreateHook((void*)GetProcAddress(GetModuleHandleA("user32.dll"), "GetKeyboardState"), (void*)MyGetKbState, (void**)&g_origGetKbState);
            MH_EnableHook((void*)GetProcAddress(GetModuleHandleA("user32.dll"), "GetKeyboardState"));
            MH_CreateHook((void*)GetProcAddress(GetModuleHandleA("user32.dll"), "GetAsyncKeyState"), (void*)MyGetAsyncKeyState, (void**)&g_origGetAsyncKeyState);
            MH_EnableHook((void*)GetProcAddress(GetModuleHandleA("user32.dll"), "GetAsyncKeyState"));
            Logf("drive: user32 key state hooks installed");
            if (MH_CreateHook(vt[10], (void*)MyGetDevData, (void**)&g_origGetDevData) == MH_OK) {
                MH_EnableHook(vt[10]);
                Logf("drive: kbd GetDeviceData hooked vt=%08lx", (unsigned long)vt[10]);
            }
        } else Logf("drive: CreateDevice hr=%08lx", (unsigned long)hr);
    } else Logf("drive: DICreate hr=%08lx", (unsigned long)hr);

    /* The 2001 Japanese build links the Unicode DirectInput interfaces, which
       have their own vtable; hook A and W so whichever one the game polls is
       covered. */
    {
        static const GUID k_iid_di8w = {0xBF798031,0x483A,0x4DA2,{0xAA,0x99,0x5D,0x64,0xED,0x36,0x97,0x00}};
        void* diw = NULL;
        hr = cr(GetModuleHandleA(NULL), DIRECTINPUT_VERSION, (const void*)&k_iid_di8w, &diw, NULL);
        if (SUCCEEDED(hr) && diw) {
            IDirectInput8W* dw = (IDirectInput8W*)diw;
            IDirectInputDevice8W* devw = NULL;
            hr = dw->lpVtbl->CreateDevice(dw, &k_guid_kbd, &devw, NULL);
            if (SUCCEEDED(hr) && devw) {
                void** vtw = *(void***)devw;
                Logf("drive: W vtable=%08lx (A vtable=%08lx)", (unsigned long)vtw, (unsigned long)(di ? *(void***)di : 0));
                if (MH_CreateHook(vtw[9], (void*)MyGetDevStateW, (void**)&g_origGetDevStateW) == MH_OK) {
                    if (MH_EnableHook(vtw[9]) == MH_OK) Logf("drive: W GetDeviceState hooked");
                    else Logf("drive: W GetDeviceState enable failed");
                } else Logf("drive: W GetDeviceState create failed");
                if (MH_CreateHook(vtw[10], (void*)MyGetDevDataW, (void**)&g_origGetDevDataW) == MH_OK) {
                    MH_EnableHook(vtw[10]);
                    Logf("drive: W GetDeviceData hooked");
                }
            } else Logf("drive: W CreateDevice hr=%08lx", (unsigned long)hr);
        } else Logf("drive: W DICreate hr=%08lx", (unsigned long)hr);
    }
}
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

    /* G1: render at g_ss x logical resolution, present scaled to the window */
    if (g_ss > 1) {
        p->BackBufferWidth = g_bbW * (UINT)g_ss;
        p->BackBufferHeight = g_bbH * (UINT)g_ss;
    }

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
    if ((g_texEnabled || g_hdOn) && g_origVtDev[VT_DEV_SETTEXTURE]) {
        if (MH_CreateHook(g_origVtDev[VT_DEV_SETTEXTURE], (void*)MySetTexture,
                          (void**)&g_origSetTexture) == MH_OK)
            MH_EnableHook(g_origVtDev[VT_DEV_SETTEXTURE]);
        else
            Logf("SetTexture hook failed");
    }
    if ((g_texEnabled || g_hdOn) && g_origVtDev[VT_DEV_CREATETEXTURE]) {
        if (MH_CreateHook(g_origVtDev[VT_DEV_CREATETEXTURE], (void*)MyCreateTexture,
                          (void**)&g_origCreateTexture) == MH_OK)
            MH_EnableHook(g_origVtDev[VT_DEV_CREATETEXTURE]);
        else
            Logf("CreateTexture hook failed");
    }
    if (g_texEnabled || g_hdOn || g_ss > 1) {
        void* e = g_origVtDev[VT_DEV_ENDSCENE];
        void* du = g_origVtDev[VT_DEV_DRAWPRIMUP];
        void* dp = g_origVtDev[VT_DEV_DRAWPRIM];
        void* ss = g_origVtDev[VT_DEV_SETSTREAM];
        if (e && MH_CreateHook(e, (void*)MyEndScene, (void**)&g_origEndScene) == MH_OK) MH_EnableHook(e);
        if (du && MH_CreateHook(du, (void*)MyDrawPrimitiveUp, (void**)&g_origDrawPrimUp) == MH_OK) MH_EnableHook(du);
        if (dp && MH_CreateHook(dp, (void*)MyDrawPrimitive, (void**)&g_origDrawPrim) == MH_OK) MH_EnableHook(dp);
        if (ss && MH_CreateHook(ss, (void*)MySetStreamSource, (void**)&g_origSetStream) == MH_OK) MH_EnableHook(ss);
        Logf("draw recorder hooks: end=%d dpup=%d dp=%d ss=%d", e != NULL, du != NULL, dp != NULL, ss != NULL);
    }
    if (g_ss > 1 && g_origVtDev[VT_DEV_SETVIEWPORT]) {
        if (MH_CreateHook(g_origVtDev[VT_DEV_SETVIEWPORT], (void*)MySetViewport,
                          (void**)&g_origSetViewport) == MH_OK)
            MH_EnableHook(g_origVtDev[VT_DEV_SETVIEWPORT]);
        else
            Logf("SetViewport hook failed");
    }
    if ((g_ss > 1 || g_hdOn) && g_origVtDev[VT_DEV_DRAWIDX]) {
        void* si = g_origVtDev[VT_DEV_SETINDICES];
        void* di = g_origVtDev[VT_DEV_DRAWIDX];
        void* du = g_origVtDev[VT_DEV_DRAWIDXUP];
        if (si && MH_CreateHook(si, (void*)MySetIndices, (void**)&g_origSetIndices) == MH_OK) MH_EnableHook(si);
        if (di && MH_CreateHook(di, (void*)MyDrawIndexed, (void**)&g_origDrawIndexed) == MH_OK) MH_EnableHook(di);
        if (du && MH_CreateHook(du, (void*)MyDrawIndexedUp, (void**)&g_origDrawIndexedUp) == MH_OK) MH_EnableHook(du);
        Logf("indexed draw hooks: setidx=%d dp=%d up=%d", si != NULL, di != NULL, du != NULL);
    }
    { static int driveOnce = 0; if (!driveOnce) { driveOnce = 1; DriveInstall(); } }
    /* sampler attaches itself from MyPresent (real thread handle via DuplicateHandle) */
    Logf("device Present/Reset hooked at %08lx", (unsigned long)dev);
    Logf("vtbl probe: [15]=%08lx [61]=%08lx [62]=%08lx [63]=%08lx [64]=%08lx [74]=%08lx",
         (unsigned long)g_origVtDev[15], (unsigned long)g_origVtDev[61],
         (unsigned long)g_origVtDev[62], (unsigned long)g_origVtDev[63],
         (unsigned long)g_origVtDev[64], (unsigned long)g_origVtDev[74]);
}

static HRESULT STDMETHODCALLTYPE MyPresent(IDirect3DDevice8* self,
                                           const RECT* src, const RECT* dst,
                                           HWND override_)
{
    if (!g_mainThread) {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(),
                        &g_mainThread, THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                        FALSE, 0);
        if (g_mainThread) Logf("sp: attached to present thread ok=1");
    }
    if (!g_firstFrameTick) g_firstFrameTick = GetTickCount();
    if (g_presentLog < 3) { g_presentLog++; Logf("Present #%d self=%08lx", g_presentLog, (unsigned long)self); }
    if (g_texEnabled && ((++g_frame % 10) == 0)) { RecCheckArm(); CheckSnap(self); }
    if (g_frame % 10 == 0) { CheckGrab(self); HdCheckReload(); }
    if ((g_frame % 30) == 0) g_texEnabled = (g_texEnFile[0] && GetFileAttributesA(g_texEnFile) != INVALID_FILE_ATTRIBUTES);
    if ((g_frame % 120) == 0) Logf("stats: emit ok=%d fail=%d idxEnv=%d", g_eOk, g_eFail, g_idxDraws);
    {
        static int an = 0;
        an++;
        if (an == 30) {
            SetForegroundWindow(g_hwnd);
            SetActiveWindow(g_hwnd);
            SetFocus(g_hwnd);
            Logf("act: focus forced");
        }
        if ((an % 200) == 0) Logf("act: fg=%d act=%d focus=%d", GetForegroundWindow() == g_hwnd, GetActiveWindow() == g_hwnd, GetFocus() == g_hwnd);
    }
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
        HdClearCache();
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
        n = GetEnvironmentVariableA("SAKURA3_SS", v, sizeof(v));
        if (n) g_ss = atoi(v);
        if (g_ss < 1) g_ss = 1;
        if (g_ss > 8) g_ss = 8;
        n = GetEnvironmentVariableA("SAKURA3_HDBUDGET", v, sizeof(v));
        g_hdBudget = n ? (unsigned long long)atoi(v) * 1048576ull : 402653184ull; /* 384 MB */
        if (g_hdBudget < 67108864ull) g_hdBudget = 67108864ull;
        g_ssBufCap = 8192u * 64u;
        g_ssBuf = malloc(g_ssBufCap);
        if (!g_ssBuf) { g_ssBufCap = 0; g_ss = 1; }
        g_gatherCap = 4096u * 64u;
        g_gather = malloc(g_gatherCap);
        if (!g_gather) g_gatherCap = 0;
        {
            static wchar_t buf[1024];
            n = GetEnvironmentVariableW(L"SAKURA3_HOOK", buf, 1024);
            if (n) g_hookPath = buf;
        }
    }
    Logf("config windowed=%d monitor=%d scale=%d borderless=%d ss=%d hookpath=%s",
         g_windowed, g_monitor, g_scale, g_borderless, g_ss, g_hookPath ? Wa(g_hookPath) : "-");
    LogMonitors();
    InitTexDir();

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

/* ---- stack sampler: reveals where the game thread spins when it stops drawing ---- */

typedef struct { DWORD base, size; char name[32]; } ModRec;
static ModRec g_mods[160];
static int    g_modN = 0;

static void BuildMods(void)
{
    HANDLE s; MODULEENTRY32 me;
    g_modN = 0;
    s = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (s == INVALID_HANDLE_VALUE) return;
    me.dwSize = sizeof(me);
    if (Module32First(s, &me)) {
        do {
            if (g_modN >= 160) break;
            g_mods[g_modN].base = (DWORD)(ULONG_PTR)me.modBaseAddr;
            g_mods[g_modN].size = (DWORD)me.modBaseSize;
            strncpy(g_mods[g_modN].name, me.szModule, 31);
            g_mods[g_modN].name[31] = 0;
            g_modN++;
        } while (Module32Next(s, &me));
    }
    CloseHandle(s);
}

/* maps an address to "module+off" using the cached list (no snapshots taken while a
   thread is suspended, which would deadlock on the loader lock) */
static void SpName(DWORD a, char* out, size_t n)
{
    int i;
    out[0] = 0;
    for (i = 0; i < g_modN; i++) {
        if (a >= g_mods[i].base && a < g_mods[i].base + g_mods[i].size) {
            _snprintf(out, n, "%s+%lx", g_mods[i].name, (unsigned long)(a - g_mods[i].base));
            out[n - 1] = 0;
            return;
        }
    }
}

static DWORD WINAPI SpThread(LPVOID p)
{
    (void)p;
    for (;;) {
        HANDLE snap; THREADENTRY32 te;
        char line[1600];
        Sleep(1000);
        if (g_spLeft <= 0) continue;
        BuildMods();
        snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snap == INVALID_HANDLE_VALUE) continue;
        g_spLeft--;
        te.dwSize = sizeof(te);
        _snprintf(line, sizeof(line), "sp: frame=%d mods=%d", (int)g_frame, g_modN);
        line[sizeof(line) - 1] = 0;
        if (Thread32First(snap, &te)) {
            do {
                HANDLE th; CONTEXT c; char nm[96], tmp[140];
                if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
                if (te.th32ThreadID == GetCurrentThreadId()) continue;
                th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID);
                if (!th) continue;
                if (SuspendThread(th) == (DWORD)-1) { CloseHandle(th); continue; }
                memset(&c, 0, sizeof(c)); c.ContextFlags = CONTEXT_CONTROL;
                if (GetThreadContext(th, &c)) {
                    SpName(c.Eip, nm, sizeof(nm));
                    if (nm[0] && !strstr(nm, "win32u") && !strstr(nm, "KERNELBASE")) {
                        _snprintf(tmp, sizeof(tmp), " | %lu:%s", (unsigned long)te.th32ThreadID, nm);
                        if (strlen(line) + strlen(tmp) < sizeof(line) - 2) strcat(line, tmp);
                    }
                }
                ResumeThread(th);
                CloseHandle(th);
            } while (Thread32Next(snap, &te));
        }
        CloseHandle(snap);
        Logf("%s", line);
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hi, DWORD reason, LPVOID reserved)
{
    (void)reserved; (void)hi;
    if (reason == DLL_PROCESS_ATTACH) {
        CreateThread(NULL, 0, InitThread, NULL, 0, NULL);
        CreateThread(NULL, 0, SpThread, NULL, 0, NULL);
    }
    return TRUE;
}












