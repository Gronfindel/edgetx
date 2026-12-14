param(
  [Parameter(Mandatory=$true)][string]$CsvPath,
  [Parameter(Mandatory=$true)][string]$OutputFile,
  [string]$BuildDirectory = '',
  [int]$Pairs = 1,
  [switch]$WarmupOnly
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type @'
using System; using System.Text; using System.Runtime.InteropServices;
public static class LogBenchNative {
 public delegate bool Callback(IntPtr h, IntPtr p);
 [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr h, Callback cb, IntPtr p);
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
 [DllImport("user32.dll")] public static extern int GetDlgCtrlID(IntPtr h);
 [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, string text);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
 [DllImport("user32.dll",SetLastError=true)] public static extern IntPtr SendMessageTimeout(IntPtr h,uint msg,IntPtr w,IntPtr l,uint flags,uint timeout,out IntPtr result);
 [StructLayout(LayoutKind.Sequential)] public struct Counters { public uint cb, faults; public UIntPtr peakWs, ws, peakPaged, paged, peakNonpaged, nonpaged, pagefile, peakPagefile, privateBytes; }
 [DllImport("psapi.dll",SetLastError=true)] public static extern bool GetProcessMemoryInfo(IntPtr process, ref Counters counters, uint size);
 public static IntPtr Find(IntPtr root, string type, int id) { IntPtr found=IntPtr.Zero; EnumChildWindows(root,(h,p)=>{var b=new StringBuilder(128);GetClassName(h,b,128);if (b.ToString()==type && GetDlgCtrlID(h)==id){found=h;return false;}return true;},IntPtr.Zero);return found; }
}
'@
$repo = (Resolve-Path "$PSScriptRoot\..").Path
if (!$BuildDirectory) { $BuildDirectory = Join-Path $repo 'build\baseline' }
$binDir = Join-Path $BuildDirectory 'release'
$output = $OutputFile
$csvPath = (Resolve-Path -LiteralPath $CsvPath).Path
$env:PATH = "C:\Qt\6.9.3\msvc2022_64\bin;$binDir;$env:PATH"
$root = [System.Windows.Automation.AutomationElement]::RootElement
function Find-Name($parent, [string]$name) {
  $c = New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty,$name)
  return $parent.FindFirst([System.Windows.Automation.TreeScope]::Descendants,$c)
}
function Find-Id($parent, [string]$id) {
  if ($parent.Current.AutomationId -eq $id) { return $parent }
  $kind = $parent.Current.ControlType
  if ($kind -eq [System.Windows.Automation.ControlType]::Table -or
      $kind -eq [System.Windows.Automation.ControlType]::DataGrid) { return $null }
  $walker = [System.Windows.Automation.TreeWalker]::ControlViewWalker
  $child = $walker.GetFirstChild($parent)
  while ($child) {
    $found = Find-Id $child $id
    if ($found) { return $found }
    $child = $walker.GetNextSibling($child)
  }
  return $null
}
function Wait-Element([scriptblock]$lookup, [int]$seconds = 60) {
  $timer = [Diagnostics.Stopwatch]::StartNew()
  do {
    try { $item = & $lookup; if ($item) { return $item } } catch [System.Windows.Automation.ElementNotAvailableException] { }
    Start-Sleep -Milliseconds 25
  } while ($timer.Elapsed.TotalSeconds -lt $seconds)
  throw "Timed out after $seconds seconds"
}
function Run-Benchmark([string]$variant, [int]$run, [bool]$warmup) {
  $exe = if ($variant -eq 'before') { "$binDir\companion-original.exe" } else { "$binDir\companion.exe" }
  $p = Start-Process -FilePath $exe -WorkingDirectory $binDir -WindowStyle Normal -PassThru
  Write-Output "Starting $variant (PID $($p.Id))"
  $viewer = $null
  try {
    $startup = [Diagnostics.Stopwatch]::StartNew()
    do { Start-Sleep -Milliseconds 200; $p.Refresh(); if ($p.HasExited) { throw "Companion exited: $($p.ExitCode)" } } while ($p.MainWindowHandle -eq 0 -and $startup.Elapsed.TotalSeconds -lt 30)
    if ($p.MainWindowHandle -eq 0) { throw 'Main window not found' }
    Start-Sleep -Seconds 5
    $p.Refresh()
    $main = [System.Windows.Automation.AutomationElement]::FromHandle($p.MainWindowHandle)
    Write-Output "Main window: $($main.Current.Name)"
    $logButtonName = -join (1054,1090,1082,1088,1099,1090,1100,32,1078,1091,1088,1085,1072,1083 | ForEach-Object { [char]$_ })
    $openLogs = Wait-Element { Find-Name $main $logButtonName } 20
    ($openLogs.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern)).Invoke()
    Write-Output 'Opening viewer'
    $viewer = Wait-Element { Find-Name $main 'Companion Log Viewer' } 20
    $openButton = Wait-Element { Find-Name $viewer 'Open LogFile' } 20
    ($openButton.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern)).Invoke()
    Write-Output 'Opening file dialog'
    $dialog = Wait-Element { Find-Name $viewer 'Select your log file' } 20
    $fileWindow = [IntPtr]$dialog.Current.NativeWindowHandle
    $edit = [LogBenchNative]::Find($fileWindow,'Edit',1148)
    $open = [LogBenchNative]::Find($fileWindow,'Button',1)
    if ($edit -eq [IntPtr]::Zero -or $open -eq [IntPtr]::Zero) { throw 'File dialog controls unavailable' }
    [LogBenchNative]::SendMessage($edit,0x000C,[IntPtr]::Zero,$csvPath) | Out-Null
    $clock = [Diagnostics.Stopwatch]::StartNew()
    if (![LogBenchNative]::PostMessage($open,0x00F5,[IntPtr]::Zero,[IntPtr]::Zero)) { throw 'Open action failed' }
    $fields = Wait-Element { Find-Id $viewer 'QApplication.LogsDialog.FieldsTW' } 120
    $alt = Wait-Element { $x=Find-Name $fields 'Alt(m)'; if ($x -and $x.Current.IsEnabled) { $x } } 120
    $loadMs = $clock.ElapsedMilliseconds
    $fileNameField = Wait-Element { Find-Id $viewer 'QApplication.LogsDialog.FileName_LE' } 20
    $actualPath = ($fileNameField.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern)).Current.Value
    if ([IO.Path]::GetFullPath($actualPath) -ne [IO.Path]::GetFullPath($csvPath)) { throw 'Unexpected CSV file opened' }
    $table = Wait-Element { Find-Id $viewer 'QApplication.LogsDialog.logTable' } 20
    $grid = $table.GetCurrentPattern([System.Windows.Automation.GridPattern]::Pattern)
    if ($grid.Current.RowCount -ne 200000) { throw "Unexpected row count: $($grid.Current.RowCount)" }
    $plotWatch = [Diagnostics.Stopwatch]::StartNew()
    ($alt.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern)).Select()
    $cursorLabel = Wait-Element { Find-Id $viewer 'QApplication.LogsDialog.labelCursors' } 30
    $label = Wait-Element { if ($cursorLabel.Current.Name -match 'Max Altitude') { $cursorLabel } } 120
    $wnd = [IntPtr]$viewer.Current.NativeWindowHandle
    $ignored = [IntPtr]::Zero
    if ([LogBenchNative]::SendMessageTimeout($wnd,0,[IntPtr]::Zero,[IntPtr]::Zero,2,30000,[ref]$ignored) -eq [IntPtr]::Zero) { throw 'Window not responding after graph' }
    $plotMs = $plotWatch.ElapsedMilliseconds
    $totalMs = $clock.ElapsedMilliseconds
    $c = New-Object LogBenchNative+Counters
    $c.cb = [Runtime.InteropServices.Marshal]::SizeOf($c)
    if (![LogBenchNative]::GetProcessMemoryInfo($p.Handle,[ref]$c,$c.cb)) { throw 'Cannot read process memory' }
    $row = [pscustomobject]@{ variant=$variant; run=$run; warmup=$warmup; load_ms=$loadMs; plot_ms=$plotMs; total_ms=$totalMs; peak_working_set_bytes=$c.peakWs.ToUInt64(); peak_commit_bytes=$c.peakPagefile.ToUInt64(); current_working_set_bytes=$c.ws.ToUInt64(); field='Alt(m)'; status='ok' }
    $row | Export-Csv -LiteralPath $output -Append -NoTypeInformation -Encoding UTF8
    Write-Output ("{0} run={1} warmup={2} load={3}ms plot={4}ms peak={5:N1}MiB" -f $variant,$run,$warmup,$loadMs,$plotMs,($c.peakWs.ToUInt64()/1MB))
  } finally {
    if ($viewer) { try { ($viewer.GetCurrentPattern([System.Windows.Automation.WindowPattern]::Pattern)).Close() } catch { } }
    $p.Refresh()
    if (!$p.HasExited) { $p.CloseMainWindow() | Out-Null; if (!$p.WaitForExit(10000)) { Stop-Process -Id $p.Id -Force } }
    $p.Dispose()
  }
}
if (!(Test-Path -LiteralPath $csvPath)) { throw 'big.csv not found' }
if ($WarmupOnly) { Run-Benchmark 'before' 0 $true; Run-Benchmark 'after' 0 $true }
else { for ($i=1; $i -le $Pairs; $i++) { Run-Benchmark 'before' $i $false; Run-Benchmark 'after' $i $false } }
