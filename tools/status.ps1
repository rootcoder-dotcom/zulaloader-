$z = Get-Process zula -ErrorAction SilentlyContinue
if ($z) { "zula calisiyor pid=$($z.Id) baslangic=$($z.StartTime)" } else { "zula kapali" }
$o = Get-Process ZulaHelper -ErrorAction SilentlyContinue
if ($o) { "ZulaHelper calisiyor pid=$($o.Id)" } else { "ZulaHelper yok" }
