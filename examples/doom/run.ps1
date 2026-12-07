param(
    [switch]$BuildOnly,
    [switch]$Smoke,
    [string]$Capture = ""
)
$ErrorActionPreference = "Stop"
# Resolve every path from this script, so invocation does not depend on the shell's cwd.
$projectRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$buildPath = Join-Path $projectRoot "build"
& cmake -S $projectRoot -B $buildPath -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& cmake --build $buildPath --parallel 2
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$compilerPath = Join-Path $buildPath "lessc.exe"
$outputPath = Join-Path $buildPath "doom.exe"
& $compilerPath (Join-Path $PSScriptRoot "main.les") -I (Join-Path $projectRoot "examples") -I (Join-Path $projectRoot "library") -o $outputPath
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
if ($BuildOnly) { exit 0 }
# Use an argument array rather than constructing a shell command from user input.
$gameArguments = @()
if ($Smoke) { $gameArguments += "--smoke" }
if ($Capture) { $gameArguments += @("--capture", $Capture) }
& $outputPath @gameArguments
exit $LASTEXITCODE
