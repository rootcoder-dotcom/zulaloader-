$ErrorActionPreference = 'Continue'
$p = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { 'zula yok'; exit 1 }
"zula pid=$($p.Id) wow=$([Environment]::Is64BitOperatingSystem) baslik='$($p.MainWindowTitle)' yanit=$($p.Responding)"
Get-CimInstance Win32_Process -Filter "Name='zula.exe'" | ForEach-Object { "exe=$($_.ExecutablePath)" }
& 'C:\Users\Baran\Desktop\zula\build\zspy.exe' $p.Id 2>&1 | Out-String
