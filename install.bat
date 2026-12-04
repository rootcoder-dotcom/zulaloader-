@echo off
rem Surucu + internal zincir kurulumu.
rem loader.exe ve overlay.exe (external) KALDIRILDI - tek giris: test_inject.exe
sc stop zuladrv >nul 2>&1
sc delete zuladrv >nul 2>&1
copy /y build\zuladrv.sys    C:\zula\zuladrv.sys    >nul
copy /y build\test_inject.exe C:\zula\test_inject.exe >nul
copy /y build\cheat32.dll    C:\zula\cheat32.dll    >nul
copy /y build\cheat64.dll    C:\zula\cheat64.dll    >nul
echo [OK] kuruldu: C:\zula\test_inject.exe  (cift tikla = GUI / --auto = gizli)
