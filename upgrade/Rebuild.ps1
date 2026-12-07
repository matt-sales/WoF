[CmdletBinding()]
param(
    [string]$GameRoot = (Split-Path -Parent $PSScriptRoot),
    [string]$OriginalExe,
    [string]$Nasm,
    [string]$DosBox,
    [switch]$SkipDosBox,
    [switch]$NoInstall
)
$ErrorActionPreference = 'Stop'
$upgradeRoot = $PSScriptRoot
$GameRoot = (Resolve-Path -LiteralPath $GameRoot).Path
$buildRoot = Join-Path $upgradeRoot 'build'
$csvPath = Join-Path $GameRoot 'PUZZLES.CSV'
if (-not $OriginalExe) {
    $OriginalExe = Join-Path (Split-Path -Parent $upgradeRoot) 'local\original-game\menu.exe'
    if (-not (Test-Path -LiteralPath $OriginalExe)) {
        $OriginalExe = Join-Path $GameRoot 'backup-before-expanded-puzzles\menu.exe'
    }
}
$OriginalExe = (Resolve-Path -LiteralPath $OriginalExe).Path
function Resolve-BuildTool {
    param([string]$ExplicitPath, [string]$LocalPath, [string]$CommandName)
    if ($ExplicitPath) { return (Resolve-Path -LiteralPath $ExplicitPath).Path }
    if (Test-Path -LiteralPath $LocalPath) { return (Resolve-Path -LiteralPath $LocalPath).Path }
    $command = Get-Command $CommandName -CommandType Application -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    throw "Cannot find $CommandName. Supply its path explicitly."
}
$localNasm = Join-Path (Split-Path -Parent $upgradeRoot) 'local\tools\nasm.exe'
if (-not (Test-Path -LiteralPath $localNasm)) { $localNasm = Join-Path $GameRoot 'upgrade\nasm.exe' }
$assemblerPath = Resolve-BuildTool $Nasm $localNasm 'nasm'
if (-not $SkipDosBox) {
    $dosboxPath = Resolve-BuildTool $DosBox (Join-Path $GameRoot 'upgrade\dosbox\dosbox.exe') 'dosbox'
}
$sourceInfo = Get-Item -LiteralPath $csvPath
$sourceLength = $sourceInfo.Length
$sourceStamp = $sourceInfo.LastWriteTimeUtc
New-Item -ItemType Directory -Path $buildRoot -Force | Out-Null
function Invoke-PythonChecked {
    param([string[]]$ScriptArguments)
    & python @ScriptArguments
    if ($LASTEXITCODE -ne 0) { throw "Python failed with exit code $LASTEXITCODE" }
}
Invoke-PythonChecked -ScriptArguments @((Join-Path $upgradeRoot 'build_patch.py'),
    $OriginalExe, (Join-Path $buildRoot 'MENU.EXE'), '--nasm', $assemblerPath)
Invoke-PythonChecked -ScriptArguments @((Join-Path $upgradeRoot 'check_puzzles.py'),
    $csvPath, '--reports', (Join-Path $buildRoot 'csv-reports'))
$previousArtifacts = $env:WOF_TEST_ARTIFACTS
$previousCsv = $env:WOF_CSV
try {
    $env:WOF_TEST_ARTIFACTS = $buildRoot
    $env:WOF_CSV = $csvPath
    Invoke-PythonChecked -ScriptArguments @((Join-Path $upgradeRoot 'test_patch.py'))
    Invoke-PythonChecked -ScriptArguments @((Join-Path $upgradeRoot 'test_vanna.py'))
    Invoke-PythonChecked -ScriptArguments @((Join-Path $upgradeRoot 'test_wheel.py'))
    Invoke-PythonChecked -ScriptArguments @((Join-Path $upgradeRoot 'test_solve.py'))
} finally {
    if ($null -eq $previousArtifacts) { Remove-Item Env:\WOF_TEST_ARTIFACTS -ErrorAction SilentlyContinue }
    else { $env:WOF_TEST_ARTIFACTS = $previousArtifacts }
    if ($null -eq $previousCsv) { Remove-Item Env:\WOF_CSV -ErrorAction SilentlyContinue }
    else { $env:WOF_CSV = $previousCsv }
}
if (-not $SkipDosBox) {
    $smokeRoot = Join-Path $buildRoot 'csv-smoke'
    New-Item -ItemType Directory -Path $smokeRoot -Force | Out-Null
    & $assemblerPath '-f' 'bin' '-o' (Join-Path $smokeRoot 'AUTOTEST.COM') (Join-Path $upgradeRoot 'dosbox_test.asm')
    if ($LASTEXITCODE -ne 0) { throw 'DOSBox launcher failed to assemble' }
    foreach ($asset in @('girl.dat','wheels.dat','values.dat','champs.dat','clist.dat')) {
        Copy-Item -LiteralPath (Join-Path $GameRoot $asset) -Destination (Join-Path $smokeRoot $asset)
    }
    Copy-Item -LiteralPath (Join-Path $buildRoot 'MENU.EXE') -Destination (Join-Path $smokeRoot 'MENU.EXE')
    Copy-Item -LiteralPath $csvPath -Destination (Join-Path $smokeRoot 'PUZZLES.CSV')
    Invoke-PythonChecked -ScriptArguments @((Join-Path $upgradeRoot 'run_smoke.py'), $smokeRoot,
        '--dosbox', $dosboxPath)
    foreach ($test in @('capacity','bonus','strength')) {
        Invoke-PythonChecked -ScriptArguments @((Join-Path $upgradeRoot "run_${test}_smoke.py"),
            '--exe', (Join-Path $buildRoot 'MENU.EXE'), '--game', $GameRoot,
            '--output', (Join-Path $buildRoot "csv-${test}-smoke"),
            '--dosbox', $dosboxPath, '--nasm', $assemblerPath)
    }
} else {
    Write-Output 'DOSBox tests skipped by request. Machine-code tests passed.'
}
$latestSource = Get-Item -LiteralPath $csvPath
if ($latestSource.Length -ne $sourceLength -or $latestSource.LastWriteTimeUtc -ne $sourceStamp) {
    throw 'PUZZLES.CSV changed during validation. Installed executable was not replaced; rerun.'
}
if ($NoInstall) {
    Write-Output "Validated build: $(Join-Path $buildRoot 'MENU.EXE'). Installation skipped."
    return
}
$installedExe = Join-Path $GameRoot 'menu.exe'
$previousExe = [IO.File]::ReadAllBytes($installedExe)
try {
    Copy-Item -LiteralPath (Join-Path $buildRoot 'MENU.EXE') -Destination $installedExe
} catch {
    [IO.File]::WriteAllBytes($installedExe, $previousExe)
    throw
}
Write-Output 'Installed CSV engine with RSTLNE bonus and human spin-strength meter. PUZZLES.CSV was preserved.'
Write-Output "Puzzle reports: $(Join-Path $buildRoot 'csv-reports'). Future puzzle edits require no build."
