param(
    [switch]$RunTest,
    [string]$OutputDirectory,
    [string]$BassDirectory,
    [string]$ZigPath,
    [switch]$SkipHardware
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$zig = if ($ZigPath) { $ZigPath } else { Join-Path $root ".toolchain\zig-windows-x86_64-0.14.0\zig.exe" }
$csc = "C:\Windows\Microsoft.NET\Framework\v4.0.30319\csc.exe"
$bin = if ($OutputDirectory) { [IO.Path]::GetFullPath($OutputDirectory) } else { Join-Path $root "bin" }

New-Item -ItemType Directory -Force -Path $bin | Out-Null
Copy-Item (Join-Path $root "LICENSE") $bin -Force

Write-Host "[1/3] Building 32-bit native OsuAsioHook.dll..." -ForegroundColor Cyan
& $zig c++ -target x86-windows-gnu -shared -O2 -std=c++17 -Wall -Wextra `
    -fno-exceptions -fno-rtti -DWIN32_LEAN_AND_MEAN -DNOMINMAX `
    -o (Join-Path $bin "OsuAsioHook.dll") `
    (Join-Path $root "src\hook\x86_detour.cpp") `
    (Join-Path $root "src\hook\asio_engine.cpp") `
    (Join-Path $root "src\hook\mixer_engine.cpp") `
    (Join-Path $root "src\hook\bass_hooks.cpp") `
    (Join-Path $root "src\hook\dllmain.cpp") `
    (Join-Path $root "src\hook\OsuAsioHook.def") `
    -lole32 -ladvapi32 -luser32 -lwinmm -luuid
if ($LASTEXITCODE -ne 0) { throw "OsuAsioHook.dll build failed!" }

Write-Host "[2/3] Building standalone UI launcher OsuAsioControl.exe..." -ForegroundColor Cyan
& $csc /nologo /target:winexe /platform:x86 /optimize+ /unsafe+ /codepage:65001 `
    ("/win32icon:" + (Join-Path $root "assets\bridge.ico")) `
    ("/resource:" + (Join-Path $root "assets\mascot.png") + ",mascot.png") `
    ("/out:" + (Join-Path $bin "OsuAsioControl.exe")) `
    /r:System.dll /r:System.Drawing.dll /r:System.Windows.Forms.dll /r:System.Core.dll `
    (Join-Path $root "src\ui\Program.cs") `
    (Join-Path $root "src\ui\SharedIpc.cs") `
    (Join-Path $root "src\ui\AsioRegistry.cs") `
    (Join-Path $root "src\ui\OsuInjector.cs") `
    (Join-Path $root "src\ui\Artwork.cs") `
    (Join-Path $root "src\ui\Theme.cs") `
    (Join-Path $root "src\ui\Fields.cs") `
    (Join-Path $root "src\ui\Layout.cs") `
    (Join-Path $root "src\ui\MainForm.cs")
if ($LASTEXITCODE -ne 0) { throw "OsuAsioControl.exe build failed!" }

Write-Host "[3/3] Building integration self-test OsuAsioSelfTest.exe..." -ForegroundColor Cyan
& $csc /nologo /target:exe /platform:x86 /optimize+ /unsafe+ `
    ("/out:" + (Join-Path $bin "OsuAsioSelfTest.exe")) `
    (Join-Path $root "src\tests\OsuAsioSelfTest.cs") `
    (Join-Path $root "src\tests\BoundaryTests.cs") `
    (Join-Path $root "src\ui\OsuInjector.cs") `
    (Join-Path $root "src\ui\SharedIpc.cs")
if ($LASTEXITCODE -ne 0) { throw "OsuAsioSelfTest.exe build failed!" }

Write-Host "Build complete! Output in: $bin" -ForegroundColor Green

if ($RunTest) {
    $nativeTest = Join-Path $bin "OsuAsioBoundaryTest.exe"
    & $zig c++ -target x86-windows-gnu -std=c++17 -O2 -Wall -Wextra -fno-exceptions -fno-rtti `
        -DWIN32_LEAN_AND_MEAN -DNOMINMAX -o $nativeTest `
        (Join-Path $root "src\tests\native_boundaries.cpp") `
        (Join-Path $root "src\hook\asio_engine.cpp") `
        (Join-Path $root "src\hook\mixer_engine.cpp") -lole32 -luuid -luser32 -ladvapi32 -lwinmm
    if ($LASTEXITCODE -ne 0) { throw "Native boundary tests failed to build" }
    & $nativeTest
    if ($LASTEXITCODE -ne 0) { throw "Native boundary tests failed (exit $LASTEXITCODE)" }
    $testExe = Join-Path $bin "OsuAsioSelfTest.exe"
    $pathArgs = @()
    if ($BassDirectory) { $pathArgs += "--bass-dir=$BassDirectory" }
    $modes = @("--mock", "--mockmin", "--mock16", "--split", "--split-hotattach")
    if (!$SkipHardware) { $modes += @("--split-hardware", "--hardware", "--hotattach") }
    foreach ($mode in $modes) {
        Write-Host "Running $mode integration tests..." -ForegroundColor Yellow
        & $testExe $mode @pathArgs
        if ($LASTEXITCODE -ne 0) { throw "$mode self-test failed (exit $LASTEXITCODE)" }
    }
}
