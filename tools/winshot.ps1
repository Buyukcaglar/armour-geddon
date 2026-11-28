# winshot.ps1 - development helper for the README's screenshots: starts armour-geddon.exe (not
# activated, so the window in use keeps the focus) with AG_SCRIPT driving it, and saves pictures of
# its whole window, title bar and frame included, at the given seconds; then closes it.
#
#   & .\tools\winshot.ps1 -Exe build\cmake-release\armour-geddon.exe -GameDir <your copy> `
#       -Script "20:31,..." -Shots "30=public\screenshots\menu.png,60=public\screenshots\hq.png"
param([string]$Exe = "build\cmake-release\armour-geddon.exe", [string]$GameDir = "",
      [string]$ExtraArgs = "", [string]$Script = "", [string]$Shots = "10=out.png", [int]$Width = 0)
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class WinShot {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int hh, uint f);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr h, int a, out RECT r, int size);
}
"@
[void][WinShot]::SetProcessDPIAware()
$root = Split-Path -Parent $PSScriptRoot
$exePath = if ([IO.Path]::IsPathRooted($Exe)) { $Exe } else { Join-Path $root $Exe }
$args = @()
if ($GameDir -ne "") { $args += @("--game-dir", "`"$GameDir`"") }
if ($ExtraArgs -ne "") { $args += $ExtraArgs }
$env:AG_SCRIPT = $Script
$p = Start-Process -FilePath $exePath -ArgumentList ($args -join ' ') -PassThru -WindowStyle Normal
$t0 = Get-Date
$list = $Shots.Split(',') | ForEach-Object { $kv = $_.Split('='); [pscustomobject]@{ At = [double]$kv[0]; Out = $kv[1] } } | Sort-Object At
$sized = $false
foreach ($s in $list) {
    while (((Get-Date) - $t0).TotalSeconds -lt $s.At) { Start-Sleep -Milliseconds 100 }
    $p.Refresh()
    if ($p.HasExited) { Write-Output "the program ended early (exit code $($p.ExitCode))"; exit 1 }
    $h = $p.MainWindowHandle
    if ($Width -gt 0 -and -not $sized) {
        [void][WinShot]::SetWindowPos($h, [IntPtr]::Zero, 60, 60, $Width, [int]($Width * 3 / 4), 0x0014)
        $sized = $true
        Start-Sleep -Seconds 1
    }
    # the visible frame (GetWindowRect also counts Windows 11's invisible resize borders)
    $w = New-Object WinShot+RECT
    $vis = New-Object WinShot+RECT
    [void][WinShot]::GetWindowRect($h, [ref]$w)
    if ([WinShot]::DwmGetWindowAttribute($h, 9, [ref]$vis, 16) -ne 0) { $vis = $w }
    $bmp = New-Object System.Drawing.Bitmap ($w.R - $w.L), ($w.B - $w.T)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [void][WinShot]::PrintWindow($h, $dc, 2)
    $g.ReleaseHdc($dc)
    $crop = New-Object System.Drawing.Rectangle ($vis.L - $w.L), ($vis.T - $w.T), ($vis.R - $vis.L), ($vis.B - $vis.T)
    $out = $bmp.Clone($crop, $bmp.PixelFormat)
    $dest = if ([IO.Path]::IsPathRooted($s.Out)) { $s.Out } else { Join-Path $root $s.Out }
    $out.Save($dest, [System.Drawing.Imaging.ImageFormat]::Png)
    Write-Output ("{0,5:N1}s window {1}x{2} saved to {3}" -f ((Get-Date) - $t0).TotalSeconds, $crop.Width, $crop.Height, $s.Out)
}
[void][WinShot]::PostMessageW($p.MainWindowHandle, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
if (-not $p.WaitForExit(6000)) { try { $p.Kill() } catch { }; Write-Output "had to be killed" }
