# Temiz timing testi: launcher -> zula.exe pid cikar cikmaz (d3d9/directx
# olusmadan) enjeksiyon -> present sayaci artiyor mu?
$root = "C:\Users\Baran\Desktop\zula"
Remove-Item "C:\zula\cheat.log" -ErrorAction SilentlyContinue

# 1) launcher
$lnk = Get-ChildItem "$env:USERPROFILE\Desktop\Zula*.lnk","$env:APPDATA\Microsoft\Windows\Start Menu\Programs\Zula*.lnk" -ErrorAction SilentlyContinue | Select-Object -First 1
if ($lnk) {
    Write-Output "kisayol: $($lnk.FullName)"
    Start-Process $lnk.FullName
} else {
    $exe = Get-ChildItem "C:\Zula\*launcher*.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($exe) { Start-Process $exe.FullName; Write-Output "launcher: $($exe.FullName)" }
    else { Write-Output "LAUNCHER BULUNAMADI"; exit 1 }
}

# 2) zula.exe pidini bekle
$pid2 = 0
for ($i = 0; $i -lt 300; $i++) {
    Start-Sleep -Milliseconds 500
    $p = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($p) { $pid2 = $p.Id; break }
}
if ($pid2 -eq 0) { Write-Output "ZULA.EXE BASLAMADI (150 sn)"; exit 1 }
Write-Output "zula pid=$pid2 (hemen inject)"

# 3) erken enjeksiyon: test_inject --pid (d3d9 henuz yokken yakalar)
Set-Location $root
& "$root\build\test_inject.exe" --pid $pid2 2>&1 | Select-Object -First 30

# 4) present sayaci kaniti
Start-Sleep -Seconds 12
Write-Output "===== cheat.log ====="
if (Test-Path "C:\zula\cheat.log") {
    Get-Content "C:\zula\cheat.log" | Select-String -Pattern "present|ImGui hazir|Insert|hotkey|menu|faz=" | Select-Object -Last 25
} else { Write-Output "LOG YOK" }
