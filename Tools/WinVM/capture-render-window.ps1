# Captures the renderer's windows from the desktop session, so a picture check can be done without a human at
# the VM. The EngineTest places its windows off-screen (left = 100 - 3000), so a screen capture misses them;
# PrintWindow renders the window's content into a bitmap instead.
#
#   Tools/WinVM/winvm.sh sync
#   Tools/WinVM/winvm.sh run 'Invoke-Interactive { & Tools\WinVM\capture-render-window.ps1 }'
#
# The images land in x64\Debug\window1.jpg and window2.jpg (the first two render windows). Copy them out with
#   Tools/WinVM/winvm.sh run '[Convert]::ToBase64String([IO.File]::ReadAllBytes("C:\primal\x64\Debug\window1.jpg"))'
Add-Type -AssemblyName System.Drawing
$code = @'
using System;
using System.Text;
using System.Runtime.InteropServices;
using System.Drawing;
using System.Drawing.Imaging;
public class WinCap {
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  public static string Grab(uint target, string title, string path) {
    IntPtr found = IntPtr.Zero;
    EnumWindows(delegate(IntPtr h, IntPtr p) { uint pid; GetWindowThreadProcessId(h, out pid); if (pid == target) { var sb = new StringBuilder(256); GetWindowText(h, sb, 256); if (sb.ToString() == title) { found = h; return false; } } return true; }, IntPtr.Zero);
    if (found == IntPtr.Zero) return "not found";
    RECT r; GetWindowRect(found, out r);
    int w = r.Right - r.Left, ht = r.Bottom - r.Top;
    using (Bitmap bmp = new Bitmap(w, ht)) { using (Graphics g = Graphics.FromImage(bmp)) { IntPtr hdc = g.GetHdc(); PrintWindow(found, hdc, 2); g.ReleaseHdc(hdc); } bmp.Save(path, ImageFormat.Jpeg); }
    return "saved " + w + "x" + ht;
  }
}
'@
Add-Type -TypeDefinition $code -ReferencedAssemblies System.Drawing
$p = Start-Process -PassThru "x64\Debug\EngineTest.exe"
Start-Sleep -Seconds 25
foreach ($t in @("Render window 1", "Render window 2")) {
  $n = $t -replace 'Render window ', ''
  [WinCap]::Grab([uint32]$p.Id, $t, "C:\primal\x64\Debug\window$n.jpg")
}
Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
