$ErrorActionPreference = 'Stop'
try {
    $src = 'C:\Users\Baran\Desktop\zula\build\shinput\dinput8.dll'
    $dst = 'C:\Zula\Game\dinput8.dll'
    if (Test-Path $dst) {
        $oldLen = (Get-Item $dst).Length
        $newLen = (Get-Item $src).Length
        if ($oldLen -ne $newLen) {
            $bak = $dst + '.bak_' + (Get-Date -Format 'yyyyMMdd_HHmmss')
            Copy-Item $dst $bak -Force
            "mevcut dinput8.dll yedeklendi: $bak"
        }
    }
    Copy-Item $src $dst -Force
    "OK proxy -> $dst (" + (Get-Item $dst).Length + " bayt)"
    exit 0
} catch {
    "HATA: $($_.Exception.Message)"
    exit 1
}
