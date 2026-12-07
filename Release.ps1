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
$version = (Get-Content -LiteralPath (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim()
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw 'VERSION must contain a semantic version such as 1.0.0.' }
$parameters = @{GameRoot=$GameRoot; Install=$Install}
foreach ($name in @('OriginalExe','Nasm','VcVars')) {
    $value = Get-Variable -Name $name -ValueOnly
    if ($value) { $parameters[$name]=$value }
}
# Every release is rebuilt, audited and tested before packaging.
& (Join-Path $PSScriptRoot 'Build.ps1') @parameters
$releaseRoot = Join-Path $PSScriptRoot 'releases'
$work = Join-Path $PSScriptRoot ('local\release-builds\' + [Guid]::NewGuid().ToString('N'))
$payload = Join-Path $work 'WheelOfFortune'
New-Item -ItemType Directory -Path $payload -Force | Out-Null
New-Item -ItemType Directory -Path $releaseRoot -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'native\build\wof.exe') -Destination $payload
foreach ($name in @('PUZZLES.CSV','girl.dat','wheels.dat','values.dat','champs.dat')) {
    Copy-Item -LiteralPath (Join-Path $GameRoot $name) -Destination (Join-Path $payload $name)
}
# CLIST: 16-bit record count followed by ten 16-byte records. Never ship personal champions.
[IO.File]::WriteAllBytes((Join-Path $payload 'clist.dat'), (New-Object byte[] 162))
foreach ($name in @('Play.bat','INSTALL.txt','CSV Instructions.txt','CREDITS.txt','VERSION')) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $payload
}
$files = @(Get-ChildItem -LiteralPath $payload -File | Sort-Object Name | ForEach-Object {
    [ordered]@{name=$_.Name; bytes=$_.Length; sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()}
})
$commit = (& git -C $PSScriptRoot rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0) { throw 'Could not identify source revision.' }
$dirty = [bool](& git -C $PSScriptRoot status --porcelain --untracked-files=normal)
$manifest = [ordered]@{version=$version; source_commit=$commit; source_dirty=$dirty; created_utc=[DateTime]::UtcNow.ToString('o'); files=$files}
$manifest | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $payload 'MANIFEST.json') -Encoding UTF8
$candidate = Join-Path $work ('WoF-' + $version + '-Windows.zip')
Compress-Archive -LiteralPath $payload -DestinationPath $candidate -CompressionLevel Optimal
# Exercise the actual extracted ZIP, using its executable, graphics and complete CSV.
$extract = Join-Path $work 'extracted'
Expand-Archive -LiteralPath $candidate -DestinationPath $extract
& python (Join-Path $PSScriptRoot 'native\test_package.py') --game (Join-Path $extract 'WheelOfFortune') --output (Join-Path $work 'validation')
if ($LASTEXITCODE -ne 0) { throw 'Packaged download failed validation; no release ZIP was replaced.' }
$destination = Join-Path $releaseRoot ([IO.Path]::GetFileName($candidate))
# Existing releases remain recoverable if the same version is rebuilt locally.
if (Test-Path -LiteralPath $destination) {
    Copy-Item -LiteralPath $destination -Destination (Join-Path $work 'previous-release.zip')
}
Copy-Item -LiteralPath $candidate -Destination $destination -Force
$hash = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash.ToLowerInvariant()
($hash + '  ' + [IO.Path]::GetFileName($destination)) | Set-Content -LiteralPath ($destination + '.sha256') -Encoding ASCII
Copy-Item -LiteralPath (Join-Path $payload 'MANIFEST.json') -Destination (Join-Path $releaseRoot ('WoF-' + $version + '-Windows.manifest.json')) -Force
Write-Output "Validated player download: $destination"
Write-Output "Extracted-package reports: $work\validation"
