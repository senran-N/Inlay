# Inlay CLI installer for Windows (x64).
# Usage:
#   irm https://raw.githubusercontent.com/senran-N/Inlay/main/scripts/install.ps1 | iex
#   $env:INLAY_VERSION = 'v0.3.0'; irm https://raw.githubusercontent.com/senran-N/Inlay/main/scripts/install.ps1 | iex
$ErrorActionPreference = 'Stop'

$Repo = if ($env:INLAY_REPO) { $env:INLAY_REPO } else { 'senran-N/Inlay' }
$Version = if ($env:INLAY_VERSION) { $env:INLAY_VERSION } else { 'latest' }
$InstallDir = if ($env:INLAY_INSTALL_DIR) { $env:INLAY_INSTALL_DIR } else { Join-Path $HOME '.inlay' }
$NoModifyPath = ($env:INLAY_NO_MODIFY_PATH -eq '1')

$Arch = [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString()
if ($Arch -ne 'X64' -and $env:PROCESSOR_ARCHITECTURE -ne 'AMD64') {
    throw "No prebuilt Windows binary for architecture '$Arch'. Build from source: https://github.com/$Repo#build-from-source--verify"
}

$Asset = 'inlay-windows-x64.zip'
$BaseUrl = if ($Version -eq 'latest') {
    "https://github.com/$Repo/releases/latest/download"
} else {
    "https://github.com/$Repo/releases/download/$Version"
}

$TmpDir = Join-Path ([System.IO.Path]::GetTempPath()) ("inlay-install-" + [System.Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $TmpDir | Out-Null

try {
    $Archive = Join-Path $TmpDir $Asset
    $Sums = Join-Path $TmpDir 'SHA256SUMS.txt'

    Write-Host "Downloading $Asset ($Version)..."
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -Uri "$BaseUrl/$Asset" -OutFile $Archive -UseBasicParsing
    Invoke-WebRequest -Uri "$BaseUrl/SHA256SUMS.txt" -OutFile $Sums -UseBasicParsing

    $Expected = $null
    foreach ($line in (Get-Content -LiteralPath $Sums)) {
        if ($line -match '^\s*([0-9a-fA-F]{64})\s+\*?(.+?)\s*$') {
            if ($Matches[2] -eq $Asset) {
                $Expected = $Matches[1].ToLowerInvariant()
                break
            }
        }
    }
    if (-not $Expected) {
        throw "$Asset not listed in SHA256SUMS.txt"
    }

    $Actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $Archive).Hash.ToLowerInvariant()
    if ($Actual -ne $Expected) {
        throw "SHA-256 mismatch for $Asset (expected $Expected, got $Actual)"
    }

    $Stage = Join-Path $TmpDir 'extract'
    Expand-Archive -LiteralPath $Archive -DestinationPath $Stage -Force

    if (-not (Test-Path -LiteralPath (Join-Path $Stage 'bin/inlay-dev.exe') -PathType Leaf)) {
        throw "Missing bin/inlay-dev.exe in $Asset"
    }

    # Only a fresh prefix or one claimed by this installer owns the release paths.
    $InstallDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($InstallDir)
    $Prefix = [IO.Directory]::CreateDirectory($InstallDir)
    $Marker = Join-Path $InstallDir '.inlay-install'
    $Owner = 'inlay-cli-v1'
    $Refusal = "Refusing to replace files in $InstallDir. Set INLAY_INSTALL_DIR to an empty, dedicated directory."
    if ($Prefix.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw $Refusal }
    if ($Prefix.GetFileSystemInfos().Length) {
        if (-not [IO.File]::Exists($Marker) -or
            ([IO.File]::GetAttributes($Marker) -band [IO.FileAttributes]::ReparsePoint) -or
            [IO.File]::ReadAllText($Marker) -cne $Owner) { throw $Refusal }
    } else {
        $Stream = [IO.File]::Open($Marker, [IO.FileMode]::CreateNew)
        try { $Stream.Write([Text.Encoding]::ASCII.GetBytes($Owner), 0, $Owner.Length) }
        finally { $Stream.Dispose() }
    }

    $Managed = @('bin', 'lib', 'share', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'llms.txt')
    foreach ($item in $Prefix.GetFileSystemInfos()) {
        if ($item.Name -in $Managed -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw $Refusal }
    }
    foreach ($name in $Managed) {
        $src = Join-Path $Stage $name
        if (-not (Test-Path -LiteralPath $src)) { continue }
        $dst = Join-Path $InstallDir $name
        if (Test-Path -LiteralPath $dst) {
            if ([IO.Directory]::Exists($dst)) { [IO.Directory]::Delete($dst, $true) }
            else { [IO.File]::Delete($dst) }
        }
        Copy-Item -LiteralPath $src -Destination $InstallDir -Recurse
    }

    $BinDir = Join-Path $InstallDir 'bin'
    if (-not $NoModifyPath) {
        $UserPath = [Environment]::GetEnvironmentVariable('Path', 'User')
        $Entries = @()
        if ($UserPath) { $Entries = $UserPath -split ';' | Where-Object { $_ -ne '' } }
        $HasBin = $false
        foreach ($e in $Entries) {
            if ($e.TrimEnd('\') -ieq $BinDir.TrimEnd('\')) { $HasBin = $true; break }
        }
        if (-not $HasBin) {
            $NewUserPath = if ($UserPath) { "$BinDir;$UserPath" } else { $BinDir }
            [Environment]::SetEnvironmentVariable('Path', $NewUserPath, 'User')
            Write-Host "Added $BinDir to User PATH."
        }
        if ($env:Path -notlike "*$BinDir*") {
            $env:Path = "$BinDir;$env:Path"
        }
    }

    $Cli = Join-Path $BinDir 'inlay-dev.exe'
    Write-Host ""
    Write-Host -NoNewline "Installed: "
    & $Cli --version
    if ($LASTEXITCODE -ne 0) { throw "Installed inlay-dev failed health check ($LASTEXITCODE)" }

    Write-Host ""
    Write-Host "Get started:"
    if ($NoModifyPath) {
        Write-Host "  `$env:Path = `"$BinDir;`$env:Path`""
    }
    Write-Host "  inlay-dev init my-app"
    Write-Host "  inlay-dev run my-app"
}
finally {
    if (Test-Path -LiteralPath $TmpDir) { Remove-Item -LiteralPath $TmpDir -Recurse -Force }
}
