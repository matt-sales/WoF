param([Parameter(Mandatory=$true)][string]$Source, [Parameter(Mandatory=$true)][string]$Output)
$ErrorActionPreference = 'Stop'
# CGA sprite image/mask pairs: frames 0 and 9, mirrored front-facing poses.
# Remove only the detached head pixel: (2,3) and (21,3), respectively.
$spriteBytes = [IO.File]::ReadAllBytes($Source)
if ($spriteBytes.Length -ne 14112) { throw 'Unexpected GIRL.DAT size' }
$spriteChanges = @(
    @(0x0012,0x08,0x00), # frame 0 image: color 2 -> transparent color 0
    @(0x018C,0xF0,0xFC), # frame 0 mask: preserve background at this pixel
    @(0x16BB,0x20,0x00), # frame 9 image, mirrored pixel
    @(0x1835,0x0F,0x3F)  # frame 9 mask
)
foreach ($spriteChange in $spriteChanges) {
    if ($spriteBytes[$spriteChange[0]] -ne $spriteChange[1]) { throw "Unexpected sprite byte at $($spriteChange[0])" }
    $spriteBytes[$spriteChange[0]] = $spriteChange[2]
}
[IO.File]::WriteAllBytes($Output,$spriteBytes)
Write-Output 'Removed the stray front-facing pixel from both mirrored poses.'
