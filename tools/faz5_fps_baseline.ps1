# KABUL 11: oyun fps'i - overlay'li vs overlay'siz (tek UAC, hepsi otomatik)
# Yonetici olarak calisir: pm_with.csv (overlay acik) -> overlay'i kapat ->
# pm_without.csv (overlay'siz) -> overlay'i geri ac -> ozet pm_baseline.txt
$ErrorActionPreference = 'SilentlyContinue'
$out = 'C:\zula\pm_baseline.txt'
function Log([string]$s) { Add-Content -Path $out -Value $s -Encoding UTF8 }
Remove-Item $out -Force
$pm = 'C:\Users\Baran\Desktop\zula\tools\PresentMon.exe'

$z = Get-Process zula | Select-Object -First 1
if (-not $z) { Log 'HATA: zula yok'; exit 1 }
Log ('baslangic: zula=' + $z.Id + ' zaman=' + (Get-Date -Format 'HH:mm:ss'))

# --- 1) overlay ACIKKEN ---
$ov = Get-Process ZulaHelper -EA SilentlyContinue
if (-not $ov) {
    Start-Process -FilePath 'C:\zula\ZulaHelper.exe'
    Start-Sleep -Seconds 3
    $ov = Get-Process ZulaHelper -EA SilentlyContinue
}
Log ('durum1: overlay=' + $(if ($ov) { $ov.Id } else { 'YOK' }))
if (-not $ov) { Log 'HATA: overlay baslatilamadi - olcum gecersiz'; Log 'Bitti'; exit 1 }
& $pm --process_id $z.Id --timed 10 --terminate_after_timed `
      --output_file 'C:\zula\pm_with.csv' --v1_metrics --no_console_stats 2>&1 |
      ForEach-Object { Log ('pm1: ' + $_) }
Log ('pm1 bitti csv=' + (Test-Path 'C:\zula\pm_with.csv'))

# --- 2) overlay KAPALI (overlay'siz taban) ---
Stop-Process -Name ZulaHelper -Force
Start-Sleep -Seconds 2
Log ('durum2: overlay=' + $(if (Get-Process ZulaHelper -EA SilentlyContinue) { 'HALA VAR' } else { 'kapatildi' }))
& $pm --process_id $z.Id --timed 10 --terminate_after_timed `
      --output_file 'C:\zula\pm_without.csv' --v1_metrics --no_console_stats 2>&1 |
      ForEach-Object { Log ('pm2: ' + $_) }
Log ('pm2 bitti csv=' + (Test-Path 'C:\zula\pm_without.csv'))

# --- 3) overlay'i geri ac ---
Start-Process -FilePath 'C:\zula\ZulaHelper.exe'
Start-Sleep -Seconds 4
Log ('durum3: overlay=' + $(if (Get-Process ZulaHelper -EA SilentlyContinue) { 'geri acildi' } else { 'YOK' }))

# --- ozet ---
foreach ($f in @('C:\zula\pm_with.csv', 'C:\zula\pm_without.csv')) {
    if (Test-Path $f) {
        $rows = Import-Csv $f
        $ms = @()
        foreach ($r in $rows) {
            $v = 0.0
            if ([double]::TryParse($r.msBetweenPresents, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$v) -and $v -gt 0 -and $v -lt 1000) { $ms += $v }
        }
        if ($ms.Count -gt 0) {
            $avg = ($ms | Measure-Object -Average).Average
            $sorted = $ms | Sort-Object
            $med = $sorted[[int]($sorted.Count / 2)]
            Log ($f + ' FPS=' + [Math]::Round(1000.0 / $avg, 1) +
                 ' medyanMS=' + [Math]::Round($med, 2) + ' ornek=' + $ms.Count)
        } else {
            Log ($f + ' VERI YOK satir=' + $rows.Count)
        }
    } else {
        Log ($f + ' YOK')
    }
}
Log 'Bitti'
