#pragma once
/* esp.cpp - yeni sozlesme (spec)
   API: esp_resolve / esp_frame / aim_frame (+ cizim/fps yardimcilari)
   Bellek duzeni: docs/acknex_anchors.md + spec tablosu (hepsi acknex.dll
   tabanina gore). Tum konum/acı degerleri sabit nokta:
   gercek deger = ham / 1024.0f.
   Tum yorumlar ASCII-only. */
#include <cstdint>

/* kabul edilen tek bir entity (spec ortak yapisi) */
struct Ent {
    uint64_t ptr;      /* node adresi (32-bit oyun -> ust baytlar 0) */
    float    x, y, z;  /* dunya birimi (fixed-point /1024) */
    int32_t  hp;       /* offsets.ini hp= yoksa 0 -> bar CIZILMEZ */
    int32_t  team;     /* offsets.ini team= yoksa 0 -> TEK RENK */
    int32_t  cls;      /* sinif bayti (dump/tani) */
    int32_t  score;    /* F3: model kümesinde +2, hp aralığında +1; >=2 OYUNCU */
};

struct EspStat {
    int   nodes;     /* yuruyen node sayisi (son kare) */
    int   ents;      /* filtrede kalan entity */
    int   drawn;     /* ekrana cizilen */
    int   status;    /* 0 ok, 1 matris eksik, 2 taban/liste yok */
    float fpsAvg;    /* son 10 sn penceresi */
    float fpsMin;    /* son 10 sn en kotu kare -> fps */
    int   menuOpen;  /* olcum aninda menu acik miydi */
};
extern EspStat g_esp;

/* sozlesme: 0 basarili, 1 matris eksik, 2 taban/liste yok.
   Tek karede: taban -> me/player (LOG) -> matris -> kamera ->
   liste yuruyusu (baskin sinif burada uretilir). */
int  esp_resolve(void);

/* her gorunur karede (ImGui NewFrame ONCESI): resolve + fps + log */
void esp_frame(void);

/* DwmFlush() DONUSUNDEN HEMEN SONRA cagrilir: hedef sec + pan/tilt yaz */
void aim_frame(void);

/* pencere gizlendiginde cagrilir: 10 sn fps penceresini sifirla */
void esp_fps_reset(void);

/* ImGui NewFrame SONRASI: kutu / mesafe / snapline / (offset varsa) bar */
void esp_draw(void);
