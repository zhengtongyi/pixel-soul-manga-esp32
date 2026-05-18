[CmdletBinding()]
param(
    [string]$WslDistro = "Ubuntu-24.04-PIXEL",
    [int]$Port = 8765,
    [string]$RuntimeDir = ""
)

$ErrorActionPreference = "Stop"

$ScriptDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
$ScriptDir = (Resolve-Path $ScriptDir).Path
$ProjectRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
if (-not $RuntimeDir) {
    $RuntimeDir = Join-Path $env:TEMP "pixel_soul_cloud_new_windows"
}

$WslPidFile = Join-Path $RuntimeDir "cloud_new_wsl.pid"
$RelayPidFile = Join-Path $RuntimeDir "tcp_relay.pid"

function Convert-ToWslPath([string]$Path) {
    $drive = $Path.Substring(0, 1).ToLowerInvariant()
    $rest = $Path.Substring(2).Replace("\", "/")
    return "/mnt/$drive$rest"
}

function Stop-ProcessFromPidFile([string]$PidFile, [string]$Name) {
    if (-not (Test-Path $PidFile)) {
        Write-Host "$Name already stopped"
        return
    }

    $pidText = (Get-Content $PidFile -ErrorAction SilentlyContinue | Select-Object -First 1)
    if ($pidText) {
        $process = Get-Process -Id ([int]$pidText) -ErrorAction SilentlyContinue
        if ($process) {
            Write-Host "Stopping $Name pid=$pidText"
            Stop-Process -Id ([int]$pidText) -Force -ErrorAction SilentlyContinue
        } else {
            Write-Host "$Name pid file is stale: pid=$pidText"
        }
    }

    Remove-Item $PidFile -Force -ErrorAction SilentlyContinue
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

Stop-ProcessFromPidFile $RelayPidFile "TCP relay"

$wslProjectRoot = Convert-ToWslPath $ProjectRoot
$wslStopScript = "$wslProjectRoot/cloud_new/scripts/stop_cloud_new.sh"
Write-Host "Stopping cloud_new in WSL distro=$WslDistro"
& wsl.exe -d $WslDistro -- test -f $wslStopScript
if ($LASTEXITCODE -ne 0) {
    throw "missing cloud_new stop script in WSL: $wslStopScript"
}
& wsl.exe -d $WslDistro -- bash $wslStopScript
if ($LASTEXITCODE -ne 0) {
    throw "cloud_new/scripts/stop_cloud_new.sh failed in WSL."
}

Stop-ProcessFromPidFile $WslPidFile "cloud_new WSL launcher"

if (Test-TcpPort "127.0.0.1" $Port 1000) {
    Write-Warning "Port 127.0.0.1:$Port is still reachable after stop."
} else {
    Write-Host "cloud_new Windows wrapper stopped: port=$Port"
}
