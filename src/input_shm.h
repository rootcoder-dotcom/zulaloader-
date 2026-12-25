/* input_shm.h - ZulaHelper <-> dinput8 proxy ortak bellek sozlesmesi.
   Overlay (x64) olusturur; oyundaki x86 dinput8 proxy'si acar.
   Amac: menu ACIKKEN proxy oyunun DirectInput verisini sifirlar ve
   gercek fare deltalarini buradan overlay'e verir. Boylece:
     - odak calinmaz (3D reset riski yok),
     - BlockInput gerekmez,
     - tiklamalar/kamera hareketi oyuna GECMEZ. */
#pragma once

#define ZIN_MAGIC 0x5A494E31u   /* 'ZIN1' */
#define ZIN_VER   4u            /* v4: btnL/btnR/btnM/btn_ver (FAZ 1 #1) */
#define ZIN_NAME  L"Local\\zula_input_v1"

#pragma pack(push, 4)
struct ZinShm {
    unsigned int magic;        /* ZIN_MAGIC (overlay yazar) */
    unsigned int ver;          /* ZIN_VER */
    volatile int menu_open;    /* overlay -> proxy: 1 = menu acik */
    volatile unsigned int hb;  /* overlay: GetTickCount() her kare (proxy 1.5sn timeout) */
    volatile int dx;           /* proxy -> overlay: birikmis fare delta X */
    volatile int dy;           /* proxy -> overlay: birikmis fare delta Y */
    volatile int wheel;        /* proxy -> overlay: birikmis tekerlek (120 = 1 tik) */
    volatile int shim_ver;     /* proxy -> overlay: 1 = proxy bagli */
    volatile int shim_seen;    /* proxy tani: sifirlanan GetDeviceState sayisi */
    volatile int shim_dx;      /* proxy tani: son delta */
    volatile int shim_dy;
    volatile unsigned int shim_tick; /* proxy: son sifirlama zamani */
    volatile int btnL;          /* stub -> overlay: orijinal GAKS(VK_LBUTTON) */
    volatile int btnR;          /* stub -> overlay: orijinal GAKS(VK_RBUTTON) */
    volatile int btnM;          /* stub -> overlay: orijinal GAKS(VK_MBUTTON) */
    volatile int btn_ver;       /* stub: yayinci thread calisiyor (1) */
    volatile int reserved[4];
};
#pragma pack(pop)
