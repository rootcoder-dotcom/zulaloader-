$ErrorActionPreference = 'Continue'
Get-CimInstance Win32_Process -Filter "Name='zula.exe'" | ForEach-Object {
    "pid=$($_.ProcessId) ppid=$($_.ParentProcessId)"
    "cmd=$($_.CommandLine)"
    "exe=$($_.ExecutablePath)"
}
"--- parent ---"
$p = Get-CimInstance Win32_Process -Filter "Name='zula.exe'" | Select-Object -First 1
if ($p) {
    $pp = Get-CimInstance Win32_Process -Filter "ProcessId=$($p.ParentProcessId)" -ErrorAction SilentlyContinue
    if ($pp) { "pp name=$($pp.Name) cmd=$($pp.CommandLine)" }
}
