# Configure the dev-ninja preset under a UTF-8 code page.
#
# On a Chinese VS install, cl /showIncludes output and the CMake-generated
# msvc_deps_prefix can use different code pages. Ninja then records #deps 0 and
# header changes do not trigger rebuilds. chcp 65001 makes CMake read the cl
# output as UTF-8, which restores header dependency tracking.
#
# Existing build directories keep the old prefix after a plain reconfigure;
# pass -Clean once to remove the preset's binaryDir and configure from scratch.
param(
    [string]$Preset = "dev-ninja",
    [switch]$Clean
)

$root = Split-Path -Parent $PSScriptRoot
$jsonPath = Join-Path $root "CMakePresets.json"
$json = [System.IO.File]::ReadAllText($jsonPath, [System.Text.Encoding]::UTF8)
$presets = $json | ConvertFrom-Json
$entry = $presets.configurePresets | Where-Object { $_.name -eq $Preset } | Select-Object -First 1
if (-not $entry) {
    Write-Error "unknown configure preset: $Preset"
    exit 2
}
$binaryDir = $entry.binaryDir -replace '\$\{sourceDir\}', $root
if (-not [System.IO.Path]::IsPathRooted($binaryDir)) {
    $binaryDir = Join-Path $root $binaryDir
}

if ($Clean -and (Test-Path $binaryDir)) {
    Write-Host "removing $binaryDir"
    Remove-Item $binaryDir -Recurse -Force
}

chcp 65001 | Out-Null
cmake --preset $Preset
exit $LASTEXITCODE
