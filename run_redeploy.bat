@echo off
setlocal
set ROOT=C:\Users\Baran\Desktop\zula
set LOG=%ROOT%\deploy_log.txt
> "%LOG%" echo ===== redeploy basladi %DATE% %TIME%

rem [0] BE duvari: BEDaisy'yi durdur.
rem     zula.exe'yi OLDURME: kullanici launcher ile login yapmis olur,
rem     oyun akisi bozulmasin. Kdmapper'i engelleyen BEDaisy'dir.
sc.exe stop BEDaisy >> "%LOG%" 2>&1
>> "%LOG%" echo STOP_DAISY=%ERRORLEVEL%

set /a W=0
:waitd
sc.exe query BEDaisy | find /I "RUNNING" >nul 2>&1
if errorlevel 1 goto daisydone
set /a W+=1
if %W% GEQ 12 goto daisydone
ping -n 2 127.0.0.1 >nul
goto waitd
:daisydone
>> "%LOG%" echo DAISY_WAIT=%W%
sc.exe query BEDaisy >> "%LOG%" 2>&1

rem [1] imzala + kopyala
cd /d "%ROOT%"
call sign.bat >> "%LOG%" 2>&1
>> "%LOG%" echo SIGN_EXIT=%ERRORLEVEL%

copy /y "%ROOT%\build\zuladrv.sys" "C:\zula\zuladrv.sys" >> "%LOG%" 2>&1
>> "%LOG%" echo COPY_EXIT=%ERRORLEVEL%

rem [2] kdmapper
cd /d "%ROOT%\deps\kdmapper\kdmapper"
kdmapper.exe "C:\zula\zuladrv.sys" < nul >> "%LOG%" 2>&1
>> "%LOG%" echo KDMAPPER_EXIT=%ERRORLEVEL%

rem [3] kontrol
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%\checkdev.ps1" >> "%LOG%" 2>&1

>> "%LOG%" echo ===== redeploy bitti
exit /b 0
