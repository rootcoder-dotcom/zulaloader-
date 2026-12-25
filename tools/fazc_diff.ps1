# fazc_diff.ps1 - FAZ C pozisyon diferansiyel dogrulama
# Kullanim (oyun acikken, her asamada C:\zula\esp_dump.on olustur):
#   powershell -File tools\fazc_diff.ps1 -Stand dump_stand.txt -Fwd dump_fwd.txt `
#       [-Right dump_right.txt] [-Jump dump_jump.txt]
# Dump satiri: "E addr=0xXXXXXXXX cls=XX d=<64 signed int>"; d[0]=0x00.
param(
    [Parameter(Mandatory=$true)][string]$Stand,
    [Parameter(Mandatory=$true)][string]$Fwd,
    [string]$Right = '',
    [string]$Jump = ''
)

function Load-Dump([string]$path) {
    $map = @{}
    foreach ($line in [System.IO.File]::ReadAllLines($path)) {
        if ($line -notmatch '^E addr=0x([0-9A-Fa-f]{8}) cls=([0-9A-F]{2}) d=(.+)$') { continue }
        $vals = $Matches[3] -split ','
        if ($vals.Count -ne 64) { continue }
        $map[$Matches[1].ToUpper()] = $vals
    }
    return $map
}

function Pair-Stats($a, $b) {
    $stat = @{}
    foreach ($addr in @($a.Keys | Where-Object { $b.ContainsKey($_) })) {
        $va = $a[$addr]; $vb = $b[$addr]
        for ($i = 0; $i -lt 64; $i++) {
            $x = 0L; $y = 0L
            [void][int64]::TryParse($va[$i], [ref]$x)
            [void][int64]::TryParse($vb[$i], [ref]$y)
            if ($x -eq $y) { continue }
            $d = $y - $x
            if (-not $stat.ContainsKey($i)) { $stat[$i] = @() }
            $stat[$i] += $d
        }
    }
    return $stat
}

function Show-Pair([string]$name, $a, $b) {
    $st = Pair-Stats $a $b
    Write-Output ""
    Write-Output "=== $name ==="
    $triples = @()
    foreach ($i in 0..61) {
        $cnt = 0; $mag = 0L; $ex = ''
        foreach ($j in $i..($i + 2)) {
            if (-not $st.ContainsKey($j)) { $cnt = -1; break }
            $ds = @($st[$j] | Where-Object { [Math]::Abs($_) -ge 1000 -and [Math]::Abs($_) -le 500000 })
            if ($ds.Count -lt 2) { $cnt = -1; break }
            $cnt += $ds.Count
            $mag += [int64]($ds | Measure-Object -Average | ForEach-Object { [Math]::Abs($_.Average) })
        }
        if ($cnt -ge 6) {
            $off = '0x{0:X}/{1:X}/{2:X}' -f ($i * 4), (($i + 1) * 4), (($i + 2) * 4)
            $triples += [pscustomobject]@{ Off = $off; Score = $cnt; Mag = $mag }
        }
    }
    if ($triples.Count -eq 0) {
        Write-Output "bitisik 3-int aday YOK (en az 2 node'da 1000..500000 delta beklenir)"
    } else {
        $triples | Sort-Object { -$_.Score } | Select-Object -First 12 |
            ForEach-Object { Write-Output ("{0,12}  skor={1,4}  |delta|={2}" -f $_.Off, $_.Score, $_.Mag) }
    }
}

$ds = Load-Dump $Stand
$df = Load-Dump $Fwd
Write-Output "stand=$($ds.Count) node  fwd=$($df.Count) node"
Show-Pair 'ILERI YURU -> dur (3 eksen birlikte degismeli)' $ds $df
if ($Right -and (Test-Path $Right)) {
    $dr = Load-Dump $Right
    Show-Pair 'SAGA YURU -> dur (2 eksen degismeli)' $ds $dr
}
if ($Jump -and (Test-Path $Jump)) {
    $dj = Load-Dump $Jump
    Show-Pair 'ZIPLA -> dur (1 eksen degismeli)' $ds $dj
}
Write-Output ""
Write-Output "Not: +0x68..+0x7C (6 sutun) ve +0xC8/+0xCC adaylarini karsilastir."
