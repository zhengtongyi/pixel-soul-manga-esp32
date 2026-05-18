[CmdletBinding()]
param(
    [string]$WslDistro = "Ubuntu-24.04-PIXEL",
    [int]$Port = 8765,
    [string]$ListenHost = "",
    [int]$ReadyTimeoutSec = 420,
    [string]$RuntimeDir = ""
)

$ErrorActionPreference = "Stop"

$ScriptDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
$ScriptDir = (Resolve-Path $ScriptDir).Path
$ProjectRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
if (-not $RuntimeDir) {
    $RuntimeDir = Join-Path $env:TEMP "pixel_soul_cloud_new_windows"
}

$WslOutLog = Join-Path $RuntimeDir "cloud_new_wsl.out.log"
$WslErrLog = Join-Path $RuntimeDir "cloud_new_wsl.err.log"
$RelayOutLog = Join-Path $RuntimeDir "tcp_relay.out.log"
$RelayErrLog = Join-Path $RuntimeDir "tcp_relay.err.log"
$WslPidFile = Join-Path $RuntimeDir "cloud_new_wsl.pid"
$RelayPidFile = Join-Path $RuntimeDir "tcp_relay.pid"

function Convert-ToWslPath([string]$Path) {
    $drive = $Path.Substring(0, 1).ToLowerInvariant()
    $rest = $Path.Substring(2).Replace("\", "/")
    return "/mnt/$drive$rest"
}

function Get-LanIPv4 {
    $configs = @(Get-NetIPConfiguration | Where-Object {
        $_.IPv4DefaultGateway -and $_.IPv4Address -and $_.NetAdapter.Status -eq "Up"
    })
    foreach ($config in $configs) {
        $addr = @($config.IPv4Address | Where-Object { $_.IPAddress -notlike "169.254.*" }) | Select-Object -First 1
        if ($addr) {
            return $addr.IPAddress
        }
    }
    throw "No active LAN IPv4 address found. Pass -ListenHost manually."
}

function Test-TcpPort([string]$HostName, [int]$PortNumber, [int]$TimeoutMs = 1000) {
    $client = [System.Net.Sockets.TcpClient]::new()
    try {
        $async = $client.BeginConnect($HostName, $PortNumber, $null, $null)
        if (-not $async.AsyncWaitHandle.WaitOne($TimeoutMs)) {
            return $false
        }
        $client.EndConnect($async)
        return $true
    } catch {
        return $false
    } finally {
        $client.Close()
    }
}

function Test-WslTcpPort([string]$Distro, [int]$PortNumber) {
    $code = "import socket,sys; s=socket.socket(); s.settimeout(0.5); sys.exit(0 if s.connect_ex(('127.0.0.1',$PortNumber)) == 0 else 1)"
    & wsl.exe -d $Distro -- python3 -c $code | Out-Null
    return $LASTEXITCODE -eq 0
}

function Wait-WslTcpPort([string]$Distro, [int]$PortNumber, $Process, [int]$TimeoutSec) {
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if ($null -ne $Process -and $Process.HasExited) {
            return $false
        }
        if (Test-WslTcpPort $Distro $PortNumber) {
            return $true
        }
        Start-Sleep -Seconds 1
    }
    return $false
}

function Get-WslIPv4([string]$Distro) {
    $ips = (& wsl.exe -d $Distro -- hostname -I)
    $ip = @($ips -split "\s+" | Where-Object { $_ -match "^\d+\.\d+\.\d+\.\d+$" }) | Select-Object -First 1
    if (-not $ip) {
        throw "Cannot determine WSL IPv4 for distro $Distro."
    }
    return $ip
}

function Get-PythonCommand {
    $cmd = Get-Command python -ErrorAction SilentlyContinue
    if ($cmd) {
        return $cmd.Source
    }
    $cmd = Get-Command py -ErrorAction SilentlyContinue
    if ($cmd) {
        return $cmd.Source
    }
    throw "Python was not found on Windows PATH."
}

function Assert-ProcessNotRunning([string]$PidFile, [string]$Name) {
    if (-not (Test-Path $PidFile)) {
        return
    }
    $pidText = (Get-Content $PidFile -ErrorAction SilentlyContinue | Select-Object -First 1)
    if (-not $pidText) {
        Remove-Item $PidFile -Force -ErrorAction SilentlyContinue
        return
    }
    $process = Get-Process -Id ([int]$pidText) -ErrorAction SilentlyContinue
    if ($process) {
        throw "$Name already appears to be running: pid=$pidText. Run cloud_new\scripts\stop_cloud_new_windows.ps1 first."
    }
    Remove-Item $PidFile -Force -ErrorAction SilentlyContinue
}

New-Item -ItemType Directory -Force $RuntimeDir | Out-Null
Assert-ProcessNotRunning $RelayPidFile "TCP relay"
Assert-ProcessNotRunning $WslPidFile "cloud_new WSL launcher"

$lanIp = Get-LanIPv4
$effectiveListenHost = if ($ListenHost) { $ListenHost } else { $lanIp }
$wslProjectRoot = Convert-ToWslPath $ProjectRoot
$wslStartScript = "$wslProjectRoot/cloud_new/scripts/start_cloud_new.sh"

& wsl.exe -d $WslDistro -- test -f $wslStartScript
if ($LASTEXITCODE -ne 0) {
    throw "missing cloud_new start script in WSL: $wslStartScript"
}

Write-Host "Starting cloud_new in WSL distro=$WslDistro port=$Port"
$wslProcess = Start-Process `
    -FilePath "wsl.exe" `
    -ArgumentList @("-d", $WslDistro, "--", "bash", $wslStartScript) `
    -RedirectStandardOutput $WslOutLog `
    -RedirectStandardError $WslErrLog `
    -WindowStyle Hidden `
    -PassThru
Set-Content -Encoding ASCII -Path $WslPidFile -Value $wslProcess.Id

if (-not (Wait-WslTcpPort $WslDistro $Port $wslProcess $ReadyTimeoutSec)) {
    Get-Content $WslOutLog, $WslErrLog -ErrorAction SilentlyContinue
    throw "cloud_new did not become ready in WSL within ${ReadyTimeoutSec}s."
}

$wslIp = Get-WslIPv4 $WslDistro
$python = Get-PythonCommand
$relayScript = Join-Path $ScriptDir "tcp_relay.py"

Write-Host "Starting Windows TCP relay $effectiveListenHost`:$Port -> $wslIp`:$Port"
$relayProcess = Start-Process `
    -FilePath $python `
    -ArgumentList @($relayScript, "--listen-host", $effectiveListenHost, "--listen-port", "$Port", "--target-host", $wslIp, "--target-port", "$Port") `
    -RedirectStandardOutput $RelayOutLog `
    -RedirectStandardError $RelayErrLog `
    -WindowStyle Hidden `
    -PassThru
Set-Content -Encoding ASCII -Path $RelayPidFile -Value $relayProcess.Id

Start-Sleep -Seconds 1
if ($relayProcess.HasExited -or -not (Test-TcpPort $effectiveListenHost $Port 2000)) {
    Get-Content $RelayOutLog, $RelayErrLog -ErrorAction SilentlyContinue
    throw "Windows TCP relay did not become ready on $effectiveListenHost`:$Port."
}

Write-Host "cloud_new ready for ESP32: ws://$lanIp`:$Port"
Write-Host "Logs: $RuntimeDir"
