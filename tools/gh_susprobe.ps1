$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class SP {
  [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(uint a, bool i, uint pid);
  [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenThread(uint a, bool i, uint id);
  [DllImport("kernel32.dll")] public static extern uint SuspendThread(IntPtr h);
  [DllImport("kernel32.dll")] public static extern uint ResumeThread(IntPtr h);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("ntdll.dll")] public static extern int NtSuspendProcess(IntPtr h);
  [DllImport("ntdll.dll")] public static extern int NtResumeProcess(IntPtr h);
}
"@
$z=Get-Process zula
"pid=$($z.Id) threadsDotNet=$($z.Threads.Count)"
$h=[SP]::OpenProcess(0x0800,$false,[uint32]$z.Id)
"OpenProcess(0x800) h=$h err=$([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
if($h -ne [IntPtr]::Zero){
  "NtSuspend=$([SP]::NtSuspendProcess($h))"; Start-Sleep -Milliseconds 300
  "NtResume=$([SP]::NtResumeProcess($h))"; [SP]::CloseHandle($h)|Out-Null
}
$ids=@(Get-CimInstance Win32_Thread -Filter "ProcessHandle='$($z.Id)'" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Handle)
"cimThread=$($ids.Count)"
if($ids.Count -gt 0){
  $th=[SP]::OpenThread(0x0002,$false,[uint32]$ids[0])
  "OpenThread(first) h=$th err=$([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
  if($th -ne [IntPtr]::Zero){ [SP]::ResumeThread($th)|Out-Null; [SP]::CloseHandle($th)|Out-Null }
}
