@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" -vcvars_ver=14.44 >nul || goto err
if not exist build\shinput mkdir build\shinput
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /I src ^
 src\shinput.cpp /Fo:build\shinput\ ^
 /Fe:build\shinput\dinput8.dll ^
 /link /DLL /DEF:src\shinput.def /SUBSYSTEM:WINDOWS dxguid.lib || goto err
echo [OK] build\shinput\dinput8.dll

rem [2] stub (manual-map; oyun klasorunde dosya birakmaz)
rem     /ENTRY:zula_entry -> CTL_CREATE_THREAD tek parametreli cagriyi
rem     CRT init + DllMain(ATTACH) olarak cevirir (bak: zula_entry)
if not exist build\shinput mkdir build\shinput
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /DSTUB_INJECT /I src ^
 src\shinput.cpp /Fo:build\shinput\stub_shinput.obj ^
 /Fe:build\shinput\shinput_stub.dll ^
 /link /DLL /SUBSYSTEM:WINDOWS /ENTRY:zula_entry dxguid.lib || goto err
echo [OK] build\shinput\shinput_stub.dll

rem [3] enjektor (x86 konsol) - usermode (BE err=5 engeline takilir)
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /I src ^
 src\stub_inject.cpp /Fo:build\shinput\stub_inject.obj ^
 /Fe:build\shinput\stub_inject.exe ^
 /link /SUBSYSTEM:CONSOLE || goto err
echo [OK] build\shinput\stub_inject.exe

rem [4] surucu-zinciri mapper (zuladrv2 IOCTL - BE bypass)
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /I src ^
 src\stub_map.cpp /Fo:build\shinput\stub_map.obj ^
 /Fe:build\shinput\stub_map.exe ^
 /link /SUBSYSTEM:CONSOLE || goto err
echo [OK] build\shinput\stub_map.exe
exit /b 0
:err
echo [HATA] shinput (proxy/stub/enjektor) derlenemedi
exit /b 1
