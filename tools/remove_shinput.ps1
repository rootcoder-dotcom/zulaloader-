$ErrorActionPreference = 'Continue'
$dst = 'C:\Zula\Game\dinput8.dll'
if (Test-Path $dst) {
    Remove-Item $dst -Force
    "kaldirildi: $dst"
} else {
    "zaten yok: $dst"
}
Get-ChildItem 'C:\Zula\Game' -Filter 'dinput8.dll.bak_*' -ErrorAction SilentlyContinue |
    ForEach-Object { "yedek: $($_.FullName)" }
