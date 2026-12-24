# Sends a developer command to a running Ada instance.
# Usage: tools/ada-debug.ps1 -Cmd 1 [-Arg 0]
#   1 control center, 2 sound, 3 bluetooth, 4 wifi, 5 battery, 6 calendar, 7 power, 8 menu,
#   10 island expand (Arg 1/0), 11 volume OSD, 12 shelf, 13 battery activity (Arg 1 charging / 0 low),
#   14 timer (Arg seconds), 15 lyrics mode (Arg 1/0), 20 settings, 30 snapshot -> %LOCALAPPDATA%\Ada\snap.png,
#   31 CC edit mode, 32 glass samples wallpaper (Arg 1/0), 40 close panels, 50 quit,
#   65 pin dock (Arg 1/0), 66 toggle launcher, 67 launcher query (Arg 0..5), 68 all apps, 69 pin launcher,
#   70 focus timer, 71 focus start/pause, 72 pin focus timer, 73 focus skip, 74 focus length (Arg 100 +/- min),
#   75 preview alarm sound (Arg index), 76 settings page (Arg page, scrolled to the end),
#   77 demo mode for screenshots (Arg 1/0, run tools/make-demo-assets.ps1 first),
#   78 island visible to screen grabs (Arg 1/0), 80 log frame loop activity since the previous call
param([Parameter(Mandatory)][int]$Cmd, [int]$Arg = 0)
Add-Type -Namespace AdaDbg -Name Native -MemberDefinition @'
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern System.IntPtr FindWindowW(string c, string n);
[DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern uint RegisterWindowMessageW(string s);
[DllImport("user32.dll")] public static extern bool PostMessageW(System.IntPtr h, uint m, System.IntPtr w, System.IntPtr l);
'@ -ErrorAction SilentlyContinue
$h = [AdaDbg.Native]::FindWindowW('Ada.Surface', 'Ada Menu Bar')
if ($h -eq [IntPtr]::Zero) { throw 'Ada is not running' }
$m = [AdaDbg.Native]::RegisterWindowMessageW('Ada.Debug')
[void][AdaDbg.Native]::PostMessageW($h, $m, [IntPtr]$Cmd, [IntPtr]$Arg)
