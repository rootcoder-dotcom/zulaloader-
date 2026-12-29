/* ============================================================
   ui_state.cpp - ZULA UI v1 arka ucu (overlay sureci)
   Eski cheat.cpp'den tasinan veri + dosya/config/log katmani.
   Sembol sahipligi:
     cfg         -> Cfg (ui_theme.h)
     g_uioff     -> Offs (offset tablosu; mem.cpp'deki Zoff g_off ile
                    CAKISMAZ - ayri isim)
     g_log       -> menu log karti (son 40000 bayt)
     g_pid/g_open-> overlay.cpp'de tanimli (extern)
   ============================================================ */
#include "ui_widgets.h"
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

/* ================= paylasilan durum ================= */
Cfg         cfg;
Offs        g_uioff;
std::string g_log;
std::mutex  g_logMtx;

/* ================= log ================= */
#define LOG_CAP 40000

static void log_push(const char* b)
{
    std::lock_guard<std::mutex> lk(g_logMtx);   /* hotkey thread de yazar */
    g_log += b;
    g_log += "\n";
    if (g_log.size() > LOG_CAP) g_log.erase(0, g_log.size() - LOG_CAP);

    FILE* f = fopen("C:\\zula\\cheat.log", "a");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d] %s\n", t.wHour, t.wMinute, t.wSecond, b);
        fclose(f);
    }
}

void Note(const char* fmt, ...)
{
    char b[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    log_push(b);
}

/* ================= offset tablosu (offsets.ini) =================
   Yalnizca anahtar varsa doldurulur; yoksa 0 kalir -> off_ok false ->
   menu "offset yok" gosterir (sigin ama gercek). */
static void ui_off_init()
{
    g_uioff = Offs{};
    FILE* f = fopen("C:\\zula\\offsets.ini", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r')) line[--l] = 0;
        if (!line[0] || line[0] == '#' || line[0] == 'v') continue;
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        uintptr_t v = (uintptr_t)strtoull(eq + 1, nullptr, 0);
        if      (!strcmp(line, "speed"))  g_uioff.speed  = v;
        else if (!strcmp(line, "recoil")) g_uioff.recoil = v;
        else if (!strcmp(line, "ammo"))   g_uioff.ammo   = v;
        else if (!strcmp(line, "team") || !strcmp(line, "teamOff")) g_uioff.team = v;
        else if (!strcmp(line, "health")) g_uioff.health = v;
        else if (!strcmp(line, "list"))   { g_uioff.list = v; g_uioff.fromIni = true; }
    }
    fclose(f);
}

/* ================= config (C:\zula\cheat.ini) ================= */
static const char* CFG_PATH = "C:\\zula\\cheat.ini";

void cfg_save()
{
    std::ofstream f(CFG_PATH, std::ios::trunc);
    if (!f) return;
    f << "esp="      << (cfg.esp      ? 1 : 0) << "\n"
      << "teamMode=" << (cfg.teamMode < 0 || cfg.teamMode > 2 ? 1 : cfg.teamMode) << "\n"
      << "whMode="   << (cfg.whMode < 0 || cfg.whMode > 2 ? 0 : cfg.whMode) << "\n"
      << "espDebug=" << (cfg.espDebug ? 1 : 0) << "\n"
      << "migrated=1\n"
      << "aim="      << (cfg.aim      ? 1 : 0) << "\n"
      << "noRecoil=" << (cfg.noRecoil ? 1 : 0) << "\n"
      << "ammo="     << (cfg.ammo     ? 1 : 0) << "\n"
      << "speed="    << (cfg.speed    ? 1 : 0) << "\n"
      << "fov="      << cfg.fov      << "\n"
      << "speedVal=" << cfg.speedVal << "\n"
      /* Gorsel */
      << "box="      << (cfg.box      ? 1 : 0) << "\n"
      << "nm="       << (cfg.nm       ? 1 : 0) << "\n"
      << "dist="     << (cfg.dist     ? 1 : 0) << "\n"
      << "hpBar="    << (cfg.hpBar    ? 1 : 0) << "\n"
      << "teamColor="<< (cfg.teamColor? 1 : 0) << "\n"
      << "snapline=" << (cfg.snapline ? 1 : 0) << "\n"
      << "headDot="  << (cfg.headDot  ? 1 : 0) << "\n"
      << "espDist="  << cfg.espDist   << "\n"
      << "circle="   << (cfg.circle   ? 1 : 0) << "\n"
      << "circleFov="<< cfg.circleFov << "\n"
      << "fillA="    << cfg.fillA     << "\n"
      /* Nisan */
      << "aimSmooth="<< (cfg.aimSmooth? 1 : 0) << "\n"
      << "aimHead="  << (cfg.aimHead  ? 1 : 0) << "\n"
      << "aimTeam="  << (cfg.aimTeam  ? 1 : 0) << "\n"
      << "aimHold="  << (cfg.aimHold  ? 1 : 0) << "\n"
      << "aimPredict="<< (cfg.aimPredict? 1 : 0) << "\n"
      << "aimVis="   << (cfg.aimVis   ? 1 : 0) << "\n"
      << "aimSmoothAmt=" << cfg.aimSmoothAmt << "\n"
      << "rapidFire="<< (cfg.rapidFire? 1 : 0) << "\n"
      << "trigger="  << (cfg.trigger  ? 1 : 0) << "\n"
      << "crosshair="<< (cfg.crosshair? 1 : 0) << "\n"
      << "fullbright="<< (cfg.fullbright? 1 : 0) << "\n"
      << "thirdPerson="<< (cfg.thirdPerson? 1 : 0) << "\n"
      << "hpValue="  << cfg.hpValue << "\n"
      << "saveX="    << cfg.saveX << "\n"
      << "saveY="    << cfg.saveY << "\n"
      << "saveZ="    << cfg.saveZ << "\n"
      << "hasSaved=" << (cfg.hasSaved ? 1 : 0) << "\n"
      << "aimTarget="<< cfg.aimTarget << "\n"
      << "aimKey="   << cfg.aimKey    << "\n"
      << "aimRange=" << cfg.aimRange  << "\n"
      << "aimTilt="  << cfg.aimTilt   << "\n"
      /* Oyuncu */
      << "hpLock="   << (cfg.hpLock   ? 1 : 0) << "\n"
      << "posMem="   << (cfg.posMem   ? 1 : 0) << "\n"
      << "posX="     << cfg.posX << "\n"
      << "posY="     << cfg.posY << "\n"
      << "posZ="     << cfg.posZ << "\n"
      /* Sistem */
      << "ui2=1\n"
      << "menuKey="  << cfg.menuKey   << "\n"
      << "theme="    << cfg.theme     << "\n"
      << "mx="       << cfg.mx        << "\n"
      << "my="       << cfg.my        << "\n";
}

void cfg_load()
{
    ui_off_init();

    std::ifstream f(CFG_PATH);
    if (!f) return;
    std::string line;
    bool ui2 = false;
    while (std::getline(f, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        std::istringstream is(v);
        int t = 0;
        /* bool anahtarlar: tamlama == 1 olan her sey bool olarak okunur */
        if      (k == "esp")       { is >> t; cfg.esp = (t != 0); }
        else if (k == "teamMode")  { is >> cfg.teamMode; if (cfg.teamMode < 0 || cfg.teamMode > 2) cfg.teamMode = 1; }
        else if (k == "whMode")    { is >> cfg.whMode; if (cfg.whMode < 0 || cfg.whMode > 2) cfg.whMode = 0; }
        else if (k == "espDebug")  { is >> t; cfg.espDebug = (t != 0); }
        else if (k == "teamOnly")  { /* legacy: yok sayilir */ }
        else if (k == "aim")       { is >> t; cfg.aim = (t != 0); }
        else if (k == "noRecoil")  { is >> t; cfg.noRecoil = (t != 0); }
        else if (k == "ammo")      { is >> t; cfg.ammo = (t != 0); }
        else if (k == "speed")     { is >> t; cfg.speed = (t != 0); }
        else if (k == "box")       { is >> t; cfg.box = (t != 0); }
        else if (k == "nm")        { is >> t; cfg.nm = (t != 0); }
        else if (k == "dist")      { is >> t; cfg.dist = (t != 0); }
        else if (k == "hpBar")     { is >> t; cfg.hpBar = (t != 0); }
        else if (k == "teamColor") { is >> t; cfg.teamColor = (t != 0); }
        else if (k == "snapline")  { is >> t; cfg.snapline = (t != 0); }
        else if (k == "headDot")   { is >> t; cfg.headDot = (t != 0); }
        else if (k == "circle")    { is >> t; cfg.circle = (t != 0); }
        else if (k == "aimSmooth") { is >> t; cfg.aimSmooth = (t != 0); }
        else if (k == "aimHead")   { is >> t; cfg.aimHead = (t != 0); }
        else if (k == "aimTeam")   { is >> t; cfg.aimTeam = (t != 0); }
        else if (k == "aimHold")   { is >> t; cfg.aimHold = (t != 0); }
        else if (k == "aimPredict"){ is >> t; cfg.aimPredict = (t != 0); }
        else if (k == "aimVis")    { is >> t; cfg.aimVis = (t != 0); }
        else if (k == "rapidFire") { is >> t; cfg.rapidFire = (t != 0); }
        else if (k == "trigger")   { is >> t; cfg.trigger = (t != 0); }
        else if (k == "crosshair") { is >> t; cfg.crosshair = (t != 0); }
        else if (k == "fullbright"){ is >> t; cfg.fullbright = (t != 0); }
        else if (k == "thirdPerson"){ is >> t; cfg.thirdPerson = (t != 0); }
        else if (k == "hasSaved")  { is >> t; cfg.hasSaved = (t != 0); }
        else if (k == "hpLock")    { is >> t; cfg.hpLock = (t != 0); }
        else if (k == "posMem")    { is >> t; cfg.posMem = (t != 0); }
        /* sayisal anahtarlar */
        else if (k == "fov")       { is >> cfg.fov; }
        else if (k == "speedVal")  { is >> cfg.speedVal; }
        else if (k == "espDist")   { is >> cfg.espDist; }
        else if (k == "circleFov") { is >> cfg.circleFov; }
        else if (k == "fillA")     { is >> cfg.fillA; }
        else if (k == "aimTarget") { is >> cfg.aimTarget; }
        else if (k == "aimKey")    { is >> cfg.aimKey; }
        else if (k == "aimRange")  { is >> cfg.aimRange; }
        else if (k == "aimTilt")   { is >> cfg.aimTilt; }
        else if (k == "aimSmoothAmt") { is >> cfg.aimSmoothAmt; }
        else if (k == "hpValue")   { is >> cfg.hpValue; }
        else if (k == "saveX")     { is >> cfg.saveX; }
        else if (k == "saveY")     { is >> cfg.saveY; }
        else if (k == "saveZ")     { is >> cfg.saveZ; }
        else if (k == "posX")      { is >> cfg.posX; }
        else if (k == "posY")      { is >> cfg.posY; }
        else if (k == "posZ")      { is >> cfg.posZ; }
        else if (k == "ui2")       { is >> t; ui2 = true; }
        else if (k == "menuKey")   { is >> cfg.menuKey; }
        else if (k == "theme")     { is >> cfg.theme; }
        else if (k == "mx")        { is >> cfg.mx; }
        else if (k == "my")        { is >> cfg.my; }
    }
    /* eski config (ui2 yok) ESP'yi kapatmis + mesafeyi 150'de birakmis
       olabilir: bir kez duzelt. */
    if (!ui2) { cfg.esp = true; cfg.espDist = 300000.f; cfg.aimRange = 40000.f; }
    /* mm tabanli mantikli taban (eski cm degerleri kucuk kalir) */
    if (cfg.espDist < 100000.f) cfg.espDist = 300000.f;
    if (cfg.aimRange < 15000.f) cfg.aimRange = 40000.f;
    if (cfg.menuKey <= 0 || cfg.menuKey > 0xFE) cfg.menuKey = VK_INSERT;
    if (cfg.aimKey  <= 0 || cfg.aimKey  > 0xFE) cfg.aimKey = VK_RBUTTON;
}

/* ================= modul hazirligi ================= */
bool off_ok(const char* alan)
{
    if (!strcmp(alan, "speed"))  return g_uioff.speed  != 0;
    if (!strcmp(alan, "recoil")) return g_uioff.recoil != 0;
    if (!strcmp(alan, "ammo"))   return g_uioff.ammo   != 0;
    if (!strcmp(alan, "team"))   return g_uioff.team   != 0;
    if (!strcmp(alan, "health")) return g_uioff.health != 0;
    if (!strcmp(alan, "list"))   return g_uioff.list   != 0;
    return true;   /* Sistem modulu offset beklemez */
}

int mod_ready_count()
{
    bool g = off_ok("list") && off_ok("health") && off_ok("team");
    bool n = off_ok("team") && off_ok("health");
    bool o = off_ok("speed") && off_ok("ammo") && off_ok("recoil") && off_ok("health");
    return (g ? 1 : 0) + (n ? 1 : 0) + (o ? 1 : 0) + 1;   /* +Sistem: her zaman hazir */
}
