<#
.SYNOPSIS
  Builds the Round firmware on a build PC and copies the outputs back into build/esp32.esp32.XIAO_ESP32S3 here.

.DESCRIPTION
  So a local build does not block other work on this PC. Build PCs, in order of preference ($BuildHosts below):
    inv-build         LAN, 20 threads / 31 GB
    zenbooktom-build  Tailscale, 8 GB
  A host that does not answer within 5 s is skipped. The first reachable host with its Hue build slot free builds.
  If every host is busy: with -NoWait, exit code 3; else wait for the slot on the first reachable host.
  No host reachable: exit code 4. -HostAlias uses only the hosts given. The script prints which host built.
  - Sends the last commit of the folder this script is in (or, with -WorkingTree, a snapshot of the working tree)
    to the bare repo D:/hue-build/hue-round-switch.git on the build PC, as refs/heads/build/<name>. <name> is the
    name of the folder that holds this sketch folder (the worktree's branch folder, or "sketchbook").
  - On the build PC: takes this firmware's build slot (lock file D:\hue-build\hue-round-switch.lock: one Round
    build at a time per PC; the other Hue switch firmwares have their own), checks the commit out in D:\hue-build\work\<name>\hue-round-switch
    and runs scripts/build-firmware.ps1 there with this PC's SERIAL_DEBUG (from config.h here; 0 without one).
  - Arduino data folder: the host's DataDir, for the build process only (arduino-cli's config is not changed).
    The first build in a new data folder downloads the indexes, the ESP32 core and the libraries of sketch.yaml.
  - Prunes old builds at the end of a successful build, while it still holds the slot lock: of this firmware's work
    folders (D:\hue-build\work\*\<sketch>) and build folders (D:\hue-build\obj\*-<sketch>; never the
    refs in the bare repo), it keeps the newest 3 builds (this one included) and anything used in the
    last 14 days; the rest is deleted. A failed prune only warns.
  - Copies hue-round-switch.ino.bin, .bootloader.bin, .partitions.bin, .merged.bin, .elf and .map back into
    build/esp32.esp32.XIAO_ESP32S3, where scripts/build-firmware.ps1 (and --export-binaries) put them locally.
  Needs the SSH host aliases in ~/.ssh/config (key auth) and the Windows OpenSSH client.

.EXAMPLE
  pwsh -NoProfile -File scripts/remote-build.ps1
  pwsh -NoProfile -File scripts/remote-build.ps1 -WorkingTree -NoWait
  pwsh -NoProfile -File scripts/remote-build.ps1 -HostAlias zenbooktom-build
  pwsh -NoProfile -File scripts/remote-build.ps1 -SerialDebug 1 -ExtraDefines BATT_DBG_MV=1
#>
[CmdletBinding()]
param(
    # SSH host alias(es) to use, in order. Default: every host in $BuildHosts, in its order.
    [string[]]$HostAlias,
    # Bare repo and work root on the build PCs.
    [string]$RemoteRepo = 'D:/hue-build/hue-round-switch.git',
    [string]$RemoteWork = 'D:\hue-build\work',
    # Build the working tree as it is (tracked changes and new files that are not ignored) instead of the last
    # commit. Nothing in the local repo changes: the snapshot is a temporary commit object.
    [switch]$WorkingTree,
    # Do not wait if every build PC is busy: exit with code 3 at once.
    [switch]$NoWait,
    # Build everything again on the build PC (arduino-cli --clean).
    [switch]$Clean,
    # -1: the SERIAL_DEBUG of config.h here (0 without one). 0 or 1: that value.
    [ValidateRange(-1, 1)]
    [int]$SerialDebug = -1,
    # NAME or NAME=VALUE defines for this build (scripts/build-firmware.ps1 -ExtraDefines), e.g. BATT_DBG_MV=1.
    [string[]]$ExtraDefines = @()
)

# The build PCs, in order of preference. One Round build at a time on each (the lock file
# D:\hue-build\hue-round-switch.lock); it can run beside the other Hue firmwares' and GigaDash's builds, which have their own locks, folders and data folder.
#   DataDir: ARDUINO_DIRECTORIES_DATA for the build process only. Short, so GCC include paths stay under Windows'
#            260 characters, and apart from GigaDash's D:\a15, so the ESP32 core install never touches it.
$BuildHosts = @(
    [pscustomobject]@{ Alias = 'inv-build';        DataDir = 'D:\a15h' }
    [pscustomobject]@{ Alias = 'zenbooktom-build'; DataDir = 'D:\a15h' }
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$sketch = Split-Path -Leaf $root
$ssh = Join-Path $env:WINDIR 'System32\OpenSSH\ssh.exe'
$scp = Join-Path $env:WINDIR 'System32\OpenSSH\scp.exe'
foreach ($tool in $ssh, $scp) { if (-not (Test-Path $tool)) { throw "remote-build: $tool not found (Windows OpenSSH client)" } }

if ($SerialDebug -eq -1) {
    $SerialDebug = 0
    $config = Join-Path $root 'config.h'
    if ((Test-Path $config) -and ((Get-Content -Raw $config) -match '(?m)^\s*#define\s+SERIAL_DEBUG\s+([01])\b')) {
        $SerialDebug = [int]$Matches[1]
    }
}

Push-Location $root
try {
    if ($WorkingTree) {
        # Snapshot the working tree into a commit object through a temporary index; the real index is untouched.
        $tmpIndex = Join-Path ([IO.Path]::GetTempPath()) ("hue-remote-index-" + [guid]::NewGuid())
        try {
            $env:GIT_INDEX_FILE = $tmpIndex
            git read-tree HEAD; if ($LASTEXITCODE -ne 0) { throw 'remote-build: git read-tree failed' }
            git add -A; if ($LASTEXITCODE -ne 0) { throw 'remote-build: git add failed' }
            $tree = (git write-tree).Trim()
        } finally {
            Remove-Item Env:GIT_INDEX_FILE -ErrorAction SilentlyContinue
            Remove-Item $tmpIndex -ErrorAction SilentlyContinue
        }
        $commit = (git commit-tree $tree -p HEAD -m 'remote-build working tree snapshot').Trim()
    } else {
        if (git status --porcelain --untracked-files=no) {
            Write-Warning 'remote-build: uncommitted changes are not sent; the build uses the last commit (or use -WorkingTree).'
        }
        $commit = (git rev-parse HEAD).Trim()
    }
    $short = $commit.Substring(0, 7)
    # One work folder per local checkout, so parallel worktrees don't overwrite each other on the build PC.
    $name = ((Split-Path -Leaf (Split-Path -Parent $root)) -replace '[^A-Za-z0-9._-]', '-')
    $ref = "refs/heads/build/$name"

    $hosts = if ($HostAlias) {
        foreach ($h in $HostAlias) {
            $known = $BuildHosts | Where-Object Alias -eq $h
            if ($known) { $known } else { [pscustomobject]@{ Alias = $h; DataDir = 'D:\a15h' } }
        }
    } else { $BuildHosts }

    # Marker name of "this sketch.yaml profile is installed in the data folder": hash of sketch.yaml (LF line ends).
    $profileText = ((git cat-file -p "${commit}:sketch.yaml") -join "`n").TrimEnd("`n")
    if ($LASTEXITCODE -ne 0) { throw "remote-build: sketch.yaml not in $short" }
    $profileMark = [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash(
        [Text.Encoding]::UTF8.GetBytes($profileText))).Replace('-', '').Substring(0, 16).ToLowerInvariant()

    $buildArgs = @("-SerialDebug $SerialDebug", "-BuildPath 'D:\hue-build\obj\$name-$sketch'")
    if ($Clean) { $buildArgs += '-Clean' }
    # Checked here too: the list goes into a command line on the build PC.
    $defines = @($ExtraDefines | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    foreach ($d in $defines) {
        if ($d -notmatch '^[A-Za-z_][A-Za-z0-9_]*(=[A-Za-z0-9_.-]+)?$') { throw "remote-build: bad define '$d' (NAME or NAME=VALUE)" }
    }
    if ($defines) { $buildArgs += "-ExtraDefines '$($defines -join ',')'" }

    function Invoke-Ssh([string]$Alias, [string]$Command) {
        # Hides OpenSSH's post-quantum key exchange notice; everything else is shown.
        & $ssh -o BatchMode=yes -o ConnectTimeout=5 -o ServerAliveInterval=30 $Alias $Command 2>&1 | ForEach-Object {
            $line = "$_"
            if ($line -notmatch 'post-quantum|store now, decrypt later|openssh.com/pq') { $line }
        }
    }

    # Runs on the build PC at the end of a successful build, still under the slot lock. Keeps the newest 3 builds of
    # this firmware (this one included) and any used in the last 14 days; deletes the rest: work folder and build
    # folder only. Used = time of the .last-build marker in the work folder (else the folder), or the build
    # folder's time. It never deletes refs: a build waiting for the lock has already pushed its ref, and a later
    # build just clones and checks out again. A prune error is a warning, never a build failure.
    $pruneTemplate = @'
try {
    $keepNewest = 3
    $minAge = (Get-Date).AddDays(-14)
    $mine = '__NAME__'
    $suffix = '-__SKETCH__'
    $workRoot = '__WORK__'
    $objRoot = '__OBJ__'
    $used = @{}
    foreach ($d in Get-ChildItem -LiteralPath $workRoot -Directory -ErrorAction SilentlyContinue) {
        $w = Join-Path $d.FullName '__SKETCH__'
        if (-not (Test-Path -LiteralPath $w)) { continue }
        $m = Join-Path $w '.last-build'
        $t = (Get-Item -LiteralPath $(if (Test-Path -LiteralPath $m) { $m } else { $w })).LastWriteTime
        if (-not $used.ContainsKey($d.Name) -or $used[$d.Name] -lt $t) { $used[$d.Name] = $t }
    }
    foreach ($d in Get-ChildItem -LiteralPath $objRoot -Directory -ErrorAction SilentlyContinue) {
        if (-not $d.Name.EndsWith($suffix)) { continue }
        $n = $d.Name.Substring(0, $d.Name.Length - $suffix.Length)
        if (-not $used.ContainsKey($n) -or $used[$n] -lt $d.LastWriteTime) { $used[$n] = $d.LastWriteTime }
    }
    $used[$mine] = Get-Date
    $order = @($used.Keys | Sort-Object { $used[$_] } -Descending)
    $pruned = 0
    for ($i = $keepNewest; $i -lt $order.Count; $i++) {
        $n = $order[$i]
        if ($n -eq $mine -or $used[$n] -ge $minAge) { continue }
        Remove-Item -LiteralPath (Join-Path (Join-Path $workRoot $n) '__SKETCH__') -Recurse -Force -ErrorAction SilentlyContinue
        $parent = Join-Path $workRoot $n
        if ((Test-Path -LiteralPath $parent) -and -not (Get-ChildItem -LiteralPath $parent -Force)) { Remove-Item -LiteralPath $parent -Force -ErrorAction SilentlyContinue }
        Remove-Item -LiteralPath (Join-Path $objRoot ($n + $suffix)) -Recurse -Force -ErrorAction SilentlyContinue
        $pruned++
    }
    Write-Host "remote-build: pruned $pruned old build(s); $($order.Count - $pruned) kept"
} catch { Write-Host "remote-build: prune skipped: $($_.Exception.Message)" }
'@
    $pruneCmd = $pruneTemplate.Replace('__NAME__', $name.Replace("'", "''")).Replace('__SKETCH__', $sketch).Replace('__WORK__', $RemoteWork).Replace('__OBJ__', (Join-Path (Split-Path -Parent $RemoteWork) 'obj'))

    # Runs the build on one host. Returns the remote exit code (3: the slot did not get free in time) and the
    # remote work folder.
    function Invoke-RemoteBuild($BuildHost, [int]$WaitSeconds) {
        $dataDir = $BuildHost.DataDir
        # Runs in the build PC's SSH shell (PowerShell). A lock file, not a mutex: SSH sessions do not share a
        # session namespace with a local desktop session.
        $remoteCmd = @"
`$ErrorActionPreference = 'Stop'
# The enclosure files under hardware/ are in Git LFS and the build repo has no LFS store: check out their
# pointer files instead (the firmware build never reads them).
`$env:GIT_LFS_SKIP_SMUDGE = '1'
`$env:ARDUINO_DIRECTORIES_DATA = '$dataDir'
`$env:ARDUINO_DIRECTORIES_USER = 'D:\hue-build\arduino-user'
New-Item -ItemType Directory -Force 'D:\hue-build\arduino-user', '$dataDir' | Out-Null
`$deadline = (Get-Date).AddSeconds($WaitSeconds)
`$lock = `$null
while (-not `$lock) {
    try { `$lock = [IO.File]::Open('D:\hue-build\$sketch.lock', 'OpenOrCreate', 'ReadWrite', 'None') } catch { }
    if (-not `$lock) {
        if ((Get-Date) -ge `$deadline) { Write-Host "remote-build: `$env:COMPUTERNAME is busy (another Round build)"; exit 3 }
        Start-Sleep -Seconds 10
    }
}
`$install = `$null
try {
    `$dir = '$RemoteWork\$name\$sketch'
    Write-Host "remote-build-dir: `$dir"
    Write-Host "remote-build: `$env:COMPUTERNAME, `$dir, Arduino data $dataDir"
    # Installs into the data folder (indexes, core, libraries) run under D:\hue-build\install.lock, which every Hue
    # switch firmware's script takes: two installs of the same core at once corrupt it. This profile counts as
    # installed once a build with it passed (the marker); until then the whole build holds the lock.
    `$mark = '$dataDir\hue-profiles-installed\$profileMark'
    if (-not (Test-Path `$mark) -or -not (Test-Path '$dataDir\package_index.json')) {
        `$waitInstall = (Get-Date).AddMinutes(60)
        while (-not `$install) {
            try { `$install = [IO.File]::Open('D:\hue-build\install.lock', 'OpenOrCreate', 'ReadWrite', 'None') } catch { }
            if (-not `$install) {
                if ((Get-Date) -ge `$waitInstall) { Write-Host 'remote-build: gave up waiting for D:\hue-build\install.lock'; exit 1 }
                Write-Host 'remote-build: another Hue build is installing into the data folder; waiting'
                Start-Sleep -Seconds 10
            }
        }
    }
    if (-not (Test-Path '$dataDir\package_index.json')) {
        # A new Arduino data folder: the profile install needs the package and library indexes.
        arduino-cli core update-index; if (`$LASTEXITCODE -ne 0) { exit `$LASTEXITCODE }
        arduino-cli lib update-index; if (`$LASTEXITCODE -ne 0) { exit `$LASTEXITCODE }
    }
    # Native commands: ErrorActionPreference does not stop on their exit codes, so check each one.
    if (-not (Test-Path `$dir)) { git clone -q '$($RemoteRepo -replace '/', '\')' `$dir; if (`$LASTEXITCODE -ne 0) { exit `$LASTEXITCODE } }
    Set-Location `$dir
    git fetch -q origin '+${ref}:refs/remotes/origin/build-$name'; if (`$LASTEXITCODE -ne 0) { exit `$LASTEXITCODE }
    git checkout -q -f --detach '$commit'; if (`$LASTEXITCODE -ne 0) { exit `$LASTEXITCODE }
    git clean -q -fd -e build/; if (`$LASTEXITCODE -ne 0) { exit `$LASTEXITCODE }
    pwsh -NoProfile -File scripts/build-firmware.ps1 $($buildArgs -join ' ')
    if (`$LASTEXITCODE -ne 0) { exit `$LASTEXITCODE }
    New-Item -ItemType File -Force `$mark | Out-Null
    New-Item -ItemType File -Force "`$dir\.last-build" | Out-Null
    (Get-Item "`$dir\.last-build").LastWriteTime = Get-Date
    $pruneCmd
} finally { if (`$install) { `$install.Dispose() }; `$lock.Dispose() }
"@
        $remoteDir = $null
        $ErrorActionPreference = 'Continue'
        Invoke-Ssh $BuildHost.Alias $remoteCmd | ForEach-Object {
            if ($_ -match '^remote-build-dir: (.+)$') { $remoteDir = $Matches[1].Trim() } else { Write-Host $_ }
        }
        $code = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        [pscustomobject]@{ Code = $code; Dir = $remoteDir }
    }

    # Reachable hosts get the commit (the bare repo is made on first use); then the first with a free slot builds.
    $env:GIT_SSH_COMMAND = "$($ssh -replace '\\', '/') -o BatchMode=yes -o ConnectTimeout=5"
    $reachable = @()
    $start = Get-Date
    $result = $null
    $builtOn = $null
    foreach ($h in $hosts) {
        Write-Host "remote-build: sending $short ($name) to $($h.Alias)"
        $ErrorActionPreference = 'Continue'
        Invoke-Ssh $h.Alias "if (-not (Test-Path '$RemoteRepo')) { git init -q --bare '$RemoteRepo' }" | ForEach-Object { Write-Host $_ }
        $probe = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        if ($probe -ne 0) { Write-Host "remote-build: $($h.Alias) not reachable; skipped"; continue }
        # The Git LFS pre-push hook cannot read an scp-style remote with a drive letter ("Invalid remote name"),
        # and the build PC needs no LFS files: skip the LFS upload for this push only.
        $env:GIT_LFS_SKIP_PUSH = '1'
        try {
            git push -q -f "$($h.Alias):$RemoteRepo" "${commit}:$ref"
        } finally {
            Remove-Item Env:GIT_LFS_SKIP_PUSH -ErrorAction SilentlyContinue
        }
        if ($LASTEXITCODE -ne 0) { Write-Host "remote-build: could not send to $($h.Alias); skipped"; continue }
        $reachable += $h
        Write-Host "remote-build: building on $($h.Alias) if its slot is free (SERIAL_DEBUG $SerialDebug$(if ($defines) { ', ' + ($defines -join ' ') }))"
        $r = Invoke-RemoteBuild $h 0
        if ($r.Code -eq 3) { continue }
        $result = $r; $builtOn = $h; break
    }
    if (-not $result) {
        if (-not $reachable) { Write-Host 'remote-build: no build PC reachable'; exit 4 }
        if ($NoWait) { Write-Host 'remote-build: every build PC is busy'; exit 3 }
        $builtOn = $reachable[0]
        Write-Host "remote-build: every build PC is busy; waiting for the slot on $($builtOn.Alias)"
        $result = Invoke-RemoteBuild $builtOn 7200
        if ($result.Code -eq 3) { exit 3 }
    }
    if ($result.Code -ne 0) { throw "remote-build: the build on $($builtOn.Alias) failed (exit $($result.Code))" }
    if (-not $result.Dir) { throw "remote-build: $($builtOn.Alias) did not say its work folder" }

    $local = Join-Path $root 'build/esp32.esp32.XIAO_ESP32S3'
    New-Item -ItemType Directory -Force $local | Out-Null
    Get-ChildItem -LiteralPath $local -File -Filter "$sketch.ino.*" | Remove-Item -Force
    $remoteOut = ("$($result.Dir)\build\esp32.esp32.XIAO_ESP32S3" -replace '\\', '/')
    foreach ($ext in 'bin', 'bootloader.bin', 'partitions.bin', 'merged.bin', 'elf', 'map') {
        $file = "$sketch.ino.$ext"
        & $scp -q -o BatchMode=yes "$($builtOn.Alias):$remoteOut/$file" (Join-Path $local $file)
        if ($LASTEXITCODE -ne 0 -and $ext -eq 'bin') { throw "remote-build: could not copy $file back" }
    }
    $secs = [int]((Get-Date) - $start).TotalSeconds
    Write-Host "remote-build: OK on $($builtOn.Alias) ($short, $secs s) -> $local"
}
finally {
    Pop-Location
}
