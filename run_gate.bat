@echo off
setlocal enabledelayedexpansion
rem ============================================================
rem FAZ 0.6 CANLI KAPI - ERKEN ENJEKSIYON YOK.
rem
rem Sira (kdmapper ile eşleme varsayilir, SERVIS KAYDI YOK):
rem   1) \\.\zuladrv2 acik mi (CreateFile)
rem   2) cheat.log temizle
rem   3) zula.exe pid al
rem   4) 9 DAKIKA BEKLE (oyun bu surede MACTA olmali, menude degil)
rem   5) --pid ile esle + T+0 kronometre
rem   6) 10 DAKIKA yasam sayaci, 1 sn cozunurlukte olum tespiti
rem   7) log kopyala + yorumlama
rem
rem sc query zuladrv2 BOS DONER - bu NORMAL, servis yok. Onu kullanma.
rem ============================================================

cd /d "%~dp0"
if not exist build\test_inject.exe (
  echo [HATA] build\test_inject.exe yok - once build.bat
  exit /b 1
)
if not exist build\cheat32.dll (
  echo [HATA] build\cheat32.dll yok - once build.bat
  exit /b 1
)

rem 1-11 sn'de olum olursa BIR KEZ: 540 -> 900 yap, sonra tekrar calistir.
set WAIT_SEC=540

for /f %%i in ('powershell -NoProfile -Command "Get-Date -Format yyyyMMdd_HHmmss"') do set TS=%%i
set GATELOG=%~dp0build\gate_%TS%.log
set DEADLOG=%~dp0build\cheat_dead_%TS%.log

rem ---------- 1) surucu: kdmapper eşlemesi ----------
echo [1/6] surucu kontrolu: \\.\zuladrv2
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\dev_open.ps1" zuladrv2 >nul 2>&1
if errorlevel 1 (
  echo [HATA] \\.\zuladrv2 acilamadi.
  echo        sc start zuladrv2 ISLEMEZ - servis kaydi yok, kdmapper eşledi.
  echo        Dogru sira:
  echo         1. Oyunu kapat
  echo         2. sc stop BEDaisy ^& sc stop BEService
  echo         3. kdmapper / run_redeploy.bat  YONETICI
  echo         4. Bu scripti tekrar calistir
  exit /b 1
)
echo      OK: \\.\zuladrv2 acildi (servis sorgulanmadi)

rem ---------- 2) log temizle ----------
echo [2/6] C:\zula\cheat.log temizleniyor...
if not exist C:\zula mkdir C:\zula
type nul > C:\zula\cheat.log

rem ---------- 3) pid ----------
echo [3/6] zula.exe pid aliniyor...
set PID=
for /f "tokens=1,2" %%a in ('tasklist /FI "IMAGENAME eq zula.exe" /NH 2^>nul ^| findstr /I "zula.exe"') do (
  if "!PID!"=="" set PID=%%b
)
if "!PID!"=="" (
  echo [HATA] zula.exe yok. Oyunu launcher'dan acip MACA girin.
  exit /b 2
)
echo      OK: pid=%PID%
set /a WAIT_MIN=%WAIT_SEC%/60
echo      UYARI: asagidaki %WAIT_MIN% dakikada oyun MACTA kalmali, menuye donmesin.

rem ---------- 4) 9 dakika bekle (erken enjeksiyonu ONLE) ----------
echo [4/6] %WAIT_MIN% dk bekleniyor (%WAIT_SEC% sn)...
set /a tick=0
for /L %%s in (%WAIT_SEC%,-1,1) do (
  ping -n 2 127.0.0.1 >nul 2>&1
  tasklist /FI "PID eq %PID%" /NH 2>nul | findstr /I "zula.exe" >nul
  if errorlevel 1 (
    echo [HATA] 9 dk bekleme sirasinda oyun ODE PID %PID%. Enjeksiyon yapilmadi.
    exit /b 3
  )
  set /a tick+=1
  if !tick! GEQ 60 (
    set /a left=%%s/60
    echo      bekleniyor: !left! dk
    set /a tick=0
  )
)

rem ---------- 5) esle + kronometre ----------
for /f %%i in ('powershell -NoProfile -Command "Get-Date -Format HH:mm:ss"') do set WALL_INJ=%%i
echo [5/6] enjeksiyon T+0  wall=%WALL_INJ%  pid=%PID%
>>"%GATELOG%" echo === GATE %TS% pid=%PID% inject_wall=%WALL_INJ% ===
build\test_inject.exe --pid %PID% >>"%GATELOG%" 2>&1
set RC=%ERRORLEVEL%
>>"%GATELOG%" echo inject exit=%RC%
echo      inject exit=%RC% (0=basarili)

rem ---------- 6) 10 dk yasam sayaci, 1 sn olum cozunurlugu ----------
echo [6/6] 10 dk yasam sayaci basladi...
set DEAD=0
set DEAD_T=
set DEAD_WALL=
set /a tick2=0
for /L %%t in (1,1,600) do (
  ping -n 2 127.0.0.1 >nul 2>&1
  tasklist /FI "PID eq %PID%" /NH 2>nul | findstr /I "zula.exe" >nul
  if errorlevel 1 (
    set DEAD=1
    set DEAD_T=%%t
    for /f %%i in ('powershell -NoProfile -Command "Get-Date -Format HH:mm:ss"') do set DEAD_WALL=%%i
    echo      OLDU: T+%%t sn  wall=!DEAD_WALL!
    >>"%GATELOG%" echo DEAD T+%%t wall=!DEAD_WALL!
    copy /Y C:\zula\cheat.log "%DEADLOG%" >nul
    echo      cheat.log KAPALIYKEN kopyalandi: build\cheat_dead_%TS%.log
    goto watch_done
  )
  set /a tick2+=1
  if !tick2! GEQ 60 (
    set /a min=%%t/60
    echo      yasayan T+!min! dk
    set /a tick2=0
  )
)
echo      10 dk tamamlandi, surec yasiyor.
:watch_done

copy /Y C:\zula\cheat.log build\cheat_%TS%.log >nul

rem ---------- 7) yorumlama ----------
echo.
echo === KAPI YORUMU ===
echo enjeksiyon: %WALL_INJ%
if "%DEAD%"=="1" (echo olum: T+%DEAD_T% sn / %DEAD_WALL%) else (echo olum: YOK - 10 dk yasadi)

findstr /C:"[cheat] entry" C:\zula\cheat.log >nul
if errorlevel 1 (echo entry: YOK) else (echo entry: VAR)

findstr /C:"pd3ddev=" C:\zula\cheat.log >nul
if errorlevel 1 (echo pd3ddev: YOK) else (echo pd3ddev: VAR)

set PCOUNT=0
for /f %%c in ('findstr /C:"[p] " C:\zula\cheat.log 2^>nul ^| find /c /v ""') do set PCOUNT=%%c
echo [p] satiri: %PCOUNT%

findstr /C:"[r] reset" C:\zula\cheat.log >nul
if errorlevel 1 (echo reset: YOK - macte reset olmamis olabilir) else (echo reset: VAR)

echo.
if "%PCOUNT%"=="0" (
  findstr /C:"[cheat] entry" C:\zula\cheat.log >nul
  if errorlevel 1 (
    echo YORUM: entry YOK - harita/entry tarafi. Oyumu suclama; dummy ile tekrar dene.
  ) else (
    findstr /C:"pd3ddev=" C:\zula\cheat.log >nul
    if errorlevel 1 (
      echo YORUM: entry VAR, pd3ddev YOK - offset. 0xA9C -^> RVA 0x244014 zincirini kontrol et.
    ) else (
      echo YORUM: entry VAR, pd3ddev VAR, sayac YOK - offset/chain veya hook kurulamadi.
    )
  )
) else (
  if "%DEAD%"=="1" (
    if !DEAD_T! LEQ 11 (
      echo YORUM: sayac VAR ama 1-11 sn'de oldu - sure KISA.
      echo        9 dakikayi 15 yap, BIR KEZ daha dene.
      echo        Yine olurse gec esleme kurtarmiyor - external'a doneriz.
    ) else (
      echo YORUM: sayac VAR, !DEAD_T! sn'de oldu - 1-11 sn degil; log'a bak.
    )
  ) else (
    echo YORUM: sayac VAR ve surec 10 dk yasadi - KAPI GECTI.
  )
)
echo.
echo Loglar: "%GATELOG%", build\cheat_%TS%.log
if "%DEAD%"=="1" echo Olum logu: "%DEADLOG%"
endlocal
