# FAZ 0 kabul testi: driver-not-ready / game-waiting / attach / status / detach /
# game-closed dongusu / quit. Test kancalari: --test-nodrv, --test-nogame,
# --test-gamepid <pid> (oyun yerine izlenecek surec).
$ErrorActionPreference = 'Continue'
$exe = 'C:\zula\loader.exe'
$log = 'C:\zula\inject.log'
function Lines($n) { Get-Content $log -Tail $n -ErrorAction SilentlyContinue }

'--- 1) driver not ready ---'
$p = Start-Process -FilePath $exe -ArgumentList '--test-nodrv' -PassThru -RedirectStandardOutput C:\zula\ldr_a.txt
Start-Sleep -Seconds 2
'a: ' + ((Get-Content C:\zula\ldr_a.txt -ErrorAction SilentlyContinue) -join ' | ')
'a ayakta=' + [bool](Get-Process -Id $p.Id -ErrorAction SilentlyContinue)
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue

'--- 2) game waiting ---'
$p = Start-Process -FilePath $exe -ArgumentList '--test-nogame' -PassThru -RedirectStandardOutput C:\zula\ldr_b.txt
Start-Sleep -Seconds 2
'b: ' + ((Get-Content C:\zula\ldr_b.txt -ErrorAction SilentlyContinue) -join ' | ')
'b ayakta=' + [bool](Get-Process -Id $p.Id -ErrorAction SilentlyContinue)
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue

'--- 3) attach + komutlar + game closed + quit ---'
& $exe --console detach | Out-Null
Start-Sleep -Milliseconds 700
$np = Start-Process -FilePath notepad.exe -PassThru
Start-Sleep -Milliseconds 500
$si = New-Object System.Diagnostics.ProcessStartInfo
$si.FileName = $exe
$si.Arguments = '--test-gamepid ' + $np.Id
$si.UseShellExecute = $false
$si.RedirectStandardInput = $true
$si.RedirectStandardOutput = $true
$si.RedirectStandardError = $true
$proc = New-Object System.Diagnostics.Process
$proc.StartInfo = $si
$null = $proc.Start()
$out = New-Object System.Collections.ArrayList
$proc.add_OutputDataReceived({ param($s, $e) if ($e.Data) { $null = $out.Add($e.Data) } })
$proc.BeginOutputReadLine()
Start-Sleep -Seconds 3
'attach sonrasi: ' + (Lines 5) -join ' | '
$proc.StandardInput.WriteLine('status')
Start-Sleep -Milliseconds 700
$proc.StandardInput.WriteLine('detach')
Start-Sleep -Milliseconds 900
'detach sonrasi cikti: ' + ($out -join ' | ')
Stop-Process -Id $np.Id -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 2
'game closed sonrasi: ' + ((Lines 8) -join ' | ')
$proc.StandardInput.WriteLine('quit')
Start-Sleep -Seconds 1
'quit sonrasi ayakta=' + [bool](Get-Process -Id $proc.Id -ErrorAction SilentlyContinue)
'--- cikti ---'
$out | ForEach-Object { $_ }
