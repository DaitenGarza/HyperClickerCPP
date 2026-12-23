# Starts the GUI with sample settings, checks that it stays up, and saves
# pictures of the window. Used by CI, and to refresh the images in the README.
#
#   pwsh tools/screenshot.ps1 -Exe build/bin/HyperClickerGUI.exe -OutDir shots
param(
    [Parameter(Mandatory)] [string] $Exe,
    [Parameter(Mandatory)] [string] $OutDir
)
$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Native {
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd, uint msg, IntPtr wp, IntPtr lp);
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr hwnd, int attr, out Rect value, int size);
}
'@
[void][Native]::SetProcessDpiAwarenessContext([IntPtr](-4))   # per-monitor v2

New-Item -ItemType Directory -Force $OutDir | Out-Null
$themeKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize'
$oldTheme = (Get-ItemProperty $themeKey -ErrorAction SilentlyContinue).AppsUseLightTheme

# Run a copy, so that the settings below don't replace real ones.
$dir = Join-Path ([IO.Path]::GetTempPath()) "hyperclicker-$PID"
New-Item -ItemType Directory -Force $dir | Out-Null
Copy-Item $Exe $dir
$app = Join-Path $dir (Split-Path $Exe -Leaf)

function Save-Window([IntPtr] $hwnd, [string] $path) {
    $r = New-Object Native+Rect
    [void][Native]::DwmGetWindowAttribute($hwnd, 9, [ref] $r, 16)   # bounds without the shadow
    # The outermost pixel is a translucent border that shows what is behind it.
    $r.Left++; $r.Right--; $r.Bottom--
    $bitmap = New-Object Drawing.Bitmap ($r.Right - $r.Left), ($r.Bottom - $r.Top)
    $graphics = [Drawing.Graphics]::FromImage($bitmap)
    $graphics.CopyFromScreen($r.Left, $r.Top, 0, 0, $bitmap.Size)
    $graphics.Dispose()
    $bitmap.Save($path)
    $bitmap.Dispose()
    Write-Host "Saved $path"
}

try {
    foreach ($theme in 'light', 'dark') {
        if (-not (Test-Path $themeKey)) { New-Item $themeKey -Force | Out-Null }
        Set-ItemProperty $themeKey AppsUseLightTheme ([int]($theme -eq 'light')) -Type DWord
        Set-Content (Join-Path $dir 'hyperclicker.cfg') @(
            'press_ms=30', 'release_ms=20', 'toggle_vk=117', 'bind=kb:32', 'bind=mouse:0', 'bind=kb:69')

        $process = Start-Process $app -PassThru
        for ($i = 0; $i -lt 50 -and $process.MainWindowHandle -eq 0; $i++) {
            Start-Sleep -Milliseconds 100
            $process.Refresh()
        }
        if ($process.HasExited)              { throw "The GUI exited with code $($process.ExitCode)." }
        if ($process.MainWindowHandle -eq 0) { throw 'The GUI never showed a window.' }
        if ($process.MainWindowTitle -ne 'HyperClicker') { throw "Unexpected window: $($process.MainWindowTitle)" }

        $hwnd = $process.MainWindowHandle
        [void][Native]::SetForegroundWindow($hwnd)
        Start-Sleep -Milliseconds 700
        Save-Window $hwnd (Join-Path $OutDir "$theme-off.png")

        # Click the switch.
        $scale = (Get-ItemProperty 'HKCU:\Control Panel\Desktop\WindowMetrics' -ErrorAction SilentlyContinue).AppliedDPI
        if (-not $scale) { $scale = 96 }
        $x = [int](388 * $scale / 96); $y = [int](48 * $scale / 96)
        $point = [IntPtr](($y -shl 16) -bor $x)
        [void][Native]::PostMessage($hwnd, 0x0201, [IntPtr]1, $point)
        [void][Native]::PostMessage($hwnd, 0x0202, [IntPtr]0, $point)
        Start-Sleep -Milliseconds 700
        Save-Window $hwnd (Join-Path $OutDir "$theme-on.png")

        [void]$process.CloseMainWindow()
        if (-not $process.WaitForExit(5000)) { $process.Kill(); throw "The GUI didn't close." }
        if ($process.ExitCode -ne 0)         { throw "The GUI exited with code $($process.ExitCode)." }
    }
}
finally {
    if ($null -ne $oldTheme) { Set-ItemProperty $themeKey AppsUseLightTheme $oldTheme -Type DWord }
    else { Remove-ItemProperty $themeKey AppsUseLightTheme -ErrorAction SilentlyContinue }
    Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
}
