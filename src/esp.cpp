/* ============================================================
   esp.cpp - FAZ 5 ESP (SAGLIKSIZ CEKIRDEK)
   Kanit kaynagi: docs/acknex_anchors.md 3) + 4b/4d + 4g
     liste basi = acknex_base + 0x265E6C (ilk node POINTERI)
     arena      = [base+0x265E70, base+0x265E74)
     next       = +0x04, sinif = ilk dword'un ust bayti (0x04/0x05)
     pozisyon   = +0x28..+0x30 int fixed-point, /1024 = dunya birimi
     kamera     = aktif view anchor +0x28 (ayni layout)
   KURALLAR:
   - Entity basina TEK 0x100 bayt blok okuma (IOCTL sayisi dusuk tutulur).
   - Sadece dogrulanmis alanlar kullanilir; TAHMIN YOK.
   - offsets.ini anahtarlari (HEX, entity-relative):
       team=<off>  -> takim rengi (dost/dusman) aktif
       hp=<off>    -> can bari + health<=0 filtresi aktif
       dead=<off>  -> bu bit flags icindeyse ceset, ele
     Yoksa / sifirsa o ozellik KAPALI (bar cizilmez, satir disabled).
   - Dump: C:\zula\esp_dump.on varsa 10 sn'de bir C:\zula\esp_dump.txt'ye
     ham blok (+0x40..+0xFC, 4 bayt adim = 48 dword) yazilir.
     Pozisyon alani AYRI etiketle (p28=) verilir - diff'te d40= kismi
     kullanilir, p28 atlanir.
   ============================================================ */
#include <Windows.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdarg>
#include <cstdlib>

#include "imgui.h"
#include "mem.h"
#include "shared_ctl.h"
#include "esp.h"

#define ESP_MAX    64          /* guvenlik: en fazla 64 halka */
#define ESP_BLK    0x100       /* entity basina TEK okuma */
#define ESP_H      1.8f        /* kutu yuksekligi (birim - mac testinde kalibre) */
#define ESP_DUMPON "C:\\zula\\esp_dump.on"
#define ESP_DUMPTX "C:\\zula\\esp_dump.txt"

EspStat g_esp = {};

/* ---- offsets.ini'den okunan entity alanlari (0 = YOK -> ozellik kapali) ---- */
static uint32_t g_oTeam = 0, g_oHp = 0, g_oDead = 0;
static bool     g_iniDone = false;
static bool     g_logIni = false;

/* ---- referans (sinif bayti) + kamera ---- */
static uint64_t g_me = 0, g_pl = 0, g_ref = 0;
static uint32_t g_cls = 0;
static int      g_refTeam = 0;
static float    g_cam[3] = { 0, 0, 0 };
static bool     g_camOk = false;
static float    g_view[16], g_proj[16];
static bool     g_matOk = false;

/* ---- tarama sonucu ---- */
struct Ent {
    uint32_t addr, flags;
    float    x, y, z, dist;
    int      hp, team;
    bool     hOk, fOk;        /* head/feet W2S basarili mi */
    ImVec2   hd, ft;
};
static Ent g_e[ESP_MAX];
static int g_nE = 0;

/* ---- log durumlari ---- */
static bool     g_logRef2 = false;    /* scan=2 bir kez loglanir */
static bool     g_logCls = false;
static ULONGLONG g_dumpT0 = 0;
static double   g_fpsT0 = 0;         /* QPC ms: 10sn penceresi (tick degil) */
static int      g_fpsN = 0;
static float    g_fpsMaxMs = 0.f;
static double   g_fpsLast = 0;       /* son kare zamani (QPC ms) */
static ULONGLONG g_scanT0 = 0;        /* tarama baslangici (ms) */
static double   g_scanSum = 0;        /* tarama suresi toplami */
static int      g_scanN = 0;          /* tarama sayisi */
static int      g_clsSame = 0;        /* sinif eslesen node (son kare) */
static int      g_clsFar = 0;         /* sinif + mesafe gecen (son kare) */

/* QPC ms - GetTickCount64 ~15.6ms cozunurlukte, hizli karelerde
   (5.6ms) "ms>0" kosulu kareleri eleyip fps sayacini 64/s'ye
   sabitliyordu. QPC ile gercek kare sayisi olculur. */
static double qpc_ms(void)
{
    static LARGE_INTEGER f = { 0 };
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

/* pencere gizlendiginde: fps penceresini sifirla (gizliyken sure akmaya
   devam ederse olcum penceresi 54 sn'ye uzar -> fpsOrt sahte dusuk cikar) */
void esp_fps_reset(void)
{
    g_fpsT0 = 0;
    g_fpsLast = 0;
    g_fpsN = 0;
    g_fpsMaxMs = 0.f;
    g_scanT0 = 0;
    g_scanSum = 0;
    g_scanN = 0;
}

/* tarama bitti: suresi biriktir (fps blok'unda ortalamasi loglanir) */
static void scan_end(void)
{
    if (!g_scanT0) return;
    g_scanSum += (double)(GetTickCount64() - g_scanT0);
    g_scanN++;
    g_scanT0 = 0;
}

/* ---- yardimcilar ---- */
static uint32_t blk32(const uint8_t* b, int off)
{
    uint32_t v = 0;
    memcpy(&v, b + off, 4);
    return v;
}
static int32_t blki32(const uint8_t* b, int off)
{
    int32_t v = 0;
    memcpy(&v, b + off, 4);
    return v;
}
static void elog(const char* fmt, ...)
{
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    FILE* f = fopen("C:\\zula\\overlay.log", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, b);
        fclose(f);
    }
}

/* offsets.ini: team=/hp=/dead= (HEX) */
static void ini_load(void)
{
    if (g_iniDone) return;
    g_iniDone = true;
    FILE* f = fopen("C:\\zula\\offsets.ini", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char key[64] = "", val[64] = "";
        if (sscanf(line, "%63[^= \r\n]=%63s", key, val) != 2) continue;
        uint32_t v = (uint32_t)strtoul(val, NULL, 16);   /* hex */
        if (!strcmp(key, "team"))       g_oTeam = v;
        else if (!strcmp(key, "hp"))    g_oHp   = v;
        else if (!strcmp(key, "dead"))  g_oDead = v;
    }
    fclose(f);
    if (!g_logIni) {
        g_logIni = true;
        elog("[esp] offsets: team=0x%X hp=0x%X dead=0x%X (0 = ozellik kapali)",
             g_oTeam, g_oHp, g_oDead);
        if (!g_oHp)   elog("[esp] can bari KAPALI - hp offset yok");
        if (!g_oTeam) elog("[esp] takim rengi KAPALI - team offset yok");
        if (!g_oTeam) elog("[esp] isim KAPALI - isim offset yok");
    }
}

/* W2S: kendi matematisimiz (vec_to_screen external'dan cagirilamaz).
   vp = view * proj (row-vector: v' = v * view * proj, D3D klasigi). */
static bool w2s(float x, float y, float z, ImVec2& o)
{
    if (!g_matOk) return false;
    float vp[4][4];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float s = 0.f;
            for (int k = 0; k < 4; k++) s += g_view[i * 4 + k] * g_proj[k * 4 + j];
            vp[i][j] = s;
        }
    float cx = x * vp[0][0] + y * vp[1][0] + z * vp[2][0] + vp[3][0];
    float cy = x * vp[0][1] + y * vp[1][1] + z * vp[2][1] + vp[3][1];
    float cw = x * vp[0][3] + y * vp[1][3] + z * vp[2][3] + vp[3][3];
    if (cw < 0.01f) return false;
    ImVec2 ds = ImGui::GetIO().DisplaySize;
    o.x = (cx / cw * 0.5f + 0.5f) * ds.x;
    o.y = (1.f - (cy / cw * 0.5f + 0.5f)) * ds.y;
    return true;
}

/* ---- dump (ham kanit): d40 = +0x40..+0xFC, 48 dword, 4 bayt adim ---- */
static void dump_line(FILE* df, const char* tag, uint32_t addr,
                      const uint8_t* b)
{
    if (!df) return;
    uint32_t hdr = blk32(b, 0x00), fl = blk32(b, 0x1C);
    int32_t p28[6];
    memcpy(p28, b + 0x28, 24);            /* +0x28..+0x3C = POZISYON BLOGU */
    fprintf(df, "%s addr=0x%08X cls=%02X fl=%08X next=0x%08X "
                "p28=%d,%d,%d,%d,%d,%d pos=%.3f,%.3f,%.3f d40=",
            tag, addr, hdr >> 24, fl, blk32(b, 0x04),
            p28[0], p28[1], p28[2], p28[3], p28[4], p28[5],
            p28[0] / 1024.f, p28[1] / 1024.f, p28[2] / 1024.f);
    for (int i = 0; i < 48; i++)          /* +0x40..+0xFC */
        fprintf(df, "%s%d", i ? "," : "", blki32(b, 0x40 + i * 4));
    fputc('\n', df);
}

/* ================= ANA TARAMA ================= */
void esp_frame(uint64_t pid, bool menuOpen)
{
    ini_load();

    /* ---- fps: 10 sn penceresi (QPC) ---- */
    ULONGLONG now = GetTickCount64();
    double nowq = qpc_ms();
    if (!g_fpsT0) g_fpsT0 = nowq;
    float ms = 0.f;
    if (g_fpsLast > 0.0) ms = (float)(nowq - g_fpsLast);
    g_fpsLast = nowq;
    if (ms >= 0.f && ms < 5000.f) {
        g_fpsN++;
        if (ms > g_fpsMaxMs) g_fpsMaxMs = ms;
    }
    if (nowq - g_fpsT0 >= 10000.0) {
        double elq = nowq - g_fpsT0;
        float el = (float)elq;
        g_esp.fpsAvg = g_fpsN > 0 ? (g_fpsN * 1000.f / el) : 0.f;
        g_esp.fpsMin = g_fpsMaxMs > 0.f ? (1000.f / g_fpsMaxMs) : 0.f;
        g_esp.menuOpen = menuOpen ? 1 : 0;
        /* kamera durumu kaniti: aktif view pan/tilt (derece) + ham int */
        int32_t pv = 0, tv = 0;
        bool k1 = false, k2 = false;
        if (g_off.viewAnchor) {
            pv = (int32_t)mem_read32(pid, g_off.viewAnchor + 0x34, &k1);
            tv = (int32_t)mem_read32(pid, g_off.viewAnchor + 0x38, &k2);
        }
        char pvs[16], tvs[16];
        snprintf(pvs, sizeof(pvs), k1 ? "%d" : "NA", (int)pv);
        snprintf(tvs, sizeof(tvs), k2 ? "%d" : "NA", (int)tv);
        /* maliyet kaniti: IOCTL sayisi + tarama suresi (son 10 sn ort) */
        static uint32_t lastIo = 0;
        uint32_t ioNow = mem_reads();
        uint32_t io = ioNow - lastIo;
        lastIo = ioNow;
        float scanMs = g_scanN ? (float)(g_scanSum / g_scanN) : 0.f;
        elog("[fps] 10sn: kare=%d fpsOrt=%.1f fpsMin=%.1f menu=%d ent=%d node=%d "
             "status=%d pan=%.2f tilt=%.2f pv=%s tv=%s cls=%02X same=%d far=%d "
             "io=%d scan=%.1fms",
             g_fpsN, g_esp.fpsAvg, g_esp.fpsMin, g_esp.menuOpen,
             g_nE, g_esp.nodes, g_esp.status,
             (k1 && k2) ? pv / 1024.f : 0.f, (k1 && k2) ? tv / 1024.f : 0.f,
             pvs, tvs, g_cls, g_clsSame, g_clsFar, (int)io, scanMs);
        g_fpsT0 = nowq;
        g_fpsN = 0;
        g_fpsMaxMs = 0.f;
        g_scanSum = 0;
        g_scanN = 0;
    }
    g_scanT0 = GetTickCount64();      /* tarama basi (scan_end ile kapanir) */

    /* ---- dump tetigi ---- */
    bool dumpDue = (GetFileAttributesA(ESP_DUMPON) != INVALID_FILE_ATTRIBUTES) &&
                   (now - g_dumpT0 >= 10000);
    if (dumpDue) g_dumpT0 = now;
    FILE* df = dumpDue ? fopen(ESP_DUMPTX, "a") : NULL;

    g_nE = 0;
    g_esp.nodes = 0;
    g_esp.ents = 0;
    g_esp.drawn = 0;

    if (!g_off.base) {
        g_esp.status = 2;
        g_scanT0 = 0;                 /* tarama yok - ortalamaya yazma */
        if (df) fclose(df);
        return;
    }

    /* ---- referans: player -> me dususu (FAZ 4 karari) ---- */
    g_me = g_off.me;
    g_pl = g_off.player;
    g_ref = g_pl ? g_pl : g_me;
    if (!g_ref) {
        g_esp.status = 2;
        g_scanT0 = 0;
        if (!g_logRef2) {
            g_logRef2 = true;
            elog("[esp] scan=2 - me ve player 0, referans yok");
        }
        if (df) fclose(df);
        return;
    }
    g_logRef2 = false;
    g_esp.status = 0;

    /* referans blogu -> sinif bayti (me ile AYNI sinif) */
    uint8_t refBlk[ESP_BLK];
    if (!mem_read(pid, g_ref, refBlk, ESP_BLK)) {
        g_esp.status = 2;
        g_scanT0 = 0;
        if (!g_logCls) { g_logCls = true; elog("[esp] referans blogu okunamadi 0x%llX", (unsigned long long)g_ref); }
        if (df) fclose(df);
        return;
    }
    g_cls = refBlk[3];                     /* ilk dword ust bayti */
    if (df) dump_line(df, "R", (uint32_t)g_ref, refBlk);
    if (g_me && g_pl && g_me != g_pl) {
        uint8_t mb[ESP_BLK];
        if (mem_read(pid, g_me, mb, ESP_BLK) && df) dump_line(df, "M", (uint32_t)g_me, mb);
    }

    /* ---- kamera: aktif view anchor +0x28 (4d), yoksa me +0x28 ---- */
    g_camOk = false;
    uint64_t camSrc = g_off.viewAnchor ? g_off.viewAnchor : g_me;
    if (camSrc) {
        uint8_t cb[ESP_BLK];
        if (mem_read(pid, camSrc, cb, ESP_BLK)) {
            g_cam[0] = blki32(cb, 0x28) / 1024.f;
            g_cam[1] = blki32(cb, 0x2C) / 1024.f;
            g_cam[2] = blki32(cb, 0x30) / 1024.f;
            g_camOk = true;
        }
    }

    /* ---- matrisler (W2S) ---- */
    g_matOk = false;
    if (g_off.matView && g_off.matProj) {
        if (mem_read(pid, g_off.matView, g_view, 64) &&
            mem_read(pid, g_off.matProj, g_proj, 64))
            g_matOk = true;
    }

    /* ---- liste yuruyusu ---- */
    bool ok = false;
    uint32_t head = mem_read32(pid, g_off.base + 0x265E6C, &ok);
    uint32_t mn = mem_read32(pid, g_off.base + 0x265E70, &ok);
    uint32_t mx = mem_read32(pid, g_off.base + 0x265E74, &ok);
    if (!ok || !head) {
        scan_end();
        if (df) fclose(df);
        return;
    }

    g_clsSame = 0;
    g_clsFar = 0;
    uint32_t e = head;
    for (int i = 0; i < ESP_MAX && e; i++) {
        if (mn && (e < mn || e >= mx)) break;      /* arena disi -> dur */
        uint8_t b[ESP_BLK];
        if (!mem_read(pid, e, b, ESP_BLK)) break;  /* TEK 0x100 blok */
        g_esp.nodes++;

        uint32_t hdr = blk32(b, 0x00);
        uint32_t cls = hdr >> 24;
        uint32_t nxt = blk32(b, 0x04);
        uint32_t fl  = blk32(b, 0x1C);

        if (dumpDue) {
            char tag[8];
            snprintf(tag, sizeof(tag), (e == g_ref) ? "E*" : "E");
            dump_line(df, tag, e, b);
        }

        /* filtreler */
        if (cls == g_cls) g_clsSame++;
        bool pass = (cls == g_cls)              /* sinif bayti == ref sinifi */
                    && (e != g_me) && (e != g_pl);   /* ptr != me / player */
        float dist = 0.f;
        if (pass && g_camOk) {
            float x = blki32(b, 0x28) / 1024.f;
            float y = blki32(b, 0x2C) / 1024.f;
            float z = blki32(b, 0x30) / 1024.f;
            float dx = x - g_cam[0], dy = y - g_cam[1], dz = z - g_cam[2];
            dist = sqrtf(dx * dx + dy * dy + dz * dz);
            if (dist <= 30.f) pass = false;      /* kameraya 30 birimden yakin = kendim */
        }
        if (pass) g_clsFar++;
        if (pass && g_oDead && (g_oDead < ESP_BLK) && (fl & g_oDead))
            pass = false;                        /* ceset bayragi */

        int hp = 0, team = 0;
        if (pass && g_oHp && g_oHp + 4 <= ESP_BLK) {
            hp = blki32(b, g_oHp);
            if (hp <= 0) pass = false;           /* health <= 0 ele */
        }
        if (g_oTeam && g_oTeam + 4 <= ESP_BLK)
            team = blki32(b, g_oTeam);

        if (pass && g_nE < ESP_MAX) {
            Ent& E = g_e[g_nE++];
            E.addr = e;
            E.flags = fl;
            E.x = blki32(b, 0x28) / 1024.f;
            E.y = blki32(b, 0x2C) / 1024.f;
            E.z = blki32(b, 0x30) / 1024.f;
            E.dist = dist;
            E.hp = hp;
            E.team = team;
            E.hOk = w2s(E.x, E.y, E.z + ESP_H, E.hd);
            E.fOk = w2s(E.x, E.y, E.z, E.ft);
        }

        if (!nxt || nxt == e) break;
        e = nxt;
    }

    /* takim referansi: ref entity'nin degeri (dost taraf) */
    if (g_oTeam) {
        uint8_t rb[ESP_BLK];
        if (mem_read(pid, g_ref, rb, ESP_BLK) && g_oTeam + 4 <= ESP_BLK)
            g_refTeam = blki32(rb, g_oTeam);
    }

    g_esp.ents = g_nE;
    ctl_entities(g_nE);
    scan_end();
    if (df) fclose(df);
}

/* ================= CIZIM ================= */
void esp_draw(void)
{
    if (!g_nE) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 ds = ImGui::GetIO().DisplaySize;

    static const ImU32 colEnemy  = IM_COL32(255, 64, 64, 255);
    static const ImU32 colFriend = IM_COL32(64, 255, 128, 255);
    static const ImU32 colPlain  = IM_COL32(255, 230, 80, 255);
    static const ImU32 colSnap   = IM_COL32(255, 255, 255, 110);

    for (int i = 0; i < g_nE; i++) {
        Ent& E = g_e[i];
        if (!E.fOk && !E.hOk) continue;
        g_esp.drawn++;

        ImU32 col = g_oTeam ? ((E.team == g_refTeam) ? colFriend : colEnemy)
                            : colPlain;

        if (E.hOk && E.fOk) {
            float hgt = E.ft.y - E.hd.y;
            if (hgt > 2.f) {
                float w = hgt * 0.5f;
                float cx = (E.hd.x + E.ft.x) * 0.5f;
                dl->AddRect(ImVec2(cx - w, E.hd.y), ImVec2(cx + w, E.ft.y),
                            col, 0.f, 0, 1.5f);
            }
        }
        /* snapline: ekran altindan ayaga */
        if (E.fOk)
            dl->AddLine(ImVec2(ds.x * 0.5f, ds.y), E.ft, colSnap, 1.f);
        /* mesafe */
        if (E.fOk) {
            char t[32];
            snprintf(t, sizeof(t), "%.0fm", E.dist);
            dl->AddText(ImVec2(E.ft.x + 6.f, E.ft.y + 2.f), col, t);
        }
        /* can bari: SADECE hp offset varsa (yoksa hic cizilmez) */
        if (g_oHp && E.fOk && E.hOk) {
            float hgt = E.ft.y - E.hd.y;
            if (hgt > 2.f) {
                float denom = (E.hp > 100) ? (float)E.hp : 100.f;
                float frac = (float)E.hp / denom;
                if (frac < 0.f) frac = 0.f;
                if (frac > 1.f) frac = 1.f;
                float bx = (E.hd.x + E.ft.x) * 0.5f - hgt * 0.5f - 6.f;
                dl->AddRectFilled(ImVec2(bx, E.hd.y), ImVec2(bx + 3.f, E.ft.y),
                                  IM_COL32(0, 0, 0, 180));
                dl->AddRectFilled(ImVec2(bx, E.ft.y - hgt * frac),
                                  ImVec2(bx + 3.f, E.ft.y),
                                  IM_COL32(80, 220, 80, 255));
            }
        }
    }
}
