@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" -vcvars_ver=14.44 >nul || exit /b 1
for %%F in ("C:\Zula\Game\NvidiaSet.dll" "C:\Zula\Game\acknexlog.dll" "C:\Zula\Game\wWiseWrapper.dll" "C:\Zula\Game\MBUtilities.dll" "C:\Zula\Game\steam_api.dll") do (
  echo ===== %%~nxF =====
  dumpbin /exports "%%~F" | findstr /r /c:"ordinal *name" /c:"^ *[0-9][0-9]* *[0-9A-F][0-9A-F]* *[0-9A-F][0-9A-F]* "
)
