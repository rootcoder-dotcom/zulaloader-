@echo off
setlocal
rem ============================================================
rem Hedefler (FAZ -1): zuladrv.sys + test_inject.exe + cheat32.dll
rem overlay.exe: EMEKLI - dis mimari kaldirildi, bu script build etmez
rem dinput8 proxy: dosya yolu reddedildi (FAZ A icinde .text yamasi)
rem surucu DEGISMEDIYSE atlanir; kaynak yoksa hedef atlanir
rem ============================================================
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || goto err
set OUT=build
if not exist %OUT% mkdir %OUT%

rem [1/3] surucu - zaten uretilmisse ATLA
if exist %OUT%\zuladrv.sys (
  echo [1/3] zuladrv.sys zaten var - ATLANDI
) else (
  echo [1/3] surucu
  call build_driver.bat || goto err
)

rem [2/3] cheat32.dll (INTERNAL mimari - x86)
rem FAZ 0 KAPISI GECTI -> tam UI build (cheat.cpp). cheat_faz0.cpp dosyasi kalir, hedef degil.
set ZULA_PHASE=1
echo [2/3] cheat32.dll (x86 internal, FAZ %ZULA_PHASE%)
set CHEAT_SRC=src\cheat_faz0.cpp
set UI_SRC=
set IMGUI_SRC=
set EXTRA_LIBS=
if not "%ZULA_PHASE%"=="0" (
  set CHEAT_SRC=src\cheat.cpp
  set E15_SRC=src\esp_e15.cpp
  set EB_SRC=src\esp_box.cpp
  set UI_SRC=src\ui_theme.cpp src\ui_widgets.cpp src\ui_pages.cpp src\ui_icons.cpp
  set IMGUI_SRC=deps\imgui\imgui.cpp deps\imgui\imgui_draw.cpp deps\imgui\imgui_tables.cpp deps\imgui\imgui_widgets.cpp deps\imgui\backends\imgui_impl_win32.cpp deps\imgui\backends\imgui_impl_dx9.cpp
  set EXTRA_LIBS=d3d9.lib version.lib dinput8.lib dxguid.lib
  rem Koruma: esp.cpp varsa uyar
  if exist src\esp.cpp (
    echo [UYARI] src\esp.cpp var - birden fazla ESP dosyasi esp_resolve/esp_frame tanimlayabilir
  )
)
if not exist %CHEAT_SRC% (
  echo      %CHEAT_SRC% YOK - ATLANDI
  goto cheat_done
)
if not "%E15_SRC%"=="" if not exist %E15_SRC% (
  echo      %E15_SRC% YOK - ATLANDI
  goto cheat_done
)
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" -vcvars_ver=14.44 >nul || goto err
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /D_X86_ /D_CRT_SECURE_NO_WARNINGS ^
 /I deps\minhook\include /I deps\imgui /I deps\imgui\backends /I src ^
 %CHEAT_SRC% %E15_SRC% %EB_SRC% %UI_SRC% %IMGUI_SRC% ^
 deps\minhook\src\buffer.c ^
 deps\minhook\src\hook.c ^
 deps\minhook\src\trampoline.c ^
 deps\minhook\src\hde\hde32.c ^
 /Fo:%OUT%\ /LD /Fe:%OUT%\cheat32.dll ^
 /link /DLL /ENTRY:zula_entry /SUBSYSTEM:WINDOWS user32.lib kernel32.lib %EXTRA_LIBS% || goto err
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || goto err
:cheat_done

rem [EMEKLI] overlay.exe / dinput8 proxy - build edilmez (FAZ -1 karari)

rem [3/3] loader: test_inject.exe (pd3ddev kapisi)
echo [3/3] test_inject.exe
if not exist src\test_inject.cpp (
  echo      src\test_inject.cpp YOK - ATLANDI
  goto ld_done
)
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /I src ^
 src\test_inject.cpp /Fo:%OUT%\ /Fe:%OUT%\test_inject.exe ^
 /link /SUBSYSTEM:CONSOLE advapi32.lib user32.lib || goto err
:ld_done

echo [OK] hedefler: build\zuladrv.sys  build\test_inject.exe  build\cheat32.dll
exit /b 0
:err
echo [HATA] derleme basarisiz
exit /b 1
