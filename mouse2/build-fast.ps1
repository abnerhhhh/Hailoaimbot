[CmdletBinding()]
param(
    [ValidateRange(0, 64)]
    [int]$Jobs = 0,
    [switch]$VerboseBuild,
    [switch]$Upload,
    [string]$Port,
    [string]$ArduinoCli = 'arduino-cli',
    [string]$Fqbn = 'esp32:esp32:esp32s3:UploadSpeed=921600,USBMode=hwcdc,CDCOnBoot=default,MSCOnBoot=default,DFUOnBoot=default,UploadMode=default,CPUFreq=240,FlashMode=qio,FlashSize=4M,PartitionScheme=default,DebugLevel=none,PSRAM=disabled,LoopCore=1,EventsCore=1,EraseFlash=none,JTAGAdapter=default,ZigbeeMode=default'
)

$ErrorActionPreference = 'Stop'
if (-not (Get-Command -Name $ArduinoCli -CommandType Application -ErrorAction SilentlyContinue)) {
    throw "Arduino CLI not found: $ArduinoCli. Set -ArduinoCli to its installed path."
}
if ($Port -and -not $Upload) {
    throw 'Use -Upload together with -Port.'
}

# Keep compiled libraries and the ESP32 core between runs, outside the sketch.
$cacheRoot = Join-Path (Split-Path -Parent $PSScriptRoot) '.arduino-build\mouse2'
$buildPath = Join-Path $cacheRoot 'build'
New-Item -ItemType Directory -Path $cacheRoot -Force | Out-Null
$configPath = Join-Path $cacheRoot 'arduino-cli.yaml'
$ideConfig = Join-Path $env:USERPROFILE '.arduinoIDE\arduino-cli.yaml'
$previousCache = [Environment]::GetEnvironmentVariable('ARDUINO_BUILD_CACHE_PATH', 'Process')
$previousPurge = [Environment]::GetEnvironmentVariable('ARDUINO_BUILD_CACHE_COMPILATIONS_BEFORE_PURGE', 'Process')
$exitCode = 1
$buildLock = $null
$timer = [Diagnostics.Stopwatch]::StartNew()
try {
    $buildLock = [IO.File]::Open((Join-Path $cacheRoot 'build.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
    # Use the installed boards/libraries without changing the IDE configuration.
    if (Test-Path -LiteralPath $ideConfig) {
        Copy-Item -LiteralPath $ideConfig -Destination $configPath -Force
    } else {
        Set-Content -LiteralPath $configPath -Value '{}' -Encoding UTF8
    }
    $env:ARDUINO_BUILD_CACHE_PATH = Join-Path $cacheRoot 'cache'
    $env:ARDUINO_BUILD_CACHE_COMPILATIONS_BEFORE_PURGE = '0'
    if ($Upload -and -not $Port) {
        $portJson = & $ArduinoCli board list --config-file $configPath --json
        if ($LASTEXITCODE -ne 0) { throw 'Could not detect serial ports.' }
        $boardList = ($portJson -join "`n") | ConvertFrom-Json
        $serialPorts = @($boardList.detected_ports | Where-Object { $_.port.protocol -eq 'serial' })
        if ($serialPorts.Count -eq 0) {
            throw 'No serial port found. Connect the board and try again.'
        }
        if ($serialPorts.Count -gt 1) {
            $availablePorts = ($serialPorts | ForEach-Object { $_.port.address }) -join ', '
            throw "Multiple serial ports found: $availablePorts. Select one with -Port COMx."
        }
        $Port = $serialPorts[0].port.address
    }
    Write-Host "Compiling mouse2 (jobs=$Jobs; 0=all CPU cores)."
    $compileArgs = @('compile', '--config-file', $configPath, '--fqbn', $Fqbn,
        '--jobs', "$Jobs", '--build-path', $buildPath, '--warnings', 'none')
    if ($VerboseBuild) { $compileArgs += '--verbose' }
    if ($Upload) {
        Write-Host 'Close Serial Monitor in Arduino IDE before uploading.'
        Write-Host "Uploading to $Port after successful compilation."
        $compileArgs += @('--upload', '--port', $Port)
    }
    & $ArduinoCli @compileArgs $PSScriptRoot
    $exitCode = $LASTEXITCODE
} finally {
    $timer.Stop()
    [Environment]::SetEnvironmentVariable('ARDUINO_BUILD_CACHE_PATH', $previousCache, 'Process')
    [Environment]::SetEnvironmentVariable('ARDUINO_BUILD_CACHE_COMPILATIONS_BEFORE_PURGE', $previousPurge, 'Process')
    if ($null -ne $buildLock) { $buildLock.Dispose() }
    $operation = if ($Upload) { 'Compile/upload' } else { 'Compile' }
    Write-Host ('{0} finished in {1:N1} seconds (exit {2}).' -f $operation, $timer.Elapsed.TotalSeconds, $exitCode)
    Write-Host "Build files: $buildPath"
}
exit $exitCode
