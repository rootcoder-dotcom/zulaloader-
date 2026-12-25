Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Tok {
  [DllImport("advapi32.dll", SetLastError=true)] public static extern bool OpenProcessToken(IntPtr h, uint acc, out IntPtr tok);
  [DllImport("advapi32.dll", SetLastError=true)] public static extern bool GetTokenInformation(IntPtr tok, int cls, IntPtr buf, int len, out int need);
  [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(uint acc, bool inh, int pid);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
}
"@
function Get-IL($proc) {
  if (-not $proc) { return "?" }
  $h = [Tok]::OpenProcess(0x0400, $false, $proc.Id)  # QUERY_INFORMATION
  if ($h -eq [IntPtr]::Zero) { return "open-fail:" + [Runtime.InteropServices.Marshal]::GetLastWin32Error() }
  $tok = [IntPtr]::Zero
  if (-not [Tok]::OpenProcessToken($h, 0x0008, [ref]$tok)) { [Tok]::CloseHandle($h) | Out-Null; return "tok-fail" }
  $need = 0
  [Tok]::GetTokenInformation($tok, 18, [IntPtr]::Zero, 0, [ref]$need) | Out-Null
  $buf = [Runtime.InteropServices.Marshal]::AllocHGlobal($need)
  $ok = [Tok]::GetTokenInformation($tok, 18, $buf, $need, [ref]$need)
  $sid = [Runtime.InteropServices.Marshal]::ReadIntPtr($buf)
  $s = New-Object System.Security.Principal.SecurityIdentifier($sid)
  [Runtime.InteropServices.Marshal]::FreeHGlobal($buf)
  [Tok]::CloseHandle($tok) | Out-Null
  [Tok]::CloseHandle($h) | Out-Null
  return $s.Value
}
foreach ($n in @('zula','ZulaHelper','zula_BE','explorer')) {
  $p = Get-Process $n -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($p) { "$n pid=$($p.Id) il=$(Get-IL $p)" } else { "$n yok" }
}
