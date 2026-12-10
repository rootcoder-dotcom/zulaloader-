@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || goto err
set OUT=build
if not exist %OUT% mkdir %OUT%

rem ============================================================
rem Uc hedef (FAZ 8-35): loader.exe + overlay.exe + zuladrv.sys
rem surucu DEGISMEDIYSE atlanir; kaynak yoksa hedef atlanir
rem (faz sirasi: FAZ 1 overlay, FAZ 3 loader).
rem ============================================================

rem [1/3] surucu - zaten uretilmisse ATLA (surucu degismiyor)
if exist %OUT%\zuladrv.sys (
  echo [1/3] zuladrv.sys zaten var - ATLANDI
) else (
  echo [1/3] surucu
  call build_driver.bat || goto err
)

rem [2/3] overlay.exe (DIS MIMARI) + ZulaHelper.exe (1f surec adi)
echo [2/3] overlay.exe
if not exist src\overlay.cpp (
  echo      src\overlay.cpp YOK - ATLANDI
  goto ov_done
)
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG ^
 /I deps\imgui /I deps\imgui\backends /I src ^
 src\overlay.cpp src\mem.cpp src\esp.cpp ^
 deps\imgui\imgui.cpp deps\imgui\imgui_draw.cpp deps\imgui\imgui_tables.cpp ^
 deps\imgui\imgui_widgets.cpp deps\imgui\backends\imgui_impl_dx11.cpp ^
 /Fo:%OUT%\ /Fe:%OUT%\overlay.exe ^
 /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib dwmapi.lib advapi32.lib d3d11.lib dxgi.lib dcomp.lib d3dcompiler.lib version.lib || goto err
copy /y %OUT%\overlay.exe %OUT%\ZulaHelper.exe >nul
echo      + ZulaHelper.exe (1f surec adi)
:ov_done

rem [3/3] loader.exe (REPL - FAZ 3)
echo [3/3] loader.exe
if not exist src\test_inject.cpp (
  echo      src\test_inject.cpp YOK - ATLANDI
  goto ld_done
)
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /I src ^
 src\test_inject.cpp /Fo:%OUT%\ /Fe:%OUT%\loader.exe ^
 /link /SUBSYSTEM:CONSOLE advapi32.lib user32.lib || goto err
:ld_done

echo [OK] build\zuladrv.sys build\overlay.exe build\loader.exe
exit /b 0
:err
echo [HATA] derleme basarisiz
exit /b 1
