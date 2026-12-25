# poshunt2.ps1 - SADECE hp'si 50..200 olan (oyuncu) dugumlerde iki dump
# arasindaki degisen alanlari skorlar. Oyun acik + menu kapali olmali.
$ErrorActionPreference='Stop'
$dump='C:\zula\esp_dump.txt'; $on='C:\zula\esp_dump.on'; $out='C:\zula\poshunt2_out.txt'
function Snap([int64]$from,[int64]$to){
  $fs=[IO.File]::Open($dump,'Open','Read','ReadWrite')
  try{ $fs.Seek($from,'Begin')|Out-Null; $b=New-Object byte[] ($to-$from)
       $fs.Read($b,0,$b.Length)|Out-Null; $t=[Text.Encoding]::ASCII.GetString($b) }
  finally{ $fs.Dispose() }
  $m=@{}
  foreach($line in ($t -split "`n")){
    if($line -match '^E addr=0x([0-9A-Fa-f]{8}) cls=([0-9A-F]{2}) d=(.+)$'){
      $v=$Matches[3] -split ','
      if($v.Count -eq 64){ $hp=[int64]$v[9]; if($hp -ge 50 -and $hp -le 200){ $m[$Matches[1].ToUpper()]=$v } }
    }
  }
  $m
}
Remove-Item $out -Force -ErrorAction SilentlyContinue
New-Item -ItemType File -Path $on -Force | Out-Null
$prev=[int64](Get-Item $dump).Length
$snaps=@()
for($n=1;$n -le 2;$n++){
  $dl=(Get-Date).AddSeconds(16)
  while((Get-Date) -lt $dl){ Start-Sleep -Milliseconds 300; if((Get-Item $dump).Length -gt $prev){break} }
  $len=[int64](Get-Item $dump).Length
  $snaps += ,(Snap $prev $len); $prev=$len
  "snap$n oyuncu-dugum=$($snaps[-1].Count)" | Tee-Object $out -Append
}
Remove-Item $on -Force -ErrorAction SilentlyContinue
$a=$snaps[0]; $b=$snaps[1]
$score=@{}
$nPair=0
foreach($ad in @($a.Keys | Where-Object { $b.ContainsKey($_) })){
  $nPair++
  $va=$a[$ad]; $vb=$b[$ad]
  for($i=0;$i -le 60;$i++){
    $chg=0; $ok=$true; $disp=@()
    for($j=$i;$j -le $i+2;$j++){
      $x=[int64]$va[$j]; $y=[int64]$vb[$j]; $d=[Math]::Abs($y-$x)
      $disp += $d
      if($d -ge 300 -and $d -le 0x400000){$chg++} elseif($d -gt 0 -and $d -lt 300){} else {$ok=$false;break}
    }
    if($ok -and $chg -ge 2){ $score[$i]=1+$score[$i] }
  }
}
"eslesen oyuncu=$nPair" | Tee-Object $out -Append
$score.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 12 | ForEach-Object {
  ("0x{0:X} skor={1}" -f ($_.Key*4), $_.Value) | Tee-Object $out -Append
}
