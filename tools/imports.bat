@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" -vcvars_ver=14.44 >nul || exit /b 1
echo ===== acknex.dll =====
dumpbin /imports "C:\Zula\Game\acknex.dll" | findstr /i ".dll"
echo ===== zula.exe =====
dumpbin /imports "C:\Zula\Game\zula.exe" | findstr /i ".dll"
