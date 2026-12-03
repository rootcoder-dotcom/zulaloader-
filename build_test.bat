@echo off
setlocal
pushd "%~dp0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || exit /b 1
cl /nologo /std:c++17 /EHsc /O2 /MT /DNDEBUG /I src ^
 src\test_inject.cpp /Fo:build\ /Fe:build\test_inject.exe /link /SUBSYSTEM:CONSOLE advapi32.lib user32.lib
if errorlevel 1 (
    echo [HATA] test harness derlenemedi
    exit /b 1
)
echo [OK] build\test_inject.exe
exit /b 0
