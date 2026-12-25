@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || goto err
cl /nologo /std:c++17 /EHsc /O2 /MT /DUNICODE /D_UNICODE /Fe:build\hooktest2.exe tools\hooktest2.cpp /link /SUBSYSTEM:WINDOWS user32.lib || goto err
echo [OK] build\hooktest2.exe
exit /b 0
:err
echo [HATA]
exit /b 1
