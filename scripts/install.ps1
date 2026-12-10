# Inlay CLI installer for Windows (x64).
# Usage:
#   irm https://raw.githubusercontent.com/senran-N/Inlay/main/scripts/install.ps1 | iex
#   $env:INLAY_VERSION = 'v0.2.1'; irm https://raw.githubusercontent.com/senran-N/Inlay/main/scripts/install.ps1 | iex
$ErrorActionPreference = 'Stop'

$Repo = if ($env:INLAY_REPO) { $env:INLAY_REPO } else { 'senran-N/Inlay' }
$Version = if ($env:INLAY_VERSION) { $env:INLAY_VERSION } else { 'latest' }
$InstallDir = if ($env:INLAY_INSTALL_DIR) { $env:INLAY_INSTALL_DIR } else { Join-Path $HOME '.inlay' }
$NoModifyPath = ($env:INLAY_NO_MODIFY_PATH -eq '1')

$Arch = [System.Runtime.InteropServices.RuntimeInformation]::OSArchitecture.ToString()
if ($Arch -ne 'X64' -and $env:PROCESSOR_ARCHITECTURE -ne 'AMD64') {
    throw "No prebuilt Windows binary for architecture '$Arch'. Build from source: https://github.com/$Repo#build--verify"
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
    foreach ($line in (Get-Content $Sums)) {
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

    $Actual = (Get-FileHash -Algorithm SHA256 -Path $Archive).Hash.ToLowerInvariant()
    if ($Actual -ne $Expected) {
        throw "SHA-256 mismatch for $Asset (expected $Expected, got $Actual)"
    }

    $Stage = Join-Path $TmpDir 'extract'
    Expand-Archive -Path $Archive -DestinationPath $Stage -Force

    New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null
    foreach ($sub in @('bin', 'lib', 'share')) {
        $dst = Join-Path $InstallDir $sub
        if (Test-Path $dst) { Remove-Item -Recurse -Force $dst }
    }
    Copy-Item -Recurse -Force (Join-Path $Stage '*') $InstallDir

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
    if (Test-Path $TmpDir) { Remove-Item -Recurse -Force $TmpDir }
}
