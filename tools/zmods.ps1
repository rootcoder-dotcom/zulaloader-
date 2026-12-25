$ErrorActionPreference = 'Continue'
try {
  $p = Get-Process zula -ErrorAction Stop
  $mods = $p.Modules
  "modul sayisi=$($mods.Count)"
  $mods | Where-Object { $_.ModuleName -match 'dinput|xinput|hid|raw|d3d9|ddraw|winmm' } | ForEach-Object { $_.ModuleName + "  " + $_.FileName }
} catch {
  "modul okunamadi: " + $_.Exception.Message
}
