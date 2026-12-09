#include "ui_widgets.h"
#include <cstdio>
#include <cstring>
#include <string>

/* ============ ZULA UI v1 - sayfalar + pencere ============
   Pencere 900x520 (min 820x460, NoResize), sol ray 250,
   icerik 2 esit sutun arada 16. Surukleme yalnizca ust 46px. */

namespace ui {

/* ---- yerel yardimci ---- */
static float ease_out_p(float t)
{
    if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;
    float u = 1.f - t;
    return 1.f - u * u * u;
}

/* ---- sayfa durumu ---- */
static int   g_page     = 0;
static int   g_pageFrom = 0;
static float g_pageT    = 1.f;      /* 0..1 gecis (200 ms) */
static bool  g_dirty    = false;
static bool  g_wasOpen  = false;
static float g_dragOx = 0.f, g_dragOy = 0.f;
static bool  g_dragOn = false;

/* loader goruntusu (Sistem sayfasi + LOADER YOK bandi) */
static CtlSnap g_cs;

/* kart ici koordinat (offset tablosu / log karti icin) */
static float g_cix = 0.f, g_ciw = 0.f, g_ciy = 0.f;

static const char* page_title(int p)
{
    switch (p) {
    case 0:  return "Nisan";
    case 1:  return "Gorsel";
    case 2:  return "Diger";
    case 3:  return "Configs";
    default: return "Sistem";
    }
}
static const char* page_sub(int p)
{
    switch (p) {
    case 0:  return "Nisan ve silah tercihleri";
    case 1:  return "ESP ve cizim ayarlari";
    case 2:  return "Oyuncu, hiz ve pozisyon";
    case 3:  return "Menu, config ve log";
    default: return "Loader baglantisi ve offsetler";
    }
}

/* ---- sayfa govdesleri (asagida tanimlanir) ---- */
static void page_nisan(float x, float y, float w);
static void page_gorsel(float x, float y, float w);
static void page_diger(float x, float y, float w);
static void page_configs(float x, float y, float w);
static void page_sistem(float x, float y, float w);

/* ================= offset tablosu ================= */
static void offset_tablosu(float y0)
{
    struct Row { const char* ad; int idx; const char* notu; };
    static const Row rows[] = {
        { "entity listesi (ring)", 0, "0x265E6C" },
        { "health",                1, "Asem 2 dump" },
        { "takim (skill slotu)",   2, "Asem 2 diff" },
        { "speed",                 3, "offsets.ini" },
        { "recoil (sekme yok)",    4, "offsets.ini" },
        { "ammo",                  5, "offsets.ini" },
        { "kamera (view)",         6, "EV +0x918" },
        { "yerel oyuncu (me)",     7, "EV +0x928" },
    };

    const float rh = px(20), gap = px(4);   /* satir 20 + aralik 4 (4-izgara) */
    float y = y0;
    for (const Row& r : rows) {
        uintptr_t v = 0;
        switch (r.idx) {
        case 0: v = g_off.list;    break;
        case 1: v = g_off.health;  break;
        case 2: v = g_off.team;    break;
        case 3: v = g_off.speed;   break;
        case 4: v = g_off.recoil;  break;
        case 5: v = g_off.ammo;    break;
        default: v = 1;            break;   /* kamera / yerel: EV sabit */
        }
        char val[32];
        if (r.idx >= 6) snprintf(val, sizeof(val), "0x1");
        else            snprintf(val, sizeof(val), "0x%llX", (unsigned long long)v);

        text_at({ g_cix, y }, f11, 11, col::text, r.ad);
        text_at({ g_cix + px(132), y }, f11, 11, col::label, val);
        text_at({ g_cix + px(196), y }, f11, 11, col::label, r.notu);
        y += rh + gap;
    }
}

/* ================= log karti ================= */
static void log_card(float h)
{
    const float inner = h - px(1 + 12 + 32 + 1 + 8 + 12 + 1);
    ImGui::SetCursorScreenPos({ g_cix, g_ciy });
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(12), px(8) });
    ImGui::BeginChild("##log", { g_ciw, inner }, false);
    ImGui::PushFont(f11, 11);
    ImGui::PushStyleColor(ImGuiCol_Text, u32(col::label));
    size_t pos = g_log.size();
    for (int n = 0; n < 200 && pos > 0; n++) {
        size_t p2 = g_log.rfind('\n', pos - 1);
        if (p2 == std::string::npos) { pos = 0; break; }
        pos = p2 + 1;
    }
    if (pos <= g_log.size())
        ImGui::TextUnformatted(g_log.c_str() + pos, g_log.c_str() + g_log.size());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.f);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

/* ================= ui_show ================= */
void ui_show()
{
    /* menu kapali: durumu temizle, cizme */
    if (!g_open) {
        if (g_wasOpen) { g_dirty = false; g_pageT = 1.f; }
        g_wasOpen = false;
        g_dragOn = false;
        keybind_cancel();
        widget_reset();
        return;
    }
    g_wasOpen = true;

    ctl_snapshot(&g_cs);     /* loader goruntusu (100 ms'de bir tazelenir) */
    frame_style();

    const float W = px(900), H = px(520);
    const float bd = px(1);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float minW = px(820), minH = px(460);
    const float maxW = display.x < minW ? display.x : W;
    const float maxH = display.y < minH ? display.y : H;
    const float winW = maxW < W ? maxW : W;
    const float winH = maxH < H ? maxH : H;
    const float railW = px(250);
    const float headerH = px(48);
    const float statusH = px(26);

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

    /* pencere zemini + kenarligi ImGui ciziyor (WindowBg %99 + WindowBorder
       %6, WindowRounding px(14)) - elle ikinci boyama token alfasini
       bozuyordu (denetim madde 4/9: cift boyama kaldirildi).
       Vurgu seridi kalir (beyaz %4 -> saydam gradyan). */
    /* vurgu seridi: 16'dan baslar (14 yaricapli kose yayinin disina
       tasmamasi icin) - beyaz %4 -> saydam gradyan */
    d->AddRectFilledMultiColor({ wp.x + px(16), wp.y + bd },
                               { wp.x + ws.x - px(16), wp.y + bd + px(4) },
                               u32(col::highlight), u32(col::highlight),
                               u32a(col::highlight, 0.f), u32a(col::highlight, 0.f));

    /* surukleme: yalnizca ust 46px - asagida, tum kontroller cizildikten
       SONRA karar verilir (IsAnyItemHovered o karenin ogelerini yansitir;
       bas tarihinde bu blok goruntulenmeden onceydi -> hep false) */

    /* ---------------- SOL RAY 250 ---------------- */
    const float railX0 = wp.x + bd;
    const float railX1 = wp.x + bd + railW;
    /* yaricap px(14): ImGui pencereyi yuvarlak kirpmiyor, kare kose
       pencere disina tasardi (bg <-> rail farki algilanamaz) */
    d->AddRectFilled({ railX0, wp.y + bd }, { railX1, wp.y + ws.y - bd },
                     u32(col::rail), px(14));
    d->AddLine({ railX1, wp.y + bd }, { railX1, wp.y + ws.y - bd },
               u32(col::border), bd);

    /* logo: Z isareti (text rengi) + "Zula" 13sb - ikon 16, bosluk 12 */
    {
        const float ly = wp.y + bd + px(20);
        const float isz = px(16);
        icon(IC_LOGO, { railX0 + px(20) + isz * 0.5f, ly + isz * 0.5f }, isz,
             u32(col::text), px(2.f));
        const float lh = tsize(f13b, 13, "Zula").y;
        text_at({ railX0 + px(20) + isz + px(12), ly + (isz - lh) * 0.5f },
                f13b, 13, col::text, "Zula");
    }

    /* bolum etiketi "GENEL" (logo bitis 36 + 20 bosluk -> 56, 4-izgara) */
    ImGui::SetCursorScreenPos({ railX0 + px(20), wp.y + bd + px(56) });
    section_label("GENEL");

    /* 5 nav 206x38 */
    {
        float ny = wp.y + bd + px(84);
        struct N { const char* t; Icon i; };
        static const N ns[5] = {
            { "Nisan",   IC_CROSS  },
            { "Gorsel",  IC_BOX    },
            { "Diger",   IC_PERSON },
            { "Configs", IC_LIST   },
            { "Sistem",  IC_GEAR   },
        };
        for (int i = 0; i < 5; i++) {
            ImGui::SetCursorScreenPos({ railX0 + px(20), ny });
            if (nav_item(ns[i].t, ns[i].t, ns[i].i, g_page == i) && g_page != i) {
                g_pageFrom = g_page;
                g_page = i;
                g_pageT = 0.f;
            }
            ny += px(38) + px(4);
        }
    }

    /* kullanici karti: ikon 16, padding 12, satir 13+4+11 (4-izgara) */
    {
        const float cw = px(206), ch = px(44);
        const float cx = railX0 + px(20);
        const float cy = wp.y + ws.y - bd - px(20) - ch;
        d->AddRectFilled({ cx, cy }, { cx + cw, cy + ch }, u32(col::card), px(8));
        d->AddRect({ cx, cy }, { cx + cw, cy + ch }, u32(col::border), px(8), 0, bd);
        const float isz = px(16);
        icon(IC_STAR, { cx + px(12) + isz * 0.5f, cy + ch * 0.5f }, isz,
             u32(col::accent), px(1.5f));
        const float l1 = tsize(f13b, 13, "Baran").y;
        const float l2 = tsize(f11, 11, "7829d").y;
        const float ty0 = cy + (ch - (l1 + px(4) + l2)) * 0.5f;
        const float tx0 = cx + px(12) + isz + px(8);
        text_at({ tx0, ty0 }, f13b, 13, col::text, "Baran");
        text_at({ tx0, ty0 + l1 + px(4) }, f11, 11, col::muted, "7829d");
    }

    /* ---------------- ICERIK ---------------- */
    const float cx0 = railX1;
    const float cx1 = wp.x + ws.x - bd;
    const float headerY0 = wp.y + bd;
    const float headerY1 = headerY0 + headerH;
    const float statusY1 = wp.y + ws.y - bd;
    const float statusY0 = statusY1 - statusH;

    /* baslik seridi */
    d->AddLine({ cx0, headerY1 }, { cx1, headerY1 }, u32(col::border), bd);
    {
        const float tx = cx0 + px(24);
        /* baslik + alt baslik blogu: arada px(4), header 48'e dikey ortali
           (eski: 7/30 sabit konum - 3px asimetri ve 3px bosluk) */
        const float th = tsize(f20, 20, page_title(g_page)).y;
        const float sh = tsize(f13, 13, page_sub(g_page)).y;
        const float ty0 = headerY0 + (headerH - (th + px(4) + sh)) * 0.5f;
        text_at({ tx, ty0 }, f20, 20, col::text, page_title(g_page));
        text_at({ tx, ty0 + th + px(4) }, f13, 13, col::muted, page_sub(g_page));

        const float bw = px(88), bh = px(30), dw = px(32);
        const float bx = cx1 - px(24) - bw;
        ImGui::SetCursorScreenPos({ bx, headerY0 + (headerH - bh) * 0.5f });
        if (button("save", "Kaydet", true, bw)) {
            cfg_save();
            g_dirty = false;
            Note("[config] kaydedildi");
        }

        const float dx2 = bx - px(8) - dw;
        ImGui::SetCursorScreenPos({ dx2, headerY0 + (headerH - dw) * 0.5f });
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##dots", { dw, dw });
            const bool hov = ImGui::IsItemHovered();
            const bool focused = ImGui::IsItemFocused();
            if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const bool clk = ImGui::IsItemClicked();
            d->AddRectFilled(p, { p.x + dw, p.y + dw },
                             u32((hov || focused) ? col::hover : col::sunken), px(6));
            if (clk)
                d->AddRect(p, { p.x + dw, p.y + dw }, u32(col::accent), px(6), 0, px(1));
            else if (focused)
                d->AddRect(p, { p.x + dw, p.y + dw }, u32(col::text), px(6), 0, px(1));
            icon(IC_DOTS, { p.x + dw * 0.5f, p.y + dw * 0.5f }, px(14),
                 u32(col::muted), px(2.f));
            if (clk && g_page != 3) {
                g_pageFrom = g_page;
                g_page = 3;
                g_pageT = 0.f;
            }
            tip("Configs sayfasina git");
        }
    }

    /* ---------------- LOADER YOK BANDI (her kare px(24) ayrilir) ----------------
       Loader var/yok durumunda govde hep bandY1'den baslar -> duzen ziplamaz */
    const float bandY1 = headerY1 + px(24);
    if (!g_cs.ok) {
        d->AddRectFilled({ cx0, headerY1 }, { cx1, bandY1 },
                         u32a(col::warn, 0.10f));
        const float lh1 = tsize(f11b, 11, "LOADER YOK").y;
        text_at({ cx0 + px(16), headerY1 + (px(24) - lh1) * 0.5f },
                f11b, 11, col::warn, "LOADER YOK");
        const char* hb = "loader kapali - Yeniden coz / Cikar devre disi";
        const ImVec2 hs = tsize(f11, 11, hb);
        text_at({ cx1 - px(16) - hs.x, headerY1 + (px(24) - hs.y) * 0.5f },
                f11, 11, col::muted, hb);
    }

    /* ---------------- GOVDE (kaydirilabilir) ---------------- */
    ImGui::SetCursorScreenPos({ cx0, bandY1 });
    ImGui::BeginChild("##body", { cx1 - cx0, statusY0 - bandY1 }, false);
    ImGui::PushClipRect({ cx0, bandY1 }, { cx1, statusY0 }, true);

    const float px0 = cx0 + px(24);
    const float py0 = ImGui::GetCursorScreenPos().y + px(24);
    const float pw   = (cx1 - cx0) - px(48);

    if (g_pageT < 1.f) {
        g_pageT += ImGui::GetIO().DeltaTime / 0.2f;
        if (g_pageT > 1.f) g_pageT = 1.f;
    }
    A = g_pageT;
    const float slide = px(4) * (1.f - ease_out_p(g_pageT)) *
                        ((g_page >= g_pageFrom) ? 1.f : -1.f);

    ImGui::PushStyleColor(ImGuiCol_Text, u32(col::text));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, u32(col::muted));
    {
        const float x = px0 + slide;
        switch (g_page) {
        case 0:  page_nisan(x, py0, pw);    break;
        case 1:  page_gorsel(x, py0, pw);   break;
        case 2:  page_diger(x, py0, pw);    break;
        case 3:  page_configs(x, py0, pw);  break;
        default: page_sistem(x, py0, pw);   break;
        }
    }
    ImGui::PopStyleColor(2);
    A = 1.f;

    ImGui::PopClipRect();
    ImGui::EndChild();

    /* ---------------- DURUM CUBUGU 26 ---------------- */
    d->AddLine({ cx0, statusY0 }, { cx1, statusY0 }, u32(col::border), bd);
    {
        const float midY = statusY0 + (statusH - tsize(f11b, 11, "X").y) * 0.5f;
        if (g_dirty)
            text_at({ cx0 + px(16), midY }, f11b, 11, col::warn, "UNSAVED");

        /* orta: urun adi (spec: UNSAVED / zulaloader / modul N/4) */
        const char* mid = "zulaloader";
        const float mw = tsize(f11, 11, mid).x;
        text_at({ (cx0 + cx1) * 0.5f - mw * 0.5f, midY }, f11, 11, col::muted, mid);

        char rb[48];
        snprintf(rb, sizeof(rb), "modul %d/4", mod_ready_count());
        const float rw = tsize(f11, 11, rb).x;
        text_at({ cx1 - px(16) - rw, midY }, f11, 11, col::muted, rb);
    }

    /* ---------------- SURUKLEME (kontrollerden SONRA) ----------------
       IsAnyItemHovered bu noktada karenin tum ogelerini yansitir;
       ustteydi (imgui.cpp:4363) her zaman false cikardi. */
    if (ImGui::IsMouseClicked(0) && !ImGui::IsAnyItemHovered()) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        if (m.x >= wp.x && m.x <= wp.x + ws.x &&
            m.y >= wp.y && m.y <= wp.y + px(46)) {
            g_dragOx = m.x - cfg.mx;
            g_dragOy = m.y - cfg.my;
            g_dragOn = true;
        }
    }
    if (g_dragOn) {
        if (!ImGui::IsMouseDown(0)) g_dragOn = false;
        else {
            const ImVec2 m = ImGui::GetIO().MousePos;
            const ImVec2 ds = ImGui::GetIO().DisplaySize;
            float nx = m.x - g_dragOx, ny = m.y - g_dragOy;
            if (nx < 0.f) nx = 0.f;
            if (ny < 0.f) ny = 0.f;
            if (nx > ds.x - ws.x) nx = ds.x - ws.x;
            if (ny > ds.y - ws.y) ny = ds.y - ws.y;
            cfg.mx = nx; cfg.my = ny;
        }
    }

    ImGui::End();
}

/* ================= SAYFALAR ================= */
static bool mark(bool b) { if (b) g_dirty = true; return b; }

/* kart ici koordinat (card_begin'den sonra cagirin) */
static void card_inner(float x, float y, float w)
{
    g_cix = x + px(1) + px(12);              /* 1 kenarlik + 12 ic pad */
    g_ciw = w - 2.f * (px(1) + px(12));
    g_ciy = y + px(1) + px(12) + px(32) + px(1) + px(8);  /* 54, 4-izgara toplami */
}

/* ---- 0: Nisan ---- */
static void page_nisan(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    const bool offA = !(off_ok("team") && off_ok("health"));
    const bool offS = !(off_ok("recoil") && off_ok("ammo"));

    /* sol: Aimbot [5 toggle + aimKey] */
    {
        const float h = card_h({ 32, 32, 32, 32, 32, 32 });
        card_begin("aim", "Aimbot", IC_CROSS, c.x[0], c.y[0], c.w, h, offA);
        mark(toggle("t1", "Aimbot ac",      &cfg.aim,      offA));
        mark(toggle("t2", "Yumusatma",      &cfg.aimSmooth, offA));
        mark(toggle("t3", "Kafa onceligi",  &cfg.aimHead,  offA));
        mark(toggle("t4", "Takim filtresi", &cfg.aimTeam,  offA));
        mark(toggle("t5", "Tus basiliyken", &cfg.aimHold,  offA));
        mark(keybind("k1", "Aim tusu", &cfg.aimKey, offA));
        card_end();
        c.advance(0, h);
    }

    /* sag ust: Hedef [combo + 3 slider] */
    {
        const float h = card_h({ 32, 44, 44, 44 });
        card_begin("tgt", "Hedef", IC_TARGET, c.x[1], c.y[1], c.w, h, offA);
        {
            static const char* hz[] = { "En yakin", "En az can" };
            mark(combo("c1", "Hedef secimi", &cfg.aimTarget, hz, 2, offA));
        }
        mark(slider("s1", "Menzil siniri",   &cfg.aimRange, 50.f, 1000.f, "%.0f", offA));
        mark(slider("s2", "Dikey sinirlama", &cfg.aimTilt,  30.f, 89.f,   "%.0f", offA));
        mark(slider("s3", "Aim FOV",         &cfg.fov,       1.f, 30.f,   "%.1f", offA));
        card_end();
        c.advance(1, h);
    }

    /* sag alt: Silah [noRecoil, ammo] */
    {
        const float h = card_h({ 32, 32 });
        card_begin("gun", "Silah", IC_BULLET, c.x[1], c.y[1], c.w, h, offS);
        mark(toggle("t1", "Sekme yok", &cfg.noRecoil, offS));
        mark(toggle("t2", "Mermi",     &cfg.ammo,     offS));
        card_end();
        c.advance(1, h);
    }
}

/* ---- 1: Gorsel ---- */
static void page_gorsel(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    const bool offE = !(off_ok("team") && off_ok("health"));

    /* sol: ESP [8 toggle] */
    {
        const float h = card_h({ 32, 32, 32, 32, 32, 32, 32, 32 });
        card_begin("esp", "ESP", IC_BOX, c.x[0], c.y[0], c.w, h, offE);
        mark(toggle("t1", "Kutu",        &cfg.box,       offE));
        mark(toggle("t2", "Isim",        &cfg.nm,        offE));
        mark(toggle("t3", "Mesafe",      &cfg.dist,      offE));
        mark(toggle("t4", "Can cubugu",  &cfg.hpBar,     offE));
        mark(toggle("t5", "Takim rengi", &cfg.teamColor, offE));
        mark(toggle("t6", "Sadece takim",&cfg.teamOnly,  offE));
        mark(toggle("t7", "Snapline",    &cfg.snapline,  offE));
        mark(toggle("t8", "Kafa noktasi",&cfg.headDot,   offE));
        card_end();
        c.advance(0, h);
    }

    /* sag ust: Cizim [3 slider] */
    {
        const float h = card_h({ 44, 44, 44 });
        card_begin("drw", "Cizim", IC_PEN, c.x[1], c.y[1], c.w, h, false);
        mark(slider("s1", "Cizim mesafesi",   &cfg.espDist,   20.f, 500.f, "%.0f"));
        mark(slider("s2", "Dolgu saydamligi", &cfg.fillA,     0.f,  1.f,   "%.2f"));
        mark(slider("s3", "FOV cemberi",      &cfg.circleFov, 1.f,  30.f,  "%.1f"));
        card_end();
        c.advance(1, h);
    }

    /* sag alt: ESP anahtari [1 toggle] */
    {
        const float h = card_h({ 32 });
        card_begin("esk", "ESP anahtari", IC_BOX, c.x[1], c.y[1], c.w, h, false);
        mark(toggle("t1", "Tus basiliyken ESP", &cfg.espKey));
        card_end();
        c.advance(1, h);
    }
}

/* ---- 2: Diger ---- */
static void page_diger(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    const bool offH = !off_ok("health");
    const bool offV = !off_ok("speed");

    /* sol ust: Oyuncu [hpLock, posMem(offset yok)] */
    {
        const float h = card_h({ 32, 32 });
        card_begin("ply", "Oyuncu", IC_PERSON, c.x[0], c.y[0], c.w, h, offH);
        mark(toggle("t1", "Can sabitleme", &cfg.hpLock, offH));
        mark(toggle("t2", "Pozisyon hatirla", &cfg.posMem, true));  /* offset yok */
        card_end();
        c.advance(0, h);
    }

    /* sol alt: Hiz [speed + carpan] */
    {
        const float h = card_h({ 32, 44 });
        card_begin("spd", "Hiz", IC_BOLT, c.x[0], c.y[0], c.w, h, offV);
        mark(toggle("t1", "Hiz ac", &cfg.speed, offV));
        mark(slider("s1", "Carpan", &cfg.speedVal, 1.f, 8.f, "%.1f", offV));
        card_end();
        c.advance(0, h);
    }

    /* sag: Pozisyon [posMem + Kaydet/Geri yukle] - offset yok */
    {
        const float h = card_h({ 32, 32 });
        card_begin("pos", "Pozisyon", IC_PIN, c.x[1], c.y[1], c.w, h, true);
        mark(toggle("t1", "Pozisyon hatirla", &cfg.posMem, true));
        {
            const float bw = (c.w - 2.f * (px(1) + px(12)) - px(8)) * 0.5f;
            if (button("b1", "Kaydet", false, bw, 0.f, true)) {}
            if (button("b2", "Geri yukle", false, bw, bw + px(8), true)) {}
            row_next();
        }
        card_end();
        c.advance(1, h);
    }
}

/* ---- 3: Configs (offset tablosu Sistem'e tasindi) ---- */
static void page_configs(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    const float hc = card_h({ 32 });   /* Menu / Config ayni yukseklik */

    /* sol ust: Menu [menuKey] */
    {
        card_begin("mnu", "Menu", IC_LIST, c.x[0], c.y[0], c.w, hc, false);
        mark(keybind("k1", "Menu tusu", &cfg.menuKey));
        card_end();
        c.advance(0, hc);
    }

    /* sol alt: Config [Kaydet/Yukle/Sifirla] */
    {
        card_begin("cfg", "Config", IC_DISK, c.x[0], c.y[0], c.w, hc, false);
        {
            const float gap = px(8);
            const float bw = (c.w - 2.f * (px(1) + px(12)) - 2.f * gap) / 3.f;
            if (button("b1", "Kaydet", true,  bw, 0.f)) {
                cfg_save(); g_dirty = false; Note("[config] kaydedildi");
            }
            if (button("b2", "Yukle", false, bw, bw + gap)) {
                cfg_load(); g_dirty = false; Note("[config] yuklendi");
            }
            if (button("b3", "Sifirla", false, bw, 2.f * (bw + gap))) {
                Cfg e{}; cfg = e; cfg_save(); g_dirty = false;
                Note("[config] sifirlandi");
            }
            row_next();
        }
        card_end();
        c.advance(0, hc);
    }

    /* sag: Log - sol sutunun toplam yuksekligine esit (2*hc + 16) */
    {
        const float h = hc * 2.f + px(16);
        card_begin("log", "Log", IC_LINES, c.x[1], c.y[1], c.w, h, false);
        card_inner(c.x[1], c.y[1], c.w);
        log_card(h);
        card_end();
        c.advance(1, h);
    }
}

/* ---- 4: Sistem (loader baglantisi + offset tablosu) ---- */
static void page_sistem(float x, float y, float w)
{
    Cols c;
    c.begin(x, y, w);

    char b[64];

    /* sol: Baglanti karti - durum / pid / acknex tabani / alan / entity
       + Yeniden coz (ZF_REQ_RESCAN) / Cikar (ZF_REQ_EJECT) */
    {
        const float h = card_h({ 32, 32, 32, 32, 32, 32 });
        card_begin("cn", "Baglanti", IC_BOLT, c.x[0], c.y[0], c.w, h, false);
        if (g_cs.ok) {
            const bool stEmpty = !g_cs.status[0];
            info_row("Durum", stEmpty ? "Bagli" : g_cs.status,
                     stEmpty ? col::ok : col::text);
            snprintf(b, sizeof(b), "%u", g_cs.pid);
            info_row("PID", b, col::text);
            snprintf(b, sizeof(b), "0x%llX",
                     (unsigned long long)g_cs.ackBase);
            info_row("acknex.dll tabani", b, col::text);
            snprintf(b, sizeof(b), "%u/6", g_cs.fields);
            info_row("Cozulen alan", b,
                     g_cs.fields == 6 ? col::ok : col::warn);
            snprintf(b, sizeof(b), "%u", g_cs.entity);
            info_row("Entity", b, col::text);
        } else {
            info_row("Durum",     "LOADER YOK", col::warn);
            info_row("PID",       "-", col::muted);
            info_row("acknex.dll tabani", "-", col::muted);
            info_row("Cozulen alan", "-", col::muted);
            info_row("Entity",    "-", col::muted);
        }
        {
            /* loader yokken iki buton da devre disi (spec) */
            const float gap = px(8);
            const float bw = (c.w - 2.f * (px(1) + px(12)) - gap) * 0.5f;
            if (button("rs", "Yeniden coz", false, bw, 0.f, !g_cs.ok))
                ctl_req_rescan();
            if (button("ej", "Cikar", false, bw, bw + gap, !g_cs.ok))
                ctl_req_eject();
            row_next();
        }
        card_end();
        c.advance(0, h);
    }

    /* sag: Offset tablosu (Configs'ten tasinan, 8 satir x 20 + 4) */
    {
        const float h = card_h({ 20, 20, 20, 20, 20, 20, 20, 20 });
        card_begin("ofs", "Offset tablosu", IC_TABLE, c.x[1], c.y[1], c.w, h, false);
        card_inner(c.x[1], c.y[1], c.w);
        offset_tablosu(g_ciy);
        card_end();
        c.advance(1, h);
    }
}

} /* namespace ui */
