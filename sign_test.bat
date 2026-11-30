@echo off
rem [TANILAMA] signtool neden sertifika bulamiyor? Elevated calisir.
set ROOT=C:\Users\Baran\Desktop\zula
set LOG=%ROOT%\sign_test.log
> "%LOG%" echo ===== sign test %DATE% %TIME%

where signtool >nul 2>&1 || set "PATH=C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64;%PATH%"

>> "%LOG%" echo -- whoami /groups | find admin:
whoami /groups | find /I "S-1-16-12288" >> "%LOG%" 2>&1

>> "%LOG%" echo -- certutil -user -store My (user store):
certutil -user -store My | find /I "ZulaDev" >> "%LOG%" 2>&1

>> "%LOG%" echo -- certutil -store My (machine store):
certutil -store My | find /I "ZulaDev" >> "%LOG%" 2>&1

>> "%LOG%" echo -- signtool sign /a /sm /n ZulaDev /s My:
signtool sign /v /a /sm /n ZulaDev /s My /fd sha256 "%ROOT%\build\zuladrv.sys" >> "%LOG%" 2>&1
>> "%LOG%" echo SIGN_EXIT=%ERRORLEVEL%

>> "%LOG%" echo -- signtool sign /a /n ZulaDev (user store):
signtool sign /v /a /n ZulaDev /fd sha256 "%ROOT%\build\zuladrv.sys" >> "%LOG%" 2>&1
>> "%LOG%" echo SIGN2_EXIT=%ERRORLEVEL%

>> "%LOG%" echo ===== bitti
exit /b 0
