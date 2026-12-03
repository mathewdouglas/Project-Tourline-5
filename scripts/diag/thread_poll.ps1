# External per-thread CPU poller (m140) (read-only, no hooks). Polls one process every PeriodMs and writes
# unix_ms,tid,cpu_100ns,desc rows for every thread alive at that instant, then its own CPU seconds at exit.
param([int]$ProcId, [string]$Out, [int]$PeriodMs = 1000)
$ErrorActionPreference = 'Stop'
if (-not ('M140Threads' -as [type])) {
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Text; using System.Diagnostics; using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class M140Threads {
  [DllImport("kernel32.dll")] static extern IntPtr OpenThread(int a, bool i, int id);
  [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32.dll")] static extern bool GetThreadTimes(IntPtr h, out long c, out long e, out long k, out long u);
  [DllImport("kernel32.dll")] static extern int GetThreadDescription(IntPtr h, out IntPtr p);
  [DllImport("kernel32.dll")] static extern IntPtr LocalFree(IntPtr p);
  static Dictionary<int,string> names = new Dictionary<int,string>();
  public static int Run(int pid, string path, int period) {
    var p = Process.GetProcessById(pid); int rows = 0;
    using (var w = new StreamWriter(path, false, Encoding.ASCII)) {
      w.WriteLine("unix_ms,tid,cpu_100ns,desc");
      while (!p.HasExited) {
        p.Refresh(); double now = (DateTime.UtcNow - new DateTime(1970,1,1)).TotalMilliseconds;
        foreach (ProcessThread t in p.Threads) {
          IntPtr h = OpenThread(0x0800 | 0x0040, false, t.Id);   // QUERY_LIMITED_INFORMATION | QUERY_INFORMATION
          if (h == IntPtr.Zero) continue;
          long c, e, k, u;
          if (GetThreadTimes(h, out c, out e, out k, out u)) {
            string n;
            if (!names.TryGetValue(t.Id, out n) || n.Length == 0) { IntPtr s; n = ""; if (GetThreadDescription(h, out s) >= 0 && s != IntPtr.Zero) { n = Marshal.PtrToStringUni(s) ?? ""; LocalFree(s); } names[t.Id] = n; }
            w.WriteLine(string.Format("{0:F1},{1},{2},{3}", now, t.Id, k + u, n.Replace(",", "_"))); rows++;
          }
          CloseHandle(h);
        }
        w.Flush(); System.Threading.Thread.Sleep(period);
      }
    }
    return rows;
  }
}
'@
}
$me = Get-Process -Id $PID
$c0 = $me.TotalProcessorTime.TotalSeconds
$rows = [M140Threads]::Run($ProcId, $Out, $PeriodMs)
$me.Refresh()
[ordered]@{ rows = $rows; poller_cpu_seconds = $me.TotalProcessorTime.TotalSeconds - $c0; period_ms = $PeriodMs } | ConvertTo-Json -Compress
