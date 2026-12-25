@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" -vcvars_ver=14.44 >nul || goto err
cl /nologo /std:c++17 /EHsc /O2 /MT /DUNICODE /D_UNICODE tools\ditest.cpp /Fe:build\ditest.exe /link /SUBSYSTEM:CONSOLE user32.lib dinput8.lib dxguid.lib || goto err
echo [OK] build\ditest.exe
exit /b 0
:err
echo [HATA]
exit /b 1
