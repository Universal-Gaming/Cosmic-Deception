[CmdletBinding()]
param(
    [string]$EngineRoot = '',
    [Parameter(Mandatory = $true)] [string]$EditorExe,
    [string]$PythonExe = '',
    [string]$OutputDirectory = '',
    [ValidateRange(1, 64)] [int]$Jobs = 12,
    [switch]$SkipBuild,
    [switch]$SkipImport,
    [switch]$RegenerateContent,
    [switch]$Smoke,
    [string[]]$SConsExtraArgs = @()
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
if ([string]::IsNullOrWhiteSpace($EngineRoot)) {
    $EngineRoot = Join-Path $projectRoot '_engine'
}
$EngineRoot = (Resolve-Path -LiteralPath $EngineRoot).Path
$editorPath = (Resolve-Path -LiteralPath $EditorExe).Path
if (-not (Test-Path -LiteralPath (Join-Path $EngineRoot 'build_engine.py') -PathType Leaf)) {
    throw 'EngineRoot must contain the matching UGN Engine source and build_engine.py.'
}
if ([string]::IsNullOrWhiteSpace($PythonExe)) {
    $candidatePython = Join-Path $EngineRoot '.venv/Scripts/python.exe'
    if (Test-Path -LiteralPath $candidatePython -PathType Leaf) {
        $PythonExe = $candidatePython
    } else {
        $PythonExe = (Get-Command python -ErrorAction Stop).Source
    }
}
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $projectRoot 'Build'
}
$outputPath = [IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Path $outputPath -Force | Out-Null
$outputIgnore = Join-Path $outputPath '.oignore'
if (-not (Test-Path -LiteralPath $outputIgnore)) { New-Item -ItemType File -Path $outputIgnore | Out-Null }
$runtimeDirectory = Join-Path $projectRoot 'runtime'
$runtimePath = Join-Path $runtimeDirectory 'cosmic_debug.exe'
$nativePath = ((Resolve-Path -LiteralPath (Join-Path $projectRoot 'native')).Path).Replace('\', '/')

function Invoke-UGNProcess {
    param([string]$Executable, [string[]]$Arguments, [string]$Label, [int]$TimeoutSeconds = 180)
    $Arguments = @('--log-file', (Join-Path $outputPath ($Label + '.engine.log'))) + $Arguments
    $quotedArguments = @($Arguments | ForEach-Object {
        if ($_ -match '[\s"]') { '"' + $_.Replace('"', '\"') + '"' } else { $_ }
    })
    $stdoutPath = Join-Path $outputPath ($Label + '.stdout.log')
    $stderrPath = Join-Path $outputPath ($Label + '.stderr.log')
    $process = Start-Process -FilePath $Executable -ArgumentList $quotedArguments -WindowStyle Hidden -PassThru `
        -RedirectStandardOutput $stdoutPath -RedirectStandardError $stderrPath
    # Cache the native process handle before it exits. Without this, Windows
    # PowerShell can lose ExitCode for a short-lived GUI executable.
    $null = $process.Handle
    if (-not $process.WaitForExit($TimeoutSeconds * 1000)) {
        $process.Kill()
        $process.WaitForExit()
        throw "$Label exceeded $TimeoutSeconds seconds. Inspect $stdoutPath and $stderrPath."
    }
    $exitCode = $process.ExitCode
    if ($null -eq $exitCode -or $exitCode -ne 0) {
        throw "$Label failed with exit code '$exitCode'. Inspect $stdoutPath and $stderrPath."
    }
    return (Get-Content -LiteralPath $stdoutPath -Raw) + (Get-Content -LiteralPath $stderrPath -Raw)
}

if ($RegenerateContent) {
    & $PythonExe (Join-Path $PSScriptRoot 'generate_content.py')
    if ($LASTEXITCODE -ne 0) { throw "Content generation failed with exit code $LASTEXITCODE." }
}
& $PythonExe (Join-Path $PSScriptRoot 'validate_content.py') --project $projectRoot --sync-json --output (Join-Path $outputPath 'content-validation.json')
if ($LASTEXITCODE -ne 0) { throw "Content validation failed with exit code $LASTEXITCODE." }

$buildArguments = @(
    '-m', 'SCons', '-C', $EngineRoot, '-f', 'build_engine.py',
    'platform=windows', 'arch=x86_64', 'target=template_debug',
    'tests=no', 'accesskit=no', 'd3d12=no', 'angle=no', 'vulkan=no',
    'redirect_build_objects=no', 'optimize=none', 'debug_symbols=no', 'use_static_cpp=yes', 'disable_path_overrides=no',
    'modules_enabled_by_default=no', 'module_controllers_enabled=yes',
    'module_graph_script_enabled=yes', 'module_physics_spatial_enabled=yes',
    'module_physics_planar_enabled=yes', 'module_freetype_enabled=yes',
    'module_svg_enabled=yes', 'module_text_system_fallback_enabled=yes',
    'module_zip_enabled=yes', 'module_etcpak_enabled=yes', 'module_raycast_enabled=yes',
    "-j$Jobs"
) + $SConsExtraArgs + @("custom_modules=$nativePath", 'module_cosmic_game_enabled=yes')

if (-not $SkipBuild) {
    & $PythonExe @buildArguments
    if ($LASTEXITCODE -ne 0) { throw "Native runtime compilation failed with exit code $LASTEXITCODE." }
    $builtRuntime = Join-Path $EngineRoot 'bin/orblit.windows.template_debug.x86_64.exe'
    if (-not (Test-Path -LiteralPath $builtRuntime -PathType Leaf)) {
        throw "SCons did not produce the expected runtime: $builtRuntime"
    }
    New-Item -ItemType Directory -Path $runtimeDirectory -Force | Out-Null
    Copy-Item -LiteralPath $builtRuntime -Destination $runtimePath -Force
}
if (-not (Test-Path -LiteralPath $runtimePath -PathType Leaf)) {
    throw "Missing $runtimePath. Build the game runtime before using -SkipBuild."
}
if (-not $SkipImport) {
    $null = Invoke-UGNProcess $editorPath @('--headless', '--path', $projectRoot, '--editor', '--import') 'import'
}
$gamePath = Join-Path $outputPath 'UGN-Cosmic-Deception.exe'
$null = Invoke-UGNProcess $editorPath @('--headless', '--path', $projectRoot, '--export-debug', 'Windows Desktop', $gamePath) 'export'
if (-not (Test-Path -LiteralPath $gamePath -PathType Leaf) -or (Get-Item -LiteralPath $gamePath).Length -le (Get-Item -LiteralPath $runtimePath).Length) {
    throw 'Export did not produce a Windows executable containing its embedded game pack.'
}

$revision = (& git -C $EngineRoot rev-parse HEAD 2>$null)
if ($LASTEXITCODE -ne 0 -or -not $revision) { throw 'Cannot record the exact UGN Engine source revision.' }
$dirtyPaths = @(& git -C $EngineRoot status --short --untracked-files=normal 2>$null)
$buildInfo = [ordered]@{
    schema_version = 1
    status = 'development; production acceptance remains incomplete'
    engine_revision = "$revision".Trim()
    engine_dirty_paths = $dirtyPaths
    executable_sha256 = (Get-FileHash -LiteralPath $gamePath -Algorithm SHA256).Hash.ToLowerInvariant()
    runtime_sha256 = (Get-FileHash -LiteralPath $runtimePath -Algorithm SHA256).Hash.ToLowerInvariant()
    runtime_built_this_invocation = (-not $SkipBuild.IsPresent)
    build_arguments = $buildArguments
    generated_utc = [DateTime]::UtcNow.ToString('o')
}
$buildInfo | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $outputPath 'build-info.json') -Encoding UTF8

if ($Smoke) {
    $began = [DateTime]::UtcNow
    $smokeProfile = Join-Path $outputPath 'smoke-profile.cfg'
    $smokeLog = Invoke-UGNProcess $gamePath @('--headless', '--', '--cosmic-smoke', ('--cosmic-profile=' + $smokeProfile)) 'smoke' 90
    $smokePassed = $smokeLog.Contains('COSMIC_SMOKE_OK')
    [ordered]@{
        schema_version = 1
        test = 'exported native runtime bootstrap, content and persistence smoke'
        passed = $smokePassed
        executable_sha256 = $buildInfo.executable_sha256
        engine_revision = $buildInfo.engine_revision
        command = @('UGN-Cosmic-Deception.exe', '--log-file', (Join-Path $outputPath 'smoke.engine.log'), '--headless', '--', '--cosmic-smoke', ('--cosmic-profile=' + $smokeProfile))
        elapsed_seconds = ([DateTime]::UtcNow - $began).TotalSeconds
        limitations = @('Headless smoke does not establish visual quality or clean-machine compatibility.')
        generated_utc = [DateTime]::UtcNow.ToString('o')
    } | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $outputPath 'smoke.json') -Encoding UTF8
    if (-not $smokePassed) { throw 'Native smoke exited without COSMIC_SMOKE_OK. Inspect Build/smoke.*.log.' }
}
Write-Host "Exported $gamePath"
