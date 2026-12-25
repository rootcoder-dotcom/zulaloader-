$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class D {
  [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)]
  public static extern IntPtr CreateFileW(string n, uint acc, uint sh, IntPtr sa, uint disp, uint fl, IntPtr tmpl);
}
"@
$h = [D]::CreateFileW('\\.\zuladrv2', 0x80000000 -bor 0x40000000, 0, [IntPtr]::Zero, 3, 0, [IntPtr]::Zero)
$e = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
if ($h -eq [IntPtr]::new(-1)) { 'CreateFile FAIL err=' + $e } else { 'CreateFile OK handle=' + $h }
