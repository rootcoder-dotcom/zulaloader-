# hang adresi 0x6b1b2945 / 0x6b1b2df4 hangi modulde?
Start-Process -FilePath 'C:\zula\ZulaHelper.exe'
Start-Sleep -Seconds 4
$p = Get-Process ZulaHelper -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { 'ZulaHelper baslamadi'; exit 1 }
Write-Output ('pid=' + $p.Id)
foreach ($addr in @(0x6b1b2945, 0x6b1b2df4)) {
    $mod = $p.Modules | Where-Object {
        $_.BaseAddress.ToInt64() -le $addr -and
        ($_.BaseAddress.ToInt64() + $_.ModuleMemorySize) -gt $addr
    } | Select-Object -First 1
    if ($mod) {
        $off = $addr - $mod.BaseAddress.ToInt64()
        Write-Output ('0x{0:X} -> {1} base=0x{2:X} off=0x{3:X}' -f $addr, $mod.ModuleName, $mod.BaseAddress.ToInt64(), $off)
    } else {
        Write-Output ('0x{0:X} -> modul bulunamadi' -f $addr)
    }
}
# modul listesi (kisa)
Write-Output '--- yuklu moduller ---'
$p.Modules | ForEach-Object { Write-Output ('0x{0:X8} {1}' -f $_.BaseAddress.ToInt64(), $_.ModuleName) }
