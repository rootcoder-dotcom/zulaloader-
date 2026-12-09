#pragma once
/* ZULA UI v1 - sarmalayici kontroller.
   Kural: varsayilan ImGui::Checkbox/SliderFloat/Combo/Button YOK.
   Hepsi buradan, bool dondurur, PushID kullanir. */

#include "ui_theme.h"

namespace ui {

/* ---- ikonlar (ui_icons.cpp) - vektör cizim, emoji yok ---- */
enum Icon {
    IC_NONE = 0,
    IC_CROSS,      /* nisan / aimbot */
    IC_BOX,        /* esp */
    IC_TARGET,     /* hedef */
    IC_PERSON,     /* oyuncu */
    IC_BOLT,       /* hiz */
    IC_PIN,        /* pozisyon */
    IC_LIST,       /* menu */
    IC_DISK,       /* config */
    IC_LINES,      /* log */
    IC_TABLE,      /* offset tablosu */
    IC_BULLET,     /* silah */
    IC_PEN,        /* cizim */
    IC_DOTS,       /* ... butonu */
    IC_STAR,       /* kullanici karti */
    IC_GEAR,       /* Sistem sayfasi */
    IC_LOGO,       /* Z isareti */
};
void icon(Icon id, ImVec2 c, float sz, ImU32 col, float th);

/* ---- olculer (px() ile olceklenmis) ---- */
float row_h();      /* toggle/keybind/combo satiri: 32 */
float srow_h();     /* slider satiri: 44 */
float gap_row();    /* satir arasi: 4 */
float card_h(std::initializer_list<float> rows);

/* ---- kart ---- */
void card_begin(const char* id, const char* title, Icon ico,
                float x, float y, float w, float h, bool disabled = false);
void card_end();

/* ---- kontroller (degisiklikte true) ---- */
bool toggle(const char* id, const char* label, bool* v, bool disabled = false);
bool keybind(const char* id, const char* label, int* key, bool disabled = false);
bool combo(const char* id, const char* label, int* v,
           const char* const* items, int n, bool disabled = false);
bool slider(const char* id, const char* label, float* v, float mn, float mx,
            const char* fmt, bool disabled = false);
bool button(const char* id, const char* label, bool primary, float w,
            float dx = 0.f, bool disabled = false);
void info_row(const char* k, const char* v, const ImVec4& vc); /* 32'lik bilgi satiri */
void row_next();          /* buton satiri: g_rowY'yi 32+4 ilerletir */
void widget_reset();      /* menu kapaninca animasyon durumunu sifirla */
void keybind_cancel();    /* menu kapaninca tus yakalamayi birakir */

/* ---- ray / baslik / yardim ---- */
bool nav_item(const char* id, const char* label, Icon ico, bool active);
void section_label(const char* text);        /* 11sb muted + 1.4px aralik */
void tip(const char* text);                  /* 400 ms gecikmeli tooltip */

/* ---- metin yardimcilari ---- */
ImVec2 tsize(ImFont* f, float base, const char* s);
void text_at(ImVec2 p, ImFont* f, float base, const ImVec4& c,
             const char* s, float alpha = 1.f);
void textn_at(ImVec2 p, ImFont* f, float base, const ImVec4& c,
              const char* s, size_t n, float alpha = 1.f);

/* sayfa duzeni: 2 esit sutun, arada 16 */
struct Cols {
    float x[2], w, y[2];
    void begin(float x0, float y0, float totalW);
    void advance(int c, float h);   /* h + 16 */
};
}
