$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class RS {
  [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(uint a, bool i, uint pid);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("ntdll.dll")] public static extern int NtResumeProcess(IntPtr h);
}
"@
$z=Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if(-not $z){ 'zula yok'; exit 2 }
$h=[RS]::OpenProcess(0x0800,$false,[uint32]$z.Id)
"h=$h err=$([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
if($h -ne [IntPtr]::Zero){ "resume=$([RS]::NtResumeProcess($h))"; [RS]::CloseHandle($h)|Out-Null }
Start-Sleep -Milliseconds 500
"responding=$((Get-Process -Id $z.Id).Responding)"
