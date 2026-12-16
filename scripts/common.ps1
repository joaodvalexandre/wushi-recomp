# Shared settings of the scripts: the toolkit submodule and its commit, the folders and where the game files are.
$RepoRoot = Split-Path -Parent $PSScriptRoot
$ToolkitDir = Join-Path $RepoRoot 'ps2x-toolkit'
# The ps2x-toolkit commit the repository records for the submodule (its index entry), so that a checkout of any commit
# of this repository builds with the toolkit it was made for. To build with another toolkit commit:
# git -C ps2x-toolkit checkout <commit>, then git add ps2x-toolkit (and commit it once it works).
$ToolkitCommit = ((git -C $RepoRoot ls-files -s ps2x-toolkit | Out-String).Trim() -split '\s+')[1]
if (-not $ToolkitCommit) { throw 'The submodule ps2x-toolkit is not recorded in this repository.' }
$LogsDir = Join-Path $RepoRoot 'logs'
$GameDir = Join-Path $RepoRoot 'game'
$GameElfName = 'SLES_535.24'   # MKSM, PAL (SLES-53524)

# The game ELF: $env:MKSM_ELF if set, otherwise game\SLES_535.24 (the disc extracted into game\, see the README).
function Get-GameElf {
    if ($env:MKSM_ELF) { return (Resolve-Path -LiteralPath $env:MKSM_ELF).Path }
    $elf = Join-Path $GameDir $GameElfName
    if (-not (Test-Path -LiteralPath $elf)) {
        throw "The game ELF was not found at $elf. Extract the PAL disc into game\ (see the README) or set MKSM_ELF."
    }
    return $elf
}
New-Item -ItemType Directory -Force -Path $LogsDir | Out-Null
