# A1: var kayit tablosundan ENGINE_VARS alan haritasini cikar (avars.h yerine)
# cikti: C:\zula\engine_vars.txt
$ErrorActionPreference = 'Stop'
$bin = "C:\zula\Game\acknex.dll"
$dis = "C:\zula\acknex_disasm.txt"
$out = "C:\zula\engine_vars.txt"

$b = [System.IO.File]::ReadAllBytes($bin)

function Get-Str([uint32]$rva) {
    # .rdata: VA 0x1B0000  RawPtr 0x1AF000  RawSize 0x57600
    if ($rva -lt 0x1B0000 -or $rva -ge 0x207491) { return $null }
    $fo = 0x1AF000 + ($rva - 0x1B0000)
    $s = ""
    for ($i = 0; $i -lt 64; $i++) {
        $c = $b[$fo + $i]
        if ($c -eq 0) { break }
        if ($c -lt 32 -or $c -gt 126) { return $null }
        $s += [char]$c
    }
    if ($s.Length -eq 0) { return $null }
    return $s
}

$ms = Select-String -Path $dis -Pattern "call\s+1001BDF0" -Context 4,0
$lines = New-Object System.Collections.ArrayList
foreach ($m in $ms) {
    $pushes = @()
    foreach ($l in @($m.Context.PreContext)) {
        if ($l -match 'push\s+(1[0-9A-F]{7,8})h') { $pushes += [uint32]::Parse($Matches[1], 'HexNumber') }
    }
    if ($pushes.Count -lt 2) { continue }
    $slot = $pushes[0]; $str = [uint32]($pushes[1] - 0x10000000)   # VA -> RVA
    $nm = Get-Str $str
    if (-not $nm) { continue }
    if ($slot -ge 0x10243578 -and $slot -lt 0x1024406C) {
        $rva = [uint32]($slot - 0x10000000)
        $off = [uint32]($slot - 0x10243578)
        [void]$lines.Add($nm.PadRight(26) + " EV+" + $off.ToString("X3") + "  RVA 0x" + $rva.ToString("X"))
    } else {
        $rva = [uint32]($slot - 0x10000000)
        [void]$lines.Add($nm.PadRight(26) + " ----  slot disi 0x" + $rva.ToString("X"))
    }
}

"ENGINE_VARS (RVA 0x243578, boyut 0xAF4) alan haritasi - acknex 8.4.6.1 A8" | Set-Content $out -Encoding utf8
" kayit cagrisi: $($ms.Count)   cozulen: $($lines.Count)" | Add-Content $out
"" | Add-Content $out
$lines | Sort-Object | ForEach-Object { $_ } | Add-Content $out
Write-Host "yazildi: $out  satir=$($lines.Count)"
