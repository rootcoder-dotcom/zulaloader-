#include "ui_widgets.h"
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <cmath>
#include <string>

/* ============ ZULA UI - 4 sayfa ============
   Pencere 1000x620 (radius 14, pad 20), sol ray 232.
   Tum olculer px()/S ile olceklenir; palet sabit (ui_theme.cpp).
   Sayfalar: Gorsel / Aimbot / Oyuncu / Sistem (her kontrol calisir). */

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

static const int kPageCount = 4;

static const char* const kPageNameTr[4] = {
    "Gorsel", "Aimbot", "Oyuncu", "Sistem"
};
static const char* const kPageNameEn[4] = {
    "Visual", "Aimbot", "Player", "System"
};
static const char* const kPageSubTr[4] = {
    "ESP ve cizim ayarlari",
    "Nisan yardimi ve hedef secimi",
    "Mermi, hiz ve can cubugu",
    "Durum ve log"
};
static const char* const kPageSubEn[4] = {
    "ESP and drawing settings",
    "Aim assist and target selection",
    "Ammo, speed and HP bar",
    "Status and log"
};
static const Icon kPageIcon[4] = {
    IC_BOX, IC_CROSS, IC_PERSON, IC_GEAR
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

/* ================= eylemlar (Save/Load/Reset/Clear butonlari) ================= */
enum AAct { ACT_RESCAN = 0, ACT_CAL, ACT_CLEAR, ACT_SAVE, ACT_LOAD,
            ACT_RESET, ACT_RELOAD, ACT_NONE };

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

static float page_visual(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    {
        const float h = card_h_rows(5);
        card_begin("esp", L("ESP", "ESP"), L("Ana anahtar ve ogeler", "Main switch and elements"),
                   IC_BOX, c.x[0], c.y[0], c.w, h,
                   cfg.esp ? L("ACIK", "ON") : L("KAPALI", "OFF"),
                   cfg.esp ? col::ok : col::muted);
        mark(toggle("t_esp", L("ESP ac", "ESP on"), &cfg.esp, L("Ana cizim anahtari", "Main draw switch")));
        mark(toggle("t_box", L("Kutu", "Box"), &cfg.box, L("bbox 8 kose cerceve", "bbox 8-corner frame")));
        mark(toggle("t_name", L("Isim", "Name"), &cfg.nm, L("Kutu ustunde ad", "Name above box")));
        mark(toggle("t_dist", L("Mesafe", "Distance"), &cfg.dist, L("Kutu altinda metre", "Meters under box")));
        {
            static const char* tmTr[3] = { "Herkes", "Sadece dusman", "Sadece kendi takim" };
            static const char* tmEn[3] = { "Everyone", "Enemies only", "Own team only" };
            if (mark(combo("seg_teammode", L("Takim", "Team"), &cfg.teamMode,
                           cfg.lang ? (const char* const*)tmEn : (const char* const*)tmTr, 3,
                           L("0=herkes / 1=dusman / 2=takim", "0=all / 1=enemies / 2=team")))) {
                cfg_save(); ui_cfg_save();   /* aninda uygulanir + kaydedilir */
            }
        }
        card_end();
        c.advance(0, h);
    }

    {
        const float h = card_h_rows(3);
        card_begin("draw", L("Cizim", "Draw"), L("Kalinlik ve renk", "Thickness and color"),
                   IC_PEN, c.x[1], c.y[1], c.w, h);
        mark(slider("s_thick", L("Kalinlik", "Thickness"), &cfg.thick, 1.f, 3.f,
                    "%.0f px", L("1..3 px, uzakta incelir", "1..3 px, thins with distance"), 1.f));
        mark(color_edit3("col_enemy", L("Rakip", "Enemy"), cfg.colEnemy,
                         L("Rakip kutusu rengi", "Enemy box color")));
        mark(color_edit3("col_team", L("Takim", "Team"), cfg.colTeamC,
                         L("Takim kutusu rengi", "Team box color")));
        card_end();
        c.advance(1, h);
    }

    return (c.y[0] > c.y[1] ? c.y[0] : c.y[1]) - y;
}

/* ================= sayfa: Aimbot ================= */
static float page_aim(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    {
        const float h = card_h_rows(6);
        card_begin("aim", L("Aimbot", "Aimbot"), L("Nisan yardimi", "Aim assist"), IC_CROSS,
                   c.x[0], c.y[0], c.w, h,
                   cfg.aim ? L("ACIK", "ON") : L("KAPALI", "OFF"),
                   cfg.aim ? col::ok : col::muted);
        mark(toggle("t_aim", L("Aimbot", "Aimbot"), &cfg.aim,
                    L("Tus basiliyken nisan alir", "Aims while key held")));
        mark(slider("s_fov", L("FOV", "FOV"), &cfg.fov, 1.f, 30.f,
                    "%.0f", L("Nisan alani (x15 px)", "Aim area (x15 px)"), 1.f));
        {
            /* Smooth: int 1..10 (1 = kapali -> aninda otur) */
            float sf = (float)cfg.aimSmoothVal;
            if (slider("s_smooth", L("Smooth", "Smooth"), &sf, 1.f, 10.f,
                       "%.0f", L("1=kapat, buyuk = daha yavas", "1=off, higher = slower"), 1.f)) {
                int v = (int)(sf + 0.5f);
                if (v < 1) v = 1;
                if (v > 10) v = 10;
                cfg.aimSmoothVal = v;
                mark(true);
            }
        }
        {
            static const char* pt[2] = { "Kafa", "Govde" };
            static const char* ptEn[2] = { "Head", "Body" };
            mark(segment("seg_aimpart", L("Hedef", "Target"), &cfg.aimPart,
                         cfg.lang ? ptEn : pt, 2));
        }
        {
            static const char* akTr[3] = { "Sag tik", "Sol alt", "Shift" };
            static const char* akEn[3] = { "Right MB", "Left Alt", "Shift" };
            static const int kKeys[3] = { 2, 0xA4, 0x10 };  /* VK_RBUTTON / VK_LMENU / VK_SHIFT */
            int ki = 0;
            for (int i = 0; i < 3; i++) if (cfg.aimKey == kKeys[i]) ki = i;
            if (mark(segment("seg_aimkey", L("Tus", "Key"), &ki,
                             cfg.lang ? akEn : akTr, 3))) {
                cfg.aimKey = kKeys[ki];
            }
        }
        mark(toggle("t_fovcircle", L("FOV cemberi", "FOV circle"), &cfg.aimFovCircle,
                    L("Aimbot acikken ekranda", "On screen while aimbot on"), !cfg.aim));
        card_end();
        c.advance(0, h);
    }

    {
        const float h = card_h_rows(1);
        card_begin("aim2", L("Filtre", "Filter"), L("Hedef takim secimi", "Target team selection"),
                   IC_TARGET, c.x[1], c.y[1], c.w, h);
        {
            static const char* amTr[2] = { "Herkes", "Sadece dusman" };
            static const char* amEn[2] = { "Everyone", "Enemies only" };
            mark(segment("seg_aimmode", L("Aim filtresi", "Aim filter"), &cfg.aimMode,
                         cfg.lang ? amEn : amTr, 2,
                         L("ESP'den ayri anahtar", "Key separate from ESP")));
        }
        card_end();
        c.advance(1, h);
    }

    return (c.y[0] > c.y[1] ? c.y[0] : c.y[1]) - y;
}

/* ================= sayfa: Oyuncu ================= */
static float page_player(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);
    const bool hpReady = (esp_hp_off() != 0);

    {
        const float h = card_h_rows(4);
        card_begin("ply", L("Oyuncu", "Player"), L("Mermi, hiz, can", "Ammo, speed, health"),
                   IC_PERSON, c.x[0], c.y[0], c.w, h,
                   hpReady ? L("HP HAZIR", "HP READY") : L("HP YOK", "NO HP"),
                   hpReady ? col::ok : col::warn);
        mark(toggle("t_ammo", L("Mermi", "Ammo"), &cfg.ammo,
                    L("Sinirsiz mermi", "Unlimited ammo")));
        mark(toggle("t_speed", L("Hiz", "Speed"), &cfg.speed,
                    L("Kosu hizi artisi", "Sprint boost")));
        mark(slider("s_speedval", L("Hiz degeri", "Speed value"), &cfg.speedVal, 1.f, 5.f,
                    "%.1fx", L("Hiz acikken uygulanir", "Applied while speed on"), 0.5f));
        mark(toggle("t_hp", L("Can cubugu", "HP bar"), &cfg.hpBar,
                    hpReady ? L("Dogrulanmis HP", "Verified HP")
                            : L("hpOff yok: --hpfind gerekli", "hpOff missing: needs --hpfind"),
                    !hpReady));
        card_end();
        c.advance(0, h);
    }

    return c.y[0] - y;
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
    char b[160];

    {
        const float h = card_h_rows(3);
        card_begin("sys", L("Sistem", "System"), L("Durum ve enjeksiyon", "Status and injection"),
                   IC_GEAR, c.x[0], c.y[0], c.w, h,
                   g_cs.ok ? L("BAGLI", "LINKED") : L("BEKLIYOR", "WAITING"),
                   g_cs.ok ? col::ok : col::warn);
        refresh_offkey();
        {
            const bool offOk = !g_offKey.empty() &&
                               g_offKey != L("yok", "none") &&
                               g_offKey != L("tanimsiz", "undefined");
            const bool espOk = esp_box_ready();
            snprintf(b, sizeof(b), "surucu: %s | esp: %s | offset: %s",
                     g_cs.ok ? "OK" : "YOK",
                     espOk ? "OK" : "YOK",
                     offOk ? "OK" : "YOK");
            info_row(L("Durum", "Status"), b,
                     (g_cs.ok && espOk && offOk) ? col::ok : col::warn);
        }
        info_row(L("Menu tusu", "Menu key"), "INSERT", col::text);
        {
            if (button("b_eject", L("Enjeksiyonu kaldir", "Eject injection"), true,
                       c.w, 0.f, !g_cs.ok)) {
                ctl_req_eject();          /* END ile ayni komut */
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
            if (button("b_clear", L("Temizle", "Clear"), false, c.w, 0.f)) {
                do_action(ACT_CLEAR);
            }
            row_next();
        }
        float ix = 0.f, iy = 0.f, iw = 0.f;
        card_inner(&ix, &iy, &iw);
        log_box(ix, iy, iw, logH);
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
    } else if (fabsf(S - g_proofS) > 0.001f) {
        g_proofS = S;
        g_ui_stat_dpi = (int)(cfg.dpiScale + 0.5f);
    }

    /* periyodik config kaydi */
    if (g_dirty) {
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

    /* navigasyon: tek grup, 4 sayfa */
    float ny = topY + px(140.f);
    {
        int shown = 0;
        for (int p = 0; p < kPageCount; p++) {
            const char* nm = cfg.lang ? kPageNameEn[p] : kPageNameTr[p];
            const char* sb = cfg.lang ? kPageSubEn[p] : kPageSubTr[p];
            if (has_ci(nm, g_search) || has_ci(sb, g_search)) shown++;
        }
        if (!(g_search[0] && shown == 0)) {
            ImGui::SetCursorScreenPos({ railInX, ny });
            section_label("NAVIGATION");
            ny += px(28.f);

            for (int p = 0; p < kPageCount; p++) {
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
        case 2: ph = page_player(x, y, w);   break;
        default: ph = page_system(x, y, w);  break;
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

    /* durum cubugu kaldirildi (GOREV: menuye debug/cizgi satiri yok) */
    g_ui_stat_status = 0;
    g_ui_stat_hints = 0;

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
