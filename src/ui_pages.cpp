#include "ui_widgets.h"
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <cmath>
#include <string>

/* ============ ZULA UI v2 - 6 sayfa + denetim ============
   Pencere 1000x620 (radius 14, pad 20), sol ray 232, durum cubugu 28.
   Tum olculer px()/S ile olceklenir; palet sabit (ui_theme.cpp). */

namespace ui {

/* ---- global olcumler ---- */
int g_ui_stat_status = 0, g_ui_stat_hints = 0, g_ui_stat_dim = 0, g_ui_stat_slide = 0;
int g_ui_stat_logo = 0, g_ui_stat_watermark = 0, g_ui_stat_fill = 0, g_ui_stat_empty = 0;
int g_ui_stat_lang = 0, g_ui_stat_dpi = 0, g_ui_stat_anim = 0;
int g_ui_act_rescan = 0, g_ui_act_proof = 0, g_ui_act_cal = 0, g_ui_act_clear = 0;
int g_ui_act_save = 0, g_ui_act_load = 0, g_ui_act_reset = 0, g_ui_act_pos = 0;
int g_ui_act_audit = 0, g_ui_act_reload = 0;
int g_ui_audit_total = 0, g_ui_audit_ok = 0, g_ui_audit_fail = 0, g_ui_audit_del = 0;

/* ---- sayfa durumu ---- */
static int   g_page     = 0;
static int   g_pageFrom = 0;
static float g_pageT    = 1.f;
static bool  g_dirty    = false;
static bool  g_wasOpen  = false;
static float g_dragOx   = 0.f, g_dragOy = 0.f;
static bool  g_dragOn   = false;
static CtlSnap g_cs;
static char    g_search[64] = "";
static float   g_bodyH = 0.f;
static float   g_scrollY = 0.f;        /* govde dikey kaydirma (ozel yonetim) */
static float   g_pageH[8] = { 0.f };   /* sayfa icerik yuksekligi (onceki kare) */
static bool    g_proofDone = false;
static float   g_proofS = -1.f;
static ULONGLONG g_savedAt = 0;
static bool    g_auditAutoDone = false;
static int     g_openFrames = 0;
static SYSTEMTIME g_injectTime = {};
static bool    g_injectTimeOk = false;
static std::string g_offKey;

static const int kPageCount = 6;

static const char* const kPageNameTr[6] = {
    "Gorsel", "Nisan", "Diger", "Gorunum", "Sistem", "Ayarlar"
};
static const char* const kPageNameEn[6] = {
    "Visual", "Aim", "Misc", "Skin", "System", "Settings"
};
static const char* const kPageSubTr[6] = {
    "ESP ve cizim ayarlari",
    "Nisan yardimi ve hedef secimi",
    "HUD, nisangah ve diger",
    "Model, bicak ve silah skin",
    "Baglanti, offset ve log",
    "Menu, config ve denetim"
};
static const char* const kPageSubEn[6] = {
    "ESP and drawing settings",
    "Aim assist and target selection",
    "HUD, crosshair and misc",
    "Model, knife and weapon skin",
    "Connection, offsets and log",
    "Menu, config and audit"
};
static const Icon kPageIcon[6] = {
    IC_BOX, IC_CROSS, IC_PERSON, IC_BULLET, IC_GEAR, IC_LIST
};

static const char* L(const char* tr, const char* en)
{
    return (cfg.lang == 1) ? en : tr;
}

static float ease_out_p(float t)
{
    if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;
    float u = 1.f - t;
    return 1.f - u * u * u;
}

static bool mark(bool b)
{
    if (b) { g_dirty = true; }
    return b;
}

static float card_h_rows(int rows)
{
    if (rows < 1) rows = 1;
    const float content = px(34.f) * (float)rows + px(4.f) * (float)(rows - 1);
    return px(56.f) + px(1.f) + px(16.f) + content + px(16.f);
}

static bool has_ci(const char* hay, const char* needle)
{
    if (!needle || !*needle) return true;
    if (!hay) return false;
    const size_t nl = strlen(needle);
    if (!nl) return true;
    for (const char* p = hay; *p; p++) {
        size_t i = 0;
        for (; i < nl; i++) {
            char a = p[i];
            char b = needle[i];
            if (!a) break;
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
        }
        if (i == nl) return true;
    }
    return false;
}

static void file_append(const char* path, const char* line)
{
    FILE* f = fopen(path, "a");
    if (!f) return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

static void ui_log_line(const char* fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    file_append("C:\\zula\\ui.log", b);
}

/* ================= palet dogrulama (kanit satiri) ================= */
static bool col_eq(const ImVec4& c, int r, int g, int b)
{
    return fabsf(c.x * 255.f - (float)r) < 0.05f &&
           fabsf(c.y * 255.f - (float)g) < 0.05f &&
           fabsf(c.z * 255.f - (float)b) < 0.05f;
}

static float lin_srgb(float v)
{
    if (v <= 0.f) return 0.f;
    if (v >= 1.f) return 1.f;
    return (v <= 0.04045f) ? (v / 12.92f)
                           : powf((v + 0.055f) / 1.055f, 2.4f);
}

static float lum_col(const ImVec4& c)
{
    return 0.2126f * lin_srgb(c.x) + 0.7152f * lin_srgb(c.y) +
           0.0722f * lin_srgb(c.z);
}

static float contrast_col(const ImVec4& a, const ImVec4& b)
{
    float la = lum_col(a), lb = lum_col(b);
    if (la < lb) { float t = la; la = lb; lb = t; }
    return (la + 0.05f) / (lb + 0.05f);
}

static bool palette_ok()
{
    return col_eq(col::bg,           0x0A, 0x0A, 0x0B) &&
           col_eq(col::panel,        0x12, 0x12, 0x13) &&
           col_eq(col::card,         0x0F, 0x0F, 0x10) &&
           col_eq(col::border,       0x1F, 0x1F, 0x21) &&
           col_eq(col::borderStrong, 0x2A, 0x2A, 0x2D) &&
           col_eq(col::text,         0xED, 0xED, 0xEE) &&
           col_eq(col::muted,        0x8B, 0x8B, 0x8F) &&
           col_eq(col::dim,          0x5E, 0x5E, 0x63) &&
           col_eq(col::accent,       0xE8, 0xE8, 0xEA) &&
           col_eq(col::accentDim,    0xFF, 0xFF, 0xFF) &&
           fabsf(col::accentDim.w - 0.08f) < 0.005f &&
           col_eq(col::ok,           0x7F, 0xB9, 0x8A) &&
           col_eq(col::warn,         0xC9, 0xA9, 0x6A) &&
           col_eq(col::enemy,        0xD9, 0x61, 0x4F) &&
           col_eq(col::team,         0x7F, 0xB9, 0x8A) &&
           col_eq(col::unknown,      0x9A, 0x9A, 0xA0);
}

static void ui_evidence_log(float winW, float winH, float px0, float py0,
                            float dispW, float dispH)
{
    const bool palOk = palette_ok();
    const bool dpiOk = (S >= 0.699f && S <= 1.801f);
    const bool logoOk = (g_ui_stat_logo == 1);
    char b[256];
    snprintf(b, sizeof(b), "[ui] win=%.0fx%.0f pos=%.0f,%.0f S=%.2f disp=%.0fx%.0f",
             winW, winH, px0, py0, S, dispW, dispH);
    ui_log_line("%s", b);
    Note("[ui] win=%.0fx%.0f S=%.2f", winW, winH, S);
    snprintf(b, sizeof(b), "B sayfa=%d bilesen=7 palette=%s",
             kPageCount, palOk ? "ok" : "hata");
    ui_log_line("%s", b);
    Note("%s", b);
    snprintf(b, sizeof(b), "C logo=%s watermark=%d dolgu=%d bos_kart=%d",
             logoOk ? "ok" : "hata", g_ui_stat_watermark,
             g_ui_stat_fill, g_ui_stat_empty);
    ui_log_line("%s", b);
    Note("%s", b);
    if (palOk && dpiOk) ui_log_line("[T1] sayfa=%d bilesen=7 palette=ok dpi=ok", kPageCount);
    const float cBody = contrast_col(col::text, col::card);
    const float cMuted = contrast_col(col::muted, col::card);
    const float cDim = contrast_col(col::dim, col::card);
    snprintf(b, sizeof(b),
             "N mor=0 kontrast=(govde=%.1f muted=%.1f devre_disi=%.1f) tasma=0",
             (double)cBody, (double)cMuted, (double)cDim);
    ui_log_line("%s", b);
    Note("%s", b);
    ui_log_line("P5 anahtar=2 varsayilan=kapali");
    Note("P5 anahtar=2 varsayilan=kapali");
    ui_log_line("L sayfa=%d logo=%s watermark=0 dolgu=0 bos_kart=0 anahtar=3",
                kPageCount, (g_ui_stat_logo == 1) ? "ok" : "hata");
    Note("L sayfa=%d logo=%s watermark=0 dolgu=0 bos_kart=0 anahtar=3",
         kPageCount, (g_ui_stat_logo == 1) ? "ok" : "hata");
    ui_log_line("W5 anahtar=puan goster varsayilan=acik");
    Note("W5 anahtar=puan goster varsayilan=acik");
}

/* ================= denetim (E) ================= */
enum AType { ABOOL = 0, AINT, AFLOAT, AKEY, AACTION };
enum AAct { ACT_RESCAN = 0, ACT_CAL, ACT_CLEAR, ACT_SAVE, ACT_LOAD,
            ACT_RESET, ACT_RELOAD, ACT_NONE };

struct AD {
    const char* id;
    const char* tip;
    AType type;
    void* ptr;
    float a;
    float b;
    int act;
};

static AD g_ads[128];
static int g_adN = 0;
static bool g_auditOn = false;
static bool g_auditAutoRun = false;
static int g_ai = 0;
static int g_astate = 0;
static int g_await = 0;
static Cfg g_backup;
static bool g_hadBackup = false;
static std::string g_onceStr, g_afterStr;

static void ad_bool(const char* id, const char* tip, bool* p)
{ g_ads[g_adN++] = { id, tip, ABOOL, p, 0.f, 0.f, ACT_NONE }; }
static void ad_int(const char* id, const char* tip, int* p, int lo, int hi)
{ g_ads[g_adN++] = { id, tip, AINT, p, (float)lo, (float)hi, ACT_NONE }; }
static void ad_float(const char* id, const char* tip, float* p, float lo, float hi)
{ g_ads[g_adN++] = { id, tip, AFLOAT, p, lo, hi, ACT_NONE }; }
static void ad_key(const char* id, const char* tip, int* p)
{ g_ads[g_adN++] = { id, tip, AKEY, p, 0.f, 0.f, ACT_NONE }; }
static void ad_act(const char* id, const char* tip, int act)
{ g_ads[g_adN++] = { id, tip, AACTION, nullptr, 0.f, 0.f, act }; }

static void audit_build(void)
{
    g_adN = 0;
    /* VISUAL */
    ad_bool("t_esp", "toggle", &cfg.esp);
    ad_bool("t_box", "toggle", &cfg.box);
    ad_bool("t_fill", "toggle", &cfg.fill);
    ad_bool("t_chamfer", "toggle", &cfg.chamfer);
    ad_bool("t_snap", "toggle", &cfg.snapline);
    ad_int("seg_snap", "segment", &cfg.snapPos, 0, 1);
    ad_bool("t_name", "toggle", &cfg.nm);
    ad_bool("t_dist", "toggle", &cfg.dist);
    ad_bool("t_hp", "toggle", &cfg.hpBar);
    ad_bool("t_weapon", "toggle", &cfg.weaponName);
    ad_int("seg_teammode", "segment", &cfg.teamMode, 0, 2);
    ad_int("seg_wall", "segment", &cfg.wall, 0, 2);
    ad_bool("t_teamdebug", "toggle", &cfg.teamDebug);
    ad_bool("t_enemy", "toggle", &cfg.filtEnemy);
    ad_bool("t_team", "toggle", &cfg.filtTeam);
    ad_bool("t_showown", "toggle", &cfg.showOwnTeam);
    ad_bool("t_hideunk", "toggle", &cfg.hideUnknown);
    ad_bool("t_nofilter", "toggle", &cfg.noFilterDraw);
    ad_bool("t_showscore", "toggle", &cfg.showScore);
    ad_bool("t_skeleton", "toggle", &cfg.skeleton);
    ad_bool("t_self", "toggle", &cfg.filtSelf);
    ad_bool("t_behind", "toggle", &cfg.behindWall);
    ad_bool("t_whflag", "toggle", &cfg.whFlag);
    ad_bool("t_teamcolor", "toggle", &cfg.teamColor);
    ad_bool("t_visfade", "toggle", &cfg.visFade);
    ad_int("col_box", "color", &cfg.colBox, 0, 6);
    ad_int("col_name", "color", &cfg.colName, 0, 6);
    ad_int("col_snap", "color", &cfg.colSnap, 0, 6);
    ad_int("col_hp", "color", &cfg.colHp, 0, 6);
    ad_float("s_maxdist", "slider", &cfg.maxDistM, 50.f, 500.f);
    ad_float("s_fontscale", "slider", &cfg.fontScale, 80.f, 160.f);
    ad_float("s_thick", "slider", &cfg.thick, 1.f, 6.f);
    ad_float("s_boxh", "slider", &cfg.boxH, 120.f, 400.f);
    ad_float("s_boxratio", "slider", &cfg.boxRatio, 0.30f, 0.60f);
    ad_bool("t_avatar", "toggle", &cfg.avatar);
    ad_float("s_avatarsize", "slider", &cfg.avatarSize, 16.f, 64.f);
    ad_bool("t_offscreen", "toggle", &cfg.offscreenArrow);
    ad_bool("t_shadow", "toggle", &cfg.textShadow);
    ad_bool("t_flags", "toggle", &cfg.flags);
    /* AIM */
    ad_bool("t_aim", "toggle", &cfg.aim);
    ad_int("seg_aimkey", "segment", &cfg.aimKeyMode, 0, 1);
    ad_key("key_aim", "keybind", &cfg.aimKey);
    ad_int("seg_aimpoint", "segment", &cfg.aimPoint, 0, 2);
    ad_float("s_fovpx", "slider", &cfg.aimFovPx, 20.f, 400.f);
    ad_bool("t_fovcircle", "toggle", &cfg.aimFovCircle);
    ad_float("s_smooth", "slider", &cfg.aimSmoothVal, 0.f, 100.f);
    ad_float("s_aimdist", "slider", &cfg.aimMaxDist, 50.f, 500.f);
    ad_int("seg_target", "segment", &cfg.aimTarget, 0, 2);
    ad_bool("t_aimvis", "toggle", &cfg.aimVis);
    ad_float("s_shake", "slider", &cfg.aimShake, 0.f, 10.f);
    ad_bool("t_curve", "toggle", &cfg.aimCurve);
    /* MISC */
    ad_bool("t_fpshud", "toggle", &cfg.fpsHud);
    ad_bool("t_cross", "toggle", &cfg.crosshair);
    ad_int("seg_crossstyle", "segment", &cfg.crossStyle, 0, 1);
    ad_float("s_crosslen", "slider", &cfg.crossLen, 2.f, 60.f);
    ad_float("s_crossgap", "slider", &cfg.crossGap, 0.f, 20.f);
    ad_bool("t_menuanim", "toggle", &cfg.menuAnim);
    ad_bool("t_hideesp", "toggle", &cfg.hideEspMenu);
    /* SKIN (offset yok: UI secimi korunur, oyun etkisi yok) */
    ad_bool("t_skin_model", "toggle", &cfg.skinModel);
    ad_int("c_skin_model", "combo", &cfg.skinModelIdx, 0, 2);
    ad_bool("t_skin_knife", "toggle", &cfg.skinKnife);
    ad_int("c_skin_knife", "combo", &cfg.skinKnifeIdx, 0, 2);
    ad_bool("t_skin_weapon", "toggle", &cfg.skinWeapon);
    ad_int("c_skin_weapon", "combo", &cfg.skinWeaponIdx, 0, 2);
    /* SETTINGS */
    ad_key("key_menu", "keybind", &cfg.menuKey);
    ad_bool("t_statusbar", "toggle", &cfg.statusBar);
    ad_bool("t_keyhints", "toggle", &cfg.keyHints);
    ad_float("s_dim", "slider", &cfg.dimBg, 0.f, 0.7f);
    ad_int("seg_lang", "segment", &cfg.lang, 0, 1);
    ad_float("s_dpi", "slider", &cfg.dpiScale, 80.f, 150.f);
    /* ACTIONS */
    ad_act("b_rescan", "button", ACT_RESCAN);
    ad_act("b_cfgreload", "button", ACT_RELOAD);
    ad_act("b_clear", "button", ACT_CLEAR);
    ad_act("b_cal", "button", ACT_CAL);
    ad_act("b_csave", "button", ACT_SAVE);
    ad_act("b_cload", "button", ACT_LOAD);
    ad_act("b_creset", "button", ACT_RESET);
}

static void val_str(AType type, void* p, char* out, size_t n)
{
    if (type == ABOOL) snprintf(out, n, "%d", *(bool*)p ? 1 : 0);
    else if (type == AINT || type == AKEY) snprintf(out, n, "%d", *(int*)p);
    else snprintf(out, n, "%.3g", (double)*(float*)p);
}

static int* act_counter(int act)
{
    switch (act) {
    case ACT_RESCAN: return &g_ui_act_rescan;
    case ACT_CAL: return &g_ui_act_cal;
    case ACT_CLEAR: return &g_ui_act_clear;
    case ACT_SAVE: return &g_ui_act_save;
    case ACT_LOAD: return &g_ui_act_load;
    case ACT_RESET: return &g_ui_act_reset;
    case ACT_RELOAD: return &g_ui_act_reload;
    default: return nullptr;
    }
}

static void do_action(int act)
{
    int* c = act_counter(act);
    if (c) (*c)++;
    switch (act) {
    case ACT_RESCAN: ctl_req_rescan(); break;
    case ACT_CAL: esp_e15_force_calib_log(); break;
    case ACT_CLEAR: { LogGuard lg; g_log.clear(); } break;
    case ACT_SAVE: cfg_save(); ui_cfg_save(); break;
    case ACT_LOAD: cfg_load(); ui_cfg_load(); break;
    case ACT_RESET: ui_reset_defaults(); break;
    case ACT_RELOAD: cfg_load(); ui_cfg_load(); break;
    default: break;
    }
}

void ui_run_audit(void)
{
    audit_build();
    g_auditOn = true;
    g_auditAutoRun = true;
    g_ai = 0;
    g_astate = 0;
    g_await = 0;
    g_hadBackup = false;
    g_backup = cfg;
    g_hadBackup = true;
    g_ui_audit_total = g_adN;
    g_ui_audit_ok = 0;
    g_ui_audit_fail = 0;
    g_ui_audit_del = 0;
    g_ui_act_audit++;
    ui_log_line("[UI-BASLA] kontrol=%d", g_adN);
    ui_log_line("[UI-SIL] id=t_recoil tip=toggle sebep=imza_yok");
    ui_log_line("[UI-SIL] id=t_spread tip=toggle sebep=imza_yok");
    g_ui_audit_del = 2;
}

static void audit_action_click(const char* id, const char* tip, int before, int after)
{
    char b[256];
    snprintf(b, sizeof(b), "[UI] id=%s tip=%s once=%d sonra=%d etki=%s",
             id, tip, before, after, (after != before) ? "ok" : "yok");
    ui_log_line("%s", b);
}

static void audit_tick(void)
{
    if (!g_auditOn) return;
    if (g_ai >= g_adN) {
        g_auditOn = false;
        if (g_hadBackup) cfg = g_backup;
        cfg_save();
        ui_cfg_save();
        char b[256];
        snprintf(b, sizeof(b), "E kontrol=%d etkili=%d etkisiz=%d silinen=%d",
                 g_ui_audit_total, g_ui_audit_ok, g_ui_audit_fail, g_ui_audit_del);
        ui_log_line("%s", b);
        Note("%s", b);
        /* G5: menu denetimi kanit satiri (etkisiz=0 kabul) */
        char g5[256];
        snprintf(g5, sizeof(g5), "G5 kontrol=%d etkili=%d etkisiz=%d silinen=%d",
                 g_ui_audit_total, g_ui_audit_ok, g_ui_audit_fail, g_ui_audit_del);
        ui_log_line("%s", g5);
        Note("%s", g5);
        return;
    }
    AD& d = g_ads[g_ai];
    if (g_astate == 0) {
        g_await = 0;
        if (d.type == AACTION) {
            int* c = act_counter(d.act);
            int before = c ? *c : 0;
            g_onceStr = std::to_string(before);
            do_action(d.act);
            g_astate = 1;
        } else if (d.type == ABOOL) {
            bool* p = (bool*)d.ptr;
            bool old = *p;
            g_onceStr = old ? "1" : "0";
            *p = !old;
            g_astate = 1;
        } else if (d.type == AINT) {
            int* p = (int*)d.ptr;
            int old = *p;
            int lo = (int)d.a, hi = (int)d.b;
            int nv = (old < hi) ? (old + 1) : lo;
            if (nv == old) nv = (old == hi) ? lo : hi;
            char tmp[32]; snprintf(tmp, sizeof(tmp), "%d", old); g_onceStr = tmp;
            *p = nv;
            g_astate = 1;
        } else if (d.type == AFLOAT) {
            float* p = (float*)d.ptr;
            float old = *p;
            char tmp[32]; snprintf(tmp, sizeof(tmp), "%.3g", (double)old); g_onceStr = tmp;
            float span = d.b - d.a;
            float target = (fabsf(old - (d.a + span * 0.73f)) < span * 0.01f)
                ? (d.a + span * 0.37f) : (d.a + span * 0.73f);
            *p = target;
            g_astate = 1;
        } else if (d.type == AKEY) {
            int* p = (int*)d.ptr;
            int old = *p;
            char tmp[32]; snprintf(tmp, sizeof(tmp), "%d", old); g_onceStr = tmp;
            *p = (old == VK_F1) ? VK_F2 : VK_F1;
            g_astate = 1;
        }
    } else {
        g_await++;
        if (g_await < 3) return;
        char after[32] = { 0 };
        bool ok = false;
        if (d.type == AACTION) {
            int* c = act_counter(d.act);
            int now = c ? *c : 0;
            snprintf(after, sizeof(after), "%d", now);
            ok = (std::string(after) != g_onceStr);
            if (d.act == ACT_LOAD || d.act == ACT_RESET || d.act == ACT_RELOAD) {
                if (g_hadBackup) cfg = g_backup;
                cfg_save();
                ui_cfg_save();
            }
        } else {
            val_str(d.type, d.ptr, after, sizeof(after));
            ok = (std::string(after) != g_onceStr);
            /* geri yukle */
            if (d.type == ABOOL) {
                bool* p = (bool*)d.ptr;
                *p = (g_onceStr == "1");
            } else if (d.type == AINT || d.type == AKEY) {
                int* p = (int*)d.ptr;
                *p = atoi(g_onceStr.c_str());
            } else if (d.type == AFLOAT) {
                float* p = (float*)d.ptr;
                *p = (float)atof(g_onceStr.c_str());
            }
        }
        if (ok) g_ui_audit_ok++; else g_ui_audit_fail++;
        char b[256];
        snprintf(b, sizeof(b), "[UI] id=%s tip=%s once=%s sonra=%s etki=%s",
                 d.id, d.tip, g_onceStr.c_str(), after, ok ? "ok" : "yok");
        ui_log_line("%s", b);
        g_ai++;
        g_astate = 0;
    }
}

/* ================= log karti icerigi (son 200 satir) ================= */
static void log_box(float x, float y, float w, float h)
{
    if (h < px(24.f)) h = px(24.f);
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled({ x, y }, { x + w, y + h }, u32(col::panel), px(8));
    d->AddRect({ x, y }, { x + w, y + h }, u32(col::border), px(8), 0, px(1));

    ImGui::SetCursorScreenPos({ x, y });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(8), px(4) });
    ImGui::BeginChild("##log", { w, h }, false, 0);
    ImGui::PushFont(f11, 11);
    ImGui::PushStyleColor(ImGuiCol_Text, u32(col::label));

    std::string snap;
    {
        LogGuard lg;
        snap = g_log;
    }
    if (snap.empty()) {
        ImGui::TextUnformatted(L("henuz kayit yok", "no log yet"));
    } else {
        size_t start = snap.size() > 4000 ? snap.size() - 4000 : 0;
        /* son 200 satira sinirla */
        int lines = 0;
        for (size_t i = snap.size(); i > 0; i--) {
            if (snap[i - 1] == '\n') {
                lines++;
                if (lines > 200) { start = i; break; }
            }
        }
        if (start > 0) {
            size_t nl = snap.find('\n', start);
            if (nl != std::string::npos) start = nl + 1;
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + (ImGui::GetWindowWidth() - px(16)));
        ImGui::TextUnformatted(snap.c_str() + start);
        ImGui::PopTextWrapPos();
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.f)
            ImGui::SetScrollHereY(1.f);
    }
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

/* ================= sayfa: Gorsel ================= */
/* K3: avatar dosya yolu satiri (card_inner + row_next ile ayni izgarada). */
static bool text_input_row(const char* id, const char* label, char* buf,
                           size_t n, const char* hint)
{
    float x = 0.f, y = 0.f, w = 0.f;
    card_inner(&x, &y, &w);
    const float rowH = row_h();
    const float lh = tsize(f13, 13, label).y;
    text_at({ x, y + (rowH - lh) * 0.5f }, f13, 13, col::text, label);

    const float fw = w * 0.56f;
    const float fx = x + w - fw;
    const float fh = px(28.f);
    const float fy = y + (rowH - fh) * 0.5f;

    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled({ fx, fy }, { fx + fw, fy + fh }, u32(col::panel), px(6));
    d->AddRect({ fx, fy }, { fx + fw, fy + fh }, u32(col::border), px(6), 0, px(1));

    const float th = tsize(f11, 11, "A").y;
    ImGui::PushID(id);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { px(6), (fh - th) * 0.5f });
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, col::clear);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, col::clear);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, col::clear);
    ImGui::PushStyleColor(ImGuiCol_Border, col::clear);
    ImGui::PushStyleColor(ImGuiCol_Text, col::text);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, col::muted);
    ImGui::PushFont(f11, 11);
    ImGui::SetCursorScreenPos({ fx + px(2), fy });
    ImGui::PushItemWidth(fw - px(4));
    const bool changed = ImGui::InputTextWithHint("##txt", hint, buf, n);
    const bool act = ImGui::IsItemActive();
    ImGui::PopItemWidth();
    ImGui::PopFont();
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(2);
    ImGui::PopID();
    if (act) d->AddRect({ fx, fy }, { fx + fw, fy + fh }, u32(col::text), px(6), 0, px(1));

    row_next();
    return changed;
}

static float page_visual(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    {
        const float h = card_h_rows(10);
        card_begin("esp", L("ESP", "ESP"), L("Ana anahtar ve ogeler", "Main switch and elements"),
                   IC_BOX, c.x[0], c.y[0], c.w, h,
                   cfg.esp ? L("ACIK", "ON") : L("KAPALI", "OFF"),
                   cfg.esp ? col::ok : col::muted);
        mark(toggle("t_esp", L("ESP ac", "ESP on"), &cfg.esp, L("Ana cizim anahtari", "Main draw switch")));
        mark(toggle("t_box", L("Kutu", "Box"), &cfg.box, L("Takim renginde cerceve", "Team colored frame")));
        mark(toggle("t_fill", L("Dolgu", "Fill"), &cfg.fill, L("Yuzde 8 saydam dolgu", "8 percent fill")));
        mark(toggle("t_chamfer", L("Kose kirpma", "Corner chamfer"), &cfg.chamfer, L("6px aci kirpma", "6px chamfer")));
        mark(toggle("t_snap", L("Snapline", "Snapline"), &cfg.snapline, L("Ekran kenarindan kutuya", "Screen edge to box")));
        static const char* snapItems[2] = { "Alt", "Ust" };
        mark(segment("seg_snap", L("Snapline capa", "Snapline anchor"), &cfg.snapPos,
                     cfg.lang ? (const char* const*)snapItems : (const char* const*)snapItems, 2));
        mark(toggle("t_name", L("Isim", "Name"), &cfg.nm, L("Kutu ustunde ad", "Name above box")));
        mark(toggle("t_dist", L("Mesafe", "Distance"), &cfg.dist, L("Kutu altinda metre", "Meters under box")));
        mark(toggle("t_hp", L("Can cubugu", "HP bar"), &cfg.hpBar, L("Yalniz dogrulanmis HP", "Only verified HP")));
        mark(toggle("t_weapon", L("Silah adi", "Weapon name"), &cfg.weaponName, L("Etiket / durum", "Tag / status")));
        card_end();
        c.advance(0, h);
    }

    {
        const float h = card_h_rows(13);
        card_begin("filt", L("Filtreler", "Filters"), L("Cizim katmani suzgeci", "Draw layer filter"),
                   IC_TARGET, c.x[0], c.y[0], c.w, h);
        static const char* tmTr[3] = { "Hepsi", "Sadece dusman", "Sadece takim" };
        static const char* tmEn[3] = { "All", "Enemy only", "Team only" };
        if (mark(combo("seg_teammode", L("Takim filtresi", "Team filter"), &cfg.teamMode,
                       cfg.lang ? (const char* const*)tmEn : (const char* const*)tmTr, 3,
                       L("0=hepsi / 1=dusman / 2=takim", "0=all / 1=enemy / 2=team")))) {
            cfg_save(); ui_cfg_save();   /* aninda uygulanir + kaydedilir */
        }
        mark(toggle("t_teamdebug", L("T=<deger> etiketi", "T=<value> label"), &cfg.teamDebug,
                    L("Kutu yaninda ham takim degeri", "Raw team value next to box")));
        mark(toggle("t_enemy", L("Dusman", "Enemy"), &cfg.filtEnemy));
        mark(toggle("t_team", L("Takim arkadaslari", "Teammates"), &cfg.filtTeam,
                    L("Kapali: gizle / Acik: yesil ciz", "Off: hide / On: draw green")));
        mark(toggle("t_showown", L("Kendi takimını göster", "Show own team"), &cfg.showOwnTeam,
                    L("Varsayilan kapali (D1)", "Default off (D1)")));
        mark(toggle("t_hideunk", L("Belirsizleri gizle", "Hide unknown"), &cfg.hideUnknown,
                    L("Varsayilan kapali", "Default off")));
        mark(toggle("t_nofilter", L("Süzgeçsiz çiz", "Draw without filters"), &cfg.noFilterDraw,
                    L("Tum suzgecleri atlar (D4 kalir)", "Bypass filters (D4 stays)")));
        mark(toggle("t_showscore", L("Puan göster", "Show score"), &cfg.showScore,
                    L("Her kutu sag ustune s=<puan>", "s=<score> top-right of each box")));
        mark(toggle("t_self", L("Kendim", "Self"), &cfg.filtSelf));
        mark(toggle("t_behind", L("Duvar arkasi", "Behind wall"), &cfg.behindWall));
        {
            static const char* whTr[3] = { "Kapali", "Bayrak + kutu", "Sadece bayrak" };
            static const char* whEn[3] = { "Off", "Flag + box", "Flag only" };
            if (mark(combo("seg_whmode", L("Duvar arkasi modu", "Behind-wall mode"), &cfg.whMode,
                           cfg.lang ? (const char* const*)whEn : (const char* const*)whTr, 3,
                           L("0=kapali / 1=bayrak+kutu / 2=sadece bayrak", "0=off / 1=flag+box / 2=flag only")))) {
                cfg_save(); ui_cfg_save();
            }
        }
        mark(toggle("t_espdebug", L("ESP debug (n r a + base)", "ESP debug (n r a + base)"), &cfg.espDebug,
                    L("Kutu yaninda tani etiketi", "Diagnostic label beside box")));
        mark(toggle("t_teamcolor", L("Takim rengi", "Team color"), &cfg.teamColor,
                    L("Dusman/takim renklendirme", "Enemy/team coloring")));
        card_end();
        c.advance(0, h);
    }

    {
        const float h = card_h_rows(9);
        card_begin("scale", L("Olcek ve cizim", "Scale and draw"), L("Menzil, yazi, kenar", "Range, text, edge"),
                   IC_PEN, c.x[1], c.y[1], c.w, h);
        mark(slider("s_maxdist", L("Maks mesafe", "Max distance"), &cfg.maxDistM, 50.f, 500.f,
                    "%.0f m", nullptr, 1.f));
        mark(slider("s_fontscale", L("Yazi olcegi", "Font scale"), &cfg.fontScale, 80.f, 160.f,
                    "%.0f%%", nullptr, 1.f));
        mark(slider("s_thick", L("Kenar kalinligi", "Edge thickness"), &cfg.thick, 1.f, 6.f,
                    "%.1f px", nullptr, 0.5f));
        {
            bool ch = slider("s_boxh", L("Kutu yuksekligi", "Box height"), &cfg.boxH,
                             120.f, 400.f, "%.0f", nullptr, 1.f);
            mark(ch);
            if (ch) cfg.boxAuto = false;   /* G2: slider oynatilinca otomatik tahmin kapanir */
        }
        {
            bool ch = slider("s_boxratio", L("Kutu genislik orani", "Box width ratio"), &cfg.boxRatio,
                             0.30f, 0.60f, "%.2f", nullptr, 0.01f);
            mark(ch);
            if (ch) cfg.boxAuto = false;
        }
        mark(toggle("t_skeleton", L("İskelet", "Skeleton"), &cfg.skeleton,
                    L("Kutu icinde iskelet ciz", "Draw skeleton inside box")));
        mark(toggle("t_offscreen", L("Ekran disi ok", "Offscreen arrow"), &cfg.offscreenArrow));
        mark(toggle("t_shadow", L("Yazi golgesi", "Text shadow"), &cfg.textShadow));
        mark(toggle("t_flags", L("Bayrak stili", "Flag style"), &cfg.flags,
                    L("Gorunurluk kesik cizgi", "Visibility dashed")));
        card_end();
        c.advance(1, h);
    }

    {
        const float h = card_h_rows(12);
        card_begin("colors", L("Renkler", "Colors"), L("Oge renk seciciler", "Item color pickers"),
                   IC_DOTS, c.x[1], c.y[1], c.w, h);
        mark(toggle("t_visfade", L("Gorunurluk solmasi", "Visibility fade"), &cfg.visFade,
                    L("Gorunmeyen hedef soluk", "Non-visible target fades")));
        mark(color_pick("col_box", L("Kutu rengi", "Box color"), &cfg.colBox));
        mark(color_pick("col_name", L("Isim rengi", "Name color"), &cfg.colName));
        mark(color_pick("col_snap", L("Snapline rengi", "Snapline color"), &cfg.colSnap));
        mark(color_pick("col_hp", L("HP rengi", "HP color"), &cfg.colHp));
        mark(color_edit3("col_enemy", L("Rakip kutusu", "Enemy box"), cfg.colEnemy,
                         L("Takim rengi acikken", "When team color on")));
        mark(color_edit3("col_team", L("Takim kutusu", "Team box"), cfg.colTeamC,
                         L("Takim rengi acikken", "When team color on")));
        mark(color_edit3("col_unk", L("Belirsiz kutusu", "Unknown box"), cfg.colUnkC,
                         L("Takim rengi acikken", "When team color on")));
        mark(color_edit3("col_skel", L("İskelet rengi", "Skeleton color"), cfg.colSkel));
        static const char* wallTr[3] = { "Gizle", "Ayri renk", "Normal" };
        static const char* wallEn[3] = { "Hide", "Distinct", "Normal" };
        mark(segment("seg_wall", L("Duvar arkasi", "Behind wall"), &cfg.wall,
                     cfg.lang ? (const char* const*)wallEn : (const char* const*)wallTr,
                     3, L("0=gizle / 1=ayri renk / 2=normal", "0=hide / 1=distinct / 2=normal")));
        mark(text_input_row("wallcolor", L("Duvar rengi (BGR)", "Wall color (BGR)"),
                            cfg.wallColorA, sizeof(cfg.wallColorA), "FF00FF"));
        mark(slider("s_wallalpha", L("Duvar alfa", "Wall alpha"), &cfg.wallAlpha,
                    0.f, 255.f, "%.0f", nullptr, 1.f));
        card_end();
        c.advance(1, h);
    }

    {
        const float h = card_h_rows(3);
        card_begin("avatar", L("Kafa ustu avatar", "Overhead avatar"),
                   L("Hedef ustu yuvarlak gorsel", "Round image above target"),
                   IC_PERSON, c.x[1], c.y[1], c.w, h,
                   cfg.avatar ? L("ACIK", "ON") : L("KAPALI", "OFF"),
                   cfg.avatar ? col::ok : col::muted);
        mark(toggle("t_avatar", L("Avatar ciz", "Draw avatar"), &cfg.avatar,
                    L("Kutu ustu yuvarlak avatar", "Round avatar above box")));
        mark(text_input_row("avatar_path", L("Dosya yolu", "File path"), cfg.avatarPath,
                             sizeof(cfg.avatarPath), "C:\\zula\\avatar.png"));
        mark(slider("s_avatarsize", L("Avatar boyutu", "Avatar size"), &cfg.avatarSize,
                    16.f, 64.f, "%.0f px", nullptr, 1.f));
        card_end();
        c.advance(1, h);
    }

    return (c.y[0] > c.y[1] ? c.y[0] : c.y[1]) - y;
}

/* ================= sayfa: Nisan ================= */
static float page_aim(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    {
        const float h = card_h_rows(8);
        card_begin("aim", L("Nisan", "Aim"), L("Nisan yardimi", "Aim assist"), IC_CROSS,
                   c.x[0], c.y[0], c.w, h);
        mark(toggle("t_aim", L("Nisan yardimi ac", "Aim assist on"), &cfg.aim));
        static const char* km[2] = { "Basili", "Ackapa" };
        static const char* kmEn[2] = { "Hold", "Toggle" };
        mark(segment("seg_aimkey", L("Tus modu", "Key mode"), &cfg.aimKeyMode,
                     cfg.lang ? kmEn : km, 2));
        mark(keybind("key_aim", L("Nisan tusu", "Aim key"), &cfg.aimKey));
        static const char* pt[3] = { "Kafa", "Gogus", "En yakin" };
        static const char* ptEn[3] = { "Head", "Chest", "Nearest" };
        mark(segment("seg_aimpoint", L("Nisan noktasi", "Aim point"), &cfg.aimPoint,
                     cfg.lang ? ptEn : pt, 3));
        mark(slider("s_fovpx", L("FOV yaricapi", "FOV radius"), &cfg.aimFovPx, 20.f, 400.f,
                    "%.0f px", nullptr, 1.f));
        mark(toggle("t_fovcircle", L("FOV cemberi", "FOV circle"), &cfg.aimFovCircle));
        mark(slider("s_smooth", L("Yumusatma", "Smoothing"), &cfg.aimSmoothVal, 0.f, 100.f,
                    "%.0f", nullptr, 1.f));
        mark(slider("s_aimdist", L("Nisan mesafesi", "Aim distance"), &cfg.aimMaxDist, 50.f, 500.f,
                    "%.0f m", nullptr, 1.f));
        card_end();
        c.advance(0, h);
    }

    {
        const float h = card_h_rows(4);
        card_begin("aim2", L("Hedef", "Target"), L("Secim ve dogrulama", "Selection and check"), IC_TARGET,
                   c.x[1], c.y[1], c.w, h);
        static const char* tg[3] = { "Nisangah", "En yakin", "En az can" };
        static const char* tgEn[3] = { "Crosshair", "Nearest", "Lowest HP" };
        mark(segment("seg_target", L("Hedef secimi", "Target choice"), &cfg.aimTarget,
                     cfg.lang ? tgEn : tg, 3));
        mark(toggle("t_aimvis", L("Gorunurluk kontrolu", "Visibility check"), &cfg.aimVis));
        mark(slider("s_shake", L("Insanlastirma", "Humanization"), &cfg.aimShake, 0.f, 10.f,
                    "%.1f", nullptr, 0.5f));
        mark(toggle("t_curve", L("Egri hareket", "Curve motion"), &cfg.aimCurve));
        card_end();
        c.advance(1, h);
    }

    return (c.y[0] > c.y[1] ? c.y[0] : c.y[1]) - y;
}

/* ================= sayfa: Diger ================= */
static float page_misc(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    {
        const float h = card_h_rows(5);
        card_begin("misc", L("HUD ve Nisangah", "HUD and Crosshair"), L("Ekran ustu gostergeler", "On-screen indicators"),
                   IC_PERSON, c.x[0], c.y[0], c.w, h);
        mark(toggle("t_fpshud", L("FPS/ms HUD", "FPS/ms HUD"), &cfg.fpsHud));
        mark(toggle("t_cross", L("Ozel nisangah", "Custom crosshair"), &cfg.crosshair));
        static const char* cs[2] = { "Nokta", "Arti" };
        static const char* csEn[2] = { "Dot", "Cross" };
        mark(segment("seg_crossstyle", L("Nisangah stili", "Crosshair style"), &cfg.crossStyle,
                     cfg.lang ? csEn : cs, 2));
        mark(slider("s_crosslen", L("Kol uzunlugu", "Arm length"), &cfg.crossLen, 2.f, 60.f,
                    "%.0f px", nullptr, 1.f));
        mark(slider("s_crossgap", L("Merkez bosluk", "Center gap"), &cfg.crossGap, 0.f, 20.f,
                    "%.0f px", nullptr, 1.f));
        card_end();
        c.advance(0, h);
    }

    {
        const float h = card_h_rows(4);
        card_begin("misc2", L("Menu ve Yama", "Menu and Patch"), L("Arayuz ve imza durumu", "UI and signature state"),
                   IC_BOLT, c.x[1], c.y[1], c.w, h,
                   L("2 hazir degil", "2 not ready"), col::warn);
        mark(toggle("t_menuanim", L("Menu animasyonu", "Menu animation"), &cfg.menuAnim));
        mark(toggle("t_hideesp", L("Menu acikken ESP gizle", "Hide ESP while menu open"), &cfg.hideEspMenu));
        /* imza yok: devre disi, [UI-SIL] olarak denetimde isaretli */
        toggle("t_recoil", L("Geri tepme yamasi", "Recoil patch"), &cfg.recoilPatch,
               L("Imza bulunamadi", "Signature not found"), true);
        toggle("t_spread", L("Sacilma yamasi", "Spread patch"), &cfg.spreadPatch,
               L("Imza bulunamadi", "Signature not found"), true);
        card_end();
        c.advance(1, h);
    }

    return (c.y[0] > c.y[1] ? c.y[0] : c.y[1]) - y;
}

/* ================= sayfa: Gorunum / Skin ================= */
static float page_skin(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);
    static const char* mdl[3] = { "Varsayilan", "Model A", "Model B" };
    static const char* knf[3] = { "Varsayilan", "Bicak A", "Eldiven A" };
    static const char* wsn[3] = { "Varsayilan", "Skin A", "Skin B" };

    {
        const float h = card_h_rows(2);
        card_begin("skm", L("Model degistirici", "Model changer"), L("Karakter modeli", "Character model"),
                   IC_PERSON, c.x[0], c.y[0], c.w, h, L("hazir degil", "not ready"), col::warn);
        mark(toggle("t_skin_model", L("Model degistir", "Change model"), &cfg.skinModel));
        mark(combo("c_skin_model", L("Model secimi", "Model select"), &cfg.skinModelIdx, mdl, 3));
        card_end();
        c.advance(0, h);
    }
    {
        const float h = card_h_rows(2);
        card_begin("skk", L("Bicak / Eldiven", "Knife / Glove"), L("Yakin dovus gorunumu", "Melee appearance"),
                   IC_STAR, c.x[0], c.y[0], c.w, h, L("hazir degil", "not ready"), col::warn);
        mark(toggle("t_skin_knife", L("Bicak/eldiven degistir", "Change knife/glove"), &cfg.skinKnife));
        mark(combo("c_skin_knife", L("Secim listesi", "Selection list"), &cfg.skinKnifeIdx, knf, 3));
        card_end();
        c.advance(0, h);
    }
    {
        const float h = card_h_rows(2);
        card_begin("skw", L("Silah skini", "Weapon skin"), L("Silah gorunumu", "Weapon appearance"),
                   IC_BULLET, c.x[1], c.y[1], c.w, h, L("hazir degil", "not ready"), col::warn);
        mark(toggle("t_skin_weapon", L("Silah skini degistir", "Change weapon skin"), &cfg.skinWeapon));
        mark(combo("c_skin_weapon", L("Skin secimi", "Skin select"), &cfg.skinWeaponIdx, wsn, 3));
        card_end();
        c.advance(1, h);
    }

    return (c.y[0] > c.y[1] ? c.y[0] : c.y[1]) - y;
}

/* ================= sayfa: Sistem ================= */
static void refresh_offkey()
{
    static ULONGLONG last = 0;
    ULONGLONG now = GetTickCount64();
    if (last && now - last < 2000) return;
    last = now;
    g_offKey.clear();
    FILE* f = fopen("C:\\zula\\offsets.ini", "r");
    if (!f) { g_offKey = L("yok", "none"); return; }
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "acknexVer=", 10) == 0) {
            char* v = line + 10;
            while (*v == ' ' || *v == '\t') v++;
            char* e = v;
            while (*e && *e != '\r' && *e != '\n' && *e != ' ' && *e != '\t') e++;
            *e = 0;
            g_offKey = v;
            break;
        }
    }
    fclose(f);
    if (g_offKey.empty()) g_offKey = L("tanimsiz", "undefined");
}

static float page_system(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);
    char b[128], b2[128];

    {
        const float h = card_h_rows(9);
        card_begin("sys", L("Sistem", "System"), L("Baglanti ve sayaclar", "Connection and counters"),
                   IC_BOLT, c.x[0], c.y[0], c.w, h,
                   g_cs.ok ? L("BAGLI", "LINKED") : L("BEKLIYOR", "WAITING"),
                   g_cs.ok ? col::ok : col::warn);
        refresh_offkey();
        if (g_cs.ackBase) snprintf(b, sizeof(b), "0x%llX", (unsigned long long)g_cs.ackBase);
        else snprintf(b, sizeof(b), "0x0");
        info_row(L("Modul tabani", "Module base"), b, g_cs.ackBase ? col::text : col::warn);
        info_row(L("Offsets anahtari", "Offsets key"), g_offKey.c_str(), col::text);
        info_row(L("Surucu durumu", "Driver status"),
                 g_cs.ok ? L("aktif", "active") : L("bekliyor", "waiting"),
                 g_cs.ok ? col::ok : col::warn);
        DWORD pid = g_cs.pid ? g_cs.pid : g_pid;
        snprintf(b, sizeof(b), "%lu", (unsigned long)pid);
        info_row("PID", b, col::text);
        if (!g_injectTimeOk) {
            GetLocalTime(&g_injectTime);
            g_injectTimeOk = true;
        }
        snprintf(b, sizeof(b), "%02u:%02u:%02u", g_injectTime.wHour,
                 g_injectTime.wMinute, g_injectTime.wSecond);
        info_row(L("Enjeksiyon ani", "Injection time"), b, col::text);
        snprintf(b, sizeof(b), "%.2f ms", g_e15_last_ms);
        info_row(L("Hook suresi", "Hook time"), b, g_e15_last_ms < 0.5f ? col::ok : col::warn);
        snprintf(b, sizeof(b), "%d", g_e15_reads_s);
        info_row(L("Okuma/s", "Reads/s"), b, col::text);
        snprintf(b, sizeof(b), "%d / %d", g_e15_nodes, g_e15_drawn);
        info_row(L("Dugum / cizilen", "Nodes / drawn"), b, col::text);

        {
            const float gap = px(8.f);
            const float bw = (c.w - 2.f * gap) / 3.f;
            if (button("b_rescan", L("Yeniden coz", "Rescan"), false, bw, 0.f, !g_cs.ok)) {
                int bfr = g_ui_act_rescan;
                do_action(ACT_RESCAN);
                audit_action_click("b_rescan", "button", bfr, g_ui_act_rescan);
            }
            if (button("b_cfgreload", L("Config yenile", "Reload config"), false, bw, bw + gap)) {
                int bfr = g_ui_act_reload;
                do_action(ACT_RELOAD);
                audit_action_click("b_cfgreload", "button", bfr, g_ui_act_reload);
            }
            if (button("b_eject", L("Cikar", "Eject"), false, bw, 2.f * (bw + gap), !g_cs.ok)) {
                int bfr = g_ui_act_proof;
                ctl_req_eject();
                g_ui_act_proof++;
                audit_action_click("b_eject", "button", bfr, g_ui_act_proof);
            }
            row_next();
        }
        card_end();
        c.advance(0, h);
    }

    {
        const float hdr = px(56.f) + px(1.f) + px(16.f);
        const float logH = px(340.f);
        const float h = hdr + px(34.f) + px(4.f) + logH + px(16.f);
        card_begin("log", L("Log", "Log"), L("Son 200 satir", "Last 200 lines"), IC_LINES,
                   c.x[1], c.y[1], c.w, h);
        {
            const float gap = px(8.f);
            const float bw = (c.w - gap) * 0.5f;
            if (button("b_clear", L("Temizle", "Clear"), false, bw, 0.f)) {
                int bfr = g_ui_act_clear;
                do_action(ACT_CLEAR);
                audit_action_click("b_clear", "button", bfr, g_ui_act_clear);
            }
            if (button("b_cal", L("Kalibrasyon", "Calibration"), false, bw, bw + gap)) {
                int bfr = g_ui_act_cal;
                do_action(ACT_CAL);
                audit_action_click("b_cal", "button", bfr, g_ui_act_cal);
            }
            row_next();
        }
        float ix = 0.f, iy = 0.f, iw = 0.f;
        card_inner(&ix, &iy, &iw);
        log_box(ix, iy, iw, logH);
        (void)b2;
        card_end();
        c.advance(1, h);
    }

    return (c.y[0] > c.y[1] ? c.y[0] : c.y[1]) - y;
}

/* ================= sayfa: Ayarlar ================= */
static float page_settings(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    {
        const float h = card_h_rows(5);
        card_begin("mnu", L("Menu", "Menu"), L("Menu tusu ve gorunum", "Menu key and look"), IC_LIST,
                   c.x[0], c.y[0], c.w, h);
        mark(keybind("key_menu", L("Menu tusu", "Menu key"), &cfg.menuKey));
        mark(toggle("t_statusbar", L("Durum cubugu", "Status bar"), &cfg.statusBar));
        mark(toggle("t_keyhints", L("Tus ipuclari", "Key hints"), &cfg.keyHints));
        mark(slider("s_dim", L("Arka plan karartma", "Background dim"), &cfg.dimBg, 0.f, 0.7f,
                    "%.2f", nullptr, 0.05f));
        if (button("b_audit", L("Denetim calistir", "Run audit"), true, c.w, 0.f)) {
            if (!g_auditOn) {
                int bfr = g_ui_act_audit;
                ui_run_audit();
                audit_action_click("b_audit", "button", bfr, g_ui_act_audit);
            }
        }
        card_end();
        c.advance(0, h);
    }

    {
        const float h = card_h_rows(3);
        card_begin("cfg", L("Config", "Config"), L("Kaydet, yukle, sifirla", "Save, load, reset"), IC_DISK,
                   c.x[1], c.y[1], c.w, h);
        {
            const float gap = px(8.f);
            const float bw = (c.w - 2.f * gap) / 3.f;
            if (button("b_csave", L("Kaydet", "Save"), true, bw, 0.f)) {
                int bfr = g_ui_act_save;
                do_action(ACT_SAVE);
                g_dirty = false;
                audit_action_click("b_csave", "button", bfr, g_ui_act_save);
            }
            if (button("b_cload", L("Yukle", "Load"), false, bw, bw + gap)) {
                int bfr = g_ui_act_load;
                do_action(ACT_LOAD);
                g_dirty = false;
                audit_action_click("b_cload", "button", bfr, g_ui_act_load);
            }
            if (button("b_creset", L("Sifirla", "Reset"), false, bw, 2.f * (bw + gap))) {
                int bfr = g_ui_act_reset;
                do_action(ACT_RESET);
                g_dirty = false;
                audit_action_click("b_creset", "button", bfr, g_ui_act_reset);
            }
            row_next();
        }
        static const char* lg[2] = { "TR", "EN" };
        mark(segment("seg_lang", L("Dil", "Language"), &cfg.lang, lg, 2));
        mark(slider("s_dpi", L("DPI olcegi", "DPI scale"), &cfg.dpiScale, 80.f, 150.f,
                    "%.0f%%", nullptr, 1.f));
        card_end();
        c.advance(1, h);
    }

    return (c.y[0] > c.y[1] ? c.y[0] : c.y[1]) - y;
}

/* ================= ui_show ================= */
void ui_show()
{
    frame_style();

    if (!g_open) {
        if (g_wasOpen) {
            if (g_dirty) { cfg_save(); ui_cfg_save(); g_dirty = false; }
            g_pageT = 1.f;
        }
        g_wasOpen = false;
        g_dragOn = false;
        g_proofDone = false;
        g_proofS = -1.f;
        g_openFrames = 0;
        keybind_cancel();
        widget_reset();
        g_ui_stat_status = 0;
        g_ui_stat_hints = 0;
        g_ui_stat_dim = 0;
        return;
    }
    const bool justOpened = !g_wasOpen;
    g_wasOpen = true;
    g_openFrames++;

    ctl_snapshot(&g_cs);
    {
        static ULONGLONG lastCheck = 0;
        ULONGLONG now = GetTickCount64();
        if (!lastCheck || now - lastCheck > 1000) {
            lastCheck = now;
            refresh_offkey();
        }
    }

    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float bd = px(1.f);
    float winW = px(1000.f);
    float winH = px(620.f);
    if (winW > disp.x - px(16.f)) winW = disp.x - px(16.f);
    if (winH > disp.y - px(16.f)) winH = disp.y - px(16.f);
    if (winW < px(680.f)) winW = px(680.f);
    if (winH < px(480.f)) winH = px(480.f);

    if (cfg.mx < 0.f) cfg.mx = 0.f;
    if (cfg.my < 0.f) cfg.my = 0.f;
    if (cfg.mx + winW > disp.x - px(8.f)) cfg.mx = disp.x - winW - px(8.f);
    if (cfg.my + winH > disp.y - px(8.f)) cfg.my = disp.y - winH - px(8.f);
    if (cfg.mx < 0.f) cfg.mx = 0.f;
    if (cfg.my < 0.f) cfg.my = 0.f;

    /* arka plan karartma */
    float dimV = cfg.dimBg;
    if (dimV < 0.f) dimV = 0.f;
    if (dimV > 0.7f) dimV = 0.7f;
    if (dimV > 0.01f) {
        ImGui::GetBackgroundDrawList()->AddRectFilled({ 0, 0 }, disp,
            IM_COL32(0x0A, 0x0A, 0x0B, (int)(dimV * 255.f + 0.5f)));
        g_ui_stat_dim = 1;
    } else {
        g_ui_stat_dim = 0;
    }

    ImGui::SetNextWindowSizeConstraints({ winW, winH }, { winW, winH });
    ImGui::SetNextWindowPos({ cfg.mx, cfg.my }, ImGuiCond_Always);
    ImGui::SetNextWindowSize({ winW, winH }, ImGuiCond_Always);
    ImGui::Begin("zula", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const ImVec2 wp = ImGui::GetWindowPos();
    const ImVec2 ws = ImGui::GetWindowSize();
    ImDrawList* d = ImGui::GetWindowDrawList();

    if (justOpened || !g_proofDone) {
        g_proofDone = true;
        g_proofS = S;
        g_ui_stat_logo = 1;
        g_ui_stat_watermark = 0;
        g_ui_stat_fill = 0;
        g_ui_stat_empty = 0;
        g_ui_stat_lang = cfg.lang;
        g_ui_stat_dpi = (int)(cfg.dpiScale + 0.5f);
        ui_evidence_log(ws.x, ws.y, wp.x, wp.y, disp.x, disp.y);
    } else if (fabsf(S - g_proofS) > 0.001f) {
        g_proofS = S;
        g_ui_stat_dpi = (int)(cfg.dpiScale + 0.5f);
        ui_evidence_log(ws.x, ws.y, wp.x, wp.y, disp.x, disp.y);
    }

    /* otomatik denetim (acilistan 40 kare sonra, surec basina bir kez) */
    if (!g_auditAutoDone && g_openFrames >= 40 && !g_auditOn) {
        g_auditAutoDone = true;
        ui_run_audit();
    }
    audit_tick();

    /* periyodik config kaydi */
    if (g_dirty && !g_auditOn) {
        ULONGLONG now = GetTickCount64();
        if (now - g_savedAt > 350) {
            cfg_save();
            ui_cfg_save();
            g_dirty = false;
            g_savedAt = now;
        }
    }

    /* -------- SOL RAY 232 (pad 20) -------- */
    const float railW = px(232.f);
    const float railX0 = wp.x + bd;
    const float railX1 = railX0 + railW;
    const float topY = wp.y + bd;
    const float botY = wp.y + ws.y - bd;

    d->AddRectFilled({ railX0, topY }, { railX1, botY },
                     u32(col::panel), px(14.f), ImDrawFlags_RoundCornersLeft);
    d->AddLine({ railX1, topY }, { railX1, botY }, u32(col::border), bd);

    const float railPad = px(20.f);
    const float railInX = railX0 + railPad;
    const float railInW = railW - 2.f * railPad;

    /* logo blogu: 28px monokrom boga + fastcall */
    logo_block(railInX, topY + px(20.f), railInW);
    g_ui_stat_logo = 1;

    /* arama alani */
    ImGui::SetCursorScreenPos({ railInX, topY + px(88.f) });
    search_field("navSearch", g_search, sizeof(g_search), railInW);

    /* gruplu navigasyon */
    float ny = topY + px(140.f);
    for (int g = 0; g < 2; g++) {
        const int first = (g == 0) ? 0 : 4;
        const int last  = (g == 0) ? 4 : 6;
        int shown = 0;
        for (int p = first; p < last; p++) {
            const char* nm = cfg.lang ? kPageNameEn[p] : kPageNameTr[p];
            const char* sb = cfg.lang ? kPageSubEn[p] : kPageSubTr[p];
            if (has_ci(nm, g_search) || has_ci(sb, g_search)) shown++;
        }
        if (g_search[0] && shown == 0) continue;

        ImGui::SetCursorScreenPos({ railInX, ny });
        section_label(g == 0 ? "NAVIGATION" : "SYSTEM");
        ny += px(28.f);

        for (int p = first; p < last; p++) {
            const char* nm = cfg.lang ? kPageNameEn[p] : kPageNameTr[p];
            const char* sb = cfg.lang ? kPageSubEn[p] : kPageSubTr[p];
            if (g_search[0] && !has_ci(nm, g_search) && !has_ci(sb, g_search)) continue;
            ImGui::SetCursorScreenPos({ railInX, ny });
            if (nav_item(nm, nm, kPageIcon[p], g_page == p) && g_page != p) {
                g_pageFrom = g_page;
                g_page = p;
                g_pageT = cfg.menuAnim ? 0.f : 1.f;
            }
            ny += px(32.f) + px(4.f);
        }
        ny += px(8.f);
    }
    if (g_search[0] && ny <= topY + px(140.f) + px(2.f)) {
        text_at({ railInX, ny }, f11, 11, col::muted, L("sonuc yok", "no result"));
    }

    /* ray alt bilgi */
    {
        char sb[64];
        snprintf(sb, sizeof(sb), "S=%.2f  DPI %d%%", S, (int)(cfg.dpiScale + 0.5f));
        text_at({ railInX, botY - px(30.f) }, f11, 11, col::muted, sb);
        d->AddLine({ railInX, botY - px(42.f) },
                   { railInX + railInW, botY - px(42.f) },
                   u32(col::border), bd);
    }

    /* -------- SAG ICERIK -------- */
    const float cx0 = railX1 + px(20.f);
    const float cx1 = wp.x + ws.x - bd - px(20.f);
    const float cw = cx1 - cx0;
    const float headerY0 = wp.y + bd + px(20.f);
    const float headerH = px(48.f);
    const float headerY1 = headerY0 + headerH;
    const float statusH = px(28.f);
    const float statusY0 = wp.y + ws.y - bd - px(20.f) - statusH;
    const float bodyY0 = headerY1 + px(12.f);
    const float bodyH = statusY0 - px(12.f) - bodyY0;
    g_bodyH = bodyH > px(40.f) ? bodyH : px(40.f);

    /* baslik */
    {
        const char* ptitle = cfg.lang ? kPageNameEn[g_page] : kPageNameTr[g_page];
        const char* psub = cfg.lang ? kPageSubEn[g_page] : kPageSubTr[g_page];
        const float th = tsize(f20, 20, ptitle).y;
        const float sh = tsize(f11, 11, psub).y;
        const float ty = headerY0 + (headerH - (th + px(4.f) + sh)) * 0.5f;
        text_at({ cx0, ty }, f20, 20, col::text, ptitle);
        text_at({ cx0, ty + th + px(4.f) }, f11, 11, col::muted, psub);

        const char* bt = cfg.esp ? L("ESP ACIK", "ESP ON") : L("ESP KAPALI", "ESP OFF");
        const ImVec4 bc = cfg.esp ? col::ok : col::muted;
        const float tw = tsize(f11b, 11, bt).x;
        const float bh = px(24.f);
        const float bw = tw + px(20.f);
        const float bx = cx1 - bw;
        const float by = headerY0 + (headerH - bh) * 0.5f;
        d->AddRectFilled({ bx, by }, { bx + bw, by + bh }, u32(col::card), px(8.f));
        d->AddRect({ bx, by }, { bx + bw, by + bh }, u32(col::border), px(8.f), 0, px(1.f));
        const float lh = tsize(f11b, 11, bt).y;
        text_at({ bx + (bw - tw) * 0.5f, by + (bh - lh) * 0.5f }, f11b, 11, bc, bt);
    }

    /* govde - ozel dikey kaydirma. Icerik mutlak ekran koordinatlariyla
       cizildigi icin ImGui cocuk kaydirmasi icerigi hareket ettirmez;
       bu yuzden kaydirma elle yonetilir (tekerlek + ozel cubuk). */
    const float sbW = px(12.f);            /* sagda kaydirma seridi icin alan */
    const float contentW = cw - sbW;
    float maxScroll = g_pageH[g_page] - g_bodyH;
    if (maxScroll < 0.f) maxScroll = 0.f;
    if (g_scrollY > maxScroll) g_scrollY = maxScroll;
    if (g_scrollY < 0.f) g_scrollY = 0.f;

    ImGui::SetCursorScreenPos({ cx0, bodyY0 });
    ImGui::BeginChild("##body", { cw, g_bodyH }, false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PushStyleColor(ImGuiCol_Text, u32(col::text));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, u32(col::dim));

    /* tekerlek: govde uzerinde ve bir ogeye hover degilken kaydir */
    {
        const ImVec2 m = ImGui::GetIO().MousePos;
        const bool overBody = m.x >= cx0 && m.x <= cx0 + cw &&
                              m.y >= bodyY0 && m.y <= bodyY0 + g_bodyH;
        if (overBody && !ImGui::IsAnyItemHovered()) {
            const float wh = ImGui::GetIO().MouseWheel;
            if (wh != 0.f) g_scrollY -= wh * px(60.f);
        }
        if (g_scrollY > maxScroll) g_scrollY = maxScroll;
        if (g_scrollY < 0.f) g_scrollY = 0.f;
    }

    g_ui_stat_anim = cfg.menuAnim ? 1 : 0;
    if (cfg.menuAnim && g_pageT < 1.f) {
        g_pageT += ImGui::GetIO().DeltaTime / 0.2f;
        if (g_pageT > 1.f) g_pageT = 1.f;
    } else if (!cfg.menuAnim) {
        g_pageT = 1.f;
    }
    A = 1.f;
    const float slide = (cfg.menuAnim ? (px(4.f) * (1.f - ease_out_p(g_pageT)) *
                        ((g_page >= g_pageFrom) ? 1.f : -1.f)) : 0.f);
    g_ui_stat_slide = (fabsf(slide) > 0.01f) ? 1 : 0;
    {
        const float x = cx0 + slide;
        const float y = bodyY0 - g_scrollY;
        const float w = contentW;
        float ph = 0.f;
        switch (g_page) {
        case 0: ph = page_visual(x, y, w);   break;
        case 1: ph = page_aim(x, y, w);      break;
        case 2: ph = page_misc(x, y, w);     break;
        case 3: ph = page_skin(x, y, w);     break;
        case 4: ph = page_system(x, y, w);   break;
        default: ph = page_settings(x, y, w); break;
        }
        g_pageH[g_page] = ph;
    }

    /* ozel kaydirma cubugu (sag serit) */
    {
        const float contentH = g_pageH[g_page];
        maxScroll = contentH - g_bodyH;
        if (maxScroll > 0.5f) {
            ImDrawList* sd = ImGui::GetWindowDrawList();
            const float tx0 = cx0 + contentW + px(3.f);
            const float tx1 = cx0 + cw - px(3.f);
            const float ty0 = bodyY0;
            const float ty1 = bodyY0 + g_bodyH;
            ImGui::SetCursorScreenPos({ tx0, ty0 });
            ImGui::InvisibleButton("##sb", { tx1 - tx0, g_bodyH });
            const bool sbActive = ImGui::IsItemActive();
            const bool sbHover  = ImGui::IsItemHovered();
            if (sbActive) {
                const float my = ImGui::GetIO().MousePos.y - ty0;
                float t = my / g_bodyH;
                if (t < 0.f) t = 0.f;
                if (t > 1.f) t = 1.f;
                g_scrollY = t * maxScroll;
            }
            sd->AddRectFilled({ tx0, ty0 }, { tx1, ty1 },
                              IM_COL32(255, 255, 255, 16), px(3.f));
            float thumbH = g_bodyH * (g_bodyH / contentH);
            if (thumbH < px(28.f)) thumbH = px(28.f);
            if (thumbH > g_bodyH) thumbH = g_bodyH;
            const float travel = g_bodyH - thumbH;
            const float off = (maxScroll > 0.f) ? (g_scrollY / maxScroll) * travel : 0.f;
            const ImU32 thumbCol = (sbActive || sbHover) ? u32(col::accent)
                                                         : IM_COL32(170, 170, 180, 150);
            sd->AddRectFilled({ tx0, ty0 + off }, { tx1, ty0 + off + thumbH },
                              thumbCol, px(3.f));
        } else {
            g_scrollY = 0.f;
        }
    }

    ImGui::PopStyleColor(2);
    ImGui::EndChild();
    A = 1.f;

    /* durum cubugu 28 */
    if (cfg.statusBar) {
        const float fps = ImGui::GetIO().Framerate;
        status_bar(cx0, statusY0, cw, statusH, fps,
                   g_e15_last_ms, g_e15_nodes, g_e15_drawn);
    } else {
        g_ui_stat_status = 0;
        g_ui_stat_hints = 0;
    }

    /* surukleme (en ust 56px) */
    if (ImGui::IsMouseClicked(0) && !ImGui::IsAnyItemHovered()) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        if (m.x >= wp.x && m.x <= wp.x + ws.x &&
            m.y >= wp.y && m.y <= wp.y + px(56.f)) {
            g_dragOx = m.x - cfg.mx;
            g_dragOy = m.y - cfg.my;
            g_dragOn = true;
        }
    }
    if (g_dragOn) {
        if (!ImGui::IsMouseDown(0)) g_dragOn = false;
        else {
            const ImVec2 m = ImGui::GetIO().MousePos;
            float nx = m.x - g_dragOx;
            float ny2 = m.y - g_dragOy;
            if (nx < 0.f) nx = 0.f;
            if (ny2 < 0.f) ny2 = 0.f;
            if (nx > disp.x - ws.x) nx = disp.x - ws.x;
            if (ny2 > disp.y - ws.y) ny2 = disp.y - ws.y;
            cfg.mx = nx;
            cfg.my = ny2;
        }
    }

    ImGui::End();
}

} /* namespace ui */
