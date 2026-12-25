$out = @()
foreach($p in (Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -match 'zula' })){
  $he = $null
  try { $he = $p.HasExited } catch { $he = 'ERR' }
  $th = $null
  try { $th = $p.Threads.Count } catch { $th = 'ERR' }
  $st = $null
  try { $st = $p.StartTime } catch { $st = 'ERR' }
  $out += [PSCustomObject]@{ Id=$p.Id; HasExited=$he; Threads=$th; StartTime=$st }
}
$out | Format-Table -AutoSize

"--- Toplam surec sayisi ---"
(Get-Process -ErrorAction SilentlyContinue).Count
"--- zula sayisi ---"
(Get-Process -Name zula -ErrorAction SilentlyContinue | Measure-Object).Count
