[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$GameRoot,
    [string]$Exe = (Join-Path $PSScriptRoot 'build\wof.exe'),
    [string]$OutputDirectory = (Join-Path $PSScriptRoot 'build\validation')
)
$ErrorActionPreference = 'Stop'
$GameRoot = (Resolve-Path -LiteralPath $GameRoot).Path
$Exe = (Resolve-Path -LiteralPath $Exe).Path
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
$OutputDirectory = (Resolve-Path -LiteralPath $OutputDirectory).Path
function Invoke-Check {
    param([string[]]$Arguments)
    & python @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Windows validation failed: $($Arguments[0])" }
}
Invoke-Check -Arguments @((Join-Path $PSScriptRoot 'verify_pe.py'), $Exe, '--report', (Join-Path $OutputDirectory 'PE_REPORT.json'))
Invoke-Check -Arguments @((Join-Path $PSScriptRoot 'test_cpu.py'), '--exe', $Exe, '--output', (Join-Path $OutputDirectory 'cpu'))
Invoke-Check -Arguments @((Join-Path $PSScriptRoot 'test_heap.py'), '--exe', $Exe, '--output', (Join-Path $OutputDirectory 'heap'))
Invoke-Check -Arguments @((Join-Path $PSScriptRoot 'test_csv.py'), '--exe', $Exe, '--output', (Join-Path $OutputDirectory 'csv'), '--csv', (Join-Path $GameRoot 'PUZZLES.CSV'))
Invoke-Check -Arguments @((Join-Path $PSScriptRoot 'test_history.py'), '--exe', $Exe, '--output', (Join-Path $OutputDirectory 'history'), '--game', $GameRoot)
Invoke-Check -Arguments @((Join-Path $PSScriptRoot 'test_rounds.py'), '--exe', $Exe, '--output', (Join-Path $OutputDirectory 'rounds'), '--game', $GameRoot)
Invoke-Check -Arguments @((Join-Path $PSScriptRoot 'test_name_order.py'), '--exe', $Exe, '--output', (Join-Path $OutputDirectory 'name-order'), '--game', $GameRoot)
Invoke-Check -Arguments @((Join-Path $PSScriptRoot 'run_smoke.py'), '--exe', $Exe, '--game', $GameRoot, '--output', (Join-Path $OutputDirectory 'gameplay'))
Invoke-Check -Arguments @((Join-Path $PSScriptRoot 'test_bonus_clock.py'), '--exe', $Exe, '--output', (Join-Path $OutputDirectory 'bonus-clock'), '--game', $GameRoot)
Write-Output "Windows validation passed. Reports and screenshots: $OutputDirectory"
