@echo off
setlocal
echo ===== zuladrv yukleyici =====
echo.

rem [1] surucu yuklu mu?
echo [1] device kontrol...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$h = [System.IO.File]::Open('\\.\zuladrv2', 'Open', 'ReadWrite', 'None'); $h.Close(); Write-Host 'YUKLU'" ^
  2>nul && goto already_loaded

echo    surucu yok - kdmapper baslaniyor...
echo.

rem [2] zuladrv.sys yolu
set SYSFILE=C:\zula\zuladrv.sys
if not exist "%SYSFILE%" (
  echo HATA: %SYSFILE% bulunamadi
  echo C:\zula\ dizinine zuladrv.sys kopyalayin.
  pause & exit /b 1
)

rem [3] kdmapper yolu
set KDM=C:\Users\Baran\Desktop\zula\deps\kdmapper\kdmapper\kdmapper.exe
if not exist "%KDM%" (
  echo HATA: kdmapper.exe bulunamadi: %KDM%
  pause & exit /b 1
)

echo [2] kdmapper: %KDM%
echo [3] sys:      %SYSFILE%
echo.

rem [4] calistir
"%KDM%" "%SYSFILE%"
set KDEXIT=%ERRORLEVEL%
echo.
echo kdmapper exit=%KDEXIT%

rem [5] 2 saniye bekle
timeout /t 2 /nobreak >nul

rem [6] device kontrol
echo.
echo [5] device kontrol...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "try { $h = [System.IO.File]::Open('\\.\zuladrv2','Open','ReadWrite','None'); $h.Close(); Write-Host 'OK: \\.\zuladrv2 acildi' } catch { try { $h2 = [System.IO.File]::Open('\\.\GLOBALROOT\Device\zuladrv2','Open','ReadWrite','None'); $h2.Close(); Write-Host 'OK: GLOBALROOT yolu acildi' } catch { Write-Host 'HATA: device acilamadi (admin gerekebilir)' } }"

echo.
echo Tamam.
pause
exit /b 0

:already_loaded
echo    OK: surucu zaten yuklu (\Device\zuladrv2 acik)
echo.
pause
exit /b 0
