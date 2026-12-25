# kabul 16 net test: loader --quiet conhost biraktiriyor mu? (kill YOK)
$t0 = Get-Date
$before = @(Get-Process conhost -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Id)
$p = Start-Process -FilePath 'C:\zula\loader.exe' -ArgumentList '--quiet' -PassThru
Start-Sleep -Milliseconds 400
$after = @(Get-Process conhost -ErrorAction SilentlyContinue |
           Where-Object { $before -notcontains $_.Id })
foreach ($c in $after) {
    $wmi = Get-CimInstance Win32_Process -Filter ("ProcessId=" + $c.Id)
    $parName = '?'
    if ($wmi) {
        $pr = Get-CimInstance Win32_Process -Filter ("ProcessId=" + $wmi.ParentProcessId) -ErrorAction SilentlyContinue
        if ($pr) { $parName = $pr.Name }
    }
    Write-Output ('400ms: yeni conhost=' + $c.Id + ' parentPid=' + $wmi.ParentProcessId + ' parent=' + $parName)
}
if ($after.Count -eq 0) { Write-Output '400ms: yeni conhost YOK' }
Start-Sleep -Seconds 2
$after2 = @(Get-Process conhost -ErrorAction SilentlyContinue |
            Where-Object { $before -notcontains $_.Id })
$alive = $true
try { $null = Get-Process -Id $p.Id -ErrorAction Stop } catch { $alive = $false }
Write-Output ('2sn: loader yasiyor=' + $alive + ' yeni conhost sayisi=' + $after2.Count)
if (-not $alive -and $after2.Count -eq 0) { Write-Output 'KABUL16: GECTI' }
else { Write-Output 'KABUL16: GECMEDI' }
