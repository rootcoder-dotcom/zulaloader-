@echo off
setlocal
rem dinput8 proxy (kullanici modu DLL) imzalama - YONETICI olarak calistir
rem sign.bat ile ayni altyapi (/sm /n ZulaDev), hedef: shinput dinput8.dll
set ST=C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe

copy /y "%~dp0build\shinput\dinput8.dll" "%~dp0build\shinput\dinput8_signed.dll" >nul
if errorlevel 1 goto err

"%ST%" sign /v /a /sm /n ZulaDev /s My /fd sha256 /tr http://timestamp.digicert.com /td sha256 "%~dp0build\shinput\dinput8_signed.dll"
if errorlevel 1 goto err

"%ST%" verify /pa "%~dp0build\shinput\dinput8_signed.dll"
if errorlevel 1 goto err

copy /y "%~dp0build\shinput\dinput8_signed.dll" "C:\Zula\Game\dinput8.dll" >nul
if errorlevel 1 goto err

echo [OK] imzalandi, dogrulandi ve C:\Zula\Game\dinput8.dll olarak kuruldu
exit /b 0
:err
echo [HATA] imzalama/dogrulama/kurulum basarisiz
exit /b 1
