#include "ui_theme.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <algorithm>
#include <cmath>
#include <cstring>

/* ============ ZULA UI T1 - sabit palet + DPI olcegi ============ */
namespace ui {

float S = 1.f;
float A = 1.f;

float px(float n) { return n * S; }

namespace col {
/* N palet - notr gri/siyah, sabit tokenlar (mor yok). */
const ImVec4 bg           = {  10/255.f,  10/255.f,  11/255.f, 1.00f }; /* #0A0A0B pencere */
const ImVec4 panel        = {  18/255.f,  18/255.f,  19/255.f, 1.00f }; /* #121213 sol ray / kart basligi */
const ImVec4 card         = {  15/255.f,  15/255.f,  16/255.f, 1.00f }; /* #0F0F10 kart govdesi */
const ImVec4 border       = {  31/255.f,  31/255.f,  33/255.f, 1.00f }; /* #1F1F21 1px */
const ImVec4 borderStrong = {  42/255.f,  42/255.f,  45/255.f, 1.00f }; /* #2A2A2D hover/secili dolgu */
const ImVec4 text         = { 237/255.f, 237/255.f, 238/255.f, 1.00f }; /* #EDEDEE */
const ImVec4 muted        = { 139/255.f, 139/255.f, 143/255.f, 1.00f }; /* #8B8B8F */
const ImVec4 dim          = {  94/255.f,  94/255.f,  99/255.f, 1.00f }; /* #5E5E63 devre disi metin */
const ImVec4 accent       = { 232/255.f, 232/255.f, 234/255.f, 1.00f }; /* #E8E8EA parlak vurgu */
const ImVec4 accentDim    = { 255/255.f, 255/255.f, 255/255.f, 0.08f }; /* #FFFFFF %8 vurgu dolgu */
const ImVec4 ok           = { 127/255.f, 185/255.f, 138/255.f, 1.00f }; /* #7FB98A */
const ImVec4 warn         = { 201/255.f, 169/255.f, 106/255.f, 1.00f }; /* #C9A96A */
const ImVec4 enemy        = { 217/255.f,  97/255.f,  79/255.f, 1.00f }; /* #D9614F */
const ImVec4 team         = { 127/255.f, 185/255.f, 138/255.f, 1.00f }; /* #7FB98A */
const ImVec4 unknown      = { 154/255.f, 154/255.f, 160/255.f, 1.00f }; /* #9A9AA0 */

/* Geriye uyum adlari: hepsi yukaridaki sabit palete eslenir. */
const ImVec4 rail      = panel;
const ImVec4 sunken    = card;
const ImVec4 hover     = panel;
const ImVec4 highlight = accentDim;
const ImVec4 label     = text;
const ImVec4 accentSoft = accentDim;
const ImVec4 accentHi  = accent;
const ImVec4 clear     = { 0.f, 0.f, 0.f, 0.f };
const ImVec4 scroll    = { text.x, text.y, text.z, 0.14f };
const ImVec4 scrollH   = { text.x, text.y, text.z, 0.24f };
}

ImFont* f20  = nullptr;
ImFont* f14  = nullptr;
ImFont* f14b = nullptr;
ImFont* f13  = nullptr;
ImFont* f13b = nullptr;
ImFont* f11  = nullptr;
ImFont* f11b = nullptr;

ImU32 u32(const ImVec4& c)
{
    float a = c.w * A;
    if (a < 0.f) a = 0.f; else if (a > 1.f) a = 1.f;
    return IM_COL32((int)(c.x * 255.f + 0.5f), (int)(c.y * 255.f + 0.5f),
                    (int)(c.z * 255.f + 0.5f), (int)(a * 255.f + 0.5f));
}

ImU32 u32a(const ImVec4& c, float m)
{
    float a = c.w * A * m;
    if (a < 0.f) a = 0.f; else if (a > 1.f) a = 1.f;
    return IM_COL32((int)(c.x * 255.f + 0.5f), (int)(c.y * 255.f + 0.5f),
                    (int)(c.z * 255.f + 0.5f), (int)(a * 255.f + 0.5f));
}

/* ============ font ============ */
static const ImWchar k_tr[] = {
    0x0020, 0x00FF,
    0x0100, 0x017F,
    0,
};

static bool font_exists(const char* fn)
{
    char p[MAX_PATH];
    snprintf(p, sizeof(p), "C:\\Windows\\Fonts\\%s", fn);
    return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES;
}

static ImFont* font_add(ImGuiIO& io, const char* fn, float sz)
{
    char p[MAX_PATH];
    snprintf(p, sizeof(p), "C:\\Windows\\Fonts\\%s", fn);
    ImFontConfig fc;
    fc.OversampleH = 2;
    fc.PixelSnapH = true;
    return io.Fonts->AddFontFromFileTTF(p, sz, &fc, k_tr);
}

/* Stil renkleri yalniz sabit palette isaret eder. */
static void set_colors()
{
    ImVec4* c = ImGui::GetStyle().Colors;
    c[ImGuiCol_Text]                 = col::text;
    c[ImGuiCol_TextDisabled]         = col::dim;
    c[ImGuiCol_WindowBg]             = col::bg;
    c[ImGuiCol_ChildBg]              = col::clear;
    c[ImGuiCol_PopupBg]              = col::card;
    c[ImGuiCol_Border]               = col::border;
    c[ImGuiCol_BorderShadow]         = col::clear;
    c[ImGuiCol_FrameBg]              = col::card;
    c[ImGuiCol_FrameBgHovered]       = col::panel;
    c[ImGuiCol_FrameBgActive]        = col::panel;
    c[ImGuiCol_Button]               = col::panel;
    c[ImGuiCol_ButtonHovered]        = col::accentDim;
    c[ImGuiCol_ButtonActive]         = col::accentDim;
    c[ImGuiCol_Header]               = col::accentDim;
    c[ImGuiCol_HeaderHovered]        = col::panel;
    c[ImGuiCol_HeaderActive]         = col::accentDim;
    c[ImGuiCol_CheckMark]            = col::accent;
    c[ImGuiCol_SliderGrab]           = col::accent;
    c[ImGuiCol_SliderGrabActive]     = col::accent;
    c[ImGuiCol_Separator]            = col::border;
    c[ImGuiCol_ScrollbarBg]          = col::clear;
    c[ImGuiCol_ScrollbarGrab]        = col::scroll;
    c[ImGuiCol_ScrollbarGrabHovered] = col::scrollH;
    c[ImGuiCol_ScrollbarGrabActive]  = { col::accent.x, col::accent.y, col::accent.z, 0.55f };
    c[ImGuiCol_ResizeGrip]           = col::clear;
    c[ImGuiCol_TitleBg]              = col::bg;
    c[ImGuiCol_TitleBgActive]        = col::bg;
    c[ImGuiCol_MenuBarBg]            = col::panel;
    c[ImGuiCol_ModalWindowDimBg]     = { col::bg.x, col::bg.y, col::bg.z, 0.55f };
    c[ImGuiCol_PlotHistogram]        = col::accent;
    c[ImGuiCol_DragDropTarget]       = col::accent;
    c[ImGuiCol_NavCursor]            = col::clear;
    c[ImGuiCol_Tab]                  = col::panel;
    c[ImGuiCol_TabHovered]           = col::accentDim;
    c[ImGuiCol_TabSelected]          = col::accentDim;
    c[ImGuiCol_TabSelectedOverline]  = col::accent;
    c[ImGuiCol_TabDimmed]            = col::card;
    c[ImGuiCol_TabDimmedSelected]    = col::panel;
}

static const char* UI_CFG_PATH = "C:\\zula\\ui_cfg.ini";

static int bi(bool v) { return v ? 1 : 0; }

static const char* palNameTr[7] = { "Vurgu", "Basarili", "Uyari", "Dusman", "Takim", "Metin", "Soluk" };
static const char* palNameEn[7] = { "Accent", "Success", "Warning", "Enemy", "Team", "Text", "Muted" };

const ImVec4& palette_color(int idx)
{
    if (idx < 0 || idx > 6) idx = 0;
    switch (idx) {
    case 1: return ui::col::ok;
    case 2: return ui::col::warn;
    case 3: return ui::col::enemy;
    case 4: return ui::col::team;
    case 5: return ui::col::text;
    case 6: return ui::col::muted;
    default: return ui::col::accent;
    }
}

const char* palette_color_name(int idx, int lang)
{
    if (idx < 0 || idx > 6) idx = 0;
    return lang ? palNameEn[idx] : palNameTr[idx];
}

void ui_cfg_save()
{
    std::ofstream f(UI_CFG_PATH, std::ios::trunc);
    if (!f) return;
    f << "teamMode=" << cfg.teamMode << "\n"
      << "teamDebug=" << bi(cfg.teamDebug) << "\n"
      << "whMode=" << (cfg.whMode < 0 || cfg.whMode > 2 ? 0 : cfg.whMode) << "\n"
      << "espDebug=" << bi(cfg.espDebug) << "\n"
      << "wall=" << cfg.wall << "\n"
      << "wallColorA=" << cfg.wallColorA << "\n"
      << "wallAlpha=" << cfg.wallAlpha << "\n"
      << "fill=" << bi(cfg.fill) << "\n"
      << "chamfer=" << bi(cfg.chamfer) << "\n"
      << "snapPos=" << cfg.snapPos << "\n"
      << "weaponName=" << bi(cfg.weaponName) << "\n"
      << "visFade=" << bi(cfg.visFade) << "\n"
      << "filtEnemy=" << bi(cfg.filtEnemy) << "\n"
      << "filtTeam=" << bi(cfg.filtTeam) << "\n"
      << "filtSelf=" << bi(cfg.filtSelf) << "\n"
      << "maxDistM=" << cfg.maxDistM << "\n"
      << "fontScale=" << cfg.fontScale << "\n"
      << "thick=" << cfg.thick << "\n"
      << "boxH=" << cfg.boxH << "\n"
      << "boxRatio=" << cfg.boxRatio << "\n"
      << "boxAuto=" << bi(cfg.boxAuto) << "\n"
      << "avatar=" << bi(cfg.avatar) << "\n"
      << "avatarPath=" << cfg.avatarPath << "\n"
      << "avatarSize=" << cfg.avatarSize << "\n"
      << "offscreenArrow=" << bi(cfg.offscreenArrow) << "\n"
      << "behindWall=" << bi(cfg.behindWall) << "\n"
      << "showOwnTeam=" << bi(cfg.showOwnTeam) << "\n"
      << "hideUnknown=" << bi(cfg.hideUnknown) << "\n"
      << "noFilterDraw=" << bi(cfg.noFilterDraw) << "\n"
      << "showScore=" << bi(cfg.showScore) << "\n"
      << "colBox=" << cfg.colBox << "\n"
      << "colName=" << cfg.colName << "\n"
      << "colSnap=" << cfg.colSnap << "\n"
      << "colHp=" << cfg.colHp << "\n"
      << "colEnemyR=" << cfg.colEnemy[0] << "\n"
      << "colEnemyG=" << cfg.colEnemy[1] << "\n"
      << "colEnemyB=" << cfg.colEnemy[2] << "\n"
      << "colTeamR=" << cfg.colTeamC[0] << "\n"
      << "colTeamG=" << cfg.colTeamC[1] << "\n"
      << "colTeamB=" << cfg.colTeamC[2] << "\n"
      << "colUnkR=" << cfg.colUnkC[0] << "\n"
      << "colUnkG=" << cfg.colUnkC[1] << "\n"
      << "colUnkB=" << cfg.colUnkC[2] << "\n"
      << "colSkelR=" << cfg.colSkel[0] << "\n"
      << "colSkelG=" << cfg.colSkel[1] << "\n"
      << "colSkelB=" << cfg.colSkel[2] << "\n"
      << "skeleton=" << bi(cfg.skeleton) << "\n"
      << "flags=" << bi(cfg.flags) << "\n"
      << "aimKeyMode=" << cfg.aimKeyMode << "\n"
      << "aimPoint=" << cfg.aimPoint << "\n"
      << "aimFovPx=" << cfg.aimFovPx << "\n"
      << "aimFovCircle=" << bi(cfg.aimFovCircle) << "\n"
      << "aimSmoothVal=" << cfg.aimSmoothVal << "\n"
      << "aimMaxDist=" << cfg.aimMaxDist << "\n"
      << "aimTarget=" << cfg.aimTarget << "\n"
      << "aimVis=" << bi(cfg.aimVis) << "\n"
      << "aimShake=" << cfg.aimShake << "\n"
      << "aimCurve=" << bi(cfg.aimCurve) << "\n"
      << "fpsHud=" << bi(cfg.fpsHud) << "\n"
      << "crosshair=" << bi(cfg.crosshair) << "\n"
      << "crossStyle=" << cfg.crossStyle << "\n"
      << "recoilPatch=" << bi(cfg.recoilPatch) << "\n"
      << "spreadPatch=" << bi(cfg.spreadPatch) << "\n"
      << "menuAnim=" << bi(cfg.menuAnim) << "\n"
      << "hideEspMenu=" << bi(cfg.hideEspMenu) << "\n"
      << "skinModel=" << bi(cfg.skinModel) << "\n"
      << "skinKnife=" << bi(cfg.skinKnife) << "\n"
      << "skinWeapon=" << bi(cfg.skinWeapon) << "\n"
      << "skinModelIdx=" << cfg.skinModelIdx << "\n"
      << "skinKnifeIdx=" << cfg.skinKnifeIdx << "\n"
      << "skinWeaponIdx=" << cfg.skinWeaponIdx << "\n"
      << "maxTargets=" << cfg.maxTargets << "\n"
      << "crossLen=" << cfg.crossLen << "\n"
      << "crossGap=" << cfg.crossGap << "\n"
      << "textShadow=" << bi(cfg.textShadow) << "\n"
      << "statusBar=" << bi(cfg.statusBar) << "\n"
      << "keyHints=" << bi(cfg.keyHints) << "\n"
      << "dimBg=" << cfg.dimBg << "\n"
      << "dpiScale=" << cfg.dpiScale << "\n"
      << "lang=" << cfg.lang << "\n";
}

void ui_cfg_load()
{
    std::ifstream f(UI_CFG_PATH);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        std::istringstream is(v);
        int t = 0;
        if (k == "teamMode") { is >> cfg.teamMode; if (cfg.teamMode < 0 || cfg.teamMode > 2) cfg.teamMode = 1; }
        else if (k == "teamDebug") { is >> t; cfg.teamDebug = (t != 0); }
        else if (k == "whMode") { is >> cfg.whMode; if (cfg.whMode < 0 || cfg.whMode > 2) cfg.whMode = 0; }
        else if (k == "espDebug") { is >> t; cfg.espDebug = (t != 0); }
        else if (k == "wall") { is >> cfg.wall; if (cfg.wall < 0 || cfg.wall > 2) cfg.wall = 1; }
        else if (k == "wallColorA") {
            std::string c = v;
            while (!c.empty() && (c.back() == '\r' || c.back() == '\n')) c.pop_back();
            if (!c.empty() && c.size() < sizeof(cfg.wallColorA))
                strncpy(cfg.wallColorA, c.c_str(), sizeof(cfg.wallColorA) - 1);
            cfg.wallColorA[sizeof(cfg.wallColorA) - 1] = 0;
        }
        else if (k == "wallAlpha") { is >> cfg.wallAlpha; if (cfg.wallAlpha < 0.f || cfg.wallAlpha > 255.f) cfg.wallAlpha = 255.f; }
        else if (k == "fill") { is >> t; cfg.fill = (t != 0); }
        else if (k == "chamfer") { is >> t; cfg.chamfer = (t != 0); }
        else if (k == "snapPos") { is >> cfg.snapPos; }
        else if (k == "weaponName") { is >> t; cfg.weaponName = (t != 0); }
        else if (k == "visFade") { is >> t; cfg.visFade = (t != 0); }
        else if (k == "filtEnemy") { is >> t; cfg.filtEnemy = (t != 0); }
        else if (k == "filtTeam") { is >> t; cfg.filtTeam = (t != 0); }
        else if (k == "filtSelf") { is >> t; cfg.filtSelf = (t != 0); }
        else if (k == "maxDistM") { is >> cfg.maxDistM; }
        else if (k == "fontScale") { is >> cfg.fontScale; }
        else if (k == "thick") { is >> cfg.thick; }
        else if (k == "boxH") { is >> cfg.boxH; }
        else if (k == "boxRatio") { is >> cfg.boxRatio; }
        else if (k == "boxAuto") { is >> t; cfg.boxAuto = (t != 0); }
        else if (k == "avatar") { is >> t; cfg.avatar = (t != 0); }
        else if (k == "avatarPath") {
            std::string p = v;
            while (!p.empty() && (p.back() == '\r' || p.back() == '\n')) p.pop_back();
            if (p.empty()) p = "C:\\zula\\avatar.png";
            strncpy(cfg.avatarPath, p.c_str(), sizeof(cfg.avatarPath) - 1);
            cfg.avatarPath[sizeof(cfg.avatarPath) - 1] = 0;
        }
        else if (k == "avatarSize") { is >> cfg.avatarSize; }
        else if (k == "offscreenArrow") { is >> t; cfg.offscreenArrow = (t != 0); }
        else if (k == "behindWall") { is >> t; cfg.behindWall = (t != 0); }
        /* whFlag legacy: yok sayilir; whMode varsayilan 0 (kapali) kalir. */
        else if (k == "showOwnTeam") { is >> t; cfg.showOwnTeam = (t != 0); }
        else if (k == "hideUnknown") { is >> t; cfg.hideUnknown = (t != 0); }
        else if (k == "noFilterDraw") { is >> t; cfg.noFilterDraw = (t != 0); }
        else if (k == "showScore") { is >> t; cfg.showScore = (t != 0); }
        else if (k == "colBox") { is >> cfg.colBox; }
        else if (k == "colName") { is >> cfg.colName; }
        else if (k == "colSnap") { is >> cfg.colSnap; }
        else if (k == "colHp") { is >> cfg.colHp; }
        else if (k == "colEnemyR") { is >> cfg.colEnemy[0]; }
        else if (k == "colEnemyG") { is >> cfg.colEnemy[1]; }
        else if (k == "colEnemyB") { is >> cfg.colEnemy[2]; }
        else if (k == "colTeamR") { is >> cfg.colTeamC[0]; }
        else if (k == "colTeamG") { is >> cfg.colTeamC[1]; }
        else if (k == "colTeamB") { is >> cfg.colTeamC[2]; }
        else if (k == "colUnkR") { is >> cfg.colUnkC[0]; }
        else if (k == "colUnkG") { is >> cfg.colUnkC[1]; }
        else if (k == "colUnkB") { is >> cfg.colUnkC[2]; }
        else if (k == "colSkelR") { is >> cfg.colSkel[0]; }
        else if (k == "colSkelG") { is >> cfg.colSkel[1]; }
        else if (k == "colSkelB") { is >> cfg.colSkel[2]; }
        else if (k == "skeleton") { is >> t; cfg.skeleton = (t != 0); }
        else if (k == "flags") { is >> t; cfg.flags = (t != 0); }
        else if (k == "aimKeyMode") { is >> cfg.aimKeyMode; }
        else if (k == "aimPoint") { is >> cfg.aimPoint; }
        else if (k == "aimFovPx") { is >> cfg.aimFovPx; }
        else if (k == "aimFovCircle") { is >> t; cfg.aimFovCircle = (t != 0); }
        else if (k == "aimSmoothVal") { is >> cfg.aimSmoothVal; }
        else if (k == "aimMaxDist") { is >> cfg.aimMaxDist; }
        else if (k == "aimTarget") { is >> cfg.aimTarget; }
        else if (k == "aimVis") { is >> t; cfg.aimVis = (t != 0); }
        else if (k == "aimShake") { is >> cfg.aimShake; }
        else if (k == "aimCurve") { is >> t; cfg.aimCurve = (t != 0); }
        else if (k == "fpsHud") { is >> t; cfg.fpsHud = (t != 0); }
        else if (k == "crosshair") { is >> t; cfg.crosshair = (t != 0); }
        else if (k == "crossStyle") { is >> cfg.crossStyle; }
        else if (k == "recoilPatch") { is >> t; cfg.recoilPatch = (t != 0); }
        else if (k == "spreadPatch") { is >> t; cfg.spreadPatch = (t != 0); }
        else if (k == "menuAnim") { is >> t; cfg.menuAnim = (t != 0); }
        else if (k == "hideEspMenu") { is >> t; cfg.hideEspMenu = (t != 0); }
        else if (k == "skinModel") { is >> t; cfg.skinModel = (t != 0); }
        else if (k == "skinKnife") { is >> t; cfg.skinKnife = (t != 0); }
        else if (k == "skinWeapon") { is >> t; cfg.skinWeapon = (t != 0); }
        else if (k == "skinModelIdx") { is >> cfg.skinModelIdx; }
        else if (k == "skinKnifeIdx") { is >> cfg.skinKnifeIdx; }
        else if (k == "skinWeaponIdx") { is >> cfg.skinWeaponIdx; }
        else if (k == "maxTargets") { is >> cfg.maxTargets; }
        else if (k == "crossLen") { is >> cfg.crossLen; }
        else if (k == "crossGap") { is >> cfg.crossGap; }
        else if (k == "textShadow") { is >> t; cfg.textShadow = (t != 0); }
        else if (k == "statusBar") { is >> t; cfg.statusBar = (t != 0); }
        else if (k == "keyHints") { is >> t; cfg.keyHints = (t != 0); }
        else if (k == "dimBg") { is >> cfg.dimBg; }
        else if (k == "dpiScale") { is >> cfg.dpiScale; }
        else if (k == "lang") { is >> cfg.lang; }
    }
    if (cfg.maxDistM < 50.f) cfg.maxDistM = 50.f;
    if (cfg.maxDistM > 500.f) cfg.maxDistM = 500.f;
    if (cfg.fontScale < 80.f) cfg.fontScale = 80.f;
    if (cfg.fontScale > 160.f) cfg.fontScale = 160.f;
    if (cfg.thick < 1.f) cfg.thick = 1.f;
    if (cfg.thick > 6.f) cfg.thick = 6.f;
    if (!isfinite(cfg.boxH)) cfg.boxH = 210.f;
    if (cfg.boxH < 120.f) cfg.boxH = 120.f;
    if (cfg.boxH > 400.f) cfg.boxH = 400.f;
    if (!isfinite(cfg.boxRatio)) cfg.boxRatio = 0.42f;
    if (cfg.boxRatio < 0.30f) cfg.boxRatio = 0.30f;
    if (cfg.boxRatio > 0.60f) cfg.boxRatio = 0.60f;
    if (!isfinite(cfg.avatarSize)) cfg.avatarSize = 28.f;
    if (cfg.avatarSize < 16.f) cfg.avatarSize = 16.f;
    if (cfg.avatarSize > 64.f) cfg.avatarSize = 64.f;
    if (!cfg.avatarPath[0]) {
        strncpy(cfg.avatarPath, "C:\\zula\\avatar.png", sizeof(cfg.avatarPath) - 1);
        cfg.avatarPath[sizeof(cfg.avatarPath) - 1] = 0;
    }
    if (cfg.aimFovPx < 20.f) cfg.aimFovPx = 20.f;
    if (cfg.aimFovPx > 400.f) cfg.aimFovPx = 400.f;
    if (cfg.aimSmoothVal < 0.f) cfg.aimSmoothVal = 0.f;
    if (cfg.aimSmoothVal > 100.f) cfg.aimSmoothVal = 100.f;
    if (cfg.aimMaxDist < 50.f) cfg.aimMaxDist = 50.f;
    if (cfg.aimMaxDist > 500.f) cfg.aimMaxDist = 500.f;
    if (cfg.aimShake < 0.f) cfg.aimShake = 0.f;
    if (cfg.aimShake > 10.f) cfg.aimShake = 10.f;
    if (cfg.dpiScale < 80.f) cfg.dpiScale = 80.f;
    if (cfg.dpiScale > 150.f) cfg.dpiScale = 150.f;
    if (cfg.lang < 0 || cfg.lang > 1) cfg.lang = 0;
    if (cfg.maxTargets < 1 || cfg.maxTargets > 64) cfg.maxTargets = 40;
    if (cfg.snapPos < 0 || cfg.snapPos > 1) cfg.snapPos = 0;
    if (cfg.aimKeyMode < 0 || cfg.aimKeyMode > 1) cfg.aimKeyMode = 0;
    if (cfg.aimPoint < 0 || cfg.aimPoint > 2) cfg.aimPoint = 0;
    if (cfg.aimTarget < 0 || cfg.aimTarget > 2) cfg.aimTarget = 0;
    if (cfg.crossStyle < 0 || cfg.crossStyle > 1) cfg.crossStyle = 0;
    if (cfg.colBox < 0 || cfg.colBox > 6) cfg.colBox = 0;
    if (cfg.colName < 0 || cfg.colName > 6) cfg.colName = 0;
    if (cfg.colSnap < 0 || cfg.colSnap > 6) cfg.colSnap = 0;
    if (cfg.colHp < 0 || cfg.colHp > 6) cfg.colHp = 0;
    cfg.espDist = cfg.maxDistM * 1000.f;
}

void ui_reset_defaults()
{
    Cfg fresh;
    unsigned int menuk = cfg.menuKey;
    unsigned int lang = cfg.lang;
    unsigned int dpi = (unsigned int)cfg.dpiScale;
    (void)menuk; (void)lang; (void)dpi;
    cfg = fresh;
    cfg.menuKey = VK_INSERT;
    cfg_save();
    ui_cfg_save();
}

void ui_init()
{
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ui_cfg_load();

    const bool hasReg = font_exists("segoeui.ttf");
    const bool hasBld = font_exists("segoeuib.ttf");
    if (!hasReg)
        Note("[-] [imgui] segoeui.ttf yok - varsayilan font (Turkce bozuk gorunebilir)");
    if (!hasBld)
        Note("[-] [imgui] segoeuib.ttf yok - bold yerine duz agirlik");

    ImFont* def = hasReg ? font_add(io, "segoeui.ttf", 14.f) : nullptr;
    if (!def) def = io.Fonts->AddFontDefault();

    auto get = [&](const char* bld, const char* reg, float sz, ImFont* fb) -> ImFont* {
        if (bld && hasBld) { ImFont* f = font_add(io, bld, sz); if (f) return f; }
        if (reg && hasReg) { ImFont* f = font_add(io, reg, sz); if (f) return f; }
        return fb;
    };

    f14  = def;
    f14b = get("segoeuib.ttf", "segoeui.ttf", 14.f, def);
    f13  = get(nullptr,        "segoeui.ttf", 13.f, def);
    f13b = get("segoeuib.ttf", "segoeui.ttf", 13.f, f13);
    f11  = get(nullptr,        "segoeui.ttf", 11.f, def);
    f11b = get("segoeuib.ttf", "segoeui.ttf", 11.f, f11);
    f20  = get("segoeuib.ttf", "segoeui.ttf", 20.f, f14b);

    Note("[imgui] T1 font hazir (segoeui 20/14/13/11)");

    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding     = { 0, 0 };
    s.FramePadding      = { 0, 0 };
    s.ItemSpacing       = { 0, 0 };
    s.ItemInnerSpacing  = { 0, 0 };
    s.FrameBorderSize   = 0.f;
    s.ChildBorderSize   = 0.f;
    s.SelectableTextAlign = { 0.f, 0.5f };
    s.HoverDelayNormal  = 0.4f;
    s.FontScaleDpi      = 1.f;
    s.AntiAliasedLines  = true;
    s.AntiAliasedFill   = true;
    s.CircleTessellationMaxError = 0.20f;
    s.CurveTessellationTol       = 0.60f;

    set_colors();
}

/* her karede: S olcegi + olcekle bagimli stil. Tum olculer px()/S ile. */
void frame_style()
{
    float sh = ImGui::GetIO().DisplaySize.y;
    if (sh < 1.f) sh = 1080.f;
    float v = (float)(int)((sh / 1080.f) + 0.5f);
    if (v < 0.85f) v = 0.85f;
    if (v > 1.5f)  v = 1.5f;
    float dpi = cfg.dpiScale;
    if (dpi < 80.f) dpi = 80.f;
    if (dpi > 150.f) dpi = 150.f;
    v *= dpi / 100.f;
    if (v < 0.70f) v = 0.70f;
    if (v > 1.80f) v = 1.80f;
    S = v;

    ImGuiStyle& s = ImGui::GetStyle();
    s.FontScaleMain      = S;
    s.WindowPadding      = { 0, 0 };
    s.FramePadding       = { 0, 0 };
    s.ItemSpacing        = { 0, 0 };
    s.ItemInnerSpacing   = { 0, 0 };
    s.WindowRounding     = px(14);
    s.ChildRounding      = px(12);
    s.FrameRounding      = px(6);
    s.GrabRounding       = px(4);
    s.ScrollbarRounding  = px(4);
    s.PopupRounding      = px(12);
    s.WindowBorderSize   = px(1);
    s.PopupBorderSize    = px(1);
    s.ScrollbarSize      = px(6);
}

} /* namespace ui */
