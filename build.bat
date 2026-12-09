@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || goto err
set WDK=C:\Program Files (x86)\Windows Kits\10
set WVER=10.0.22621.0
set OUT=build
if not exist %OUT% mkdir %OUT%

rem surucu ayri akista: build_driver.bat -> sign.bat -> load_driver.bat
rem EXTERNAL (overlay.exe) KALDIRILDI - tek giris: injector + internal zincir
echo [1/3] inject x64 (bekle + zamanli enjeksiyon - konsol arayuz / --auto gizli)
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /I src ^
 src\test_inject.cpp /Fo:%OUT%\ /Fe:%OUT%\test_inject.exe /link /SUBSYSTEM:CONSOLE advapi32.lib user32.lib || goto err

echo [2/3] dll x64 (yedek hedef)
cl /nologo /std:c++17 /EHsc /O2 /MT /LD /DNDEBUG ^
 /I deps\imgui /I deps\imgui\backends /I deps\minhook\include /I src ^
 src\cheat.cpp src\ui_theme.cpp src\ui_widgets.cpp src\ui_pages.cpp src\ui_icons.cpp ^
 deps\imgui\imgui.cpp deps\imgui\imgui_draw.cpp deps\imgui\imgui_tables.cpp ^
 deps\imgui\imgui_widgets.cpp deps\imgui\backends\imgui_impl_win32.cpp ^
 deps\imgui\backends\imgui_impl_dx9.cpp deps\minhook\src\hook.c deps\minhook\src\trampoline.c ^
 deps\minhook\src\buffer.c deps\minhook\src\hde\hde64.c ^
 /Fo:%OUT%\ /Fe:%OUT%\cheat64.dll /link /DLL /ENTRY:zula_entry /SUBSYSTEM:WINDOWS d3d9.lib ^
 user32.lib gdi32.lib imm32.lib shell32.lib dwmapi.lib advapi32.lib || goto err

rem zula.exe x86 (WOW64): DLL tamamen x86 olmali. vcvars64 sonrasi LIB/INCLUDE
rem x64 kalir; temizlenip vcvars32 cagrilir (PATH one Hostx86\x86 ekler ->
rem cl/link x86 bulunur), minhook hde64 yerine hde32 kullanir.
echo [3/3] dll x86 (zula WOW64 hedef)
set LIB=
set LIBPATH=
set INCLUDE=
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" -vcvars_ver=14.44 >nul || goto err
cl /nologo /std:c++17 /EHsc /O2 /MT /LD /DNDEBUG ^
 /I deps\imgui /I deps\imgui\backends /I deps\minhook\include /I src ^
 src\cheat.cpp src\ui_theme.cpp src\ui_widgets.cpp src\ui_pages.cpp src\ui_icons.cpp ^
 deps\imgui\imgui.cpp deps\imgui\imgui_draw.cpp deps\imgui\imgui_tables.cpp ^
 deps\imgui\imgui_widgets.cpp deps\imgui\backends\imgui_impl_win32.cpp ^
 deps\imgui\backends\imgui_impl_dx9.cpp deps\minhook\src\hook.c deps\minhook\src\trampoline.c ^
 deps\minhook\src\buffer.c deps\minhook\src\hde\hde32.c ^
 /Fo:%OUT%\ /Fe:%OUT%\cheat32.dll /link /DLL /ENTRY:zula_entry /SUBSYSTEM:WINDOWS d3d9.lib ^
 user32.lib gdi32.lib imm32.lib shell32.lib dwmapi.lib advapi32.lib || goto err

echo [OK] build\zuladrv.sys build\test_inject.exe build\cheat32.dll build\cheat64.dll
exit /b 0
:err
echo [HATA] derleme basarisiz
exit /b 1
