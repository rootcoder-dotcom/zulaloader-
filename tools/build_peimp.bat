@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul || goto err
cl /nologo /std:c++17 /EHsc /O2 /MT /Fe:build\peimp.exe tools\peimp.cpp /link /SUBSYSTEM:CONSOLE imagehlp.lib || goto err
echo [OK] build\peimp.exe
exit /b 0
:err
echo [HATA]
exit /b 1
