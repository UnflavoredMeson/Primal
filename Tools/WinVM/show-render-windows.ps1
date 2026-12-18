# Temporary: moves the renderer test's windows on-screen (for a human look) and sends F11 (the restart path).
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
$code = @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinMove {
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  public static int Move(uint target, int x0, int y0) {
    int moved = 0;
    EnumWindows(delegate(IntPtr h, IntPtr p) { uint pid; GetWindowThreadProcessId(h, out pid); if (pid == target) { var sb = new StringBuilder(256); GetWindowText(h, sb, 256); string t = sb.ToString(); if (t.StartsWith("Render window")) { int n = int.Parse(t.Substring(t.Length - 1)); SetWindowPos(h, IntPtr.Zero, x0 + (n - 1) * 430, y0 + ((n - 1) / 2) * 420, 400, 400, 0x0004); moved++; if (n == 1) SetForegroundWindow(h); } } return true; }, IntPtr.Zero);
    return moved;
  }
}
'@
Add-Type -TypeDefinition $code
$p = Start-Process -PassThru "x64\Debug\EngineTest.exe"
Start-Sleep -Seconds 20
"moved windows: " + [WinMove]::Move([uint32]$p.Id, 20, 20)
Start-Sleep -Seconds 8
[System.Windows.Forms.SendKeys]::SendWait("{F11}")
Start-Sleep -Seconds 20
"--- after F11 ---"
$log = "C:\primal\x64\Debug\EngineTest.log"
"error lines: " + ((Select-String -Path $log -Pattern "[error" -SimpleMatch | Measure-Object).Count)
"warning lines: " + ((Select-String -Path $log -Pattern "[warning" -SimpleMatch | Measure-Object).Count)
Get-Content $log -Tail 6
"pid: " + $p.Id
