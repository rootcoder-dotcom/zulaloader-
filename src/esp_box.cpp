/* ============================================================
   esp_box.cpp - BOLUM 1: bbox tabanli ESP kutusu.
   Kutu DAIMA bbox'in 8 dunya kosesinden uretilir; origin'e sabit
   yukseklik eklenmez (yalniz yedek yolda ayak/bas ayri projekte
   edilir). hpOff BOS -> canlilik flags + model + latch ile.
   Tum yorumlar ASCII-only (c/g/i/o/s/u).

   DISASM KANITI (acknex.dll 8.4.6.1, ImageBase 0x10000000):
   - vec_for_ent 0x100AA750: wrapper (out, ent) 2 arg aliyor,
     3. argu HIC okumuyor (ic calla sabit 0,0 push ediliyor).
     "num 0..7" bu export ile MUMKUN DEGIL.
   - vec_for_min 0x100AAD70 / vec_for_max 0x100AADA0: (out, ent)
     2 arg cdecl -> dunya AABB min/max (donus = out). 8 kose bu
     iki noktadan dunya uzayinda uretilir, hepsi projekte edilir.
   - vec_to_screen 0x100AA6B0: (v, view) 2 arg, yerinde projekte;
     bitisikte v[2] = derinlik (0 alti -> arkada).
   - view anchor: acknex + 0x252090 (her kare taze, cache YOK),
     [view]>>24 == 0x16 (CLASS_VIEW) dogrulamasi.

   KUTU SIRASI: model filtresi -> canlilik/latch -> team -> kutu
   (cizim). Kutu HESABI latch kontrolunden once yapilir cunku
   Kademe c ve guvenlik kontrolu projekte yukseklik ister; cizim
   yine son adimdadir.
   ============================================================ */
#include <Windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <cmath>
#include "imgui.h"
#include "ui_theme.h"

extern volatile bool g_open;
extern void e15_local_info(uintptr_t* ptr, int* team, int* teamOk);

/* ---------------- sabitler (kanitli) ---------------- */
#define EB_LIST_RVA      0x273E80u
#define EB_VIEW_RVA      0x252090u
#define EB_CAMPOS_RVA    0x27FC6Cu
#define EB_CLASS_VIEW    0x16u
#define EB_CLASS_ENT_A   0x04u
#define EB_CLASS_ENT_B   0x05u
#define EB_MAX_WALK      4096        /* GOREV: guard 4096 */
#define EB_REPEAT_WIN    8
#define EB_WIN           0x40u
#define EB_ENT_MODEL     0x260u
#define EB_MODEL_NAME    0x10u
#define EB_DEFAULT_POS   0x3DCu
#define EB_DEFAULT_MODEL 0x260u
#define EB_DEFAULT_FLAGS 0x34u
#define EB_DEFAULT_TEAM  0x8Cu
#define EB_CTX_N         64
#define EB_RECT_N        48
#define EB_MDL_CACHE_N   64
#define EB_H_DEFAULT     68.f        /* GOREV: bilinmeyen model 68 */
#define EB_SPAWN_JUMP    200.f       /* GOREV: respawn sicrama esigi */
#define EB_RAGDOLL_RATIO 0.45f       /* GOREV: baseline'in %45'i */
#define EB_HEALTHY_UNL   10          /* saglikli kare -> guvenlik unlatch */
#define EB_STAT_MS       5000        /* seen/dead/proj log araligi */

/* ---------------- tipler ---------------- */
typedef float* (__cdecl *PFN_eb_v3)(float*, void*);
typedef void*  (__cdecl *PFN_eb_next)(void*);
typedef void   (__cdecl *PFN_eb_v2s)(float*, void*);

/* ---------------- durum ---------------- */
static HMODULE    g_ax = NULL;
static PFN_eb_v3  g_vmin = NULL;
static PFN_eb_v3  g_vmax = NULL;
static PFN_eb_v2s g_v2s  = NULL;
static PFN_eb_next g_next = NULL;
static bool       g_ok = false;      /* export resolve basarili */
static bool       g_viewOk = false;  /* son karede view gecerli */

/* offsets (kendi parse; salt okunur -> acknexVer gate gerekmez) */
static uint32_t g_offPos = EB_DEFAULT_POS;
static uint32_t g_offModel = EB_DEFAULT_MODEL;
static uint32_t g_offFlags = EB_DEFAULT_FLAGS;
static uint32_t g_offTeam = EB_DEFAULT_TEAM;
static uint32_t g_offHp = 0;         /* kanitlanmadi -> 0 (fail-closed) */

/* canlilik kalibrasyonu (Kademe a) */
static bool     g_calDone = false;
static int      g_calN = 0;
static int      g_calEntN = 0;
static uint32_t g_calEnt[8] = { 0 };
static uint16_t g_calCnt[32];
static uint32_t g_liveMask = 0;      /* 0 = kademe a kapali */

/* model ad cache (LRU) */
struct EbMdl {
    bool     used;
    uint32_t model;
    uint32_t stamp;
    char     name[48];
    int      nameOk;                 /* 1 = okundu */
    int      isPlayer;               /* 1 = oyuncu (ad filtresi) */
};
static EbMdl    g_mdl[EB_MDL_CACHE_N];
static uint32_t g_mdlStamp = 0;

/* entity context (canlilik/latch) */
struct EbCtx {
    bool     used;
    uint32_t ptr;
    uint32_t model;                  /* latch/olusturma anindaki model */
    uint32_t stamp;
    float    spawn[3];               /* olusturma ani konumu (ham, motor duzeni) */
    float    last[3];                /* son kare konumu */
    float    baseHW;                 /* baseline: ekranYukseklik * derinlik */
    int      healthy;                /* art arda saglikli kare (guvenlik unlatch) */
    bool     latched;
};
static EbCtx    g_ctx[EB_CTX_N];
static uint32_t g_frame = 0;

/* yayinlanan kutular (e15 yazi icin; bir sonraki karede okunur) */
static uint32_t g_rectPtr[EB_RECT_N];
static float    g_rectBox[EB_RECT_N][4];
static int      g_rectN = 0;

/* teleskop */
static uint64_t g_statT = 0;
static int      g_lSeen = 0, g_lDead = 0, g_lProj = 0;
static uint64_t g_slowT = 0;

/* ---------------- guvenli okuma / motor cagrisi ---------------- */
static bool eb_read(uintptr_t addr, void* dst, size_t n)
{
    if (addr < 0x10000u || !dst || !n) return false;
    __try {
        memcpy(dst, (const void*)addr, n);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

static uint32_t eb_rd32(uintptr_t addr)
{
    uint32_t v = 0;
    if (!eb_read(addr, &v, 4)) return 0;
    return v;
}

static bool eb_vmin(float out[3], void* ent)
{
    if (!g_vmin) return false;
    __try { g_vmin(out, ent); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

static bool eb_vmax(float out[3], void* ent)
{
    if (!g_vmax) return false;
    __try { g_vmax(out, ent); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

static bool eb_v2s(float v[3], void* view)
{
    if (!g_v2s || !view) return false;
    __try { g_v2s(v, view); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return true;
}

static void* eb_next(void* ent)
{
    if (!g_next) return NULL;
    void* r = NULL;
    __try { r = g_next(ent); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
    return r;
}

/* ---------------- offsets parse (kendi, bir kez) ---------------- */
static uint32_t eb_hex(const char* s)
{
    if (!s) return 0;
    while (*s == ' ' || *s == '\t' || *s == '=') s++;
    if (!*s || *s == '\r' || *s == '\n' || *s == '#') return 0;
    char* end = NULL;
    unsigned long v = strtoul(s, &end, 16);
    if (end == s) return 0;
    if (v > 0x4000ul) return 0;
    return (uint32_t)v;
}

static void eb_offsets_load(void)
{
    g_offPos = EB_DEFAULT_POS;
    g_offModel = EB_DEFAULT_MODEL;
    g_offFlags = EB_DEFAULT_FLAGS;
    g_offTeam = EB_DEFAULT_TEAM;
    g_offHp = 0;
    HANDLE h = CreateFileA("C:\\zula\\offsets.ini", GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, 0, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        char buf[4096];
        memset(buf, 0, sizeof(buf));
        DWORD rd = 0;
        ReadFile(h, buf, sizeof(buf) - 1, &rd, NULL);
        CloseHandle(h);
        char* p = buf;
        while (p && *p) {
            char* line = p;
            char* nl = strchr(p, '\n');
            if (nl) { *nl = 0; p = nl + 1; } else { p = NULL; }
            size_t l = strlen(line);
            while (l && (line[l - 1] == '\r' || line[l - 1] == ' ' ||
                         line[l - 1] == '\t')) line[--l] = 0;
            if (!line[0] || line[0] == '#') continue;
            char* eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            const char* val = eq + 1;
            if (!strcmp(line, "posOff"))        g_offPos = eb_hex(val);
            else if (!strcmp(line, "modelOff")) g_offModel = eb_hex(val);
            else if (!strcmp(line, "flagsOff")) g_offFlags = eb_hex(val);
            else if (!strcmp(line, "teamOff"))  g_offTeam = eb_hex(val);
            else if (!strcmp(line, "hpOff"))    g_offHp = eb_hex(val);
        }
    }
    /* varsayilana dus (okunamadi / gecersiz) */
    if (!g_offPos || (g_offPos & 3u)) g_offPos = EB_DEFAULT_POS;
    if (!g_offModel || (g_offModel & 3u)) g_offModel = EB_DEFAULT_MODEL;
    if (!g_offFlags || (g_offFlags & 3u)) g_offFlags = EB_DEFAULT_FLAGS;
    if (!g_offTeam) g_offTeam = EB_DEFAULT_TEAM;
    if (g_offHp > 0x1000u) g_offHp = 0;
    if (g_offHp && g_offHp == g_offTeam) g_offHp = 0;
    Note("[esp] offsets pos=0x%X model=0x%X flags=0x%X team=0x%X hp=%s",
         g_offPos, g_offModel, g_offFlags, g_offTeam,
         g_offHp ? "var" : "YOK (kademe 0 kapali)");
}

/* ---------------- model adi / sinif filtresi ---------------- */
static bool eb_has_ci(const char* s, const char* sub)
{
    if (!s || !sub || !*sub) return false;
    for (; *s; s++) {
        const char* a = s;
        const char* b = sub;
        while (*a && *b) {
            char ca = *a, cb = *b;
            if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 32);
            if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 32);
            if (ca != cb) break;
            a++; b++;
        }
        if (!*b) return true;
    }
    return false;
}

/* olu beden adi -> kutu alma */
static bool eb_is_corpse(const char* s)
{
    if (!s || !*s) return false;
    if (eb_has_ci(s, "_DEAD") || eb_has_ci(s, "DEAD_") ||
        eb_has_ci(s, "CORPSE") || eb_has_ci(s, "CESET") ||
        eb_has_ci(s, "_OLU") || eb_has_ci(s, "OLU_")) return true;
    return false;
}

/* MODEL BEYAZ LISTESI: player/char/FPS_ + cfg modelPrefix onekleri.
   Eleme: silah/anim/mesh/head/olu. 0 donerse entity cizilmez
   (prop/arac kutu almaz); taninmayan oyuncu modeli cfg
   modelPrefix ile genisletilebilir. */
static bool esp_is_player_model(const char* s)
{
    if (!s || !*s) return false;
    if (eb_has_ci(s, "SIL_")) return false;
    if (eb_has_ci(s, "ANIM")) return false;
    if (eb_has_ci(s, "MESH")) return false;
    if (eb_has_ci(s, ".MDL")) return false;
    if (eb_has_ci(s, "_HED") || eb_has_ci(s, "_HEAD") ||
        eb_has_ci(s, "_KOL")) return false;
    if (eb_is_corpse(s)) return false;
    if (eb_has_ci(s, "PLAYER")) return true;
    if (eb_has_ci(s, "CHAR")) return true;
    if (eb_has_ci(s, "FPS_")) return true;
    /* cfg onek listesi (virgul/noktali virgul/bosluk ile) */
    const char* p = cfg.modelPrefix;
    while (p && *p) {
        while (*p == ',' || *p == ';' || *p == ' ' || *p == '\t') p++;
        char tok[32];
        int n = 0;
        while (*p && *p != ',' && *p != ';' && *p != ' ' && *p != '\t' &&
               n < (int)sizeof(tok) - 1) tok[n++] = *p++;
        tok[n] = 0;
        if (n >= 3 && eb_has_ci(s, tok)) return true;
    }
    return false;
}

static bool eb_read_model_name(uint32_t model, char* out, size_t cap)
{
    if (!out || cap < 2) return false;
    out[0] = 0;
    if (model < 0x10000u || (model & 3u)) return false;
    char buf[48];
    memset(buf, 0, sizeof(buf));
    if (!eb_read((uintptr_t)model + EB_MODEL_NAME, buf, sizeof(buf))) {
        if (!eb_read((uintptr_t)model + EB_MODEL_NAME, buf, 24)) return false;
    }
    buf[sizeof(buf) - 1] = 0;
    size_t i = 0;
    for (; i + 1 < cap && buf[i]; i++) {
        unsigned char c = (unsigned char)buf[i];
        if (c < 32 || c > 126) break;
        out[i] = (char)c;
    }
    out[i] = 0;
    return i > 0;
}

static EbMdl* eb_mdl_get(uint32_t model)
{
    if (model < 0x10000u || (model & 3u)) return NULL;
    EbMdl* freeS = NULL;
    EbMdl* oldest = NULL;
    for (int i = 0; i < EB_MDL_CACHE_N; i++) {
        EbMdl& m = g_mdl[i];
        if (m.used && m.model == model) { m.stamp = ++g_mdlStamp; return &m; }
        if (!m.used && !freeS) freeS = &m;
        if (m.used && (!oldest || m.stamp < oldest->stamp)) oldest = &m;
    }
    EbMdl* slot = freeS ? freeS : oldest;
    if (!slot) return NULL;
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->model = model;
    slot->stamp = ++g_mdlStamp;
    slot->nameOk = eb_read_model_name(model, slot->name, sizeof(slot->name));
    slot->isPlayer = slot->nameOk && esp_is_player_model(slot->name);
    return slot;
}

/* ---------------- entity context ---------------- */
static EbCtx* eb_ctx_find(uint32_t ptr)
{
    for (int i = 0; i < EB_CTX_N; i++)
        if (g_ctx[i].used && g_ctx[i].ptr == ptr) return &g_ctx[i];
    return NULL;
}

static EbCtx* eb_ctx_create(uint32_t ptr, const float pos[3], uint32_t model)
{
    EbCtx* slot = NULL;
    for (int i = 0; i < EB_CTX_N; i++)
        if (!g_ctx[i].used) { slot = &g_ctx[i]; break; }
    if (!slot) {
        slot = &g_ctx[0];
        for (int i = 1; i < EB_CTX_N; i++)
            if (g_ctx[i].stamp < slot->stamp) slot = &g_ctx[i];
    }
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->ptr = ptr;
    slot->model = model;
    slot->stamp = g_frame;
    memcpy(slot->spawn, pos, sizeof(slot->spawn));
    memcpy(slot->last, pos, sizeof(slot->last));
    return slot;
}

static float eb_dist3(const float a[3], const float b[3])
{
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* ---------------- kutu: bbox 8 kose ---------------- */
struct EbBox {
    float l, t, r, b;                /* ekran */
    float depth;                     /* merkez derinlik (v[2]) */
    float hw;                        /* yukseklik * derinlik (perspektif normalize) */
};

/* 8 dunya kosesi (vec_for_min/max) -> ekran min/max.
   Basarisiz kose ATILIR; n<2 veya w/h <2 px -> ok=0. */
static bool esp_box_from_ent(void* ent, void* view, EbBox* out)
{
    if (!ent || !view || !out) return false;
    float mn[3], mx[3];
    if (!eb_vmin(mn, ent) || !eb_vmax(mx, ent)) return false;
    for (int i = 0; i < 3; i++) {
        if (mn[i] > mx[i]) {
            float t = mn[i]; mn[i] = mx[i]; mx[i] = t;
        }
    }
    /* min=max=0 -> motor vermedi (basarisiz) */
    if (mn[0] == 0.f && mn[1] == 0.f && mn[2] == 0.f &&
        mx[0] == 0.f && mx[1] == 0.f && mx[2] == 0.f) return false;

    float minS[2] = { 1.e30f, 1.e30f };
    float maxS[2] = { -1.e30f, -1.e30f };
    int n = 0;
    for (int i = 0; i < 8; i++) {
        float v[3];
        v[0] = (i & 1) ? mx[0] : mn[0];
        v[1] = (i & 2) ? mx[1] : mn[1];
        v[2] = (i & 4) ? mx[2] : mn[2];
        if (!eb_v2s(v, view)) continue;       /* basarisiz -> kose at */
        if (!(v[2] > 0.f)) continue;          /* derinlik <= 0 -> arkada -> at */
        if (!isfinite(v[0]) || !isfinite(v[1])) continue;
        if (v[0] < minS[0]) minS[0] = v[0];
        if (v[1] < minS[1]) minS[1] = v[1];
        if (v[0] > maxS[0]) maxS[0] = v[0];
        if (v[1] > maxS[1]) maxS[1] = v[1];
        n++;
    }
    if (n < 2) return false;
    float w = maxS[0] - minS[0];
    float h = maxS[1] - minS[1];
    if (!(w >= 2.f) || !(h >= 2.f)) return false;

    /* merkez derinlik (Kademe c + tutarlilik) */
    float c[3];
    c[0] = (mn[0] + mx[0]) * 0.5f;
    c[1] = (mn[1] + mx[1]) * 0.5f;
    c[2] = (mn[2] + mx[2]) * 0.5f;
    if (!eb_v2s(c, view) || !(c[2] > 0.f) || !isfinite(c[2])) return false;

    out->l = minS[0]; out->t = minS[1];
    out->r = maxS[0]; out->b = maxS[1];
    out->depth = c[2];
    out->hw = h * c[2];
    return true;
}

/* model adina gore tablo (kanit geldikce doldurulur); bilinmeyen 68.
   Kanitli giris eklenince: static const struct { const char* key;
   float h; } k_tbl[] = { { "CHAR_ORNEK", 72.f }, ... }; */
static float esp_height_for(uint32_t ent, const char* name)
{
    (void)ent;
    (void)name;
    return EB_H_DEFAULT;
}

/* YEDEK YOL: ayak = ent+posOff, bas = ayak + h, AYRI projekte.
   Genislik = (ayak_y - bas_y) * 0.42, merkez ayak_x. */
static bool esp_box_fallback(void* ent, void* view, EbBox* out,
                             const char* mdlName)
{
    if (!ent || !view || !out || !g_offPos) return false;
    float feet[3];
    if (!eb_read((uintptr_t)ent + g_offPos, feet, sizeof(feet))) return false;
    if (!isfinite(feet[0]) || !isfinite(feet[1]) || !isfinite(feet[2])) return false;
    if (feet[0] == 0.f && feet[1] == 0.f && feet[2] == 0.f) return false;

    float h = esp_height_for((uint32_t)(uintptr_t)ent, mdlName);
    float head[3];
    head[0] = feet[0];
    head[1] = feet[1];
    head[2] = feet[2] + h;          /* motor duzeni: +2 = yukari */

    float fS[3], hS[3];
    memcpy(fS, feet, sizeof(fS));
    memcpy(hS, head, sizeof(hS));
    if (!eb_v2s(fS, view) || !eb_v2s(hS, view)) return false;
    if (!(fS[2] > 0.f) || !(hS[2] > 0.f)) return false;
    if (!isfinite(fS[0]) || !isfinite(fS[1]) ||
        !isfinite(hS[0]) || !isfinite(hS[1])) return false;

    float sh = fS[1] - hS[1];       /* ayak_y - bas_y (ekran px) */
    if (!(sh >= 2.f)) return false;
    float w = sh * 0.42f;
    if (!(w >= 2.f)) return false;

    out->l = fS[0] - w * 0.5f;
    out->r = fS[0] + w * 0.5f;
    out->t = hS[1];
    out->b = fS[1];
    out->depth = fS[2];
    out->hw = sh * fS[2];
    return true;
}

/* kalinlik mesafeye gore azalir */
static int esp_thick_for(float dist)
{
    int base = (int)(cfg.thick + 0.5f);
    if (base < 1) base = 1;
    if (base > 3) base = 3;
    if (dist > 20000.f) return 1;               /* 200 m+: en ince */
    if (dist > 10000.f) return (base > 2) ? base - 1 : base;
    return base;
}

static ImU32 eb_col(const float rgb[3], int alpha)
{
    int r = (int)(rgb[0] * 255.f + 0.5f);
    int g = (int)(rgb[1] * 255.f + 0.5f);
    int b = (int)(rgb[2] * 255.f + 0.5f);
    if (r < 0) r = 0; if (r > 255) r = 255;
    if (g < 0) g = 0; if (g > 255) g = 255;
    if (b < 0) b = 0; if (b > 255) b = 255;
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    return IM_COL32(r, g, b, alpha);
}

static void esp_draw_box(ImDrawList* dl, const EbBox* bx, ImU32 col, int th)
{
    if (!dl || !bx) return;
    ImGuiIO& io = ImGui::GetIO();
    dl->PushClipRect(ImVec2(0.f, 0.f), io.DisplaySize, true);
    dl->AddRect(ImVec2(bx->l, bx->t), ImVec2(bx->r, bx->b), col,
                0.f, 0, (float)th);
    dl->PopClipRect();
}

/* ---------------- resolve (enjeksiyon sonrasi BIR KEZ) ---------------- */
void esp_resolve_exports(void)
{
    if (g_ok) return;
    g_ax = GetModuleHandleA("acknex.dll");
    if (!g_ax) {
        Note("[-] esp: export yok (acknex.dll)");
        return;
    }
    g_vmin = (PFN_eb_v3)GetProcAddress(g_ax, "vec_for_min");
    g_vmax = (PFN_eb_v3)GetProcAddress(g_ax, "vec_for_max");
    g_v2s  = (PFN_eb_v2s)GetProcAddress(g_ax, "vec_to_screen");
    g_next = (PFN_eb_next)GetProcAddress(g_ax, "ent_next");
    if (!g_vmin || !g_vmax || !g_v2s) {
        Note("[-] esp: export yok");
        g_vmin = g_vmax = NULL;
        g_v2s = NULL;
        return;
    }
    /* vec_for_ent cozulmuyor: disasm gosteriyor ki 3. arg (num) hic
       okunmuyor -> 8 kose vec_for_min/max yolu ile uretiliyor. */
    Note("[esp] export: vmin=%p vmax=%p v2s=%p next=%p (vec_for_ent 3. arg yok)",
         (void*)g_vmin, (void*)g_vmax, (void*)g_v2s, (void*)g_next);
    eb_offsets_load();
    g_ok = true;
    Note("[esp] hazir (bbox 8 kose + latch canlilik)");
}

/* ---------------- e15 ile kose paylasimi ---------------- */
bool esp_box_active(void)
{
    return g_ok && g_viewOk && cfg.esp;
}

/* durum satiri icin: export cozuldu mu */
bool esp_box_ready(void)
{
    return g_ok;
}

bool esp_box_rect(uintptr_t ptr, float* out)
{
    if (!out) return false;
    for (int i = 0; i < g_rectN; i++) {
        if (g_rectPtr[i] == (uint32_t)ptr) {
            out[0] = g_rectBox[i][0];
            out[1] = g_rectBox[i][1];
            out[2] = g_rectBox[i][2];
            out[3] = g_rectBox[i][3];
            return true;
        }
    }
    return false;
}

int esp_hp_off(void)
{
    return g_ok ? (int)g_offHp : 0;
}

/* ---------------- canlilik kalibrasyonu (Kademe a) ---------------- */
static void eb_cal_entity(uint32_t ptr, uint32_t flags)
{
    if (g_calDone || !g_offFlags) return;
    bool fresh = true;
    for (int i = 0; i < 8; i++) {
        if (g_calEnt[i] == ptr) { fresh = false; break; }
    }
    if (fresh) {
        for (int i = 0; i < 8; i++) {
            if (!g_calEnt[i]) { g_calEnt[i] = ptr; g_calEntN++; break; }
        }
    }
    g_calN++;
    for (int i = 0; i < 32; i++)
        if (flags & (1u << i)) g_calCnt[i]++;

    bool enough = (g_calN >= 48 && g_calEntN >= 6) || g_calN >= 4096;
    if (!enough) return;
    uint32_t mask = 0;
    int need = (g_calN * 90) / 100;
    for (int i = 0; i < 32; i++)
        if (g_calCnt[i] > 0 && (int)g_calCnt[i] >= need) mask |= (1u << i);
    g_calDone = true;
    g_liveMask = mask;
    if (mask)
        Note("[esp] canlilik maskesi=0x%08X (n=%d ent=%d) -> kademe a aktif",
             mask, g_calN, g_calEntN);
    else
        Note("[esp] canlilik maskesi kararsiz (n=%d) -> kademe a KAPALI",
             g_calN);
}

/* ---------------- ana kare ---------------- */
void esp_render(void)
{
    g_rectN = 0;
    g_viewOk = false;
    if (!g_ok || !g_ax) return;
    if (!cfg.esp) return;

    uint64_t t0 = GetTickCount64();

    /* view: HER KARE taze oku (cache YOK) */
    void* view = NULL;
    uint32_t viewPtr = eb_rd32((uintptr_t)g_ax + EB_VIEW_RVA);
    if (viewPtr > 0x10000u && !(viewPtr & 3u)) {
        uint32_t tag = eb_rd32((uintptr_t)viewPtr);
        if ((tag >> 24) == EB_CLASS_VIEW) view = (void*)(uintptr_t)viewPtr;
    }
    g_viewOk = (view != NULL);
    if (!g_viewOk) return;

    /* kamera (mesafe icin), bir kere */
    float cam[3] = { 0, 0, 0 };
    bool camOk = eb_read((uintptr_t)g_ax + EB_CAMPOS_RVA, cam, sizeof(cam)) &&
                 isfinite(cam[0]) && isfinite(cam[1]) && isfinite(cam[2]);

    uintptr_t localPtr = 0;
    int localTeam = 0, teamOk = 0;
    e15_local_info(&localPtr, &localTeam, &teamOk);

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    bool allowDraw = dl && !(cfg.hideEspMenu && g_open);

    int seen = 0, dead = 0, proj = 0;
    g_frame++;

    uint32_t cur = eb_rd32((uintptr_t)g_ax + EB_LIST_RVA);
    int guard = 0;
    uint32_t rep[EB_REPEAT_WIN];
    int repN = 0;
    memset(rep, 0, sizeof(rep));

    while (cur && guard < EB_MAX_WALK) {
        guard++;
        if (cur < 0x10000u || (cur & 3u)) break;    /* bozuk zincir -> dur */
        for (int i = 0; i < EB_REPEAT_WIN; i++) {
            if (rep[i] == cur) { cur = 0; break; }  /* dongu -> dur */
        }
        if (!cur) break;
        rep[repN % EB_REPEAT_WIN] = cur;
        repN++;

        uint32_t ent = cur;

        /* next HER ZAMAN basta alinir; dongude break YOK (sadece continue) */
        uint32_t nxt = 0;
        void* np = eb_next((void*)(uintptr_t)ent);
        if (np) nxt = (uint32_t)(uintptr_t)np;
        if (!nxt) nxt = eb_rd32((uintptr_t)ent + 4u);
        if (nxt == ent) nxt = 0;
        cur = nxt;

        /* --- pencere oku (hdr + next + flags) --- */
        unsigned char win[EB_WIN];
        if (!eb_read((uintptr_t)ent, win, sizeof(win))) continue;
        uint32_t hdr = *(const uint32_t*)(win + 0);
        uint32_t cls = hdr >> 24;
        if (cls != EB_CLASS_ENT_A && cls != EB_CLASS_ENT_B) continue;

        /* --- model + beyaz liste --- */
        uint32_t model = eb_rd32((uintptr_t)ent + g_offModel);
        EbMdl* mi = (model >= 0x10000u) ? eb_mdl_get(model) : NULL;
        bool isPlayer;
        if (mi && mi->nameOk) {
            isPlayer = mi->isPlayer != 0;
        } else {
            /* mdl NULL veya ad okunamadi -> yedek: sinif bayti */
            isPlayer = (cls == EB_CLASS_ENT_A || cls == EB_CLASS_ENT_B);
        }
        if (!isPlayer) continue;
        if (localPtr && ent == (uint32_t)localPtr) continue;  /* self */

        /* --- konum (fail-closed) --- */
        float pos[3];
        if (!eb_read((uintptr_t)ent + g_offPos, pos, sizeof(pos))) continue;
        if (!isfinite(pos[0]) || !isfinite(pos[1]) || !isfinite(pos[2])) continue;
        if (pos[0] == 0.f && pos[1] == 0.f && pos[2] == 0.f) continue;
        seen++;

        /* --- context --- */
        EbCtx* c = eb_ctx_find(ent);
        if (!c) c = eb_ctx_create(ent, pos, model);

        /* --- UNLATCH (respawn): model degisti VEYA konum 200+ sicradi.
               Yeni baslangic: model guncellenir, baseline sifirlanir,
               o kare kademe a'dan muaf (respawn sinyaline guvenilir). --- */
        bool fresh = false;
        if (c->latched) {
            bool modelChg = (model != c->model);
            bool jump = eb_dist3(pos, c->last) > EB_SPAWN_JUMP;
            if (modelChg || jump) {
                c->latched = false;
                c->model = model;
                c->baseHW = 0.f;
                c->healthy = 0;
                memcpy(c->spawn, pos, sizeof(c->spawn));
                fresh = true;
            }
        }
        memcpy(c->last, pos, sizeof(c->last));
        c->stamp = g_frame;

        /* --- flags (pencere icinde, kademe a + kalibrasyon) --- */
        bool flagsOk = (g_offFlags + 4u) <= EB_WIN;
        uint32_t flags = flagsOk ? *(const uint32_t*)(win + g_offFlags) : 0;

        /* --- LATCH (canli taraf) --- */
        if (!c->latched) {
            /* Kademe 0: hp (yalniz hpOff dolu) */
            if (g_offHp) {
                int32_t hp = 0;
                if (eb_read((uintptr_t)ent + g_offHp, &hp, 4) &&
                    hp >= 0 && hp <= 200 && hp == 0) {
                    c->latched = true;
                }
            }
            /* Kademe a: flags canlilik maskesi (respawn karesinde atlanir) */
            if (!c->latched && !fresh && g_liveMask && flagsOk) {
                if ((flags & g_liveMask) != g_liveMask) c->latched = true;
            }
            /* Kademe b: model NULL veya degisti -> latch + model guncelle
               (aksi halde sonraki kare unlatch olup ceset geri cizilir) */
            if (!c->latched) {
                if (!model || (c->model && model != c->model)) {
                    c->latched = true;
                    c->model = model;
                }
            }
            /* kalibrasyon: latch'li OLMAYAN ornekler canli sayilir */
            if (!c->latched && flagsOk) eb_cal_entity(ent, flags);
        }

        /* --- KUTU: bbox 8 kose, yoksa yedek (cizimden once hesaplanir;
               Kademe c + guvenlik kontrolu projekte yukseklik ister) --- */
        EbBox bx;
        bool boxOk = esp_box_from_ent((void*)(uintptr_t)ent, view, &bx);
        if (!boxOk) {
            const char* nm = (mi && mi->nameOk) ? mi->name : NULL;
            boxOk = esp_box_fallback((void*)(uintptr_t)ent, view, &bx, nm);
        }
        if (boxOk) proj++;

        /* --- latch'li ise: GUVENLIK unlatch veya ayni karede kaybol --- */
        if (c->latched) {
            bool unl = false;
            if (g_liveMask && flagsOk && (flags & g_liveMask) == g_liveMask) {
                /* saglikli flags: baseline varsa ayakta da olmali */
                if (c->baseHW <= 0.f || (boxOk && bx.hw >= c->baseHW * 0.75f))
                    c->healthy++;
                else
                    c->healthy = 0;
                if (c->healthy >= EB_HEALTHY_UNL) unl = true;
            } else {
                c->healthy = 0;
            }
            if (!unl) {
                dead++;
                continue;              /* latched -> ayni karede cizilmez */
            }
            c->latched = false;
            c->healthy = 0;
            if (c->baseHW <= 0.f && boxOk) c->baseHW = bx.hw;
        }

        /* --- team degeri (fail-closed okuma) --- */
        int teamVal = -1;
        if (g_offTeam && g_offTeam < 0x1000u) {
            unsigned char tv = 0;
            if (eb_read((uintptr_t)ent + g_offTeam, &tv, 1) && tv <= 32)
                teamVal = (int)tv;
        }
        /* --- team filtresi (esp_team_pass):
               0 = herkes; 1 = sadece dusman (notr gorunur);
               2 = sadece kendi takimi (notr gizli).
               localTeam < 0 veya team cozulmedi -> filtre yok (herkes). --- */
        if (cfg.teamMode != 0 && teamOk && localTeam >= 0) {
            int tv2 = (teamVal >= 0) ? teamVal : 0;   /* okunamadi -> notr */
            if (cfg.teamMode == 1) {
                if (tv2 == localTeam) continue;
            } else {
                if (tv2 != localTeam) continue;
            }
        }

        if (!boxOk) continue;

        /* --- Kademe c: perspektif normalize yukseklik %45 alti -> latch
               (mesafe bagimsiz: h * derinlik ~ sabit world boyu) --- */
        if (c->baseHW <= 0.f) {
            c->baseHW = bx.hw;         /* ilk basarili kutu = baseline */
        } else if (bx.hw < c->baseHW * EB_RAGDOLL_RATIO) {
            c->latched = true;
            c->model = model;
            c->healthy = 0;
            dead++;
            continue;                  /* ragdoll yatisi -> ayni karede kaybol */
        }

        /* e15 yazi icin yayinla (kutu kapali olsa bile yazi demiri lazim) */
        if (g_rectN < EB_RECT_N) {
            g_rectPtr[g_rectN] = ent;
            g_rectBox[g_rectN][0] = bx.l;
            g_rectBox[g_rectN][1] = bx.t;
            g_rectBox[g_rectN][2] = bx.r;
            g_rectBox[g_rectN][3] = bx.b;
            g_rectN++;
        }

        if (!allowDraw || !cfg.box) continue;

        /* renk: rakip / takim / bilinmiyor */
        float colRgb[3];
        if (!teamOk || teamVal < 0) {
            colRgb[0] = cfg.colUnkC[0];
            colRgb[1] = cfg.colUnkC[1];
            colRgb[2] = cfg.colUnkC[2];
        } else if (teamVal == localTeam) {
            colRgb[0] = cfg.colTeamC[0];
            colRgb[1] = cfg.colTeamC[1];
            colRgb[2] = cfg.colTeamC[2];
        } else {
            colRgb[0] = cfg.colEnemy[0];
            colRgb[1] = cfg.colEnemy[1];
            colRgb[2] = cfg.colEnemy[2];
        }

        float dist = 1.e30f;
        if (camOk) dist = eb_dist3(pos, cam);
        int th = esp_thick_for(dist);
        esp_draw_box(dl, &bx, eb_col(colRgb, 255), th);
    }

    g_lSeen = seen;
    g_lDead = dead;
    g_lProj = proj;

    uint64_t now = GetTickCount64();
    if (!g_statT) g_statT = now;
    if (now - g_statT >= EB_STAT_MS) {
        Note("esp seen=%d dead=%d proj=%d", g_lSeen, g_lDead, g_lProj);
        g_statT = now;
    }

    uint64_t ms = now - t0;
    if (ms > 25 && now - g_slowT > 10000) {
        Note("[esp] kare sure asimi: %llu ms (seen=%d)", ms, seen);
        g_slowT = now;
    }
}
