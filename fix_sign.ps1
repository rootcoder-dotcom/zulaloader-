# fix_sign.ps1 - ZulaDev sertifika anahtar sorunu tespit + onarim
# YONETICI PowerShell ile calistir:  powershell -NoProfile -ExecutionPolicy Bypass -File fix_sign.ps1
#
# Semptom: signtool "No certificates were found", Set-AuthenticodeSignature
# "provider not found". KSP saglikli (CurrentUser uretimi OK); suphe:
# LocalMachine anahtar dosyasi (MachineKeys) bozuk/erisilemez durumda.
# Onarim: kirik sertifikayi My'dan sil, make_cert.ps1 ile yeniden uret, imzala.
$ErrorActionPreference = 'Continue'
$thumb = 'E9D0659FB29556570DFA6B07EC91C3389E532D75'
$keyfile = 'C:\ProgramData\Microsoft\Crypto\Keys\fd59d839e691b399a3de34957dfefad5_9f321b12-8304-4c5c-951d-abf1c4cfeeff'
$st = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe'
$dll = 'C:\Users\Baran\Desktop\zula\build\shinput\dinput8.dll'

Write-Output '=== [1] mevcut anahtar dosyasi ACL/owner (bilgi) ==='
icacls $keyfile
try { Write-Output ('owner: ' + (Get-Acl $keyfile).Owner) } catch { Write-Output ('owner OKUNAMADI: ' + $_.Exception.Message) }

Write-Output '=== [2] mevcut sertifika ile imzalama denemesi ==='
& $st sign /v /a /sm /n ZulaDev /s My /fd sha256 /tr http://timestamp.digicert.com /td sha256 $dll
if ($LASTEXITCODE -eq 0) {
    Write-Output '[OK] mevcut sertifika calisiyor - sign_shinput.bat ile devam et'
    exit 0
}

Write-Output '=== [3] kirik sertifika siliniyor (My store) ==='
$old = Get-ChildItem Cert:\LocalMachine\My | Where-Object { $_.Thumbprint -eq $thumb }
if ($old) {
    try {
        Remove-Item -LiteralPath $old.PSPath -ErrorAction Stop
        Write-Output '[cert] silindi: ' + $thumb
    } catch {
        Write-Output '[HATA] silinemedi: ' + $_.Exception.Message
        exit 1
    }
} else {
    Write-Output '[cert] My store''da zaten yok'
}

Write-Output '=== [4] make_cert.ps1 ile yeniden uretim ==='
& powershell -NoProfile -ExecutionPolicy Bypass -File 'C:\Users\Baran\Desktop\zula\make_cert.ps1'
if ($LASTEXITCODE -ne 0) {
    Write-Output '[HATA] make_cert basarisiz - KSP bozuk, imiza yolu kapali -> stub karari'
    exit 1
}

Write-Output '=== [5] yeniden imzala + dogrula + kur ==='
& 'C:\Users\Baran\Desktop\zula\sign_shinput.bat'
exit $LASTEXITCODE
