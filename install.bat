@echo off
rem Surucu + external overlay kurulumu. loader.exe KALDIRILDI:
rem launcher akisi artik overlay.exe --auto (konsolsuz).
sc stop zuladrv >nul 2>&1
sc delete zuladrv >nul 2>&1
copy /y build\zuladrv.sys  C:\zula\zuladrv.sys  >nul
copy /y build\overlay.exe  C:\zula\overlay.exe  >nul
copy /y build\cheat32.dll  C:\zula\cheat32.dll  >nul
copy /y build\cheat64.dll  C:\zula\cheat64.dll  >nul
echo [OK] kuruldu: C:\zula\overlay.exe  (--auto | --pid <pid>)
