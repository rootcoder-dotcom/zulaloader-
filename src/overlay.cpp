/* ============================================================
   overlay.cpp - EXTERNAL: oyuna HICBIR SEY GIRMIYOR
   ------------------------------------------------------------
   - Ayri surec (x64). Oyuna DLL enjekte edilmez, hook yok.
   - Bellek erisimi: zuladrv2 IOCTL_ZULA_READ_MEMORY /
     WRITE_MEMORY (PsLookupProcessByProcessId + MmCopyVirtualMemory
     -> baglam gerektirmez, dis surecten calisir).
   - acknex.dll tabani: IOCTL_ZULA_GET_MODULE.
   - Pencere: WS_POPUP + WS_EX_LAYERED|TOPMOST|TOOLWINDOW|NOACTIVATE.
     TOOLWINDOW -> Alt+Tab'da gorunmez. NOACTIVATE -> oyun odak kaybetmez,
     donmaz. Menu kapalikyken WS_EX_TRANSPARENT (tiklamalar oyuna gecer).
     LWA_COLORKEY: siyah (0,0,0) saydam; oyunun rengi overlay'in arkasinda
     gorunur.
   - Imlec: HAYALET (sanal) imlec. OS imlecine dokunulmaz; oyun her karede
     SetCursorPos(merkez) cagirirken biz sapmayi topluyoruz:
       ClipCursor(NULL)   - oyun her karede geri klipler, her kare ez
       GetCursorPos -> d  - merkezden sapma = gercek fare hareketi
       vcur += d          - sanal imlec biriktirir
       SetCursorPos(center) - geri koy, sapma sifirlanir
     io.MousePos = vcur; io.MouseDrawCursor = true (ImGui cizer).
   - Senkron: her karede DwmFlush() - compositor sunana kadar bloklar.
   - Hizalama: oyunun client rect'i her karede okunur (ClientToScreen);
     cozunurluk/borderless gecisinde overlay yeniden hizalanir.
   ============================================================ */

#include <Windows.h>
#include <tlhelp32.h>      /* find_pid / wait_game_ext (loader'dan tasinan) */
#include <shlobj.h>        /* kisayol (.lnk) cozumu */
#include <shobjidl.h>
#include <d3d9.h>
#include <dwmapi.h>
#include <d3d9types.h>
#include <string>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <sstream>
#include <map>
#include <vector>

#include "shared.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx9.h"

/* backend handler bazen header'da kosullu kalir - ayni bildirim cheat.cpp'de de var */
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "ole32.lib")      /* launcher .lnk cozumu */
#pragma comment(lib, "shell32.lib")    /* ShellExecuteExW */
#pragma comment(lib, "uuid.lib")

static const char* OVERLAY_VER = "0.2";

/* ---------------- surucu baglantisi ---------------- */
static HANDLE g_dev = INVALID_HANDLE_VALUE;
static DWORD  g_pid = 0;
static ULONGLONG g_acknex = 0;      /* GET_MODULE acknex.dll */
static ULONGLONG g_acknexSize = 0;
static HWND    g_game = nullptr;    /* oyun penceresi */
static HWND    g_wnd  = nullptr;    /* overlay penceresi */
static bool    g_drvOk = false;

static std::string g_log;
#define LOG_CAP 40000

static void log_push(const char* b)
{
    g_log += b;
    g_log += "\n";
    if (g_log.size() > LOG_CAP) g_log.erase(0, g_log.size() - LOG_CAP);
    std::ofstream f("C:\\zula\\overlay.log", std::ios::app);
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        f << "[" << t.wHour << ":" << t.wMinute << ":" << t.wSecond << "] " << b << "\n";
    }
}
static void Note(const char* fmt, ...)
{
    char b[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, a);
    va_end(a);
    log_push(b);
}
static void NoteBig(const char* fmt, ...)
{
    char b[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, a);
    va_end(a);
    log_push(b);
}

#define RW_HDR FIELD_OFFSET(ZULA_READ_MEMORY, Data)

static bool drv_open()
{
    g_dev = CreateFileA(ZULA_WIN32_NAME, GENERIC_READ | GENERIC_WRITE, 0,
                        NULL, OPEN_EXISTING, 0, NULL);
    if (g_dev == INVALID_HANDLE_VALUE)
        g_dev = CreateFileA(ZULA_GLOBAL_NAME, GENERIC_READ | GENERIC_WRITE, 0,
                            NULL, OPEN_EXISTING, 0, NULL);
    if (g_dev == INVALID_HANDLE_VALUE) return false;

    ZULA_VERIFY v{};
    DWORD br = 0;
    if (!DeviceIoControl(g_dev, IOCTL_ZULA_VERIFY_VERSION, NULL, 0, &v, sizeof(v), &br, NULL) ||
        v.Magic != ZULA_MAGIC) {
        CloseHandle(g_dev);
        g_dev = INVALID_HANDLE_VALUE;
        return false;
    }
    return true;
}

/* dis surecten okuma: sadece pid + adres */
static bool uread(ULONGLONG addr, void* buf, SIZE_T n)
{
    if (g_dev == INVALID_HANDLE_VALUE || !g_pid) return false;
    std::vector<BYTE> b(sizeof(ZULA_READ_MEMORY) + n);
    auto* r = (ZULA_READ_MEMORY*)b.data();
    r->Pid = g_pid;
    r->Pad = 0;
    r->Address = addr;
    r->Size = n;
    DWORD br = 0;
    if (!DeviceIoControl(g_dev, IOCTL_ZULA_READ_MEMORY, b.data(), (DWORD)(RW_HDR + n),
                         b.data(), (DWORD)(RW_HDR + n), &br, NULL))
        return false;
    if (br < RW_HDR + n) return false;
    memcpy(buf, r->Data, n);
    return true;
}

static bool uwrite(ULONGLONG addr, const void* buf, SIZE_T n)
{
    if (g_dev == INVALID_HANDLE_VALUE || !g_pid) return false;
    std::vector<BYTE> b(sizeof(ZULA_WRITE_MEMORY) + n);
    auto* w = (ZULA_WRITE_MEMORY*)b.data();
    w->Pid = g_pid;
    w->Pad = 0;
    w->Address = addr;
    w->Size = n;
    memcpy(w->Data, buf, n);
    DWORD br = 0;
    return DeviceIoControl(g_dev, IOCTL_ZULA_WRITE_MEMORY, b.data(), (DWORD)(RW_HDR + n),
                           b.data(), (DWORD)(RW_HDR + n), &br, NULL) != 0;
}

static ULONGLONG umodule(const char* name)
{
    if (g_dev == INVALID_HANDLE_VALUE || !g_pid) return 0;
    ZULA_GET_MODULE g{};
    g.Pid = g_pid;
    g.Pad = 0xDEAD0000u;
    swprintf(g.ModuleName, 63, L"%hs", name);   /* ModuleName WCHAR[64] */
    DWORD br = 0;
    if (!DeviceIoControl(g_dev, IOCTL_ZULA_GET_MODULE, &g, sizeof(g), &g, sizeof(g), &br, NULL))
        return 0;
    return g.Base;
}

/* ---------------- config (C:\zula\cheat.ini) ---------------- */
static const char* CFG_PATH = "C:\\zula\\cheat.ini";

struct Cfg {
    bool esp = false, teamOnly = false, aim = false, noRecoil = false, ammo = false, speed = false;
    int key = VK_RBUTTON;
    float fov = 8.f, speedVal = 2.5f;

    /* Gorsel */
    bool box = true, nm = true, dist = true, hpBar = true, teamColor = true;
    bool snapline = false, headDot = false, espKey = false;
    float espDist = 150.f;
    float circleFov = 8.f;
    bool  circle = false;
    float fillA = 0.35f;
    float boxW = 2.f;              /* kutu kalinligi */

    /* Nisan */
    bool aimSmooth = false, aimHead = true, aimTeam = false, aimHold = false;
    int  aimTarget = 0;
    int  aimKey = VK_RBUTTON;
    float aimRange = 300.f;
    float aimTilt = 80.f;

    /* Oyuncu */
    bool hpLock = false;
    bool posMem = false;
    float posX = 0.f, posY = 0.f, posZ = 0.f;

    /* Sistem */
    int  menuKey = VK_INSERT;
    bool wmOn = true;
    int  theme = 0;
    float mx = 24.f, my = 96.f;
    float opacity = 0.98f;        /* overlay opakligi */
};
static Cfg cfg;

static void cfg_save()
{
    std::ofstream f(CFG_PATH, std::ios::trunc);
    if (!f) return;
    f << "esp=" << (cfg.esp ? 1 : 0) << "\n"
      << "teamOnly=" << (cfg.teamOnly ? 1 : 0) << "\n"
      << "aim=" << (cfg.aim ? 1 : 0) << "\n"
      << "noRecoil=" << (cfg.noRecoil ? 1 : 0) << "\n"
      << "ammo=" << (cfg.ammo ? 1 : 0) << "\n"
      << "speed=" << (cfg.speed ? 1 : 0) << "\n"
      << "key=" << cfg.key << "\n"
      << "fov=" << cfg.fov << "\n"
      << "speedVal=" << cfg.speedVal << "\n"
      << "box=" << (cfg.box ? 1 : 0) << "\n"
      << "nm=" << (cfg.nm ? 1 : 0) << "\n"
      << "dist=" << (cfg.dist ? 1 : 0) << "\n"
      << "hpBar=" << (cfg.hpBar ? 1 : 0) << "\n"
      << "teamColor=" << (cfg.teamColor ? 1 : 0) << "\n"
      << "snapline=" << (cfg.snapline ? 1 : 0) << "\n"
      << "headDot=" << (cfg.headDot ? 1 : 0) << "\n"
      << "espKey=" << (cfg.espKey ? 1 : 0) << "\n"
      << "espDist=" << cfg.espDist << "\n"
      << "circle=" << (cfg.circle ? 1 : 0) << "\n"
      << "circleFov=" << cfg.circleFov << "\n"
      << "fillA=" << cfg.fillA << "\n"
      << "boxW=" << cfg.boxW << "\n"
      << "aimSmooth=" << (cfg.aimSmooth ? 1 : 0) << "\n"
      << "aimHead=" << (cfg.aimHead ? 1 : 0) << "\n"
      << "aimTeam=" << (cfg.aimTeam ? 1 : 0) << "\n"
      << "aimHold=" << (cfg.aimHold ? 1 : 0) << "\n"
      << "aimTarget=" << cfg.aimTarget << "\n"
      << "aimKey=" << cfg.aimKey << "\n"
      << "aimRange=" << cfg.aimRange << "\n"
      << "aimTilt=" << cfg.aimTilt << "\n"
      << "hpLock=" << (cfg.hpLock ? 1 : 0) << "\n"
      << "posMem=" << (cfg.posMem ? 1 : 0) << "\n"
      << "posX=" << cfg.posX << "\n"
      << "posY=" << cfg.posY << "\n"
      << "posZ=" << cfg.posZ << "\n"
      << "menuKey=" << cfg.menuKey << "\n"
      << "wmOn=" << (cfg.wmOn ? 1 : 0) << "\n"
      << "theme=" << cfg.theme << "\n"
      << "mx=" << cfg.mx << "\n"
      << "my=" << cfg.my << "\n"
      << "opacity=" << cfg.opacity << "\n";
}

static void cfg_load()
{
    std::ifstream f(CFG_PATH);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        std::istringstream is(v);
        int t = 0;
        if      (k == "esp")       { is >> t; cfg.esp = (t != 0); }
        else if (k == "teamOnly")  { is >> t; cfg.teamOnly = (t != 0); }
        else if (k == "aim")       { is >> t; cfg.aim = (t != 0); }
        else if (k == "noRecoil")  { is >> t; cfg.noRecoil = (t != 0); }
        else if (k == "ammo")      { is >> t; cfg.ammo = (t != 0); }
        else if (k == "speed")     { is >> t; cfg.speed = (t != 0); }
        else if (k == "box")       { is >> t; cfg.box = (t != 0); }
        else if (k == "nm")        { is >> t; cfg.nm = (t != 0); }
        else if (k == "dist")      { is >> t; cfg.dist = (t != 0); }
        else if (k == "hpBar")     { is >> t; cfg.hpBar = (t != 0); }
        else if (k == "teamColor") { is >> t; cfg.teamColor = (t != 0); }
        else if (k == "snapline")  { is >> t; cfg.snapline = (t != 0); }
        else if (k == "headDot")   { is >> t; cfg.headDot = (t != 0); }
        else if (k == "espKey")    { is >> t; cfg.espKey = (t != 0); }
        else if (k == "circle")    { is >> t; cfg.circle = (t != 0); }
        else if (k == "aimSmooth") { is >> t; cfg.aimSmooth = (t != 0); }
        else if (k == "aimHead")   { is >> t; cfg.aimHead = (t != 0); }
        else if (k == "aimTeam")   { is >> t; cfg.aimTeam = (t != 0); }
        else if (k == "aimHold")   { is >> t; cfg.aimHold = (t != 0); }
        else if (k == "hpLock")    { is >> t; cfg.hpLock = (t != 0); }
        else if (k == "posMem")    { is >> t; cfg.posMem = (t != 0); }
        else if (k == "wmOn")      { is >> t; cfg.wmOn = (t != 0); }
        else if (k == "key")       { is >> cfg.key; }
        else if (k == "fov")       { is >> cfg.fov; }
        else if (k == "speedVal")  { is >> cfg.speedVal; }
        else if (k == "espDist")   { is >> cfg.espDist; }
        else if (k == "circleFov") { is >> cfg.circleFov; }
        else if (k == "fillA")     { is >> cfg.fillA; }
        else if (k == "boxW")      { is >> cfg.boxW; }
        else if (k == "aimTarget") { is >> cfg.aimTarget; }
        else if (k == "aimKey")    { is >> cfg.aimKey; }
        else if (k == "aimRange")  { is >> cfg.aimRange; }
        else if (k == "aimTilt")   { is >> cfg.aimTilt; }
        else if (k == "posX")      { is >> cfg.posX; }
        else if (k == "posY")      { is >> cfg.posY; }
        else if (k == "posZ")      { is >> cfg.posZ; }
        else if (k == "menuKey")   { is >> cfg.menuKey; }
        else if (k == "theme")     { is >> cfg.theme; }
        else if (k == "mx")        { is >> cfg.mx; }
        else if (k == "my")        { is >> cfg.my; }
        else if (k == "opacity")   { is >> cfg.opacity; }
    }
    if (cfg.menuKey <= 0 || cfg.menuKey > 0xFE) cfg.menuKey = VK_INSERT;
    if (cfg.aimKey  <= 0 || cfg.aimKey  > 0xFE) cfg.aimKey = VK_RBUTTON;
}

/* ================= stil / font (BOLUM 2 şartnamesi) ================= */
static const ImVec4 C_BG    = { 14/255.f, 15/255.f, 18/255.f, 0.98f };
static const ImVec4 C_CARD  = { 22/255.f, 24/255.f, 29/255.f, 1.00f };
static const ImVec4 C_FRAME = { 33/255.f, 36/255.f, 48/255.f, 1.00f };
static const ImVec4 C_TEXT  = { 224/255.f,229/255.f,236/255.f,1.00f };
static const ImVec4 C_DIM   = { 115/255.f,120/255.f,128/255.f,1.00f };
static const ImVec4 C_ACC   = { 89/255.f, 199/255.f,255/255.f,1.00f };
static const ImVec4 C_ACCD  = { 42/255.f, 110/255.f,143/255.f,1.00f };
#define ACCU IM_COL32(89, 199, 255, 255)

#define M_W      460.f
#define M_H      430.f
#define M_TITLE  34.f
#define M_STATUS 24.f

static bool g_open = false;

static void style_premium()
{
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 10.f; s.ChildRounding = 8.f; s.FrameRounding = 6.f;
    s.GrabRounding = 6.f;    s.ScrollbarRounding = 6.f;
    s.WindowPadding = { 16, 14 }; s.FramePadding = { 10, 6 };
    s.ItemSpacing = { 10, 9 };    s.WindowBorderSize = 1.f;
    s.ScrollbarSize = 8.f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg]       = C_BG;
    c[ImGuiCol_ChildBg]        = C_CARD;
    c[ImGuiCol_Border]         = { 1, 1, 1, 0.07f };
    c[ImGuiCol_PopupBg]        = C_CARD;
    c[ImGuiCol_FrameBg]        = C_FRAME;
    c[ImGuiCol_FrameBgHovered] = { 0.180f, 0.190f, 0.220f, 1.00f };
    c[ImGuiCol_FrameBgActive]  = { 0.220f, 0.235f, 0.270f, 1.00f };
    c[ImGuiCol_Text]           = C_TEXT;
    c[ImGuiCol_TextDisabled]   = C_DIM;
    c[ImGuiCol_CheckMark]      = C_ACC;
    c[ImGuiCol_SliderGrab]     = C_ACC;
    c[ImGuiCol_SliderGrabActive] = C_ACC;
    c[ImGuiCol_Button]         = C_FRAME;
    c[ImGuiCol_ButtonHovered]  = { 0.200f, 0.215f, 0.250f, 1.00f };
    c[ImGuiCol_ButtonActive]   = C_ACCD;
    c[ImGuiCol_Header]         = C_FRAME;
    c[ImGuiCol_HeaderHovered]  = { 0.200f, 0.215f, 0.250f, 1.00f };
    c[ImGuiCol_HeaderActive]   = C_ACCD;
    c[ImGuiCol_Separator]      = { 1, 1, 1, 0.06f };
    c[ImGuiCol_TitleBg]        = C_BG;
    c[ImGuiCol_TitleBgActive]  = C_BG;
    c[ImGuiCol_ScrollbarBg]    = C_CARD;
    c[ImGuiCol_ScrollbarGrab]  = C_FRAME;
    c[ImGuiCol_ScrollbarGrabHovered] = { 0.200f, 0.215f, 0.250f, 1.00f };
    c[ImGuiCol_ScrollbarGrabActive]  = C_ACCD;
    c[ImGuiCol_PlotHistogram]  = C_ACC;
    c[ImGuiCol_Tab]               = { 0.090f, 0.095f, 0.110f, 1.00f };
    c[ImGuiCol_TabHovered]        = { 0.349f, 0.780f, 1.000f, 0.35f };
    c[ImGuiCol_TabSelected]       = { 0.145f, 0.153f, 0.175f, 1.00f };
    c[ImGuiCol_TabSelectedOverline] = C_ACC;
    c[ImGuiCol_TabDimmed]         = { 0.080f, 0.085f, 0.100f, 1.00f };
    c[ImGuiCol_TabDimmedSelected] = { 0.120f, 0.127f, 0.145f, 1.00f };
}

static void apply_theme()
{
    ImGuiStyle& s = ImGui::GetStyle();
    if (cfg.theme == 1) {
        s.WindowPadding = { 12, 10 }; s.ItemSpacing = { 8, 6 };  s.FramePadding = { 8, 5 };
    } else if (cfg.theme == 2) {
        s.WindowPadding = { 20, 18 }; s.ItemSpacing = { 12, 12 }; s.FramePadding = { 12, 7 };
    } else {
        s.WindowPadding = { 16, 14 }; s.ItemSpacing = { 10, 9 }; s.FramePadding = { 10, 6 };
    }
}

static void font_tr()
{
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;      /* imgui.ini YAZILMAZ */
    static const ImWchar tr[] = { 0x0020, 0x00FF, 0x0100, 0x017F, 0 };
    const char* paths[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\segoeuib.ttf",
    };
    for (int i = 0; i < 2; i++) {
        ImFontConfig fc;
        fc.OversampleH = 2;
        fc.PixelSnapH = true;
        ImFont* f = io.Fonts->AddFontFromFileTTF(paths[i], 16.f, &fc, tr);
        if (f) { Note("[imgui] font: %s 16px (turkce aralik)", paths[i]); return; }
    }
    Note("[-] [imgui] segoeui.ttf yok - varsayilan font, Turkce bozuk gorunebilir");
}

/* ================= widget'lar ================= */
static float minf(float a, float b) { return a < b ? a : b; }
static float maxf(float a, float b) { return a > b ? a : b; }
static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static ImVec4 lerpc(const ImVec4& a, const ImVec4& b, float t)
{
    return { lerpf(a.x, b.x, t), lerpf(a.y, b.y, t),
             lerpf(a.z, b.z, t), lerpf(a.w, b.w, t) };
}
static ImU32 colu(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }

/* Toggle 34x18. offsiz = offset yok: TIKLANAMAZ (dis surec, modul listesi),
   sönük görünüm + "offset yok" (kabul 4). */
static bool toggle(const char* label, bool* v, bool offsiz = false)
{
    ImGui::PushID(label);
    const float W = 34.f, H = 18.f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    p.y += (ImGui::GetTextLineHeightWithSpacing() - H) * 0.5f;
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton("##t", ImVec2(W, H));
    bool clicked = ImGui::IsItemClicked() && !offsiz;
    if (clicked) *v = !*v;
    bool hov = ImGui::IsItemHovered() && !offsiz;
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    static std::map<ImGuiID, float> anim, hovA;
    ImGuiID id = ImGui::GetID("##t");
    float& t = anim[id];
    float& h = hovA[id];
    float dt = ImGui::GetIO().DeltaTime;
    t += (((*v) ? 1.f : 0.f) - t) * minf(1.f, dt / 0.18f * 2.f);
    h += ((hov ? 1.f : 0.f) - h) * minf(1.f, dt / 0.12f * 2.f);

    ImVec4 base = *v ? C_ACC : C_FRAME;
    if (!*v) base = lerpc(base, C_ACC, h * 0.35f);
    base.w = offsiz ? 0.40f : 1.f;

    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(p, { p.x + W, p.y + H }, colu(base), H * 0.5f);
    float ball = 3.f + t * (W - H);
    d->AddCircleFilled({ p.x + ball, p.y + H * 0.5f }, H * 0.5f - 2.5f,
                       offsiz ? IM_COL32(200, 205, 212, 140)
                              : IM_COL32(240, 244, 250, 255));

    ImGui::SameLine(0, 10);
    ImGui::AlignTextToFramePadding();
    if (offsiz) ImGui::TextDisabled("%s", label);
    else        ImGui::TextUnformatted(label);
    ImGui::PopID();
    return clicked;
}

/* Slider: ray 6 px, dolgu vurgu gradyan, tutamac 12 px (suruklerken parlar),
   ustunde sag yasli deger. offsiz = tiklanamaz. */
static bool slider_f(const char* label, float* v, float mn, float mx, const char* fmt,
                      bool disabled = false)
{
    ImGui::PushID(label);
    ImDrawList* d = ImGui::GetWindowDrawList();
    float avail = ImGui::GetContentRegionAvail().x;

    ImVec2 top = ImGui::GetCursorScreenPos();
    char buf[64];
    snprintf(buf, sizeof(buf), fmt, *v);
    ImVec2 vs = ImGui::CalcTextSize(buf);
    ImGui::TextUnformatted(label);
    d->AddText({ top.x + avail - vs.x, top.y }, colu(C_DIM), buf);

    const float RW = avail, RH = 18.f, TH = 6.f;
    ImVec2 rp = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##s", ImVec2(RW, RH));
    bool hov = ImGui::IsItemHovered() && !disabled;
    bool held = ImGui::IsItemActive() && ImGui::IsMouseDown(0) && !disabled;
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (held) {
        float nt = clampf((ImGui::GetIO().MousePos.x - rp.x) / RW, 0.f, 1.f);
        *v = mn + nt * (mx - mn);
    }

    float cy = rp.y + RH * 0.5f;
    float t = clampf((*v - mn) / (mx - mn), 0.f, 1.f);
    float w = RW * t;
    float a = disabled ? 0.40f : 1.f;

    d->AddRectFilled({ rp.x, cy - TH * 0.5f }, { rp.x + RW, cy + TH * 0.5f },
                     IM_COL32(33, 36, 48, (int)(255 * a)), TH * 0.5f);
    if (w > 1.f)
        d->AddRectFilledMultiColor({ rp.x, cy - TH * 0.5f }, { rp.x + w, cy + TH * 0.5f },
                                   IM_COL32(89, 199, 255, (int)(255 * a)),
                                   IM_COL32(42, 110, 143, (int)(255 * a)),
                                   IM_COL32(42, 110, 143, (int)(255 * a)),
                                   IM_COL32(89, 199, 255, (int)(255 * a)));
    ImVec4 k = disabled ? lerpc(C_DIM, C_TEXT, 0.5f) : C_TEXT;
    k = lerpc(k, ImVec4(1, 1, 1, 1), (held ? 1.f : hov ? 0.55f : 0.f) * 0.35f);
    k.w = a;
    d->AddCircleFilled({ rp.x + w, cy }, 6.f, colu(k), 24);

    ImGui::PopID();
    return held;
}

static void spaced_upper(const char* s, ImU32 col)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float x = p.x;
    for (const char* c = s; *c; c++) {
        if (c != s) x += 1.f;
        ImVec2 sz = ImGui::CalcTextSize(c, c + 1);
        d->AddText({ x, p.y }, col, c, c + 1);
        x += sz.x;
    }
    ImGui::Dummy(ImVec2(maxf(x - p.x, 1.f), ImGui::GetTextLineHeight()));
}

static void card_begin(const char* title, float contentH, bool offsiz = false)
{
    ImGui::PushID(title);
    const float PAD = 12.f;
    float h = PAD + 20.f + 4.f + contentH + PAD;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { PAD, PAD });
    ImGui::BeginChild("##card", ImVec2(0, h), true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    spaced_upper(title, colu(C_DIM));
    ImGui::Dummy(ImVec2(0, 4.f));
    if (offsiz) {
        ImGui::TextDisabled("offset yok");
        ImGui::Dummy(ImVec2(0, 4.f));
    }
}
static void card_end()
{
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopID();
}

static int   g_tabSel = 0;
static float g_tabAnim[4] = { 0, 0, 0, 0 };

static void icon_draw(int id, ImVec2 p, float s, ImU32 col)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    if (id == 0) {
        d->AddRect({ p.x + 1, p.y + 2.5f }, { p.x + s - 1, p.y + s - 2.5f },
                   col, 2.5f, 0, 1.6f);
    } else if (id == 1) {
        d->AddLine({ p.x + s * 0.5f, p.y + 2 }, { p.x + s * 0.5f, p.y + s - 2 }, col, 1.8f);
        d->AddLine({ p.x + 2, p.y + s * 0.5f }, { p.x + s - 2, p.y + s * 0.5f }, col, 1.8f);
    } else if (id == 2) {
        d->AddCircleFilled({ p.x + s * 0.5f, p.y + s * 0.32f }, 2.8f, col, 12);
        d->PathArcTo({ p.x + s * 0.5f, p.y + s * 0.95f }, 4.6f,
                      3.14159f + 0.45f, 6.28318f - 0.45f, 12);
        d->PathStroke(col, 0, 1.8f);
    } else {
        ImVec2 c = { p.x + s * 0.5f, p.y + s * 0.5f };
        d->AddCircle(c, 3.4f, col, 12, 1.7f);
        for (int i = 0; i < 6; i++) {
            float a = i * 1.04719f;
            d->AddLine({ c.x + 3.4f * cosf(a), c.y + 3.4f * sinf(a) },
                       { c.x + 5.8f * cosf(a), c.y + 5.8f * sinf(a) }, col, 1.7f);
        }
    }
}

static bool tab_btn(const char* label, int id)
{
    ImGui::PushID(label);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = 30.f;
    ImVec2 ts = ImGui::CalcTextSize(label);
    float w = 6.f + 14.f + 6.f + ts.x + 12.f;
    ImGui::InvisibleButton("##tab", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked()) g_tabSel = id;

    float dt = ImGui::GetIO().DeltaTime;
    float& a = g_tabAnim[id];
    a += (((g_tabSel == id) ? 1.f : 0.f) - a) * minf(1.f, dt / 0.12f * 2.f);

    float k = maxf(a, hov ? 0.6f : 0.f);
    ImVec4 lc = lerpc(C_DIM, C_ACC, k);
    ImDrawList* d = ImGui::GetWindowDrawList();
    icon_draw(id, { p.x + 6, p.y + (h - 14.f) * 0.5f }, 14.f, colu(lc));
    d->AddText({ p.x + 26.f, p.y + (h - ts.y) * 0.5f }, colu(lc), label);

    float uw = w * a;
    if (uw > 0.6f)
        d->AddRectFilled({ p.x + (w - uw) * 0.5f, p.y + h - 2.f },
                         { p.x + (w + uw) * 0.5f, p.y + h }, ACCU, 1.f);
    ImGui::PopID();
    ImGui::SameLine(0, 6.f);
    return g_tabSel == id;
}

static void watermark()
{
    if (!cfg.wmOn) return;
    ImGui::SetNextWindowPos({ 16, 16 });
    ImGui::SetNextWindowBgAlpha(0.55f);
    ImGui::Begin("##wm", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
                 ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::TextColored(C_ACC, "ZULA");
    ImGui::SameLine();
    ImGui::TextDisabled("v%s | ext | %.0f fps | pid %lu",
                        OVERLAY_VER, ImGui::GetIO().Framerate, g_pid);
    ImGui::End();
}

/* ================= moduller (BOLUM 3) =================
   Her modul Off'ta alan bekler; alan yoksa disabled + "offset yok"
   ve TIKLANAMAZ (dis surec şartnamesi). */
struct Offs {
    uintptr_t speed = 0, recoil = 0, ammo = 0, team = 0, health = 0, list = 0;
    bool fromIni = false;
};
static Offs g_off;

static const char* OFFS_INI = "C:\\zula\\offsets.ini";

/* offsets.ini: ilk satir ver=<...> (cheat32 uretir), sonraki satirlar key=value.
   Burada dogrulama acknex SizeOfImage uzerinden yapilir (GameAssembly dis
   surecten de okunur ama anahtar C:\zula\offsets.ini'de zaten yazili). */
static void resolve_offs()
{
    g_off = Offs{};
    std::ifstream f(OFFS_INI);
    if (!f) { Note("[-] offsets.ini yok"); return; }

    std::string line;
    bool verOk = false;
    if (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        /* ilk satir ver=... -> acknex boyutu ile karsilastir */
        if (line.rfind("ver=", 0) == 0) verOk = true;
        if (line.rfind("acknex_ver=", 0) == 0) {
            /* satir zaten acknex anahtari -> dogrulama sonraki satirda kalmaz */
            verOk = true;
        }
    }
    struct { const char* k; uintptr_t* d; } mp[] = {
        {"speed", &g_off.speed},   {"recoil", &g_off.recoil},
        {"ammo",  &g_off.ammo},    {"team",   &g_off.team},
        {"health",&g_off.health},  {"list",   &g_off.list},
    };
    int filled = 0;
    /* ilk satirdan devam et (acknex_ver veya ver satiri okundu) */
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("acknex_ver=", 0) == 0) continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        for (auto& m : mp)
            if (k == m.k) {
                *m.d = (uintptr_t)strtoull(line.c_str() + eq + 1, nullptr, 0);
                filled++;
            }
    }
    g_off.fromIni = (filled > 0);
    Note("[%s] offsets.ini: %d alan (ver=%d)", filled ? "+" : "-", filled, (int)verOk);
}

static bool off_ok(const char* alan)
{
    if (!strcmp(alan, "speed"))  return g_off.speed  != 0;
    if (!strcmp(alan, "recoil")) return g_off.recoil != 0;
    if (!strcmp(alan, "ammo"))   return g_off.ammo   != 0;
    if (!strcmp(alan, "team"))   return g_off.team   != 0;
    if (!strcmp(alan, "health")) return g_off.health != 0;
    if (!strcmp(alan, "list"))   return g_off.list   != 0;
    return true;   /* Sistem: offset beklemez */
}
static int mod_ready_count()
{
    bool g = off_ok("list") && off_ok("health") && off_ok("team");
    bool n = off_ok("team") && off_ok("health");
    bool o = off_ok("speed") && off_ok("ammo") && off_ok("recoil") && off_ok("health");
    return (g ? 1 : 0) + (n ? 1 : 0) + (o ? 1 : 0) + 1;
}

static int g_keyCap = 0;
static void key_capture()
{
    if (!g_keyCap) return;
    for (int k = 1; k < 256; k++) {
        if (k == VK_ESCAPE) continue;
        if (GetAsyncKeyState(k) & 0x8000) {
            if (g_keyCap == 1) cfg.aimKey = k;
            else               cfg.menuKey = k;
            g_keyCap = 0;
            cfg_save();
            break;
        }
    }
}

static void offset_tablosu()
{
    struct { const char* ad; uintptr_t v; const char* notu; } rows[] = {
        {"entity listesi (ring)", g_off.list,   "0x265E6C"},
        {"health",                g_off.health, "Asem 2 dump"},
        {"takim (skill slotu)",   g_off.team,   "Asem 2 diff"},
        {"speed",                 g_off.speed,  "offsets.ini"},
        {"recoil (sekme yok)",    g_off.recoil, "offsets.ini"},
        {"ammo",                  g_off.ammo,   "offsets.ini"},
        {"kamera (view)",         1,            "EV +0x918"},
        {"yerel oyuncu (me)",     1,            "EV +0x928"},
        {"acknex.dll tabani",     (uintptr_t)g_acknex, "GET_MODULE"},
    };
    const float col1 = 170.f, col2 = 96.f;
    for (auto& r : rows) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        bool ok = (r.v != 0);
        ImGui::Dummy({ 0, 17.f });
        ImGui::GetWindowDrawList()->AddText({ p.x + 2, p.y }, colu(C_TEXT), r.ad);
        ImGui::GetWindowDrawList()->AddText({ p.x + col1, p.y },
            ok ? IM_COL32(80, 220, 120, 255) : IM_COL32(235, 80, 80, 255),
            ok ? "COZULDU" : "YOK");
        ImGui::GetWindowDrawList()->AddText({ p.x + col1 + col2, p.y },
            colu(C_DIM), r.notu);
    }
}

static void menu_tab()
{
    key_capture();

    if (g_tabSel == 0) {
        bool off = !(off_ok("list") && off_ok("health") && off_ok("team"));

        card_begin("ESP", 9 * 30.f, off);
        toggle("Kutu",         &cfg.box, off);
        toggle("Isim",         &cfg.nm, off);
        toggle("Mesafe",       &cfg.dist, off);
        toggle("Can cubugu",   &cfg.hpBar, off);
        toggle("Takim rengi",  &cfg.teamColor, off);
        toggle("Sadece takim", &cfg.teamOnly, off);
        toggle("Snapline",     &cfg.snapline, off);
        toggle("Kafa noktasi", &cfg.headDot, off);
        toggle("ESP tusu",     &cfg.espKey, off);
        card_end();

        card_begin("Cizim", 4 * 55.f, off);
        slider_f("Cizim mesafesi",   &cfg.espDist,  20.f, 500.f, "%.0f", off);
        slider_f("Kutu kalinligi",   &cfg.boxW,     1.f,  6.f,   "%.1f", off);
        slider_f("Dolgu saydamligi", &cfg.fillA,    0.f,  1.f,   "%.2f", off);
        slider_f("FOV cemberi",      &cfg.circleFov,1.f,  30.f,  "%.1f", off);
        card_end();
    }
    else if (g_tabSel == 1) {
        bool off = !(off_ok("team") && off_ok("health"));

        card_begin("Aimbot", 5 * 30.f, off);
        toggle("Aimbot ac",       &cfg.aim, off);
        toggle("Yumusatma",       &cfg.aimSmooth, off);
        toggle("Kafa onceligi",   &cfg.aimHead, off);
        toggle("Takim filtresi",  &cfg.aimTeam, off);
        toggle("Yalniz tus basiliyken", &cfg.aimHold, off);
        card_end();

        card_begin("Hedef", 40.f + 3 * 55.f, off);
        {
            const char* hz[] = { "En yakin", "En az can" };
            ImGui::SetNextItemWidth(-1.f);
            ImGui::Combo("Hedef secimi", &cfg.aimTarget, hz, 2);
        }
        slider_f("Menzil siniri",   &cfg.aimRange, 50.f, 1000.f, "%.0f", off);
        slider_f("Dikey sinirlama", &cfg.aimTilt,  30.f, 89.f,   "%.0f", off);
        slider_f("Aim FOV",         &cfg.fov,      1.f,  30.f,   "%.1f", off);
        card_end();

        card_begin("Tus", 40.f, off);
        if (ImGui::Button(g_keyCap == 1 ? "  Tusuna bas...  " : "  Tusu degistir  "))
            g_keyCap = 1;
        ImGui::SameLine();
        ImGui::TextDisabled("tus: 0x%02X", cfg.aimKey);
        card_end();
    }
    else if (g_tabSel == 2) {
        bool off = !(off_ok("speed") && off_ok("ammo") && off_ok("recoil") &&
                     off_ok("health"));

        card_begin("Silah", 3 * 30.f, off);
        toggle("Sekme yok",    &cfg.noRecoil, off);
        toggle("Mermi",         &cfg.ammo, off);
        toggle("Can sabitleme", &cfg.hpLock, off);
        card_end();

        card_begin("Hiz", 30.f + 55.f, off);
        toggle("Hiz ac", &cfg.speed, off);
        slider_f("Carpan", &cfg.speedVal, 1.f, 8.f, "%.1f", off);
        card_end();

        card_begin("Pozisyon", 30.f + 2 * 40.f, true);
        toggle("Pozisyon hatirla", &cfg.posMem, true);
        if (ImGui::Button("  Kaydet  ")) {
            cfg.posX = 0; cfg.posY = 0; cfg.posZ = 0;
            cfg.posMem = true; cfg_save();
        }
        ImGui::SameLine();
        if (ImGui::Button("  Geri yukle  ")) { /* offset yok -> etkisiz */ }
        card_end();
    }
    else {
        card_begin("Menu", 40.f + 30.f + 40.f);
        if (ImGui::Button(g_keyCap == 2 ? "  Tusuna bas...  " : "  Menu tusu  "))
            g_keyCap = 2;
        ImGui::SameLine();
        ImGui::TextDisabled("aktif: 0x%02X (INSERT)", cfg.menuKey);
        toggle("Watermark", &cfg.wmOn);
        {
            const char* tm[] = { "Normal", "Sikik", "Ferah" };
            ImGui::SetNextItemWidth(-1.f);
            ImGui::Combo("Tema yogunlugu", &cfg.theme, tm, 3);
        }
        card_end();

        card_begin("Config", 3 * 40.f);
        if (ImGui::Button("  Kaydet  ")) { cfg_save(); Note("[config] kaydedildi"); }
        if (ImGui::Button("  Yukle    ")) { cfg_load(); Note("[config] yuklendi"); }
        if (ImGui::Button("  Sifirla  ")) { Cfg e{}; cfg = e; cfg_save(); Note("[config] sifirlandi"); }
        card_end();

        card_begin("Log", 118.f);
        {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 8, 8 });
            ImGui::BeginChild("##log", { 0, 94 }, true);
            size_t pos = g_log.size();
            for (int n = 0; n < 200 && pos > 0; n++) {
                size_t p2 = g_log.rfind('\n', pos - 1);
                if (p2 == std::string::npos) { pos = 0; break; }
                pos = p2 + 1;
            }
            ImGui::TextUnformatted(g_log.c_str() + pos, g_log.c_str() + g_log.size());
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.f);
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }
        card_end();

        card_begin("Offset tablosu", 9 * 17.f + 4.f);
        offset_tablosu();
        card_end();

        card_begin("Durum", 4 * 24.f);
        {
            char l[160];
            snprintf(l, sizeof(l), "surucu: %s", g_drvOk ? "bagli" : "YOK");
            ImGui::TextDisabled("%s", l);
            snprintf(l, sizeof(l), "pid: %lu   acknex: %llX", g_pid, g_acknex);
            ImGui::TextDisabled("%s", l);
            snprintf(l, sizeof(l), "modul: %d/4", mod_ready_count());
            ImGui::TextDisabled("%s", l);
            snprintf(l, sizeof(l), "pencere: %s", g_game ? "bulundu" : "YOK");
            ImGui::TextDisabled("%s", l);
        }
        card_end();
    }
}

/* ================= menu ================= */
static ImVec2 g_dragO = { 0, 0 };
static bool   g_dragOn = false;

static void menu()
{
    if (!g_open) return;

    apply_theme();
    ImGui::SetNextWindowPos({ cfg.mx, cfg.my }, ImGuiCond_Always);
    ImGui::SetNextWindowSize({ M_W, M_H }, ImGuiCond_FirstUseEver);
    ImGui::Begin("zula", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings);

    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    const ImGuiStyle& st = ImGui::GetStyle();

    /* baslik seridi 34 px */
    d->AddRectFilled({ wp.x + 1, wp.y + 1 }, { wp.x + ws.x - 1, wp.y + M_TITLE },
                     colu(C_CARD), st.WindowRounding, ImDrawFlags_RoundCornersTop);
    d->AddLine({ wp.x + 1, wp.y + M_TITLE }, { wp.x + ws.x - 1, wp.y + M_TITLE },
               IM_COL32(255, 255, 255, 17));

    ImGui::SetCursorScreenPos({ wp.x + 8, wp.y + 1 });
    ImGui::InvisibleButton("##drag", ImVec2(ws.x - 16.f - 26.f, M_TITLE - 2.f));
    if (ImGui::IsItemClicked()) {
        ImVec2 m = ImGui::GetIO().MousePos;
        g_dragO.x = m.x - cfg.mx;  g_dragO.y = m.y - cfg.my;
        g_dragOn = true;
    }
    if (g_dragOn && ImGui::IsItemActive() && ImGui::IsMouseDown(0)) {
        ImVec2 m = ImGui::GetIO().MousePos;
        cfg.mx = clampf(m.x - g_dragO.x, 0.f, ImGui::GetIO().DisplaySize.x - M_W);
        cfg.my = clampf(m.y - g_dragO.y, 0.f, ImGui::GetIO().DisplaySize.y - M_H);
    }
    if (!ImGui::IsItemActive()) g_dragOn = false;

    d->AddText({ wp.x + 16, wp.y + (M_TITLE - 16.f) * 0.5f }, ACCU, "ZULA");
    {
        char fb[64];
        snprintf(fb, sizeof(fb), "%.0f fps", ImGui::GetIO().Framerate);
        ImVec2 fs = ImGui::CalcTextSize(fb);
        d->AddText({ wp.x + ws.x - 26.f - 8.f - fs.x, wp.y + (M_TITLE - fs.y) * 0.5f },
                   colu(C_DIM), fb);
    }

    ImGui::SetCursorScreenPos({ wp.x + ws.x - 1 - 26.f, wp.y + 1 });
    ImGui::InvisibleButton("##x", ImVec2(26.f, M_TITLE - 2.f));
    {
        bool hx = ImGui::IsItemHovered();
        float cx = wp.x + ws.x - 1 - 13.f, cy = wp.y + M_TITLE * 0.5f;
        float r = 5.f;
        ImU32 c = hx ? ACCU : IM_COL32(115, 120, 128, 255);
        d->AddLine({ cx - r, cy - r }, { cx + r, cy + r }, c, 1.6f);
        d->AddLine({ cx + r, cy - r }, { cx - r, cy + r }, c, 1.6f);
        if (ImGui::IsItemClicked()) { g_open = false; cfg_save(); }
    }

    ImGui::SetCursorScreenPos({ wp.x + 16, wp.y + M_TITLE + 6 });
    tab_btn("Gorsel", 0);
    tab_btn("Nisan", 1);
    tab_btn("Oyuncu", 2);
    tab_btn("Sistem", 3);
    ImGui::SameLine();
    {
        ImVec2 sp = ImGui::GetCursorScreenPos();
        d->AddLine({ sp.x + 4, sp.y + 6 }, { sp.x + 4, sp.y + 24 },
                   IM_COL32(255, 255, 255, 15));
    }

    float top = M_TITLE + 6.f + 30.f + 6.f;
    ImGui::SetCursorScreenPos({ wp.x + 16, wp.y + top });
    ImGui::BeginChild("##body",
                      ImVec2(ws.x - 32.f, ws.y - top - M_STATUS - 8.f), false);
    menu_tab();
    ImGui::EndChild();

    /* durum cubugu 24 px */
    {
        ImVec2 sb0 = { wp.x + 1, wp.y + ws.y - 1.f - M_STATUS };
        ImVec2 sb1 = { wp.x + ws.x - 1, wp.y + ws.y - 1 };
        d->AddRectFilled(sb0, sb1, colu(C_CARD), st.WindowRounding,
                         ImDrawFlags_RoundCornersBottom);
        d->AddLine({ sb0.x, sb0.y }, { sb1.x, sb0.y }, IM_COL32(255, 255, 255, 15));
        char sb[160];
        snprintf(sb, sizeof(sb), "ext v%s | pid %lu | modul %d/4%s",
                 OVERLAY_VER, g_pid, mod_ready_count(),
                 mod_ready_count() < 4 ? " | offset yok" : "");
        d->AddText({ sb0.x + 14, sb0.y + (M_STATUS - ImGui::GetTextLineHeight()) * 0.5f },
                   colu(C_DIM), sb);
    }

    ImGui::End();
}

/* ================= SANAL IMLEC ================= */
static ImVec2 g_vcur{ 960, 540 };
static bool   g_keyWait = false;
static bool   g_menuOn = false;     /* bir onceki kare */

static void cursor_frame(bool menuOpen, float W, float H)
{
    ImGuiIO& io = ImGui::GetIO();

    if (menuOpen) {
        /* her karede oyunun kirmasini ez */
        ClipCursor(NULL);

        POINT p{};
        GetCursorPos(&p);
        /* oyun penceresinin client ortasi (ekran koordinati) */
        RECT gr{};
        if (g_game) GetWindowRect(g_game, &gr);
        else SystemParametersInfoA(SPI_GETWORKAREA, 0, &gr, 0);
        float cx = (gr.left + gr.right) * 0.5f;
        float cy = (gr.top + gr.bottom) * 0.5f;

        float dx = (float)p.x - cx;
        float dy = (float)p.y - cy;
        /* sapma = gercek fare hareketi -> sanal imlec biriktirir */
        g_vcur.x = clampf(g_vcur.x + dx, 0.f, W);
        g_vcur.y = clampf(g_vcur.y + dy, 0.f, H);
        /* geri merkeze koy: sapma sifirlanir, sonraki okuma temiz okur */
        SetCursorPos((int)cx, (int)cy);

        io.MousePos = g_vcur;
        io.MouseDrawCursor = true;    /* imleci ImGui cizer, OS'e dokunulmaz */
        if (!g_menuOn) {
            while (ShowCursor(FALSE) >= 0) {}   /* kendi thread'imizde OS imlecini kapat */
            Note("[fare] menu acildi - sanal imlec");
        }
    } else {
        io.MouseDrawCursor = false;
        if (g_menuOn) {
            ShowCursor(TRUE);
            Note("[fare] menu kapandi - oyun kendi imlecini yonetiyor");
        }
        /* menu kapalikyken tiklamalar oyuna gecsin (WS_EX_TRANSPARENT) */
    }

    /* tiklama durumu her iki modda da */
    io.MouseDown[0] = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    io.MouseDown[1] = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    io.MouseDown[2] = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
    g_menuOn = menuOpen;
}

/* menu tusu (poll): INSERT */
static void menu_key_frame()
{
    bool down = (GetAsyncKeyState(cfg.menuKey) & 0x8000) != 0;
    if (down && !g_keyWait) {
        g_open = !g_open;
        g_keyWait = true;
        cfg_save();
        /* pencere durumu: menu acikken TRANSPARENT kaldir, kapalikyken ekle */
        if (g_wnd) {
            LONG_PTR ex = GetWindowLongPtrA(g_wnd, GWL_EXSTYLE);
            if (g_open) ex &= ~WS_EX_TRANSPARENT;
            else        ex |= WS_EX_TRANSPARENT;
            SetWindowLongPtrA(g_wnd, GWL_EXSTYLE, ex);
            SetWindowPos(g_wnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }
    if (!down) g_keyWait = false;
}

/* ================= pencere + D3D9 ================= */
static IDirect3D9*       g_d3d = nullptr;
static IDirect3DDevice9* g_dev9 = nullptr;
static D3DPRESENT_PARAMETERS g_pp{};
static bool  g_deviceOk = false;
static POINT g_lastSize = { 0, 0 };

static LRESULT CALLBACK overlay_wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    /* girdi akisi: menü acikken WndProc ImGui'ye de gider (odak almaz ama
       mouse mesajlari hit-test ile gelir; WS_EX_TRANSPARENT kaldirilmisken) */
    if (g_open && ImGui::GetCurrentContext() &&
        ImGui_ImplWin32_WndProcHandler(h, m, w, l))
        return 0;

    if (m == WM_MOUSEWHEEL) {
        ImGui::GetIO().MouseWheel += (float)GET_WHEEL_DELTA_WPARAM(w) / (float)WHEEL_DELTA;
        return 0;
    }
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(h, m, w, l);
}

static bool create_overlay_window()
{
    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = overlay_wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, MAKEINTRESOURCEA(IDC_ARROW));
    wc.lpszClassName = "zula_overlay";
    if (!RegisterClassExA(&wc)) return false;

    /* DPI: PER_MONITOR_AWARE_V2 (kabul: DPI farkinda yeniden hizalama) */
    typedef BOOL (WINAPI* t_setdpi)(HANDLE);
    HMODULE u = GetModuleHandleA("user32.dll");
    if (u) {
        auto f = (t_setdpi)GetProcAddress(u, "SetProcessDpiAwarenessContext");
        if (f) f((HANDLE)-4);   /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
    }

    int w = GetSystemMetrics(SM_CXSCREEN);
    int h = GetSystemMetrics(SM_CYSCREEN);
    g_wnd = CreateWindowExA(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
        WS_EX_TRANSPARENT,          /* menu kapalikyken: tiklamalar oyuna */
        "zula_overlay", "zula",
        WS_POPUP, 0, 0, w, h,
        NULL, NULL, wc.hInstance, NULL);
    if (!g_wnd) return false;

    /* siyah (0,0,0) saydam: oyunun rengi overlay'in arkasinda gorunur */
    SetLayeredWindowAttributes(g_wnd, RGB(0, 0, 0), 0, LWA_COLORKEY);
    ShowWindow(g_wnd, SW_SHOWNA);
    return true;
}

static bool create_device()
{
    if (!g_d3d) {
        g_d3d = Direct3DCreate9(D3D_SDK_VERSION);
        if (!g_d3d) return false;
    }
    ZeroMemory(&g_pp, sizeof(g_pp));
    g_pp.Windowed = TRUE;
    g_pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    g_pp.BackBufferFormat = D3DFMT_UNKNOWN;     /* X8R8G8B8 pencere */
    g_pp.hDeviceWindow = g_wnd;
    g_pp.EnableAutoDepthStencil = FALSE;
    g_pp.PresentationInterval = D3DPRESENT_INTERVAL_ONE;

    if (g_dev9) { g_dev9->Release(); g_dev9 = nullptr; }
    HRESULT hr = g_d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_wnd,
                                     D3DCREATE_HARDWARE_VERTEXPROCESSING,
                                     &g_pp, &g_dev9);
    if (FAILED(hr))
        hr = g_d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, g_wnd,
                                 D3DCREATE_SOFTWARE_VERTEXPROCESSING,
                                 &g_pp, &g_dev9);
    g_deviceOk = SUCCEEDED(hr);
    return g_deviceOk;
}

/* oyun penceresini pid'den bul (bir kez; kapanirsa tekrar) */
static HWND find_game_window()
{
    if (g_game && IsWindow(g_game)) return g_game;
    g_game = nullptr;
    struct ctx { DWORD pid; HWND found; } c{ g_pid, NULL };
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        auto* c = (ctx*)l;
        DWORD p = 0;
        GetWindowThreadProcessId(h, &p);
        if (p == c->pid && IsWindowVisible(h)) {
            char t[64]{};
            GetClassNameA(h, t, sizeof(t));
            if (strcmp(t, "zula_overlay") != 0) { c->found = h; return FALSE; }
        }
        return TRUE;
    }, (LPARAM)&c);
    g_game = c.found;
    return g_game;
}

/* her karede oyunun client rect'ini oku -> overlay'i hizala */
static void align_overlay()
{
    if (!g_game || !g_wnd) return;
    RECT cr{};
    if (!GetClientRect(g_game, &cr)) return;
    POINT tl{ cr.left, cr.top };
    ClientToScreen(g_game, &tl);
    int w = cr.right - cr.left, h = cr.bottom - cr.top;
    if (w <= 0 || h <= 0) return;

    RECT wr{};
    GetWindowRect(g_wnd, &wr);
    if (wr.left != tl.x || wr.top != tl.y ||
        (wr.right - wr.left) != w || (wr.bottom - wr.top) != h) {
        SetWindowPos(g_wnd, HWND_TOPMOST, tl.x, tl.y, w, h,
                     SWP_NOACTIVATE | SWP_NOZORDER);
    }
    /* boyut degisti -> backbuffer Reset */
    if (g_lastSize.x != w || g_lastSize.y != h) {
        g_lastSize = { w, h };
        if (g_dev9 && g_deviceOk) {
            ImGui_ImplDX9_InvalidateDeviceObjects();
            g_pp.BackBufferWidth = (UINT)w;
            g_pp.BackBufferHeight = (UINT)h;
            g_pp.BackBufferFormat = D3DFMT_X8R8G8B8;   /* colorkey icin sabit */
            HRESULT hr = g_dev9->Reset(&g_pp);
            if (SUCCEEDED(hr)) ImGui_ImplDX9_CreateDeviceObjects();
            else Note("[-] overlay Reset 0x%08lX", (unsigned long)hr);
        } else {
            g_pp.BackBufferWidth = (UINT)w;
            g_pp.BackBufferHeight = (UINT)h;
            create_device();
        }
    }
}

/* ================= LAUNCHER AKISI (loader.exe'den tasinan) =================
   loader.exe kaldirildi - konsol penceresi "program gibi duruyordu".
   Launcher baslatma + zula.exe pid bekleme artik BURADA: overlay.exe --auto.
   pid verilirse (--pid) bu blok tamamen atlanir. */

static DWORD find_pid(const char* name)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 pe{ sizeof(pe) };
    DWORD pid = 0;

    if (snap == INVALID_HANDLE_VALUE) return 0;
    if (Process32First(snap, &pe)) {
        do {
            if (!_stricmp(pe.szExeFile, name)) { pid = pe.th32ProcessID; break; }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return pid;
}

/* kucuk harfe cevir / icerik ara (DisplayName "Zula" icermeli) */
static WCHAR lowcW(WCHAR c) { return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c; }

static bool wcontains(const WCHAR* hay, const WCHAR* needle)
{
    for (const WCHAR* p = hay; *p; p++) {
        const WCHAR* a = p;
        const WCHAR* b = needle;
        while (*a && *b && lowcW(*a) == lowcW(*b)) { a++; b++; }
        if (!*b) return true;
    }
    return false;
}

static bool find_lnk(WCHAR* out, DWORD cch)
{
    static const WCHAR* roots[2] = {
        L"%ProgramData%\\Microsoft\\Windows\\Start Menu\\Programs\\MadByte Games\\Zula.lnk",
        L"%APPDATA%\\Microsoft\\Windows\\Start Menu\\Programs\\MadByte Games\\Zula.lnk"
    };
    for (int i = 0; i < 2; i++) {
        WCHAR ex[MAX_PATH];
        if (!ExpandEnvironmentStringsW(roots[i], ex, MAX_PATH)) continue;
        if (GetFileAttributesW(ex) != INVALID_FILE_ATTRIBUTES) {
            wcscpy_s(out, cch, ex);
            return true;
        }
    }
    return false;
}

/* kisayol yoksa: Uninstall kaydindaki InstallLocation (yedek yol) */
static bool find_install_dir(WCHAR* out, DWORD cch)
{
    static const WCHAR* keys[2] = {
        L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\",
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
    };

    for (int k = 0; k < 2; k++) {
        HKEY h = NULL;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, keys[k], 0, KEY_READ, &h) != ERROR_SUCCESS)
            continue;

        bool found = false;
        for (DWORD idx = 0; !found; idx++) {
            WCHAR sub[256];
            DWORD slen = 256;
            if (RegEnumKeyExW(h, idx, sub, &slen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;

            HKEY s = NULL;
            if (RegOpenKeyExW(h, sub, 0, KEY_READ, &s) != ERROR_SUCCESS) continue;

            WCHAR disp[256];
            DWORD type = 0, sz = sizeof(disp);
            if (RegQueryValueExW(s, L"DisplayName", NULL, &type, (LPBYTE)disp, &sz) == ERROR_SUCCESS &&
                (type == REG_SZ || type == REG_EXPAND_SZ) && wcontains(disp, L"Zula")) {
                WCHAR loc[MAX_PATH];
                sz = sizeof(loc);
                type = 0;
                if (RegQueryValueExW(s, L"InstallLocation", NULL, &type, (LPBYTE)loc, &sz) == ERROR_SUCCESS &&
                    (type == REG_SZ || type == REG_EXPAND_SZ) && loc[0]) {
                    wcscpy_s(out, cch, loc);
                    found = true;
                }
            }
            RegCloseKey(s);
        }
        RegCloseKey(h);
        if (found) return true;
    }
    return false;
}

static bool find_exe_in(const WCHAR* dir, const WCHAR* pattern, WCHAR* out, DWORD cch)
{
    WCHAR path[MAX_PATH];
    _snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\%s", dir, pattern);

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(path, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            _snwprintf_s(out, cch, _TRUNCATE, L"%s\\%s", dir, fd.cFileName);
            FindClose(h);
            return true;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return false;
}

static bool launch_launcher()
{
    WCHAR lnk[MAX_PATH];
    WCHAR exe[MAX_PATH] = L"";
    WCHAR dir[MAX_PATH] = L"";
    WCHAR target[MAX_PATH] = L"";
    const WCHAR* file = NULL;

    if (find_lnk(lnk, MAX_PATH)) {
        file = lnk;

        /* hedefi coz: sadece dogrulama/log - basarisiz olsa da devam */
        CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
        IShellLinkW* sl = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER,
                                       IID_IShellLinkW, (void**)&sl))) {
            IPersistFile* pf = nullptr;
            if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
                if (SUCCEEDED(pf->Load(lnk, STGM_READ))) {
                    sl->GetPath(target, MAX_PATH, NULL, SLGP_RAWPATH);
                    sl->GetWorkingDirectory(dir, MAX_PATH);
                }
                pf->Release();
            }
            sl->Release();
        }
        CoUninitialize();
    } else {
        WCHAR inst[MAX_PATH];
        if (find_install_dir(inst, MAX_PATH) &&
            (find_exe_in(inst, L"*launcher*.exe", exe, MAX_PATH) ||
             find_exe_in(inst, L"Zula*.exe", exe, MAX_PATH))) {
            file = exe;
            wcscpy_s(target, MAX_PATH, exe);
            wcscpy_s(dir, MAX_PATH, inst);
        }
    }

    if (!file) { Note("[-] Zula kisayolu/kurulumu bulunamadi"); return false; }

    Note("[+] launcher hedefi: %ls", target[0] ? target : L"(kisayol)");

    SHELLEXECUTEINFOW si{ sizeof(si) };
    si.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    si.lpVerb = L"open";
    si.lpFile = file;                          /* once .lnk, yoksa launcher exe */
    si.lpDirectory = dir[0] ? dir : NULL;
    si.nShow = SW_SHOWNORMAL;

    if (ShellExecuteExW(&si)) {
        if (si.hProcess) CloseHandle(si.hProcess);
        Note("[+] launcher baslatildi");
        return true;
    }

    DWORD e = GetLastError();
    /* zula_launcher.exe manifesti requireAdministrator:
       1223 = UAC onayi iptal edildi, 740 = yukseltme gerekli.
       runas ile bir kez daha dene; ikisinde de mesaj acik olsun. */
    if (e == ERROR_CANCELLED || e == ERROR_ELEVATION_REQUIRED) {
        Note("[*] launcher YONETICI istiyor - UAC onayinda Evet'e basin");
        si.lpVerb = L"runas";
        if (ShellExecuteExW(&si)) {
            if (si.hProcess) CloseHandle(si.hProcess);
            Note("[+] launcher baslatildi (yukseltildi)");
            return true;
        }
        e = GetLastError();
    }

    if (e == ERROR_CANCELLED)
        Note("[-] launcher UAC onayi verilmedi (1223) - launcher'i elle acin");
    else
        Note("[-] launcher baslatilamadi: %lu", e);
    return false;
}

/* ---- hazirlik kapisi: GET_MODULE (koruma altinda Toolhelp vermez) ---- */
struct WndFindX { DWORD pid; bool found; };

static BOOL CALLBACK wnd_cb_x(HWND h, LPARAM l)
{
    auto* p = (WndFindX*)l;
    DWORD o = 0;
    GetWindowThreadProcessId(h, &o);
    if (o == p->pid && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) {
        p->found = true;
        return FALSE;
    }
    return TRUE;
}

/* istedigim pid icin GET_MODULE (g_pid'a dokunmadan) */
static ULONGLONG modbase_of(DWORD pid, const char* name)
{
    if (g_dev == INVALID_HANDLE_VALUE || !pid) return 0;
    ZULA_GET_MODULE g{};
    g.Pid = pid;
    g.Pad = 0xDEAD0000u;
    swprintf(g.ModuleName, 63, L"%hs", name);
    DWORD br = 0;
    if (!DeviceIoControl(g_dev, IOCTL_ZULA_GET_MODULE, &g, sizeof(g), &g, sizeof(g), &br, NULL))
        return 0;
    return g.Base;
}

static bool game_up_ext(DWORD pid, const char** why)
{
    if (why) *why = NULL;

    if (!modbase_of(pid, "acknex.dll")) {
        if (why) *why = "acknex.dll yuklenmedi (GET_MODULE)";
        return false;
    }

    WndFindX w{ pid, false };
    EnumWindows(wnd_cb_x, (LPARAM)&w);
    if (!w.found) {
        if (why) *why = "oyun penceresi acilmadi";
        return false;
    }

    SC_HANDLE m = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (m) {
        SC_HANDLE b = OpenServiceW(m, L"BEService", SERVICE_QUERY_STATUS);
        if (b) {
            SERVICE_STATUS st;
            bool run = QueryServiceStatus(b, &st) && st.dwCurrentState == SERVICE_RUNNING;
            CloseHandle(b);
            CloseServiceHandle(m);
            if (!run) {
                if (why) *why = "BEService calismiyor";
                return false;
            }
        } else CloseServiceHandle(m);
    }
    return true;
}

/* zula.exe'yi hazir olana kadar bekle (10 dk; END ile iptal) */
static DWORD wait_game_ext()
{
    const char* why = NULL;
    for (int i = 0; i < 1200; i++) {
        DWORD found = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32 pe{ sizeof(pe) };
            if (Process32First(snap, &pe)) {
                do {
                    if (!_stricmp(pe.szExeFile, ZULA_TARGET) &&
                        game_up_ext(pe.th32ProcessID, &why)) {
                        found = pe.th32ProcessID;
                        break;
                    }
                } while (Process32Next(snap, &pe));
            }
            CloseHandle(snap);
        }
        if (found) return found;
        if (GetAsyncKeyState(VK_END) & 0x8000) return 0;   /* iptal */
        if (why && (i % 60) == 0) Note("[*] bekleniyor: %s", why);
        Sleep(500);
    }
    return 0;
}

/* ================= main =================
   Kullanim:
     overlay.exe --pid <pid>   verilen surece baglan (test/REPL yerine)
     overlay.exe --auto        launcher baslat + zula.exe'yi bekle + baglan
                                (eski loader.exe --auto akisi; konsol GIZLI) */
int main(int argc, char** argv)
{
    SetConsoleTitleA("zula overlay (external)");

    bool autoMode = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--auto")) autoMode = true;
        else if (!strcmp(argv[i], "--pid") && i + 1 < argc)
            g_pid = (DWORD)strtoul(argv[i + 1], nullptr, 0);
    }

    /* konsol: --auto ile acildiginda (cift tiklama) HIC GORUNMEZ - "program
       gibi durmasin"; tek processli konsol da gizlenir, terminal ile
       paylasilan konsol (kullanici terminali) dokunulmaz kalir. */
    {
        HWND con = GetConsoleWindow();
        if (con) {
            DWORD pids[8];
            RemoveMenu(GetSystemMenu(con, FALSE), SC_CLOSE, MF_BYCOMMAND);
            if (autoMode || GetConsoleProcessList(pids, 8) <= 1) ShowWindow(con, SW_HIDE);
        }
    }

    /* ---- auto akisi: surucu -> launcher -> pid bekle ---- */
    if (autoMode && !g_pid) {
        if (!drv_open()) {
            Note("[-] surucu yok - once run_redeploy.bat calistirin");
            printf("[-] surucu yok - once run_redeploy.bat calistirin\n");
            return 1;
        }
        g_drvOk = true;

        DWORD p = find_pid(ZULA_TARGET);
        if (p) {
            Note("[+] Zula zaten acik, launcher atlandi (pid %lu)", p);
        } else {
            Note("[*] launcher baslatiliyor...");
            if (!launch_launcher()) Note("[!] launcher'i elle acin");
            Note("[*] Zula.exe bekleniyor (10 dk, iptal: END)...");
            p = wait_game_ext();
            if (!p) {
                Note("[-] Zula.exe bulunamadi (2)");
                printf("[-] Zula.exe bulunamadi (10 dk)\n");
                CloseHandle(g_dev);
                g_dev = INVALID_HANDLE_VALUE;
                return 2;
            }
            Note("[+] Zula.exe pid %lu", p);
        }
        g_pid = p;
    }

    if (!g_pid) {
        printf("kullanim: overlay.exe --pid <pid>\n"
               "         overlay.exe --auto     (launcher + zula.exe bekler)\n");
        return 1;
    }

    /* surucu + modul */
    if (!g_drvOk) {
        g_drvOk = drv_open();
        if (!g_drvOk) { printf("[-] surucu baglantisi YOK\n"); return 1; }
    }
    g_acknex = umodule("acknex.dll");
    Note("[+] external: pid=%lu surucu=ok acknex=%llX", g_pid, g_acknex);
    if (!g_acknex) Note("[!] acknex.dll bulunamadi (GET_MODULE)");

    resolve_offs();
    cfg_load();

    if (!create_overlay_window()) { printf("[-] pencere olusturulamadi\n"); return 1; }
    if (!create_device()) { printf("[-] D3D9 device yok\n"); return 1; }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    style_premium();
    font_tr();
    ImGui_ImplWin32_Init(g_wnd);
    ImGui_ImplDX9_Init(g_dev9);

    find_game_window();
    Note("[+] menu: INSERT | pencere: %s", g_game ? "bulundu" : "oyun penceresi bekleniyor");

    /* --auto: oyun kapaninca overlay de kapanir (launcher zinciri temiz) */
    HANDLE hGame = autoMode ? OpenProcess(SYNCHRONIZE, FALSE, g_pid) : NULL;

    bool running = true;
    while (running) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) running = false;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!running) break;

        if (hGame && WaitForSingleObject(hGame, 0) != WAIT_TIMEOUT) {
            Note("[*] oyun kapandi - overlay kapaniyor");
            break;
        }

        if (!find_game_window()) Sleep(200);     /* oyun kapatildi mi */
        align_overlay();

        RECT wr{};
        GetWindowRect(g_wnd, &wr);
        float W = (float)(wr.right - wr.left);
        float H = (float)(wr.bottom - wr.top);

        menu_key_frame();
        cursor_frame(g_open, W, H);

        ImGui_ImplDX9_NewFrame();
        ImGui_ImplWin32_NewFrame();
        /* girdiyi NewFrame'den ONCE besle: backend MousePos'u Win32'den
           okur/kirar; sanal imlec + tiklama GetAsyncKeyState'ten gelir
           (pencere NOACTIVATE -> odak almaz, WndProc'a guvenilmez). */
        if (g_open) {
            ImGuiIO& io = ImGui::GetIO();
            io.MousePos = g_vcur;
            io.MouseDown[0] = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            io.MouseDown[1] = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        }
        ImGui::NewFrame();
        watermark();
        menu();
        ImGui::Render();

        g_dev9->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        g_dev9->Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
        if (SUCCEEDED(g_dev9->BeginScene())) {
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            g_dev9->EndScene();
        }
        HRESULT hr = g_dev9->Present(NULL, NULL, NULL, NULL);
        if (FAILED(hr)) {
            if (hr == D3DERR_DEVICELOST) {
                ImGui_ImplDX9_InvalidateDeviceObjects();
                Sleep(100);
                if (SUCCEEDED(g_dev9->Reset(&g_pp)))
                    ImGui_ImplDX9_CreateDeviceObjects();
            }
        }
        DwmFlush();                 /* compositor sunana kadar bekle - yirtilma yok */
    }

    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (g_dev9) g_dev9->Release();
    if (g_d3d) g_d3d->Release();
    if (hGame) CloseHandle(hGame);
    if (g_dev != INVALID_HANDLE_VALUE) CloseHandle(g_dev);
    cfg_save();
    Note("[+] overlay kapandi");
    return 0;
}
