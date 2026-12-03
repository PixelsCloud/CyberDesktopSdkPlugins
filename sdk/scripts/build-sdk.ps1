param([string]$VcpkgRoot = $env:VCPKG_ROOT, [string]$InstalledDirectory,
    [string]$BuildDirectory = "$PWD/build/sdk-native",
    [string]$InstallDirectory, [ValidateRange(1, 10)][int]$Jobs = 10,
    [switch]$LibraryOnly, [switch]$SkipTests, [switch]$SkipExamples, [switch]$RetainVersion,
    [switch]$DisablePrecompiledHeaders,
    [switch]$FullPreview, [switch]$WithoutPhysics3D, [string]$QtDirectory, [string]$CubismRoot)
$ErrorActionPreference = 'Stop'
if (!$VcpkgRoot) {
    $v = Get-Command vcpkg.exe -ErrorAction SilentlyContinue
    if ($v) {
        $VcpkgRoot = Split-Path $v.Source
    }
}
if (!$VcpkgRoot -and !$InstalledDirectory) {
    throw 'Set VCPKG_ROOT or pass -VcpkgRoot / -InstalledDirectory.'
}
if (!$InstalledDirectory) {
    foreach ($triplet in @('x64-windows-static-release', 'x64-windows-static')) {
        $candidate = Join-Path $VcpkgRoot "installed/$triplet"
        if (Test-Path "$candidate/share/protobuf/protobuf-config.cmake") {
            $InstalledDirectory = $candidate
            break
        }
    }
}
if (!$InstalledDirectory -or !(Test-Path "$InstalledDirectory/share/protobuf/protobuf-config.cmake")) {
    throw 'Install protobuf with a static /MT vcpkg triplet first.'
}
$vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
$vsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars = Join-Path $vsRoot 'VC/Auxiliary/Build/vcvars64.bat'
if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64' -or !(Get-Command cl.exe -CommandType Application -ErrorAction SilentlyContinue)) {
    $environment = & cmd.exe /d /c "call `"$vcvars`" >nul && set"
    if ($LASTEXITCODE) {
        throw 'MSVC environment initialization failed'
    }
    foreach ($line in $environment) {
        $split = $line.IndexOf('=')
        if ($split -gt 0) {
            [Environment]::SetEnvironmentVariable($line.Substring(0, $split), $line.Substring($split + 1), 'Process')
        }
    }
}
$env:VSLANG = '1033'
$sdkRoot = (Resolve-Path "$PSScriptRoot/..").Path
$toolsValue = if ($LibraryOnly) {
    'OFF'
}
else {
    'ON'
}
$examplesValue = if ($LibraryOnly -or $SkipExamples) {
    'OFF'
}
else {
    'ON'
}
$testsValue = if ($LibraryOnly -or $SkipTests) {
    'OFF'
}
else {
    'ON'
}
$pchValue = if ($DisablePrecompiledHeaders) {
    'ON'
}
else {
    'OFF'
}
$process = [Diagnostics.Process]::GetCurrentProcess()
$originalAffinity = $process.ProcessorAffinity
[long]$mask = 0
$count = 0
for ($index = 0; $index -lt 63 -and $count -lt $Jobs; $index++) {
    [long]$bit = [long]1 -shl $index
    if ($originalAffinity.ToInt64() -band $bit) {
        $mask = $mask -bor $bit
        $count++
    }
}
if (!$mask) {
    throw 'No build CPU available'
}
$prefix = @($InstalledDirectory)
$previewArguments = @('-DCD_SDK_PREVIEW_LIVE2D=OFF', '-DCD_SDK_PREVIEW_SCENE3D=OFF')
if ($FullPreview) {
    if ($LibraryOnly -or !$QtDirectory -or !$CubismRoot) {
        throw 'FullPreview requires QtDirectory and CubismRoot and cannot be combined with LibraryOnly.'
    }
    $prefix += $QtDirectory
    if (!(Test-Path "$InstalledDirectory/include/DiligentFX/PBR/interface/GLTF_PBR_Renderer.hpp")) {
        throw 'FullPreview requires the pinned diligent-core[scene] static dependency. See docs/SCENE3D.md.'
    }
    if (!$WithoutPhysics3D -and !(Test-Path "$InstalledDirectory/share/Jolt/JoltConfig.cmake")) {
        throw 'FullPreview requires pinned joltphysics 5.5.0 from the SDK overlay (SSE2 /MT).'
    }
    $previewArguments = @('-DCD_SDK_PREVIEW_LIVE2D=ON', '-DCD_SDK_PREVIEW_SCENE3D=ON', "-DCD_SCENE3D_PHYSICS=$(if ($WithoutPhysics3D) { 'OFF' } else { 'ON' })", "-DCD_CUBISM_ROOT=$CubismRoot")
}
$serial = [Threading.Mutex]::new($false, 'Local\CyberDesktop.Build.Serial')
$ownsSerial = $false
try {
    while (!$ownsSerial) {
        try {
            $ownsSerial = $serial.WaitOne(1000)
        }
        catch [Threading.AbandonedMutexException] {
            $ownsSerial = $true
        }
    }
    $process.ProcessorAffinity = [IntPtr]$mask
    $version = & "$PSScriptRoot/sdk-build-version.ps1" -MetadataPath "$sdkRoot/release.json" -Advance:(!$LibraryOnly -and !$RetainVersion)
    Write-Output "SDK build version: $version"
    & cmake -S $sdkRoot -B $BuildDirectory -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$($prefix -join ';')" @previewArguments "-DCD_SDK_BUILD_TOOLS=$toolsValue" "-DCD_SDK_BUILD_EXAMPLES=$examplesValue" "-DCD_SDK_BUILD_TESTS=$testsValue" "-DCMAKE_DISABLE_PRECOMPILE_HEADERS=$pchValue"
    if ($LASTEXITCODE) {
        throw 'SDK configure failed'
    }
    & cmake --build $BuildDirectory --parallel $Jobs *> "$BuildDirectory/build.log"
    if ($LASTEXITCODE) {
        Get-Content "$BuildDirectory/build.log" | Where-Object { $_ -match 'error|FAILED:|LNK' -and $_ -notmatch '包含文件' } | Select-Object -First 20
        throw 'SDK build failed'
    }
    Write-Output 'SDK native /MT build passed.'
    if ($InstallDirectory) {
        & cmake --install $BuildDirectory --prefix $InstallDirectory
        if ($LASTEXITCODE) {
            throw 'SDK install failed'
        }
        if ($FullPreview) {
            foreach ($executable in @('cd-sdk.exe', 'cd-sdk-preview.exe', 'cyber_scene3d_host.exe', 'cyber_live2d_host.exe')) {
                & "$QtDirectory/bin/windeployqt.exe" --release --no-translations --no-opengl-sw --no-system-d3d-compiler `
                    --dir "$InstallDirectory/bin" "$InstallDirectory/bin/$executable"
                if ($LASTEXITCODE) {
                    throw "Qt full-preview deployment failed: $executable"
                }
            }
        }
    }
}
finally {
    $process.ProcessorAffinity = $originalAffinity
    if ($ownsSerial) {
        $serial.ReleaseMutex()
    }
    $serial.Dispose()
}
