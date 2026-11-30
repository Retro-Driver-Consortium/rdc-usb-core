# testcache.ps1 - dot-sourced by the host-test scripts: a test program whose
# inputs have not changed is not built again while a change is iterated on.
# A run whose result is recorded builds everything (-Rebuild or RDCU_REBUILD=1;
# the build scripts set it).
#
# A newly built image is a new file to the build host, which may hold it for
# minutes before it runs, and MSVC 6.0 and Open Watcom stamp the build time into
# each image, so every rebuild is a new file even when nothing changed. The
# stamp is a SHA-256 over:
#   - every input file's bytes: the sources, and every file they include,
#     whatever its name, followed through every file it includes in turn. A
#     quoted include is looked for beside its includer, beside each file that
#     encloses the includer, in the compiler's working folder, in the include
#     folders given and in the folders of every *_INCLUDE and of INCLUDE; an
#     include in angle brackets in the working folder and those folders. Every
#     file found in any of them is stamped, so the stamp holds the one the
#     compiler takes whichever order it searches in (MSVC: the includer's
#     folder, then the enclosing files' folders, then /I, then INCLUDE; Open
#     Watcom: its own order among the same folders). A quoted include found
#     nowhere adds every file of the folders it was looked for in that are
#     not the system folders;
#   - the bytes of every file in the compiler's folder and in each toolchain
#     folder given (the compiler's passes, its linker, their DLLs and their
#     configuration files), and, for an Open Watcom compiler, its binw folder
#     (wlsystem.lnk) and every file under lib386, where its linker finds the
#     libraries;
#   - the bytes of every file in each folder of the LIB variable and under each
#     library folder given;
#   - the compiler's path, the variables that steer the compiler and linker
#     (INCLUDE, every *_INCLUDE, LIB, LIBPATH, CL, _CL_, LINK, WATCOM, WCL,
#     WCL386, WCC, WCC386, WLINK, FORCE), and the command line.
# The variables are those of the process that runs the compiler: a caller that
# runs it in a child with its own environment passes that environment
# (-Environment), and the folder it runs in (-WorkDir).
#
# A test gets no stamp, and is built every time, when what it reads cannot be
# known without preprocessing it: an include of a macro (#include NAME), a
# preprocessor line the scanner does not read with confidence as an include
# (a comment between # and include or before the name, a trigraph or digraph
# for #, #import, #include_next, #pragma include_alias; line splices are
# joined first, as the preprocessor joins them), or a file named only inside
# an option: a
# response file (@file), a forced include (/FI, -fi=) in the command line or
# in a variable, or a FORCE variable.
#
# The stamp is written beside the image as <image>.stamp only after a build of
# that image that succeeded: the compiler's exit code 0 and an image written
# after the build began (Test-TestBuilt). It holds the inputs' SHA-256, the
# image's and that of the build's log, if one is named; a reuse checks all
# three, so an image or log another build wrote since is never taken for this
# one. It is written to a temporary name and renamed into place. A lock
# (<image>.lock, removed by the system when its holder ends) is held from the
# reuse check to the stamp, so two runners never build or stamp one image at
# once; a runner passes -Hold and keeps it until the test program has finished
# (Exit-TestLock), so the image it checked or built is the image it runs, never
# one another runner put in its place. RDCU_REBUILD=1 in the environment, or
# the script's -Rebuild, builds everything.
#
# What it does not model, left as limits: a file the compiler or linker reads
# only through its own configuration outside the folders hashed; an include
# whose text is assembled by the preprocessor in a way the scanner reads as a
# plain include (none is known); a comment before the # (/* c */ #include X),
# which hides the directive from the scan; and a relative include folder, which
# is resolved against the folder of the process that stamps, even when
# -WorkDir names another.

$script:TestCacheLocks = @{}

function Get-TestFileHash {
    param([System.Security.Cryptography.HashAlgorithm]$Sha, [string]$Path)
    return (($Sha.ComputeHash([System.IO.File]::ReadAllBytes($Path)) | ForEach-Object { $_.ToString("x2") }) -join "")
}

function Test-TestOptionsOpaque {
    # True when an option string names a file whose content steers the build
    # but is not followed: a response file or a forced include.
    param([string]$Text)
    foreach ($t in @($Text -split '\s+')) {
        $u = $t.Trim('"')
        if ($u -like "@*" -or $u -match '^[/-][Ff][Ii]') { return $true }
    }
    return $false
}

function Get-TestStamp {
    # The stamp of one test program, or "" when it is not to be reused (see
    # above). -Environment: the variables of the compiler's process, where they
    # are not this process's (a hashtable; a name it does not hold is read from
    # this process). -WorkDir: the folder the compiler runs in, else this
    # process's.
    param([string]$Tool, [string[]]$Sources, [string[]]$IncludeDirs = @(), [string]$CmdLine = "",
        [string[]]$ToolDirs = @(), [string[]]$LibDirs = @(), [hashtable]$Environment = @{}, [string]$WorkDir = "")
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $hex = {
        param([byte[]]$b)
        (($sha.ComputeHash($b) | ForEach-Object { $_.ToString("x2") }) -join "")
    }
    $envNames = @("INCLUDE", "LIB", "LIBPATH", "CL", "_CL_", "LINK", "WATCOM", "WCL", "WCL386", "WCC", "WCC386", "WLINK", "FORCE")
    foreach ($n in @(Get-ChildItem Env: | Where-Object { $_.Name -like "*_INCLUDE" } | ForEach-Object { $_.Name })) { $envNames += $n.ToUpperInvariant() }
    foreach ($n in @($Environment.Keys)) { if ([string]$n -like "*_INCLUDE") { $envNames += ([string]$n).ToUpperInvariant() } }
    $envNames = @($envNames | Sort-Object -Unique)
    $envOf = {
        param([string]$n)
        foreach ($k in @($Environment.Keys)) { if ([string]$k -ieq $n) { return [string]$Environment[$k] } }
        return [string][System.Environment]::GetEnvironmentVariable($n)
    }
    $existing = {
        param([string[]]$ds)
        @($ds | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Container) } | ForEach-Object { (Resolve-Path -LiteralPath $_).Path })
    }
    # A file named only inside an option is not followed: no stamp.
    if (Test-TestOptionsOpaque $CmdLine) { return "" }
    if ((& $envOf "FORCE") -ne "") { return "" }
    foreach ($n in @("CL", "_CL_", "LINK", "WCL", "WCL386", "WCC", "WCC386", "WLINK")) {
        if (Test-TestOptionsOpaque (& $envOf $n)) { return "" }
    }
    if ($WorkDir -eq "") { $WorkDir = (Get-Location).Path }
    if (Test-Path -LiteralPath $Tool -PathType Leaf) { $cc = (Resolve-Path -LiteralPath $Tool).Path }
    else {
        $app = Get-Command $Tool -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        $cc = if ($app) { $app.Source } else { $Tool }
    }
    $ccHash = "none"
    $tools = @($ToolDirs)
    $libs = @($LibDirs)
    if (Test-Path -LiteralPath $cc -PathType Leaf) {
        $ccHash = Get-TestFileHash $sha $cc
        $tools += (Split-Path -Parent $cc)
        $watcom = & $envOf "WATCOM"
        if ($watcom -and (Test-Path -LiteralPath $watcom -PathType Container)) {
            $wroot = (Resolve-Path -LiteralPath $watcom).Path.TrimEnd("\")
            if ($cc.StartsWith("$wroot\", [System.StringComparison]::OrdinalIgnoreCase)) {
                $tools += (Join-Path $wroot "binw")
                $libs += (Join-Path $wroot "lib386")
            }
        }
    }
    $sys = @()
    foreach ($n in $envNames) { if ($n -ne "INCLUDE" -and $n -like "*_INCLUDE") { $sys += @((& $envOf $n) -split ";") } }
    $sys += @((& $envOf "INCLUDE") -split ";")
    $given = & $existing @($IncludeDirs)
    $inc = & $existing (@($IncludeDirs) + $sys)
    $cwd = & $existing @($WorkDir)
    $files = @{}
    $dirs = @{}
    $seen = @{}
    $queue = New-Object System.Collections.Queue
    foreach ($s in $Sources) {
        $queue.Enqueue(@{ Path = $s; Chain = @(); Scan = ($s -match '\.(c|h|cpp|cxx|cc|hpp|inc|inl)$') })
    }
    while ($queue.Count -gt 0) {
        $q = $queue.Dequeue()
        $f = [string]$q.Path
        if (-not (Test-Path -LiteralPath $f -PathType Leaf)) { $files[$f.ToLowerInvariant()] = "missing"; continue }
        $f = (Resolve-Path -LiteralPath $f).Path
        $k = $f.ToLowerInvariant()
        $chain = @($q.Chain)
        $sk = "$k|" + (($chain | ForEach-Object { $_.ToLowerInvariant() }) -join "|")
        if ($seen.ContainsKey($sk)) { continue }
        $seen[$sk] = $true
        $bytes = [System.IO.File]::ReadAllBytes($f)
        $files[$k] = & $hex $bytes
        if (-not $q.Scan) { continue }
        $here = Split-Path -Parent $f
        # Line splices joined first, as the preprocessor joins them.
        $text = [regex]::Replace([System.Text.Encoding]::ASCII.GetString($bytes), '\\\r?\n', '')
        foreach ($line in ($text -split '\r?\n')) {
            $m = [regex]::Match($line, '^[ \t]*(#|\?\?=|%:)(.*)$')
            if (-not $m.Success) { continue }
            $rest = $m.Groups[2].Value
            $bare = [regex]::Replace($rest, '/\*.*?\*/', ' ').TrimStart(" `t")
            # A comment left open right after the # may hide a directive.
            if ($bare.StartsWith("/*")) { return "" }
            # MSVC's include_alias renames what a later include names.
            if ($bare -match '^pragma[ \t]+include_alias') { return "" }
            if ($bare -notmatch '^(include|import)') { continue }
            $s = [regex]::Match($line, '^[ \t]*#[ \t]*include[ \t]*(?:"([^"]+)"|<([^>]+)>)')
            if (-not $s.Success) { return "" }
            $quoted = $s.Groups[1].Success
            $n = if ($quoted) { $s.Groups[1].Value } else { $s.Groups[2].Value }
            # The enclosing files' folders, innermost first, each once.
            $next = @($here)
            foreach ($d in $chain) { if (-not (@($next | Where-Object { $_ -ieq $d }))) { $next += $d } }
            $where = if ($quoted) { @($here) + $chain + $cwd + $inc } else { @($cwd) + $inc }
            $found = 0
            $tried = @{}
            foreach ($d in $where) {
                $p = Join-Path $d $n
                if ($tried.ContainsKey($p.ToLowerInvariant())) { continue }
                $tried[$p.ToLowerInvariant()] = $true
                if (Test-Path -LiteralPath $p -PathType Leaf) {
                    $queue.Enqueue(@{ Path = $p; Chain = $next; Scan = $true })
                    $found++
                }
            }
            if ($found -gt 0) { continue }
            if ($quoted) {
                foreach ($d in (@($here) + $chain + $cwd + $given)) { $dirs[$d.ToLowerInvariant()] = $d }
            } else { $files["<$($n.ToLowerInvariant())>"] = "missing" }
        }
    }
    foreach ($d in @($dirs.Values)) {
        foreach ($g in Get-ChildItem -LiteralPath $d -File) {
            $files[$g.FullName.ToLowerInvariant()] = Get-TestFileHash $sha $g.FullName
        }
    }
    # The toolchain's folders, each file alone; the libraries' folders, those of
    # LIB alone and those given with their subfolders. Every file is read on
    # every stamp: nothing is remembered between stamps.
    $kit = @{}
    foreach ($d in & $existing $tools) {
        foreach ($g in Get-ChildItem -LiteralPath $d -File) { $kit[$g.FullName.ToLowerInvariant()] = $g.FullName }
    }
    foreach ($d in & $existing @((& $envOf "LIB") -split ";")) {
        foreach ($g in Get-ChildItem -LiteralPath $d -File) { $kit[$g.FullName.ToLowerInvariant()] = $g.FullName }
    }
    foreach ($d in & $existing $libs) {
        foreach ($g in Get-ChildItem -LiteralPath $d -File -Recurse) { $kit[$g.FullName.ToLowerInvariant()] = $g.FullName }
    }
    foreach ($k in @($kit.Keys)) { if (-not $files.ContainsKey($k)) { $files[$k] = Get-TestFileHash $sha $kit[$k] } }
    $lines = @("tool $cc $ccHash", "cwd $WorkDir")
    foreach ($n in $envNames) { $lines += "$n=$(& $envOf $n)" }
    $lines += "cmd $CmdLine"
    foreach ($k in ($files.Keys | Sort-Object)) { $lines += "$k $($files[$k])" }
    return (& $hex ([System.Text.Encoding]::ASCII.GetBytes(($lines -join "`n"))))
}

function Enter-TestLock {
    # Takes $Exe's lock (<image>.lock, opened alone and deleted by the system
    # when its holder closes it or ends), waiting up to $WaitSeconds; true when
    # held. A lock file nobody holds (left where the system could not delete
    # it) is removed and taken. Taking a lock this process holds is a no-op.
    param([string]$Exe, [int]$WaitSeconds = 600)
    $key = $Exe.ToLowerInvariant()
    if ($script:TestCacheLocks.ContainsKey($key)) { return $true }
    $lf = "$Exe.lock"
    $parent = Split-Path -Parent $Exe
    if ($parent -and -not (Test-Path -LiteralPath $parent)) { New-Item -ItemType Directory -Force -Path $parent | Out-Null }
    $deadline = [DateTime]::UtcNow.AddSeconds($WaitSeconds)
    while ($true) {
        try {
            $fs = New-Object System.IO.FileStream($lf, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::ReadWrite,
                [System.IO.FileShare]::None, 4096, [System.IO.FileOptions]::DeleteOnClose)
            $script:TestCacheLocks[$key] = $fs
            return $true
        } catch {
            # Held by another, or left behind: a file that can be deleted is held by nobody.
            try { [System.IO.File]::Delete($lf) } catch { }
        }
        if ([DateTime]::UtcNow -ge $deadline) { return $false }
        Start-Sleep -Milliseconds 200
    }
}

function Exit-TestLock {
    param([string]$Exe)
    $key = $Exe.ToLowerInvariant()
    if ($script:TestCacheLocks.ContainsKey($key)) {
        $script:TestCacheLocks[$key].Dispose()
        $script:TestCacheLocks.Remove($key)
    }
}

function Test-TestReuse {
    # True when $Exe, its $Log if one is named and its stamp are there, the
    # stamp's inputs are $Stamp (never an empty stamp) and the image and log
    # are the ones the stamp was written for. Otherwise the image and its stamp
    # are removed where they can be, so that an image left by a build that
    # failed is never run, and the result is false. Holds $Exe's lock from the
    # check: on a reuse released here, or with -Hold kept until Exit-TestLock,
    # so the image checked is the image run; else released by Set-TestStamp
    # (or Exit-TestLock) after the build. A lock not had within $LockWait
    # seconds is an error. Anything that throws here, a stamp or image that
    # cannot be read included, lets the lock go before the error leaves.
    param([string]$Exe, [string]$Stamp, [string]$Log = "", [switch]$Rebuild, [int]$LockWait = 600, [switch]$Hold)
    if (-not (Enter-TestLock $Exe $LockWait)) { throw "$Exe is locked by another runner ($Exe.lock)" }
    try {
        $sf = "$Exe.stamp"
        if (-not $Rebuild -and $env:RDCU_REBUILD -ne "1" -and $Stamp -ne "" -and (Test-Path -LiteralPath $Exe -PathType Leaf) -and (Test-Path -LiteralPath $sf) `
                -and ($Log -eq "" -or (Test-Path -LiteralPath $Log -PathType Leaf))) {
            $rec = @([System.IO.File]::ReadAllLines($sf))
            $sha = [System.Security.Cryptography.SHA256]::Create()
            if ($rec.Count -ge 3 -and $rec[0].Trim() -ceq $Stamp -and $rec[1].Trim() -ceq "exe $(Get-TestFileHash $sha $Exe)" `
                    -and $rec[2].Trim() -ceq "log $(if ($Log -eq '') { '-' } else { Get-TestFileHash $sha $Log })") {
                if (-not $Hold) { Exit-TestLock $Exe }
                Write-Host "   $(Split-Path -Leaf (Split-Path -Parent $Exe))\$(Split-Path -Leaf $Exe): reused (inputs unchanged)"
                return $true
            }
        }
        foreach ($p in @($sf, $Exe)) { if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force -ErrorAction SilentlyContinue } }
        return $false
    } catch {
        Exit-TestLock $Exe
        throw
    }
}

function Test-TestBuilt {
    # True when the build that began at $Since (UTC) made $Exe: the compiler's
    # exit code is 0 and the image was written after the build began. An image
    # older than that, which a failed build left in place, was not built by it.
    param([string]$Exe, [DateTime]$Since, [int]$ExitCode)
    if ($ExitCode -ne 0 -or -not (Test-Path -LiteralPath $Exe -PathType Leaf)) { return $false }
    return ((Get-Item -LiteralPath $Exe).LastWriteTimeUtc -ge $Since)
}

function Set-TestStamp {
    # After a build of $Exe that began at $Since and ended with $ExitCode:
    # when that build made it (Test-TestBuilt) and the stamp is not empty,
    # writes its stamp (the inputs, the image's SHA-256, the log's) under a
    # temporary name and renames it into place; otherwise removes any stamp,
    # so the next run builds it again. Releases $Exe's lock either way, or with
    # -Hold keeps it until Exit-TestLock, so the image built is the image run.
    param([string]$Exe, [string]$Stamp, [DateTime]$Since, [int]$ExitCode, [string]$Log = "", [switch]$Hold)
    $sf = "$Exe.stamp"
    try {
        if ($Stamp -ne "" -and (Test-TestBuilt $Exe $Since $ExitCode) -and ($Log -eq "" -or (Test-Path -LiteralPath $Log -PathType Leaf))) {
            $sha = [System.Security.Cryptography.SHA256]::Create()
            $logHash = if ($Log -eq "") { "-" } else { Get-TestFileHash $sha $Log }
            $tmp = "$sf.$([guid]::NewGuid().ToString('N')).tmp"
            [System.IO.File]::WriteAllText($tmp, "$Stamp`r`nexe $(Get-TestFileHash $sha $Exe)`r`nlog $logHash`r`n")
            if (Test-Path -LiteralPath $sf) { [System.IO.File]::Replace($tmp, $sf, [NullString]::Value) } else { [System.IO.File]::Move($tmp, $sf) }
            return
        }
        if (Test-Path -LiteralPath $sf) { Remove-Item -LiteralPath $sf -Force -ErrorAction SilentlyContinue }
    } finally {
        if (-not $Hold) { Exit-TestLock $Exe }
    }
}
