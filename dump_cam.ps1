# A2: kamera objesine float YAZAN/OKUYAN offset'leri bul
# kamera globali onbellek: 0x10271E6C ; camera EV = 0x10243E90
$ErrorActionPreference = 'Stop'
$dis = "C:\zula\acknex_disasm.txt"
$out = "C:\zula\camera_offsets.txt"

$lines = [System.IO.File]::ReadAllLines($dis)
$res = New-Object System.Collections.ArrayList

for ($i = 0; $i -lt $lines.Count; $i++) {
    $l = $lines[$i]
    if ($l -notmatch '10271E6Ch') { continue }
    if ($l -notmatch 'mov\s+(eax|ebx|ecx|edx|esi|edi),dword ptr ds:\[10271E6Ch\]') { continue }
    $reg = $Matches[1]
    # sonraki 45 satirda fld / fstp / fild / fistp kalibi ara
    $end = [Math]::Min($i + 45, $lines.Count - 1)
    for ($j = $i + 1; $j -le $end; $j++) {
        $t = $lines[$j]
        if ($t -match "(fld|fstp|fild|fistp|fmul|fadd)\s+.*\[$reg\+([0-9A-F]+)h\]") {
            $kind = $Matches[1]
            $off = $Matches[2]
            $addr = ($t -split ':')[0].Trim()
            [void]$res.Add("$addr  $kind [$reg+0x$off]   <- load@ " + ($lines[$i] -split ':')[0].Trim())
        }
        if ($t -match "call\s+10[0-9A-F]{6}") { break }
    }
}

"camera objesi erisim offset'leri (kamera globali 10271E6C uzerinden)" | Set-Content $out -Encoding utf8
"ureten: dump_cam.ps1   bulunan: $($res.Count)" | Add-Content $out
"" | Add-Content $out
$res | ForEach-Object { $_ } | Add-Content $out
Write-Host "yazildi: $out  satir=$($res.Count)"
