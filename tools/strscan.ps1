param([string]$Path = 'C:\Zula\Game\acknex.dll')
$ErrorActionPreference = 'Stop'
$b = [IO.File]::ReadAllBytes($Path)
$s = [Text.Encoding]::ASCII.GetString($b)
$keys = @('DirectInput8Create','dinput8.dll','DINPUT8.dll','GetRawInputData','RegisterRawInputDevices','GetRawInputBuffer','GetCursorPos','SetCursorPos','WM_INPUT','RIDEV_INPUTSINK','ClipCursor','ShowCursor','mouse_event','GetAsyncKeyState')
foreach ($k in $keys) {
  $idx = @()
  $i = 0
  while ($true) {
    $i = $s.IndexOf($k, $i)
    if ($i -lt 0) { break }
    $idx += ('0x{0:X}' -f $i)
    $i += $k.Length
    if ($idx.Count -ge 5) { break }
  }
  if ($idx.Count -gt 0) { "$k  ->  $($idx -join ', ')" } else { "$k  ->  YOK" }
}
"dosya boyutu=$($b.Length)"
