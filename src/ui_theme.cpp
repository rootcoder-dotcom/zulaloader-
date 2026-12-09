#include "ui_theme.h"
#include <cstdio>

/* ============ ZULA UI v1 - tokenlar ============ */
namespace ui {

float S = 1.f;
float A = 1.f;

float px(float n) { return n * S; }

namespace col {
const ImVec4 bg         = { 11/255.f, 11/255.f, 14/255.f, 0.99f };  /* #0B0B0E %99 */
const ImVec4 rail       = { 16/255.f, 16/255.f, 19/255.f, 1.00f };  /* #101013 */
const ImVec4 card       = { 22/255.f, 22/255.f, 26/255.f, 1.00f };  /* #16161A */
const ImVec4 sunken     = { 30/255.f, 30/255.f, 36/255.f, 1.00f };  /* #1E1E24 */
const ImVec4 hover      = { 38/255.f, 38/255.f, 46/255.f, 1.00f };  /* #26262E */
const ImVec4 border     = { 1.f, 1.f, 1.f, 0.06f };                 /* beyaz %6 */
const ImVec4 highlight  = { 1.f, 1.f, 1.f, 0.04f };                 /* beyaz %4 */
const ImVec4 text       = { 237/255.f, 237/255.f, 240/255.f, 1.f }; /* #EDEDF0 */
const ImVec4 label      = { 201/255.f, 201/255.f, 210/255.f, 1.f }; /* #C9C9D2 */
const ImVec4 muted      = { 122/255.f, 122/255.f, 133/255.f, 1.f }; /* #7A7A85 */
const ImVec4 accent     = { 139/255.f,  92/255.f, 246/255.f, 1.f }; /* #8B5CF6 */
const ImVec4 accentSoft = { 139/255.f,  92/255.f, 246/255.f, 0.16f };
const ImVec4 accentHi   = { 164/255.f, 123/255.f, 255/255.f, 1.f }; /* #A47BFF */
const ImVec4 ok         = {  74/255.f, 222/255.f, 128/255.f, 1.f }; /* #4ADE80 */
const ImVec4 warn       = { 251/255.f, 191/255.f,  36/255.f, 1.f }; /* #FBBF24 */
/* spec disi ama zorunlu gorsel durumlar - hepsi token (denetim madde 9) */
const ImVec4 clear      = { 0.f, 0.f, 0.f, 0.f };                    /* saydam */
const ImVec4 scroll     = { 1.f, 1.f, 1.f, 0.14f };                  /* beyaz %14 */
const ImVec4 scrollH    = { 1.f, 1.f, 1.f, 0.24f };                  /* beyaz %24 */
const ImVec4 dim        = { 0.f, 0.f, 0.f, 0.55f };                  /* modal karartma */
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
    return IM_COL32((int)(c.x * 255.f), (int)(c.y * 255.f),
                    (int)(c.z * 255.f), (int)(a * 255.f));
}

ImU32 u32a(const ImVec4& c, float m)
{
    float a = c.w * A * m;
    if (a < 0.f) a = 0.f; else if (a > 1.f) a = 1.f;
    return IM_COL32((int)(c.x * 255.f), (int)(c.y * 255.f),
                    (int)(c.z * 255.f), (int)(a * 255.f));
}

/* ============ font ============
   Tek aile (segoeui), Turkce glif araligi bu ImGui'de
   GetGlyphRangesTurkish() YOK -> ozel aralik.
   Fallback: segoeuib yoksa duz, ikisi de yoksa varsayilan (cokmez). */
static const ImWchar k_tr[] = {
    0x0020, 0x00FF,   /* Basic Latin + Latin-1 Supplement (Turkce o,u,c,I) */
    0x0100, 0x017F,   /* Latin Extended-A (Turkce g, I noktali, s alttildi) */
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

static void set_colors()
{
    ImVec4* c = ImGui::GetStyle().Colors;
    c[ImGuiCol_Text]             = col::text;
    c[ImGuiCol_TextDisabled]     = col::muted;
    c[ImGuiCol_WindowBg]         = col::bg;
    c[ImGuiCol_ChildBg]          = { col::bg.x, col::bg.y, col::bg.z, 0.f };
    c[ImGuiCol_PopupBg]          = col::card;
    c[ImGuiCol_Border]           = col::border;
    c[ImGuiCol_FrameBg]          = col::sunken;
    c[ImGuiCol_FrameBgHovered]   = col::hover;
    c[ImGuiCol_FrameBgActive]    = col::hover;
    c[ImGuiCol_Button]           = col::sunken;
    c[ImGuiCol_ButtonHovered]    = col::hover;
    c[ImGuiCol_ButtonActive]     = col::accentSoft;
    c[ImGuiCol_Header]           = col::accentSoft;
    c[ImGuiCol_HeaderHovered]    = col::hover;
    c[ImGuiCol_HeaderActive]     = col::accentSoft;
    c[ImGuiCol_CheckMark]        = col::accent;
    c[ImGuiCol_SliderGrab]       = col::accent;
    c[ImGuiCol_SliderGrabActive] = col::accentHi;
    c[ImGuiCol_Separator]        = col::border;
    c[ImGuiCol_ScrollbarBg]      = { col::rail.x, col::rail.y, col::rail.z, 0.f };
    c[ImGuiCol_ScrollbarGrab]    = { col::text.x, col::text.y, col::text.z, 0.14f };
    c[ImGuiCol_ScrollbarGrabHovered] = { col::text.x, col::text.y, col::text.z, 0.24f };
    c[ImGuiCol_ScrollbarGrabActive]  = { col::accent.x, col::accent.y, col::accent.z, 0.5f };
    c[ImGuiCol_ResizeGrip]       = { col::bg.x, col::bg.y, col::bg.z, 0.f };
    c[ImGuiCol_TitleBg]          = col::bg;
    c[ImGuiCol_TitleBgActive]    = col::bg;
    c[ImGuiCol_MenuBarBg]        = col::rail;
    c[ImGuiCol_ModalWindowDimBg] = { col::bg.x, col::bg.y, col::bg.z, 0.55f };
    c[ImGuiCol_PlotHistogram]    = col::accent;
    c[ImGuiCol_DragDropTarget]   = col::accent;
    /* NavEnableKeyboard acik: ImGui'nin varsayilan odak imleci mavi
       (imgui_draw.cpp StyleColorsDark: 0.26,0.59,0.98,1) - "varsayilan
       ImGui gorunmez" kabulunu ihlal eder + bizim col::text halkamizla
       cift cizim olur. Saydam yapildi; halkayi biz ciziyoruz. */
    c[ImGuiCol_NavCursor]        = col::clear;
    /* tab (1.93: TabActive -> TabSelected) */
    c[ImGuiCol_Tab]               = col::sunken;
    c[ImGuiCol_TabHovered]        = col::hover;
    c[ImGuiCol_TabSelected]       = col::accentSoft;
    c[ImGuiCol_TabSelectedOverline] = col::accent;
    c[ImGuiCol_TabDimmed]         = col::rail;
    c[ImGuiCol_TabDimmedSelected] = col::sunken;
}

void ui_init()
{
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;      /* imgui.ini oyunun CWD'sine YAZILMAZ */
    /* Tab/ok tuslari odak tassin (spec: odak durumu). NavCursor rengi
       set_colors() icinde col::clear (bizim halkamiz gorunur). */
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    const bool hasReg = font_exists("segoeui.ttf");
    const bool hasBld = font_exists("segoeuib.ttf");
    if (!hasReg)
        Note("[-] [imgui] segoeui.ttf yok - varsayilan font (Turkce bozuk gorunebilir)");
    if (!hasBld)
        Note("[-] [imgui] segoeuib.ttf yok - bold yerine duz agirlik");

    /* Fonts[0] = varsayilan: her zaman bir sey eklenir (kabul: cokmez) */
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

    Note("[imgui] font hazir (segoeui 20/14/13/11, 2 agirlik)");

    /* sabit olcek disi stil */
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding     = { 0, 0 };
    s.FramePadding      = { 0, 0 };
    s.ItemSpacing       = { 0, 0 };
    s.ItemInnerSpacing  = { 0, 0 };
    s.FrameBorderSize   = 0.f;
    s.ChildBorderSize   = 0.f;
    /* PopupBorderSize/ScrollbarSize frame_style'a tasinadi (px() ile) */
    s.SelectableTextAlign = { 0.f, 0.5f };
    s.HoverDelayNormal  = 0.4f;      /* tooltip 400 ms */
    s.FontScaleDpi      = 1.f;

    set_colors();
}

/* her karede: olcek + olcekle bagimli stil */
void frame_style()
{
    float sh = ImGui::GetIO().DisplaySize.y;
    if (sh < 1.f) sh = 1080.f;
    float v = (float)(int)((sh / 1080.f) + 0.5f);   /* round */
    if (v < 0.85f) v = 0.85f;
    if (v > 1.5f)  v = 1.5f;
    S = v;

    ImGuiStyle& s = ImGui::GetStyle();
    s.FontScaleMain   = S;
    s.WindowRounding  = px(14);
    s.ChildRounding   = px(12);
    s.FrameRounding   = px(6);
    s.GrabRounding    = px(4);       /* 4-izgara yuvarlak (spec disi olcum -> en yakin adim) */
    s.ScrollbarRounding = px(4);     /* 4-izgara yuvarlak */
    s.PopupRounding   = px(12);      /* popup = kart yuvarlagi */
    s.WindowBorderSize = px(1);
    s.PopupBorderSize  = px(1);
    s.ScrollbarSize    = px(6);
}

} /* namespace ui */
