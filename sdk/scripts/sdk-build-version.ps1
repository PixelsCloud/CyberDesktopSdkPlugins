#requires -Version 7.0
param(
    [Parameter(Mandatory)][string]$MetadataPath,
    [switch]$Advance
)
$ErrorActionPreference = 'Stop'
$path = (Resolve-Path -LiteralPath $MetadataPath).Path
$metadata = [IO.File]::ReadAllText($path)
$current = ($metadata | ConvertFrom-Json).sdk
$version = $null
if ($current -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$' -or
    ![version]::TryParse($current, [ref]$version) -or $version.Major -gt 65535 -or
    $version.Minor -gt 99 -or $version.Build -gt 99) {
    throw "Invalid SDK build version: $current"
}
if (!$Advance) {
    return $current
}

$major = $version.Major
$minor = $version.Minor
$patch = $version.Build + 1
if ($patch -eq 100) {
    $patch = 0
    ++$minor
}
if ($minor -eq 100) {
    $minor = 0
    ++$major
}
if ($major -gt 65535) {
    throw "SDK build version exceeds the Windows version range: $current"
}

$next = "$major.$minor.$patch"
$field = [regex]::new('(?m)^(\s*"sdk"\s*:\s*")[^"]+(")')
if ($field.Matches($metadata).Count -ne 1) {
    throw 'SDK release metadata must contain one version field.'
}
$updated = $field.Replace($metadata, ('${1}' + $next + '${2}'), 1)
# The build entry holds the shared build mutex while updating the source counter.
$pending = "$path.pending"
[IO.File]::WriteAllText($pending, $updated)
[IO.File]::Move($pending, $path, $true)
$next
