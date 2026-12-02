# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
$HostTestManifestDir = $PSScriptRoot
$HostTestManifestInputs = @("host-test.rc", "host-test.manifest", "host-test-manifest.ps1" | ForEach-Object {
    Join-Path $HostTestManifestDir $_
})

function Assert-HostTestManifest([string]$Image) {
    $checker = Join-Path $HostTestManifestDir "check_host_manifest.py"
    $python = Get-Command python -CommandType Application -ErrorAction Stop | Select-Object -First 1
    & $python.Source -I -B $checker $Image
    if ($LASTEXITCODE -ne 0) { throw "Refusing to run '$Image' without an embedded asInvoker manifest." }
}

function Invoke-HostTestImage {
    param([string]$Image)
    Assert-HostTestManifest $Image
    & $Image @args
}

function Get-BuildWarnings([string]$Log, [object[]]$Lines) {
    if ($PSBoundParameters.ContainsKey("Log")) {
        $Lines = Get-Content -LiteralPath $Log
    }
    $Lines | Where-Object { $_ -match '\bwarning(?:!*[ \t]+(?:C|D|RC|W|LNK|CVT)[0-9]+[ \t]*:|:)' }
}

function New-HostTestResource([string]$Image, [switch]$Watcom) {
    $res = "$Image.res"
    $rc = Join-Path $HostTestManifestDir "host-test.rc"
    # Windows PowerShell can treat native stderr as an error before the scan.
    $ErrorActionPreference = "Continue"
    if ($Watcom) {
        $details = @(& wrc.exe -q -r -bt=nt "-i=$HostTestManifestDir" "-fo=$res" $rc 2>&1)
    } else {
        $details = @(& rc.exe "/i$HostTestManifestDir" "/fo$res" $rc 2>&1)
    }
    $resourceExit = $LASTEXITCODE
    $warnings = @(Get-BuildWarnings -Lines $details)
    if ($warnings.Count -ne 0) { throw "Manifest resource compiler warning for '$Image': $($warnings -join [Environment]::NewLine)" }
    if ($resourceExit -ne 0) { throw "Could not compile the host-test manifest resource for '$Image': $details" }
    return $res
}

function Invoke-HostTestCl {
    param([string]$Image)
    $res = New-HostTestResource $Image
    $linkAt = [Array]::IndexOf($args, "/link")
    $linkOptions = @()
    $compilerArgs = $args
    if ($linkAt -ge 0) {
        $linkOptions = @($args | Select-Object -Skip ($linkAt + 1))
        $compilerArgs = @($args | Select-Object -First $linkAt)
    }
    $cl = (Get-Command cl.exe -CommandType Application | Select-Object -First 1).Source
    $machine = "IX86"
    if ($cl -match '[\\/]bin[\\/]x86[\\/](amd64|x86)[\\/]cl\.exe$') {
        # The WDK linker can generate its own manifest. Use this resource.
        $linkOptions += "/MANIFEST:NO"
        if ($Matches[1] -eq "amd64") {
            $machine = "X64"
            $linkOptions += "/MACHINE:X64"
        }
    }
    # VC6's linker converts .res through temp filenames shared by parallel
    # children. Give the converter a destination unique to this image.
    $resourceObject = "$res.obj"
    $converter = Join-Path (Split-Path -Parent $cl) "CVTRES.EXE"
    $details = @(& {
        # Windows PowerShell can treat native stderr as an error before the scan.
        $ErrorActionPreference = "Continue"
        & $converter /nologo "/machine:$machine" "/out:$resourceObject" $res 2>&1
    })
    $converterExit = $LASTEXITCODE
    $details | ForEach-Object { [string]$_ } | Out-Host
    $warnings = @(Get-BuildWarnings -Lines $details)
    if ($warnings.Count -ne 0) { throw "Manifest resource converter warning for '$Image': $($warnings -join [Environment]::NewLine)" }
    if ($converterExit -ne 0) { throw "Could not convert the manifest resource for '$Image' (exit $converterExit)." }
    & $cl @compilerArgs /link $resourceObject @linkOptions
}

function Invoke-HostTestWcl {
    param([string]$Image)
    $res = New-HostTestResource $Image -Watcom
    & wcl386.exe @args $res
}
