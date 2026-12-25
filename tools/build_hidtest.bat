@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || goto err
cl /nologo /std:c++17 /EHsc /O2 /MT /DUNICODE /D_UNICODE /Fe:build\hidtest.exe tools\hidtest.cpp /link /SUBSYSTEM:CONSOLE setupapi.lib hid.lib user32.lib || goto err
echo [OK] build\hidtest.exe
exit /b 0
:err
echo [HATA]
exit /b 1
