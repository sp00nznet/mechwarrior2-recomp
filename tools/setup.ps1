# One-click setup for the MechWarrior 2 (Titanium Trilogy) static
# recompilation. Run it by double-clicking Setup.cmd in the repo folder; the
# README's "Step by step" is the same thing by hand, command for command.
#
# It checks the tools, unpacks your MechWarrior 2 disc image into game\MW2
# (nothing is mounted or run), rebases and catalogs its four modules, lifts
# them to C, builds build\mw2recomp.exe and leaves a shortcut to it in this
# folder. Each step is skipped when its output already exists (-Force redoes
# them), so a rerun after a failure resumes. Everything it does goes to
# setup.log. Ghost Bear's Legacy and Mercenaries are built by hand (README).
#
#   -GameDir <folder holding MW2_TT_1.iso, or the .iso>   skip the question (-Game works too)
#   -Yes                                                  answer yes to every install question
#
# The toolkit is ..\tools (PCRECOMP overrides it), on pcrecomp main. Under
# recomp-launcher (RECOMP_LAUNCHER=1) it never waits for Enter, and exit code 0
# means the shortcut is there.
param([switch]$Force, [switch]$Yes, [Alias('Game')][string]$GameDir = "")
$Game = $GameDir

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Toolkit = $env:PCRECOMP
if (-not $Toolkit) { $Toolkit = Join-Path (Split-Path -Parent $Root) 'tools' }
$env:PCRECOMP = $Toolkit   # the Python steps read it too
$Branch = 'main'
$Log = Join-Path $Root 'setup.log'
Set-Location $Root
function Log($t) { try { Add-Content -Path $Log -Value $t -Encoding UTF8 -ErrorAction Stop } catch {} }
Log "==== setup $(Get-Date -Format s)"

function Say($t, $c = 'Gray') { Write-Host $t -ForegroundColor $c; Log $t }
function Step($n, $t) { Write-Host ""; Say "[$n/6] $t" 'Cyan' }
function Pause-End { if (-not $Yes -and $env:RECOMP_LAUNCHER -ne '1') { Read-Host "Press Enter to close" | Out-Null } }
function Fail($t) {
  Say ""; Say "Setup stopped: $t" 'Red'
  Say "The details are in $Log. Fix that and run Setup.cmd again; finished steps are skipped." 'Yellow'
  Pause-End; exit 1
}
trap { Fail "$_" }
function Ask($q) { if ($Yes) { Say "$q yes"; return $true }; $a = Read-Host "$q [Y/n]"; return -not ($a -match '^[nN]') }
function Refresh-Path {
  $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
}
# Run a program with its output in the log. Windows PowerShell turns a native
# program's stderr into errors, so 'Stop' is off while it runs.
function Exec([string[]]$cmd) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  $rest = @($cmd | Select-Object -Skip 1)   # @(): a one-element slice would splat as characters
  & $cmd[0] @rest 2>&1 | ForEach-Object { Log "$_" }
  $code = $LASTEXITCODE
  $ErrorActionPreference = $old
  return $code
}
function Run($what, [string[]]$cmd) {
  Say "  $what..."
  $code = Exec $cmd
  if ($code -ne 0) { Fail "$what failed (exit code $code)." }
}

if ($env:RECOMP_LAUNCHER -ne '1') { Clear-Host }
Say "MechWarrior 2 (Titanium Trilogy): static recompilation setup" 'White'
Say "You need your own Titanium Trilogy MechWarrior 2 disc as an image (MW2_TT_1.iso, with its .cue for the music) and about 2 GB free."

# ---------------------------------------------------------------- tools
Step 1 "Checking the tools"
# A Python that answers "Python 3.x". The Store's placeholder "python" (the
# one that opens the Store) answers nothing, so asking is the reliable test.
function Find-Python {
  $user = @(Get-ChildItem "$env:LOCALAPPDATA\Programs\Python\Python3*\python.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | ForEach-Object { ,@($_.FullName) })
  foreach ($c in (@(@('py', '-3'), @('python'), @('python3')) + $user)) {
    if (-not (Get-Command $c[0] -ErrorAction SilentlyContinue)) { continue }
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    $rest = @($c | Select-Object -Skip 1)
    $v = (& $c[0] @rest --version 2>&1 | Out-String).Trim()
    $ErrorActionPreference = $old
    if ($v -match '^Python 3\.(\d+)' -and [int]$Matches[1] -ge 10) { return ,$c }
  }
  return $null
}
$pyargs = Find-Python
if (-not $pyargs) {
  Say "  Python 3.10 or newer is not installed."
  if (-not (Ask "  Install Python 3.12 now (winget, for your user only, about 30 MB)?")) { Fail "Python 3 is required." }
  if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
    Fail "winget is missing. Install 'App Installer' from the Microsoft Store, or install Python yourself."
  }
  Exec @('winget', 'install', '-e', '--id', 'Python.Python.3.12', '--scope', 'user', '--accept-package-agreements', '--accept-source-agreements') | Out-Null
  Refresh-Path
  $pyargs = Find-Python
  if (-not $pyargs) { Fail "Python installed, but it can't be found. Install Python 3.12 from python.org yourself." }
}
Say "  Python: $($pyargs -join ' ')"

if ((Exec ($pyargs + @('-c', 'import pefile, capstone, unicorn'))) -ne 0) {
  Say "  The Python packages pefile, capstone and unicorn are missing (about 40 MB)."
  if (-not (Ask "  Install them now (pip, for your user only)?")) { Fail "pefile, capstone and unicorn are required." }
  Run "Installing pefile, capstone and unicorn" ($pyargs + @('-m', 'pip', 'install', '--user', 'pefile', 'capstone', 'unicorn'))
}

if (-not (Test-Path (Join-Path $Toolkit 'tools\lift\lift32.py'))) {
  Say "  The pcrecomp toolkit is not beside this folder ($Toolkit)."
  if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    if (-not (Ask "  git is needed to fetch it. Install Git for Windows now (winget, about 60 MB)?")) { Fail "git is needed to fetch pcrecomp." }
    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { Fail "winget is missing. Install Git for Windows yourself." }
    Exec @('winget', 'install', '-e', '--id', 'Git.Git', '--accept-package-agreements', '--accept-source-agreements') | Out-Null
    Refresh-Path
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { Fail "Git did not install. Install Git for Windows yourself." }
  }
  if (-not (Ask "  Download it now (git, about 20 MB)?")) { Fail "pcrecomp is required at $Toolkit." }
  Run "Cloning pcrecomp" @('git', 'clone', '--depth', '1', '-b', $Branch, 'https://github.com/sp00nznet/pcrecomp', $Toolkit)
}
# What this game needs from the toolkit (all on main), each by a line it adds:
# the Shrinker unpack, the extent walk and EH resume points run_lift.py
# imports, the registry box, the GPU renderer and the presenter.
$need = @(
  @('the Shrinker unpack (emu_unpack --stop-at)', 'tools\drm\emu_unpack.py', 'stop_at'),
  @('the extent walk (generate.py)', 'tools\lift\generate.py', 'EXTENT_REACH'),
  @('EH resume points (eh32.py)', 'tools\lift\eh32.py', 'def resume_points'),
  @('the registry box', 'runtime\native32\regbox32.c', 'regbox'),
  @('the GPU renderer (gpu3d)', 'cmake\pcrecomp_gpu3d.cmake', 'pcrecomp_gpu3d'),
  @('the presenter', 'cmake\pcrecomp_present.cmake', 'pcrecomp_present'))
function Missing { @($need | Where-Object {
  $f = Join-Path $Toolkit $_[1]
  -not ((Test-Path $f) -and (Select-String -Path $f -Pattern $_[2] -SimpleMatch -Quiet)) } | ForEach-Object { $_[0] }) }
$missing = Missing
# A checkout on main may move forward; any other branch is someone's work and is left alone.
$head = Join-Path $Toolkit '.git\HEAD'
if ($missing -and (Test-Path $head) -and (Get-Content $head) -eq "ref: refs/heads/$Branch") {
  if (Ask "  Your pcrecomp is missing $($missing -join ', '). Update it (git pull)?") {
    Run "Updating pcrecomp" @('git', '-C', $Toolkit, 'pull', '--ff-only')
    $missing = Missing
  }
}
if ($missing) {
  Fail "your pcrecomp at $Toolkit is missing $($missing -join ', '). Update it (git -C `"$Toolkit`" pull), or point PCRECOMP at a checkout on $Branch (git clone -b $Branch https://github.com/sp00nznet/pcrecomp)."
}
Say "  pcrecomp: $Toolkit"

# Visual Studio 2022 or its Build Tools, with the C++ x86 compiler; CMake and
# Ninja ship inside that workload, so build.cmd needs nothing else.
function Find-VS {
  foreach ($p in @("${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe",
                   "$env:ProgramFiles\Microsoft Visual Studio\Installer\vswhere.exe")) {
    if (Test-Path $p) {
      $vs = & $p -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
      if ($vs) { return $vs }
    }
  }
  return $null
}
if (-not (Find-VS)) {
  Say "  Visual Studio 2022 with the C++ tools is not installed. The recompiled game is C, and this is the compiler."
  if (-not (Ask "  Install the Visual Studio 2022 Build Tools with the C++ workload now (winget, about 3 GB)?")) { Fail "a C compiler (Visual Studio 2022 C++) is required." }
  if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { Fail "winget is missing. Install Visual Studio 2022 Build Tools with 'Desktop development with C++' yourself." }
  Exec @('winget', 'install', '-e', '--id', 'Microsoft.VisualStudio.2022.BuildTools', '--accept-package-agreements', '--accept-source-agreements',
         '--override', '--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended') | Out-Null
  if (-not (Find-VS)) { Fail "the Build Tools did not install. Install Visual Studio 2022 with 'Desktop development with C++' yourself." }
}
Say "  C compiler: $(Find-VS)"

# ---------------------------------------------------------------- the game
Step 2 "Unpacking your MechWarrior 2 disc into game\MW2"
if ((Test-Path 'game\MW2\install\MW2WIN.EXE') -and (Test-Path 'work\MW2\MW2WIN.EXE') -and -not $Force) {
  Say "  Already there (skipping)."
} else {
  # The disc image is named MW2_TT_1 (as IsoBuster and the Titanium images name it):
  # tools\gamefiles.py takes the title from that name.
  function Find-Image($d) {
    if (-not $d) { return $null }
    if (Test-Path $d -PathType Leaf) { if ((Split-Path -Leaf $d) -like 'MW2_TT*.iso') { return (Resolve-Path $d).Path }; return $null }
    $f = Get-ChildItem -Path $d -Filter 'MW2_TT*.iso' -Recurse -Depth 1 -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($f) { return $f.FullName }
    return $null
  }
  $Game = $Game.Trim('"', ' ')
  $img = Find-Image $Game
  if (-not $img -and -not $Game) {
    foreach ($d in @((Join-Path $Root 'disc_image'), (Split-Path -Parent $Root), (Join-Path $env:USERPROFILE 'Downloads'))) {
      $img = Find-Image $d
      if ($img) { break }
    }
  }
  if (-not $img -and $Yes) { Fail "MW2_TT_1.iso wasn't found$(if ($Game) { " in $Game" }). Give the folder holding your MechWarrior 2 disc image with -GameDir (unzip it first if it came as a .zip)." }
  while (-not $img) {
    $img = Find-Image ((Read-Host "  Where is your MechWarrior 2 disc image (MW2_TT_1.iso)? Its folder or the file").Trim('"', ' '))
  }
  Say "  Disc image: $img"
  if (-not (Test-Path ([IO.Path]::ChangeExtension($img, '.cue')))) { Say "  No .cue beside it: the game plays without its CD music." 'Yellow' }
  Run "Unpacking the disc and the launcher (about 750 MB)" ($pyargs + @('tools\gamefiles.py', $img))
  if (-not (Test-Path 'work\MW2\MW2WIN.EXE')) { Fail "the launcher MW2WIN.EXE did not unpack. Is this the Titanium Trilogy disc?" }
}

# ---------------------------------------------------------------- catalog
Step 3 "Rebasing and cataloging the four modules (a few minutes)"
$mods = 'MW2WIN.EXE', 'MW2SHELL.DLL', 'MERCSW.DLL', 'DX5DRAW.DLL'
if (-not (@($mods | Where-Object { -not (Test-Path "work\MW2\$_.functions.json") })) -and -not $Force) { Say "  Already done (skipping)." }
else {
  Run "Rebasing" ($pyargs + @('tools\rebase.py', '--title', 'MW2'))
  Run "Cataloging" ($pyargs + @('tools\catalog.py', '--title', 'MW2') + $(if ($Force) { @('--force') } else { @() }))
  $left = @($mods | Where-Object { -not (Test-Path "work\MW2\$_.functions.json") })
  if ($left) { Fail "no catalog for $($left -join ', '); see work\MW2\<module>.catalog.log." }
}

# ---------------------------------------------------------------- lift
Step 4 "Recompiling MechWarrior 2 to C (a few minutes)"
if ((Test-Path 'src\recomp\gen\MW2\recomp_dispatch.c') -and -not $Force) { Say "  Already done (skipping)." }
else { Run "Lifting" ($pyargs + @('run_lift.py', '--title', 'MW2')) }

# ---------------------------------------------------------------- build
Step 5 "Building build\mw2recomp.exe (a few minutes)"
if ((Test-Path 'build\mw2recomp.exe') -and -not $Force) { Say "  Already built (skipping)." }
else {
  $env:CMAKE_ARGS = "-DPCRECOMP=$($Toolkit -replace '\\', '/')"
  Run "Compiling" @('cmd', '/d', '/c', "`"$Root\build.cmd`"")
}

# ---------------------------------------------------------------- shortcut
Step 6 "Making the shortcut"
$lnk = Join-Path $Root 'MechWarrior 2.lnk'
$sh = New-Object -ComObject WScript.Shell
$s = $sh.CreateShortcut($lnk)
$s.TargetPath = Join-Path $Root 'build\mw2recomp.exe'
$s.Arguments = '--run --sound'
$s.WorkingDirectory = $Root
$s.IconLocation = (Join-Path $Root 'game\MW2\install\MW2WIN.EXE') + ',0'
$s.Save()
Say "  $lnk"

if (-not (Test-Path $lnk)) { Fail "the shortcut was not made." }
Write-Host ""
Say "Done. Double-click 'MechWarrior 2' in this folder to play. F10 has the settings, F11 is fullscreen; an Xbox pad is the joystick." 'Green'
Pause-End
exit 0
