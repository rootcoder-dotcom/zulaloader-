# dumpdiff.ps1 - iki ESP dump'ini addr uzerinden diff'ler (Asama 2)
# Kullanim: powershell -File tools\dumpdiff.ps1 C:\zula\dump_stand.txt C:\zula\dump_fwd.txt
# Dump satir formati: "E addr=0xXXXXXXXX cls=XX d=<64 signed int, 0x00..0xFF>"
param(
    [Parameter(Mandatory=$true)][string]$A,
    [Parameter(Mandatory=$true)][string]$B
)

function Load-Dump([string]$path) {
    $map = @{}
    foreach ($line in [System.IO.File]::ReadAllLines($path)) {
        if ($line -notmatch '^(E|R) addr=0x([0-9A-Fa-f]{8}) cls=([0-9A-F]{2}) d=(.+)$') { continue }
        if ($Matches[1] -eq 'R') { continue }        # R = me blogu, node diff disi
        $vals = $Matches[4] -split ','
        if ($vals.Count -ne 64) { continue }
        $map[$Matches[2].ToUpper()] = $vals
    }
    return $map
}

if (-not (Test-Path $A)) { Write-Output "YOK: $A"; exit 1 }
if (-not (Test-Path $B)) { Write-Output "YOK: $B"; exit 1 }

$mapA = Load-Dump $A
$mapB = Load-Dump $B
$keysA = @($mapA.Keys)
$keysB = @($mapB.Keys)
$common = @($keysA | Where-Object { $mapB.ContainsKey($_) })
$onlyA = @($keysA).Count - $common.Count
$onlyB = @($keysB).Count - $common.Count

Write-Output "A=$($keysA.Count) node  B=$($keysB.Count) node  ortak=$($common.Count)  yalnizA=$onlyA  yalnizB=$onlyB"

# per-offset kac ortak node'da degisti + ornek delta
$offCnt = @{}
$offEx  = @{}
$changedNodes = 0
$detail = @()

foreach ($addr in $common) {
    $va = $mapA[$addr]
    $vb = $mapB[$addr]
    $ch = @()
    for ($i = 0; $i -lt 64; $i++) {
        if ($va[$i] -ne $vb[$i]) {
            $off = $i * 4
            $da = 0L; $db = 0L
            [void][int64]::TryParse($va[$i], [ref]$da)
            [void][int64]::TryParse($vb[$i], [ref]$db)
            $delta = $db - $da
            $key = '0x{0:X}' -f $off
            if (-not $offCnt.ContainsKey($key)) { $offCnt[$key] = 0; $offEx[$key] = @() }
            $offCnt[$key]++
            if ($offEx[$key].Count -lt 3) { $offEx[$key] += "$addr d=$delta" }
            $ch += "$key($da->$db d=$delta)"
        }
    }
    if ($ch.Count -gt 0) {
        $changedNodes++
        if ($detail.Count -lt 60) { $detail += "$addr : $($ch -join ' ')" }
    }
}

Write-Output ""
Write-Output "=== degisen node: $changedNodes / $($common.Count) ==="
Write-Output "=== offset bazinda (kac node'da degisti, azalan) ==="
foreach ($k in ($offCnt.Keys | Sort-Object { -$offCnt[$_] })) {
    Write-Output ("{0,6} node  {1}  ornek: {2}" -f $offCnt[$k], $k, ($offEx[$k] -join ' | '))
}
Write-Output ""
Write-Output "=== node detay (ilk 60) ==="
$detail | ForEach-Object { Write-Output $_ }
