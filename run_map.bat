@echo off
setlocal
set ROOT=C:\Users\Baran\Desktop\zula
set LOG=%ROOT%\deploy_log.txt
> "%LOG%" echo ===== map basladi %DATE% %TIME%

rem yeni binary'leri C:\zula'ya kopyala (driver degismedi - imza gerekmez)
copy /y "%ROOT%\build\test_inject.exe" "C:\zula\test_inject.exe" >> "%LOG%" 2>&1
>> "%LOG%" echo COPY_INJ=%ERRORLEVEL%
copy /y "%ROOT%\build\cheat32.dll" "C:\zula\cheat32.dll" >> "%LOG%" 2>&1
>> "%LOG%" echo COPY_DLL=%ERRORLEVEL%

rem BE servisi yoksa (1060) bekleme yapmadan gec
sc.exe query BEDaisy >nul 2>&1
if errorlevel 1060 goto nodaisy
sc.exe stop BEDaisy >> "%LOG%" 2>&1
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
:nodaisy

rem kdmapper: surucuyu haritala (cihaz \\.\zuladrv2)
cd /d "%ROOT%\deps\kdmapper\kdmapper"
kdmapper.exe "C:\zula\zuladrv.sys" < nul >> "%LOG%" 2>&1
>> "%LOG%" echo KDMAPPER_EXIT=%ERRORLEVEL%

powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%\checkdev.ps1" >> "%LOG%" 2>&1
>> "%LOG%" echo ===== map bitti
exit /b 0
