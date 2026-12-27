#pragma once
/* ZULA UI T1 - bilesenler (7): nav, kart, satir, slider, segment,
   durum cubugu, arama alani. Varsayilan ImGui kontrolleri kullanilmaz. */

#include "ui_theme.h"
#include <cstddef>

namespace ui {

/* ---- ikonlar (ui_icons.cpp) - vektor cizim ---- */
enum Icon {
    IC_NONE = 0,
    IC_CROSS,
    IC_BOX,
    IC_TARGET,
    IC_PERSON,
    IC_BOLT,
    IC_PIN,
    IC_LIST,
    IC_DISK,
    IC_LINES,
    IC_TABLE,
    IC_BULLET,
    IC_PEN,
    IC_DOTS,
    IC_STAR,
    IC_GEAR,
    IC_LOGO,
    IC_BULL,
};
void icon(Icon id, ImVec2 c, float sz, ImU32 col, float th);

/* ---- olculer (px() = S olcegi; temel degerler 4-izgara) ---- */
float row_h();      /* 34 */
float gap_row();    /* 4 */
float card_h(std::initializer_list<float> rows);

/* ---- kart: panel baslik + card govde, radius 12, pad 16 ---- */
void card_begin(const char* id, const char* title, const char* subtitle,
                Icon ico, float x, float y, float w, float h,
                const char* badge = nullptr,
                const ImVec4& badgeCol = col::ok, bool disabled = false);
void card_end();
void card_inner(float* x, float* y, float* w);

/* ---- satir kontrolleri (degisiklikte true, satiri ilerletir) ---- */
bool toggle(const char* id, const char* label, bool* v,
            const char* desc = nullptr, bool disabled = false);
bool keybind(const char* id, const char* label, int* key,
             const char* desc = nullptr, bool disabled = false);
bool combo(const char* id, const char* label, int* v,
           const char* const* items, int n,
           const char* desc = nullptr, bool disabled = false);
bool slider(const char* id, const char* label, float* v, float mn, float mx,
            const char* fmt, const char* desc = nullptr,
            float step = 0.f, bool disabled = false);
bool segment(const char* id, const char* label, int* v,
             const char* const* items, int n,
             const char* desc = nullptr, bool disabled = false);
bool button(const char* id, const char* label, bool primary, float w,
            float dx = 0.f, bool disabled = false);
void info_row(const char* k, const char* v, const ImVec4& vc);
void color_row(const char* label, const char* desc, const ImVec4& c);
bool color_pick(const char* id, const char* label, int* v,
                const char* desc = nullptr);
bool color_edit3(const char* id, const char* label, float col[3],
                 const char* desc = nullptr);
void logo_block(float x, float y, float w);
void row_next();
void row_set(float y);
void col_set(float x);
void widget_reset();
void keybind_cancel();

/* ---- ray / navigasyon / arama ---- */
bool nav_item(const char* id, const char* label, Icon ico, bool active);
bool search_field(const char* id, char* buf, size_t n, float w);
void section_label(const char* text);
void tip(const char* text);
void status_bar(float x, float y, float w, float h,
                float fps, float hookMs, int nodes, int drawn);

/* ---- metin yardimcilari ---- */
ImVec2 tsize(ImFont* f, float base, const char* s);
void text_at(ImVec2 p, ImFont* f, float base, const ImVec4& c,
             const char* s, float alpha = 1.f);
void textn_at(ImVec2 p, ImFont* f, float base, const ImVec4& c,
              const char* s, size_t n, float alpha = 1.f);

/* ---- 2 esit sutun, arada 12 ---- */
struct Cols {
    float x[2], w, y[2];
    void begin(float x0, float y0, float totalW);
    void advance(int c, float h);
};

} /* namespace ui */
