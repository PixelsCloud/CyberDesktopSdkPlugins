#requires -Version 7.0
param([Parameter(Mandatory)][string]$WorkDirectory)
$ErrorActionPreference = 'Stop'
$tool = Join-Path $PSScriptRoot '../scripts/sdk-build-version.ps1'
[IO.Directory]::CreateDirectory($WorkDirectory) | Out-Null
$fixture = Join-Path $WorkDirectory 'release.json'
foreach ($case in @(@('1.4.0', '1.4.1'), @('1.4.99', '1.5.0'), @('1.99.99', '2.0.0'))) {
    $original = "{`n    `"sdk`": `"$($case[0])`",`n    `"abi`": 1`n}`n"
    [IO.File]::WriteAllText($fixture, $original)
    if ((& $tool -MetadataPath $fixture) -cne $case[0] -or [IO.File]::ReadAllText($fixture) -cne $original) {
        throw "Retaining the SDK version changed $($case[0])."
    }
    if ((& $tool -MetadataPath $fixture -Advance) -cne $case[1] -or
        [IO.File]::ReadAllText($fixture) -cne $original.Replace($case[0], $case[1])) {
        throw "Unexpected SDK version after $($case[0])."
    }
}
foreach ($invalid in @('1.100.0', '1.0.100', '65535.99.99', '1.2')) {
    $original = "{`n    `"sdk`": `"$invalid`"`n}`n"
    [IO.File]::WriteAllText($fixture, $original)
    $rejected = $false
    try {
        & $tool -MetadataPath $fixture -Advance | Out-Null
    }
    catch {
        $rejected = $true
    }
    if (!$rejected -or [IO.File]::ReadAllText($fixture) -cne $original) {
        throw "Invalid SDK version was not rejected cleanly: $invalid."
    }
}
