[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$GameExe,
    [string]$VcVars,
    [string]$OutputDirectory = (Join-Path $PSScriptRoot 'build')
)
$ErrorActionPreference = 'Stop'
$GameExe = (Resolve-Path -LiteralPath $GameExe).Path
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$OutputDirectory = (Resolve-Path -LiteralPath $OutputDirectory).Path
if (-not $VcVars) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path -LiteralPath $vswhere)) { throw 'Install Visual Studio Build Tools with Desktop development with C++ or pass -VcVars.' }
    $installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($LASTEXITCODE -ne 0 -or -not $installation) { throw 'MSVC x86 tools are missing. Select Desktop development with C++ in the Visual Studio Installer.' }
    $VcVars = Join-Path $installation 'VC\Auxiliary\Build\vcvars32.bat'
}
$VcVars = (Resolve-Path -LiteralPath $VcVars).Path
& python (Join-Path $PSScriptRoot 'embed_game.py') $GameExe (Join-Path $OutputDirectory 'game_image.h')
if ($LASTEXITCODE -ne 0) { throw 'Could not embed the local game image.' }
$commandFile = Join-Path $OutputDirectory 'compile.cmd'
$commands = @"
@echo off
call "%~1"
if errorlevel 1 exit /b 1
cl /nologo /O2 /GS- /GR- /EHs-c- /Zl /arch:IA32 /J /I"%~2" "%~3" /Fo"%~2\wof.obj" /Fe"%~2\wof.exe" /link /NODEFAULTLIB /ENTRY:WinMainCRTStartup /SUBSYSTEM:WINDOWS,5.01 kernel32.lib user32.lib gdi32.lib winmm.lib shell32.lib advapi32.lib
"@
[IO.File]::WriteAllText($commandFile,$commands,[Text.Encoding]::ASCII)
$commandLine = '"{0}" "{1}" "{2}" "{3}"' -f $commandFile,$VcVars,$OutputDirectory,(Join-Path $PSScriptRoot 'wof.cpp')
& $env:ComSpec /d /c $commandLine
if ($LASTEXITCODE -ne 0) { throw "Native build failed with exit code $LASTEXITCODE" }
& python (Join-Path $PSScriptRoot 'verify_pe.py') (Join-Path $OutputDirectory 'wof.exe') --report (Join-Path $OutputDirectory 'PE_REPORT.json')
if ($LASTEXITCODE -ne 0) { throw 'Native executable compatibility audit failed.' }
Write-Output "Built $(Join-Path $OutputDirectory 'wof.exe'). Legacy Windows compatibility requires testing on those systems."
