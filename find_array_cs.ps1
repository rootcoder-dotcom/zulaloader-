param([uint32]$GamePid = 28652,
      [uint64]$Base = 0x61240000, [uint32]$ImgSz = 0x00A4C000,
      [uint32]$ArenaMin = 0x1627B7A8, [uint32]$ArenaMax = 0x1867C468)

$src = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class ZF {
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h, uint code, IntPtr inbuf, uint inlen, IntPtr outbuf, uint outlen, out uint ret, IntPtr ovl);
  public static IntPtr Open() { return CreateFileW(@"\\.\GLOBALROOT\Device\zuladrv2", 3221225472, 0, IntPtr.Zero, 3, 0, IntPtr.Zero); }
  public static bool Read(IntPtr h, uint pid, ulong addr, byte[] dst, int size) {
    int total = 24 + size; IntPtr buf = Marshal.AllocHGlobal(total);
    for(int i=0;i<total;i++) Marshal.WriteByte(buf,i,0);
    Marshal.WriteInt32(buf,0,(int)pid); Marshal.WriteInt64(buf,8,(long)addr); Marshal.WriteInt64(buf,16,(long)size);
    uint ret=0; bool ok=DeviceIoControl(h,0x222004,buf,(uint)total,buf,(uint)total,out ret,IntPtr.Zero);
    if(ok && ret>=24+size) Marshal.Copy(IntPtr.Add(buf,24),dst,0,size);
    Marshal.FreeHGlobal(buf); return ok && ret>=24+size;
  }
  public static uint R32(IntPtr h, uint pid, ulong addr) {
    byte[] b=new byte[4]; return Read(h,pid,addr,b,4)?BitConverter.ToUInt32(b,0):0;
  }
  public static List<string> Scan(IntPtr h, uint pid, ulong start, ulong end,
      uint arenaMin, uint arenaMax, int align, int arrOfs, int slotN)
  {
    var res = new List<string>();
    const int CH = 0x20000;
    byte[] chunk = new byte[CH + arrOfs + slotN*4 + 8];
    ulong span = (ulong)(arrOfs + slotN*4);
    for(ulong pos = start; pos + span < end; pos += CH) {
      int want = (int)Math.Min((ulong)CH, end - pos);
      if(!Read(h, pid, pos, chunk, want + arrOfs + slotN*4)) continue;
      int lim = want - 4;
      for(int i=0; i<=lim; i+=align) {
        int baseOff = i + arrOfs;
        int arenaCnt = 0, modCnt = 0, fullCnt = 0;
        uint first = 0;
        for(int k=0;k<slotN;k++){
          uint p = BitConverter.ToUInt32(chunk, baseOff + k*4);
          if(p != 0) fullCnt++;
          if(p >= arenaMin && p < arenaMax) {
            arenaCnt++;
            if(first==0) first = p;
          }
        }
        if(arenaCnt < 4) continue;
        // validate model != 0 for arena pointers
        for(int k=0;k<slotN;k++){
          uint p = BitConverter.ToUInt32(chunk, baseOff + k*4);
          if(p >= arenaMin && p < arenaMax) {
            uint m = R32(h, pid, p + 0xC);
            if(m != 0) modCnt++;
          }
        }
        if(modCnt >= 4) {
          var s = new System.Text.StringBuilder();
          s.AppendFormat("addr=0x{0:X8} full={1} arena={2} model_ok={3} |", pos+(ulong)i, fullCnt, arenaCnt, modCnt);
          for(int k=0;k<slotN;k++){
            uint p = BitConverter.ToUInt32(chunk, baseOff + k*4);
            uint m = (p>=arenaMin && p<arenaMax) ? R32(h,pid,p+0xC) : 0;
            s.AppendFormat(" [{0}]={1:X8}/m{2:X8}", k, p, m);
          }
          res.Add(s.ToString());
        }
      }
    }
    return res;
  }
}
'@
Add-Type -TypeDefinition $src
$h=[ZF]::Open()
if($h -eq [IntPtr](-1)){ 'DRV HATA'; exit 1 }
$regions = @(
  @('acknex.dll', [uint64]$Base, $Base+$ImgSz),
  @('Zula.exe', [uint64]0x400000, [uint64]0x81F000),
  @('arena', [uint64]$ArenaMin, [uint64]$ArenaMax)
)
foreach($r in $regions){
  $t0=Get-Date
  $hits=[ZF]::Scan($h,$GamePid,$r[1],$r[2],[uint32]$ArenaMin,[uint32]$ArenaMax,4,0x513,16)
  "REGION {0} : hits={1} ({2:N1}s)" -f $r[0],$hits.Count,((Get-Date)-$t0).TotalSeconds
  $hits | Select-Object -First 10
}
[ZF]::CloseHandle($h)|Out-Null
