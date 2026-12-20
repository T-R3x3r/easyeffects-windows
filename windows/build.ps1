# SPDX-License-Identifier: GPL-3.0-or-later
# Build the Windows fork with a project-local MSYS2 toolchain.
[CmdletBinding()]
param(
    [string] $MsysRoot = "",
    [ValidateRange(1, 64)] [int] $Jobs = 3,
    [switch] $SkipPlugins,
    [switch] $WasapiTest,
    [switch] $NativeTest,
    [switch] $SourceBundle,
    [switch] $SkipInstaller,
    [switch] $WithoutCable,
    [string] $OutputDirectory = 'dist'
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Push-Location -LiteralPath $root
$oldEnvironment = @{}
foreach ($key in @('MSYSTEM','CHERE_INVOKING','EE_JOBS','EE_APP_DIR','EE_ARTIFACTS','CARGO_PROFILE_RELEASE_LTO',
                    'CARGO_PROFILE_RELEASE_CODEGEN_UNITS','CARGO_ENCODED_RUSTFLAGS','CARGO_TARGET_DIR')) {
    $oldEnvironment[$key] = [Environment]::GetEnvironmentVariable($key)
}

function Invoke-BuildTool([string] $Program, [string[]] $Arguments) {
    $null = Get-Command $Program -CommandType Application
    # In Windows PowerShell, redirected native warnings become error
    # records even when the tool succeeds. Use the actual process exit code.
    $ErrorActionPreference = 'Continue'
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Program exited with code $LASTEXITCODE"
    }
}

try {
    foreach ($tool in @('python.exe','cargo.exe','git.exe','curl.exe','tar.exe')) {
        $null = Get-Command $tool -CommandType Application
    }
    Invoke-BuildTool 'python.exe' @('windows/test_package.py')
    $null = New-Item -ItemType Directory -Force -Path 'build'
    $env:MSYSTEM = 'UCRT64'
    $env:CHERE_INVOKING = '1'
    $env:EE_JOBS = $Jobs.ToString()
    $private = -not $MsysRoot
    if ($private) {
        $MsysRoot = Join-Path $root 'build\msys64'
        if (-not (Test-Path -LiteralPath "$MsysRoot\usr\bin\bash.exe")) {
            $archive = Join-Path $root 'build\msys.tar.xz'
            $url = 'https://repo.msys2.org/distrib/x86_64/msys2-base-x86_64-20261216.tar.xz'
            if (-not (Test-Path -LiteralPath $archive)) {
                Invoke-BuildTool 'curl.exe' @('--fail','--location','--retry','3',$url,'--output',$archive)
            }
            if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne
                '4FC0648206189B7A97146DCD52AB305E26F64475910D7933F2E905D3D5C2B702') {
                throw 'MSYS2 archive checksum mismatch'
            }
            Invoke-BuildTool 'tar.exe' @('-xf',$archive,'-C','build')
            Invoke-BuildTool "$MsysRoot\usr\bin\bash.exe" @('-lc','pacman -Sy --noconfirm')
        }
    }
    $MsysRoot = (Resolve-Path -LiteralPath $MsysRoot).Path
    $bash = Join-Path $MsysRoot 'usr\bin\bash.exe'
    if ($private) {
        # Only bootstrap the package set in our own local toolchain.
        Invoke-BuildTool $bash @('-l','windows/build.sh','dependencies')
    }
    if (-not $SkipPlugins) {
        Invoke-BuildTool 'python.exe' @('windows/fetch.py')
        Invoke-BuildTool $bash @('-l','windows/build.sh','plugins')
        $env:CARGO_PROFILE_RELEASE_LTO = 'false'
        $env:CARGO_PROFILE_RELEASE_CODEGEN_UNITS = '12'
        # Panic messages include absolute paths to the checkout and registry.
        # Use Cargo's argument separator so a Windows profile can contain spaces.
        $cargoHome = if ($env:CARGO_HOME) { $env:CARGO_HOME } else { Join-Path $HOME '.cargo' }
        $cargoHome = (Resolve-Path -LiteralPath $cargoHome).Path
        $env:CARGO_ENCODED_RUSTFLAGS = @(
            '-C', 'target-feature=+crt-static',
            "--remap-path-prefix=$root=.", "--remap-path-prefix=$cargoHome=cargo"
        ) -join [char]31
        $env:CARGO_TARGET_DIR = Join-Path $root 'build\vendor\DeepFilterNet\target'
        Invoke-BuildTool 'cargo.exe' @('build','--manifest-path','build/vendor/DeepFilterNet/Cargo.toml',
                                        '--release','--locked','-j',$env:EE_JOBS,'-p','deep-filter-ladspa')
        $env:CARGO_TARGET_DIR = Join-Path $root 'build\vendor\dpdfnet'
        Invoke-BuildTool 'cargo.exe' @('build','--manifest-path','windows/dpdfnet/Cargo.toml',
                                        '--release','--locked','-j',$env:EE_JOBS)
    }
    Invoke-BuildTool $bash @('-l','windows/build.sh','app')
    Invoke-BuildTool 'python.exe' @('windows/stage_plugins.py','build/w/bin')
    $null = New-Item -ItemType Directory -Force -Path $OutputDirectory
    $artifacts = (Resolve-Path -LiteralPath $OutputDirectory).Path
    if (Test-Path -LiteralPath (Join-Path $artifacts 'EasyEffects')) {
        $artifacts = Join-Path $artifacts (Get-Date -Format 'yyyyMMdd-HHmmss')
    }
    $env:EE_ARTIFACTS = $artifacts
    $env:EE_APP_DIR = Join-Path $artifacts 'EasyEffects'
    $package = @('windows/package.py','--prefix',"$MsysRoot\ucrt64",'--output',$env:EE_APP_DIR,'--zip')
    if (-not $WithoutCable) { $package += '--with-cable' }
    Invoke-BuildTool 'python.exe' $package
    $checks = @('windows/check.py',$env:EE_APP_DIR)
    if ($NativeTest) { $checks += '--native' }
    if ($WasapiTest) { $checks += '--wasapi' }
    Invoke-BuildTool 'python.exe' $checks
    if (-not $SkipInstaller) {
        Invoke-BuildTool $bash @('-l','windows/build.sh','installer')
    }
    if ($SourceBundle) {
        Invoke-BuildTool 'python.exe' @('windows/source_bundle.py',$env:EE_APP_DIR,'--prefix',"$MsysRoot\ucrt64")
    }
    Get-ChildItem -LiteralPath $artifacts -File | Where-Object Extension -In '.zip','.exe' |
        Get-FileHash -Algorithm SHA256 | ForEach-Object {
            $_.Hash.ToLowerInvariant() + '  ' + [IO.Path]::GetFileName($_.Path)
        } | Set-Content -Encoding Ascii -LiteralPath (Join-Path $artifacts 'SHA256SUMS.txt')
    Write-Output "Windows package ready in $artifacts"
} finally {
    foreach ($key in $oldEnvironment.Keys) {
        [Environment]::SetEnvironmentVariable($key, $oldEnvironment[$key])
    }
    Pop-Location
}
