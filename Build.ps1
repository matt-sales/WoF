[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$GameRoot,
    [string]$OriginalExe,
    [string]$Nasm,
    [string]$VcVars,
    [switch]$Install
)
$ErrorActionPreference = 'Stop'
$GameRoot = (Resolve-Path -LiteralPath $GameRoot).Path
$engineParameters = @{GameRoot=$GameRoot; SkipDosBox=$true; NoInstall=$true}
if ($OriginalExe) { $engineParameters.OriginalExe=$OriginalExe }
if ($Nasm) { $engineParameters.Nasm=$Nasm }
& (Join-Path $PSScriptRoot 'upgrade\Rebuild.ps1') @engineParameters
$nativeParameters = @{GameExe=(Join-Path $PSScriptRoot 'upgrade\build\MENU.EXE')}
if ($VcVars) { $nativeParameters.VcVars=$VcVars }
& (Join-Path $PSScriptRoot 'native\Build.ps1') @nativeParameters
$exe = Join-Path $PSScriptRoot 'native\build\wof.exe'
& (Join-Path $PSScriptRoot 'native\Test.ps1') -GameRoot $GameRoot -Exe $exe
if ($Install) {
    $backup = Join-Path $PSScriptRoot ('local\install-backups\backup-before-windows-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
    New-Item -ItemType Directory -Path $backup -Force | Out-Null
    foreach ($name in @('wof.exe', 'Play.bat', 'README.md', 'CSV Instructions.txt', 'INSTALL.txt', 'CREDITS.txt', 'VERSION')) {
        $destination = Join-Path $GameRoot $name
        if (Test-Path -LiteralPath $destination) { Copy-Item -LiteralPath $destination -Destination (Join-Path $backup $name) }
    }
    Copy-Item -LiteralPath $exe -Destination (Join-Path $GameRoot 'wof.exe')
    foreach ($name in @('Play.bat', 'CSV Instructions.txt', 'INSTALL.txt', 'CREDITS.txt', 'VERSION')) {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination (Join-Path $GameRoot $name)
    }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'INSTALL.txt') -Destination (Join-Path $GameRoot 'README.txt')
    Write-Output "Installed validated Windows game and launcher in $GameRoot; previous files preserved in $backup"
}
