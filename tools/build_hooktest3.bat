@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || goto err
cl /nologo /std:c++17 /EHsc /O2 /MT /DUNICODE /D_UNICODE /Fe:build\hooktest3.exe tools\hooktest3.cpp /link /SUBSYSTEM:WINDOWS user32.lib || goto err
echo [OK] build\hooktest3.exe
exit /b 0
:err
echo [HATA]
exit /b 1
