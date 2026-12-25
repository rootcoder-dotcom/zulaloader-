# AMD TDR / display reset + WER AppHang rapor detayi
$since = (Get-Date).AddMinutes(-40)
'--- Display / TDR eventleri (System) ---'
$disp = Get-WinEvent -FilterHashtable @{ LogName = 'System'; StartTime = $since } -ErrorAction SilentlyContinue |
        Where-Object { $_.ProviderName -match 'Display|amd|nvlddmkm' -or $_.Id -in 4101,4103 }
if ($disp) {
    foreach ($d in $disp | Select-Object -First 10) {
        Write-Output ($d.TimeCreated.ToString('HH:mm:ss') + ' ' + $d.ProviderName + ' id=' + $d.Id + ' :: ' + ($d.Message -replace "`r`n", ' '))
    }
} else { 'TDR/display event YOK' }

'--- ZulaHelper surec durumu ---'
$p = Get-Process ZulaHelper -ErrorAction SilentlyContinue
if ($p) { $p | Select-Object Id, Responding, StartTime, @{n='Threads';e={$_.Threads.Count}} | Format-Table -AutoSize | Out-String }
else { 'ZulaHelper YOK (oldu)' }

'--- WER AppHang raporlari ---'
$wer = Get-ChildItem 'C:\ProgramData\Microsoft\Windows\WER\ReportArchive' -Directory -ErrorAction SilentlyContinue |
       Where-Object { $_.Name -like 'AppHang_ZulaHelper*' } | Sort-Object LastWriteTime -Descending | Select-Object -First 2
if (-not $wer) { 'WER arsiv YOK' }
foreach ($w in $wer) {
    Write-Output ('=== ' + $w.Name + ' (' + $w.LastWriteTime.ToString('HH:mm:ss') + ') ===')
    $rf = Join-Path $w.FullName 'Report.wer'
    if (Test-Path $rf) {
        Get-Content $rf | Where-Object {
            $_ -match '^(Sig|DynamicSig|EventType|AppPath|Response|OsInfo\[0\]|Ui\[0\])'
        } | Select-Object -First 40
    } else { 'Report.wer yok' }
}
'--- log son 6 ---'
Get-Content 'C:\zula\overlay.log' -Tail 6
