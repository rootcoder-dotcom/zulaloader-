#include "ui_widgets.h"
#include <map>
#include <cstdio>
#include <cstring>
#include <string>

/* ============ ZULA UI T1 - bilesenler ============
   Palet sabit (ui_theme.cpp). Tum olculer px()/S ile olceklenir.
   Temel olculer 4-izgara: satir 34, kart basligi 56, kart pad 16,
   kart arasi 12, nav satiri 32, arama 32, durum cubugu 28. */

namespace ui {

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
static ImVec4 lerpc(const ImVec4& a, const ImVec4& b, float t)
{
    return { lerpf(a.x, b.x, t), lerpf(a.y, b.y, t),
             lerpf(a.z, b.z, t), lerpf(a.w, b.w, t) };
}

struct Anim { float v[3]; };
static std::map<ImGuiID, Anim> g_anim;

static float step(Anim& a, int i, bool target, float dur)
{
    if (dur < 0.001f) dur = 0.001f;
    float dt = ImGui::GetIO().DeltaTime;
    if (!(dt > 0.f)) dt = 0.f;              /* negatif/NaN savunma */
    if (dt > 0.05f) dt = 0.05f;             /* kare hitch'i animasyonu sicratmasin */
    const float k = dt / dur;
    if (target) { a.v[i] += k; if (a.v[i] > 1.f) a.v[i] = 1.f; }
    else        { a.v[i] -= k; if (a.v[i] < 0.f) a.v[i] = 0.f; }
    const float t = clamp01(a.v[i]);
    const float u = 1.f - t;
    return 1.f - u * u * u;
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

/* ---- olculer (4-izgara) ---- */
float row_h()   { return px(34); }
float gap_row() { return px(4); }

float card_h(std::initializer_list<float> rows)
{
    float content = 0.f;
    int n = 0;
    for (float r : rows) {
        if (n > 0) content += gap_row();
        content += px(r);
        n++;
    }
    return px(56) + px(1) + px(16) + content + px(16);
}

/* ---- kart durumu ---- */
static float g_cx = 0.f, g_cw = 0.f, g_rowY = 0.f;
static float g_cardX = 0.f, g_cardY = 0.f, g_cardW = 0.f, g_cardH = 0.f;
static const char* g_cardId = "";

void row_next() { g_rowY += row_h() + gap_row(); }
void row_set(float y) { g_rowY = y; }
void col_set(float x) { g_cx = x; }

void widget_reset()
{
    g_anim.clear();
}

void card_inner(float* x, float* y, float* w)
{
    if (x) *x = g_cx;
    if (y) *y = g_rowY;
    if (w) *w = g_cw;
}

static void ui_dbg(const char* fmt, const char* id)
{
    FILE* f = fopen("C:\\zula\\ui.log", "a");
    if (!f) return;
    fprintf(f, "[T1] ");
    fprintf(f, fmt, id ? id : "?");
    fprintf(f, "\n");
    fclose(f);
}

void card_begin(const char* id, const char* title, const char* subtitle,
                Icon ico, float x, float y, float w, float h,
                const char* badge, const ImVec4& badgeCol, bool disabled)
{
    ImGui::PushID(id);
    g_cardId = id ? id : "";
    g_cardX = x; g_cardY = y; g_cardW = w; g_cardH = h;

    ImDrawList* d = ImGui::GetWindowDrawList();
    const float bd = px(1), r = px(12), hdr = px(56), pad = px(16);

    /* govde + panel baslik + 1px kenar */
    d->AddRectFilled({ x, y }, { x + w, y + h }, u32(col::card), r);
    d->AddRectFilled({ x, y }, { x + w, y + hdr }, u32(col::panel), r,
                     ImDrawFlags_RoundCornersTop);
    d->AddRect({ x, y }, { x + w, y + h }, u32(col::border), r, 0, bd);
    d->AddLine({ x + bd, y + hdr }, { x + w - bd, y + hdr },
               u32(col::border), bd);

    /* baslik ikonu 16 */
    const float isz = px(16);
    const float ix = x + pad + isz * 0.5f;
    const float icy = y + hdr * 0.5f;
    icon(ico, { ix, icy }, isz,
         u32(disabled ? col::dim : col::accent), px(1.5f));

    /* baslik 15 yari kalin + alt aciklama 11 muted */
    const float tx = x + pad + isz + px(12);
    const float th = tsize(f14b, 15, title).y;
    const float sh = (subtitle && *subtitle) ? tsize(f11, 11, subtitle).y : 0.f;
    const float blockH = th + (sh > 0.f ? px(4) + sh : 0.f);
    const float ty = y + (hdr - blockH) * 0.5f;
    text_at({ tx, ty }, f14b, 15,
            disabled ? col::dim : col::text, title, 1.f);
    if (sh > 0.f)
        text_at({ tx, ty + th + px(4) }, f11, 11,
                disabled ? col::dim : col::muted, subtitle, 1.f);

    /* opsiyonel rozet (sag ust) */
    if (badge && *badge) {
        const ImVec2 bs = tsize(f11b, 11, badge);
        const float bh = px(20);
        float bw = bs.x + px(16);
        if (bw < px(48)) bw = px(48);
        const float bx = x + w - pad - bw;
        const float by = y + (hdr - bh) * 0.5f;
        d->AddRectFilled({ bx, by }, { bx + bw, by + bh },
                         u32(col::accentDim), px(10));
        text_at({ bx + (bw - bs.x) * 0.5f, by + (bh - bs.y) * 0.5f },
                f11b, 11, disabled ? col::dim : badgeCol, badge, 1.f);
    }

    g_cx = x + pad;
    g_cw = w - pad * 2.f;
    g_rowY = y + hdr + px(1) + pad;
}

void card_end()
{
    const float pad = px(16);
    const float bottom = g_cardY + g_cardH;
    const float expected = g_rowY - gap_row() + pad;
    if (expected > bottom + px(1))
        ui_dbg("overflow kart=%s (icerik kart sinirini asti)", g_cardId);

    ImGui::SetCursorScreenPos({ g_cardX, bottom - px(1) });
    ImGui::Dummy({ g_cardW, px(1) });
    ImGui::PopID();
}

/* ---- satir etiketi + opsiyonel aciklama ---- */
static void row_text(float x, float y, float rowH, const char* label,
                     const char* desc, bool disabled)
{
    const float lh = tsize(f13, 13, label).y;
    const float dh = (desc && *desc) ? tsize(f11, 11, desc).y : 0.f;
    const float gap = dh > 0.f ? px(4) : 0.f;
    const float total = lh + gap + dh;
    const float y0 = y + (rowH - total) * 0.5f;
    text_at({ x, y0 }, f13, 13,
            disabled ? col::dim : col::text, label, 1.f);
    if (dh > 0.f)
        text_at({ x, y0 + lh + gap }, f11, 11,
                disabled ? col::dim : col::muted, desc, 1.f);
}

/* ---- toggle: 36x20, knob 16 ---- */
bool toggle(const char* id, const char* label, bool* v,
            const char* desc, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = row_h();
    const float W = px(36), H = px(20), R = px(10), knob = px(16);
    const float x = g_cx, y = g_rowY;

    row_text(x, y, rowH, label, desc, disabled);

    const float tx = x + g_cw - W;
    const float ty = y + (rowH - H) * 0.5f;
    const float hitH = px(28);
    ImGui::SetCursorScreenPos({ tx, y + (rowH - hitH) * 0.5f });
    ImGui::InvisibleButton("##t", { W, hitH });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool focused = ImGui::IsItemFocused() && !disabled;
    if (!disabled && ImGui::IsItemClicked()) { *v = !*v; changed = true; }

    Anim& an = g_anim[ImGui::GetID("##t")];
    const float t  = step(an, 0, *v, 0.16f);
    step(an, 1, hov || focused, 0.12f);

    ImDrawList* d = ImGui::GetWindowDrawList();
    const float al = disabled ? 0.4f : 1.f;
    /* N: acik iz #EDEDEE / knob #0A0A0B; kapali iz #2A2A2D / knob #8B8B8F */
    const ImVec4 offBg = col::borderStrong;
    const ImVec4 onBg  = col::text;
    const ImVec4 offKn = col::muted;
    const ImVec4 onKn  = col::bg;
    d->AddRectFilled({ tx, ty }, { tx + W, ty + H },
                     u32a(lerpc(offBg, onBg, t), al), R);
    d->AddRect({ tx, ty }, { tx + W, ty + H },
               focused ? u32(col::text)
                       : u32a(hov ? col::borderStrong : col::border, al),
               R, 0, px(1));

    const float inset = (H - knob) * 0.5f;
    const float kx = lerpf(tx + inset, tx + W - inset - knob, t);
    d->AddCircleFilled({ kx + knob * 0.5f, ty + H * 0.5f }, knob * 0.5f,
                       u32a(lerpc(offKn, onKn, t), al), 24);

    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

/* ---- tus adi ---- */
static std::string key_name(int k)
{
    if (k <= 0 || k > 255) return "Atanmadi";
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
    case VK_PRIOR:  case VK_NEXT:   case VK_LEFT: case VK_RIGHT:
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

static int* g_cap = nullptr;
static DWORD g_capT0 = 0;
void keybind_cancel() { g_cap = nullptr; }

/* ---- keybind: 140x24 ---- */
bool keybind(const char* id, const char* label, int* key,
             const char* desc, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = row_h();
    const float W = px(140), H = px(24), R = px(6);
    const float x = g_cx, y = g_rowY;

    row_text(x, y, rowH, label, desc, disabled);

    const float tx = x + g_cw - W;
    const float ty = y + (rowH - H) * 0.5f;

    ImGui::SetCursorScreenPos({ tx, ty });
    ImGui::InvisibleButton("##k", { W, H });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool clicked = !disabled && ImGui::IsItemClicked();
    const bool focused = ImGui::IsItemFocused() && !disabled;

    if (g_cap == key && clicked) g_cap = nullptr;
    else if (clicked) { g_cap = key; g_capT0 = GetTickCount(); }

    const bool cap = (g_cap == key) && !disabled;
    if (cap && (GetTickCount() - g_capT0 > 150) && !ImGui::IsMouseDown(0)) {
        for (int k = 1; k < 256; k++) {
            if (k == VK_ESCAPE) continue;
            if (GetAsyncKeyState(k) & 0x8000) {
                *key = k;
                g_cap = nullptr;
                changed = true;
                cfg_save();
                break;
            }
        }
    }

    Anim& an = g_anim[ImGui::GetID("##k")];
    const float ht = step(an, 0, hov || focused || cap, 0.12f);

    ImDrawList* d = ImGui::GetWindowDrawList();
    const float al = disabled ? 0.4f : 1.f;
    d->AddRectFilled({ tx, ty }, { tx + W, ty + H },
                     u32a(lerpc(col::panel, col::card, ht), al), R);
    d->AddRect({ tx, ty }, { tx + W, ty + H },
               cap ? u32(col::accent)
                   : (focused ? u32(col::text)
                              : u32(lerpc(col::border, col::borderStrong, ht))),
               R, 0, px(1));

    const float lh = tsize(f13, 13, "X").y;
    if (cap) {
        text_at({ tx + px(12), ty + (H - lh) * 0.5f }, f13, 13,
                col::accent, "Tus...");
    } else {
        std::string nm = key_name(*key);
        text_at({ tx + px(12), ty + (H - lh) * 0.5f }, f13, 13,
                disabled ? col::dim : col::text, nm.c_str(), 1.f);
    }

    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

/* ---- combo/dropdown: 140x24 ---- */
bool combo(const char* id, const char* label, int* v,
           const char* const* items, int n,
           const char* desc, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = row_h();
    const float W = px(140), H = px(24), R = px(6);
    const float x = g_cx, y = g_rowY;

    row_text(x, y, rowH, label, desc, disabled);

    const float tx = x + g_cw - W;
    const float ty = y + (rowH - H) * 0.5f;

    ImGui::SetCursorScreenPos({ tx, ty });
    ImGui::InvisibleButton("##c", { W, H });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool clicked = !disabled && ImGui::IsItemClicked();
    const bool focused = ImGui::IsItemFocused() && !disabled;

    Anim& an = g_anim[ImGui::GetID("##c")];
    const float ht = step(an, 0, hov || focused, 0.12f);

    ImDrawList* d = ImGui::GetWindowDrawList();
    const float al = disabled ? 0.4f : 1.f;
    d->AddRectFilled({ tx, ty }, { tx + W, ty + H },
                     u32a(lerpc(col::panel, col::card, ht), al), R);
    const bool open = ImGui::IsPopupOpen("##p");
    d->AddRect({ tx, ty }, { tx + W, ty + H },
               (open || clicked) ? u32(col::accent)
                                 : (focused ? u32(col::text)
                                            : u32(lerpc(col::border, col::borderStrong, ht))),
               R, 0, px(1));

    const int sel = (*v >= 0 && *v < n) ? *v : 0;
    const float lh = tsize(f13, 13, items[sel]).y;
    text_at({ tx + px(12), ty + (H - lh) * 0.5f }, f13, 13,
            disabled ? col::dim : col::text, items[sel], 1.f);

    /* ok 10 */
    {
        const float aw = px(10);
        const float ax = tx + W - px(12) - aw, ay = ty + H * 0.5f;
        ImU32 c = u32a(col::muted, al);
        d->AddLine({ ax, ay - aw * 0.20f }, { ax + aw * 0.5f, ay + aw * 0.24f }, c, px(1.5f));
        d->AddLine({ ax + aw * 0.5f, ay + aw * 0.24f }, { ax + aw, ay - aw * 0.20f }, c, px(1.5f));
    }

    if (clicked) ImGui::OpenPopup("##p");

    if (ImGui::BeginPopup("##p")) {
        const float ih = px(28);
        for (int i = 0; i < n; i++) {
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::PushID(i);
            ImGui::InvisibleButton("##it", { W - px(8), ih });
            const bool rowHov = ImGui::IsItemHovered();
            const bool rowClk = ImGui::IsItemClicked();
            ImGui::PopID();
            const bool rowSel = (i == *v);
            if (rowHov || rowSel)
                ImGui::GetWindowDrawList()->AddRectFilled(
                    { p.x + px(4), p.y }, { p.x + W - px(4), p.y + ih },
                    u32(rowSel ? col::borderStrong : col::panel), px(4));
            text_at({ p.x + px(12),
                      p.y + (ih - tsize(f13, 13, items[i]).y) * 0.5f },
                    f13, 13,
                    col::text, items[i]);
            if (rowClk) {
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

/* ---- slider: iz 4, knob 10; deger sagda; tutulurken accent ---- */
bool slider(const char* id, const char* label, float* v, float mn, float mx,
            const char* fmt, const char* desc, float stepVal, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = row_h();
    const float trackH = px(4), knob = px(10);
    const float x = g_cx, y = g_rowY;
    const float tw = g_cw;
    const float al = disabled ? 0.4f : 1.f;

    const float lh = tsize(f13, 13, label).y;
    text_at({ x, y + px(2) }, f13, 13,
            disabled ? col::dim : col::text, label, 1.f);

    char buf[64];
    snprintf(buf, sizeof(buf), (fmt && *fmt) ? fmt : "%.0f", *v);
    const char* right = disabled ? "kapali" : buf;
    const float vh = tsize(f11, 11, right).y;
    text_at({ x + tw - tsize(f11, 11, right).x,
              y + px(2) + (lh - vh) * 0.5f }, f11, 11,
            disabled ? col::dim : col::muted, right, 1.f);

    const float ty = y + px(24);
    const float hitH = px(24);

    ImGui::SetCursorScreenPos({ x, ty - hitH * 0.5f });
    ImGui::InvisibleButton("##s", { tw, hitH });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool held = ImGui::IsItemActive() && ImGui::IsMouseDown(0) && !disabled;
    const bool focused = ImGui::IsItemFocused() && !disabled;
    if (held) {
        float nt = clamp01((ImGui::GetIO().MousePos.x - x) / (tw > 1.f ? tw : 1.f));
        float nv = mn + nt * (mx - mn);
        if (stepVal > 0.f && stepVal < (mx - mn)) {
            nv = mn + (float)(int)((nv - mn) / stepVal + 0.5f) * stepVal;
            if (nv > mx) nv = mx;
            if (nv < mn) nv = mn;
        }
        if (nv != *v) { *v = nv; changed = true; }
    }

    ImDrawList* d = ImGui::GetWindowDrawList();
    const float t = (mx > mn) ? clamp01((*v - mn) / (mx - mn)) : 0.f;

    /* ince iz 4px: bos #2A2A2D, dolu #EDEDEE, knob #EDEDEE */
    d->AddRectFilled({ x, ty - trackH * 0.5f }, { x + tw, ty + trackH * 0.5f },
                     u32a(col::borderStrong, al), trackH * 0.5f);
    const float fx = x + tw * t;
    if (fx > x + px(1)) {
        d->AddRectFilled({ x, ty - trackH * 0.5f }, { fx, ty + trackH * 0.5f },
                         u32a(col::text, al), trackH * 0.5f);
    }
    /* knob 10 */
    d->AddCircleFilled({ fx, ty }, knob * 0.5f,
                       u32a(col::text, al), 24);
    if (held || focused)
        d->AddCircle({ fx, ty }, knob * 0.5f + px(2),
                     u32a(col::text, 1.f), 24, px(1));

    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

/* ---- segment: 2-4 secenek, secili accentDim + accent metin ---- */
bool segment(const char* id, const char* label, int* v,
             const char* const* items, int n,
             const char* desc, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = row_h();
    if (n < 2) n = 2;
    if (n > 4) n = 4;
    const float each = px(52), W = each * n;
    const float H = px(24), R = px(6);
    const float x = g_cx, y = g_rowY;
    const float al = disabled ? 0.4f : 1.f;

    row_text(x, y, rowH, label, desc, disabled);

    const float tx = x + g_cw - W;
    const float ty = y + (rowH - H) * 0.5f;

    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled({ tx, ty }, { tx + W, ty + H }, u32a(col::panel, al), R);
    d->AddRect({ tx, ty }, { tx + W, ty + H }, u32a(col::border, al), R, 0, px(1));

    const int sel = (*v >= 0 && *v < n) ? *v : 0;

    for (int i = 0; i < n; i++) {
        const float ox = tx + i * each;
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos({ ox, ty });
        ImGui::InvisibleButton("##seg", { each, H });
        const bool hov = ImGui::IsItemHovered() && !disabled;
        const bool focused = ImGui::IsItemFocused() && !disabled;
        if (!disabled && ImGui::IsItemClicked()) {
            if (*v != i) { *v = i; changed = true; }
        }
        if (i == sel)
            d->AddRectFilled({ ox + px(2), ty + px(2) },
                             { ox + each - px(2), ty + H - px(2) },
                             u32a(col::borderStrong, al), px(4));
        if (focused)
            d->AddRect({ ox + px(1), ty + px(1) },
                       { ox + each - px(1), ty + H - px(1) },
                       u32(col::text), px(3), 0, px(1));
        else if (hov)
            d->AddRect({ ox + px(1), ty + px(1) },
                       { ox + each - px(1), ty + H - px(1) },
                       u32a(col::borderStrong, al), px(3), 0, px(1));
        const ImVec2 ts = tsize(f11, 11, items[i]);
        const ImVec4 tc = disabled ? col::dim
                        : ((i == sel || hov) ? col::text : col::muted);
        text_at({ ox + (each - ts.x) * 0.5f, ty + (H - ts.y) * 0.5f },
                f11, 11, tc, items[i], 1.f);
        ImGui::PopID();
    }

    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

/* ---- buton: 28px, satir 34 icinde ortalı ---- */
bool button(const char* id, const char* label, bool primary, float w,
            float dx, bool disabled)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = row_h();
    const float H = px(28), R = px(6);
    const float bx = g_cx + dx;
    const float by = g_rowY + (rowH - H) * 0.5f;
    const float al = disabled ? 0.4f : 1.f;

    ImGui::SetCursorScreenPos({ bx, by });
    ImGui::InvisibleButton("##b", { w, H });
    const bool hov = ImGui::IsItemHovered() && !disabled;
    const bool act = ImGui::IsItemActive() && ImGui::IsMouseDown(0) && !disabled;
    const bool focused = ImGui::IsItemFocused() && !disabled;
    if (!disabled && ImGui::IsItemClicked()) changed = true;

    Anim& an = g_anim[ImGui::GetID("##b")];
    const float ht = step(an, 0, hov || focused, 0.12f);

    ImDrawList* d = ImGui::GetWindowDrawList();
    if (primary) {
        d->AddRectFilled({ bx, by }, { bx + w, by + H }, u32a(col::accent, al), R);
        if (ht > 0.01f || act)
            d->AddRectFilled({ bx, by }, { bx + w, by + H },
                             u32a(col::bg, al * (act ? 0.25f : ht * 0.14f)), R);
        d->AddRect({ bx, by }, { bx + w, by + H },
                   (hov || act || focused) ? u32a(col::text, al) : u32a(col::accent, al),
                   R, 0, px(1));
    } else {
        d->AddRectFilled({ bx, by }, { bx + w, by + H },
                         u32a(lerpc(col::panel, col::card, ht), al), R);
        d->AddRect({ bx, by }, { bx + w, by + H },
                   focused ? u32(col::text)
                           : u32(lerpc(col::border, col::borderStrong, ht)),
                   R, 0, px(1));
    }

    const ImVec2 ts = tsize(f13, 13, label);
    const float dy = act ? px(1) : 0.f;
    const ImVec4 txt = primary ? (disabled ? col::dim : col::bg)
                               : (disabled ? col::dim : col::text);
    text_at({ bx + (w - ts.x) * 0.5f, by + (H - ts.y) * 0.5f + dy },
            f13, 13, txt, label, 1.f);

    ImGui::PopID();
    return changed;
}

/* ---- palet renk secici: 7 sabit renk arasindan secer ---- */
bool color_pick(const char* id, const char* label, int* v, const char* desc)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = row_h();
    const float W = px(140), H = px(24), R = px(6);
    const float x = g_cx, y = g_rowY;
    row_text(x, y, rowH, label, desc, false);

    const float tx = x + g_cw - W;
    const float ty = y + (rowH - H) * 0.5f;
    ImGui::SetCursorScreenPos({ tx, ty });
    ImGui::InvisibleButton("##cp", { W, H });
    const bool hov = ImGui::IsItemHovered();
    const bool focused = ImGui::IsItemFocused();
    if (ImGui::IsItemClicked()) {
        int nv = (*v + 1) % 7;
        if (nv != *v) { *v = nv; changed = true; }
    }
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled({ tx, ty }, { tx + W, ty + H }, u32(col::panel), R);
    d->AddRect({ tx, ty }, { tx + W, ty + H },
               focused ? u32(col::text)
                       : u32(lerpc(col::border, col::borderStrong, hov ? 1.f : 0.f)),
               R, 0, px(1));
    const ImVec4& sw = palette_color(*v);
    d->AddRectFilled({ tx + px(8), ty + px(6) }, { tx + px(24), ty + H - px(6) },
                     u32(sw), px(3));
    text_at({ tx + px(32), ty + (H - tsize(f13, 13, "A").y) * 0.5f },
            f13, 13, col::text, palette_color_name(*v, cfg.lang));
    /* kucuk dongu oku */
    const float ax = tx + W - px(16), ay = ty + H * 0.5f;
    d->AddLine({ ax - px(4), ay - px(2) }, { ax, ay + px(2) }, u32(col::muted), px(1.5f));
    d->AddLine({ ax, ay + px(2) }, { ax + px(4), ay - px(2) }, u32(col::muted), px(1.5f));
    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

bool color_edit3(const char* id, const char* label, float col[3], const char* desc)
{
    ImGui::PushID(id);
    bool changed = false;
    const float rowH = row_h();
    const float W = px(36), H = px(20), R = px(6);
    const float x = g_cx, y = g_rowY;
    row_text(x, y, rowH, label, desc, false);

    const float sx = x + g_cw - W;
    const float sy = y + (rowH - H) * 0.5f;
    ImVec4 c4(col[0], col[1], col[2], 1.f);
    ImGui::SetCursorScreenPos({ sx, sy });
    char btnId[64]; snprintf(btnId, sizeof(btnId), "##cbtn_%s", id);
    if (ImGui::ColorButton(btnId, c4, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_AlphaOpaque,
                           ImVec2(W, H))) {
        ImGui::OpenPopup("##cpop");
    }
    if (ImGui::BeginPopup("##cpop")) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(col::panel.x, col::panel.y, col::panel.z, 1.f));
        if (ImGui::ColorPicker3("##cpk", col,
                ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_PickerHueBar)) {
            changed = true;
        }
        ImGui::PopStyleColor();
        ImGui::EndPopup();
    }
    g_rowY += rowH + gap_row();
    ImGui::PopID();
    return changed;
}

/* ---- ray ust logo blogu: 28px monokrom boga + fastcall ---- */
void logo_block(float x, float y, float w)
{
    const float h = px(56);
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled({ x, y }, { x + w, y + h }, u32(col::card), px(10));
    d->AddRect({ x, y }, { x + w, y + h }, u32(col::border), px(10), 0, px(1));
    const float bx = x + px(16), by = y + h * 0.5f;
    icon(IC_BULL, { bx + px(14), by }, px(28), u32(col::text), px(1.8f));
    text_at({ bx + px(38), by - tsize(f13b, 13, "fastcall").y * 0.5f },
            f13b, 13, col::muted, "fastcall");
}

/* ---- bilgi satiri 34: etiket sol muted, deger sag ---- */
void info_row(const char* k, const char* v, const ImVec4& vc)
{
    const float rowH = row_h();
    const float y = g_rowY;
    const float lh = tsize(f13, 13, k).y;
    text_at({ g_cx, y + (rowH - lh) * 0.5f }, f13, 13, col::muted, k);
    const ImVec2 vs = tsize(f13, 13, v);
    text_at({ g_cx + g_cw - vs.x, y + (rowH - vs.y) * 0.5f }, f13, 13, vc, v);
    g_rowY += rowH + gap_row();
}

/* ---- renk satiri 34: sagda 36x20 ornek ---- */
void color_row(const char* label, const char* desc, const ImVec4& c)
{
    const float rowH = row_h();
    const float W = px(36), H = px(20), R = px(6);
    const float x = g_cx, y = g_rowY;
    row_text(x, y, rowH, label, desc, false);
    const float sx = x + g_cw - W;
    const float sy = y + (rowH - H) * 0.5f;
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled({ sx, sy }, { sx + W, sy + H }, u32(c), R);
    d->AddRect({ sx, sy }, { sx + W, sy + H }, u32(col::border), R, 0, px(1));
    g_rowY += rowH + gap_row();
}

/* ---- nav satiri 32, aktif accentDim + 3px accent serit ---- */
bool nav_item(const char* id, const char* label, Icon ico, bool active)
{
    ImGui::PushID(id);
    const float W = px(192), H = px(32), R = px(8);
    const ImVec2 p = ImGui::GetCursorScreenPos();

    ImGui::InvisibleButton("##n", { W, H });
    const bool hov = ImGui::IsItemHovered();
    const bool focused = ImGui::IsItemFocused();
    const bool clicked = ImGui::IsItemClicked();

    Anim& an = g_anim[ImGui::GetID("##n")];
    const float at = step(an, 0, active, 0.14f);
    const float ht = step(an, 1, hov || focused, 0.12f);

    ImDrawList* d = ImGui::GetWindowDrawList();
    if (at > 0.01f)
        d->AddRectFilled(p, { p.x + W, p.y + H },
                         u32a(col::borderStrong, at), R);
    /* hover'da border #2A2A2D; odak halkasi 1px #EDEDEE */
    if (ht > 0.01f)
        d->AddRect(p, { p.x + W, p.y + H },
                   focused ? u32(col::text)
                           : u32a(col::borderStrong, ht), R, 0, px(1));
    /* aktif sol serit 3px #E8E8EA */
    if (at > 0.02f) {
        const float sw = px(3);
        d->AddRectFilled({ p.x, p.y + px(4) }, { p.x + sw, p.y + H - px(4) },
                         u32a(col::accent, at), px(2));
    }

    const float isz = px(16);
    const float icx = p.x + px(16) + isz * 0.5f;
    const float icy = p.y + H * 0.5f;
    icon(ico, { icx, icy }, isz,
         active ? u32(col::text) : u32(lerpc(col::muted, col::text, ht)), px(1.5f));

    const float lx = p.x + px(16) + isz + px(12);
    const float lh = tsize(f13, 13, label).y;
    const ImVec4 tc = active ? col::text : (hov || focused ? col::text : col::muted);
    text_at({ lx, p.y + (H - lh) * 0.5f }, f13, 13, tc, label);

    ImGui::PopID();
    return clicked;
}

/* ---- arama alani 32, placeholder "ara..." ---- */
bool search_field(const char* id, char* buf, size_t n, float w)
{
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float H = px(32);

    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled(p, { p.x + w, p.y + H }, u32(col::card), px(8));

    /* buyutec ikonu 14 */
    {
        const float cx = p.x + px(16), cy = p.y + H * 0.5f;
        const float r = px(5);
        d->AddCircle({ cx, cy }, r, u32(col::muted), 20, px(1.5f));
        d->AddLine({ cx + r * 0.72f, cy + r * 0.72f },
                   { cx + r * 1.55f, cy + r * 1.55f }, u32(col::muted), px(1.5f));
    }

    const float th = tsize(f13, 13, "A").y;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 0.f, (H - th) * 0.5f });
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, col::clear);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, col::clear);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, col::clear);
    ImGui::PushStyleColor(ImGuiCol_Border, col::clear);
    ImGui::PushStyleColor(ImGuiCol_Text, col::text);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, col::muted);
    ImGui::PushFont(f13, 13);
    ImGui::SetCursorScreenPos({ p.x + px(32), p.y });
    ImGui::PushItemWidth(w - px(40));
    const bool changed = ImGui::InputTextWithHint("##ara", "ara...", buf, n);
    const bool act = ImGui::IsItemActive();
    const bool hov = ImGui::IsItemHovered();
    ImGui::PopItemWidth();
    ImGui::PopFont();
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(2);

    d->AddRect(p, { p.x + w, p.y + H },
               act ? u32(col::text)
                   : (hov ? u32(col::borderStrong) : u32(col::border)),
               px(8), 0, px(1));

    ImGui::PopID();
    return changed;
}

/* ---- bolum etiketi 11sb muted ---- */
void section_label(const char* text)
{
    if (!text) return;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* d = ImGui::GetWindowDrawList();
    ImGui::PushFont(f11b, 11);
    const float sp = px(1.0f);
    float x = p.x;
    for (const char* s = text; *s; s++) {
        char c[2] = { *s, 0 };
        d->AddText({ x, p.y }, u32(col::muted), c);
        x += ImGui::CalcTextSize(c).x + sp;
    }
    ImGui::PopFont();
    ImGui::Dummy({ x - p.x > 0.f ? x - p.x : 1.f, px(24) });
}

/* ---- durum cubugu 28: FPS, hook ms, dugum/cizilen, tus ipuclari ---- */
void status_bar(float x, float y, float w, float h,
                float fps, float hookMs, int nodes, int drawn)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    d->AddRectFilled({ x, y }, { x + w, y + h }, u32(col::panel), px(8));
    d->AddRect({ x, y }, { x + w, y + h }, u32(col::border), px(8), 0, px(1));
    g_ui_stat_status = 1;

    const float th = tsize(f11, 11, "A").y;
    const float ty = y + (h - th) * 0.5f;
    float cx = x + px(12);

    char b[128];
    snprintf(b, sizeof(b), "FPS %.0f", fps);
    text_at({ cx, ty }, f11, 11, col::muted, b);
    cx += tsize(f11, 11, b).x + px(16);

    snprintf(b, sizeof(b), "hook %.2f ms", hookMs);
    text_at({ cx, ty }, f11, 11, hookMs < 0.5f ? col::ok : col::warn, b);
    cx += tsize(f11, 11, b).x + px(16);

    snprintf(b, sizeof(b), "dugum %d / cizilen %d", nodes, drawn);
    text_at({ cx, ty }, f11, 11, col::muted, b);

    if (cfg.keyHints) {
        g_ui_stat_hints = 1;
        std::string nm = key_name(cfg.menuKey);
        snprintf(b, sizeof(b), "%s kapat  ESC kapat", nm.c_str());
        const float kw = tsize(f11, 11, b).x;
        if (x + w - px(12) - kw > cx + tsize(f11, 11, "dugum 00 / cizilen 00").x + px(16))
            text_at({ x + w - px(12) - kw, ty }, f11, 11, col::muted, b);
    } else {
        g_ui_stat_hints = 0;
    }
}

/* ---- tooltip ---- */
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

/* ---- 2 esit sutun, arada 12 ---- */
void Cols::begin(float x0, float y0, float totalW)
{
    w = (totalW - px(12)) * 0.5f;
    x[0] = x0;
    x[1] = x0 + w + px(12);
    y[0] = y[1] = y0;
}
void Cols::advance(int c, float h) { y[c] += h + px(12); }

} /* namespace ui */
