param(
    [string]$OutDir = "",
    [string]$GameDir = "",
    [switch]$Strip
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $repoRoot "dist"
}
if ([string]::IsNullOrWhiteSpace($GameDir)) {
    $GameDir = $OutDir
}

$modOut = Join-Path $OutDir "Sophie2DualSense"
New-Item -ItemType Directory -Force -Path $OutDir, $modOut | Out-Null

$src    = Join-Path $repoRoot "src"
$studio = Join-Path $repoRoot "studio"

if (-not (Get-Command g++ -ErrorAction SilentlyContinue)) {
    throw "g++ (MinGW-w64 x86_64) not found in PATH. Install via 'scoop install mingw' or MSYS2."
}
if (-not (Get-Command dotnet -ErrorAction SilentlyContinue)) {
    throw ".NET 10 SDK (dotnet) not found in PATH."
}

$common = @(
    (Join-Path $src "config.cpp"),
    (Join-Path $src "dualsense_hid.cpp"),
    (Join-Path $src "haptics_synth.cpp"),
    (Join-Path $src "engine.cpp"),
    (Join-Path $src "ipc_server.cpp")
)

$flags = @(
    "-std=c++17", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
    "-DUNICODE", "-D_UNICODE", "-static", "-static-libgcc", "-static-libstdc++"
)
if ($Strip) {
    $flags += "-s"
}
$libs = @("-lhid", "-lsetupapi", "-lole32", "-luuid", "-lavrt", "-lmmdevapi", "-lksguid")

$xinputOut = Join-Path $GameDir "XINPUT1_3.dll"
$coreOut   = Join-Path $modOut "Sophie2DualSenseCore.dll"

Write-Host "[1/3] Building game proxy DLL: $xinputOut"
& g++ @flags -shared @common (Join-Path $src "game_hooks.cpp") (Join-Path $src "xinput_proxy.cpp") (Join-Path $src "xinput1_3.def") -o $xinputOut @libs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "[2/3] Building Studio Core DLL: $coreOut"
& g++ @flags -shared @common (Join-Path $src "core_api.cpp") -o $coreOut @libs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "[3/3] Building WPF Studio GUI: $modOut\Sophie2DualSenseStudio.exe"
$dotnetArgs = @("build", (Join-Path $studio "Sophie2DualSenseStudio.csproj"), "-c", "Release", "-o", $modOut, "--nologo")
if ($Strip) {
    $dotnetArgs += @("-p:DebugType=none", "-p:DebugSymbols=false")
}
& dotnet @dotnetArgs
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Copy-Item (Join-Path $repoRoot "README.md") (Join-Path $modOut "README.md") -Force
Copy-Item (Join-Path $repoRoot "LICENSE")   (Join-Path $modOut "LICENSE")   -Force

Write-Host "`nBuild succeeded!"
Get-Item $xinputOut, $coreOut, (Join-Path $modOut "Sophie2DualSenseStudio.exe") | Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize
