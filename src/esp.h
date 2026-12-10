#pragma once
/* esp.cpp - FAZ 5 ESP (SAGLIKSIZ CEKIRDEK)
   Filtreler:  sinif bayti == ref (player varsa o, yoksa me) sinifi
               ptr != me, ptr != player
               kameraya uzaklik > 30 birim
   KAPALI kalanlar (offset yoksa): can bari (hp=), takim rengi (team=),
   ceset eleme (dead=). offsets.ini'ye yazilmadikca CIZILMEZ. */
#include <cstdint>

struct EspStat {
    int   nodes;     /* yuruyen node sayisi */
    int   ents;      /* filtrede kalan entity */
    int   drawn;     /* ekrana cizilen */
    int   status;    /* 0 = ok, 2 = referans yok (me ve player 0) */
    float fpsAvg;    /* son 10 sn penceresi */
    float fpsMin;    /* son 10 sn en kotu kare -> fps */
    int   menuOpen;  /* olcum aninda menu acik miydi */
};
extern EspStat g_esp;

/* her gorunur karede cagrilir: tarama + fps + istatistik logu */
void esp_frame(uint64_t pid, bool menuOpen);

/* pencere gizlendiginde cagrilir: 10 sn fps penceresini sifirla
   (gizliyken kare uretilmez, gecen sure olcumu bozar - fpsOrt sahte dusuk cikar) */
void esp_fps_reset(void);

/* ImGui NewFrame icinde cagrilir: kutu / mesafe / snapline / (offset varsa) bar */
void esp_draw(void);
