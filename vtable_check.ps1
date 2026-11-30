# IDirect3D9 / IDirect3DDevice9 vtable indekslerini d3d9.h'den sayar
$h = "C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\shared\d3d9.h"
if (-not (Test-Path $h)) { Write-Output "d3d9.h yok"; exit 1 }
$lines = Get-Content $h

function Count-Range([string]$startPat, [int]$endLine, [string[]]$want) {
    $start = 0
    for ($i = 0; $i -lt $lines.Count; $i++) {
        if ($lines[$i] -match $startPat) { $start = $i; break }
    }
    if ($start -eq 0) { Write-Output ("BULUNAMADI: " + $startPat); return }
    Write-Output ""
    Write-Output ("---- " + $startPat + "  (satir " + $start + " -> " + $endLine + ") ----")
    $n = 0
    for ($i = $start; $i -lt $endLine; $i++) {
        $l = $lines[$i]
        $name = $null
        if ($l -match 'STDMETHOD_\(\s*\w+\s*,\s*(\w+)\s*\)') { $name = $Matches[1] }
        elseif ($l -match 'STDMETHOD\((\w+)\)')              { $name = $Matches[1] }
        if ($name) {
            if ($want -contains $name) { Write-Output ("  idx=" + $n + "  " + $name) }
            $n++
        }
    }
    Write-Output ("  toplam metod: " + $n)
}

Count-Range 'DECLARE_INTERFACE_\(IDirect3D9, IUnknown\)'            429 @('QueryInterface','CreateDevice','GetAdapterMonitor')
Count-Range 'DECLARE_INTERFACE_\(IDirect3DDevice9, IUnknown\)'    2038 @('Reset','Present','BeginScene','EndScene','GetBackBuffer','SetRenderTarget','QueryInterface')
