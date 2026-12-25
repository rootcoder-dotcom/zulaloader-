# gorev 3: loader.exe --quiet hedefli .lnk varsa guncelle
$ws = New-Object -ComObject WScript.Shell
$desktop = [Environment]::GetFolderPath('Desktop')
$found = 0
foreach ($f in (Get-ChildItem -Path $desktop -Filter '*.lnk' -ErrorAction SilentlyContinue)) {
    $lnk = $ws.CreateShortcut($f.FullName)
    $t = $lnk.TargetPath
    if ($t -and ($t -ieq 'C:\zula\loader.exe' -or $t -ieq 'C:\Users\Baran\Desktop\zula\loader.exe' -or (Split-Path $t -Leaf) -ieq 'loader.exe')) {
        if ($lnk.Arguments -notmatch '--quiet') {
            $lnk.Arguments = '--quiet'
            $lnk.Save()
            Write-Output ('GUNCELLENDI: ' + $f.Name + ' -> args=' + $lnk.Arguments)
        } else {
            Write-Output ('ZATEN QUIET: ' + $f.Name)
        }
        $found++
    }
}
if ($found -eq 0) { Write-Output 'loader lnk YOK (desktop)' }
