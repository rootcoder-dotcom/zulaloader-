@echo off
setlocal
cd /d C:\Users\Baran\Desktop\zula
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || goto err
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /I src src\test_inject.cpp /Fo:build\ /Fe:build\test_inject.exe /link /SUBSYSTEM:CONSOLE advapi32.lib user32.lib || goto err
echo [OK] build\test_inject.exe
exit /b 0
:err
echo [HATA] derleme basarisiz
exit /b 1
