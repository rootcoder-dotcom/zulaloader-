$ErrorActionPreference = 'SilentlyContinue'
'--- C:\Zula son degisen dosyalar (son 30 dk) ---'
$since = (Get-Date).AddMinutes(-30)
Get-ChildItem 'C:\Zula' -Recurse -File -Force -ErrorAction SilentlyContinue |
    Where-Object { $_.LastWriteTime -gt $since } |
    Sort-Object LastWriteTime -Descending |
    Select-Object -First 40 FullName, Length, LastWriteTime |
    Format-Table -AutoSize | Out-String
'--- BattlEye klasoru ---'
Get-ChildItem 'C:\Zula\Game\BattlEye' -Recurse -Force -ErrorAction SilentlyContinue |
    Select-Object FullName, Length, LastWriteTime | Format-Table -AutoSize | Out-String
