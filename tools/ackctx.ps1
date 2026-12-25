param([string]$Path = 'C:\zula\acklog.txt', [int[]]$Lines = @(603, 610, 645, 857, 1126), [int]$Pad = 7)
$c = Get-Content $Path
foreach ($n in $Lines) {
    $a = [Math]::Max(0, $n - 1 - $Pad)
    $b = [Math]::Min($c.Count - 1, $n - 1 + 5)
    "==== satir $n (toplam $($c.Count)) ===="
    for ($i = $a; $i -le $b; $i++) { (($i + 1).ToString() + ': ' + $c[$i]) }
    ''
}
