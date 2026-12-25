@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" -vcvars_ver=14.44 >nul || exit /b 1
dumpbin /exports build\shinput\dinput8.dll | findstr /i "DirectInput8Create DllCanUnloadNow DllGetClassObject DllRegisterServer DllUnregisterServer GetdfDIJoystick"
