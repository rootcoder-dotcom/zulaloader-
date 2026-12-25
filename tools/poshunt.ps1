# poshunt.ps1 - entity pozisyon offset'ini diferansiyel olarak bulur.
# Oyun ACIK + menu KAPALI olmali; kullanici hareket eder.
# 6 ardisik dump alir, adres eslesmeli 3-int delta skorlar, en iyi
# offsetleri yazar. Cikti: C:\zula\poshunt_out.txt
$ErrorActionPreference='Stop'
$dump='C:\zula\esp_dump.txt'
$on='C:\zula\esp_dump.on'
$out='C:\zula\poshunt_out.txt'
$tmp=@()

function Snap([int64]$from, [int64]$to){
  $fs=[IO.File]::Open($dump,'Open','Read','ReadWrite')
  try{
    $fs.Seek($from,'Begin')|Out-Null
    $buf=New-Object byte[] ($to-$from)
    $fs.Read($buf,0,$buf.Length)|Out-Null
    $txt=[Text.Encoding]::ASCII.GetString($buf)
  } finally { $fs.Dispose() }
  $m=@{}
  foreach($line in ($txt -split "`n")){
    if($line -match '^E addr=0x([0-9A-Fa-f]{8}) cls=([0-9A-F]{2}) d=(.+)$'){
      $v=$Matches[3] -split ','
      if($v.Count -eq 64){ $m[$Matches[1].ToUpper()]=$v }
    }
  }
  return $m
}

Remove-Item $out -Force -ErrorAction SilentlyContinue
Remove-Item $on -Force -ErrorAction SilentlyContinue
$base=(Get-Item $dump -ErrorAction SilentlyContinue).Length
if($null -eq $base){ $base=0 }
New-Item -ItemType File -Path $on | Out-Null
"av basladi (base=$base)" | Tee-Object $out -Append

$prevLen=[int64](Get-Item $dump).Length
for($n=1;$n -le 6;$n++){
  $deadline=(Get-Date).AddSeconds(14)
  while((Get-Date) -lt $deadline){
    Start-Sleep -Milliseconds 400
    $len=[int64](Get-Item $dump).Length
    if($len -gt $prevLen){ break }
  }
  $len=[int64](Get-Item $dump).Length
  if($len -le $prevLen){ "snap$n : dump buyumedi" | Tee-Object $out -Append; continue }
  $tmp += ,(Snap $prevLen $len)
  $prevLen=$len
  "snap$n alindi (node=$($tmp[-1].Count))" | Tee-Object $out -Append
}
Remove-Item $on -Force -ErrorAction SilentlyContinue

$score=@{}
for($p=0;$p -lt $tmp.Count-1;$p++){
  $a=$tmp[$p]; $b=$tmp[$p+1]
  foreach($ad in @($a.Keys | Where-Object { $b.ContainsKey($_) })){
    $va=$a[$ad]; $vb=$b[$ad]
    for($i=0;$i -le 60;$i++){
      $chg=0; $ok=$true
      for($j=$i;$j -le $i+2;$j++){
        $x=[int64]$va[$j]; $y=[int64]$vb[$j]
        $d=[Math]::Abs($y-$x)
        if($d -ge 200 -and $d -le 0x200000){ $chg++ }
        elseif($d -gt 0 -and $d -lt 200){ }
        else { $ok=$false; break }
      }
      if($ok -and $chg -ge 2){ $score[$i]=1+$score[$i] }
    }
  }
}
"--- adaylar ---" | Tee-Object $out -Append
$score.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 15 | ForEach-Object {
  ("0x{0:X} (dword {1}) skor={2}" -f ($_.Key*4), $_.Key, $_.Value) | Tee-Object $out -Append
}
