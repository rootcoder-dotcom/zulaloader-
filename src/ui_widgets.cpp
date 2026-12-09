#include "ui_widgets.h"
#include <map>
#include <cstdio>
#include <cstring>
#include <string>

/* ============ ZULA UI v1 - sarmalayicilar ============
   Kural: varsayilan ImGui::Checkbox/SliderFloat/Combo/Button YOK.
   Hepsi buradan cizilir, bool dondurur, PushID kullanir. */

namespace ui {

/* ---- yerel yardimcilar ---- */
static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static ImVec4 lerpc(const ImVec4& a, const ImVec4& b, float t)
{
    return { lerpf(a.x, b.x, t), lerpf(a.y, b.y, t),
             lerpf(a.z, b.z, t), lerpf(a.w, b.w, t) };
}
static float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

/* easeOutCubic: t -> 1-(1-t)^3 */
static float ease_out(float t) { t = clamp01(t); float u = 1.f - t; return 1.f - u * u * u; }

/* kare bazli degil, DeltaTime/GetTime tabanli (sabit kare yok) */
struct Anim { float v[3]; };
static std::map<ImGuiID, Anim> g_anim;

static float step(Anim& a, int i, bool target, float dur)
{
    if (dur < 0.001f) dur = 0.001f;
    float dt = ImGui::GetIO().DeltaTime;
    float k = dt / dur;
    if (target) { a.v[i] += k; if (a.v[i] > 1.f) a.v[i] = 1.f; }
    else        { a.v[i] -= k; if (a.v[i] < 0.f) a.v[i] = 0.f; }
    return ease_out(a.v[i]);
}

/* ---- metin ---- */
ImVec2 tsize(ImFont* f, float base, const char* s)
{
    if (!f) f = ImGui::GetFont();
    ImGui::PushFont(f, base);
    ImVec2 r = ImGui::CalcTextSize(s ? s : "");
    ImGui::PopFont();
    return r;
}

void textn_at(ImVec2 p, ImFont* f, float base, const ImVec4& c,
              const char* s, size_t n, float alpha)
{
    if (!s || !n) return;
    ImGui::SetCursorScreenPos(p);
    if (f) ImGui::PushFont(f, base);
    ImGui::PushStyleColor(ImGuiCol_Text, u32a(c, alpha));
    ImGui::TextUnformatted(s, s + n);
    ImGui::PopStyleColor();
    if (f) ImGui::PopFont();
}

void text_at(ImVec2 p, ImFont* f, float base, const ImVec4& c,
             const char* s, float alpha)
{
    if (!s || !*s) return;
    textn_at(p, f, base, c, s, strlen(s), alpha);
}

/* ---- olculer ---- */
float row_h()   { return px(32); }
float srow_h()  { return px(44); }
float gap_row() { return px(4); }

float card_h(std::initializer_list<float> rows)
{
    float content = 0.f;
    bool first = true;
    for (float r : rows) {
        if (!first) content += px(4);
        content += r;
        first = false;
    }
    /* 1 kenarlik + 12 ust pad + 32 baslik + 1 ayirici + 8 + icerik + 12 alt pad + 1 */
    return px(1 + 12 + 32 + 1 + 8) + content + px(12 + 1);
}

/* ---- kart durumu (satirlar buradan ilerler) ---- */
static float g_cx = 0.f, g_cw = 0.f, g_rowY = 0.f;
static float g_cardX = 0.f, g_cardY = 0.f, g_cardW = 0.f, g_cardH = 0.f;

void row_next() { g_rowY += row_h() + gap_row(); }

void widget_reset()
{
    g_anim.clear();
}

void card_begin(const char* id, const char* title, Icon ico,
                float x, float y, float w, float h, bool disabled)
{
    ImGui::PushID(id);
    g_cardX = x; g_cardY = y; g_cardW = w; g_cardH = h;

    ImDrawList* d = ImGui::GetWindowDrawList();
    const float bd = px(1), r = px(12);

    d->AddRectFilled({ x, y }, { x + w, y + h }, u32(col::card), r);
    d->AddRect({ x, y }, { x + w, y + h }, u32(col::border), r, 0, bd);

    const float ix = x + bd + px(12);
    const float iw = w - 2.f * (bd + px(12));
    const float ty = y + bd + px(12);

    /* baslik satiri 32: ikon (accent) + baslik 14sb
       dikey ortalama: ImGui kutusu = font boyutu (imgui_draw.cpp:7210
       line_height=size); ty+px(6) basligi 3px yukari kaciriyordu */
    const float isz = px(14);
    icon(ico, { ix + isz * 0.5f, ty + px(16) }, isz,
         u32a(disabled ? col::muted : col::accent, disabled ? 0.4f : 1.f),
         px(1.5f));
    text_at({ ix + isz + px(12),
              ty + (px(32) - tsize(f14b, 14, title).y) * 0.5f },
            f14b, 14,
            disabled ? col::muted : col::text, title, disabled ? 0.4f : 1.f);

    /* ayirici 1px + 8 bosluk */
    const float sy = ty + px(32);
    d->AddLine({ ix, sy }, { ix + iw, sy }, u32(col::border), bd);

    g_cx = ix;
    g_cw = iw;
    g_rowY = sy + bd + px(8);
}

void card_end()
{
    /* kaydirma icin icerik boyutunu ImGui'a bildir */
    ImGui::SetCursorScreenPos({ g_cardX, g_cardY + g_cardH - px(1) });
    ImGui::Dummy({ g_cardW, px(1) });
    ImGui::PopID();
}

/* ---- toggle 40x22 r11 ---- */
bool toggle(const char* id, const char* label, bool* v, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = px(32);
    const float W = px(40), H = px(22), R = px(11);
    const float x = g_cx, y = g_rowY;

    const float tx = x + g_cw - W;
    const float ty = y + (rowH - H) * 0.5f;

    /* etiket dikey ortala: px(13) yerine gercek kutu (4K yuvarlama sapmasi) */
    text_at({ x, y + (rowH - tsize(f13, 13, label).y) * 0.5f }, f13, 13,
            disabled ? col::muted : col::label, label, disabled ? 0.4f : 1.f);

    if (disabled) {
        const char* s = "offset yok";
        ImVec2 sz = tsize(f13, 13, s);
        text_at({ tx - px(8) - sz.x, y + (rowH - sz.y) * 0.5f },
                f13, 13, col::muted, s, 0.4f);
    }

    /* tiklama kutusu min 24x24 (cizilen toggle 22 - spec degeri korunur) */
    const float hitH = px(24);
    ImGui::SetCursorScreenPos({ tx, ty - (hitH - H) * 0.5f });
    ImGui::InvisibleButton("##b", { W, hitH });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool act = ImGui::IsItemActive() && ImGui::IsMouseDown(0);
    const bool focused = ImGui::IsItemFocused() && !disabled;
    if (hov || focused) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (!disabled && ImGui::IsItemClicked()) { *v = !*v; changed = true; }

    Anim& an = g_anim[ImGui::GetID("##b")];
    const float t  = step(an, 0, *v, 0.18f);          /* 180 ms */
    const float ht = step(an, 1, hov || focused, 0.12f); /* 120 ms */

    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec4 bg = lerpc(lerpc(col::sunken, col::hover, ht), col::accent, t);
    d->AddRectFilled({ tx, ty }, { tx + W, ty + H },
                     u32a(bg, disabled ? 0.4f : 1.f), R);
    if (act) d->AddRect({ tx, ty }, { tx + W, ty + H }, u32(col::accentHi), R, 0, px(2));
    else if (focused) d->AddRect({ tx, ty }, { tx + W, ty + H }, u32(col::text), R, 0, px(1));

    /* tutamac: col::text (beyaz degil - denetim madde 6/9) */
    const float knob = lerpf(px(16), px(18), act ? 1.f : 0.f);
    const float inset = (H - knob) * 0.5f;
    const float kx = lerpf(tx + inset, tx + W - inset - knob, t);
    d->AddCircleFilled({ kx + knob * 0.5f, ty + H * 0.5f }, knob * 0.5f,
                       u32a(col::text, disabled ? 0.4f : 1.f), 24);

    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

/* ---- tus adi ---- */
static std::string key_name(int k)
{
    if (k <= 0 || k > 255) return "None";
    switch (k) {
    case VK_LBUTTON:  return "Mouse 1";
    case VK_RBUTTON:  return "Mouse 2";
    case VK_MBUTTON:  return "Mouse 3";
    case VK_XBUTTON1: return "Mouse 4";
    case VK_XBUTTON2: return "Mouse 5";
    default: break;
    }
    UINT sc = MapVirtualKeyA((UINT)k, MAPVK_VK_TO_VSC);
    LONG lp = ((LONG)sc) << 16;
    switch (k) {
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
    case VK_PRIOR:  case VK_NEXT:   case VK_LEFT:  case VK_RIGHT:
    case VK_UP:     case VK_DOWN:   case VK_DIVIDE:
    case VK_RCONTROL: case VK_RMENU:
        lp |= 0x01000000L;
        break;
    default: break;
    }
    char b[64] = {};
    if (GetKeyNameTextA(lp, b, (int)sizeof(b)) > 0 && b[0]) return b;
    snprintf(b, sizeof(b), "0x%02X", k);
    return b;
}

/* tek yakalama oturumu (tum keybind'ler arasinda ortak) */
static int* g_cap = nullptr;
static DWORD g_capT0 = 0;

void keybind_cancel() { g_cap = nullptr; }

/* ---- keybind 140x26 r6 ---- */
bool keybind(const char* id, const char* label, int* key, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = px(32);
    const float W = px(140), H = px(26), R = px(6);
    const float x = g_cx, y = g_rowY;

    text_at({ x, y + (rowH - tsize(f13, 13, label).y) * 0.5f }, f13, 13,
            disabled ? col::muted : col::label, label, disabled ? 0.4f : 1.f);

    const float tx = x + g_cw - W;
    const float ty = y + (rowH - H) * 0.5f;

    if (disabled) {
        const char* s = "offset yok";
        ImVec2 sz = tsize(f13, 13, s);
        text_at({ tx - px(8) - sz.x, y + (rowH - sz.y) * 0.5f },
                f13, 13, col::muted, s, 0.4f);
    }

    ImGui::SetCursorScreenPos({ tx, ty });
    ImGui::InvisibleButton("##k", { W, H });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool clicked = !disabled && ImGui::IsItemClicked();
    const bool focused = ImGui::IsItemFocused() && !disabled;
    if (hov || focused) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    if (g_cap == key && clicked) g_cap = nullptr;      /* tekrar tikla: iptal */
    else if (clicked) { g_cap = key; g_capT0 = GetTickCount(); }

    const bool cap = (g_cap == key) && !disabled;
    if (cap && (GetTickCount() - g_capT0 > 150) && !ImGui::IsMouseDown(0)) {
        for (int k = 1; k < 256; k++) {
            if (k == VK_ESCAPE) continue;             /* ESC menuyu kapatir */
            if (GetAsyncKeyState(k) & 0x8000) {
                *key = k;
                g_cap = nullptr;
                changed = true;
                cfg_save();                           /* eski davranis */
                break;
            }
        }
    }

    Anim& an = g_anim[ImGui::GetID("##k")];
    const float ht = step(an, 0, hov || focused || cap, 0.12f);

    ImDrawList* d = ImGui::GetWindowDrawList();
    ImVec4 bg = lerpc(col::sunken, col::hover, ht);
    d->AddRectFilled({ tx, ty }, { tx + W, ty + H },
                     u32a(bg, disabled ? 0.4f : 1.f), R);
    if (cap)
        d->AddRect({ tx, ty }, { tx + W, ty + H },
                   u32a(col::accent, 1.f), R, 0, px(1));
    else if (focused)
        d->AddRect({ tx, ty }, { tx + W, ty + H },
                   u32(col::text), R, 0, px(1));

    const float vh = tsize(f13, 13, "X").y;   /* satir kutusu (font boyutu) */
    if (cap)
        text_at({ tx + px(12), ty + (H - vh) * 0.5f }, f13, 13,
                col::accentHi, "Press...");
    else {
        std::string nm = key_name(*key);
        text_at({ tx + px(12), ty + (H - vh) * 0.5f }, f13, 13,
                disabled ? col::muted : col::text, nm.c_str(),
                disabled ? 0.4f : 1.f);
    }

    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

/* ---- combo 140x26 r6, ok 12 ---- */
bool combo(const char* id, const char* label, int* v,
           const char* const* items, int n, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = px(32);
    const float W = px(140), H = px(26), R = px(6);
    const float x = g_cx, y = g_rowY;

    text_at({ x, y + (rowH - tsize(f13, 13, label).y) * 0.5f }, f13, 13,
            disabled ? col::muted : col::label, label, disabled ? 0.4f : 1.f);

    const float tx = x + g_cw - W;
    const float ty = y + (rowH - H) * 0.5f;

    if (disabled) {
        const char* s = "offset yok";
        ImVec2 sz = tsize(f13, 13, s);
        text_at({ tx - px(8) - sz.x, y + (rowH - sz.y) * 0.5f },
                f13, 13, col::muted, s, 0.4f);
    }

    ImGui::SetCursorScreenPos({ tx, ty });
    ImGui::InvisibleButton("##c", { W, H });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool clicked = !disabled && ImGui::IsItemClicked();
    const bool focused = ImGui::IsItemFocused() && !disabled;
    if (hov || focused) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    Anim& an = g_anim[ImGui::GetID("##c")];
    const float ht = step(an, 0, hov || focused, 0.12f);

    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled({ tx, ty }, { tx + W, ty + H },
                     u32a(lerpc(col::sunken, col::hover, ht), disabled ? 0.4f : 1.f), R);
    /* acik liste: accent kenar (basili durum); odak: col::text halkasi */
    const bool open = ImGui::IsPopupOpen("##p");
    if (open || clicked)
        d->AddRect({ tx, ty }, { tx + W, ty + H }, u32(col::accent), R, 0, px(1));
    else if (focused)
        d->AddRect({ tx, ty }, { tx + W, ty + H }, u32(col::text), R, 0, px(1));

    const int sel = (*v >= 0 && *v < n) ? *v : 0;
    text_at({ tx + px(12), ty + (H - tsize(f13, 13, items[sel]).y) * 0.5f },
            f13, 13,
            disabled ? col::muted : col::text, items[sel], disabled ? 0.4f : 1.f);

    /* ok 12 */
    {
        const float aw = px(12);
        const float ax = tx + W - px(12) - aw, ay = ty + H * 0.5f;
        ImU32 c = u32a(col::muted, disabled ? 0.4f : 1.f);
        d->AddLine({ ax, ay - aw * 0.20f }, { ax + aw * 0.5f, ay + aw * 0.24f }, c, px(1.5f));
        d->AddLine({ ax + aw * 0.5f, ay + aw * 0.24f }, { ax + aw, ay - aw * 0.20f }, c, px(1.5f));
    }

    if (clicked) ImGui::OpenPopup("##p");

    if (ImGui::BeginPopup("##p")) {
        /* ozel liste: varsayilan ImGui satiri kullanilmaz */
        const float ih = px(26);
        for (int i = 0; i < n; i++) {
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##it", { W - px(8), ih });
            const bool rowHov = ImGui::IsItemHovered();
            const bool rowSel = (i == *v);
            if (rowHov || rowSel)
                ImGui::GetWindowDrawList()->AddRectFilled(
                    { p.x + px(4), p.y }, { p.x + W - px(4), p.y + ih },
                    u32(rowSel ? col::accentSoft : col::hover), px(4));
            text_at({ p.x + px(12),
                      p.y + (ih - tsize(f13, 13, items[i]).y) * 0.5f },
                    f13, 13,
                    rowSel ? col::accentHi : col::text, items[i]);
            if (ImGui::IsItemClicked()) {
                if (*v != i) changed = true;
                *v = i;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

/* ---- slider: ray 6 r3, tutamac 12 (suruklerken 14) ---- */
bool slider(const char* id, const char* label, float* v, float mn, float mx,
            const char* fmt, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = px(44);
    const float trackH = px(6);
    const float x = g_cx, y = g_rowY;
    const float tw = g_cw;

    /* ust satir: etiket sol, deger sag (13 muted)
       ray merkezi = etiket kutusu + 12 bosluk (spec: satir ici 4-izgara) */
    text_at({ x, y }, f13, 13,
            disabled ? col::muted : col::label, label, disabled ? 0.4f : 1.f);

    char buf[64];
    snprintf(buf, sizeof(buf), (fmt && *fmt) ? fmt : "%.0f", *v);
    const char* right = disabled ? "offset yok" : buf;
    text_at({ x + tw - tsize(f13, 13, right).x, y }, f13, 13,
            col::muted, right, disabled ? 0.4f : 1.f);

    const float lh = tsize(f13, 13, label).y;
    const float ty = y + lh + px(12) + trackH * 0.5f;   /* S=1'de ty=28 */
    const float hitH = px(24);          /* min tiklama 24x24 */

    ImGui::SetCursorScreenPos({ x, ty - hitH * 0.5f });
    ImGui::InvisibleButton("##s", { tw, hitH });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool held = ImGui::IsItemActive() && ImGui::IsMouseDown(0);
    const bool focused = ImGui::IsItemFocused() && !disabled;
    if (hov || focused) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (held) {
        float nt = clamp01((ImGui::GetIO().MousePos.x - x) / (tw > 1.f ? tw : 1.f));
        const float nv = mn + nt * (mx - mn);
        if (nv != *v) { *v = nv; changed = true; }
    }

    ImDrawList* d = ImGui::GetWindowDrawList();
    float t = (mx > mn) ? clamp01((*v - mn) / (mx - mn)) : 0.f;

    /* ray: sunken */
    d->AddRectFilled({ x, ty - trackH * 0.5f }, { x + tw, ty + trackH * 0.5f },
                     u32a(col::sunken, disabled ? 0.4f : 1.f), px(3));
    /* dolgu: accent -> accentHi gradyan */
    const float fx = x + tw * t;
    if (fx > x + px(1.f)) {
        const ImU32 c1 = u32a(col::accent, disabled ? 0.4f : 1.f);
        const ImU32 c2 = u32a(col::accentHi, disabled ? 0.4f : 1.f);
        d->AddRectFilledMultiColor({ x, ty - trackH * 0.5f },
                                   { fx, ty + trackH * 0.5f }, c1, c2, c2, c1);
    }
    /* tutamac: col::text (beyaz degil - denetim madde 6/9) */
    const float hd = held ? px(14) : px(12);
    d->AddCircleFilled({ fx, ty }, hd * 0.5f,
                       u32a(col::text, disabled ? 0.4f : 1.f), 24);
    if (held || focused)
        d->AddCircle({ fx, ty }, hd * 0.62f,
                     u32(held ? col::accentHi : col::text), 24, px(1));

    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

/* ---- buton h30 r6 (satir ilerletmez: row_next cagirin) ---- */
bool button(const char* id, const char* label, bool primary, float w,
            float dx, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float H = px(30), R = px(6);
    const float bx = g_cx + dx;
    const float by = g_rowY + px(1);    /* buton satiri 32 -> 1px ustten orta */

    ImGui::SetCursorScreenPos({ bx, by });
    ImGui::InvisibleButton("##b", { w, H });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool act = ImGui::IsItemActive() && ImGui::IsMouseDown(0);
    const bool focused = ImGui::IsItemFocused() && !disabled;
    if (hov || focused) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (!disabled && ImGui::IsItemClicked()) changed = true;

    Anim& an = g_anim[ImGui::GetID("##b")];
    const float ht = step(an, 0, hov || focused, 0.12f);

    ImDrawList* d = ImGui::GetWindowDrawList();
    /* birincil: accent uzerine bg koyulastirma (hover 0.20 / basili 0.35).
       accentHi'ya gecis metni beyaz uzerinde 3.06 kontrasta dusuruyordu
       (denetim madde 6) - kendi icadimizdi, kaldirildi. */
    const float dk = act ? 0.35f : ht * 0.20f;
    ImVec4 bg = primary ? lerpc(col::accent, col::bg, dk)
                        : lerpc(col::sunken, col::hover, ht);
    d->AddRectFilled({ bx, by }, { bx + w, by + H },
                     u32a(bg, disabled ? 0.4f : 1.f), R);
    if (act)
        d->AddRect({ bx, by }, { bx + w, by + H },
                   u32(col::accentHi), R, 0, px(2));
    else if (focused)
        d->AddRect({ bx, by }, { bx + w, by + H },
                   u32(col::text), R, 0, px(1));

    const ImVec4 tc = col::text;
    const ImVec2 ts = tsize(f13, 13, label);
    const float dy = act ? px(1) : 0.f;   /* basili: 1px iceri kayma */
    text_at({ bx + (w - ts.x) * 0.5f, by + (H - ts.y) * 0.5f + dy },
            f13, 13, tc, label, disabled ? 0.4f : 1.f);

    ImGui::PopID();
    return changed;
}

/* ---- bilgi satiri 32: etiket sol (label), deger sag (vc) ---- */
void info_row(const char* k, const char* v, const ImVec4& vc)
{
    const float rowH = px(32);
    const float y = g_rowY;
    const float lh = tsize(f13, 13, k).y;
    text_at({ g_cx, y + (rowH - lh) * 0.5f }, f13, 13, col::label, k);
    const ImVec2 vs = tsize(f13, 13, v);
    text_at({ g_cx + g_cw - vs.x, y + (rowH - vs.y) * 0.5f }, f13, 13, vc, v);
    g_rowY += rowH + gap_row();
}

/* ---- ray nav 206x38 r8 ---- */
bool nav_item(const char* id, const char* label, Icon ico, bool active)
{
    ImGui::PushID(id);
    const float W = px(206), H = px(38), R = px(8);
    const ImVec2 p = ImGui::GetCursorScreenPos();

    ImGui::InvisibleButton("##n", { W, H });
    const bool hov = ImGui::IsItemHovered();
    const bool focused = ImGui::IsItemFocused();
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const bool clicked = ImGui::IsItemClicked();

    Anim& an = g_anim[ImGui::GetID("##n")];
    const float at = step(an, 0, active, 0.14f);   /* 140 ms */
    const float ht = step(an, 1, hov, 0.12f);      /* 120 ms */

    ImDrawList* d = ImGui::GetWindowDrawList();

    /* zemin: aktif accentSoft, hover beyaz %4 */
    float bgA = col::accent.w * at;
    float r = col::accent.x * bgA + (1.f - col::accent.x) * (0.04f * ht);
    float g = col::accent.y * bgA + (1.f - col::accent.y) * (0.04f * ht);
    float b = col::accent.z * bgA + (1.f - col::accent.z) * (0.04f * ht);
    float a = bgA + (1.f - bgA) * (0.04f * ht);
    if (a > 0.004f) {
        const ImVec4 mixed = { r, g, b, a };
        d->AddRectFilled(p, { p.x + W, p.y + H }, u32(mixed), R);
    }

    /* sol 2px serit (aktif) - dikey ic bosluk 6->8 (4-izgara, denetim madde 1) */
    if (at > 0.02f)
        d->AddRectFilled({ p.x, p.y + px(8) }, { p.x + px(2), p.y + H - px(8) },
                         u32a(col::accent, at), px(1));

    /* ikon 16 */
    const float isz = px(16);
    icon(ico, { p.x + px(12) + isz * 0.5f, p.y + H * 0.5f }, isz,
         u32a(active ? col::accent : col::muted, 1.f), px(1.5f));

    /* etiket 13 */
    text_at({ p.x + px(12) + isz + px(12),
              p.y + (H - tsize(f13, 13, label).y) * 0.5f },
            f13, 13, active ? col::text : col::label, label);

    /* odak halkasi (Tab) - col::text, px(1) */
    if (focused)
        d->AddRect(p, { p.x + W, p.y + H }, u32(col::text), R, 0, px(1));

    ImGui::PopID();
    return clicked;
}

/* ---- bolum etiketi: 11sb muted + 1.4px harf araligi ---- */
void section_label(const char* text)
{
    if (!text) return;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImGui::PushFont(f11b, 11);
    const float sp = px(1.4f);
    float x = p.x;
    for (const char* s = text; *s; s++) {
        char c[2] = { *s, 0 };
        d->AddText({ x, p.y }, u32(col::muted), c);
        x += ImGui::CalcTextSize(c).x + sp;
    }
    ImGui::PopFont();
    ImGui::Dummy({ x - p.x > 0.f ? x - p.x : 1.f, px(16) });
}

/* ---- tooltip 400 ms ---- */
void tip(const char* text)
{
    if (!text || !*text) return;
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) return;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(8), px(8) });
    if (ImGui::BeginTooltip()) {
        ImGui::PushFont(f11, 11);
        ImGui::PushStyleColor(ImGuiCol_Text, u32(col::text));
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::EndTooltip();
    }
    ImGui::PopStyleVar();
}

/* ---- 2 esit sutun, arada 16 ---- */
void Cols::begin(float x0, float y0, float totalW)
{
    w = (totalW - px(16)) * 0.5f;
    x[0] = x0;
    x[1] = x0 + w + px(16);
    y[0] = y[1] = y0;
}
void Cols::advance(int c, float h) { y[c] += h + px(16); }

} /* namespace ui */
