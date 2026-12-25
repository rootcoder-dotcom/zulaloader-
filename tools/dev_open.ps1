param([string]$Name = 'zuladrv2')
# Gercek CreateFileW ile device acma kontrolu.
# FileStream / [IO.File]::Open device'lerde calismaz (ERROR_INVALID_NAME).
$src = @'
using System;
using System.Runtime.InteropServices;
public static class DEVOPEN {
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern IntPtr CreateFileW(string name, uint access, uint share,
      IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll")]
  public static extern bool CloseHandle(IntPtr h);
}
'@
if (-not ('DEVOPEN' -as [type])) { Add-Type -TypeDefinition $src -ErrorAction Stop }

# GENERIC_READ | GENERIC_WRITE = 0xC0000000 (PS 5.1 hex literal'i int yapar,
# bu yuzden acikca UInt32 olarak veriyoruz).
$access = [uint32]3221225472
$h = [DEVOPEN]::CreateFileW(('\\.\' + $Name), $access, 0,
                            [IntPtr]::Zero, 3, 0, [IntPtr]::Zero)
if ($h -ne [IntPtr](-1) -and $h -ne [IntPtr]::Zero) {
    [DEVOPEN]::CloseHandle($h) | Out-Null
    exit 0
}
exit 1
