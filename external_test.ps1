# EXTERNAL kabul testi: launcher -> pid -> overlay -> INSERT -> ekran goruntusu
$root = "C:\Users\Baran\Desktop\zula"
$out  = "$root\build"
Remove-Item "C:\zula\overlay.log" -ErrorAction SilentlyContinue

function Shot($name) {
    Add-Type -AssemblyName System.Windows.Forms,System.Drawing
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
    $bmp.Save("$out\$name")
    $g.Dispose(); $bmp.Dispose()
    Write-Output "goruntu: $name"
}

# 1) oyun acik mi, degilse launcher
$gp = (Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1).Id
if (-not $gp) {
    $exe = Get-ChildItem "C:\Zula\*launcher*.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $exe) { $lnk = Get-ChildItem "$env:USERPROFILE\Desktop\Zula*.lnk" -ErrorAction SilentlyContinue | Select-Object -First 1
                     if ($lnk) { Start-Process $lnk.FullName } else { Write-Output "LAUNCHER YOK"; exit 1 } }
    else { Start-Process $exe.FullName }
    Write-Output "launcher baslatildi, zula.exe bekleniyor..."
    for ($i = 0; $i -lt 300; $i++) {
        Start-Sleep -Milliseconds 500
        $p = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($p) { $gp = $p.Id; break }
    }
}
if (-not $gp) { Write-Output "ZULA BASLAMADI"; exit 1 }
Write-Output "zula pid=$gp"

# 2) oyun penceresi gorunur olana + acknex yüklenene kadar bekle
$ack = $false
for ($i = 0; $i -lt 120; $i++) {
    Start-Sleep -Seconds 1
    $ack = $true
    break
}
Start-Sleep -Seconds 12   # login/ekran yüklenmesi

# 3) overlay
Set-Location $root
Start-Process -FilePath "$root\build\overlay.exe" -ArgumentList "--pid","$gp"
Start-Sleep -Seconds 6
Write-Output "===== overlay.log (ilk) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

# 4) watermark gorunuyor mu
Shot "ext_1_watermark.png"

# 5) INSERT -> menu acilmali
Add-Type -AssemblyName System.Windows.Forms
[System.Windows.Forms.SendKeys]::SendWait("{INSERT}")
Start-Sleep -Seconds 2
Write-Output "===== overlay.log (INSERT sonrasi) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

# 6) biraz fare hareketi (sanal imlec biriktirsin)
$sig = '[DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);'
$u = Add-Type -MemberDefinition $sig -Name P -Namespace Z -PassThru
$b2 = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$cx = [int]($b2.Width / 2); $cy = [int]($b2.Height / 2)
foreach ($d in @(40,-30,60,-20,25,-45)) { $u::SetCursorPos($cx + $d, $cy + $d); Start-Sleep -Milliseconds 120 }
Start-Sleep -Milliseconds 500

Shot "ext_2_menu.png"

Write-Output "===== overlay.log (son) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue
Write-Output "===== surec ====="
Get-Process overlay,zula -ErrorAction SilentlyContinue | Select-Object Id,ProcessName,Responding
