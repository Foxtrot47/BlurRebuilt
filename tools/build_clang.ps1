# [Blur2PC][Clang] Configure and build with clang-cl and Ninja from the
# Visual Studio x64 environment. Generated sources must already exist (see
# docs/agent-reference/build.md). Example:
#   pwsh tools/build_clang.ps1 -Preset clang-speed -Target Amax
param(
    [string]$Preset = 'clang-speed',
    [string[]]$Target = @('Amax'),
    [int]$Jobs = [Math]::Max(1, [Environment]::ProcessorCount - 2),
    [switch]$KeepGoing,
    [switch]$ConfigureOnly
)
$ErrorActionPreference = 'Stop'
$Target = $Target -split ',' # `pwsh -File` passes a list as one string
$root = Split-Path $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio C++ tools not found' }
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item -LiteralPath "env:$($Matches[1])" $Matches[2] }
}
$tools = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake"
$env:PATH = "$tools\CMake\bin;$tools\Ninja;$env:ProgramFiles\LLVM\bin;$env:PATH"
Push-Location $root
try {
    cmake --preset $Preset "-DBLUR_VS_INSTANCE=$($vs -replace '\\','/')"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    if ($ConfigureOnly) { exit 0 }
    $ninja = @('-C', "_work/build/$Preset", '-j', $Jobs)
    if ($KeepGoing) { $ninja += @('-k', '0') }
    ninja @ninja @Target
    exit $LASTEXITCODE
} finally { Pop-Location }
