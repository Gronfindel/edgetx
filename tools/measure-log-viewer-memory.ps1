param([Parameter(Mandatory=$true)][int]$TargetPid, [Parameter(Mandatory=$true)][string]$OutputFile, [int]$DurationSeconds = 0)
$ErrorActionPreference = 'Stop'
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class BaselineMemory {
  [StructLayout(LayoutKind.Sequential)]
  public struct Counters {
    public uint cb, PageFaultCount;
    public UIntPtr PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage;
    public UIntPtr QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage, PrivateUsage;
  }
  [DllImport("psapi.dll", SetLastError=true)]
  public static extern bool GetProcessMemoryInfo(IntPtr process, ref Counters counters, uint size);
}
'@
$targetProcess = Get-Process -Id $TargetPid
$clock = [Diagnostics.Stopwatch]::StartNew()
$writer = [IO.StreamWriter]::new($OutputFile, $false, [Text.Encoding]::UTF8)
$writer.WriteLine('elapsed_ms,working_set_bytes,peak_working_set_bytes,private_bytes,peak_commit_bytes')
Write-Host "Monitoring PID $TargetPid. Press Q in this console to finish; close Companion after stopping."
try {
  while (!$targetProcess.HasExited) {
    $c = New-Object BaselineMemory+Counters
    $c.cb = [Runtime.InteropServices.Marshal]::SizeOf($c)
    if (![BaselineMemory]::GetProcessMemoryInfo($targetProcess.Handle, [ref]$c, $c.cb)) {
      throw "GetProcessMemoryInfo failed: $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
    }
    $writer.WriteLine(('{0},{1},{2},{3},{4}' -f $clock.ElapsedMilliseconds, $c.WorkingSetSize.ToUInt64(), $c.PeakWorkingSetSize.ToUInt64(), $c.PrivateUsage.ToUInt64(), $c.PeakPagefileUsage.ToUInt64()))
    $writer.Flush()
    if ($DurationSeconds -gt 0 -and $clock.Elapsed.TotalSeconds -ge $DurationSeconds) { break }
    if (![Console]::IsInputRedirected -and [Console]::KeyAvailable -and [Console]::ReadKey($true).Key -eq 'Q') { break }
    Start-Sleep -Milliseconds 20
    $targetProcess.Refresh()
  }
} finally { $writer.Dispose(); $targetProcess.Dispose() }
Write-Host "Saved $OutputFile"
