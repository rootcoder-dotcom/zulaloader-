/* ============================================================
   esp_e15.cpp - Zula ESP (acknex.dll 8.4.6.1, SizeOfImage 00A4C000)
   Sabit ofsetler:
     ENGINE_VARS  = base + 0x251770
     FirstEntity  = base + 0x273E80 (slot)
     matView      = *(EV + 0xA04)
     matProj      = *(EV + 0xA0C)
     CameraPos    = base + 0x27FC6C (float X, Y_up, Z_horiz)
   Entity: +0x0C model ptr, +0x10/+0x14/+0x18 int/1024 = (X, Z, Y_up)
   Projeksiyon icin konum (X, Y_up, Z_horiz) olarak cevrilir.
   Matrisler satir-vektor duzeninde: clip = v * V * P.
   ============================================================ */
#include <Windows.h>
#include <d3d9.h>
#include <psapi.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <algorithm>
#include "imgui.h"
#include "ui_theme.h"

#define E1_OFS_MODEL 0x0C
#define E1_OFS_POS   0x10
#define E1_OFS_FLAGS 0x34
#define E1_FLAG_WH   0x4000u
#define ESP_MAX      2048
#define ESP_WALK     2048
#define PLAYER_HEIGHT 60.f
/* Yerel oyuncu: kameraya ~23 birim mesafedeki PLAYER_BBOX.MDL.
   Yakin takim arkadaslarini elemek icin kamera mesafesi KULLANILMAZ;
   self yalnizca bu yerel konuma cok yakin CHAR_* dugumleri icin isaretlenir. */
#define LOCAL_BBOX_RANGE 60.f
#define SELF_LOCAL_RADIUS 60.f
#define W1_HP_MAX 200   /* gercek max can (~200); olumde alan 0'a duser */

/* cheat.cpp: gercek D3D9 viewport olculeri */
extern void esp_e15_get_viewport(float* vx, float* vy, float* vw, float* vh);

/* ================= guvenli okuma / yazma ================= */
static volatile LONG g_e15_reads = 0;

static bool lread(uintptr_t addr, void* out, size_t n)
{
    if (!addr || !out || !n) return false;
    InterlockedIncrement(&g_e15_reads);
    __try {
        memcpy(out, (const void*)addr, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uint32_t lread32(uintptr_t addr, bool* ok)
{
    uint32_t v = 0;
    bool r = lread(addr, &v, 4);
    if (ok) *ok = r;
    return r ? v : 0;
}

static bool lwrite(uintptr_t addr, const void* data, size_t n)
{
    if (!addr || !data || !n) return false;
    DWORD oldProt = 0;
    if (!VirtualProtect((LPVOID)addr, n, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    __try {
        memcpy((void*)addr, data, n);
        DWORD tmp = 0;
        VirtualProtect((LPVOID)addr, n, oldProt, &tmp);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        DWORD tmp = 0;
        VirtualProtect((LPVOID)addr, n, oldProt, &tmp);
        return false;
    }
}

static void e15_log(const char* fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    FILE* f = fopen("C:\\zula\\overlay.log", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, b);
        fclose(f);
    }
}

static bool y_log_due(void)
{
    static ULONGLONG last = 0;
    ULONGLONG now = GetTickCount64();
    if (last && (now - last) < 200) return false;
    last = now;
    return true;
}

/* ================= matris dogrulayicilari ================= */
static bool e15_valid_view(const float m[16])
{
    for (int i = 0; i < 16; i++) if (!isfinite(m[i])) return false;
    /* 3x3 satirlar birim (+/-5%) ve dik (<0.1) */
    for (int i = 0; i < 3; i++) {
        float len = sqrtf(m[i*4+0]*m[i*4+0] + m[i*4+1]*m[i*4+1] + m[i*4+2]*m[i*4+2]);
        if (len < 0.95f || len > 1.05f) return false;
    }
    float d01 = m[0]*m[4] + m[1]*m[5] + m[2]*m[6];
    float d02 = m[0]*m[8] + m[1]*m[9] + m[2]*m[10];
    float d12 = m[4]*m[8] + m[5]*m[9] + m[6]*m[10];
    if (fabsf(d01) > 0.1f || fabsf(d02) > 0.1f || fabsf(d12) > 0.1f) return false;
    if (fabsf(m[12]) > 1e5f || fabsf(m[13]) > 1e5f || fabsf(m[14]) > 1e5f) return false;
    return true;
}

static bool e15_valid_proj(const float m[16])
{
    for (int i = 0; i < 16; i++) if (!isfinite(m[i])) return false;
    if (fabsf(m[15]) > 0.05f) return false;
    if (fabsf(m[11]) < 1e-6f && fabsf(m[14]) < 1e-6f) return false;
    if (m[0] < 0.3f || m[0] > 12.0f) return false;
    if (m[5] < 0.3f || m[5] > 12.0f) return false;
    return true;
}

/* ================= R2b: sabit adresleri dogrula ve kilitle ================= */
static uint64_t g_acknex_base = 0;
static uint64_t g_r2b_ev = 0;
static uint64_t g_r2b_view = 0;
static uint64_t g_r2b_proj = 0;
static uint64_t g_r2b_anchor = 0;
static uint64_t g_r2b_head = 0;       /* FirstEntity SLOT adresi (base+0x273E80) */
static int      g_r2b_gate = 0;       /* 0=FAIL, 1=OK */
static volatile LONG g_discovery_done = 0; /* M3: kesif bitti; sonra gate cizimi etkilemez */

static void r2b_discovery(void)
{
    if (g_discovery_done) return;

    HMODULE hm = GetModuleHandleA("acknex.dll");
    if (!hm) {
        static ULONGLONG lastFailLog = 0;
        ULONGLONG now = GetTickCount64();
        if (!lastFailLog || (now - lastFailLog) > 2000) {
            lastFailLog = now;
            e15_log("[R2b] gate=FAIL (acknex.dll yok)");
        }
        return;
    }

    uint64_t base = (uint64_t)(uintptr_t)hm;
    g_acknex_base = base;

    uint64_t evAddr = base + 0x251770;
    uint64_t headSlot = base + 0x273E80;
    uint64_t anchorSlot = base + 0x27FFB8;

    bool okViewPtr = false, okProjPtr = false, okHead = false;
    uint32_t viewPtr = lread32((uintptr_t)(evAddr + 0xA04), &okViewPtr);
    uint32_t projPtr = lread32((uintptr_t)(evAddr + 0xA0C), &okProjPtr);
    uint32_t headNode = lread32((uintptr_t)headSlot, &okHead);

    float V[16], P[16];
    bool viewOk = okViewPtr && viewPtr >= 0x10000 &&
                  lread((uintptr_t)viewPtr, V, sizeof(V)) && e15_valid_view(V);
    bool projOk = okProjPtr && projPtr >= 0x10000 &&
                  lread((uintptr_t)projPtr, P, sizeof(P)) && e15_valid_proj(P);

    bool headOk = okHead && headNode >= 0x10000;
    if (headOk) {
        uint32_t hdr = 0;
        headOk = lread((uintptr_t)headNode, &hdr, 4) && hdr != 0;
    }

    if (viewOk && projOk && headOk) {
        g_r2b_ev = evAddr;
        g_r2b_view = viewPtr;
        g_r2b_proj = projPtr;
        g_r2b_anchor = anchorSlot;
        g_r2b_head = headSlot;
        g_r2b_gate = 1;
        InterlockedExchange(&g_discovery_done, 1);
        e15_log("[R2b] ev=0x%llX view=0x%llX proj=0x%llX anchor=0x%llX head=0x%llX first=0x%X gate=OK (sabit ofset)",
                (unsigned long long)g_r2b_ev, (unsigned long long)g_r2b_view,
                (unsigned long long)g_r2b_proj, (unsigned long long)g_r2b_anchor,
                (unsigned long long)g_r2b_head, headNode);
    } else {
        static ULONGLONG lastFailLog = 0;
        ULONGLONG now = GetTickCount64();
        if (!lastFailLog || (now - lastFailLog) > 2000) {
            lastFailLog = now;
            e15_log("[R2b] gate=PENDING viewOk=%d projOk=%d headOk=%d (ev=0x%llX v=0x%X p=0x%X)",
                    viewOk ? 1 : 0, projOk ? 1 : 0, headOk ? 1 : 0,
                    (unsigned long long)evAddr, viewPtr, projPtr);
        }
    }
}

/* ================= model ismi / oyuncu tanima ================= */
static bool e15_model_name(uint32_t model, char* out, size_t n)
{
    if (!out || n < 2) return false;
    out[0] = 0;
    if (model < 0x10000) return false;

    char buf[64];
    memset(buf, 0, sizeof(buf));
    if (!lread((uintptr_t)model, buf, 48)) {
        if (!lread((uintptr_t)model, buf, 24)) return false;
    }
    buf[sizeof(buf) - 1] = '\0';

    size_t i = 0;
    for (; i + 1 < n && buf[i]; i++) {
        unsigned char c = (unsigned char)buf[i];
        out[i] = (c >= 32 && c < 127) ? (char)c : '?';
    }
    out[i] = '\0';
    return i > 0;
}

/* W2: +0x08 isim işaretçisi; 3..20 yazdirilabilir, ".mdl" yok, bosluk yok. */
static bool w2_has_mdl(const char* s)
{
    for (const char* p = s; *p; p++) {
        if (*p == '.' && (p[1] == 'm' || p[1] == 'M') &&
            (p[2] == 'd' || p[2] == 'D') && (p[3] == 'l' || p[3] == 'L'))
            return true;
    }
    return false;
}

static bool w2_read_name(uint32_t ptr, char* out, size_t n)
{
    if (!out || n < 4) return false;
    out[0] = 0;
    bool okPtr = false;
    uint32_t np = lread32((uintptr_t)ptr + 0x08, &okPtr);
    if (!okPtr || np < 0x10000u) return false;
    char tmp[24] = { 0 };
    if (!lread((uintptr_t)np, tmp, sizeof(tmp))) return false;
    size_t len = 0;
    for (; len < sizeof(tmp); len++) {
        unsigned char c = (unsigned char)tmp[len];
        if (c == 0) break;
        if (c < 32 || c > 126 || c == ' ') return false;
    }
    tmp[len] = 0;
    if (len < 3 || len > 20) return false;
    if (w2_has_mdl(tmp)) return false;
    if (len >= n) len = n - 1;
    memcpy(out, tmp, len);
    out[len] = 0;
    return true;
}

static int g_g_gecen = 0;
static const char* g_g_kural = "gevsek";

static bool e15_is_char_player(const char* s)
{
    /* G: gercek oyuncu mesh'leri "CHAR_" (govde) veya "FPS_" (birinci sahis)
       onekini tasir; "MESH"/".MDL" icerir ve "ANIM" icermez. Silah/bomba
       mesh'leri ("SIL_") oyuncu SAYILMAZ; aksi halde 0x220 tasiyan silahlar
       oyuncu kutusu olarak ESP'yi kirletirdi. */
    if (!s || !*s) return false;
    if (strstr(s, "SIL_")) return false;   /* silah mesh'i, oyuncu degil */
    if (!strstr(s, "CHAR_") && !strstr(s, "FPS_")) return false;
    if (strstr(s, "ANIM")) return false;
    if (!strstr(s, "MESH")) return false;
    if (!strstr(s, ".MDL")) return false;
    return true;
}

/* Takim taramasina yalnizca BIRINCIL gövde dugumu girer. Bas (_HED) gibi
   alt-parca dugumleri ayni oyuncunun farkli bir alan degerini tasir ve
   "tam 2 farkli deger" yanilsamasiyla yanlis alanin secilmesine yol acar. */
static bool e15_is_primary_node(const char* s)
{
    if (!s || !*s) return false;
    if (strstr(s, "_HED")) return false;
    if (strstr(s, "_HEAD")) return false;
    return true;
}

static bool e15_is_nade(const char* s)
{
    /* Havaya atilan bomba/el bombasi (grenade). Bu dugumler kutu ve
       iskelet yerine kirmizi top olarak cizilir; ESP'yi kirletmez.
       Model adinda anahtar kelime aranir (buyuk/kucuk harf duyarsiz). */
    if (!s || !*s) return false;
    char u[64];
    size_t n = 0;
    for (; s[n] && n < sizeof(u) - 1; n++) {
        char c = s[n];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        u[n] = c;
    }
    u[n] = 0;
    if (strstr(u, "NADE"))  return true;  /* GRENADE / NADE */
    if (strstr(u, "BOMB"))  return true;  /* BOMB / ELBOMBA */
    if (strstr(u, "GREN"))  return true;  /* GRENADE */
    if (strstr(u, "GRAN"))  return true;  /* GRANADE */
    return false;
}

/* ================= kamera konumu ================= */
static bool e15_camera_pos(float cam[3])
{
    if (!g_acknex_base) return false;
    if (lread((uintptr_t)(g_acknex_base + 0x27FC6C), cam, 12)) {
        if (isfinite(cam[0]) && isfinite(cam[1]) && isfinite(cam[2])) return true;
    }
    /* yedek: matViewInv satir 3 (EV+0xA08) */
    if (g_r2b_ev) {
        bool ok = false;
        uint32_t mvi = lread32((uintptr_t)(g_r2b_ev + 0xA08), &ok);
        float m[16];
        if (ok && mvi >= 0x10000 && lread((uintptr_t)mvi, m, sizeof(m))) {
            cam[0] = m[12]; cam[1] = m[13]; cam[2] = m[14];
            if (isfinite(cam[0]) && isfinite(cam[1]) && isfinite(cam[2])) return true;
        }
    }
    return false;
}

/* ================= entity listesi ================= */
struct Ent {
    uint64_t ptr;
    float p[3];       /* projeksiyon uzayi: (X, Y_up, Z_horiz) */
    int32_t raw[3];   /* +0x10/+0x14/+0x18 ham int32 (W4 sentinel) */
    float camDist;
    uint32_t flags;
    uint32_t model;
    char name[48];
    char nameOkStr[24]; /* W2: +0x08 isim işaretçisi dogrulandiginda */
    int w3Score;      /* W3: puan */
    bool nameOk;      /* W2: NAME_OK */
    bool w3Hp0;       /* W3: HP_OFS okundu ve 0 (ceset) */
    bool isChar;
    bool isNade;      /* bomba/grenade: kutu+iskelet yerine kirmizi top */
    bool isBbox;
    bool zeroPos;
    bool self;
    bool hasCamDist;
};

/* M3-3: cift tampon. Iscil (collect_entities) yazma tamponuna yazar,
   yayinlanan isaretci atomik takas edilir; cizim kararli okuma tamponunu okur. */
struct NodeBuf {
    Ent  e[ESP_MAX];
    bool aday[ESP_MAX];
    int  nE;
};
static NodeBuf g_nodeBuf[2];
static NodeBuf* volatile g_nb_rd = &g_nodeBuf[0];
static NodeBuf* volatile g_nb_wr = &g_nodeBuf[1];
#define g_e    (g_nb_rd->e)
#define g_aday (g_nb_rd->aday)
#define g_nE   (g_nb_rd->nE)

static int g_char_n = 0, g_bbox_n = 0, g_zero_n = 0, g_self_n = 0;
static bool g_cam_ok = false;
static float g_cam_pos[3] = { 0.f, 0.f, 0.f };
static bool g_local_ok = false;
static float g_local_pos[3] = { 0.f, 0.f, 0.f };

/* W4: konum kapilari sayaclari (sentinel/yukseklik/sicrama/dedupe) */
static int g_w4_sentinel = 0, g_w4_height = 0, g_w4_jump = 0, g_w4_dedupe = 0;
static inline bool w4_sentinel_raw(const int32_t r[3])
{
    for (int k = 0; k < 3; k++) {
        long long a = r[k] < 0 ? -(long long)r[k] : (long long)r[k];
        if (a >= 0x3FFFFFFFLL) return true;
    }
    return false;
}

/* +0x10/+0x14/+0x18 int/1024 = (X, Z_horiz, Y_up)
   matris projeksiyonu icin (X, Y_up, Z_horiz) olarak dondurur. */
static bool e15_pos(uintptr_t ep, float p[3], bool* rawZero, int32_t rawOut[3] = nullptr)
{
    int32_t iv[3] = { 0, 0, 0 };
    if (!lread(ep + E1_OFS_POS, iv, sizeof(iv))) return false;
    if (rawOut) memcpy(rawOut, iv, sizeof(iv));
    if (rawZero) *rawZero = (iv[0] == 0 && iv[1] == 0 && iv[2] == 0);

    long long ax = iv[0] < 0 ? -(long long)iv[0] : (long long)iv[0];
    long long ay = iv[1] < 0 ? -(long long)iv[1] : (long long)iv[1];
    long long az = iv[2] < 0 ? -(long long)iv[2] : (long long)iv[2];
    if (ax >= 0x40000000LL || ay >= 0x40000000LL || az >= 0x40000000LL) return false;

    float a = (float)iv[0] / 1024.f;  /* X */
    float b = (float)iv[1] / 1024.f;  /* Z_horiz */
    float c = (float)iv[2] / 1024.f;  /* Y_up */
    if (!isfinite(a) || !isfinite(b) || !isfinite(c)) return false;

    p[0] = a;
    p[1] = c;
    p[2] = b;
    return true;
}

static void collect_entities(void)
{
    /* M3-3: isci tamponu (yazma) - okuma tamponu cizim tarafindan kullanilir. */
    NodeBuf* w = (NodeBuf*)g_nb_wr;
    w->nE = 0;
    g_char_n = g_bbox_n = g_zero_n = g_self_n = 0;
    g_local_ok = false;
    g_cam_ok = e15_camera_pos(g_cam_pos);

    bool haveList = false;
    uint32_t first = 0;
    if (g_r2b_head && g_acknex_base &&
        lread(g_r2b_head, &first, 4) && first >= 0x10000) {
        haveList = true;
    }

    if (haveList) {
        __try {
            uint64_t firstAddr = (uint64_t)first;
            uint64_t cur = firstAddr;
            int visited = 0;
            while (cur && visited < ESP_WALK) {
                if (visited > 0 && cur == firstAddr) break;
                visited++;

                bool okModel = false;
                uint32_t model = lread32((uintptr_t)(cur + E1_OFS_MODEL), &okModel);
                if (!okModel || model == 0) {
                    bool okNext = false;
                    uint32_t nx = lread32((uintptr_t)(cur + 0x04), &okNext);
                    cur = okNext ? nx : 0;
                    continue;
                }

                float p[3] = { 0.f, 0.f, 0.f };
                int32_t iv[3] = { 0, 0, 0 };
                bool zeroPos = false;
                bool posOk = e15_pos((uintptr_t)cur, p, &zeroPos, iv);

                bool okFlags = false;
                uint32_t flags = lread32((uintptr_t)(cur + E1_OFS_FLAGS), &okFlags);

                char name[48] = { 0 };
                e15_model_name(model, name, sizeof(name));
                bool isChar = e15_is_char_player(name);
                bool isNade = e15_is_nade(name);
                /* Bomba/grenade imzasi: model adinda anahtar kelime olmasa da
                   node flags'i 0x220 (actor 0x200 + 0x20) tasiyan nesneler bomba
                   sayilir; kutu/isim/mesafe yerine kirmizi top cizilir. Ancak
                   SIL_* silah mesh'leri ve CHAR_/FPS_ OYUNCU govde/kafa
                   mesh'leri de 0x220/0x320 tasiyabildiginden bunlar HARIC
                   tutulur. Aksi halde OLDURULEN oyuncunun govdesi yanlislikla
                   "BOMBA" olarak ciziliyor VE isNade korumalari yuzunden hic
                   dusurulemiyordu (kanit: FPS_PIERRE flags=0x320, olu govde
                   flags=0x300). */
                if (!isNade && okFlags && ((flags & 0x220u) == 0x220u)
                    && !strstr(name, "SIL_")
                    && !strstr(name, "CHAR_")
                    && !strstr(name, "FPS_")) isNade = true;
                bool isBbox = (strcmp(name, "PLAYER_BBOX.MDL") == 0);
                if (isChar) g_char_n++;
                if (isBbox) g_bbox_n++;
                if (zeroPos) g_zero_n++;
                if (isChar && !posOk && w4_sentinel_raw(iv)) g_w4_sentinel++;

                float camDist = 0.f;
                bool hasCamDist = false;
                if (posOk && g_cam_ok) {
                    float dx = p[0] - g_cam_pos[0];
                    float dy = p[1] - g_cam_pos[1];
                    float dz = p[2] - g_cam_pos[2];
                    float d = sqrtf(dx * dx + dy * dy + dz * dz);
                    if (isfinite(d)) { camDist = d; hasCamDist = true; }
                }

                if (posOk && w->nE < ESP_MAX) {
                    Ent& e = w->e[w->nE];
                    e.ptr = cur;
                    e.p[0] = p[0]; e.p[1] = p[1]; e.p[2] = p[2];
                    e.raw[0] = iv[0]; e.raw[1] = iv[1]; e.raw[2] = iv[2];
                    e.camDist = camDist;
                    e.flags = okFlags ? flags : 0u;
                    e.model = model;
                    memcpy(e.name, name, sizeof(e.name));
                    e.name[sizeof(e.name) - 1] = '\0';
                    e.nameOkStr[0] = 0;
                    e.nameOk = w2_read_name((uint32_t)cur, e.nameOkStr, sizeof(e.nameOkStr));
                    e.w3Score = 0;
                    e.w3Hp0 = false;
                    e.isChar = isChar;
                    e.isNade = isNade;
                    e.isBbox = isBbox;
                    e.zeroPos = zeroPos;
                    e.self = false;
                    e.hasCamDist = hasCamDist;
                    w->nE++;
                }

                bool okNext = false;
                uint32_t nx = lread32((uintptr_t)(cur + 0x04), &okNext);
                cur = okNext ? nx : 0;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            w->nE = 0;
        }
    }

    /* Yerel oyuncu: kameraya en yakin PLAYER_BBOX.MDL (camDist ~23).
       Konumu yerel oyuncu referansi olarak saklanir. */
    int localBbox = -1;
    float localD = 1.e30f;
    for (int i = 0; i < w->nE; i++) {
        if (!w->e[i].isBbox || w->e[i].zeroPos || !w->e[i].hasCamDist) continue;
        if (w->e[i].camDist < localD) { localD = w->e[i].camDist; localBbox = i; }
    }
    if (localBbox >= 0 && localD < LOCAL_BBOX_RANGE) {
        g_local_ok = true;
        g_local_pos[0] = w->e[localBbox].p[0];
        g_local_pos[1] = w->e[localBbox].p[1];
        g_local_pos[2] = w->e[localBbox].p[2];
    }

    /* Self: yalnizca yerel oyuncu konumuna cok yakin CHAR_* dugumleri.
       Takim arkadaslari kamera yakinligina gore elenmez. */
    if (g_local_ok) {
        for (int i = 0; i < w->nE; i++) {
            if (!w->e[i].isChar || w->e[i].zeroPos) continue;
            float dx = w->e[i].p[0] - g_local_pos[0];
            float dy = w->e[i].p[1] - g_local_pos[1];
            float dz = w->e[i].p[2] - g_local_pos[2];
            float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (isfinite(d) && d < SELF_LOCAL_RADIUS) w->e[i].self = true;
        }
    }
    for (int i = 0; i < w->nE; i++) {
        if (w->e[i].self) g_self_n++;
    }

    /* Atomik yayin: yazma tamponu okuma tamponu olur, eski okuma tamponu
       bir sonraki kare icin yazma tamponu yapilir. */
    NodeBuf* old = (NodeBuf*)InterlockedExchangePointer(
        (PVOID volatile*)&g_nb_rd, (PVOID)w);
    InterlockedExchangePointer((PVOID volatile*)&g_nb_wr, (PVOID)old);
}

/* ================= aday secimi =================
   Yalniz CHAR_*MESH*.MDL (oyuncu govde/karakter meshleri), sifir konum ve
   yerel oyuncu haric. Eski flags&0x200 kurali kaldirildi. */
static int  g_aday_n = 0;
static int  g_z_kural = 0;
/* M2 tani sayaclari (kare basina) */
static int g_diag_g3red = 0, g_diag_projfail = 0, g_diag_offscreen = 0;
static int g_diag_maxdist = 0, g_diag_teamskip = 0, g_diag_enemyskip = 0;
static int g_diag_selfptr = 0, g_diag_budgetcut = 0, g_diag_kucuk = 0;
static int g_diag_drawN = 0;

/* ================= G1: kendi govdesi dislama =================
   Kamera (EV+0x918) ve player (EV+0x9B4) pointer degerleri her karede
   okunur. Dugum == camera, dugum == player veya konum kameraya 45
   birimden yakin ise aday listesine girmez. */
#define G1_CAM_DIST 45.f
static uint32_t g_g1_cam_ptr = 0, g_g1_plr_ptr = 0, g_g1_me_ptr = 0;
static int g_g1_dusen_mesafe = 0, g_g1_dusen_ptr = 0;

static bool g1_drop_entity(const Ent& e, uint32_t camPtr, uint32_t plrPtr)
{
    if (camPtr && e.ptr == (uint64_t)camPtr) return true;
    if (plrPtr && e.ptr == (uint64_t)plrPtr) return true;
    if (g_g1_me_ptr && e.ptr == (uint64_t)g_g1_me_ptr) return true;
    if (g_cam_ok && e.hasCamDist && isfinite(e.camDist) && e.camDist < G1_CAM_DIST) return true;
    return false;
}

/* ================= G3: ceset / gecersizlik temizligi =================
   Her karede flags (+0x34) ve model (+0x0C) yeniden okunur; pozisyon
   sentinel ise gecersiz sayilir. Canli oyuncular her karede hafif de olsa
   konum degistirir; olumde dugum donar (ayni konumda kalir). Adayin dunya
   konumu G3_STATIC_MS boyunca degismezse ceset sayilir ve dusurulur;
   yeniden hareket edince otomatik geri kabul edilir. Gecersizlik 8
   ardisik karede kesinlesir; tek kare titremesinde aday listede kalir. */
/* Eksik/titrek kutu duzeltmesi: 3 -> 8 kare tolerans; tek karelik gecersizlikte
   dugum dusurulmez, son gecerli konumla korunur (flicker azalir). */
#define G3_INVALID_LIMIT 8
#define G3_STATIC_MS 250u    /* yedek: konum bu sure (ms) boyunca sabitse ceset.
                                HP==0 okunabildiginde ceset ANINDA dusurulur
                                (asagida); bu yalnizca HP okunamadiginda devreye girer. */
#define G3_ACTOR_BIT 0x200u
#define G3_POS_EPS 0.05f

/* W1 ile paylasilan HP_OFS (w1_hp_scan doldurur; 0 = hp yok). G3 ceset
   kurali HP bilinirken hp==0'a guvenir; boylece yerinde duran CANLI oyuncu
   3 sn sonra yanlislikla dusurulmez (statik-surek kurali yedek kalir). */
static uint32_t g_w1_hp_ofs = 0;

struct G3Track {
    uint64_t ptr;
    bool used;
    bool dropped;
    bool cached;
    int  sameFrames;
    int  invalidFrames;
    int  absentFrames;
    ULONGLONG stillSince;   /* konumun son degistigi an (ms, GetTickCount64) */
    float lastP[3];
    Ent  cache;
};
static G3Track g_g3[ESP_MAX];
static int g_g3N = 0;
static bool g_g3_valid[ESP_MAX];
static int g_g3_actor_yok = 0, g_g3_model_yok = 0, g_g3_statik = 0, g_g3_ceset = 0, g_g3_dusen = 0;
static ULONGLONG g_g3_last_log = 0;

static void g3_validate(void)
{
    ULONGLONG now = GetTickCount64();
    for (int i = 0; i < ESP_MAX; i++) g_g3_valid[i] = false;

    /* Mevcut g_e dugumleri icin eslesen takip kayitlarini isaretle. */
    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isChar) { g_g3_valid[i] = false; continue; }
        uint64_t ptr = g_e[i].ptr;
        int ti = -1;
        for (int k = 0; k < g_g3N; k++) {
            if (g_g3[k].used && g_g3[k].ptr == ptr) { ti = k; break; }
        }
        if (ti < 0) {
            if (g_g3N >= ESP_MAX) { g_g3_valid[i] = false; continue; }
            ti = g_g3N++;
            G3Track& t0 = g_g3[ti];
            memset(&t0, 0, sizeof(t0));
            t0.ptr = ptr;
            t0.used = true;
            t0.cached = false;
            t0.stillSince = now;
            t0.cache = g_e[i];
            t0.lastP[0] = g_e[i].p[0];
            t0.lastP[1] = g_e[i].p[1];
            t0.lastP[2] = g_e[i].p[2];
        }
        G3Track& t = g_g3[ti];
        t.absentFrames = 0;

        bool okF = false, okM = false, okP = false;
        uint32_t flags = lread32((uintptr_t)ptr + E1_OFS_FLAGS, &okF);
        uint32_t model = lread32((uintptr_t)ptr + E1_OFS_MODEL, &okM);
        int32_t iv[3] = { 0, 0, 0 };
        okP = lread((uintptr_t)ptr + E1_OFS_POS, iv, sizeof(iv));

        bool sentinel = !okP;
        if (okP) {
            for (int a = 0; a < 3; a++) {
                if (iv[a] == (int32_t)0x80000000) sentinel = true;
                long long av = iv[a] < 0 ? -(long long)iv[a] : (long long)iv[a];
                if (av >= 0x40000000LL) sentinel = true;
            }
        }
        bool posOk = okP && !sentinel;
        float p[3] = { t.lastP[0], t.lastP[1], t.lastP[2] };
        if (posOk) {
            float a = (float)iv[0] / 1024.f;
            float b = (float)iv[1] / 1024.f;
            float c = (float)iv[2] / 1024.f;
            p[0] = a; p[1] = c; p[2] = b;   /* (X, Y_up, Z_horiz) */
            if (!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2])) posOk = false;
        }
        bool actor = okF && ((flags & G3_ACTOR_BIT) != 0);
        bool modelOk = okM && model != 0;

        if (posOk) {
            float dx = p[0] - t.lastP[0], dy = p[1] - t.lastP[1], dz = p[2] - t.lastP[2];
            if (sqrtf(dx * dx + dy * dy + dz * dz) > G3_POS_EPS) {
                t.lastP[0] = p[0]; t.lastP[1] = p[1]; t.lastP[2] = p[2];
                t.sameFrames = 0;
                t.stillSince = now;   /* hareket etti: sabitlik sayaci sifirlanir */
            } else {
                t.sameFrames++;
            }
        }
        ULONGLONG stillMs = (posOk && now > t.stillSince) ? (now - t.stillSince) : 0;

        /* Ceset sinyali: HP==0 okunabildiyse ANINDA; yoksa kisa statik surek. */
        bool hpDead = false;
        bool hpKnown = false;
        int32_t hpRaw = -1;
        if (g_w1_hp_ofs) {
            int32_t hv = 0;
            if (lread((uintptr_t)ptr + g_w1_hp_ofs, &hv, sizeof(hv))) {
                hpRaw = hv;
                hpKnown = (hv >= 0 && hv <= W1_HP_MAX);
                hpDead = (hv == 0);
            }
        }

        bool valid = true;
        int reason = 0;   /* 1 actor, 2 model, 3 statik/ceset */
        if (!actor) { valid = false; reason = 1; g_g3_actor_yok++; }
        else if (!modelOk) { valid = false; reason = 2; g_g3_model_yok++; }
        else if (!posOk) { valid = false; reason = 3; g_g3_statik++; }
        else if (!g_e[i].isNade && !g_e[i].self && (hpDead || (!hpKnown && stillMs >= G3_STATIC_MS))) {
            /* Ceset: kutu hemen kalksin (grace yok). */
            valid = false; reason = 4; g_g3_ceset++;
            static ULONGLONG tCeset = 0;
            const ULONGLONG nowC = GetTickCount64();
            if ((nowC - tCeset) >= 1000) {
                tCeset = nowC;
                e15_log("CESET dusuruldu name=%s flags=0x%X still_ms=%llu hp@0x%X=%d",
                        g_e[i].name, flags, (unsigned long long)stillMs, g_w1_hp_ofs, hpRaw);
            }
        }

        if (valid) {
            t.invalidFrames = 0;
            t.dropped = false;
            t.cached = true;
            t.cache = g_e[i];
            t.cache.p[0] = p[0]; t.cache.p[1] = p[1]; t.cache.p[2] = p[2];
            t.cache.flags = flags;
            t.cache.model = model;
            t.cache.zeroPos = false;
        } else {
            /* Ceset (reason==4) aninda duser; diger gecersizliklerde kisa grace. */
            if (reason == 4) t.invalidFrames = G3_INVALID_LIMIT;
            else t.invalidFrames++;
            /* Tek karelik gecersizlikte son gecerli konum korunur (ceset haric). */
            if (reason != 4 && t.cached) {
                g_e[i].p[0] = t.lastP[0];
                g_e[i].p[1] = t.lastP[1];
                g_e[i].p[2] = t.lastP[2];
            }
            if (t.invalidFrames >= G3_INVALID_LIMIT && !t.dropped) {
                t.dropped = true;
                g_g3_dusen++;
            }
        }
        g_g3_valid[i] = (t.invalidFrames < G3_INVALID_LIMIT);
        (void)reason;
    }

    /* Listeden bu karede dusen ama 3 kare dolmamis (tek kare titreme)
       adaylari son gecerli konumlariyla koru. */
    for (int k = 0; k < g_g3N; k++) {
        G3Track& t = g_g3[k];
        if (!t.used) continue;
        bool present = false;
        for (int i = 0; i < g_nE; i++) {
            if (g_e[i].isChar && g_e[i].ptr == t.ptr) { present = true; break; }
        }
        if (present) continue;
        t.absentFrames++;
        t.invalidFrames++;
        g_g3_actor_yok++;
        if (t.invalidFrames >= G3_INVALID_LIMIT && !t.dropped) {
            t.dropped = true;
            g_g3_dusen++;
        }
        if (!t.dropped && t.cached && t.invalidFrames < G3_INVALID_LIMIT && g_nE < ESP_MAX) {
            Ent& ce = g_e[g_nE];
            ce = t.cache;
            ce.ptr = t.ptr;
            ce.p[0] = t.lastP[0]; ce.p[1] = t.lastP[1]; ce.p[2] = t.lastP[2];
            g_g3_valid[g_nE] = true;
            g_nE++;
        }
    }

    /* Eski/kaybolmus kayitlari temizle. */
    int w = 0;
    for (int k = 0; k < g_g3N; k++) {
        G3Track& t = g_g3[k];
        if (!t.used) continue;
        bool present = false;
        for (int i = 0; i < g_nE; i++) {
            if (g_e[i].isChar && g_e[i].ptr == t.ptr) { present = true; break; }
        }
        if (!present && t.dropped && t.absentFrames > 30) continue;
        if (w != k) g_g3[w] = t;
        w++;
    }
    g_g3N = w;

    if (!g_g3_last_log || (now - g_g3_last_log) >= 1000) {
        g_g3_last_log = now;
        e15_log("G3 actor_yok=%d model_yok=%d statik=%d ceset=%d dusen=%d",
                g_g3_actor_yok, g_g3_model_yok, g_g3_statik, g_g3_ceset, g_g3_dusen);
    }
}

static void z_select_candidates(bool doLog)
{
    for (int i = 0; i < ESP_MAX; i++) g_aday[i] = false;
    g_aday_n = 0;
    int charN = 0, selfN = 0, zeroN = 0;

    /* G1/H: kamera/me/player pointer degerleri EV+0x918/0x928/0x9B4 */
    uint64_t ev = g_r2b_ev ? g_r2b_ev : (g_acknex_base ? g_acknex_base + 0x251770 : 0);
    bool okCam = false, okMe = false, okPlr = false;
    g_g1_cam_ptr = ev ? lread32((uintptr_t)(ev + 0x918), &okCam) : 0;
    g_g1_me_ptr  = ev ? lread32((uintptr_t)(ev + 0x928), &okMe)  : 0;
    g_g1_plr_ptr = ev ? lread32((uintptr_t)(ev + 0x9B4), &okPlr) : 0;
    if (!okCam) g_g1_cam_ptr = 0;
    if (!okMe)  g_g1_me_ptr = 0;
    if (!okPlr) g_g1_plr_ptr = 0;

    g_g1_dusen_mesafe = 0;
    g_g1_dusen_ptr = 0;
    for (int i = 0; i < g_nE; i++) {
        const Ent& e = g_e[i];
        if (g_g1_cam_ptr && e.ptr == (uint64_t)g_g1_cam_ptr) g_g1_dusen_ptr++;
        if (g_g1_me_ptr  && e.ptr == (uint64_t)g_g1_me_ptr)  g_g1_dusen_ptr++;
        if (g_g1_plr_ptr && e.ptr == (uint64_t)g_g1_plr_ptr) g_g1_dusen_ptr++;
        if (g_cam_ok && e.hasCamDist && isfinite(e.camDist) && e.camDist < G1_CAM_DIST)
            g_g1_dusen_mesafe++;
    }

    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isChar) continue;
        charN++;
        if (g_e[i].zeroPos) { zeroN++; continue; }
        if (g_e[i].self) { selfN++; continue; }
        if (!g_g3_valid[i]) { g_diag_g3red++; continue; } /* G3 gecersiz/ceset */
        if (g1_drop_entity(g_e[i], g_g1_cam_ptr, g_g1_plr_ptr)) continue; /* G1 */
        g_aday[i] = true;
        g_aday_n++;
    }
    g_z_kural = 1; /* model_char */
    if (doLog) {
        e15_log("[Z2] aday=%d char=%d self=%d sifir=%d kural=char_model",
                g_aday_n, charN, selfN, zeroN);
        e15_log("G1 cam=0x%08X plr=0x%08X dusen_mesafe=%d dusen_ptr=%d",
                (unsigned)g_g1_cam_ptr, (unsigned)g_g1_plr_ptr,
                g_g1_dusen_mesafe, g_g1_dusen_ptr);
    }
}

static void z1_log(void)
{
    e15_log("[Z1] dugum=%d char=%d bbox=%d self=%d sifir=%d camOk=%d cam=(%.1f,%.1f,%.1f)",
            g_nE, g_char_n, g_bbox_n, g_self_n, g_zero_n, g_cam_ok ? 1 : 0,
            g_cam_pos[0], g_cam_pos[1], g_cam_pos[2]);
}

static void z5_dump(void)
{
    char buf[480];
    int off = 0;
    int shown = 0;
    buf[0] = '\0';
    for (int i = 0; i < g_nE && shown < 8 && off < 360; i++) {
        if (!g_aday[i]) continue;
        const Ent& e = g_e[i];
        off += snprintf(buf + off, sizeof(buf) - (size_t)off,
                        "%s0x%llX:0x%X:%.0f:(%.0f,%.0f,%.0f):%s",
                        shown ? "," : "",
                        (unsigned long long)e.ptr, (unsigned)e.flags,
                        e.camDist, e.p[0], e.p[1], e.p[2], e.name);
        shown++;
    }
    e15_log("[Z5] oyuncu=(%s)", buf);
}

/* ================= Z4/M1: bayrak yazma (yalniz oyuncular) ================= */
static int g_y4_yazilan = 0, g_y4_temizlenen = 0, g_y4_bit = 0;
static uint64_t g_y4_yazan[ESP_MAX];
static int g_y4_yazan_n = 0;
static bool g_m1_prev = false;
static ULONGLONG g_m1_last_log = 0;
static int g_m1_acc_yaz = 0, g_m1_acc_tem = 0;

static void y4_flags_write(bool espOn, bool whOn)
{
    static ULONGLONG s_lastT = 0;
    ULONGLONG now = GetTickCount64();
    const bool changed = (whOn != g_m1_prev);
    if (s_lastT && (now - s_lastT) < 200 && !changed) return;
    s_lastT = now;

    g_y4_yazilan = 0; g_y4_temizlenen = 0; g_y4_bit = 0;
    if (!g_discovery_done) return;

    /* M1: 0x4000 yalniz anahtar ACIK ve ESP acikken yazilir. */
    const bool writeOn = espOn && whOn;

    uint64_t cur[ESP_MAX];
    int curN = 0;
    for (int i = 0; i < g_nE; i++) {
        if (g_aday[i]) cur[curN++] = g_e[i].ptr;
    }

    int hata = 0;
    __try {
        /* Onceki tur yazilan dugumlerden bit temizligi:
           - anahtar kapaliysa tum yazilmis dugumlerden,
           - anahtar acikken artik aday olmayanlardan. */
        for (int j = 0; j < g_y4_yazan_n; j++) {
            uint64_t p = g_y4_yazan[j];
            if (!p) continue;
            bool inCur = false;
            for (int k = 0; k < curN; k++) if (cur[k] == p) { inCur = true; break; }
            if (writeOn && inCur) continue;
            bool fok = false;
            uint32_t flags = lread32((uintptr_t)p + E1_OFS_FLAGS, &fok);
            if (!fok) continue;
            if (flags & E1_FLAG_WH) {
                uint32_t want = flags & ~E1_FLAG_WH;
                if (lwrite((uintptr_t)p + E1_OFS_FLAGS, &want, 4)) g_y4_temizlenen++;
            }
        }

        /* Aktif oyuncu adaylarina yaz / temizle. */
        for (int k = 0; k < curN; k++) {
            uintptr_t ep = (uintptr_t)cur[k];
            if (!ep) { hata++; continue; }
            bool fok = false;
            uint32_t flags = lread32(ep + E1_OFS_FLAGS, &fok);
            if (!fok) { hata++; continue; }
            if (flags & E1_FLAG_WH) g_y4_bit++;

            uint32_t want = writeOn ? (flags | E1_FLAG_WH) : (flags & ~E1_FLAG_WH);
            if (want == flags) continue;
            if (lwrite(ep + E1_OFS_FLAGS, &want, 4)) {
                if (writeOn) g_y4_yazilan++; else g_y4_temizlenen++;
            } else {
                hata++;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { hata++; }
    (void)hata;

    if (writeOn) {
        g_y4_yazan_n = 0;
        for (int k = 0; k < curN && k < ESP_MAX; k++) g_y4_yazan[g_y4_yazan_n++] = cur[k];
    }
    /* writeOn false iken liste korunur: temizlenemeyen dugum sonraki turda
       yeniden denenir; bit yoksa sayac artmaz. */

    g_m1_acc_yaz += g_y4_yazilan;
    g_m1_acc_tem += g_y4_temizlenen;
    if (changed) {
        g_m1_last_log = now;
        if (!whOn)
            e15_log("M1 anahtar=kapali yazilan=0 temizlenen=%d", g_y4_temizlenen);
        else
            e15_log("M1 anahtar=acik yazilan=%d temizlenen=%d",
                    g_y4_yazilan, g_y4_temizlenen);
        g_m1_acc_yaz = 0; g_m1_acc_tem = 0;
    } else if (!g_m1_last_log || (now - g_m1_last_log) >= 1000) {
        g_m1_last_log = now;
        e15_log("M1 anahtar=%s yazilan=%d temizlenen=%d",
                whOn ? "acik" : "kapali", g_m1_acc_yaz, g_m1_acc_tem);
        g_m1_acc_yaz = 0; g_m1_acc_tem = 0;
    }
    g_m1_prev = whOn;
}

/* ================= W2S =================
   Satir-vektor: clip[j] = sum_i v[i] * vp[i*4+j], vp = V * P.
   Konum olceksiz dunya birimi; ekran D3D viewport olculeriyle eslenir. */
static bool e15_matrix(float vp[16])
{
    if (!g_r2b_view || !g_r2b_proj) return false;
    float V[16], P[16];
    if (!lread((uintptr_t)g_r2b_view, V, sizeof(V)) ||
        !lread((uintptr_t)g_r2b_proj, P, sizeof(P))) return false;
    if (!e15_valid_view(V) || !e15_valid_proj(P)) return false;

    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            float s = 0.f;
            for (int k = 0; k < 4; k++) s += V[i * 4 + k] * P[k * 4 + j];
            vp[i * 4 + j] = s;
        }
    }
    return true;
}

static bool e15_w2s(const float vp[16], const float p[3],
                    float vpX, float vpY, float vpW, float vpH, ImVec2& o)
{
    float v[4] = { p[0], p[1], p[2], 1.f };
    float c[4];
    for (int j = 0; j < 4; j++) {
        float s = 0.f;
        for (int i = 0; i < 4; i++) s += v[i] * vp[i * 4 + j];
        c[j] = s;
    }
    if (!isfinite(c[0]) || !isfinite(c[1]) || !isfinite(c[2]) || !isfinite(c[3])) return false;
    if (!(c[3] > 0.01f)) return false;

    float nx = c[0] / c[3];
    float ny = c[1] / c[3];
    if (!isfinite(nx) || !isfinite(ny)) return false;

    float sx = vpX + (nx * 0.5f + 0.5f) * vpW;
    float sy = vpY + (1.f - (ny * 0.5f + 0.5f)) * vpH;
    if (!isfinite(sx) || !isfinite(sy)) return false;
    if (sx < -1.e5f || sx > 1.e5f || sy < -1.e5f || sy > 1.e5f) return false;

    o.x = sx;
    o.y = sy;
    return true;
}

/* ================= Kemik (bone) API: gercek poz/uzuv takibi =================
   acknex.dll export'lari (RVA = acknex_base + RVA). Iskelet, oyuncunun
   GERCEK kemik hiyerarsisinden (her kemik -> ust kemik) cizilir; boylece
   govde/uzuv hareketi oyuncuya gore degisir. API erisilemez veya okuma
   basarisiz olursa cagiran taraf sabit sekle duser. */
typedef int    (__cdecl *e15_ent_bones_t)(void* ent);
typedef int    (__cdecl *e15_ent_boneparent_t)(void* ent, int bone);
typedef float* (__cdecl *e15_vec_for_bone_t)(float* dest, void* ent, int bone);
typedef int    (__cdecl *e15_ent_var_t)(void* ent);   /* ent_vertices/frames/skins */

static e15_ent_bones_t      g_e15_ent_bones = nullptr;
static e15_ent_boneparent_t g_e15_ent_boneparent = nullptr;
static e15_vec_for_bone_t   g_e15_vec_for_bone = nullptr;
static e15_ent_var_t        g_e15_ent_vertices = nullptr;   /* rva 0xAE6C0 */
static e15_ent_var_t        g_e15_ent_frames   = nullptr;   /* rva 0xAF000 */
static e15_ent_var_t        g_e15_ent_skins    = nullptr;   /* rva 0xAF020 */
static int g_e15_bone_resolved = -1;   /* -1 cozulmedi, 0 basarisiz, 1 tamam */
static int g_e15_bone_lines = 0;       /* son basarili kemik cizgi sayisi */

static void e15_bone_resolve(void)
{
    if (g_e15_bone_resolved == 1) return;
    if (!g_acknex_base) return;   /* taban henuz yok; sonraki karede tekrar denenir */
    HMODULE hm = GetModuleHandleA("acknex.dll");
    if (!hm) return;
    BYTE* b = (BYTE*)(uintptr_t)g_acknex_base;
    g_e15_ent_bones      = (e15_ent_bones_t)(void*)(b + 0xAF3C0);
    g_e15_ent_boneparent = (e15_ent_boneparent_t)(void*)(b + 0xAF430);
    g_e15_vec_for_bone   = (e15_vec_for_bone_t)(void*)(b + 0xAA7D0);
    g_e15_ent_vertices   = (e15_ent_var_t)(void*)(b + 0xAE6C0);   /* ent_vertices */
    g_e15_ent_frames     = (e15_ent_var_t)(void*)(b + 0xAF000);   /* ent_frames   */
    g_e15_ent_skins      = (e15_ent_var_t)(void*)(b + 0xAF020);   /* ent_skins    */
    if (g_e15_ent_bones && g_e15_ent_boneparent && g_e15_vec_for_bone) {
        g_e15_bone_resolved = 1;
        e15_log("[BONE] api cozuldu=1 ent_bones=0x%llX parent=0x%llX vec=0x%llX vtx=0x%llX frm=0x%llX skn=0x%llX",
                (unsigned long long)(uintptr_t)g_e15_ent_bones,
                (unsigned long long)(uintptr_t)g_e15_ent_boneparent,
                (unsigned long long)(uintptr_t)g_e15_vec_for_bone,
                (unsigned long long)(uintptr_t)g_e15_ent_vertices,
                (unsigned long long)(uintptr_t)g_e15_ent_frames,
                (unsigned long long)(uintptr_t)g_e15_ent_skins);
    }
}

/* Bir node'un KEMIK tasiyan entity olup olmadigini bulur.
   Bazi karakterlerde iskelet node'un kendisinde degil, +0x64 isaret ettigi
   aktor entity'sindedir. Sira: node -> node+0x64 -> node+0x60. Ilk ent_bones>=2
   donen pointer dondurulur; hicbiri yoksa node'un kendisi (nb degeri ile). */
static void* e15_bone_entity(void* node, int* outNb)
{
    if (outNb) *outNb = 0;
    if (!node || !g_e15_ent_bones) return node;
    void* cand[3] = { node, nullptr, nullptr };
    uint32_t p64 = 0, p60 = 0; bool o64 = false, o60 = false;
    __try {
        p64 = lread32((uintptr_t)node + 0x64, &o64);
        p60 = lread32((uintptr_t)node + 0x60, &o60);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (o64 && p64 > 0x1000u && p64 < 0xF0000000u) cand[1] = (void*)(uintptr_t)p64;
    if (o60 && p60 > 0x1000u && p60 < 0xF0000000u) cand[2] = (void*)(uintptr_t)p60;
    for (int k = 0; k < 3; k++) {
        if (!cand[k]) continue;
        int nb = 0;
        __try { nb = g_e15_ent_bones(cand[k]); }
        __except (EXCEPTION_EXECUTE_HANDLER) { nb = 0; }
        if (nb >= 2 && nb <= 512) { if (outNb) *outNb = nb; return cand[k]; }
        if (k == 0 && outNb) *outNb = nb;   /* node'un kendi degeri (tani) */
    }
    return node;
}

/* Oyuncunun gercek kemik hiyerarsisini cizer. Iskelet CANLI (her karede
   kemiklerin guncel animasyon pozisyonu okunur) VE cizilen kutuya oturtulur;
   boylece oyuncu adim attiginda uzuvlar hareket eder ama iskelet kutunun
   disina tasmaz. En az bir cizgi cizildiyse true doner (aksi halde cagiran
   sabit sekle duser).
   NOT: acknex kemik indeksleri 1 TABANLIDIR (1..ent_bones). Kok kemigin
   ebeveyni 0'dir; "kemik 0" gecersiz oldugu icin par==0 atlanir (aksi halde
   kutu disina tassan sahte cizgi olusur). */
static bool e15_draw_bone_skeleton(ImDrawList* dl, void* ent, const float vp[16],
                                   float vpX, float vpY, float vpW, float vpH,
                                   float bl, float bt, float br, float bb,
                                   ImU32 col, float th)
{
    if (!dl || !ent || !g_e15_vec_for_bone || !g_e15_ent_bones ||
        !g_e15_ent_boneparent) return false;

    int nb = 0;
    /* Iskelet node'un kendisinde yoksa (+0x64/+0x60 hedefinde) aktor
       entity'sini bul; canli kemik okumasi bu pointer uzerinden yapilir. */
    void* bent = e15_bone_entity(ent, &nb);
    if (nb < 2 || nb > 512) {
        static ULONGLONG tBn = 0; const ULONGLONG nowBn = GetTickCount64();
        if ((nowBn - tBn) >= 1000) {
            tBn = nowBn;
            /* TANI: kemik yerine vertex/frame/skin sayilarini da raporla ->
               model kemik mi yoksa vertex animasyon mu kullaniyor kesinlesir. */
            int nv = -9, nf = -9, ns = -9;
            uint32_t p64 = 0, p60 = 0; bool o64 = false, o60 = false;
            __try {
                if (g_e15_ent_vertices) nv = g_e15_ent_vertices(ent);
                if (g_e15_ent_frames)   nf = g_e15_ent_frames(ent);
                if (g_e15_ent_skins)    ns = g_e15_ent_skins(ent);
                p64 = lread32((uintptr_t)ent + 0x64, &o64);
                p60 = lread32((uintptr_t)ent + 0x60, &o60);
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
            e15_log("[BONE] FAIL nb=%d ent=0x%llX verts=%d frames=%d skins=%d p64=0x%X p60=0x%X -> sabit sekle dusuldu",
                    nb, (unsigned long long)(uintptr_t)ent, nv, nf, ns,
                    (unsigned)(o64 ? p64 : 0u), (unsigned)(o60 ? p60 : 0u));
        }
        return false;
    }

    ImVec2 sp[520];
    int   par[520];
    bool  ok[520];
    float minx = 1.e30f, miny = 1.e30f, maxx = -1.e30f, maxy = -1.e30f;
    int valid = 0;

    /* 1. gecis: her kemigin ekran konumunu al, ekran bbox'ini hesapla */
    for (int i = 1; i <= nb; i++) {
        ok[i] = false; par[i] = 0;
        int p = 0;
        __try { p = g_e15_ent_boneparent(bent, i); }
        __except (EXCEPTION_EXECUTE_HANDLER) { p = 0; }
        par[i] = p;

        float w[3] = { 0.f, 0.f, 0.f };
        __try { g_e15_vec_for_bone(w, bent, i); }
        __except (EXCEPTION_EXECUTE_HANDLER) { continue; }
        if (!isfinite(w[0]) || !isfinite(w[1]) || !isfinite(w[2])) continue;

        ImVec2 s{};
        if (!e15_w2s(vp, w, vpX, vpY, vpW, vpH, s)) continue;
        sp[i] = s; ok[i] = true; valid++;
        if (s.x < minx) minx = s.x;
        if (s.y < miny) miny = s.y;
        if (s.x > maxx) maxx = s.x;
        if (s.y > maxy) maxy = s.y;
    }
    if (valid < 2) {
        static ULONGLONG tBv = 0; const ULONGLONG nowBv = GetTickCount64();
        if ((nowBv - tBv) >= 1000) {
            tBv = nowBv;
            e15_log("[BONE] FAIL nb=%d valid=%d -> sabit sekle dusuldu (kemik ekrana izdusmedi)",
                    nb, valid);
        }
        return false;
    }

    /* 2. gecis: GERCEK ekran konumlariyla ciz (normalize ETME).
       Kemikler vec_for_bone -> world_to_screen ile geldigi icin oyuncu
       hareket/animasyon yaptikca iskelet de gercekten hareket eder. */
    (void)bl; (void)bt; (void)br; (void)bb;
    const float spanX = (maxx - minx) > 1.f ? (maxx - minx) : 1.f;
    const float spanY = (maxy - miny) > 1.f ? (maxy - miny) : 1.f;

    int drawn = 0;
    for (int i = 1; i <= nb; i++) {
        if (!ok[i]) continue;
        const int p = par[i];
        if (p < 1 || p > nb || p == i || !ok[p]) continue;   /* kok (par=0) atlanir */
        dl->AddLine(sp[i], sp[p], col, th);
        drawn++;
    }
    g_e15_bone_lines = drawn;

    /* TANI: saniyede bir kemik canlilik kaniti (nb/valid/cizgi/kok+mids konum) */
    {
        static ULONGLONG tBone = 0;
        const ULONGLONG nowB = GetTickCount64();
        if ((nowB - tBone) >= 1000) {
            tBone = nowB;
            float w1[3] = { 0,0,0 }, wm[3] = { 0,0,0 };
            __try {
                g_e15_vec_for_bone(w1, bent, 1);
                g_e15_vec_for_bone(wm, bent, nb / 2);
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
            e15_log("[BONE] nb=%d valid=%d cizgi=%d ent=0x%llX kok=(%.0f,%.0f,%.0f) orta=(%.0f,%.0f,%.0f) span=(%.0f,%.0f)",
                    nb, valid, drawn, (unsigned long long)(uintptr_t)ent,
                    w1[0], w1[1], w1[2], wm[0], wm[1], wm[2],
                    spanX, spanY);
        }
    }
    return drawn > 0;
}

/* ================= K3: kafa ustu avatar dokusu =================
   D3DXCreateTextureFromFileExA d3dx9_*.dll'den dinamik cozulur.
   Doku yol degisince veya cihaz kaybinda birakilip yeniden yuklenir. */
typedef HRESULT (WINAPI *PFN_D3DXCreateTextureFromFileExA)(
    IDirect3DDevice9* pDevice, LPCSTR pSrcFile, UINT Width, UINT Height,
    UINT MipLevels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool,
    DWORD Filter, DWORD MipFilter, D3DCOLOR ColorKey, void* pSrcInfo,
    void* pPalette, LPDIRECT3DTEXTURE9* ppTexture);

static HMODULE g_d3dx_mod = nullptr;
static PFN_D3DXCreateTextureFromFileExA g_d3dx_create = nullptr;
static bool g_d3dx_tried = false;

static LPDIRECT3DTEXTURE9 g_avatar_tex = nullptr;
static bool g_avatar_tex_ok = false;
static bool g_avatar_tex_attempted = false;
static char g_avatar_tex_path[260] = { 0 };
static IDirect3DDevice9* g_avatar_dev = nullptr;

static void avatar_tex_drop(void)
{
    if (g_avatar_tex) {
        __try { g_avatar_tex->Release(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { }
        g_avatar_tex = nullptr;
    }
    g_avatar_tex_ok = false;
    g_avatar_tex_attempted = false;
    g_avatar_tex_path[0] = 0;
}

static void avatar_tex_release_all(void)
{
    avatar_tex_drop();
    g_avatar_dev = nullptr;
}

static IDirect3DDevice9* avatar_device(void)
{
    uint64_t ev = g_r2b_ev;
    if (!ev) {
        HMODULE hm = GetModuleHandleA("acknex.dll");
        if (hm) ev = (uint64_t)(uintptr_t)hm + 0x251770;
    }
    if (!ev) return nullptr;
    bool ok = false;
    uint32_t p = lread32((uintptr_t)(ev + 0xA9C), &ok);
    if (!ok || p < 0x10000) return nullptr;
    return (IDirect3DDevice9*)(uintptr_t)p;
}

static bool avatar_d3dx_ready(void)
{
    if (g_d3dx_create) return true;
    if (g_d3dx_tried) return false;
    g_d3dx_tried = true;
    char name[32];
    for (int v = 43; v >= 24; v--) {
        snprintf(name, sizeof(name), "d3dx9_%d.dll", v);
        HMODULE hm = LoadLibraryA(name);
        if (!hm) continue;
        FARPROC fp = GetProcAddress(hm, "D3DXCreateTextureFromFileExA");
        if (fp) {
            g_d3dx_mod = hm;
            g_d3dx_create = (PFN_D3DXCreateTextureFromFileExA)fp;
            return true;
        }
        FreeLibrary(hm);
    }
    return false;
}

static void avatar_ensure_texture(bool devLost)
{
    if (devLost) return;
    IDirect3DDevice9* dev = avatar_device();
    if (!dev) {
        if (g_avatar_dev || g_avatar_tex) avatar_tex_release_all();
        return;
    }
    if (g_avatar_dev != dev) {
        avatar_tex_release_all();
        g_avatar_dev = dev;
    }
    const char* path = cfg.avatarPath;
    if (!path || !*path) {
        if (g_avatar_tex || g_avatar_tex_attempted) avatar_tex_drop();
        return;
    }
    if (g_avatar_tex_attempted &&
        strncmp(g_avatar_tex_path, path, sizeof(g_avatar_tex_path) - 1) == 0)
        return;
    if (g_avatar_tex || g_avatar_tex_attempted) avatar_tex_drop();
    strncpy(g_avatar_tex_path, path, sizeof(g_avatar_tex_path) - 1);
    g_avatar_tex_path[sizeof(g_avatar_tex_path) - 1] = 0;
    g_avatar_tex_attempted = true;
    g_avatar_tex_ok = false;
    if (!avatar_d3dx_ready()) return;

    LPDIRECT3DTEXTURE9 tex = nullptr;
    HRESULT hr = E_FAIL;
    __try {
        hr = g_d3dx_create(dev, g_avatar_tex_path,
                           (UINT)-1, (UINT)-1, (UINT)-1, 0,
                           D3DFMT_UNKNOWN, D3DPOOL_MANAGED,
                           (DWORD)-1, (DWORD)-1, 0,
                           nullptr, nullptr, &tex);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        hr = E_FAIL;
        tex = nullptr;
    }
    if (SUCCEEDED(hr) && tex) {
        g_avatar_tex = tex;
        g_avatar_tex_ok = true;
    } else {
        if (tex) {
            __try { tex->Release(); }
            __except (EXCEPTION_EXECUTE_HANDLER) { }
        }
        g_avatar_tex = nullptr;
        g_avatar_tex_ok = false;
    }
}

/* ================= cihaz kaybi ================= */
static int  g_device_lost_count = 0;
static bool g_dev_lost_skip = false;

void esp_e15_device_reset(void)
{
    g_device_lost_count++;
    g_dev_lost_skip = true;
    avatar_tex_release_all();
}

/* ================= offset anahtari bilgi logu ================= */
static void load_offsets_key(void)
{
    static bool loaded = false;
    if (loaded) return;
    loaded = true;

    HMODULE hm = GetModuleHandleA("acknex.dll");
    if (!hm) return;
    MODULEINFO mi;
    if (!K32GetModuleInformation(GetCurrentProcess(), hm, &mi, sizeof(mi))) return;
    uint64_t size = (uint64_t)mi.SizeOfImage;

    FILE* f = fopen("C:\\zula\\offsets.ini", "r");
    if (!f) {
        e15_log("[R2c] offsets.ini yok (size=0x%llX)", (unsigned long long)size);
        return;
    }
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "acknex_ver=", 11) != 0) continue;
        char* val = line + 11;
        while (*val == ' ' || *val == '\t') val++;
        char* end = val;
        while (*end && *end != '\r' && *end != '\n' && *end != ' ' && *end != '\t') end++;
        *end = '\0';
        if (!val[0]) continue;
        const char* us = strrchr(val, '_');
        uint64_t keySize = 0;
        bool parsed = (us && us[1]);
        if (parsed) keySize = _strtoui64(us + 1, NULL, 16);
        if (parsed && keySize == size)
            e15_log("[R2c] anahtar=%s (SizeOfImage=0x%llX eslesti)", val, (unsigned long long)size);
        else
            e15_log("[R2c] anahtar REDDEDILDI: %s (beklenen=0x%llX anahtar=0x%llX)",
                    val, (unsigned long long)size, (unsigned long long)keySize);
    }
    fclose(f);
}

/* ================= E-ESP1 cizim katmani =================
   Yalniz cizim: projeksiyon (e15_matrix/e15_w2s) ve aday suzgeci
   (z_select_candidates) DEGISMEZ.
   Govde geometrisi: konum kafada -> kutu ustu = pos + 10 birim,
   alt = ust - 175 birim asagi, genislik = 0.50 * yukseklik.
   Piksel yuksekligi 8*S altinda ise kutu yerine 3px nokta + isim.
   Her oge ayri anahtara bagli: kutu, dolgu, snapline, isim, mesafe, hp. */

float g_e15_last_ms = 0.f;
int   g_e15_nodes   = 0;
int   g_e15_drawn   = 0;

int   g_e15_stat_proj=0, g_e15_stat_box=0, g_e15_stat_fill=0, g_e15_stat_snap=0;
int   g_e15_stat_name=0, g_e15_stat_dist=0, g_e15_stat_hp=0, g_e15_stat_hp_valid=0;
int   g_e15_stat_dot=0, g_e15_stat_head=0, g_e15_stat_shadow=0, g_e15_stat_dash=0;
int   g_e15_stat_team=0, g_e15_stat_enemy=0, g_e15_stat_unk=0, g_e15_stat_noviz=0;
int   g_e15_stat_circle=0, g_e15_stat_cross=0, g_e15_stat_mono=0;
int   g_e15_stat_weapon=0, g_e15_stat_arrow=0, g_e15_stat_aim=0;
int   g_e15_stat_aim_circle=0, g_e15_stat_filt_enemy=0, g_e15_stat_filt_team=0;
int   g_e15_stat_filt_self=0, g_e15_stat_visfade=0, g_e15_stat_behind=0;
int   g_e15_stat_hud=0, g_e15_stat_hidemenu=0, g_e15_stat_skel=0;
int   g_e15_reads_s=0, g_e15_aim_target_ok=0;
float g_e15_stat_thick=0.f, g_e15_stat_font=0.f, g_e15_stat_namew=0.f;
float g_e15_stat_circle_r=0.f, g_e15_stat_cross_len=0.f, g_e15_stat_cross_gap=0.f;
float g_e15_stat_h_near=0.f, g_e15_stat_h_far=0.f;
float g_e15_stat_aim_r=0.f;

static bool g_e15_force_calib = false;

/* M2/M3/M4 tani ve sureklilik durumu */
static int  g_m2_aday = 0, g_m2_gecen = 0, g_m2_cizilen = 0;
static const char* g_m2_neden = "yok";
static int  g_m3_butce_cizim = 0;
static volatile LONG g_m3_exc_say = 0;
static int  g_m4_ticks = 0, g_m4_zero = 0, g_m4_sum = 0;
static ULONGLONG g_m4_last = 0;
static bool g_m4_started = false, g_m4_done = false;
static ULONGLONG g_m2_last_zero_log = 0;

static void m4_update(bool active, int aday, int gecen, int cizilen)
{
    if (g_m4_done) return;
    if (!active) return;
    const ULONGLONG now = GetTickCount64();
    if (!g_m4_started) {
        g_m4_started = true;
        g_m4_last = now;
        return;
    }
    if (now - g_m4_last < 1000) return;
    g_m4_last = now;
    g_m4_ticks++;
    g_m4_sum += cizilen;
    if (cizilen == 0) g_m4_zero++;
    e15_log("M4-N n=%d aday=%d gecen=%d cizilen=%d sifir_kare=%d",
            g_m4_ticks, aday, gecen, cizilen, g_m4_zero);
    if (g_m4_ticks >= 30) {
        g_m4_done = true;
        const double ort = (double)g_m4_sum / (double)g_m4_ticks;
        e15_log("M4 sifir_kare=%d ort_cizilen=%.1f", g_m4_zero, ort);
    }
}

void esp_e15_force_calib_log(void)
{
    g_e15_force_calib = true;
}

static const float E15_SNAP_ALPHA = 0.35f;
static const float E15_FILL_ALPHA = 0.08f;
static const float E15_BODY_TOP = 10.f;    /* pos + 10 birim (yukari) */

/* G2: dinamik kutu H ve genislik orani; cfg.boxH/cfg.boxRatio slider,
   cfg.boxAuto acikken H_tahmin = 1.08*(kamera_z - pos_z) 40..400. */
static float g_g2_h_est = 210.f;
static float g_g2_h_used = 210.f;
static float g_g2_ratio_used = 0.42f;
static bool  g_g2_est_logged = false;

struct DrawItem {
    int idx;
    int score;          /* W3/W4: puan (5 px dedupe icin) */
    float dist;
    ImVec2 top;
    ImVec2 bot;
    float topY;
    float botY;
    float h;
    float halfW;
    bool sphere;        /* bomba: kutu yerine kirmizi top (merkez=top) */
};

/* ================= K1: entity sinir alani taramasi =================
   Birincil (fixed-point): +0x68..+0x7C, 6 x int32 /1024 =
   min(x,y,z), max(x,y,z); z ekseni Y_up (dikey).
   Eski float tarayicisi (0x00..0x400 arasi 6 ardisik float) yalniz
   yedek/tani olarak korunur ve geometri icin KULLANILMAZ. */
#define E15_OFS_BOUNDS_FP 0x68u
static uint32_t g_bounds_ofs = E15_OFS_BOUNDS_FP;
static int g_bounds_tutan = 0;
static int g_bounds_model_tutarli = 0;
static bool g_bounds_scanned = false;
static ULONGLONG g_bounds_last_scan = 0;
static int g_bounds_fp_anomali = 0;
/* Eski float taramasi (yedek/tani) */
static uint32_t g_bounds_old_ofs = 0;
static int g_bounds_old_tutan = 0;
static int g_bounds_old_model_tutarli = 0;

/* Eski float dogrulayici (yedek tarama icin korunur). */
static bool e15_bounds_valid(const float b[6])
{
    for (int i = 0; i < 6; i++) if (!isfinite(b[i])) return false;
    if (!(b[0] < b[1] && b[2] < b[3] && b[4] < b[5])) return false;
    const float sx = b[1] - b[0];
    const float sy = b[3] - b[2];
    const float sz = b[5] - b[4];
    if (sx < 1.f || sx > 500.f) return false;
    if (sy < 1.f || sy > 500.f) return false;
    if (sz < 80.f || sz > 400.f) return false;
    return true;
}

/* Yeni: fixed-point sinir okuyucusu. Iki 3-vektor:
   b[0..2]=min(x,y,z), b[3..5]=max(x,y,z). */
static bool e15_bounds_fp_valid(const int32_t iv[6], float b[6], bool* anomaly)
{
    if (anomaly) *anomaly = false;
    if (!iv || !b) return false;
    for (int i = 0; i < 6; i++) {
        if (iv[i] < -524288 || iv[i] > 524288) {
            if (anomaly) *anomaly = true;
            return false;
        }
        b[i] = (float)iv[i] / 1024.f;
        if (!isfinite(b[i])) {
            if (anomaly) *anomaly = true;
            return false;
        }
    }
    if (!(b[0] < b[3] && b[1] < b[4] && b[2] < b[5])) {
        if (anomaly) *anomaly = true;
        return false;
    }
    const float sx = b[3] - b[0];
    const float sy = b[4] - b[1];
    const float sz = b[5] - b[2];
    if (!(sx >= 2.f && sx <= 300.f) ||
        !(sy >= 2.f && sy <= 300.f) ||
        !(sz >= 5.f && sz <= 300.f)) {
        if (anomaly) *anomaly = true;
        return false;
    }
    return true;
}

static bool e15_bounds_read(const Ent& e, float b[6], bool* anomaly)
{
    if (anomaly) *anomaly = false;
    if (!e.ptr) return false;
    const uint32_t off = g_bounds_ofs ? g_bounds_ofs : E15_OFS_BOUNDS_FP;
    int32_t iv[6] = { 0, 0, 0, 0, 0, 0 };
    if (!lread((uintptr_t)e.ptr + off, iv, sizeof(iv))) {
        if (anomaly) *anomaly = true;
        return false;
    }
    return e15_bounds_fp_valid(iv, b, anomaly);
}

struct BoundsGroup {
    char name[48];
    float b[6];
    int count;
};
static BoundsGroup g_bounds_groups[ESP_MAX];

/* Eski float tarayicisi icin tutarlilik (yalniz yedek/tani). */
static bool k1_bounds_old_consistent(int off)
{
    int gn = 0;
    for (int i = 0; i < g_nE; i++) {
        const Ent& e = g_e[i];
        if (!e.ptr || !e.name[0]) continue;
        float b[6];
        if (!lread((uintptr_t)e.ptr + (uintptr_t)off, b, sizeof(b))) continue;
        if (!e15_bounds_valid(b)) continue;
        int gi = -1;
        for (int k = 0; k < gn; k++) {
            if (strncmp(g_bounds_groups[k].name, e.name, 47) == 0) { gi = k; break; }
        }
        if (gi < 0) {
            if (gn >= ESP_MAX) continue;
            gi = gn++;
            memset(&g_bounds_groups[gi], 0, sizeof(g_bounds_groups[gi]));
            strncpy(g_bounds_groups[gi].name, e.name,
                    sizeof(g_bounds_groups[gi].name) - 1);
            memcpy(g_bounds_groups[gi].b, b, sizeof(b));
            g_bounds_groups[gi].count = 1;
        } else {
            for (int k = 0; k < 6; k++) {
                const float ref = g_bounds_groups[gi].b[k];
                const float tol = 0.25f * (fabsf(ref) > 1.f ? fabsf(ref) : 1.f);
                if (fabsf(b[k] - ref) > tol) return false;
            }
            g_bounds_groups[gi].count++;
        }
    }
    /* Ayni modelde karsilastirilabilir dugum varsa hepsi +-25% icinde
       kaldi; hic tekrar yoksa ihlal yok sayilir. */
    return true;
}

struct BoundsFPGroup {
    char name[48];
    float zmin, zmax, zspan;
};

/* Fixed-point sinirlarda ayni modelin dikey araligi +-25% (en az 5 birim)
   icinde mi? Yatay aralik model/poz varyantinda degisebilir. */
static bool k1_fp_bounds_consistent(int off)
{
    BoundsFPGroup groups[ESP_MAX];
    int gn = 0;
    for (int i = 0; i < g_nE; i++) {
        const Ent& e = g_e[i];
        if (!e.ptr || !e.isChar || !e.name[0]) continue;
        int32_t iv[6];
        float b[6];
        if (!lread((uintptr_t)e.ptr + (uintptr_t)off, iv, sizeof(iv))) continue;
        if (!e15_bounds_fp_valid(iv, b, nullptr)) continue;
        int gi = -1;
        for (int k = 0; k < gn; k++) {
            if (strncmp(groups[k].name, e.name, 47) == 0) { gi = k; break; }
        }
        const float zmin = b[2], zmax = b[5], zspan = zmax - zmin;
        if (gi < 0) {
            if (gn >= ESP_MAX) continue;
            gi = gn++;
            memset(&groups[gi], 0, sizeof(groups[gi]));
            strncpy(groups[gi].name, e.name, sizeof(groups[gi].name) - 1);
            groups[gi].zmin = zmin;
            groups[gi].zmax = zmax;
            groups[gi].zspan = zspan;
        } else {
            const float refz = groups[gi].zspan;
            float tol = 0.25f * (refz > 1.f ? refz : 1.f);
            if (tol < 5.f) tol = 5.f;
            if (fabsf(zmin - groups[gi].zmin) > tol ||
                fabsf(zmax - groups[gi].zmax) > tol ||
                fabsf(zspan - refz) > tol) return false;
        }
    }
    return gn > 0;
}

static void k1_fp_log_samples(void)
{
    int shown = 0;
    for (int i = 0; i < g_nE && shown < 4; i++) {
        const Ent& e = g_e[i];
        if (!e.isChar || !e.ptr) continue;
        int32_t iv[6] = { 0, 0, 0, 0, 0, 0 };
        float b[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };
        bool ok = false, an = false;
        if (lread((uintptr_t)e.ptr + E15_OFS_BOUNDS_FP, iv, sizeof(iv)))
            ok = e15_bounds_fp_valid(iv, b, &an);
        else
            an = true;
        const float sx = b[3] - b[0];
        const float sy = b[4] - b[1];
        const float sz = b[5] - b[2];
        e15_log("K1-FP ptr=0x%llX name=%s ok=%d anom=%d z=%.2f..%.2f span=(%.2f,%.2f,%.2f)",
                (unsigned long long)e.ptr, e.name, ok ? 1 : 0, an ? 1 : 0,
                b[2], b[5], sx, sy, sz);
        shown++;
    }
}

static void k1_bounds_update(void)
{
    const ULONGLONG now = GetTickCount64();
    if (g_bounds_scanned && (now - g_bounds_last_scan) < 2000) return;
    g_bounds_scanned = true;
    g_bounds_last_scan = now;

    g_bounds_ofs = E15_OFS_BOUNDS_FP;
    g_bounds_tutan = 0;
    g_bounds_model_tutarli = 0;
    g_bounds_fp_anomali = 0;
    g_bounds_old_ofs = 0;
    g_bounds_old_tutan = 0;
    g_bounds_old_model_tutarli = 0;
    if (g_nE < 1) return;

    static int counts[257];
    static int fp_counts[257];
    memset(counts, 0, sizeof(counts));
    memset(fp_counts, 0, sizeof(fp_counts));
    static uint8_t blk[0x400 + 24];
    const size_t blkBytes = 0x400 + 24;
    for (int i = 0; i < g_nE; i++) {
        const Ent& e = g_e[i];
        if (!e.ptr) continue;
        if (!lread((uintptr_t)e.ptr, blk, blkBytes)) continue;
        for (int oi = 0; oi <= 0x400 / 4; oi++) {
            float bf[6];
            memcpy(bf, blk + oi * 4, sizeof(bf));
            if (e15_bounds_valid(bf)) counts[oi]++;
            if (e.isChar) {
                int32_t iv[6];
                memcpy(iv, blk + oi * 4, sizeof(iv));
                float bf6[6];
                if (e15_bounds_fp_valid(iv, bf6, nullptr)) fp_counts[oi]++;
            }
        }
    }

    /* Eski float yedek taramasi: yalniz tani/kanit. */
    int cand[257], cn = 0;
    for (int oi = 0; oi <= 0x400 / 4; oi++)
        if (counts[oi] >= 6) cand[cn++] = oi;
    if (cn > 0) {
        for (int a = 1; a < cn; a++) {
            const int v = cand[a];
            int b = a - 1;
            while (b >= 0 && counts[cand[b]] < counts[v]) {
                cand[b + 1] = cand[b];
                b--;
            }
            cand[b + 1] = v;
        }
        g_bounds_old_ofs = (uint32_t)(cand[0] * 4);
        g_bounds_old_tutan = counts[cand[0]];
        g_bounds_old_model_tutarli = 0;
        for (int a = 0; a < cn && a < 64; a++) {
            const int off = cand[a] * 4;
            if (k1_bounds_old_consistent(off)) {
                g_bounds_old_ofs = (uint32_t)off;
                g_bounds_old_tutan = counts[cand[a]];
                g_bounds_old_model_tutarli = 1;
                break;
            }
        }
    }

    /* Birincil fixed-point taramasi: bilinen +0x68 adayi once denenir. */
    const int knownOi = (int)(E15_OFS_BOUNDS_FP / 4u);
    if (fp_counts[knownOi] >= 1 &&
        k1_fp_bounds_consistent((int)E15_OFS_BOUNDS_FP)) {
        g_bounds_ofs = E15_OFS_BOUNDS_FP;
        g_bounds_tutan = fp_counts[knownOi];
        g_bounds_model_tutarli = 1;
    } else {
        int fpcand[257], fcn = 0;
        for (int oi = 0; oi <= 0x400 / 4; oi++)
            if (fp_counts[oi] >= 1) fpcand[fcn++] = oi;
        for (int a = 1; a < fcn; a++) {
            const int v = fpcand[a];
            int b = a - 1;
            while (b >= 0 && fp_counts[fpcand[b]] < fp_counts[v]) {
                fpcand[b + 1] = fpcand[b];
                b--;
            }
            fpcand[b + 1] = v;
        }
        for (int a = 0; a < fcn && a < 64; a++) {
            const int off = fpcand[a] * 4;
            if (k1_fp_bounds_consistent(off)) {
                g_bounds_ofs = (uint32_t)off;
                g_bounds_tutan = fp_counts[fpcand[a]];
                g_bounds_model_tutarli = 1;
                break;
            }
        }
    }
    if (!g_bounds_tutan) {
        g_bounds_ofs = E15_OFS_BOUNDS_FP;
        g_bounds_tutan = fp_counts[knownOi];
    }

    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isChar || !g_e[i].ptr) continue;
        float b[6];
        bool an = false;
        if (!e15_bounds_read(g_e[i], b, &an) && an) g_bounds_fp_anomali++;
    }
    k1_fp_log_samples();
}

/* K2/K3 kanit durumu */
static bool g_k2_path_bounds = false;
static int  g_k2_bounds_items = 0, g_k2_fallback_items = 0;
static int  g_avatar_drawn = 0;
static float g_avatar_last_size = 28.f;
static int  g_nade_warn = 0;        /* bu karede verilen bomba uyarisi sayisi */

/* E-ESP1 renkleri (N) artik cfg.colEnemy/colTeamC/colUnkC'den okunur;
   menuden degistirilebilir. Varsayilanlar #D9614F / #7FB98A / #9A9AA0. */
static const uint32_t E15_TEAM_BIT = 0x100u;   /* +0x34: eski aday (kullanilmiyor) */

enum E15Kind { E15_UNK = 0, E15_ENEMY = 1, E15_TEAM = 2 };

static ImU32 e15_rgba(const int c[3], int a)
{
    return IM_COL32(c[0], c[1], c[2], a);
}

static const int* e15_kind_rgb(int kind)
{
    /* Menude secilen gercek RGB (cfg.colEnemy/colTeamC/colUnkC) kullanilir.
       Sabit palet yerine kullanici renkleri gecerli olur. */
    static int s_enemy[3], s_team[3], s_unk[3];
    const float* c = (kind == E15_ENEMY) ? cfg.colEnemy
                   : (kind == E15_TEAM)  ? cfg.colTeamC
                                         : cfg.colUnkC;
    int* d = (kind == E15_ENEMY) ? s_enemy
           : (kind == E15_TEAM)  ? s_team
                                 : s_unk;
    for (int i = 0; i < 3; i++) {
        float f = c[i];
        if (!isfinite(f) || f < 0.f) f = 0.f;
        if (f > 1.f) f = 1.f;
        d[i] = (int)(f * 255.f + 0.5f);
    }
    return d;
}

/* W1: hp == 0 okunabilir (ceset); 1..150 gecerli, digerleri yok sayilir. */
static bool e15_hp_raw(const Ent& e, int32_t* out)
{
    if (!out || !g_w1_hp_ofs || !e.ptr) return false;
    int32_t v = 0;
    if (!lread((uintptr_t)e.ptr + g_w1_hp_ofs, &v, sizeof(v))) return false;
    if (v < 0 || v > W1_HP_MAX) return false;
    *out = v;
    return true;
}

static bool e15_hp_read(const Ent& e, int32_t* out)
{
    int32_t v = 0;
    if (!e15_hp_raw(e, &v) || v <= 0) return false;
    *out = v;
    return true;
}

/* esp_vis ileri bildirimi: aim_tick de ESP ile ayni tek yolu kullanir. */
enum esp_vis_t { ESP_HIDDEN = 0, ESP_VISIBLE = 1, ESP_THROUGH_WALL = 2 };
static int       g_vis_last_kind = E15_UNK;  /* son esp_vis_raw/esp_vis takim sinifi */
static esp_vis_t esp_vis_raw(const Ent& e);
static void      esp_vis_new_frame(void);

/* ================= TEAM CHECK =================
   P1: player (EV+0x9B4) dogrulama (null/heap/actor/model). Gecmezse
       kontrol kapali, tum actor'lar cizilir.
   P2: aday alan secimi (farkli>=1, esit<toplam, kendi 1..8, sabit,
       oran 0.20..0.80). Reddedilirse model; model de olmazsa kapali.
   P3: yon dogrulamasi (cizilen==farkli), ters ise cevir.
   P4: bekci (actor>0 && cizilen==0 -> 3 kare -> 60 kare kapali, yeniden dene).
   D1-D5/P6 degismezleri uygulanir. */
#define TC_FIELDS 0x200            /* 0x800 / 4 */
#define TC_BYTES  0x800
#define TC_MAXN   64
#define TC_SCAN_MS 500

static uint32_t g_tc_player_ptr = 0;
static uint32_t g_tc_team_ofs = 0;
static int      g_tc_own_team = 0;
static int      g_tc_source = 0;   /* 0=kapali, 1=alan, 2=model */
static int      g_tc_range_ok = 0;
static int      g_tc_scans = 0;
static char     g_tc_prefix[32] = { 0 };
static ULONGLONG g_tc_last_scan = 0;
static int      g_tc_invert = 0;   /* P3: yon ters (deterministik modda kullanilmaz) */

/* DETERMINISTIK KILIT: dogrulanan (offset, kendi deger) bir kez kilitlenir;
   kilitli iken yeniden taranmaz ve karar takla atmaz. Yalnizca yerel oyuncu
   pointer'i degisince VEYA kilitli alan kalici okunamaz hale gelince sifirlanir. */
static int      g_tc_lock = 0;          /* 1: kilitli */
static int      g_tc_lock_streak = 0;   /* ardisik ayni (ofs,own) dogrulama sayaci */
static uint32_t g_tc_lock_ofs = 0;      /* kilitli offset */
static int      g_tc_lock_own = 0;      /* kilitli kendi takim degeri */
static uint32_t g_tc_cand_ofs = 0;      /* streak adayi offset */
static int      g_tc_cand_own = 0;      /* streak adayi own */
static int      g_p3_read_ok = 0;       /* bu karede kilitli alandan gecerli okuma */
static int      g_p3_read_bad = 0;      /* bu karede kilitli alandan gecersiz okuma */
#define TC_LOCK_CONFIRM 3               /* kilit icin ardisik dogrulama sayisi */

/* ================= KANITLI teamOff + guven sayaci =================
   offsets.ini teamOff=<hex> yalnizca 1 bayt hizali 3 yonlu diff + T1-T5
   kanitiyla yazilir. Kanit yoksa g_team_safe=1: takim filtresi KAPALI,
   hatali renk basilmz. Guven duserse otomatik guvenli moda doner. */
static uint32_t g_proven_team_off = 0;
static int      g_proven_team_w   = 1;    /* 1 / 2 / 4 bayt */
static int      g_team_trust      = 0;
static int      g_team_safe       = 1;    /* 1 = guvenli mod (filtre kapali) */
static int32_t  g_team_own_val    = -1;
static bool     g_team_ini_read   = false;
static uint32_t g_esp_dead_off    = 0;    /* offsets.ini deadOff= (opsiyonel) */
#define TEAM_TRUST_MAX 10
#define TEAM_TRUST_ON  3
static void v0_log(const char* fmt, ...);

static int      g_p1_valid = 0;
static int      g_p1_control = 0;  /* 1 aktif, 0 kapali */
static uint32_t g_p1_player = 0;

static int      g_p2_farkli = 0;
static int      g_p2_esit = 0;
static char     g_p2_aday[256] = { 0 };
static char     g_p2dbg[240] = { 0 };    /* P2 tani: pv 1..8 alanlar + red nedeni */
static char     g_p2dbg8c[160] = { 0 };  /* P2 tani: 0x8C degerleri (idx0 + adaylar) */
static int      g_p2dbg_n = 0;

static int      g_p3_cizilen = 0;
static int      g_p3_beklenen = 0;
static const char* g_p3_yon = "dogru";
static int      g_p3_draw_esit = 0;
static int      g_p3_draw_farkli = 0;
static int      g_p3_ters_streak = 0;   /* P3: ard arda ters gorunum kare sayaci */
static int      g_p3_tutar_streak = 0;  /* P3: ard arda tutarsizlik kare sayaci */

/* P3 histerezis: tek kare sapmasi yon cevirmez / kontrolu kapatmaz. */
#define P3_INVERT_FRAMES 8
#define P3_TUTAR_FRAMES  20

static int      g_p4_sifir_kare = 0;
static int      g_p4_devre_disi = 0; /* kalan kare */
static int      g_p4_deneme = 0;
static int      g_p4_zero_streak = 0;
static ULONGLONG g_p4_window_start = 0; /* P4: 30 sn penceresi */
static int      g_p4_window_retries = 0; /* P4: pencere basina en fazla 2 deneme */

static int      g_p6_self_dusen = 0;
static int      g_p6_self_cizilen = 0;

struct TcSnap { uint32_t ptr; uint8_t buf[TC_BYTES]; };
static TcSnap  g_tc_snap[TC_MAXN];
static int     g_tc_snap_n = 0;
static uint8_t g_tc_cur[TC_MAXN][TC_BYTES];
static uint8_t g_tc_prev[TC_MAXN][TC_BYTES];
static uint32_t g_tc_ptrs[TC_MAXN];

static bool tc_ptr_ok(uint32_t p)
{
    if (p < 0x10000u) return false;
    uint32_t model = 0;
    return lread((uintptr_t)p + E1_OFS_MODEL, &model, sizeof(model)) &&
           model >= 0x10000u;
}

static bool p1_heap_ok(uint32_t p)
{
    if (p < 0x10000u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    __try {
        if (!VirtualQuery((LPCVOID)(uintptr_t)p, &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
        /* heap/module icinde: okunabilir herhangi bir commitli bolge kabul */
        return (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                               PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                               PAGE_EXECUTE_WRITECOPY)) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool p1_validate_player(uint32_t p)
{
    if (!p) return false;
    if (!p1_heap_ok(p)) return false;
    uint32_t model = 0;
    if (!lread((uintptr_t)p + E1_OFS_MODEL, &model, sizeof(model))) return false;
    if (model == 0) return false; /* model (+0x0C, gercek alan) != 0 */
    uint32_t flags = 0;
    if (!lread((uintptr_t)p + E1_OFS_FLAGS, &flags, sizeof(flags))) return false;
    if ((flags & G3_ACTOR_BIT) == 0) return false;
    return true;
}

static bool tc_seen_char_ptr(uint32_t p)
{
    if (!p) return false;
    for (int i = 0; i < g_nE; i++)
        if (g_e[i].isChar && g_e[i].ptr == (uint64_t)p) return true;
    return false;
}

/* Yerel oyuncunun GOVDE (CHAR_*) mesh dugumu. Yerel oyuncunun FPS_* dugumu
   FARKLI struct tipindedir; takim alani (0x8C) orada 0 kalir ve alan taramasi
   index0'i ayni tipte karsilastirmadigindan hicbir aday bulamaz (kaynak=kapali)
   -> tum oyuncular UNK olur ve takim filtresi devre disi kalir. Karakter adlari
   bir macta tekil oldugundan FPS_<X> -> CHAR_<X> eslemesi guvenlidir. */
static uint32_t tc_local_body_ptr(uint32_t selfPtr)
{
    if (!selfPtr) return 0;
    const char* sn = 0;
    for (int i = 0; i < g_nE; i++)
        if (g_e[i].ptr == (uint64_t)selfPtr) { sn = g_e[i].name; break; }
    if (!sn || !*sn) return 0;
    if (strncmp(sn, "FPS_", 4) != 0) return 0;   /* FPS degilse donusum gerekmez */
    const char* tok = sn + 4;
    const char* cut = strstr(tok, "_MESH");
    size_t tl = cut ? (size_t)(cut - tok) : strlen(tok);
    if (tl == 0 || tl > 32) return 0;
    char want[48];
    int wn = snprintf(want, sizeof(want), "CHAR_%.*s", (int)tl, tok);
    if (wn <= 0) return 0;
    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isChar) continue;
        if (strncmp(g_e[i].name, want, (size_t)wn) == 0)
            return (uint32_t)g_e[i].ptr;
    }
    return 0;
}

static uint32_t tc_local_char_ptr(void)
{
    /* Oncelik 1: self isaretli yerel mesh dugumu. Self dugumu FPS_* ise ayni
       karakterin CHAR_* govde dugumu tercih edilir (takim alani icin dogru
       struct). Oncelik 2: kameraya/yerel BBOX'a en yakin CHAR dugumu (45 birim). */
    for (int i = 0; i < g_nE; i++) {
        if (g_e[i].isChar && g_e[i].self && !g_e[i].zeroPos) {
            uint32_t sp = (uint32_t)g_e[i].ptr;
            uint32_t body = tc_local_body_ptr(sp);
            return body ? body : sp;
        }
    }

    /* Oncelik 2: kameraya / yerel BBOX'a en yakin CHAR dugumu (45 birim). */
    int best = -1;
    float bestD = 1.e30f;
    if (!g_cam_ok && !g_local_ok) return 0;
    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isChar || g_e[i].zeroPos) continue;
        /* Yerel govde kameraya / yerel BBOX'a cok yakin olmalidir. Uzak
           bir dusmani "kendi oyuncu" sanmak D1/D2'yi bozdigindan 45 birim
           siniri asan adaylar reddedilir. */
        float dcam = g_e[i].hasCamDist ? g_e[i].camDist : 1.e30f;
        float dloc = 1.e30f;
        if (g_local_ok) {
            float dx = g_e[i].p[0] - g_local_pos[0];
            float dy = g_e[i].p[1] - g_local_pos[1];
            float dz = g_e[i].p[2] - g_local_pos[2];
            dloc = sqrtf(dx * dx + dy * dy + dz * dz);
        }
        float d = dcam < dloc ? dcam : dloc;
        if (!isfinite(d) || d > G1_CAM_DIST) continue;
        if (d < bestD) { bestD = d; best = i; }
    }
    if (best < 0) return 0;
    {
        uint32_t rp = (uint32_t)g_e[best].ptr;
        uint32_t body = tc_local_body_ptr(rp);
        return body ? body : rp;
    }
}

static uint32_t tc_resolve_player(void)
{
    /* P1: once yerel CHAR mesh dugumu (self), sonra EV+0x9B4. Alan taramasi
       index0'i diger mesh dugumleriyle karsilastirdigindan index0 mesh
       dugumu olmalidir; EV+0x9B4 konteyneri farkli struct oldugundan alan
       eslesmez. Bu yuzden mesh dugumu oncelikli denenir. */
    uint32_t lp = tc_local_char_ptr();
    if (lp && p1_validate_player(lp)) {
        g_p1_player = lp;
        g_p1_valid = 1;
        return lp;
    }

    /* Yedek: dogrulanmis EV+0x9B4 oyuncu pointeri. */
    uint32_t p = g_g1_plr_ptr;
    if (p && p1_validate_player(p)) {
        g_p1_player = p;
        g_p1_valid = 1;
        return p;
    }

    if (!g_p1_player) g_p1_player = p ? p : lp;
    g_p1_valid = 0;
    return 0;
}

static void tc_model_prefix(const char* name, char* out, size_t n)
{
    if (!out || n < 2) return;
    out[0] = 0;
    if (!name || !*name || !e15_is_char_player(name)) return;
    const char* cut = strstr(name, "_MESH");
    size_t len = cut ? (size_t)(cut - name) : strlen(name);
    if (len >= n) len = n - 1;
    memcpy(out, name, len);
    out[len] = 0;
}

static void tc_read_prefix_from(uint32_t ptr, char* out, size_t n)
{
    if (!out || n < 2) return;
    out[0] = 0;
    if (!ptr) return;
    bool ok = false;
    uint32_t model = lread32((uintptr_t)ptr + E1_OFS_MODEL, &ok);
    if (!ok || model < 0x10000u) return;
    char nm[48] = { 0 };
    if (!e15_model_name(model, nm, sizeof(nm))) return;
    tc_model_prefix(nm, out, n);
}

static void team_check_update(void)
{
    if (!g_discovery_done) return;
    const ULONGLONG now = GetTickCount64();
    if (g_tc_last_scan && (now - g_tc_last_scan) < TC_SCAN_MS) return;
    g_tc_last_scan = now;
    g_tc_scans++;

    uint32_t playerPtr = tc_resolve_player();
    /* P1 kanit durumu */
    g_p1_control = (g_p1_valid && g_p4_devre_disi <= 0) ? 1 : 0;

    /* DETERMINISTIK KILIT (hizli yol): offset/own bir kez dogrulanip
       kilitlenince yeniden TARANMAZ; karar sabit kalir. Yerel oyuncu
       pointer'i degisirse kilit sifirlanip yeniden ogrenilir. */
    if (g_tc_lock && g_tc_lock_ofs) {
        if (playerPtr && playerPtr != g_tc_player_ptr) {
            g_tc_player_ptr = playerPtr;
            g_tc_lock = 0; g_tc_lock_streak = 0;
            g_tc_lock_ofs = 0; g_tc_lock_own = 0;
            g_tc_cand_ofs = 0; g_tc_cand_own = 0;
            g_tc_team_ofs = 0; g_tc_own_team = 0; g_tc_source = 0;
            g_tc_range_ok = 0; g_tc_snap_n = 0;
        } else {
            g_tc_team_ofs = g_tc_lock_ofs;
            g_tc_own_team = g_tc_lock_own;
            g_tc_source = 1;
            g_tc_range_ok = 1;
            g_p1_control = 1;
            return;
        }
    }

    /* D4 icin ogrenilen yerel oyuncu (mesh) pointer. Boylece tarama
       anlik goruntuleri (snap) her taramada sifirlanmaz ve P2 dogrulamasi
       kararli kalir. Ham EV+0x9B4 konteyneri D4'te ayrica kontrol edilir. */
    if (playerPtr) g_tc_player_ptr = playerPtr;
    else if (!g_tc_player_ptr && g_g1_plr_ptr) g_tc_player_ptr = g_g1_plr_ptr;

    /* P1 gecmezse: kanit yok -> takim kontrolu kapat, cizim devam.
       P4 devre disi ise: ogrenilen offset/source KORUNUR; yalniz tarama
       atlanir (yeniden tetiklenme engellenir). Boylece devre disi kareler
       bitince aninda geri doner, yeniden ogrenme beklemesi olmaz. */
    if (g_p4_devre_disi > 0) {
        return;
    }
    if (!g_p1_valid) {
        g_tc_team_ofs = 0;
        g_tc_own_team = 0;
        g_tc_source = 0;
        g_tc_range_ok = 0;
        g_tc_prefix[0] = 0;
        g_tc_snap_n = 0;
        g_p2_farkli = 0; g_p2_esit = 0;
        snprintf(g_p2_aday, sizeof(g_p2_aday), "(yok)");
        return;
    }

    if (playerPtr && playerPtr != g_tc_player_ptr) {
        g_tc_player_ptr = playerPtr;
        g_tc_snap_n = 0;
        g_tc_team_ofs = 0;
        g_tc_own_team = 0;
        g_tc_source = 0;
        g_tc_range_ok = 0;
        g_tc_prefix[0] = 0;
        g_tc_scans = 1;
    }

    int n = 0;
    if (playerPtr && n < TC_MAXN &&
        lread((uintptr_t)playerPtr, g_tc_cur[n], TC_BYTES)) {
        g_tc_ptrs[n++] = playerPtr;
    }
    for (int i = 0; i < g_nE && n < TC_MAXN; i++) {
        if (!g_aday[i] || !g_e[i].isChar || g_e[i].zeroPos || g_e[i].self) continue;
        if (!e15_is_primary_node(g_e[i].name)) continue;   /* bas/_HED haric */
        if (g_e[i].ptr == (uint64_t)playerPtr) continue;
        bool dup = false;
        for (int k = 0; k < n; k++)
            if (g_tc_ptrs[k] == (uint32_t)g_e[i].ptr) { dup = true; break; }
        if (dup) continue;
        if (lread((uintptr_t)g_e[i].ptr, g_tc_cur[n], TC_BYTES))
            g_tc_ptrs[n++] = (uint32_t)g_e[i].ptr;
    }

    bool prevOk[TC_MAXN];
    memset(prevOk, 0, sizeof(prevOk));
    for (int k = 0; k < n; k++) {
        for (int s = 0; s < g_tc_snap_n; s++) {
            if (g_tc_snap[s].ptr == g_tc_ptrs[k]) {
                memcpy(g_tc_prev[k], g_tc_snap[s].buf, TC_BYTES);
                prevOk[k] = true;
                break;
            }
        }
    }

    /* Model yolu onegi (yedek siniflandirma) her taramada tazelenir. */
    char pref[32] = { 0 };
    if (n > 0 && g_tc_ptrs[0] == playerPtr)
        tc_read_prefix_from(playerPtr, pref, sizeof(pref));
    memcpy(g_tc_prefix, pref, sizeof(g_tc_prefix));

    struct Cand { uint32_t ofs; int own; int same; int diff; long score; float oran; int v0; int v1; };
    Cand cands[3]; int cN = 0;
    uint32_t bestOfs = 0;
    int bestOwn = 0, bestSame = 0, bestDiff = 0;
    long bestScore = -1;
    if (n >= 2) { /* player + en az 1 diger oyuncu */
        for (int fi = 0; fi < TC_FIELDS; fi++) {
            const int off = fi * 4;
            int32_t pv = 0;
            memcpy(&pv, g_tc_cur[0] + off, sizeof(pv));
            /* Takim alani boolean (0/1) olabilir: 0 degerini de degerlendir.
               Aralik genis tutulur (takim id buyuk olabilir); yalnizca
               "tam 2 farkli deger" ureten alan kabul edildigi icin
               pozisyon gibi cok-degerli alanlar otomatik elenir. */
            if (pv < 0 || pv > 65535) continue;

            int same = 0, diff = 0, confirmed = 0;
            int vals[16], vn = 0;
            bool ok = true, unstable = false;

            if (prevOk[0]) {
                int32_t p0 = 0;
                memcpy(&p0, g_tc_prev[0] + off, sizeof(p0));
                if (p0 != pv) unstable = true; else confirmed++;
            }
            for (int k = 1; k < n; k++) {
                int32_t v = 0;
                memcpy(&v, g_tc_cur[k] + off, sizeof(v));
                if (v < 0 || v > 65535) { ok = false; break; }
                if (v == pv) same++; else diff++;
                bool found = false;
                for (int u = 0; u < vn; u++) if (vals[u] == v) { found = true; break; }
                if (!found && vn < 16) vals[vn++] = v;
                if (prevOk[k]) {
                    int32_t pv2 = 0;
                    memcpy(&pv2, g_tc_prev[k] + off, sizeof(pv2));
                    if (pv2 != v) unstable = true; else confirmed++;
                }
            }
            const int toplam = n - 1;
            const int siniflanan = same + diff;
            const float oran = (siniflanan > 0) ? (float)same / (float)siniflanan : 0.f;
            const char* why = 0;
            if (!ok)                  why = "range";
            else if (unstable)        why = "unstable";
            else if (diff < 1)        why = "diff0";
            else if (same >= toplam)  why = "sameAll";
            else if (siniflanan <= 0) why = "noclass";
            else if (oran > 0.80f || oran < 0.20f) why = "oran";
            else if (g_tc_snap_n > 0 && confirmed < 1) why = "confirm";
            /* P2 tani: pv 1..8 olan ilk 6 alani red nedeniyle kaydet */
            if (g_p2dbg_n < 6) {
                int wo2 = (int)strlen(g_p2dbg);
                if (wo2 < (int)sizeof(g_p2dbg) - 48)
                    snprintf(g_p2dbg + wo2, sizeof(g_p2dbg) - (size_t)wo2,
                             "%s0x%X:pv=%d/s=%d/f=%d/%s",
                             g_p2dbg_n ? "," : "", off, (int)pv, same, diff,
                             why ? why : "kabul");
                g_p2dbg_n++;
            }
            if (why) continue;

            int distinct = vn;
            /* DETERMINISTIK: gercek takim alani tam 2 farkli deger uretir
               (kendi takim degeri + rakip takim degeri). Aksi halde aday
               reddedilir; boylece yanlis alan secilip takim karismaz. */
            if (distinct != 2) continue;
            /* {0,1} ikilisi boolean takim alani icin guclu isarettir. */
            const bool boolPair = (vn == 2 &&
                                   ((vals[0] == 0 && vals[1] == 1) ||
                                    (vals[0] == 1 && vals[1] == 0)));
            long score = (long)confirmed * 1000L
                       + (long)(same < diff ? same : diff) * 25L
                       + (distinct == 2 ? 120L : 0L)
                       + (boolPair ? 60L : 0L)
                       - (long)distinct * 5L;
            if (cN < 3) { cands[cN++] = { (uint32_t)off, (int)pv, same, diff, score, oran, vals[0], vals[1] }; }
            if (score > bestScore) {
                bestScore = score;
                bestOfs = (uint32_t)off;
                bestOwn = (int)pv;
                bestSame = same;
                bestDiff = diff;
            }
        }
    }

    /* P2 aday ozeti */
    {
        char* w = g_p2_aday; size_t rem = sizeof(g_p2_aday); int wo = 0;
        wo += snprintf(w + wo, (rem > (size_t)wo)?rem-(size_t)wo:0, "(");
        for (int i = 0; i < cN; i++) {
            wo += snprintf(w + wo, (rem > (size_t)wo)?rem-(size_t)wo:0,
                           "%s0x%X:s=%d/f=%d/o=%.2f/v=%d,%d", (i?",":""), (unsigned)cands[i].ofs,
                           cands[i].same, cands[i].diff, (double)cands[i].oran,
                           cands[i].v0, cands[i].v1);
        }
        if (cN == 0) wo += snprintf(w + wo, (rem > (size_t)wo)?rem-(size_t)wo:0, "yok");
        snprintf(w + wo, (rem > (size_t)wo)?rem-(size_t)wo:0, ")");
    }

    if (bestOfs) {
        g_tc_team_ofs = bestOfs;
        g_tc_own_team = bestOwn;
        g_tc_source = 1;
        g_tc_range_ok = 1;
        g_p2_farkli = bestDiff;
        g_p2_esit = bestSame;
        g_p1_control = 1;
        /* KILIT: ayni offset + ayni own degeri ardisik TC_LOCK_CONFIRM
           tarama boyunca tutarli ise kilitle. Boylece secim oturmadan
           karar takla atmaz; kilit sonrasi yeniden tarama olmaz. */
        if (bestOfs == g_tc_cand_ofs && bestOwn == g_tc_cand_own) {
            g_tc_lock_streak++;
        } else {
            g_tc_cand_ofs = bestOfs; g_tc_cand_own = bestOwn;
            g_tc_lock_streak = 1;
        }
        if (g_tc_lock_streak >= TC_LOCK_CONFIRM) {
            g_tc_lock = 1;
            g_tc_lock_ofs = bestOfs;
            g_tc_lock_own = bestOwn;
        }
    } else {
        /* aday yok/kisa sureli: streak KORUNUR (bos tarama kilidi sifirlamaz) */
        /* P2: uc aday da reddedilirse kaynak=model; model de tutmazsa kapali */
        g_tc_team_ofs = 0;
        g_tc_own_team = 0;
        /* D: onek gecerli mi? <8 karakter veya %80'den fazla eslesme ise red */
        bool prefOk = false;
        if (pref[0]) {
            size_t pl = strlen(pref);
            if (pl >= 8) {
                int match = 0, total = 0;
                for (int i = 0; i < g_nE; i++) {
                    if (!g_aday[i] || !g_e[i].isChar || g_e[i].zeroPos) continue;
                    total++;
                    if (strncmp(g_e[i].name, pref, pl) == 0) match++;
                }
                /* %80'den fazlasi ise red; hic eslesme yoksa da red */
                if (total > 0 && match > 0) {
                    float mr = (float)match / (float)total;
                    if (mr <= 0.80f) prefOk = true;
                }
            }
        }
        if (prefOk) {
            g_tc_source = 2;
            g_tc_range_ok = 1;
        } else {
            g_tc_source = 0; /* kapali: herkes unk */
            g_tc_range_ok = 0;
            g_tc_prefix[0] = 0;
        }
        g_p2_farkli = 0; g_p2_esit = 0;
        g_p1_control = (g_tc_source != 0) ? 1 : 0;
    }

    g_tc_snap_n = 0;
    for (int k = 0; k < n && g_tc_snap_n < TC_MAXN; k++) {
        g_tc_snap[g_tc_snap_n].ptr = g_tc_ptrs[k];
        memcpy(g_tc_snap[g_tc_snap_n].buf, g_tc_cur[k], TC_BYTES);
        g_tc_snap_n++;
    }
}

static bool tc_read_node_team(const Ent& e, int* out)
{
    if (!out || !g_tc_team_ofs || !e.ptr) return false;
    uint32_t v = 0;
    const int w = g_proven_team_off ? g_proven_team_w : 4;
    if (w == 1) {
        uint8_t b = 0;
        if (!lread((uintptr_t)e.ptr + g_tc_team_ofs, &b, 1)) return false;
        v = b;
    } else if (w == 2) {
        uint16_t b = 0;
        if (!lread((uintptr_t)e.ptr + g_tc_team_ofs, &b, 2)) return false;
        v = b;
    } else {
        if (!lread((uintptr_t)e.ptr + g_tc_team_ofs, &v, 4)) return false;
    }
    if (g_proven_team_off) {
        if (v > 32) return false;   /* A+B+C+D: deger <= 32 */
    } else if (v > 8) return false; /* eski otomatik tarama siniri */
    *out = (int)v;
    return true;
}

/* offsets.ini'den yalnizca kanitlanmis teamOff okunur; bos/0 ise kapali. */
static void team_proven_load(void)
{
    if (g_team_ini_read) return;
    g_team_ini_read = true;
    FILE* f = fopen("C:\\zula\\offsets.ini", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char* k = line;
        while (*k == ' ' || *k == '\t') k++;
        const char* v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        if (!strcmp(k, "teamOff")) {
            unsigned long o = strtoul(v, NULL, 0);
            g_proven_team_off = (o > 0 && o < 0x2000u) ? (uint32_t)o : 0;
        } else if (!strcmp(k, "teamWidth")) {
            unsigned long w = strtoul(v, NULL, 0);
            g_proven_team_w = (w == 2 || w == 4) ? (int)w : 1;
        } else if (!strcmp(k, "deadOff")) {
            unsigned long d = strtoul(v, NULL, 0);
            g_esp_dead_off = (d > 0 && d < 0x2000u) ? (uint32_t)d : 0;
        }
    }
    fclose(f);
}

static bool team_read_val(uint32_t ptr, uint32_t* out)
{
    if (!out || !ptr || !g_proven_team_off) return false;
    uint32_t v = 0;
    if (g_proven_team_w == 1) {
        uint8_t b = 0;
        if (!lread((uintptr_t)ptr + g_proven_team_off, &b, 1)) return false;
        v = b;
    } else if (g_proven_team_w == 2) {
        uint16_t b = 0;
        if (!lread((uintptr_t)ptr + g_proven_team_off, &b, 2)) return false;
        v = b;
    } else {
        if (!lread((uintptr_t)ptr + g_proven_team_off, &v, 4)) return false;
    }
    if (v > 32) return false;
    *out = v;
    return true;
}

/* teamDebug=1: kutu yaninda "T=<deger>". Kanitlanmis offset yoksa
   DOGRULANMAMIS alandan deger okunmaz, notr "T=?" basilir. */
static bool team_debug_label(const Ent& e, char* out, size_t n)
{
    if (!cfg.teamDebug || !out || n < 4) return false;
    if (!g_team_safe && g_proven_team_off && e.ptr) {
        int tv = 0;
        if (tc_read_node_team(e, &tv)) {
            snprintf(out, n, "T=%d", tv);
            return true;
        }
    }
    snprintf(out, n, "T=?");
    return true;
}

/* Guven sayaci: kendi degeri sabit + yeterli sayida tutarli/esit olmayan
   okuma varsa guven artar; okuma hatasi / deger degismesi / ayrim kaybi
   guveni dusurur. Esik altina inince otomatik guvenli moda doner. */
static void team_trust_update(void)
{
    team_proven_load();
    if (!g_proven_team_off) {
        g_team_safe = 1;
        g_team_trust = 0;
        g_team_own_val = -1;
        g_tc_source = 0;
        g_tc_team_ofs = 0;
        g_tc_lock = 0;
        static ULONGLONG s_unres = 0;
        const ULONGLONG now = GetTickCount64();
        if (!s_unres || now - s_unres > 5000) {
            s_unres = now;
            v0_log("[V0][ON-KOSUL] team unresolved (teamOff=0x0) -> takim filtresi KAPALI");
        }
        return;
    }

    int delta = 0;
    uint32_t ownPtr = tc_resolve_player();
    if (!ownPtr) ownPtr = g_tc_player_ptr;
    uint32_t ownVal = 0;
    bool ownOk = team_read_val(ownPtr, &ownVal);
    if (!ownOk) {
        delta -= 2;
    } else {
        if (g_team_own_val >= 0 && (int32_t)ownVal != g_team_own_val) {
            delta -= 3;    /* kendi takim degeri degisti: guven sarsildi */
            g_team_own_val = (int32_t)ownVal;
        } else {
            delta += 1;
            g_team_own_val = (int32_t)ownVal;
        }
    }

    int seen = 0, distinct = 0, bad = 0;
    uint32_t vals[64];
    for (int i = 0; i < g_nE && seen < 64; i++) {
        if (!g_aday[i] || !g_e[i].isChar || !g_e[i].ptr || g_e[i].ptr == (uint64_t)ownPtr) continue;
        uint32_t v = 0;
        if (!team_read_val((uint32_t)g_e[i].ptr, &v)) { bad++; continue; }
        bool dup = false;
        for (int j = 0; j < distinct; j++) if (vals[j] == v) { dup = true; break; }
        if (!dup && distinct < 64) vals[distinct++] = v;
        seen++;
    }
    delta -= bad;
    if (seen >= 3 && distinct < 2) delta -= 2;  /* tum oyuncular ayni deger: ayrim yok */
    if (seen < 3) delta -= 1;                   /* yeterli ornek yok */

    g_team_trust += delta;
    if (g_team_trust < 0) g_team_trust = 0;
    if (g_team_trust > TEAM_TRUST_MAX) g_team_trust = TEAM_TRUST_MAX;

    if (g_team_trust >= TEAM_TRUST_ON && ownOk) {
        if (g_team_safe) {
            g_team_safe = 0;
            v0_log("[V0][GUVEN] AKTIF teamOff=0x%X w=%d own=%d trust=%d",
                   (unsigned)g_proven_team_off, g_proven_team_w, (int)ownVal, g_team_trust);
        }
        g_tc_source = 1;
        g_tc_team_ofs = g_proven_team_off;
        g_tc_own_team = (int)ownVal;
        g_tc_lock = 1;
        g_tc_lock_ofs = g_proven_team_off;
        g_tc_lock_own = (int)ownVal;
    } else {
        if (!g_team_safe) {
            g_team_safe = 1;
            v0_log("[V0][GUVEN] dusuk trust=%d -> OTOMATIK GUVENLI MOD (takim filtresi KAPALI)",
                   g_team_trust);
        }
        g_team_own_val = -1;
        g_tc_source = 0;
        g_tc_team_ofs = 0;
        g_tc_lock = 0;
    }
}

/* ================= W4: konum kapilari (dugum bazli) =================
   1) sentinel / |x|,|y|,|z| < 100000
   2) dikey z kamera z'sinin -400..+400 disindaysa dus
   3) ayni dugum onceki kareye gore 300 birimden fazla sicradisa o kare atlanir
   4) 5 px icindeki ayni ekran noktasi dedupe'i cizim asamasinda yapilir */
#define W4_TRACK_N 128
#define W4_JUMP_LIM 300.f
#define W4_Z_BAND   400.f
struct W4Track { uint64_t ptr; float p[3]; };
static W4Track g_w4_track[W4_TRACK_N];
static int g_w4_track_n = 0, g_w4_rr = 0;

static void w4_node_gates(void)
{
    g_w4_height = 0;
    g_w4_jump = 0;
    for (int i = 0; i < g_nE; i++) {
        if (!g_aday[i]) continue;
        Ent& e = g_e[i];
        if (w4_sentinel_raw(e.raw) || e.zeroPos ||
            !isfinite(e.p[0]) || !isfinite(e.p[1]) || !isfinite(e.p[2]) ||
            fabsf(e.p[0]) >= 100000.f || fabsf(e.p[1]) >= 100000.f ||
            fabsf(e.p[2]) >= 100000.f) {
            g_aday[i] = false;
            g_w4_sentinel++;
            continue;
        }
        /* 2) yukseklik: p[1] = Y_up (dikey z). Bomba icin uygulanmaz:
           havaya atilan bomba kamera bandinin disina cikabilir. */
        if (g_cam_ok && !e.isNade && fabsf(e.p[1] - g_cam_pos[1]) > W4_Z_BAND) {
            g_aday[i] = false;
            g_w4_height++;
            continue;
        }
        /* 3) sicrama. Bomba hizli hareket eder; sicrama kapisi uygulanmaz. */
        int ti = -1;
        for (int k = 0; k < g_w4_track_n; k++)
            if (g_w4_track[k].ptr == e.ptr) { ti = k; break; }
        if (ti >= 0) {
            float dx = e.p[0] - g_w4_track[ti].p[0];
            float dy = e.p[1] - g_w4_track[ti].p[1];
            float dz = e.p[2] - g_w4_track[ti].p[2];
            float d = sqrtf(dx * dx + dy * dy + dz * dz);
            g_w4_track[ti].p[0] = e.p[0];
            g_w4_track[ti].p[1] = e.p[1];
            g_w4_track[ti].p[2] = e.p[2];
            if (isfinite(d) && d > W4_JUMP_LIM && !e.isNade) {
                g_aday[i] = false;
                g_w4_jump++;
                continue;
            }
        } else {
            if (g_w4_track_n < W4_TRACK_N) ti = g_w4_track_n++;
            else ti = (g_w4_rr++) % W4_TRACK_N;
            g_w4_track[ti].ptr = e.ptr;
            g_w4_track[ti].p[0] = e.p[0];
            g_w4_track[ti].p[1] = e.p[1];
            g_w4_track[ti].p[2] = e.p[2];
        }
    }
    g_aday_n = 0;
    for (int i = 0; i < g_nE; i++) if (g_aday[i]) g_aday_n++;
}

/* ================= W1: HP_OFS taramasi ve dogrulama =================
   Actor düğümlerinde 0x00..0x200 int32 alanlar taranir. Aday: tum
   düğümlerde 0..150, en az 5 düğümde 1..150 dolu, en az 5 düğüm
   2 ardışık karede sabit. En yuksek kararlilik puani HP_OFS olur;
   bulunamazsa hp yok sayilir. */
#define W1_OFS_MAX 0x200u
#define W1_FIELDS  (W1_OFS_MAX / 4)
#define W1_MAXN    64
static uint8_t g_w1_cur[W1_MAXN][W1_OFS_MAX];
static uint8_t g_w1_prev[W1_MAXN][W1_OFS_MAX];
static uint32_t g_w1_ptrs[W1_MAXN], g_w1_prevPtrs[W1_MAXN];
static int g_w1_n = 0, g_w1_prevN = 0;
static int g_w1_kararli = 0, g_w1_kapsam = 0, g_w1_total = 0;

static void w1_hp_scan(void)
{
    int n = 0;
    /* once actor biti (0x200) olan düğümler; 5'ten azsa tum adaylar */
    for (int pass = 0; pass < 2 && n < 5; pass++) {
        n = 0;
        for (int i = 0; i < g_nE && n < W1_MAXN; i++) {
            if (!g_aday[i]) continue;
            if (pass == 0 && (g_e[i].flags & G3_ACTOR_BIT) == 0) continue;
            if (!lread((uintptr_t)g_e[i].ptr, g_w1_cur[n], W1_OFS_MAX)) continue;
            g_w1_ptrs[n] = (uint32_t)g_e[i].ptr;
            n++;
        }
    }
    g_w1_total = n;
    g_w1_hp_ofs = 0; g_w1_kararli = 0; g_w1_kapsam = 0;

    int prevIdx[W1_MAXN];
    for (int k = 0; k < n; k++) {
        prevIdx[k] = -1;
        for (int p = 0; p < g_w1_prevN; p++) {
            if (g_w1_prevPtrs[p] == g_w1_ptrs[k]) { prevIdx[k] = p; break; }
        }
    }

    long bestScore = -1;
    uint32_t bestOfs = 0;
    int bestStable = 0, bestFilled = 0;

    if (n >= 5 && g_w1_prevN >= 5) {
        uint8_t seen[W1_HP_MAX + 1];
        for (int fi = 0; fi < W1_FIELDS; fi++) {
            const int off = fi * 4;
            memset(seen, 0, sizeof(seen));
            int filled = 0, stableFilled = 0, distinct = 0;
            long sum = 0;
            bool inRange = true;
            for (int k = 0; k < n; k++) {
                int32_t v = 0;
                memcpy(&v, g_w1_cur[k] + off, 4);
                if (v < 0 || v > W1_HP_MAX) { inRange = false; break; }
                sum += v;
                if (v >= 1) filled++;
                if (!seen[v]) { seen[v] = 1; distinct++; }
                int p = prevIdx[k];
                if (p >= 0 && v >= 1) {
                    int32_t pv = 0;
                    memcpy(&pv, g_w1_prev[p] + off, 4);
                    if (pv == v) stableFilled++;
                }
            }
            if (!inRange || filled < 5 || stableFilled < 5) continue;
            /* GERCEK CAN alani: tum oyuncularda ust degere (max can ~200)
               yakin ve YUKSEK ortalama. Eski kural "en kararli" alani
               seciyordu -> 0x60 gibi sabit-kucuk bir alan yanlislikla HP
               saniiliyor ve olumde hic 0'a dusmedigi icin ceset ANINDA
               tespit edilemiyordu. Ortalamayi one alinca gercek can alani
               (~200) secilir; olumde 0'a dusunce hp==0 ile aninda duser. */
            const long mean = sum / (long)n;
            long sc = mean * 1000L + (long)stableFilled * 20L
                    + (long)filled * 10L - (long)distinct * 5L - (long)fi;
            if (sc > bestScore) {
                bestScore = sc; bestOfs = (uint32_t)off;
                bestStable = stableFilled; bestFilled = filled;
            }
        }
    }
    if (bestOfs) {
        g_w1_hp_ofs = bestOfs;
        g_w1_kararli = bestStable;
        g_w1_kapsam = bestFilled;
    }
    for (int k = 0; k < n; k++) {
        memcpy(g_w1_prev[k], g_w1_cur[k], W1_OFS_MAX);
        g_w1_prevPtrs[k] = g_w1_ptrs[k];
    }
    g_w1_prevN = n;
}

/* ================= W3: puanli kimlik =================
   team 1..8 +3 · hp 1..150 +3 · NAME_OK +2 · model char mesh +1 ·
   mesafe 5..30000 +1. Oyuncu = puan >= 4; hp == 0 her kosulda ceset. */
static int g_w3_oyuncu = 0, g_w3_dusen = 0, g_w3_ceset = 0;
static int g_w3_dist[11] = { 0 };
static int g_w2_ok = 0;
static char g_w2_sample[24] = "(yok)";
static int g_w5_label = 0;

static void w3_score_update(void)
{
    g_w3_oyuncu = g_w3_dusen = g_w3_ceset = g_w2_ok = 0;
    memset(g_w3_dist, 0, sizeof(g_w3_dist));
    bool sampleSet = false;
    snprintf(g_w2_sample, sizeof(g_w2_sample), "(yok)");

    for (int i = 0; i < g_nE; i++) {
        if (!g_aday[i]) continue;
        Ent& e = g_e[i];
        if (e.nameOk) {
            g_w2_ok++;
            if (!sampleSet) {
                snprintf(g_w2_sample, sizeof(g_w2_sample), "%s", e.nameOkStr);
                sampleSet = true;
            }
        }
        int tv = 0;
        int sc = 0;
        if (tc_read_node_team(e, &tv) && tv >= 1 && tv <= 8) sc += 3;
        int32_t hp = -1;
        const bool hpRead = e15_hp_raw(e, &hp);
        e.w3Hp0 = (hpRead && hp == 0);
        if (hpRead && hp >= 1 && hp <= W1_HP_MAX) sc += 3;
        if (e.nameOk) sc += 2;
        if (e.isChar) sc += 1;
        if (e.hasCamDist && isfinite(e.camDist) &&
            e.camDist >= 5.f && e.camDist <= 30000.f) sc += 1;
        e.w3Score = sc;
        if (sc >= 0 && sc <= 10) g_w3_dist[sc]++;

        if (e.w3Hp0 && !e.isNade) {
            g_aday[i] = false;
            g_w3_dusen++;
            g_w3_ceset++;
            continue;
        }
        /* Gercek oyuncu (isChar + G3 dogrulamasi) puan yetersiz olsa da
           cizilir. Aksi halde takim/HP/isim offsetleri bulunamadiginda
           (W1 HP_OFS=0x0, TEAM_OFS=0x0) hicbir aday gecmiyor ve ESP
           tamamen kayboluyordu (kanit: W3 puan_dagilim=(2=3) oyuncu=0
           dusen=3 -> [KANIT] itN=0 cizilen=0). Yalnizca ne oyuncu ne de
           bomba olan gurultu dugumleri elenir. */
        if (!e.isChar && !e.isNade && sc < 4) {
            g_aday[i] = false;
            g_w3_dusen++;
            continue;
        }
        g_w3_oyuncu++;
    }
    g_aday_n = g_w3_oyuncu;
}

static void e15_short_name(const char* src, char* out, size_t n)
{
    if (!out || n < 2) return;
    out[0] = 0;
    if (!src || !*src) return;
    const char* p = src;
    if (strncmp(p, "CHAR_", 5) == 0) p += 5;
    size_t i = 0;
    while (*p && i + 1 < n) {
        if (*p == '_' || *p == '.') break;
        out[i++] = (char)*p++;
    }
    out[i] = 0;
    if (!out[0]) snprintf(out, n, "?");
}

static ImVec2 e15_text_size(float base, const char* s)
{
    const float us = ui::S > 0.05f ? ui::S : 1.f;
    if (!ui::f11) return ImGui::CalcTextSize(s ? s : "");
    ImGui::PushFont(ui::f11, base * us);
    ImVec2 sz = ImGui::CalcTextSize(s ? s : "");
    ImGui::PopFont();
    return sz;
}

static void e15_text(ImDrawList* dl, float base, ImVec2 pos, ImU32 col,
                     const char* s)
{
    if (!s || !*s) return;
    const float us = ui::S > 0.05f ? ui::S : 1.f;
    if (ui::f11) dl->AddText(ui::f11, base * us, pos, col, s);
    else         dl->AddText(pos, col, s);
}

/* teamDebug=1: kutu saginda "T=<deger>", cozulmemisse "T=?" (notr renk). */
static void team_debug_draw(ImDrawList* dl, const Ent& e, float rx, float ty,
                            float us, float fscale, ImU32 col)
{
    char tb[16];
    if (!team_debug_label(e, tb, sizeof(tb))) return;
    e15_text(dl, 10.f * fscale, { rx + 4.f * us, ty + 2.f * us }, col, tb);
}

/* kesik cerceve: gorunurluk bayragi kapaliysa kesikli cizgi */
static void e15_dashed_poly(ImDrawList* dl, const ImVec2* p, int n,
                            ImU32 col, float th, float dash, float gap)
{
    for (int i = 0; i < n; i++) {
        const ImVec2 a = p[i];
        const ImVec2 b = p[(i + 1) % n];
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.01f) continue;
        const float ux = dx / len, uy = dy / len;
        float t = 0.f;
        while (t < len) {
            float t2 = t + dash;
            if (t2 > len) t2 = len;
            dl->AddLine({ a.x + ux * t, a.y + uy * t },
                        { a.x + ux * t2, a.y + uy * t2 }, col, th);
            t = t2 + gap;
        }
    }
}

static float e15_p5(void)
{
    if (!g_r2b_proj) return 1.f;
    float P[16];
    if (!lread((uintptr_t)g_r2b_proj, P, sizeof(P))) return 1.f;
    float p5 = P[5];
    if (!isfinite(p5) || p5 < 0.2f || p5 > 5.f) return 1.f;
    return p5;
}

/* Z6: ham entity alani dokumu (HP/takim offset dogrulamasi, 3 sn'de bir).
   Ilk 4 aday + kameraya en yakin PLAYER_BBOX; 0x00..0x3FC 4 baytlik. Ayrica
   her dugumun isaret ettigi oyuncu (actor) entity'si bulunup dokup loglanir;
   takim alani gövde dugumunde degil, isaret ettigi entity'de olabilir. */
static void z6_raw_dump(void)
{
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    if (last && (now - last) < 3000) return;
    last = now;

    int picks[5] = { -1, -1, -1, -1, -1 };
    int n = 0;
    for (int i = 0; i < g_nE && n < 4; i++) if (g_aday[i]) picks[n++] = i;
    int lb = -1; float ld = 1.e30f;
    for (int i = 0; i < g_nE; i++) {
        if (!g_e[i].isBbox || g_e[i].zeroPos || !g_e[i].hasCamDist) continue;
        if (g_e[i].camDist < ld) { ld = g_e[i].camDist; lb = i; }
    }
    if (lb >= 0 && n < 5) picks[n++] = lb;

    for (int p = 0; p < n; p++) {
        const Ent& e = g_e[picks[p]];
        e15_log("[Z6] ptr=0x%llX name=%s flags=0x%X dist=%.0f p=(%.1f,%.1f,%.1f)",
                (unsigned long long)e.ptr, e.name, e.flags, e.camDist,
                e.p[0], e.p[1], e.p[2]);
        for (int off = 0; off < 0x400; off += 16) {
            int32_t iv[4] = { 0, 0, 0, 0 };
            float fv[4] = { 0.f, 0.f, 0.f, 0.f };
            if (!lread((uintptr_t)e.ptr + off, iv, 16)) break;
            memcpy(fv, iv, 16);
            e15_log("[Z6]  +%02X i=%d,%d,%d,%d f=%.4g,%.4g,%.4g,%.4g",
                    off, iv[0], iv[1], iv[2], iv[3],
                    fv[0], fv[1], fv[2], fv[3]);
        }
        /* Isaretci adaylari: 0x00..0x200 araliginda gecerli gorunen ilk 6
           slot ve hedeflerinin 0x00..0xFC dokumu. Boylece gövde dugumunun
           bagli oldugu oyuncu entity'si (takim alani orada olabilir) gorulur. */
        int pnt = 0;
        for (int off = 0; off < 0x200 && pnt < 6; off += 4) {
            uint32_t v = 0;
            if (!lread((uintptr_t)e.ptr + off, &v, sizeof(v))) continue;
            if (v < 0x10000u || v >= 0x7F000000u) continue;
            int32_t probe = 0;
            if (!lread((uintptr_t)v + 0x34, &probe, sizeof(probe))) continue;
            e15_log("[Z6P] src=0x%llX +%02X -> dst=0x%08X",
                    (unsigned long long)e.ptr, off, (unsigned)v);
            for (int o2 = 0; o2 < 0x100; o2 += 16) {
                int32_t iv[4] = { 0, 0, 0, 0 };
                if (!lread((uintptr_t)v + o2, iv, 16)) break;
                e15_log("[Z6P]   +%02X i=%d,%d,%d,%d", o2, iv[0], iv[1], iv[2], iv[3]);
            }
            pnt++;
        }
    }
}

static void e15_calib_log(const DrawItem* items, int n, float hn, float hf,
                          int mono)
{
    e15_log("A h_yakin=%.1f h_uzak=%.1f mono=%d anahtar=6", hn, hf, mono);
    /* G2 kanit: H, oran, H_tahmin, en yakin/uzak h_px ve mono */
    e15_log("G2 H=%.1f oran=%.2f H_tahmin=%.1f h_yakin=%.1f h_uzak=%.1f mono=%d",
            g_g2_h_used, g_g2_ratio_used, g_g2_h_est, hn, hf, mono);
    int kn = n < 3 ? n : 3;
    for (int j = 0; j < kn; j++) {
        const DrawItem& it = items[j];
        e15_log("[A-KAL] yakin%d h_px=%.1f ust_px=%.1f alt_px=%.1f d=%.0f",
                j + 1, it.h, it.topY, it.botY, it.dist);
        e15_log("[G2-KAL] yakin%d h_px=%.1f ust_px=%.1f alt_px=%.1f d=%.0f",
                j + 1, it.h, it.topY, it.botY, it.dist);
    }
    int kf = n < 3 ? n : 3;
    for (int j = 0; j < kf; j++) {
        const DrawItem& it = items[n - 1 - j];
        e15_log("[A-KAL] uzak%d h_px=%.1f ust_px=%.1f alt_px=%.1f d=%.0f",
                j + 1, it.h, it.topY, it.botY, it.dist);
        e15_log("[G2-KAL] uzak%d h_px=%.1f ust_px=%.1f alt_px=%.1f d=%.0f",
                j + 1, it.h, it.topY, it.botY, it.dist);
    }
}

/* ================= A1-A6: aim (yalniz pan/tilt bellek yazimi) =================
   Giris enjeksiyonu YOK (SendInput/mouse_event kullanilmaz). Her karede
   Present icinde, oyunun kendi fare islemesinden SONRA yalnizca view
   nesnesinin +0x34 (pan) ve +0x38 (tilt) int32 alanlari yazilir.
   Hedef kumesi ESP ile ayni: g_aday[] (CHAR_*MESH*.MDL, self/sifir haric). */
static bool g_aim_input_active = false;
static uint32_t g_aim_last_view = 0;
static uint64_t g_aim_lock_ptr = 0;
static int  g_aim_lock_age = 0;
static bool g_aim_key_prev = false, g_aim_toggle_on = false;

/* A4: tek seferlik isaret dogrulama durumu */
static bool g_aim_calib_done = false;
static int  g_aim_sp = 1, g_aim_st = 1;
static bool g_aim_calib_active = false;
static int  g_aim_calib_pair = 0, g_aim_calib_frames = 0;
static int  g_aim_calib_rises = 0, g_aim_calib_maxrise = 0;
static float g_aim_calib_first = 0.f, g_aim_calib_prev = 0.f, g_aim_calib_last = 0.f;
static float g_aim_best_last = 1.e9f, g_aim_best_first = 0.f;
static int  g_aim_best_sp = 1, g_aim_best_st = 1;

/* G4: yazma dogrulamasi + sayisal arama durumu */
static int  g_aim_wpath = 0;          /* 0 bilinmiyor, 1 = yol A, 2 = yol B */
static int  g_aim_verify_state = 0;   /* 0 yok, 1 pan+0.05 yazildi */
static int  g_aim_verify_wait = 0;
static float g_aim_verify_origPan = 0.f, g_aim_verify_origTilt = 0.f;
static float g_aim_verify_wantPan = 0.f;
static bool g_aim_numeric = false;    /* true: 9x9 sayisal arama modu */
static bool g_aim_g4_logged = false;

static uint32_t g_aim_rng = 0;
static bool g_aim_rng_init = false;

/* A1/A2 proof log zamanlamasi */
static ULONGLONG g_aim_main_log_t = 0;
static uint64_t g_aim_main_log_ptr = 0;

/* A6/A3/A5 son loglanan durumlar */
static bool  g_a6_init = false;
static int   g_a6_aim = -1, g_a6_key = -1, g_a6_mode = -1, g_a6_point = -1;
static float g_a6_fov = -1.f, g_a6_smooth = -1.f, g_a6_maxd = -1.f, g_a6_shake = -1.f;
static bool  g_a3_init = false;
static float g_a3_smooth = -1.f, g_a3_shake = -1.f;
static ULONGLONG g_a5_last = 0;

static float aim_clampf(float v, float lo, float hi)
{
    if (!isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static uint32_t aim_rand(void)
{
    if (!g_aim_rng_init) {
        g_aim_rng_init = true;
        g_aim_rng = (uint32_t)GetTickCount64() ^ 0x9E3779B9u;
        if (!g_aim_rng) g_aim_rng = 0x13579BDFu;
    }
    g_aim_rng = g_aim_rng * 1664525u + 1013904223u;
    return g_aim_rng;
}

static float aim_rand_sym(void)
{
    return ((float)(aim_rand() >> 8) / 16777216.f) * 2.f - 1.f;
}

static float aim_wrap_pi(float a)
{
    const float PI = 3.14159265358979f;
    const float TWO = 6.283185307179586f;
    if (!isfinite(a)) return 0.f;
    a = fmodf(a + PI, TWO);
    if (a < 0.f) a += TWO;
    return a - PI;
}

static bool aim_view_ok(uint32_t p)
{
    if (p < 0x10000u) return false;
    bool ok = false;
    uint32_t hdr = lread32((uintptr_t)p, &ok);
    return ok && ((hdr >> 24) == 0x16u);
}

/* Aktif VIEW nesnesi: ActiveView slotu -> render_view -> camera->next -> cache */
static uintptr_t aim_resolve_view(void)
{
    if (!g_acknex_base) return 0;
    uint8_t* base = (uint8_t*)(uintptr_t)g_acknex_base;
    bool ok = false;

    uint32_t v = lread32((uintptr_t)(base + 0x27FFB8), &ok);
    if (ok && aim_view_ok(v)) { g_aim_last_view = v; return (uintptr_t)v; }

    v = lread32((uintptr_t)(base + 0x252090), &ok);
    if (ok && aim_view_ok(v)) { g_aim_last_view = v; return (uintptr_t)v; }

    v = lread32((uintptr_t)(base + 0x252088), &ok);
    if (ok && v >= 0x10000u) {
        uint32_t nx = lread32((uintptr_t)v + 4u, &ok);
        if (ok && aim_view_ok(nx)) { g_aim_last_view = nx; return (uintptr_t)nx; }
    }
    if (g_aim_last_view && aim_view_ok(g_aim_last_view)) return (uintptr_t)g_aim_last_view;
    return 0;
}

/* Mevcut forward: matView sutun 2 (satir-vektor V; clip = v*V*P).
   ESP koordinat duzeni (X, Y_up, Z_horiz). */
static bool aim_view_fwd(float f[3])
{
    if (!g_r2b_view) return false;
    float V[16];
    if (!lread((uintptr_t)g_r2b_view, V, sizeof(V))) return false;
    if (!e15_valid_view(V)) return false;
    float x = V[2], y = V[6], z = V[10];
    float L = sqrtf(x * x + y * y + z * z);
    if (!isfinite(L) || L < 1e-4f) return false;
    f[0] = x / L; f[1] = y / L; f[2] = z / L;
    return true;
}

static bool aim_read_pan_tilt(uintptr_t view, float* pan, float* tilt)
{
    int32_t pi = 0, ti = 0;
    if (!view) return false;
    if (!lread(view + 0x34u, &pi, 4) || !lread(view + 0x38u, &ti, 4)) return false;
    if (pi == (int32_t)0x80000000 || ti == (int32_t)0x80000000) return false;
    float p = (float)pi / 65536.f, t = (float)ti / 65536.f;
    if (!isfinite(p) || !isfinite(t)) return false;
    if (fabsf(t) > 2.0f) return false;
    *pan = p; *tilt = t;
    return true;
}

/* Yalniz 2 int32 yazimi: view+0x34 pan, view+0x38 tilt */
static bool aim_write_pan_tilt(uintptr_t view, int32_t panI, int32_t tiltI)
{
    if (!view) return false;
    bool ok = false;
    __try {
        memcpy((void*)(view + 0x34u), &panI, sizeof(panI));
        memcpy((void*)(view + 0x38u), &tiltI, sizeof(tiltI));
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return ok;
}

/* Hedef nokta: 0 kafa (=pos), 1 gogus (=pos-60 birim), 2 en yakin (kafa/gogus).
   maxAngRad < 0 ise FOV kontrolu atlanir (A4 kilitli hedef olcumu). */
static bool aim_eval_point(const Ent& e, const float cam[3], const float fwd[3],
                           int pointMode, float maxDistU, float maxAngRad,
                           float outPoint[3], float* outDist, float* outAngDeg)
{
    if (e.zeroPos) return false;
    if (!isfinite(e.p[0]) || !isfinite(e.p[1]) || !isfinite(e.p[2])) return false;

    float bestP[3] = { 0.f, 0.f, 0.f };
    float bestAng = 1.e9f, bestDist = 0.f;
    bool found = false;

    int i0 = (pointMode == 1) ? 1 : 0;
    int i1 = (pointMode == 2) ? 1 : i0;
    for (int pi = i0; pi <= i1; pi++) {
        float tp[3] = { e.p[0], e.p[1], e.p[2] };
        if (pi == 1) tp[1] -= 60.f;        /* gogus: kafadan 60 birim asagi */
        float dx = tp[0] - cam[0], dy = tp[1] - cam[1], dz = tp[2] - cam[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (!isfinite(d2) || d2 < 1.e-4f) continue;
        float d = sqrtf(d2);
        if (d < 5.f || d > maxDistU) continue;   /* mesafe 5..maks */
        float ux = dx / d, uy = dy / d, uz = dz / d;
        float cs = fwd[0] * ux + fwd[1] * uy + fwd[2] * uz;
        if (cs > 1.f) cs = 1.f;
        if (cs < -1.f) cs = -1.f;
        float ang = acosf(cs);
        if (!isfinite(ang)) continue;
        if (maxAngRad >= 0.f && ang > maxAngRad + 1.e-5f) continue;
        if (!found || ang < bestAng) {
            found = true;
            bestAng = ang; bestDist = d;
            bestP[0] = tp[0]; bestP[1] = tp[1]; bestP[2] = tp[2];
        }
    }
    if (!found) return false;
    outPoint[0] = bestP[0]; outPoint[1] = bestP[1]; outPoint[2] = bestP[2];
    if (outDist) *outDist = bestDist;
    if (outAngDeg) *outAngDeg = bestAng * 57.295779513f;
    return true;
}

static void aim_log_a6_cfg(void)
{
    int aimOn = cfg.aim ? 1 : 0;
    int key = cfg.aimKey;
    int mode = cfg.aimKeyMode;
    int point = cfg.aimPoint;
    float fov = aim_clampf(cfg.aimFovPx, 20.f, 400.f);
    float smooth = aim_clampf(cfg.aimSmoothVal, 0.f, 100.f);
    float maxd = cfg.aimMaxDist;
    if (!isfinite(maxd) || maxd <= 0.f) maxd = 200.f;
    float shake = aim_clampf(cfg.aimShake, 0.f, 10.f);

    if (g_a6_init &&
        g_a6_aim == aimOn && g_a6_key == key && g_a6_mode == mode && g_a6_point == point &&
        fabsf(g_a6_fov - fov) < 0.01f && fabsf(g_a6_smooth - smooth) < 0.01f &&
        fabsf(g_a6_maxd - maxd) < 0.01f && fabsf(g_a6_shake - shake) < 0.01f) return;

    g_a6_init = true;
    g_a6_aim = aimOn; g_a6_key = key; g_a6_mode = mode; g_a6_point = point;
    g_a6_fov = fov; g_a6_smooth = smooth; g_a6_maxd = maxd; g_a6_shake = shake;
    e15_log("A6 anahtar=%d tus=%d fov=%.0f yum=%.0f maks=%.0f nokta=%d titreme=%.1f mod=%d",
            aimOn, key, fov, smooth, maxd, point, shake, mode);
}

static void aim_log_a3_cfg(void)
{
    float smooth = aim_clampf(cfg.aimSmoothVal, 0.f, 100.f);
    float shake = aim_clampf(cfg.aimShake, 0.f, 10.f);
    if (g_a3_init && fabsf(g_a3_smooth - smooth) < 0.01f &&
        fabsf(g_a3_shake - shake) < 0.01f) return;
    g_a3_init = true; g_a3_smooth = smooth; g_a3_shake = shake;
    e15_log("A3 yum=%.0f olubolge=6 titreme=1.5 atlama=8 egri=ok insan=%.1f",
            smooth, 1.5f * (shake / 2.f));
}

static void aim_log_a5(void)
{
    ULONGLONG now = GetTickCount64();
    if (g_a5_last && (now - g_a5_last) < 2000) return;
    g_a5_last = now;
    e15_log("A5 menu=blok gecersiz=blok birak=yerinde fov=basili");
}

/* A3 yumusatma + insansilastirma + 16.16 yazim.
   donus: true = iki int32 yazildi. */
static bool aim_apply_step(uintptr_t view, float panCur, float tiltCur,
                           float panT, float tiltT, int sp, int st,
                           bool calib, int age)
{
    float desiredPan = aim_wrap_pi((float)sp * panT);
    float desiredTilt = aim_clampf((float)st * tiltT, -1.45f, 1.45f);
    float dPan = aim_wrap_pi(desiredPan - panCur);
    float dTilt = desiredTilt - tiltCur;

    int32_t diffP = (int32_t)lroundf(dPan * 65536.f);
    int32_t diffT = (int32_t)lroundf(dTilt * 65536.f);
    /* Olu bolge: her iki eksen farki da 6 birimden kucukse yazilmaz. */
    if (abs((int)diffP) < 6 && abs((int)diffT) < 6) return false;

    /* Rastgele atlama: %8 olasilikla kare atlanir. */
    if ((aim_rand() % 100u) < 8u) return false;

    float sm = aim_clampf(cfg.aimSmoothVal, 0.f, 100.f);
    /* Yumusatma 0 = aninda (faktor 1), 100 = en yavas (faktor ~0.02). */
    float factor = 1.f - sm / 100.f;
    if (factor < 0.02f) factor = 0.02f;
    if (calib) {
        if (factor < 0.35f) factor = 0.35f;
        if (factor > 0.80f) factor = 0.80f;
    }
    /* Hiz egrisi: ilk 3 karede step %60, sonra tam. */
    if (age < 3) factor *= 0.60f;

    float np = aim_wrap_pi(panCur + dPan * factor);
    float nt = aim_clampf(tiltCur + dTilt * factor, -1.45f, 1.45f);
    int32_t panI = (int32_t)lroundf(np * 65536.f);
    int32_t tiltI = (int32_t)lroundf(nt * 65536.f);

    /* Titreme: her yazima +/-1.5 birim (aimShake=2 varsayilaninda). */
    float shake = aim_clampf(cfg.aimShake, 0.f, 10.f);
    float amp = 1.5f * (shake / 2.f);
    if (amp > 0.f) {
        panI += (int32_t)lroundf(aim_rand_sym() * amp);
        tiltI += (int32_t)lroundf(aim_rand_sym() * amp);
    }
    if (abs((int)panI) > 100000000 || abs((int)tiltI) > 100000000) return false;
    return aim_write_pan_tilt(view, panI, tiltI);
}

/* G4: sayisal arama - mevcut pan/tilt etrafinda +/-0.4 rad, 9x9 izgara.
   Hedef yonune (ux,uy,uz) en kucuk acisal hatayi veren aciyi secer. */
static bool aim_numeric_search(float panCur, float tiltCur,
                               float ux, float uy, float uz,
                               float* outPan, float* outTilt, float* outErrDeg)
{
    float bestErr = 1.e9f;
    float bp = panCur, bt = tiltCur;
    for (int iy = 0; iy < 9; iy++) {
        float p = aim_wrap_pi(panCur + (-0.4f + 0.1f * (float)iy));
        for (int ix = 0; ix < 9; ix++) {
            float t = tiltCur + (-0.4f + 0.1f * (float)ix);
            if (t > 1.45f) t = 1.45f;
            if (t < -1.45f) t = -1.45f;
            float ct = cosf(t), st = sinf(t);
            /* ESP (X, Y_up, Z_horiz): pan=atan2(Z,X), tilt=-asin(Y) */
            float fx = cosf(p) * ct;
            float fy = -st;
            float fz = sinf(p) * ct;
            float dot = fx * ux + fy * uy + fz * uz;
            if (dot > 1.f) dot = 1.f;
            if (dot < -1.f) dot = -1.f;
            float ang = acosf(dot);
            if (!isfinite(ang)) continue;
            if (ang < bestErr) { bestErr = ang; bp = p; bt = t; }
        }
    }
    if (!isfinite(bestErr)) return false;
    *outPan = bp;
    *outTilt = bt;
    if (outErrDeg) *outErrDeg = bestErr * 57.295779513f;
    return true;
}

static void aim_log_g4(char path, int sp, int st, float once, float sonra, bool arama)
{
    g_aim_g4_logged = true;
    e15_log("G4 yol=%c isaret=(%+d,%+d) hata_once=%.3f hata_sonra=%.3f arama=%s",
            path, sp, st, once, sonra, arama ? "kullanildi" : "yok");
}

static void aim_tick(bool matOk, float vpX, float vpY, float vpW, float vpH)
{
    (void)vpX; (void)vpY;
    if (!g_aim_rng_init) aim_rand();

    aim_log_a6_cfg();
    aim_log_a3_cfg();

    int key = cfg.aimKey;
    bool keyDown = false;
    if (key > 0 && key <= 0xFE) keyDown = (GetAsyncKeyState(key) & 0x8000) != 0;
    const bool menu = (g_open != false);

    if (!cfg.aim || menu) {
        g_aim_toggle_on = false;
    } else if (cfg.aimKeyMode == 1) {
        if (keyDown && !g_aim_key_prev) g_aim_toggle_on = !g_aim_toggle_on;
    } else {
        g_aim_toggle_on = false;
    }
    bool active;
    if (cfg.aimKeyMode == 1) active = cfg.aim && !menu && g_aim_toggle_on;
    else active = cfg.aim && !menu && keyDown;
    g_aim_key_prev = keyDown;
    g_aim_input_active = active;

    if (cfg.aim) aim_log_a5();

    /* A5: tus basili degil / menu acik -> hic yazim yok, kamera yerinde kalir. */
    if (!active) {
        if (g_aim_verify_state == 1 && g_aim_last_view) {
            aim_write_pan_tilt((uintptr_t)g_aim_last_view,
                               (int32_t)lroundf(g_aim_verify_origPan * 65536.f),
                               (int32_t)lroundf(g_aim_verify_origTilt * 65536.f));
        }
        g_aim_verify_state = 0;
        g_aim_verify_wait = 0;
        g_aim_lock_ptr = 0;
        g_aim_lock_age = 0;
        g_aim_calib_active = false;
        g_aim_calib_frames = 0;
        return;
    }

    float fwd[3];
    if (!matOk || !g_cam_ok || !aim_view_fwd(fwd)) {
        return;
    }
    uintptr_t view = aim_resolve_view();
    if (!view) return;
    float panCur = 0.f, tiltCur = 0.f;
    if (!aim_read_pan_tilt(view, &panCur, &tiltCur)) return;
    panCur = aim_wrap_pi(panCur);

    /* FOV px -> aci esigi: theta = atan(yaricap_px / odak_px) */
    float us = (ui::S > 0.05f) ? ui::S : 1.f;
    float fovPx = aim_clampf(cfg.aimFovPx, 20.f, 400.f);
    float radiusPx = fovPx * us;
    float p5 = e15_p5();
    if (!isfinite(p5) || p5 < 0.2f || p5 > 12.f) p5 = 2.f;
    float focalPx = p5 * vpH * 0.5f;
    if (!(focalPx > 1.f)) focalPx = 1.f;
    float fovRad = atan2f(radiusPx, focalPx);

    float maxM = cfg.aimMaxDist;
    if (!isfinite(maxM) || maxM <= 0.f) maxM = 200.f;
    float maxDistU = maxM * 100.f;
    if (maxDistU < 5.f) maxDistU = 5.f;

    /* Aday taramasi: ayni g_aday kumesi + mesafe 5..maks + FOV */
    int adayCnt = 0;
    int bestIdx = -1;
    float bestAng = 1.e9f, bestDist = 0.f, bestPoint[3] = { 0.f, 0.f, 0.f };
    bool lockOk = false;
    int lockIdx = -1;
    float lockAng = 0.f, lockDist = 0.f, lockPoint[3] = { 0.f, 0.f, 0.f };

    for (int i = 0; i < g_nE; i++) {
        if (!g_aday[i]) continue;
        const Ent& e = g_e[i];
        /* AIM ayrimi: yalnizca kanitli DUSMAN + VISIBLE/THROUGH_WALL + olu degil.
           cfg.teamMode ve cfg.wall'dan bagimsiz; FOV aim_eval_point ile. */
        const esp_vis_t v = esp_vis_raw(e);
        const int kind = g_vis_last_kind;
        if (v == ESP_HIDDEN || kind != E15_ENEMY) continue;
        if (cfg.aimVis && v != ESP_VISIBLE) continue;
        float p[3], d = 0.f, ang = 0.f;
        bool okFov = aim_eval_point(e, g_cam_pos, fwd, cfg.aimPoint,
                                    maxDistU, fovRad, p, &d, &ang);
        if (okFov) {
            adayCnt++;
            if (ang < bestAng) {
                bestAng = ang; bestIdx = i;
                bestDist = d;
                bestPoint[0] = p[0]; bestPoint[1] = p[1]; bestPoint[2] = p[2];
            }
        }
        if (g_aim_lock_ptr && e.ptr == g_aim_lock_ptr) {
            if (okFov) {
                lockOk = true; lockIdx = i; lockAng = ang; lockDist = d;
                lockPoint[0] = p[0]; lockPoint[1] = p[1]; lockPoint[2] = p[2];
            } else if (!g_aim_calib_done) {
                /* A4 olcumu sirasinda yanlis isaret hedefi FOV disina itebilir;
                   kilitli hedefin 10 kare olcumu tamamlanabilsin. */
                float p2[3], d2 = 0.f, ang2 = 0.f;
                if (aim_eval_point(e, g_cam_pos, fwd, cfg.aimPoint,
                                   maxDistU, -1.f, p2, &d2, &ang2)) {
                    lockOk = true; lockIdx = i; lockAng = ang2; lockDist = d2;
                    lockPoint[0] = p2[0]; lockPoint[1] = p2[1]; lockPoint[2] = p2[2];
                }
            }
        }
    }

    int useIdx = -1;
    float useAng = 0.f, useDist = 0.f, usePoint[3] = { 0.f, 0.f, 0.f };
    if (lockOk) {
        useIdx = lockIdx; useAng = lockAng; useDist = lockDist;
        usePoint[0] = lockPoint[0]; usePoint[1] = lockPoint[1]; usePoint[2] = lockPoint[2];
    } else {
        if (g_aim_lock_ptr) {
            g_aim_lock_ptr = 0;
            g_aim_lock_age = 0;
            if (!g_aim_calib_done) {
                g_aim_calib_active = false;
                g_aim_calib_frames = 0;
            }
        }
        if (bestIdx >= 0) {
            useIdx = bestIdx; useAng = bestAng; useDist = bestDist;
            usePoint[0] = bestPoint[0]; usePoint[1] = bestPoint[1]; usePoint[2] = bestPoint[2];
            g_aim_lock_ptr = g_e[bestIdx].ptr;
            g_aim_lock_age = 0;
            if (!g_aim_calib_done) {
                g_aim_calib_active = false;
                g_aim_calib_frames = 0;
            }
        }
    }
    (void)useDist;

    /* A5: gecerli hedef yoksa yazim yok */
    if (useIdx < 0) return;

    /* A2: dir = hedef_nokta - cam, normalize.
       Ham motor duzeni: x=X, y=Z_horiz (ESP z), z=Y_up (ESP y). */
    float dx = usePoint[0] - g_cam_pos[0];
    float dy = usePoint[1] - g_cam_pos[1];
    float dz = usePoint[2] - g_cam_pos[2];
    float dLen = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!isfinite(dLen) || dLen < 1.e-4f) return;
    float ux = dx / dLen, uy = dy / dLen, uz = dz / dLen;

    float panRaw = atan2f(uz, ux);           /* atan2(dir.y, dir.x) */
    float panT = aim_wrap_pi(panRaw);
    float sarFlag = (fabsf(panRaw - panT) > 1.e-4f) ? 1 : 0;

    float dirUp = uy;
    if (dirUp > 1.f) dirUp = 1.f;
    if (dirUp < -1.f) dirUp = -1.f;
    float tiltRaw = -asinf(dirUp);           /* tilt = -asin(dir.z) */
    float tiltT = tiltRaw;
    int kenet = 0;
    if (tiltT > 1.45f) { tiltT = 1.45f; kenet = 1; }
    if (tiltT < -1.45f) { tiltT = -1.45f; kenet = 1; }

    /* A1/A2 kanit: kilit degisince veya saniyede bir */
    ULONGLONG nowT = GetTickCount64();
    bool needLog = (g_aim_main_log_ptr != g_aim_lock_ptr) ||
                   (!g_aim_main_log_t) || ((nowT - g_aim_main_log_t) >= 1000);
    if (needLog) {
        g_aim_main_log_t = nowT;
        g_aim_main_log_ptr = g_aim_lock_ptr;
        e15_log("A1 aday=%d hedef=0x%llX aci=%.3f",
                adayCnt, (unsigned long long)g_aim_lock_ptr, useAng);
        e15_log("A2 hedef_nokta=(%.1f,%.1f,%.1f) pan=%.4f tilt=%.4f sar=%d kenet=%d p16=%ld t16=%ld",
                usePoint[0], usePoint[1], usePoint[2], panT, tiltT, sarFlag, kenet,
                (long)lroundf(panT * 65536.f), (long)lroundf(tiltT * 65536.f));
    }

    /* G4.1: yazma dogrulamasi. pan + 0.05 rad yaz, 2 kare sonra geri oku.
       Deger korunmussa yol A, geri donmusse yol B (her karede yaz). */
    if (g_aim_wpath == 0) {
        if (g_aim_verify_state == 0) {
            g_aim_verify_origPan = panCur;
            g_aim_verify_origTilt = tiltCur;
            g_aim_verify_wantPan = aim_wrap_pi(panCur + 0.05f);
            g_aim_verify_wait = 0;
            g_aim_verify_state = 1;
            aim_write_pan_tilt(view,
                               (int32_t)lroundf(g_aim_verify_wantPan * 65536.f),
                               (int32_t)lroundf(tiltCur * 65536.f));
            g_aim_lock_age++;
            return;
        }
        g_aim_verify_wait++;
        if (g_aim_verify_wait < 2) { g_aim_lock_age++; return; }
        float pNow = panCur, tNow = tiltCur;
        aim_read_pan_tilt(view, &pNow, &tNow);
        float dw = fabsf(aim_wrap_pi(pNow - g_aim_verify_wantPan));
        float dorig = fabsf(aim_wrap_pi(pNow - g_aim_verify_origPan));
        g_aim_wpath = (dw <= dorig) ? 1 : 2;
        e15_log("G4-YAZ yol=%c once=%.4f sonra=%.4f hedef=%.4f",
                (g_aim_wpath == 1) ? 'A' : 'B',
                g_aim_verify_origPan, pNow, g_aim_verify_wantPan);
        /* Dogrulama sonrasi kamerayi eski acisina dondur. */
        aim_write_pan_tilt(view,
                           (int32_t)lroundf(g_aim_verify_origPan * 65536.f),
                           (int32_t)lroundf(g_aim_verify_origTilt * 65536.f));
        g_aim_verify_state = 0;
        g_aim_verify_wait = 0;
        g_aim_lock_age++;
        return;
    }

    /* G4.2/G4.3: isaret kalibrasyonu (kilitli hedefte 10 kare x 4 kombinasyon).
       Kapali form yukarida: pan = atan2(uz,ux), tilt = -asin(uy). */
    if (!g_aim_calib_done) {
        static const int kSigns[4][2] = { { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } };
        if (!g_aim_calib_active) {
            g_aim_calib_active = true;
            g_aim_calib_pair = 0;
            g_aim_calib_frames = 0;
            g_aim_calib_rises = 0;
            g_aim_calib_maxrise = 0;
            g_aim_calib_first = 0.f;
            g_aim_calib_prev = 0.f;
            g_aim_calib_last = 0.f;
            g_aim_best_last = 1.e9f;
            g_aim_best_first = 0.f;
            g_aim_best_sp = 1;
            g_aim_best_st = 1;
        }
        if (g_aim_calib_pair < 0 || g_aim_calib_pair > 3) g_aim_calib_pair = 0;
        int sp = kSigns[g_aim_calib_pair][0];
        int st = kSigns[g_aim_calib_pair][1];
        float err = useAng;

        if (g_aim_calib_frames == 0) {
            g_aim_calib_first = err;
            g_aim_calib_prev = err;
            g_aim_calib_last = err;
            g_aim_calib_rises = 0;
            g_aim_calib_maxrise = 0;
            g_aim_calib_frames = 1;
        } else {
            if (err > g_aim_calib_prev + 0.02f) g_aim_calib_rises++;
            else g_aim_calib_rises = 0;
            if (g_aim_calib_rises > g_aim_calib_maxrise)
                g_aim_calib_maxrise = g_aim_calib_rises;
            g_aim_calib_prev = err;
            g_aim_calib_last = err;
            g_aim_calib_frames++;
        }

        bool fin10 = (g_aim_calib_frames >= 10);
        if (fin10) {
            if (g_aim_calib_last < g_aim_best_last) {
                g_aim_best_last = g_aim_calib_last;
                g_aim_best_first = g_aim_calib_first;
                g_aim_best_sp = sp;
                g_aim_best_st = st;
            }
            bool pass = (g_aim_calib_last < 1.5f) &&
                        (g_aim_calib_maxrise < 3) &&
                        (g_aim_calib_last <= g_aim_calib_first + 0.05f);
            if (pass) {
                g_aim_sp = sp; g_aim_st = st;
                g_aim_calib_done = true;
                g_aim_calib_active = false;
                e15_log("A4 hata_once=%.3f hata_sonra=%.3f isaret=(%+d,%+d)",
                        g_aim_calib_first, g_aim_calib_last, sp, st);
                aim_log_g4((g_aim_wpath == 1) ? 'A' : 'B',
                           sp, st, g_aim_calib_first, g_aim_calib_last, false);
                g_aim_lock_age++;
                return;
            }
            if (g_aim_calib_pair < 3) {
                g_aim_calib_pair++;
                g_aim_calib_frames = 0;
                g_aim_calib_rises = 0;
                g_aim_calib_maxrise = 0;
                g_aim_calib_first = 0.f;
                g_aim_calib_prev = 0.f;
                g_aim_calib_last = 0.f;
                g_aim_lock_age++;
                return;
            }
            /* G4.4: dort kombinasyon da yakinsamadi -> 9x9 sayisal arama. */
            float sPan = panCur, sTilt = tiltCur, sErr = 0.f;
            if (aim_numeric_search(panCur, tiltCur, ux, uy, uz,
                                   &sPan, &sTilt, &sErr)) {
                g_aim_numeric = true;
                g_aim_sp = 1; g_aim_st = 1;
                g_aim_calib_done = true;
                g_aim_calib_active = false;
                e15_log("A4 hata_once=%.3f hata_sonra=%.3f isaret=(%+d,%+d)",
                        g_aim_calib_last, sErr, 0, 0);
                aim_log_g4((g_aim_wpath == 1) ? 'A' : 'B',
                           0, 0, g_aim_calib_last, sErr, true);
                aim_write_pan_tilt(view,
                                   (int32_t)lroundf(sPan * 65536.f),
                                   (int32_t)lroundf(sTilt * 65536.f));
                g_aim_lock_age++;
                return;
            }
            /* Arama da basarisiz: en iyi cifti sabitle (yazim yok). */
            g_aim_sp = g_aim_best_sp; g_aim_st = g_aim_best_st;
            g_aim_calib_done = true;
            g_aim_calib_active = false;
            e15_log("A4 hata_once=%.3f hata_sonra=%.3f isaret=(%+d,%+d)",
                    g_aim_best_first, g_aim_best_last, g_aim_sp, g_aim_st);
            aim_log_g4((g_aim_wpath == 1) ? 'A' : 'B',
                       g_aim_sp, g_aim_st, g_aim_best_first, g_aim_best_last, true);
            g_aim_lock_age++;
            return;
        }

        aim_apply_step(view, panCur, tiltCur, panT, tiltT, sp, st, true, g_aim_lock_age);
        g_aim_lock_age++;
        return;
    }

    /* G4.5/G4.6: gecerli hedefte normal yazim; olu bolge/titreme/atlama/egri
       aim_apply_step icinde korunur. Yol B ayni noktadan her karede yazar. */
    if (g_aim_numeric) {
        float bp = panT, bt = tiltT, be = 0.f;
        if (aim_numeric_search(panCur, tiltCur, ux, uy, uz, &bp, &bt, &be)) {
            panT = bp; tiltT = bt;
        }
        aim_apply_step(view, panCur, tiltCur, panT, tiltT, 1, 1, false, g_aim_lock_age);
        g_aim_lock_age++;
        return;
    }
    aim_apply_step(view, panCur, tiltCur, panT, tiltT, g_aim_sp, g_aim_st,
                   false, g_aim_lock_age);
    g_aim_lock_age++;
}

/* ================= V0: zorunlu dogrulama (tahmin yasak) =================
   Ayrintili kanit: C:\zula\v0_verify.log; ozet: C:\zula\cheat.log.
   Tetik: ilk kare veya C:\zula\v0_probe.on.
   Anlik dumpler: C:\zula\v0_snap.on -> v0_snap1/2/3.txt
   (dogum / hasar /olum asamalari icin; degisim otomatik de izlenir). */
static int g_v0_cheat_lines = 0;
static void v0_log(const char* fmt, ...)
{
    char b[1024];
    va_list a; va_start(a, fmt); vsnprintf(b, sizeof(b), fmt, a); va_end(a);
    FILE* f = fopen("C:\\zula\\v0_verify.log", "a");
    if (f) {
        SYSTEMTIME t; GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, b);
        fclose(f);
    }
    if (g_v0_cheat_lines < 120) {
        FILE* c = fopen("C:\\zula\\cheat.log", "a");
        if (c) {
            SYSTEMTIME t; GetLocalTime(&t);
            fprintf(c, "[V0 %02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, b);
            fclose(c);
        }
        g_v0_cheat_lines++;
    }
}

typedef void (__cdecl *v0_vec_to_screen_t)(float* v);
typedef float* (__cdecl *v0_vec_for_ent_t)(float* dest, void* ent, const float* src);
typedef float* (__cdecl *v0_vec_for_vertex_t)(float* dest, void* ent, int vertex);
typedef int (__cdecl *v0_ent_fn_t)(void* ent);

static void v0_write_dump(const char* path, uint32_t ep, const char* name)
{
    FILE* f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "# ptr=0x%08X name=%s\n", ep, name ? name : "?");
    fprintf(f, "# offset : dword  float\n");
    for (uint32_t o = 0; o < 0x180; o += 4) {
        int32_t d = 0; float fl = 0.f;
        if (lread((uintptr_t)ep + o, &d, 4)) {
            memcpy(&fl, &d, 4);
            fprintf(f, "0x%03X : %11d  %12.4f\n", o, d, fl);
        }
    }
    fclose(f);
}

/* ================= esp_vis: TEK GORUNURLUK YOLU =================
   esp_vis_t esp_vis(const Ent& e) -> HIDDEN | VISIBLE | THROUGH_WALL
   Sira: self -> sinif 0x04/0x05 disi -> olu -> takim filtresi ->
   c_trace kamera->gogus/bas/ayak (2/3 acik = VISIBLE, else THROUGH_WALL;
   wall=0 ise HIDDEN). Kutu/iskelet/isim/hp/mesafe HEPSI bu sonucu kullanir;
   ayri trace YOK. Tum yorumlar ASCII-only. */
typedef float (__cdecl *e15_ctrace_t)(const float from[3], const float to[3], float mode);
static e15_ctrace_t g_ctrace_fn = nullptr;
static bool         g_ctrace_ok = false;

static bool esp_ctrace_resolve(void)
{
    static bool tried = false;
    if (tried) return g_ctrace_ok;
    tried = true;
    HMODULE hm = GetModuleHandleA("acknex.dll");
    if (!hm) return false;
    FARPROC byName = GetProcAddress(hm, "c_trace");
    FARPROC byOrd  = GetProcAddress(hm, (LPCSTR)66);
    const unsigned rva = byName ? (unsigned)((uintptr_t)byName - (uintptr_t)hm) : 0u;
    g_ctrace_ok = (byName != nullptr && byOrd == byName && rva == 0x0A8920u);
    g_ctrace_fn = g_ctrace_ok ? (e15_ctrace_t)byName : nullptr;
    v0_log("[V0][EXPORT] c_trace %s ord=66 rva=0x%06X",
           g_ctrace_ok ? "VAR" : "YOK", rva);
    return g_ctrace_ok;
}

static bool esp_is_self(const Ent& e)
{
    if (!e.ptr) return true;
    if ((g_g1_cam_ptr && e.ptr == (uint64_t)g_g1_cam_ptr) ||
        (g_g1_me_ptr  && e.ptr == (uint64_t)g_g1_me_ptr)  ||
        (g_g1_plr_ptr && e.ptr == (uint64_t)g_g1_plr_ptr) ||
        (g_tc_player_ptr && e.ptr == (uint64_t)g_tc_player_ptr)) return true;
    if (g_cam_ok && e.hasCamDist && isfinite(e.camDist) &&
        e.camDist < G1_CAM_DIST) return true;
    return false;
}

/* S3-S4: 2 kare ust uste olu (hp==0 / deadOff) -> ceset. Anahtar PTR'dir
   (indeks anahtarli state YASAK). */
struct EspDeadTrack { uint32_t ptr; int streak; ULONGLONG last; };
static EspDeadTrack g_deadTrk[128];
static int esp_dead_streak(uint32_t ptr, bool deadNow)
{
    if (!ptr) return 4;
    const ULONGLONG now = GetTickCount64();
    EspDeadTrack* slot = nullptr;
    for (int i = 0; i < 128; i++) {
        if (g_deadTrk[i].ptr == ptr) { slot = &g_deadTrk[i]; break; }
    }
    if (!slot) {
        static int rr = 0;
        slot = &g_deadTrk[rr++ & 127];
        slot->ptr = ptr; slot->streak = 0; slot->last = now;
    }
    if (now - slot->last > 1000) slot->streak = 0;
    slot->last = now;
    if (deadNow) { if (slot->streak < 4) slot->streak++; }
    else slot->streak = 0;
    return slot->streak;
}

static int esp_team_kind(const Ent& e)
{
    const bool teamProven = (!g_team_safe && g_proven_team_off &&
                             g_tc_team_ofs == g_proven_team_off);
    if (!teamProven) return E15_UNK;
    int tv = 0;
    if (!tc_read_node_team(e, &tv)) { g_p3_read_bad++; return E15_UNK; }
    g_p3_read_ok++;
    const bool same = (tv == g_tc_own_team);
    return g_tc_invert ? (same ? E15_ENEMY : E15_TEAM)
                       : (same ? E15_TEAM : E15_ENEMY);
}

/* c_trace: mode=0 (int/float var belirsizligi yok), son %10 kesilir ki
   hedefin kendi govdesi yanlisEngel sayilmasin; hitYou==e.ptr ise acik. */
static bool esp_trace_open(const float from[3], const float to[3], uint32_t entPtr)
{
    if (!g_ctrace_fn) return false;
    const float dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
    const float len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (!isfinite(len) || len < 1.f) return false;
    const float stop = 0.90f;
    const float end[3] = { from[0] + dx * stop,
                           from[1] + dy * stop,
                           from[2] + dz * stop };
    const float r = g_ctrace_fn(from, end, 0.f);
    if (!isfinite(r)) return false;
    if (r <= 0.f) return true;
    const uint32_t hitYou = g_acknex_base
        ? lread32((uintptr_t)(g_acknex_base + 0x25209C), nullptr) : 0;
    if (hitYou && hitYou == entPtr) return true;
    return (r >= len * stop * 0.995f);
}

/* Kare bazi, PTR anahtarli esp_vis onbelleği (indeks anahtarli state YASAK).
   aim_tick + ESP cizimi + aim onizlemesi ayni karede tek trace yapar. */
struct VisCacheEntry { uint32_t ptr; uint32_t frame; esp_vis_t vis; int kind; };
static VisCacheEntry g_visCache[128];
static uint32_t       g_visFrame = 1;
static void esp_vis_new_frame(void)
{
    g_visFrame++;
    if (!g_visFrame) g_visFrame = 1;
}
static bool vis_cache_get(uint32_t ptr, esp_vis_t* vis, int* kind)
{
    if (!ptr) return false;
    for (int i = 0; i < 128; i++) {
        const VisCacheEntry& c = g_visCache[i];
        if (c.ptr == ptr && c.frame == g_visFrame) {
            *vis = c.vis; *kind = c.kind;
            return true;
        }
    }
    return false;
}
static void vis_cache_set(uint32_t ptr, esp_vis_t vis, int kind)
{
    if (!ptr) return;
    for (int i = 0; i < 128; i++) {
        VisCacheEntry& c = g_visCache[i];
        if (c.ptr == ptr && c.frame == g_visFrame) {
            c.vis = vis; c.kind = kind;
            return;
        }
    }
    static int rr = 0;
    VisCacheEntry& c = g_visCache[rr++ & 127];
    c.ptr = ptr; c.frame = g_visFrame; c.vis = vis; c.kind = kind;
}

/* Ham carar: self -> sinif -> olu -> takim cin -> c_trace.
   cfg.teamMode ve cfg.wall=0'yi UYGULAMAZ (aimbot ESP'den bagimsiz). */
static esp_vis_t esp_vis_raw(const Ent& e)
{
    const uint32_t ptr = (uint32_t)e.ptr;
    esp_vis_t vis = ESP_HIDDEN;
    int kind = E15_UNK;
    if (vis_cache_get(ptr, &vis, &kind)) {
        g_vis_last_kind = kind;
        return vis;
    }
    vis = ESP_HIDDEN;
    kind = E15_UNK;

    if (!esp_is_self(e)) {
        /* sinif bayti: +0x00 ilk dword >> 24 == 0x04 / 0x05 */
        const uint32_t hdr = lread32((uintptr_t)e.ptr, nullptr);
        const uint32_t cls = hdr >> 24;
        if (cls == 0x04u || cls == 0x05u) {
            /* olu: hp<=0 veya deadOff!=0 veya 2 kare ust uste sifir can */
            int32_t hp = 0;
            const bool hpRead = e15_hp_raw(e, &hp);
            bool deadNow = (hpRead && hp <= 0);
            if (g_esp_dead_off) {
                uint32_t dv = lread32((uintptr_t)e.ptr + g_esp_dead_off, nullptr);
                if (dv != 0) deadNow = true;
            }
            if (!deadNow && esp_dead_streak((uint32_t)e.ptr, deadNow) < 2) {
                kind = esp_team_kind(e);
                /* c_trace: kamera -> gogus / bas / ayak; 2/3 acik = VISIBLE */
                if (esp_ctrace_resolve() && g_cam_ok) {
                    float bnd[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };
                    const bool haveBounds = e15_bounds_read(e, bnd, nullptr);
                    float zBot, zTop;
                    if (haveBounds && isfinite(bnd[2]) && isfinite(bnd[5]) && bnd[5] > bnd[2]) {
                        zBot = bnd[2]; zTop = bnd[5];
                    } else {
                        float g2H = cfg.boxAuto ? g_g2_h_est : cfg.boxH;
                        if (!isfinite(g2H) || g2H < 40.f) g2H = 210.f;
                        if (g2H > 400.f) g2H = 400.f;
                        zBot = e.p[1] + E15_BODY_TOP - g2H;
                        zTop = e.p[1] + E15_BODY_TOP;
                    }
                    const float chestZ = zBot + (zTop - zBot) * 0.62f;
                    /* ESP (X, Y_up, Z_horiz) -> motor VECTOR (X, Z_horiz, Y_up) */
                    const float pts[3][3] = {
                        { e.p[0], e.p[2], chestZ },
                        { e.p[0], e.p[2], zTop },
                        { e.p[0], e.p[2], zBot }
                    };
                    int openN = 0;
                    for (int k = 0; k < 3; k++)
                        if (esp_trace_open(g_cam_pos, pts[k], ptr)) openN++;
                    if (openN >= 2) vis = ESP_VISIBLE;
                    else {
                        vis = ESP_THROUGH_WALL;
                        g_e15_stat_visfade++;
                    }
                }
            }
        }
    }
    vis_cache_set(ptr, vis, kind);
    g_vis_last_kind = kind;
    return vis;
}

/* ESP cizim yolu: takim filtresi + wall=0 gizleme raw sonucunun ustunde. */
static esp_vis_t esp_vis(const Ent& e)
{
    const esp_vis_t v = esp_vis_raw(e);
    const int kind = g_vis_last_kind;
    if (v == ESP_HIDDEN) return ESP_HIDDEN;
    if (v == ESP_THROUGH_WALL && cfg.wall == 0) return ESP_HIDDEN;
    const bool teamProven = (!g_team_safe && g_proven_team_off &&
                             g_tc_team_ofs == g_proven_team_off);
    if (teamProven) {
        int tm = cfg.teamMode;
        if (tm < 0 || tm > 2) tm = 1;
        if (tm == 1 && kind != E15_ENEMY) return ESP_HIDDEN;
        if (tm == 2 && kind != E15_TEAM)  return ESP_HIDDEN;
    }
    g_vis_last_kind = kind;
    return v;
}

/* wallColorA: BGR hex (varsayilan FF00FF -> magenta). */
static ImU32 esp_wall_u32(int a)
{
    unsigned long v = 0;
    if (cfg.wallColorA[0]) v = strtoul(cfg.wallColorA, nullptr, 16);
    const int r = (int)(v & 0xFFu);
    const int g = (int)((v >> 8) & 0xFFu);
    const int b = (int)((v >> 16) & 0xFFu);
    int alpha = (int)cfg.wallAlpha;
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    if (a >= 0) alpha = a;
    return IM_COL32(r, g, b, alpha);
}

static void esp_v0_verify(void)
{
    static bool done = false;
    static ULONGLONG lastDiff = 0;
    static int snapN = 0;
    if (!g_acknex_base || g_r2b_gate != 1) return;

    HMODULE hm = GetModuleHandleA("acknex.dll");
    if (!hm) return;

    /* Tetik dosyasi: yeniden dogrulama istegi */
    bool force = false;
    if (GetFileAttributesA("C:\\zula\\v0_probe.on") != INVALID_FILE_ATTRIBUTES) {
        force = true;
        DeleteFileA("C:\\zula\\v0_probe.on");
    }
    if (done && !force) {
        /* Pasif differansiyel izleme: 100->0 giden alan (hp adayi) */
        ULONGLONG now = GetTickCount64();
        if (now - lastDiff < 300) return;
        lastDiff = now;
        struct V0Track { uint32_t ptr; int32_t d[0x140 / 4]; };
        static V0Track trk[12];
        static int trkN = 0;
        uint32_t heapMin = lread32((uintptr_t)(g_acknex_base + 0x273E84), nullptr);
        uint32_t heapMax = lread32((uintptr_t)(g_acknex_base + 0x273E88), nullptr);
        uint32_t cur = lread32((uintptr_t)(g_acknex_base + 0x273E80), nullptr);
        int seen = 0;
        while (cur >= heapMin && cur <= heapMax && seen < 900) {
            seen++;
            bool okHdr = false;
            uint32_t hdr = lread32(cur, &okHdr);
            if (!okHdr) break;
            uint32_t nx = lread32(cur + 4, nullptr);
            uint32_t model = lread32(cur + E1_OFS_MODEL, nullptr);
            char nm[48] = { 0 };
            if (model) e15_model_name(model, nm, sizeof(nm));
            bool pl = (strstr(nm, "CHAR_") || strstr(nm, "FPS_"));
            if (pl && trkN < 12) {
                int ti = -1;
                for (int k = 0; k < trkN; k++) if (trk[k].ptr == cur) { ti = k; break; }
                if (ti < 0) ti = trkN++;
                trk[ti].ptr = cur;
                for (uint32_t o = 0; o < 0x140; o += 4) {
                    int32_t d = 0;
                    if (!lread((uintptr_t)cur + o, &d, 4)) continue;
                    int32_t old = trk[ti].d[o / 4];
                    if (old >= 1 && old <= 200 && d == 0) {
                        /* 100 -> 0 gecisi: HP adayi */
                        v0_log("[V0][S1-aday] ptr=0x%08X name=%s off=0x%03X %d->0",
                               cur, nm, o, old);
                        char dp[128];
                        snprintf(dp, sizeof(dp), "C:\\zula\\v0_death_0x%X.txt", cur);
                        v0_write_dump(dp, cur, nm);
                    }
                    trk[ti].d[o / 4] = d;
                }
            }
            if (!nx || nx == cur) break;
            cur = nx;
        }
        /* Anlik dump tetigi */
        if (GetFileAttributesA("C:\\zula\\v0_snap.on") != INVALID_FILE_ATTRIBUTES) {
            DeleteFileA("C:\\zula\\v0_snap.on");
            snapN++;
            if (snapN > 3) snapN = 3;
            uint32_t hp = lread32((uintptr_t)(g_acknex_base + 0x251770 + 0x9B4), nullptr);
            char p[128];
            snprintf(p, sizeof(p), "C:\\zula\\v0_snap%d.txt", snapN);
            v0_write_dump(p, hp, "LOCAL_player");
            v0_log("[V0][SNAP%d] local ptr=0x%08X -> %s", snapN, hp, p);
        }
        return;
    }
    done = true;
    lastDiff = GetTickCount64();
    g_v0_cheat_lines = 0;

    v0_log("=== V0 DOGRULAMA BASLA ===");
    /* a) Export envanteri: 9 zorunlu + yardimci */
    struct V0Exp { const char* name; };
    static const V0Exp want[] = {
        { "ent_next" }, { "vec_for_ent" }, { "vec_to_screen" },
        { "ent_getvertex" }, { "ent_bones" }, { "ent_health" },
        { "ent_frame" }, { "ent_animate" }, { "proc_local" },
        { "vec_for_bone" }, { "vec_for_vertex" }, { "ent_vertices" },
        { "ent_frames" }, { "ent_skins" }, { "ent_boneparent" }
    };
    for (int i = 0; i < (int)(sizeof(want) / sizeof(want[0])); i++) {
        FARPROC fn = GetProcAddress(hm, want[i].name);
        v0_log("[V0][EXPORT] %-16s %s rva=0x%06X", want[i].name,
               fn ? "VAR" : "YOK",
               fn ? (unsigned)((uintptr_t)fn - (uintptr_t)hm) : 0u);
    }
    /* c_trace: lite-C imzasi (VECTOR* from, VECTOR* to, var mode), __cdecl.
       Runtime dogrulama ord=66 + rva=0x0A8920 (esp_ctrace_resolve). */
    esp_ctrace_resolve();
    v0_vec_to_screen_t vec_to_screen =
        (v0_vec_to_screen_t)GetProcAddress(hm, "vec_to_screen");
    v0_ent_fn_t f_bones  = (v0_ent_fn_t)GetProcAddress(hm, "ent_bones");
    v0_ent_fn_t f_vtx    = (v0_ent_fn_t)GetProcAddress(hm, "ent_vertices");
    v0_ent_fn_t f_frm    = (v0_ent_fn_t)GetProcAddress(hm, "ent_frames");
    v0_ent_fn_t f_skn    = (v0_ent_fn_t)GetProcAddress(hm, "ent_skins");

    uint64_t base = (uint64_t)(uintptr_t)hm;
    uint64_t ev = base + 0x251770;
    uint32_t heapMin = lread32((uintptr_t)(base + 0x273E84), nullptr);
    uint32_t heapMax = lread32((uintptr_t)(base + 0x273E88), nullptr);
    uint32_t head = lread32((uintptr_t)(base + 0x273E80), nullptr);
    v0_log("[V0][HEAP] ev=0x%llX min=0x%X max=0x%X head=0x%X",
           (unsigned long long)ev, heapMin, heapMax, head);

    /* d) Yerel oyuncu: player(EV+0x9B4) / me(EV+0x928) / you(EV+0x92C) */
    uint32_t plr = lread32((uintptr_t)(ev + 0x9B4), nullptr);
    uint32_t me  = lread32((uintptr_t)(ev + 0x928), nullptr);
    uint32_t you = lread32((uintptr_t)(ev + 0x92C), nullptr);
    uint32_t cam = lread32((uintptr_t)(ev + 0x918), nullptr);
    bool plrInHeap = plr >= heapMin && plr <= heapMax;
    int plrInList = 0;
    {
        uint32_t c = head; int n = 0;
        while (c >= heapMin && c <= heapMax && n < 900) {
            if (c == plr) { plrInList = 1; break; }
            n++;
            uint32_t nx = lread32(c + 4, nullptr);
            if (!nx || nx == c) break;
            c = nx;
        }
    }
    v0_log("[V0][LOCAL] player=0x%08X me=0x%08X you=0x%08X cam=0x%08X heap=%d listede=%d",
           plr, me, you, cam, plrInHeap ? 1 : 0, plrInList);
    if (plrInHeap) {
        char nm[48] = { 0 };
        uint32_t md = lread32(plr + E1_OFS_MODEL, nullptr);
        if (md) e15_model_name(md, nm, sizeof(nm));
        uint32_t hdr = lread32(plr, nullptr), fl = lread32(plr + E1_OFS_FLAGS, nullptr);
        int32_t pos[3] = { 0,0,0 };
        lread(plr + E1_OFS_POS, pos, 12);
        v0_log("[V0][LOCAL] cls=%u flags=0x%X model=0x%X name=%s pos=(%d,%d,%d)",
               hdr >> 24, fl, md, nm, pos[0], pos[1], pos[2]);
        v0_write_dump("C:\\zula\\v0_local.txt", plr, nm);
    }

    /* b) Oyuncu modeli animasyon tipi */
    v0_log("[V0][ANIM] ent_health/ent_frame YOK -> hp=offset taramasi, frame=ent_frames/ent_animate");
    int boneEntities = 0, vertexEntities = 0, charSeen = 0;
    {
        uint32_t c = head; int n = 0;
        while (c >= heapMin && c <= heapMax && n < 900 && charSeen < 12) {
            n++;
            bool okHdr = false;
            uint32_t hdr = lread32(c, &okHdr);
            if (!okHdr) break;
            uint32_t nx = lread32(c + 4, nullptr);
            uint32_t md = lread32(c + E1_OFS_MODEL, nullptr);
            char nm[48] = { 0 };
            if (md) e15_model_name(md, nm, sizeof(nm));
            bool pl = (strstr(nm, "CHAR_") || strstr(nm, "FPS_"));
            if (pl) {
                charSeen++;
                int nb0 = -1, nb64 = -1, nb60 = -1, nv = -1, nf = -1, ns = -1;
                uint32_t p64 = lread32(c + 0x64, nullptr), p60 = lread32(c + 0x60, nullptr);
                __try {
                    if (f_bones) nb0 = f_bones((void*)(uintptr_t)c);
                    if (f_bones && p64 >= heapMin && p64 <= heapMax)
                        nb64 = f_bones((void*)(uintptr_t)p64);
                    if (f_bones && p60 >= heapMin && p60 <= heapMax)
                        nb60 = f_bones((void*)(uintptr_t)p60);
                    if (f_vtx) nv = f_vtx((void*)(uintptr_t)c);
                    if (f_frm) nf = f_frm((void*)(uintptr_t)c);
                    if (f_skn) ns = f_skn((void*)(uintptr_t)c);
                } __except (EXCEPTION_EXECUTE_HANDLER) {}
                bool boneOk = (nb0 >= 2 && nb0 <= 512) ||
                              (nb64 >= 2 && nb64 <= 512) ||
                              (nb60 >= 2 && nb60 <= 512);
                if (boneOk) boneEntities++; else vertexEntities++;
                v0_log("[V0][MODEL] ptr=0x%08X cls=%u name=%s bones=(%d,%d,%d) vtx=%d frm=%d skn=%d -> %s",
                       c, hdr >> 24, nm, nb0, nb64, nb60, nv, nf, ns,
                       boneOk ? "SKELETAL" : "VERTEX");
                if (charSeen <= 2) {
                    char dp[128];
                    snprintf(dp, sizeof(dp), "C:\\zula\\v0_entity%d.txt", charSeen);
                    v0_write_dump(dp, c, nm);
                }
            }
            if (!nx || nx == c) break;
            c = nx;
        }
    }
    v0_log("[V0][ANIM-KARAR] skeletal=%d vertex=%d -> %s",
           boneEntities, vertexEntities,
           (boneEntities == 0) ? "VERTEX ana yol, bone yedek" :
           "SKELETAL ana yol, vertex yedek");

    /* 3) Matris: EV+0xA14 pointer slotu */
    uint32_t vpPtr = lread32((uintptr_t)(ev + 0xA14), nullptr);
    float m[16] = { 0 };
    bool mOk = vpPtr >= 0x10000 && lread(vpPtr, m, sizeof(m));
    v0_log("[V0][MATVP] EV+0xA14 ptr=0x%08X ok=%d row0=(%.3f,%.3f,%.3f,%.3f) row3=(%.3f,%.3f,%.3f,%.3f)",
           vpPtr, mOk ? 1 : 0, m[0], m[4], m[8], m[12], m[3], m[7], m[11], m[15]);

    if (vec_to_screen && mOk) {
        float vpX = 0.f, vpY = 0.f, vpW = 2560.f, vpH = 1440.f;
        esp_e15_get_viewport(&vpX, &vpY, &vpW, &vpH);
        float cm[16] = { 0 };
        bool cmOk = e15_matrix(cm);
        float camPos[3] = { 0, 0, 0 };
        lread((uintptr_t)(base + 0x27FC6C), camPos, 12);
        const float off[3][3] = { {0,0,100}, {100,0,100}, {0,100,100} };
        for (int k = 0; k < 3; k++) {
            float w[3] = { camPos[0] + off[k][0], camPos[1] + off[k][1], camPos[2] + off[k][2] };
            ImVec2 man{};
            bool okMan = e15_w2s(cm, w, vpX, vpY, vpW, vpH, man);
            float v3[3] = { w[0], w[1], w[2] };
            __try { vec_to_screen(v3); } __except (EXCEPTION_EXECUTE_HANDLER) {}
            float dx = v3[0] - man.x, dy = v3[1] - man.y;
            v0_log("[V0][W2S] k=%d manOk=%d man=(%.1f,%.1f) vts=(%.1f,%.1f) diff=%.2fpx",
                   k, okMan ? 1 : 0, man.x, man.y, v3[0], v3[1],
                   sqrtf(dx * dx + dy * dy));
        }
        v0_log("[V0][W2S] cmOk=%d vp=(%.0f,%.0f,%.0f,%.0f)",
               cmOk ? 1 : 0, vpX, vpY, vpW, vpH);
    }
    v0_log("=== V0 DOGRULAMA BITTI ===");
}

void esp_e15_frame(void)
{
    LARGE_INTEGER q0{}, q1{}, freq{};
    static LARGE_INTEGER s_freq{};
    if (!s_freq.QuadPart) QueryPerformanceFrequency(&s_freq);
    QueryPerformanceCounter(&q0);

    load_offsets_key();
    r2b_discovery();
    esp_v0_verify();

    const bool devLost = g_dev_lost_skip;
    g_dev_lost_skip = false;

    /* olcumleri her karede sifirla */
    g_e15_stat_proj = g_e15_stat_box = g_e15_stat_fill = g_e15_stat_snap = 0;
    g_e15_stat_name = g_e15_stat_dist = g_e15_stat_hp = g_e15_stat_hp_valid = 0;
    g_e15_stat_dot = g_e15_stat_head = g_e15_stat_shadow = g_e15_stat_dash = 0;
    g_nade_warn = 0;
    g_e15_stat_team = g_e15_stat_enemy = g_e15_stat_unk = g_e15_stat_noviz = 0;
    g_e15_stat_circle = g_e15_stat_cross = g_e15_stat_mono = 0;
    g_e15_stat_weapon = g_e15_stat_arrow = g_e15_stat_aim = 0;
    g_e15_stat_aim_circle = g_e15_stat_filt_enemy = g_e15_stat_filt_team = 0;
    g_e15_stat_filt_self = g_e15_stat_visfade = g_e15_stat_behind = 0;
    g_e15_stat_hud = g_e15_stat_hidemenu = 0;
    g_e15_aim_target_ok = 0;
    g_e15_stat_thick = g_e15_stat_font = g_e15_stat_namew = 0.f;
    g_e15_stat_circle_r = g_e15_stat_cross_len = g_e15_stat_cross_gap = 0.f;
    g_e15_stat_h_near = g_e15_stat_h_far = 0.f;
    g_e15_stat_aim_r = 0.f;
    g_k2_path_bounds = false;
    g_k2_bounds_items = g_k2_fallback_items = 0;
    g_avatar_drawn = 0;
    g_m2_aday = 0; g_m2_gecen = 0; g_m2_cizilen = 0; g_m2_neden = "yok";
    g_diag_drawN = 0;

    /* M3-2: gate yalniz kesif bitene kadar cizimi durdurur. */
    if (!g_discovery_done) {
        QueryPerformanceCounter(&q1);
        double hookMs = (s_freq.QuadPart > 0)
            ? (1000.0 * (double)(q1.QuadPart - q0.QuadPart) / (double)s_freq.QuadPart) : 0.0;
        g_e15_last_ms = (float)hookMs;
        g_e15_nodes = 0;
        g_e15_drawn = 0;
        g_m2_aday = 0; g_m2_gecen = 0; g_m2_cizilen = 0; g_m2_neden = "kapi";
        return;
    }

    esp_vis_new_frame();   /* PTR+frame anahtarli tek yol onbelleği */

    const bool yLog = y_log_due();
    float vpX = 0.f, vpY = 0.f, vpW = 2560.f, vpH = 1440.f;
    float vp[16] = { 0.f };
    bool matOk = false, doDraw = false, espOn = false, frameExc = false;
    float fscale = 1.f;
    ImDrawList* dl = nullptr;
    DrawItem items[ESP_MAX];
    int itemN = 0;
    int drawableN = 0;
    int e4Gecerli = 0, e4Cizilen = 0, e4Kucuk = 0, e4Sinir = 0;
    g_diag_g3red = g_diag_projfail = g_diag_offscreen = 0;
    g_diag_maxdist = g_diag_teamskip = g_diag_enemyskip = 0;
    g_diag_selfptr = g_diag_budgetcut = g_diag_kucuk = 0;
    g_p3_draw_esit = 0;
    g_p3_draw_farkli = 0;
    g_p3_read_ok = 0;
    g_p3_read_bad = 0;
    g_p6_self_dusen = 0;
    g_p6_self_cizilen = 0;
    g_w4_sentinel = g_w4_height = g_w4_jump = g_w4_dedupe = 0;
    g_w5_label = 0;
    if (g_p4_devre_disi > 0) {
        g_p4_devre_disi--;
        if (g_p4_devre_disi == 0) {
            /* yeniden dene */
            e15_log("P4 sifir_kare=0 devre_disi=0 deneme=%d", g_p4_deneme);
        }
    }

    /* M3-4: istisna yalniz bu kareyi atlar; kalici devre disi birakma yok. */
    __try {

    collect_entities();
    g_g_gecen = g_char_n;
    if (g_g_gecen == 0) {
        g_g_kural = "kapali";
        e15_log("G gecen=0 kural=kapali uyari=model_suzgeci_bos");
    } else {
        g_g_kural = "gevsek";
    }
    avatar_ensure_texture(devLost);/* K3: doku yol/cihaz onbellegi */
    k1_bounds_update();            /* K1: dugum sinir offset taramasi */
    if (yLog) {
        e15_log("[Y1] yurunen=%d saklanan=%d char=%d bbox=%d atlanan_pos=%d",
                g_nE, g_nE, g_char_n, g_bbox_n, 0);
        z1_log();
    }
    g3_validate();                 /* G3: her karede flags/model/pozisyon dogrula */
    z_select_candidates(yLog);     /* G1 + G3 suzgeci uygulanir */
    w4_node_gates();               /* W4: sentinel / yukseklik / sicrama */
    w1_hp_scan();                  /* W1: HP_OFS taramasi (2 kare sabit) */
    w3_score_update();             /* W3: puanli kimlik + ceset temizligi */
    team_check_update();           /* TEAM CHECK: P1/P2/P3/P4 (tani) */
    /* ON KOSUL + GUVEN SAYACI: yalnizca kanitlanmis teamOff ve yeterli guven
       ile takim filtresi acilir; aksi halde guvenli mod (kapali). */
    team_trust_update();
    if (g_team_safe) {
        static ULONGLONG s_lastUnres = 0;
        ULONGLONG nowU = GetTickCount64();
        if (!s_lastUnres || nowU - s_lastUnres > 5000) {
            s_lastUnres = nowU;
            v0_log("[V0][ON-KOSUL] team unresolved (teamOff=0x%X trust=%d) -> takim filtresi KAPALI",
                   (unsigned)g_proven_team_off, g_team_trust);
        }
    } else {
        static uint32_t s_loggedTeamOff = 0;
        if (s_loggedTeamOff != g_tc_team_ofs) {
            s_loggedTeamOff = g_tc_team_ofs;
            v0_log("[V0][ON-KOSUL] team DOGRULANDI teamOff=0x%X own=%d player=0x%08X",
                   (unsigned)g_tc_team_ofs, g_tc_own_team, g_tc_player_ptr);
        }
    }
    /* P6: kendi dusen sayisi (G1 mesafe+ptr + self). Cizimde ekstra D4 de sayilir. */
    g_p6_self_dusen = g_self_n + g_g1_dusen_mesafe + g_g1_dusen_ptr;
    if (yLog) z5_dump();
    if (g_aday_n > 0) z6_raw_dump();

    espOn = cfg.esp;
    y4_flags_write(espOn, cfg.whFlag);

    /* okuma/s sayaci (1 sn pencere) */
    {
        static ULONGLONG lastR = 0;
        static LONG lastV = 0;
        ULONGLONG nowR = GetTickCount64();
        LONG curV = g_e15_reads;
        if (lastR && nowR > lastR && nowR - lastR >= 500) {
            double dt = (double)(nowR - lastR) / 1000.0;
            g_e15_reads_s = (int)((double)(curV - lastV) / dt + 0.5);
            lastR = nowR; lastV = curV;
        } else if (!lastR) { lastR = nowR; lastV = curV; }
    }

    esp_e15_get_viewport(&vpX, &vpY, &vpW, &vpH);
    if (!(vpW > 1.f)) vpW = 2560.f;
    if (!(vpH > 1.f)) vpH = 1440.f;

    matOk = e15_matrix(vp);
    /* A1-A6 aim: her karede Present icinde (oyun fare islemesinden sonra),
       yalnizca pan/tilt yazimi; menude/tus yokken yazim yok. */
    aim_tick(matOk && !devLost, vpX, vpY, vpW, vpH);
    if (espOn && cfg.hideEspMenu && g_open) g_e15_stat_hidemenu = 1;
    doDraw = espOn && matOk && !devLost && !(cfg.hideEspMenu && g_open);
    fscale = (cfg.fontScale >= 50.f && cfg.fontScale <= 250.f) ? (cfg.fontScale / 100.f) : 1.f;

    dl = ImGui::GetForegroundDrawList();

    if (matOk) {
        const float us = ui::S > 0.05f ? ui::S : 1.f;

        /* G2: otomatik H_tahmini (en yakin gecerli hedef) + slider degerleri */
        int g2Near = -1;
        float g2NearD = 1.e30f;
        for (int i = 0; i < g_nE; i++) {
            if (!g_aday[i]) continue;
            const Ent& e = g_e[i];
            if (!isfinite(e.p[0]) || !isfinite(e.p[1]) || !isfinite(e.p[2])) continue;
            float d = e.hasCamDist ? e.camDist : 1.e20f;
            if (d < g2NearD) { g2NearD = d; g2Near = i; }
        }
        if (cfg.boxAuto && g2Near >= 0 && g_cam_ok) {
            float dz = g_cam_pos[1] - g_e[g2Near].p[1];   /* dikey z (Y_up) */
            float est = 1.08f * dz;
            if (!isfinite(est)) est = 40.f;
            if (est < 40.f) est = 40.f;
            if (est > 400.f) est = 400.f;
            g_g2_h_est = est;
            if (!g_g2_est_logged) {
                g_g2_est_logged = true;
                e15_log("G2 OTO H_tahmin=%.1f H=%.1f oran=%.2f",
                        g_g2_h_est, g_g2_h_est, cfg.boxRatio);
            }
        }
        float g2H = cfg.boxAuto ? g_g2_h_est : cfg.boxH;
        if (!isfinite(g2H) || g2H <= 0.f) g2H = 210.f;
        if (cfg.boxAuto) {
            if (g2H < 40.f) g2H = 40.f;
            if (g2H > 400.f) g2H = 400.f;
        } else {
            if (g2H < 120.f) g2H = 120.f;
            if (g2H > 400.f) g2H = 400.f;
        }
        float g2Ratio = cfg.boxRatio;
        if (!isfinite(g2Ratio) || g2Ratio < 0.30f) g2Ratio = 0.30f;
        if (g2Ratio > 0.60f) g2Ratio = 0.60f;
        g_g2_h_used = g2H;
        g_g2_ratio_used = g2Ratio;
        const bool boundsOk = (g_bounds_ofs != 0 && g_bounds_tutan >= 1 &&
                               g_bounds_model_tutarli != 0);

        for (int i = 0; i < g_nE; i++) {
            if (!g_aday[i]) continue;
            const Ent& e = g_e[i];
            if (!isfinite(e.p[0]) || !isfinite(e.p[1]) || !isfinite(e.p[2])) {
                g_diag_projfail++;
                continue;
            }

            /* BOMBA/GRENADE: kutu/is­kelet geometrisi hesaplanmaz. Dugumun
               kendi dunya konumu dogrudan ekrana izdusurulur; cizim
               asamasinda kirmizi top olarak gosterilir. */
            if (e.isNade) {
                ImVec2 sc{};
                if (!e15_w2s(vp, e.p, vpX, vpY, vpW, vpH, sc)) { g_diag_projfail++; continue; }
                if (sc.x < vpX - 80.f || sc.x > vpX + vpW + 80.f ||
                    sc.y < vpY - 400.f || sc.y > vpY + vpH + 400.f) { g_diag_offscreen++; continue; }
                if (itemN < ESP_MAX) {
                    DrawItem nd;
                    nd.idx = i;
                    nd.score = 0;
                    nd.dist = e.hasCamDist ? e.camDist : 0.f;
                    nd.top = sc; nd.bot = sc;
                    nd.topY = sc.y; nd.botY = sc.y;
                    nd.h = 0.f; nd.halfW = 0.f;
                    nd.sphere = true;
                    items[itemN++] = nd;
                }
                continue;
            }

            /* K2: fixed-point sinirlar (+0x68) gecerliyse ust/alt =
               pos + max_z/min_z. Aksi halde YEDEK: ust = pos + 10,
               H slider, oran cfg.boxRatio. */
            float bnd[6] = { 0.f, 0.f, 0.f, 0.f, 0.f, 0.f };
            bool haveBounds = e15_bounds_read(e, bnd, nullptr);
            if (haveBounds) {
                /* Eksik kutu duzeltmesi: cok kisa/kirpik dikey sinir (Y_up)
                   govde sayilmaz -> sabit H yedegine dus (kutu yarim kalmasin). */
                const float szBnd = bnd[5] - bnd[2];
                if (!isfinite(szBnd) || szBnd < 25.f) haveBounds = false;
            }
            float topP[3], botP[3];
            if (haveBounds) {
                topP[0] = e.p[0]; topP[1] = e.p[1] + bnd[5]; topP[2] = e.p[2];
                botP[0] = e.p[0]; botP[1] = e.p[1] + bnd[2]; botP[2] = e.p[2];
            } else {
                topP[0] = e.p[0]; topP[1] = e.p[1] + E15_BODY_TOP; topP[2] = e.p[2];
                botP[0] = e.p[0]; botP[1] = e.p[1] + E15_BODY_TOP - g2H; botP[2] = e.p[2];
            }
            ImVec2 top{}, bot{};
            if (!e15_w2s(vp, topP, vpX, vpY, vpW, vpH, top)) { g_diag_projfail++; continue; }
            if (!e15_w2s(vp, botP, vpX, vpY, vpW, vpH, bot)) { g_diag_projfail++; continue; }
            e4Gecerli++;
            if (haveBounds) g_k2_bounds_items++;
            else g_k2_fallback_items++;

            if (top.x < vpX - 80.f || top.x > vpX + vpW + 80.f ||
                top.y < vpY - 400.f || top.y > vpY + vpH + 400.f) {
                g_diag_offscreen++;
                /* ekran disi ok (offscreen arrow) */
                if (cfg.offscreenArrow && doDraw && dl) {
                    const float ccx = vpX + vpW * 0.5f, ccy = vpY + vpH * 0.5f;
                    const float dx0 = top.x - ccx, dy0 = top.y - ccy;
                    const float len = sqrtf(dx0 * dx0 + dy0 * dy0);
                    if (len > 1.f) {
                        const float ux = dx0 / len, uy = dy0 / len;
                        const float rad = (vpW < vpH ? vpW : vpH) * 0.42f;
                        const float ax = ccx + ux * rad, ay = ccy + uy * rad;
                        const float pxv = -uy, pyv = ux;
                        const float sz = 10.f * us;
                        const ImU32 ac = IM_COL32(0xE8, 0xE8, 0xEA, 220);
                        dl->AddTriangleFilled({ ax + ux * sz, ay + uy * sz },
                                              { ax - ux * sz * 0.4f + pxv * sz * 0.5f, ay - uy * sz * 0.4f + pyv * sz * 0.5f },
                                              { ax - ux * sz * 0.4f - pxv * sz * 0.5f, ay - uy * sz * 0.4f - pyv * sz * 0.5f }, ac);
                        g_e15_stat_arrow++;
                    }
                }
                continue;
            }

            float topY = top.y, botY = bot.y;
            if (botY < topY) { float tmp = topY; topY = botY; botY = tmp; }
            float h = botY - topY;
            if (!isfinite(h) || h < 0.05f) { g_diag_projfail++; continue; }
            float halfW = 2.f;
            if (haveBounds) {
                /* Iki vektor: min=(b0,b1,b2), max=(b3,b4,b5); z dikey. */
                const float sx = bnd[3] - bnd[0];
                const float sy = bnd[4] - bnd[1];
                const float sz = bnd[5] - bnd[2];
                const float wspan = sx > sy ? sx : sy;
                float ratio = (sz > 0.01f && wspan > 0.01f) ? (wspan / sz) : g2Ratio;
                if (!isfinite(ratio) || ratio <= 0.f) ratio = g2Ratio;
                if (ratio < 0.05f) ratio = 0.05f;
                if (ratio > 2.00f) ratio = 2.00f;
                halfW = h * ratio * 0.5f;
            } else {
                halfW = h * g2Ratio * 0.5f; /* yedek: genislik = oran * yukseklik */
            }
            if (!isfinite(halfW)) halfW = 2.f;
            if (halfW < 2.f) halfW = 2.f;   /* genislik 4 px altina inemez */
            if (halfW > 500.f) halfW = 500.f;

            if (itemN < ESP_MAX) {
                DrawItem nd;
                nd.idx = i;
                nd.score = e.w3Score;
                nd.dist = e.hasCamDist ? e.camDist : 0.f;
                nd.top = top;
                nd.bot = bot;
                nd.topY = topY;
                nd.botY = botY;
                nd.h = h;
                nd.halfW = halfW;
                nd.sphere = false;
                /* W4-4: cok yakin ekran noktasi -> en yuksek puanli kalir.
                   Eksik kutu duzeltmesi: esik 5px -> 3px; iki yakin oyuncu
                   tek kutuda birlesmesin (kutu 'eksik' gorunmesin). */
                const float ncx = (top.x + bot.x) * 0.5f;
                const float ncy = (topY + botY) * 0.5f;
                bool dup = false;
                for (int k = 0; k < itemN; k++) {
                    const float dx = ncx - (items[k].top.x + items[k].bot.x) * 0.5f;
                    const float dy = ncy - (items[k].topY + items[k].botY) * 0.5f;
                    if (dx * dx + dy * dy <= 9.f) {
                        g_w4_dedupe++;
                        dup = true;
                        if (nd.score > items[k].score) items[k] = nd;
                        break;
                    }
                }
                if (!dup) items[itemN++] = nd;
            }
        }

        if (itemN > 1)
            std::sort(items, items + itemN,
                      [](const DrawItem& a, const DrawItem& b) {
                          return a.dist < b.dist;
                      });
        g_k2_path_bounds = (g_k2_bounds_items > 0) || (itemN == 0 && boundsOk);
        g_e15_stat_proj = itemN;
        g_m2_aday = g_aday_n;
        g_m2_gecen = itemN;

        if (itemN > 0) {
            g_e15_stat_h_near = items[0].h;
            g_e15_stat_h_far = items[itemN - 1].h;
            bool mono = (itemN >= 2) && (g_e15_stat_h_near > g_e15_stat_h_far);
            for (int i = 1; i < itemN && mono; i++) {
                if (items[i].h > items[i - 1].h * 1.02f + 0.5f) mono = false;
            }
            g_e15_stat_mono = mono ? 1 : 0;
        }

        /* Kalibrasyon kaniti: en yakin 3 / en uzak 3 (saniyede bir veya zorla) */
        {
            static ULONGLONG lastCalib = 0;
            const ULONGLONG nowC = GetTickCount64();
            const bool force = g_e15_force_calib;
            g_e15_force_calib = false;
            if (doDraw && (force || (itemN > 0 && (!lastCalib || (nowC - lastCalib) >= 1000)))) {
                lastCalib = nowC;
                if (itemN > 0) e15_calib_log(items, itemN, g_e15_stat_h_near, g_e15_stat_h_far, g_e15_stat_mono);
                else e15_log("A h_yakin=0.0 h_uzak=0.0 mono=0 anahtar=6");
            }
        }

        if (doDraw && dl) {
            int maxDraw = cfg.maxTargets;
            if (maxDraw < 1) maxDraw = 10;   /* M3-1: gecersiz/bitmis butce -> 10 */
            if (maxDraw > 64) maxDraw = 64;
            int drawN = itemN;
            g_m3_butce_cizim = 0;
            g_diag_drawN = drawN;
            if (drawN > maxDraw) {
                e4Sinir = itemN - maxDraw;
                if (cfg.noFilterDraw) {
                    /* A: suzgecsiz ciz - butceyi asma, yine de guvenli ust sinir yok */
                    g_m3_butce_cizim = 0;
                    g_diag_budgetcut = 0;
                    g_diag_drawN = drawN;
                } else {
                    /* Eksik kutu duzeltmesi: kare butcesi cfg.maxTargets'e baglidir;
                       sabit 10 tavani kaldirildi (aksi halde 10+ adayda kutular
                       sessizce kirpilip 'eksik' gorunuyordu). Ust sinir 64. */
                    int cap = maxDraw;
                    if (cap < 1) cap = 40;
                    if (cap > 64) cap = 64;
                    if (cap > itemN) cap = itemN;
                    drawN = cap;
                    g_m3_butce_cizim = drawN;
                    g_diag_budgetcut = itemN - drawN;
                    g_diag_drawN = drawN;
                }
            }

            if (!cfg.filtSelf) g_e15_stat_filt_self = g_self_n;

            const float maxDistU = (cfg.maxDistM > 0.f ? cfg.maxDistM : 300.f) * 1000.f;
            const ImVec4& palSnapV = ui::palette_color(cfg.colSnap);
            const ImVec4& palHpV = ui::palette_color(cfg.colHp);
            const int palSnap[3] = { (int)(palSnapV.x * 255.f + 0.5f), (int)(palSnapV.y * 255.f + 0.5f), (int)(palSnapV.z * 255.f + 0.5f) };
            const int palHp[3] = { (int)(palHpV.x * 255.f + 0.5f), (int)(palHpV.y * 255.f + 0.5f), (int)(palHpV.z * 255.f + 0.5f) };

            for (int k = 0; k < drawN; k++) {
                const DrawItem& it = items[k];
                const Ent& e = g_e[it.idx];
                if (!cfg.noFilterDraw && maxDistU > 0.f && it.dist > maxDistU) { g_diag_maxdist++; continue; }

                /* D4/P6: kendi govdesi asla cizilmez (takim kontrolunden bagimsiz) */
                if (esp_is_self(e)) {
                    g_diag_selfptr++;
                    g_p6_self_dusen++;
                    continue;
                }

                /* BOMBA/GRENADE: kutu, iskelet, isim, mesafe YOK. Takim/dusman
                   filtresinden ve menu renklerinden bagimsiz; yalnizca sabit
                   kirmizi top. ESP'yi kirletmez. */
                if (it.sphere) {
                    const float scx = it.top.x, scy = it.top.y;
                    float dm = it.dist / 100.f;
                    if (!isfinite(dm) || dm < 0.01f) dm = 0.01f;
                    float rad = 90.f / dm;                 /* ~0.9 m nesne varsayimi */
                    if (rad < 2.5f * us) rad = 2.5f * us;
                    if (rad > 9.f * us) rad = 9.f * us;
                    dl->AddCircleFilled({ scx, scy }, rad, IM_COL32(255, 0, 0, 235), 20);
                    dl->AddCircle({ scx, scy }, rad, IM_COL32(90, 0, 0, 255), 20, 1.2f * us);
                    g_e15_stat_dot++;

                    /* BOMBA UYARISI: bomba menzile girdigi (yakin oldugu) an
                       nabiz atan kirmizi halka + "BOMBA" etiketi + mesafe.
                       Bomba her zaman cizilir; uyari yalniz esik altinda. */
                    float mNade = it.dist / 1000.f;        /* mm -> m */
                    if (!isfinite(mNade) || mNade < 0.f) mNade = 0.f;
                    if (mNade <= 35.f) {
                        const float tt = (float)ImGui::GetTime();
                        const float pulse = 0.5f + 0.5f * sinf(tt * 9.f);   /* 0..1 */
                        const float wr = rad + (6.f + 10.f * pulse) * us;
                        const int   wa = (int)(150.f + 105.f * pulse);
                        dl->AddCircle({ scx, scy }, wr, IM_COL32(255, 40, 40, wa), 32, 2.0f * us);
                        dl->AddCircle({ scx, scy }, wr + 3.f * us,
                                      IM_COL32(255, 40, 40, wa / 2), 32, 1.0f * us);
                        char bl[32];
                        snprintf(bl, sizeof(bl), "BOMBA %dm", (int)(mNade + 0.5f));
                        const ImVec2 bsz = e15_text_size(13.f, bl);
                        const ImVec2 bpos = { scx - bsz.x * 0.5f,
                                              scy - wr - bsz.y - 4.f * us };
                        dl->AddRectFilled({ bpos.x - 4.f * us, bpos.y - 2.f * us },
                                          { bpos.x + bsz.x + 4.f * us, bpos.y + bsz.y + 2.f * us },
                                          IM_COL32(24, 0, 0, 205), 3.f * us);
                        e15_text(dl, 13.f, bpos, IM_COL32(255, 70, 70, 255), bl);
                        g_nade_warn++;
                    }
                    continue;
                }

                /* TEK GORUNURLUK YOLU: esp_vis (self/sinif/olu/takim/c_trace).
                   box + iskelet + isim + hp + mesafe HEPSI bu sonucu kullanir. */
                const esp_vis_t vis = esp_vis(e);
                if (vis == ESP_HIDDEN) continue;
                const bool through = (vis == ESP_THROUGH_WALL);
                const int kind = g_vis_last_kind;
                const bool teamProven = (!g_team_safe && g_proven_team_off &&
                                         g_tc_team_ofs == g_proven_team_off);

                if (kind == E15_ENEMY) g_e15_stat_enemy++;
                else if (kind == E15_TEAM) g_e15_stat_team++;
                else g_e15_stat_unk++;
                if (through) g_e15_stat_behind++;
                drawableN++;
                if (kind == E15_TEAM) g_p3_draw_esit++;
                else if (kind == E15_ENEMY) g_p3_draw_farkli++;

                const int* kindRgb = e15_kind_rgb(kind);
                int boxRgb[3] = { kindRgb[0], kindRgb[1], kindRgb[2] };
                int nameRgb[3] = { kindRgb[0], kindRgb[1], kindRgb[2] };
                int snapRgb[3] = { palSnap[0], palSnap[1], palSnap[2] };
                if (!cfg.teamColor && teamProven) {
                    const ImVec4& cb = ui::palette_color(cfg.colBox);
                    const ImVec4& cn = ui::palette_color(cfg.colName);
                    boxRgb[0] = (int)(cb.x * 255.f + 0.5f); boxRgb[1] = (int)(cb.y * 255.f + 0.5f); boxRgb[2] = (int)(cb.z * 255.f + 0.5f);
                    nameRgb[0] = (int)(cn.x * 255.f + 0.5f); nameRgb[1] = (int)(cn.y * 255.f + 0.5f); nameRgb[2] = (int)(cn.z * 255.f + 0.5f);
                }
                if (kind == E15_UNK || !teamProven) {
                    boxRgb[0] = nameRgb[0] = snapRgb[0] = kindRgb[0];
                    boxRgb[1] = nameRgb[1] = snapRgb[1] = kindRgb[1];
                    boxRgb[2] = nameRgb[2] = snapRgb[2] = kindRgb[2];
                } else {
                    if (kind == E15_ENEMY) { boxRgb[0] = 255; boxRgb[1] = 0; boxRgb[2] = 0; }
                    if (cfg.teamColor) {
                        snapRgb[0] = kindRgb[0]; snapRgb[1] = kindRgb[1]; snapRgb[2] = kindRgb[2];
                    }
                }

                /* VISIBLE -> normal renk alpha 255; THROUGH_WALL + wall=1 ->
                   wallColorA (BGR) + wallAlpha; wall=2 -> normal renk tam opak. */
                int alpha = 255;
                if (through && cfg.wall == 1) {
                    const ImU32 wc = esp_wall_u32(-1);
                    boxRgb[0] = nameRgb[0] = snapRgb[0] = (int)(wc & 0xFFu);
                    boxRgb[1] = nameRgb[1] = snapRgb[1] = (int)((wc >> 8) & 0xFFu);
                    boxRgb[2] = nameRgb[2] = snapRgb[2] = (int)((wc >> 16) & 0xFFu);
                    alpha = (int)((wc >> 24) & 0xFFu);
                }

                const float cx = (it.top.x + it.bot.x) * 0.5f;
                const float l = cx - it.halfW;
                const float r = cx + it.halfW;
                const float t = it.topY;
                const float b = it.botY;
                const float h = it.h;
                const ImU32 colFill = e15_rgba(boxRgb, (int)(255.f * E15_FILL_ALPHA + 0.5f));
                const ImU32 colFull = e15_rgba(boxRgb, alpha);
                const ImU32 colName = e15_rgba(nameRgb, alpha);
                const ImU32 colSnap = e15_rgba(snapRgb, (int)(E15_SNAP_ALPHA * (float)alpha / 255.f + 0.5f));

                /* 8 px alti hedef: 3px nokta + isim, kutu yok */
                if (h < 8.f) {
                    e4Kucuk++;
                    const float cy = (it.topY + it.botY) * 0.5f;
                    dl->AddCircleFilled({ cx, cy }, 1.5f * us, colFull, 16);
                    g_e15_stat_dot++;
                    if (cfg.nm) {
                        char nm[32];
                        e15_short_name(e.name, nm, sizeof(nm));
                        if (kind == E15_UNK) { size_t _nl = strlen(nm); if (_nl + 2 < sizeof(nm)) { nm[_nl] = '?'; nm[_nl+1] = 0; } }
                        const float base = 11.f * fscale;
                        const ImVec2 ts = e15_text_size(base, nm);
                        const ImVec2 np = { cx - ts.x * 0.5f, t - ts.y - 4.f * us };
                        if (cfg.textShadow) {
                            e15_text(dl, base, { np.x + 1.f * us, np.y + 1.f * us },
                                     IM_COL32(0, 0, 0, 190), nm);
                            g_e15_stat_shadow++;
                        }
                        e15_text(dl, base, np, colName, nm);
                        g_e15_stat_name++;
                        if (g_e15_stat_namew <= 0.f) g_e15_stat_namew = ts.x;
                        g_e15_stat_font = cfg.fontScale;
                    }
                    team_debug_draw(dl, e, cx + 2.f * us, t, us, fscale,
                                    (through && cfg.wall == 1) ? colName
                                    : IM_COL32(0xED, 0xED, 0xEE, 255));
                    e4Cizilen++;
                    continue;
                }

                /* kafa noktasi (opsiyonel) */
                if (cfg.headDot) {
                    dl->AddCircleFilled({ cx, t }, 2.5f * us, colName, 16);
                    g_e15_stat_head++;
                }

                /* snapline: alt/ust capa, secilen renk, %35 alfa */
                if (cfg.snapline) {
                    const ImVec2 snapSrc = (cfg.snapPos == 1)
                        ? ImVec2(vpX + vpW * 0.5f, vpY)
                        : ImVec2(vpX + vpW * 0.5f, vpY + vpH);
                    const ImVec2 snapDst = (cfg.snapPos == 1) ? ImVec2(cx, t) : ImVec2(cx, b);
                    dl->AddLine(snapSrc, snapDst, colSnap, 1.f * us);
                    g_e15_stat_snap++;
                }

                /* HP: W1 ile dogrulanmis alan 1..150; gecersizse cubuk cizilmez */
                int32_t hpVal = 0;
                const bool hpValid = e15_hp_read(e, &hpVal);
                if (hpValid) g_e15_stat_hp_valid++;
                if (cfg.hpBar && hpValid) {
                    const float ratio = (float)hpVal / (float)W1_HP_MAX;
                    const float bw = 3.f * us;
                    const float bx = l - bw - 3.f * us;
                    const ImU32 hpBg = (through && cfg.wall == 1)
                        ? e15_rgba(boxRgb, 48) : IM_COL32(palHp[0], palHp[1], palHp[2], 48);
                    const ImU32 hpFg = (through && cfg.wall == 1)
                        ? colName : IM_COL32(palHp[0], palHp[1], palHp[2], alpha);
                    dl->AddRectFilled({ bx, t }, { bx + bw, b }, hpBg, 1.f * us);
                    const float fh = (b - t) * ratio;
                    if (fh > 0.5f)
                        dl->AddRectFilled({ bx, b - fh }, { bx + bw, b }, hpFg, 1.f * us);
                    g_e15_stat_hp++;
                }

                /* chamfer/notch 6px; kapaliysa duz dikdortgen */
                float c = cfg.chamfer ? 6.f * us : 0.f;
                float maxc = (r - l) * 0.25f;
                if ((b - t) * 0.25f < maxc) maxc = (b - t) * 0.25f;
                if (c > maxc) c = maxc;
                if (c < 0.f) c = 0.f;
                ImVec2 pts[8] = {
                    { l + c, t }, { r - c, t }, { r, t + c }, { r, b - c },
                    { r - c, b }, { l + c, b }, { l, b - c }, { l, t + c },
                };

                if (cfg.fill) {
                    dl->AddConvexPolyFilled(pts, 8, colFill);
                    g_e15_stat_fill++;
                }

                float th = cfg.thick;
                if (th < 1.f) th = 1.f;
                if (th > 6.f) th = 6.f;
                th *= us;
                if (cfg.box) {
                    /* duvar arkasinda 1 px koyu outline kalir, ic renk degisir */
                    if (through && cfg.wall == 1)
                        dl->AddPolyline(pts, 8, IM_COL32(0, 0, 0, alpha),
                                        th + 2.f * us, ImDrawFlags_Closed);
                    dl->AddPolyline(pts, 8, colFull, th, ImDrawFlags_Closed);
                    g_e15_stat_box++;
                }
                g_e15_stat_thick = th;

                /* ISKELET (kutudan turetilmis): bas, omuz-gogus-pelvis hatti,
                   kol ve bacak. Kemik matrisi okumaz; kutu geometrisi + sabit
                   oranlarla cizilir. Renk cfg.colSkel. */
                if (cfg.skeleton) {
                    int skRgb[3] = {
                        (int)(cfg.colSkel[0] * 255.f + 0.5f),
                        (int)(cfg.colSkel[1] * 255.f + 0.5f),
                        (int)(cfg.colSkel[2] * 255.f + 0.5f)
                    };
                    /* duvar arkasinda ic cizgiler duvar rengine doner;
                       cozulmemis takimda iskelet notr renkte */
                    if (through && cfg.wall == 1) {
                        skRgb[0] = boxRgb[0]; skRgb[1] = boxRgb[1]; skRgb[2] = boxRgb[2];
                    } else if (!teamProven) {
                        skRgb[0] = kindRgb[0];
                        skRgb[1] = kindRgb[1];
                        skRgb[2] = kindRgb[2];
                    }
                    const ImU32 skCol = e15_rgba(skRgb, alpha);
                    const float skTh = 2.0f * us;
                    /* GERCEK kemik takibi: oyuncunun kendi kemik hiyerarsisi
                       (her kemik -> ust kemik) okunur; bas/kol/bacak pozisyonu
                       oyuncunun gercek animasyonuna gore hareket eder.
                       Kemik API okunamazsa eski sabit sekle dusulur. */
                    e15_bone_resolve();
                    bool boneDrawn = false;
                    if (g_e15_bone_resolved == 1)
                        boneDrawn = e15_draw_bone_skeleton(
                            dl, (void*)(uintptr_t)e.ptr, vp,
                            vpX, vpY, vpW, vpH, l, t, r, b, skCol, skTh);
                    /* Iskelet kutuya sigdirilir: tum noktalar [l,r] x [t,b] icinde
                       kalir, kutu sinirlarini tasmaz. */
                    if (!boneDrawn) {
                    const float pad = 1.f * us;
                    const float halfAvail = (r - l) * 0.5f - pad;  /* kutu ici yari genislik */
                    const float topAvail = t + pad;
                    const float botAvail = b - pad;
                    const float hAvail = botAvail - topAvail;
                    const float shoHW   = halfAvail * 0.80f;
                    const float hipHW   = halfAvail * 0.50f;
                    const float armX    = halfAvail * 0.98f;   /* el/dirsek max yatay */
                    const float headY   = topAvail + hAvail * 0.09f;
                    const float neckY   = topAvail + hAvail * 0.20f;
                    const float shoY    = topAvail + hAvail * 0.22f;
                    const float chestY  = topAvail + hAvail * 0.34f;
                    const float pelvisY = topAvail + hAvail * 0.52f;
                    const float kneeY   = topAvail + hAvail * 0.74f;
                    const float footY   = botAvail;
                    float headR = hAvail * 0.07f;
                    if (headR < 2.f * us) headR = 2.f * us;
                    if (headR > halfAvail) headR = halfAvail;      /* yatay tasma yok */
                    if (headY - headR < topAvail) headR = headY - topAvail; /* dikey tasma yok */
                    if (headR < 0.5f) headR = 0.5f;
                    /* bas */
                    dl->AddCircle({ cx, headY }, headR, skCol, 16, skTh);
                    /* omuz hatti + gogus/pelvis */
                    dl->AddLine({ cx - shoHW, shoY }, { cx + shoHW, shoY }, skCol, skTh);
                    dl->AddLine({ cx, neckY }, { cx, pelvisY }, skCol, skTh);
                    /* kol: omuz -> dirsek -> el (armX kutu icinde kalir) */
                    const float elbowY = chestY + hAvail * 0.14f;
                    const float handY  = pelvisY + hAvail * 0.02f;
                    dl->AddLine({ cx - shoHW, shoY }, { cx - armX, elbowY }, skCol, skTh);
                    dl->AddLine({ cx - armX, elbowY }, { cx - armX, handY }, skCol, skTh);
                    dl->AddLine({ cx + shoHW, shoY }, { cx + armX, elbowY }, skCol, skTh);
                    dl->AddLine({ cx + armX, elbowY }, { cx + armX, handY }, skCol, skTh);
                    /* bacak: kalca -> diz -> ayak */
                    const float kneeHW = hipHW * 0.9f;
                    dl->AddLine({ cx - hipHW, pelvisY }, { cx - kneeHW, kneeY }, skCol, skTh);
                    dl->AddLine({ cx - kneeHW, kneeY }, { cx - kneeHW, footY }, skCol, skTh);
                    dl->AddLine({ cx + hipHW, pelvisY }, { cx + kneeHW, kneeY }, skCol, skTh);
                    dl->AddLine({ cx + kneeHW, kneeY }, { cx + kneeHW, footY }, skCol, skTh);
                    } /* !boneDrawn: kemik okunamazsa sabit sekil */
                    g_e15_stat_skel++;
                }

                /* isim: 11px, kutu ustu 4px */
                if (cfg.nm) {
                    char nm[32];
                    e15_short_name(e.name, nm, sizeof(nm));
                    if (kind == E15_UNK) { size_t _nl = strlen(nm); if (_nl + 2 < sizeof(nm)) { nm[_nl] = '?'; nm[_nl+1] = 0; } }
                    const float base = 11.f * fscale;
                    const ImVec2 ts = e15_text_size(base, nm);
                    const ImVec2 np = { cx - ts.x * 0.5f, t - ts.y - 4.f * us };
                    if (cfg.textShadow) {
                        e15_text(dl, base, { np.x + 1.f * us, np.y + 1.f * us },
                                 IM_COL32(0, 0, 0, 190), nm);
                        g_e15_stat_shadow++;
                    }
                    e15_text(dl, base, np, colName, nm);
                    g_e15_stat_name++;
                    if (g_e15_stat_namew <= 0.f) g_e15_stat_namew = ts.x;
                    g_e15_stat_font = cfg.fontScale;
                }

                /* W5: "s=<puan>" kutunun sag ustu (anahtar: puan goster) */
                if (cfg.showScore) {
                    char sb[16];
                    snprintf(sb, sizeof(sb), "s=%d", e.w3Score);
                    const float base = 10.f * fscale;
                    const ImVec2 ss = e15_text_size(base, sb);
                    const ImVec2 sp = { r - ss.x - 3.f * us, t + 2.f * us };
                    if (cfg.textShadow) {
                        e15_text(dl, base, { sp.x + 1.f * us, sp.y + 1.f * us },
                                 IM_COL32(0, 0, 0, 190), sb);
                    }
                    e15_text(dl, base, sp, (through && cfg.wall == 1) ? colName
                             : IM_COL32(0xED, 0xED, 0xEE, alpha), sb);
                    g_w5_label++;
                }

                /* mesafe: 10px, kutu alti "12m" bicimi */
                float labelBottom = b;
                if (cfg.dist) {
                    char db[24];
                    int meters = (int)(it.dist / 100.f + 0.5f);
                    if (meters < 0) meters = 0;
                    snprintf(db, sizeof(db), "%dm", meters);
                    const float base = 10.f * fscale;
                    const ImVec2 ds = e15_text_size(base, db);
                    const ImVec2 dp = { cx - ds.x * 0.5f, b + 4.f * us };
                    if (cfg.textShadow) {
                        e15_text(dl, base, { dp.x + 1.f * us, dp.y + 1.f * us },
                                 IM_COL32(0, 0, 0, 190), db);
                        g_e15_stat_shadow++;
                    }
                    e15_text(dl, base, dp, colName, db);
                    g_e15_stat_dist++;
                    labelBottom = b + 4.f * us + ds.y;
                    if (g_e15_stat_font <= 0.f) g_e15_stat_font = cfg.fontScale;
                }

                /* silah etiketi: motor silah alani yok; bayrak/ID etiketi */
                if (cfg.weaponName) {
                    char wb[24];
                    snprintf(wb, sizeof(wb), "W:0x%X", (unsigned)e.flags);
                    const float base = 10.f * fscale;
                    const ImVec2 ws = e15_text_size(base, wb);
                    e15_text(dl, base, { cx - ws.x * 0.5f, labelBottom + 2.f * us }, colName, wb);
                    g_e15_stat_weapon++;
                }

                team_debug_draw(dl, e, r, t, us, fscale,
                                (through && cfg.wall == 1) ? colName
                                : IM_COL32(0xED, 0xED, 0xEE, alpha));

                /* K3: kutu ustune yuvarlak avatar. Boyut, kutu yuksekligine
                   (h) ORANTILI -> mesafeyle tutarli kalir, kutudan kopmaz.
                   Doku hazir degilken daire icinde donen YUKLEME halkasi. */
                if (cfg.avatar) {
                    float mult = cfg.avatarSize / 28.f;   /* 16..64 -> 0.57..2.29 */
                    if (!isfinite(mult) || mult <= 0.f) mult = 1.f;
                    float asz = h * 0.46f * mult;
                    if (!isfinite(asz) || asz < 6.f) asz = 6.f;
                    if (asz > 128.f) asz = 128.f;
                    const float rad = asz * 0.5f;
                    const float acx = cx;
                    const float acy = t - 8.f * us - rad;
                    g_avatar_last_size = asz;
                    dl->AddCircleFilled({ acx, acy }, rad + 1.f,
                                        IM_COL32(8, 10, 14, 235), 32);
                    if (g_avatar_tex_ok && g_avatar_tex) {
                        dl->AddImageRounded(
                            ImTextureRef((ImTextureID)(uintptr_t)g_avatar_tex),
                            { acx - rad, acy - rad }, { acx + rad, acy + rad },
                            { 0.f, 0.f }, { 1.f, 1.f },
                            IM_COL32_WHITE, rad, ImDrawFlags_RoundAll);
                    } else {
                        /* YUKLENIYOR: daire icinde donen halka (spinner). */
                        dl->AddCircleFilled({ acx, acy }, rad,
                                            IM_COL32(20, 22, 28, 220), 32);
                        const float spin = (float)(ImGui::GetTime() * 5.0);
                        const float ar = rad * 0.62f;
                        const int   seg = 20;
                        const float sweep = 3.14159265f * 2.f * 0.78f;
                        dl->PathClear();
                        for (int si = 0; si <= seg; ++si) {
                            const float a = spin + sweep * (float)si / (float)seg;
                            dl->PathLineTo({ acx + cosf(a) * ar, acy + sinf(a) * ar });
                        }
                        dl->PathStroke(IM_COL32(232, 232, 234, 235), 0, rad * 0.16f);
                    }
                    g_avatar_drawn++;
                }

                e4Cizilen++;
            }

            g_diag_kucuk = e4Kucuk;
            /* ekran ortasi yardimci cizimler: eski FOV cemberi */
            const ImVec2 center = { vpX + vpW * 0.5f, vpY + vpH * 0.5f };
            if (cfg.circle) {
                float deg = cfg.circleFov;
                if (deg < 1.f) deg = 1.f;
                if (deg > 60.f) deg = 60.f;
                const float p5 = e15_p5();
                float rad = tanf(deg * 0.5f * 3.14159265358979f / 180.f) * p5 * (vpH * 0.5f);
                if (rad < 4.f * us) rad = 4.f * us;
                if (rad > vpW) rad = vpW;
                dl->AddCircle(center, rad, IM_COL32(0xE8, 0xE8, 0xEA, 170), 96, 1.5f * us);
                g_e15_stat_circle = 1;
                g_e15_stat_circle_r = rad;
            }
        }
    }

    /* Ekran ortasi katman: nisangah, AIM onizleme, FPS HUD (ESP kapaliyken de) */
    if (matOk && !devLost && dl) {
        const float us = ui::S > 0.05f ? ui::S : 1.f;
        const ImVec2 center = { vpX + vpW * 0.5f, vpY + vpH * 0.5f };

        if (cfg.crosshair) {
            float gap = cfg.crossGap * us;
            float len = cfg.crossLen * us;
            if (gap < 0.f) gap = 0.f;
            if (gap > 40.f * us) gap = 40.f * us;
            if (len < 2.f * us) len = 2.f * us;
            if (len > 60.f * us) len = 60.f * us;
            const ImU32 cc = IM_COL32(0xED, 0xED, 0xEE, 230);
            if (cfg.crossStyle == 0) {
                dl->AddCircleFilled(center, 2.f * us, cc, 16);
            } else {
                dl->AddLine({ center.x - gap - len, center.y }, { center.x - gap, center.y }, cc, 2.f * us);
                dl->AddLine({ center.x + gap, center.y }, { center.x + gap + len, center.y }, cc, 2.f * us);
                dl->AddLine({ center.x, center.y - gap - len }, { center.x, center.y - gap }, cc, 2.f * us);
                dl->AddLine({ center.x, center.y + gap }, { center.x, center.y + gap + len }, cc, 2.f * us);
            }
            g_e15_stat_cross = 1;
            g_e15_stat_cross_len = len;
            g_e15_stat_cross_gap = gap;
        }

        if (cfg.aim && g_aim_input_active) {
            float ar = cfg.aimFovPx;
            if (ar < 20.f) ar = 20.f;
            if (ar > 400.f) ar = 400.f;
            ar *= us;
            if (cfg.aimFovCircle) {
                dl->AddCircle(center, ar, IM_COL32(0xE8, 0xE8, 0xEA, 190), 96, 1.5f * us);
                g_e15_stat_aim_circle = 1;
            }
            g_e15_stat_aim_r = ar;

            /* en iyi hedefi sec: nisangah / en yakin / en az can */
            const float maxDistU = cfg.aimMaxDist * 100.f;
            int best = -1;
            float bestScore = 1.e30f;
            for (int k = 0; k < itemN; k++) {
                const DrawItem& it = items[k];
                const Ent& e = g_e[it.idx];
                if (it.dist > maxDistU) continue;
                /* aim onizlemesi de yalnizca kanitli dusman + gorunur/duvararkasi;
                   teamMode ve wall'dan bagimsiz (ayni esp_vis_raw onbellegi). */
                const esp_vis_t v = esp_vis_raw(e);
                const int kind = g_vis_last_kind;
                if (v == ESP_HIDDEN || kind != E15_ENEMY) continue;
                if (cfg.aimVis && v != ESP_VISIBLE) continue;
                const float cx = (it.top.x + it.bot.x) * 0.5f;
                const float cy = (it.topY + it.botY) * 0.5f;
                const float ddx = cx - center.x, ddy = cy - center.y;
                const float sd = sqrtf(ddx * ddx + ddy * ddy);
                if (sd > ar) continue;
                float score = sd;
                if (cfg.aimTarget == 1) score = it.dist;
                else if (cfg.aimTarget == 2) {
                    int32_t hp = 0;
                    if (e15_hp_read(e, &hp)) score = (float)hp;
                    else score = 1000.f + it.dist;
                }
                if (score < bestScore) { bestScore = score; best = k; }
            }
            if (best >= 0) {
                const DrawItem& it = items[best];
                const float cx = (it.top.x + it.bot.x) * 0.5f;
                float sm = cfg.aimSmoothVal;
                if (sm < 0.f) sm = 0.f;
                if (sm > 100.f) sm = 100.f;
                const float shake = cfg.aimShake * 0.35f * us;
                const float tsec = (float)GetTickCount64() / 1000.f;
                const float jx = sinf(tsec * 17.f) * shake;
                const float jy = cosf(tsec * 13.f) * shake;
                const float bx0 = cx - it.halfW - 4.f * us + jx;
                const float bx1 = cx + it.halfW + 4.f * us + jx;
                const float by0 = it.topY - 4.f * us + jy;
                const float by1 = it.botY + 4.f * us + jy;
                const ImU32 ac = IM_COL32(0xE8, 0xE8, 0xEA, 235);
                const float cl = (bx1 - bx0) * 0.18f;
                dl->AddLine({ bx0, by0 }, { bx0 + cl, by0 }, ac, 1.5f * us);
                dl->AddLine({ bx0, by0 }, { bx0, by0 + cl }, ac, 1.5f * us);
                dl->AddLine({ bx1, by0 }, { bx1 - cl, by0 }, ac, 1.5f * us);
                dl->AddLine({ bx1, by0 }, { bx1, by0 + cl }, ac, 1.5f * us);
                dl->AddLine({ bx0, by1 }, { bx0 + cl, by1 }, ac, 1.5f * us);
                dl->AddLine({ bx0, by1 }, { bx0, by1 - cl }, ac, 1.5f * us);
                dl->AddLine({ bx1, by1 }, { bx1 - cl, by1 }, ac, 1.5f * us);
                dl->AddLine({ bx1, by1 }, { bx1, by1 - cl }, ac, 1.5f * us);
                if (cfg.aimCurve) {
                    const float cr = ar * (0.25f + 0.5f * (1.f - sm / 100.f));
                    dl->AddCircle(center, cr, IM_COL32(0xE8, 0xE8, 0xEA, 70), 48, 1.f * us);
                }
                g_e15_stat_aim = 1;
                g_e15_aim_target_ok = 1;
            }
        }

        if (cfg.fpsHud) {
            char hb[96];
            snprintf(hb, sizeof(hb), "FPS %.0f  %.2f ms  takim=%d%s",
                     ImGui::GetIO().Framerate, g_e15_last_ms, g_e15_stat_filt_team,
                     g_team_safe ? "  team unresolved" : "");
            const ImVec2 ts = e15_text_size(11.f, hb);
            const float hx = vpX + 12.f * us, hy = vpY + 12.f * us;
            dl->AddRectFilled({ hx - 6.f * us, hy - 3.f * us },
                              { hx + ts.x + 6.f * us, hy + ts.y + 3.f * us },
                              IM_COL32(0x0A, 0x0A, 0x0B, 160), 4.f * us);
            e15_text(dl, 11.f, { hx, hy }, IM_COL32(0xED, 0xED, 0xEE, 230), hb);
            g_e15_stat_hud = 1;
        }
    }

    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        /* M3-4: yalniz bu kare atlanir; sonraki kare normal devam eder. */
        frameExc = true;
        InterlockedIncrement(&g_m3_exc_say);
        e4Cizilen = 0;
        if (itemN == 0 && g_aday_n > 0) itemN = g_aday_n;
    }

    g_m2_aday = g_discovery_done ? g_aday_n : 0;
    g_m2_gecen = itemN;
    g_m2_cizilen = e4Cizilen;
    g_p6_self_cizilen = 0; /* D4/P6: draw loop kendi'yi zaten atlar */

    /* P3 (DETERMINISTIK): yon TAKLA ATMASI YOK. Offset bir kez kilitlenince
       cizim karari sabittir (self -> atla; deger==own -> TAKIM -> atla;
       aksi -> DUSMAN -> ciz). Otomatik ters-cevirme kaldirildi. Yalnizca
       kilitli alan kalici olarak okunamaz hale gelirse (ard arda hic gecerli
       okuma yok) kilidi sifirlayip yeniden ogreniriz; bu tek guvenli tepkidir. */
    g_p3_cizilen = g_p3_draw_farkli;
    g_p3_beklenen = g_p2_farkli;
    g_p3_ters_streak = 0;
    if (!g_team_safe && g_proven_team_off && g_tc_team_ofs == g_proven_team_off) {
        if (g_p3_read_ok == 0 && g_p3_read_bad > 0) {
            g_p3_tutar_streak++;
            if (g_p3_tutar_streak >= P3_TUTAR_FRAMES) {
                /* alan gecersizlesti: kilidi birak, sonraki taramada yeniden ogren */
                g_tc_lock = 0; g_tc_lock_streak = 0;
                g_tc_lock_ofs = 0; g_tc_lock_own = 0;
                g_tc_cand_ofs = 0; g_tc_cand_own = 0;
                g_tc_last_scan = 0;
                g_p3_tutar_streak = 0;
                e15_log("P3 kilitli alan okunamadi, yeniden ogren (bad=%d)", g_p3_read_bad);
            }
            g_p3_yon = "bekliyor";
        } else {
            g_p3_tutar_streak = 0;
            g_p3_yon = g_tc_lock ? "kilitli" : "ogreniyor";
        }
    } else {
        g_p3_tutar_streak = 0;
        g_p3_yon = (g_tc_lock && g_tc_source == 1) ? "kilitli" : "bekliyor";
    }
    {
        const char* neden = "yok";
        if (g_m2_cizilen == 0 && g_m2_gecen > 0) {
            const int skipped = g_diag_maxdist + g_diag_teamskip + g_diag_enemyskip;
            if (frameExc) neden = "istisna";
            else if (!doDraw) neden = "kapi";
            else if (g_diag_drawN <= 0) neden = "ust_sinir";
            else if (g_diag_budgetcut > 0 && skipped < g_diag_drawN) neden = "kare_butcesi";
            else if (skipped >= g_diag_drawN) neden = "dedupe";
            else if (g_m2_gecen <= 0) neden = "bos_liste";
            else neden = "dedupe";
            g_m2_neden = neden;
            const ULONGLONG nowM2 = GetTickCount64();
            if (!g_m2_last_zero_log || (nowM2 - g_m2_last_zero_log) >= 200) {
                g_m2_last_zero_log = nowM2;
                e15_log("M2 aday=%d gecen=%d cizilen=%d neden=%s",
                        g_m2_aday, g_m2_gecen, g_m2_cizilen, neden);
            }
        } else {
            g_m2_neden = "yok";
        }
    }

    /* P4: bekci - actor>0 && cizilen==0 -> 3 kare -> 60 kare devre disi.
       Devre disi karelerde sayaç ilerlemez; 30 sn penceresinde en fazla
       2 yeniden deneme yapilir; D4 (kendi govdesi) asla geri gelmez. */
    if (g_p4_devre_disi > 0) {
        g_p4_zero_streak = 0;
        g_p4_sifir_kare = 0;
    } else if (doDraw && g_m2_aday > 0) {
        if (e4Cizilen == 0) g_p4_zero_streak++;
        else g_p4_zero_streak = 0;
        g_p4_sifir_kare = g_p4_zero_streak;
        if (g_p4_zero_streak >= 3) {
            const ULONGLONG nowP4 = GetTickCount64();
            if (g_p4_window_start && (nowP4 - g_p4_window_start) >= 30000) {
                g_p4_window_start = 0;
                g_p4_window_retries = 0;
            }
            if (g_p4_window_retries >= 2) {
                /* 30 sn icindeki 2 deneme sinirina ulasildi: bekle */
                g_p4_zero_streak = 0;
                g_p4_sifir_kare = 0;
            } else {
                if (!g_p4_window_start) g_p4_window_start = nowP4;
                g_p4_window_retries++;
                g_p4_devre_disi = 60;
                g_p4_deneme++;
                g_p4_sifir_kare = g_p4_zero_streak;
                g_p4_zero_streak = 0;
                /* Duzeltme: ogrenilen offset/kaynak SIFIRLANMAZ. Yalniz
                   devre_disi sayaci ile yeniden tetiklenme 60 kare
                   engellenir; team_check sifirlamaz (bkz. team_check_update).
                   Boylece kendi takim gizlemede offset kaybolup yeniden
                   ogrenme beklemesinden dogan bozulma olmaz. D4 (kendi)
                   zaten ayri ele alinir. */
                g_p3_yon = "bekle";
                e15_log("P4 sifir_kare=%d devre_disi=60 deneme=%d (offset korundu)",
                        g_p4_sifir_kare, g_p4_deneme);
            }
        }
    } else {
        g_p4_zero_streak = 0;
        g_p4_sifir_kare = 0;
    }

    /* M4: 30 sn boyunca saniyede bir ornek; cizilen==0 ornek sayisi.
       Lobide/aday yokken olcum baslamaz; gercek hedef varken cizim
       surekliligi olculur. */
    /* M4: yalniz cizilebilir (filtre sonrasi) hedef varken ornekle;
       boylece takim filtresi/odayan bos kareler sahte sifir sayilmaz. */
    m4_update(doDraw && drawableN > 0 && g_m2_aday > 0,
              g_m2_aday, g_m2_gecen, g_m2_cizilen);

    QueryPerformanceCounter(&q1);
    double hookMs = (s_freq.QuadPart > 0)
        ? (1000.0 * (double)(q1.QuadPart - q0.QuadPart) / (double)s_freq.QuadPart) : 0.0;
    g_e15_last_ms = (float)hookMs;
    g_e15_nodes = g_nE;
    g_e15_drawn = e4Cizilen;

    {
        static ULONGLONG lastProof = 0;
        const ULONGLONG nowP = GetTickCount64();
        if (!lastProof || (nowP - lastProof) >= 1000) {
            lastProof = nowP;
            e15_log("[A-ESP] kutu=%d dolgu=%d snap=%d isim=%d mesafe=%d hp=%d/%d nokta=%d kafa=%d golge=%d kesik=%d takim=%d dusman=%d bilinmeyen=%d sinir=%d ms=%.1f",
                    g_e15_stat_box, g_e15_stat_fill, g_e15_stat_snap,
                    g_e15_stat_name, g_e15_stat_dist, g_e15_stat_hp,
                    g_e15_stat_hp_valid, g_e15_stat_dot, g_e15_stat_head,
                    g_e15_stat_shadow, g_e15_stat_dash, g_e15_stat_team,
                    g_e15_stat_enemy, g_e15_stat_unk, e4Sinir, (float)hookMs);
            e15_log("[A-ESP2] silah=%d ok=%d nisangah=%d hud=%d filtreD=%d filtreT=%d solma=%d arka=%d menuGizle=%d okuma=%d",
                    g_e15_stat_weapon, g_e15_stat_arrow, g_e15_stat_aim,
                    g_e15_stat_hud, g_e15_stat_filt_enemy, g_e15_stat_filt_team,
                    g_e15_stat_visfade, g_e15_stat_behind, g_e15_stat_hidemenu,
                    g_e15_reads_s);
            {
                const bool aralikOk = (g_tc_range_ok != 0) &&
                                      g_e15_stat_filt_team >= 0 &&
                                      g_e15_stat_filt_team <= 7;
                e15_log("TEAM_OFS=0x%X kaynak=%s gizlenen=%d dusman=%d aralik=%s",
                        (unsigned)g_tc_team_ofs,
                        (g_tc_source == 1) ? "alan" : (g_tc_source == 2 ? "model" : "kapali"),
                        g_e15_stat_filt_team, g_e15_stat_enemy,
                        aralikOk ? "ok" : "sapma");
            }
            /* P1-P6 kanit satirlari */
            e15_log("P1 plr=0x%08X gecerli=%d kontrol=%s",
                    (unsigned)g_p1_player, g_p1_valid ? 1 : 0,
                    (g_p1_control && g_tc_source != 0) ? "aktif" : "kapali");
            e15_log("P2 aday=%s secilen=0x%X kaynak=%s",
                    g_p2_aday[0] ? g_p2_aday : "(yok)",
                    (unsigned)g_tc_team_ofs,
                    (g_tc_source == 1) ? "alan" : (g_tc_source == 2 ? "model" : "kapali"));
            e15_log("P2-DBG n=%d %s", g_p2dbg_n ? g_p2dbg_n : 0,
                    g_p2dbg[0] ? g_p2dbg : "(bos)");
            e15_log("P3 cizilen=%d beklenen=farkli yon=%s",
                    g_p3_cizilen, g_p3_yon ? g_p3_yon : "dogru");
            e15_log("P4 sifir_kare=%d devre_disi=%d deneme=%d",
                    g_p4_sifir_kare, g_p4_devre_disi, g_p4_deneme);
            e15_log("P6 kendi_dusen=%d kendi_cizilen=%d",
                    g_p6_self_dusen, g_p6_self_cizilen);
            /* W1-W5 kanit satirlari */
            e15_log("W1 HP_OFS=0x%X kararli=%d kapsam=%d/%d",
                    (unsigned)g_w1_hp_ofs, g_w1_kararli, g_w1_kapsam, g_w1_total);
            /* HP-DBG: her adayin secilen can alani degeri. Olumde bir oyuncu
               icine hp=0 gorunursa o an kutu aninda kalkar (kanit). */
            {
                char hb[256] = { 0 };
                int hi = 0;
                for (int i = 0; i < g_nE && hi < (int)sizeof(hb) - 32; i++) {
                    if (!g_aday[i]) continue;
                    int32_t hv = -1;
                    const bool ok = e15_hp_raw(g_e[i], &hv);
                    hi += snprintf(hb + hi, sizeof(hb) - (size_t)hi, "%s%.10s=%d",
                                   hi ? "," : "", g_e[i].name, ok ? (int)hv : -1);
                }
                e15_log("HP-DBG ofs=0x%X vals=(%s)", (unsigned)g_w1_hp_ofs, hb);
            }
            e15_log("W2 name_ok=%d ornek=(%s)", g_w2_ok, g_w2_sample);
            {
                char distB[192] = { 0 };
                int di = 0;
                for (int s = 0; s <= 10 && di < (int)sizeof(distB) - 24; s++) {
                    if (!g_w3_dist[s]) continue;
                    di += snprintf(distB + di, sizeof(distB) - (size_t)di, "%s%d=%d",
                                   di ? "," : "", s, g_w3_dist[s]);
                }
                e15_log("W3 puan_dagilim=(%s) oyuncu=%d dusen=%d ceset=%d",
                        distB, g_w3_oyuncu, g_w3_dusen, g_w3_ceset);
            }
            e15_log("W4 sentinel=%d yukseklik=%d sicrama=%d dedupe=%d",
                    g_w4_sentinel, g_w4_height, g_w4_jump, g_w4_dedupe);
            e15_log("W5 puan_etiket=%s cizilen=%d anahtar=%s",
                    (cfg.showScore && g_w5_label > 0) ? "ok" : "yok",
                    g_w5_label, cfg.showScore ? "acik" : "kapali");
            /* MASTER-2 ek kanitlari */
            e15_log("B gecerli=%d kontrol=%s", g_p1_valid ? 1 : 0,
                    (g_p1_control && g_tc_source != 0) ? "aktif" : "kapali");
            e15_log("C aday=%s oran=%.2f karar=%s kaynak=%s",
                    g_p2_aday[0] ? g_p2_aday : "(yok)",
                    (g_p2_esit + g_p2_farkli) > 0 ? (double)g_p2_esit / (double)(g_p2_esit + g_p2_farkli) : 0.0,
                    (g_tc_source == 1) ? "kabul" : "red",
                    (g_tc_source == 1) ? "alan" : (g_tc_source == 2 ? "model" : "kapali"));
            e15_log("D onek=(%s) uzunluk=%u eslesme=%s karar=%s",
                    g_tc_prefix, (unsigned)strlen(g_tc_prefix),
                    g_tc_prefix[0] ? "var" : "yok",
                    (g_tc_source == 2) ? "kabul" : (g_tc_source == 1 ? "atlanmis" : "red"));
            e15_log("E cizilen=%d beklenen=%d yon=%s sifir_kare=%d devre_disi=%d",
                    g_p3_cizilen, g_p2_farkli, g_p3_yon ? g_p3_yon : "dogru",
                    g_p4_sifir_kare, g_p4_devre_disi);
            e15_log("H dusen=%d uyari=%d",
                    g_p6_self_dusen, (g_p1_valid ? 0 : 1));
            e15_log("F visfade=%d behind=%d kesik=%d",
                    g_e15_stat_visfade, g_e15_stat_behind, g_e15_stat_dash);
            e15_log("G gecen=%d kural=%s", g_g_gecen, g_g_kural ? g_g_kural : "gevsek");
            e15_log("J yol=%s h_yakin=%.1f h_uzak=%.1f mono=%d",
                    g_k2_path_bounds ? "bounds" : "yedek",
                    g_e15_stat_h_near, g_e15_stat_h_far, g_e15_stat_mono);
            e15_log("K doku=%s cizilen=%d",
                    (g_avatar_tex_ok && g_avatar_tex) ? "yuklendi" : "hata",
                    g_avatar_drawn);
            e15_log("NADE uyari=%d nokta=%d", g_nade_warn, g_e15_stat_dot);
            e15_log("A actor=%d kendi=%d takim=%d dusman=%d mesafe=%d proj=%d g3=%d cizilen=%d suzgecsiz=%d",
                    g_m2_aday, g_p6_self_dusen, g_diag_teamskip, g_diag_enemyskip,
                    g_diag_maxdist, g_diag_projfail, g_diag_g3red, g_m2_cizilen,
                    cfg.noFilterDraw ? 1 : 0);
            /* M2/M3/M4 kanit satirlari */
            e15_log("M2 aday=%d gecen=%d cizilen=%d neden=%s",
                    g_m2_aday, g_m2_gecen, g_m2_cizilen, g_m2_neden);
            e15_log("M2D g3red=%d proj_fail=%d ekran_disi=%d kucuk=%d maxdist=%d kendi=%d takim=%d dusman=%d butce_kis=%d drawN=%d",
                    g_diag_g3red, g_diag_projfail, g_diag_offscreen,
                    g_diag_kucuk, g_diag_maxdist, g_diag_selfptr,
                    g_diag_teamskip, g_diag_enemyskip,
                    g_diag_budgetcut, g_diag_drawN);
            e15_log("M3 butce_cizim=10 kapi=etkisiz tampon=cift istisna=devam");
            /* K1-K3 zorunlu kanit satirlari */
            e15_log("K1 BOUNDS_OFS=0x%X tutan=%d model_tutarli=%d anomali=%d eski=0x%X eski_tutan=%d eski_tutarli=%d",
                    (unsigned)g_bounds_ofs, g_bounds_tutan,
                    g_bounds_model_tutarli, g_bounds_fp_anomali,
                    (unsigned)g_bounds_old_ofs, g_bounds_old_tutan,
                    g_bounds_old_model_tutarli);
            e15_log("K2 yol=%s h_yakin=%.1f h_uzak=%.1f mono=%d bnd=%d yedek=%d",
                    g_k2_path_bounds ? "bounds" : "yedek",
                    g_e15_stat_h_near, g_e15_stat_h_far,
                    g_e15_stat_mono, g_k2_bounds_items,
                    g_k2_fallback_items);
            {
                const int kn = itemN < 3 ? itemN : 3;
                for (int j = 0; j < kn; j++)
                    e15_log("K2-KAL yakin%d h_px=%.1f", j + 1, items[j].h);
                for (int j = 0; j < kn; j++)
                    e15_log("K2-KAL uzak%d h_px=%.1f", j + 1,
                            items[itemN - 1 - j].h);
            }
            e15_log("K3 doku=%s boyut=%.1f cizilen=%d",
                    (g_avatar_tex_ok && g_avatar_tex) ? "yuklendi" : "hata",
                    (g_avatar_drawn > 0) ? g_avatar_last_size : cfg.avatarSize,
                    g_avatar_drawn);
        }
    }

    if (yLog) {
        e15_log("[Z4] yazilan=%d temizlenen=%d bit=%d cizilen=%d",
                g_y4_yazilan, g_y4_temizlenen, g_y4_bit, e4Cizilen);
        e15_log("[KANIT] vp=%.0fx%.0f@%.0f,%.0f itN=%d char=%d aday=%d gecerli=%d cizilen=%d ms=%.1f",
                vpW, vpH, vpX, vpY, itemN, g_char_n, g_aday_n,
                e4Gecerli, e4Cizilen, (float)hookMs);
    }
}
