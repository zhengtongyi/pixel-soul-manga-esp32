[CmdletBinding()]
param(
    [string]$Port = "COM6",
    [int]$CloudPort = 8765,
    [string]$WslDistro = "Ubuntu-24.04-PIXEL",
    [string]$WavDir = "",
    [string]$RuntimeDir = "",
    [int]$ReadyTimeoutSec = 420,
    [int]$PlaybackGainDb = 0,
    [int]$WakePlaybackGainDb = 6,
    [ValidateSet(
        "all",
        "wake_greeting",
        "single_turn",
        "multi_turn_weather",
        "long_reply_chunking",
        "thinking_interrupt",
        "speaking_barge_in",
        "stop_control",
        "end_session",
        "no_speech_timeout",
        "noise_guard",
        "disconnect_recovery"
    )]
    [string]$Scenario = "all",
    [switch]$Manual,
    [switch]$NoReadHost,
    [switch]$SkipCloudStart,
    [switch]$StopCloudOnExit,
    [switch]$IncludeDisconnect,
    [switch]$DryRun,
    [switch]$ListScenarios
)

$ErrorActionPreference = "Stop"

$ScriptDir = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
$ScriptDir = (Resolve-Path $ScriptDir).Path
$ProjectRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
if (-not $WavDir) {
    $WavDir = Join-Path $ProjectRoot "cloud_new\tests\wav"
}
if (-not $RuntimeDir) {
    $stamp = Get-Date -Format "yyyyMMdd_HHmmss"
    $RuntimeDir = Join-Path $ProjectRoot "cloud_new\tests\record\app_ai_scenario_smoke\run_$stamp"
}

$SerialLog = Join-Path $RuntimeDir "serial.log"
$SerialErrLog = Join-Path $RuntimeDir "serial.err.log"
$RunLog = Join-Path $RuntimeDir "run.log"
$CloudRuntimeDir = Join-Path $RuntimeDir "cloud_new"
$EspIdfProfile = "C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1"

$script:SerialLineOffset = 0
$script:Results = New-Object System.Collections.Generic.List[object]
$script:MonitorProcess = $null
$script:CloudStartedByScript = $false

$ScenarioNames = @(
    "wake_greeting",
    "single_turn",
    "multi_turn_weather",
    "long_reply_chunking",
    "thinking_interrupt",
    "speaking_barge_in",
    "stop_control",
    "noise_guard",
    "end_session",
    "no_speech_timeout",
    "disconnect_recovery"
)

function Write-RunLog([string]$Message) {
    $line = "{0} {1}" -f (Get-Date -Format "yyyy-MM-dd HH:mm:ss.fff"), $Message
    Write-Host $line
    Add-Content -Encoding UTF8 -Path $RunLog -Value $line
}

function Add-Result([string]$Name, [string]$Status, [string]$Detail) {
    $item = [pscustomobject]@{
        Name = $Name
        Status = $Status
        Detail = $Detail
    }
    $script:Results.Add($item) | Out-Null
    Write-RunLog ("RESULT {0} {1}: {2}" -f $Status, $Name, $Detail)
}

function Assert-WavExists([string]$FileName) {
    $path = Join-Path $WavDir $FileName
    if (-not (Test-Path $path)) {
        throw "missing WAV: $path"
    }
    return $path
}

function Get-RequiredWavs {
    return @(
        "audio_t1.wav",
        "audio_t2.wav",
        "audio_t3.wav",
        "audio_long_story.wav",
        "audio_weather1.wav",
        "audio_weather2.wav",
        "audio_weather3.wav",
        "audio_interrupt1.wav",
        "audio_interrupt2.wav",
        "audio_control1.wav",
        "audio_control7.wav",
        "audio_noise_keyboard.wav",
        "audio_brownian_noise.wav"
    )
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

function Reset-SerialOffset {
    if (Test-Path $SerialLog) {
        $script:SerialLineOffset = @((Get-Content -Path $SerialLog -ErrorAction SilentlyContinue)).Count
    } else {
        $script:SerialLineOffset = 0
    }
}

function Get-NewSerialText {
    if (-not (Test-Path $SerialLog)) {
        return ""
    }

    $lines = @((Get-Content -Path $SerialLog -ErrorAction SilentlyContinue))
    if ($lines.Count -le $script:SerialLineOffset) {
        return ""
    }

    return ($lines[$script:SerialLineOffset..($lines.Count - 1)] -join "`n")
}

function Wait-SerialAny([string[]]$Patterns, [int]$TimeoutSec) {
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        $text = Get-NewSerialText
        foreach ($pattern in $Patterns) {
            if ($text.Contains($pattern)) {
                return $pattern
            }
        }
        Start-Sleep -Milliseconds 500
    }
    return $null
}

function Wait-SerialAll([string[]]$Patterns, [int]$TimeoutSec) {
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    $missing = @($Patterns)
    while ((Get-Date) -lt $deadline) {
        $text = Get-NewSerialText
        $missing = @($missing | Where-Object { -not $text.Contains($_) })
        if ($missing.Count -eq 0) {
            return $true
        }
        Start-Sleep -Milliseconds 500
    }
    return $false
}

function Play-Wav([string]$FileName, [int]$GainDb = $PlaybackGainDb) {
    $path = Assert-WavExists $FileName
    Write-RunLog "PLAY $FileName gain_db=$GainDb"
    if ($DryRun) {
        return
    }

    $ffplay = Get-Command ffplay.exe -ErrorAction SilentlyContinue
    if ($ffplay) {
        $filter = if ($GainDb -ne 0) { "volume=${GainDb}dB,alimiter=limit=0.95" } else { "anull" }
        & $ffplay.Source -nodisp -autoexit -loglevel error -af $filter $path
        if ($LASTEXITCODE -eq 0) {
            return
        }
        Write-RunLog "WARN ffplay failed exit=$LASTEXITCODE, fallback to SoundPlayer"
    }

    Add-Type -AssemblyName System
    $player = [System.Media.SoundPlayer]::new($path)
    $player.Load()
    $player.PlaySync()
}

function Invoke-SerialSequenceStep([string]$Name, [string]$Wav, [string[]]$Expect, [int]$TimeoutSec, [int]$GainDb = $PlaybackGainDb) {
    Write-RunLog "SCENARIO START $Name"
    Reset-SerialOffset
    Play-Wav $Wav $GainDb
    if ($DryRun) {
        Add-Result $Name "DRYRUN" "would wait for all: $($Expect -join ', ')"
        return
    }

    if (Wait-SerialAll $Expect $TimeoutSec) {
        Add-Result $Name "PASS" "found serial markers: $($Expect -join ', ')"
    } else {
        Add-Result $Name "FAIL" "timeout waiting for: $($Expect -join ', ')"
    }
}

function Invoke-VoiceTurnStep([string]$Name, [string]$Wav, [int]$TimeoutSec = 90) {
    Invoke-SerialSequenceStep $Name $Wav @(
        "APP_EVENT_AI_THINKING",
        "audio reply chunk=",
        "audio turn done",
        "APP_EVENT_AI_LISTENING"
    ) $TimeoutSec
}

function Invoke-WakeGreeting {
    Invoke-SerialSequenceStep "wake_greeting" "audio_t1.wav" @(
        "APP_EVENT_AI_ACTIVATE",
        "wake greeting done",
        "APP_EVENT_AI_LISTENING"
    ) 90 $WakePlaybackGainDb
}

function Wait-OperatorCue([string]$Message) {
    Write-RunLog "MANUAL $Message"
    Write-Host ""
    Write-Host ">>> $Message" -ForegroundColor Yellow
    if (-not $NoReadHost -and -not $DryRun) {
        Read-Host "准备好后按 Enter，随后立刻按提示说话" | Out-Null
    }
}

function Invoke-ManualSpeechAndWaitAll(
    [string]$Name,
    [string]$Speech,
    [string[]]$Expect,
    [int]$TimeoutSec
) {
    Write-RunLog "SCENARIO START $Name"
    Reset-SerialOffset
    Wait-OperatorCue "请说：$Speech"
    if ($DryRun) {
        Add-Result $Name "DRYRUN" "would wait for all: $($Expect -join ', ')"
        return
    }

    if (Wait-SerialAll $Expect $TimeoutSec) {
        Add-Result $Name "PASS" "found serial markers: $($Expect -join ', ')"
    } else {
        Add-Result $Name "FAIL" "timeout waiting for: $($Expect -join ', ')"
    }
}

function Invoke-ManualWakeGreeting {
    Invoke-ManualSpeechAndWaitAll "wake_greeting" "你好小智" @(
        "APP_EVENT_AI_ACTIVATE",
        "wake greeting done",
        "APP_EVENT_AI_LISTENING"
    ) 120
}

function Invoke-ManualVoiceTurnStep([string]$Name, [string]$Speech, [int]$TimeoutSec = 120) {
    Invoke-ManualSpeechAndWaitAll $Name $Speech @(
        "APP_EVENT_AI_SPEECH_START",
        "APP_EVENT_AI_SPEECH_END",
        "APP_EVENT_AI_THINKING",
        "audio reply chunk=",
        "audio turn done",
        "APP_EVENT_AI_LISTENING"
    ) $TimeoutSec
}

function Invoke-ManualMultiTurnWeather {
    Invoke-ManualVoiceTurnStep "multi_turn_weather_1" "明天深圳会下雨吗" 120
    if (@($script:Results | Where-Object { $_.Name -eq "multi_turn_weather_1" -and $_.Status -eq "FAIL" }).Count -gt 0) {
        return
    }
    Invoke-ManualVoiceTurnStep "multi_turn_weather_2" "那后天呢" 120
    if (@($script:Results | Where-Object { $_.Name -eq "multi_turn_weather_2" -and $_.Status -eq "FAIL" }).Count -gt 0) {
        return
    }
    Invoke-ManualVoiceTurnStep "multi_turn_weather_3" "需要带伞吗" 120
}

function Invoke-ManualThinkingInterrupt {
    $name = "thinking_interrupt"
    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Wait-OperatorCue "请说：请用三句话讲一个小故事"
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would interrupt after THINKING"
        return
    }

    $thinking = Wait-SerialAny @("APP_EVENT_AI_THINKING", "message=`"Thinking...`"") 45
    if (-not $thinking) {
        Add-Result $name "FAIL" "THINKING marker not observed before interrupt"
        return
    }

    Reset-SerialOffset
    Wait-OperatorCue "现在立刻打断，说：等一下我换个问题"
    $found = Wait-SerialAny @(
        "APP_EVENT_AI_INTERRUPT",
        "APP_EVENT_AI_SPEECH_START",
        "drop stale audio_chunk",
        "audio turn done",
        "APP_EVENT_AI_LISTENING"
    ) 120
    if ($found) {
        Add-Result $name "PASS" "found serial marker after interrupt: $found"
    } else {
        Add-Result $name "FAIL" "no interrupt/new-turn marker observed"
    }
}

function Invoke-ManualSpeakingBargeIn {
    $name = "speaking_barge_in"
    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Wait-OperatorCue "请说：你能讲个笑话来听听吗"
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would interrupt during SPEAKING"
        return
    }

    $speaking = Wait-SerialAny @("APP_EVENT_AI_SPEAKING", "Speaking...") 90
    if (-not $speaking) {
        Add-Result $name "FAIL" "SPEAKING marker not observed before barge-in"
        return
    }

    Reset-SerialOffset
    Wait-OperatorCue "现在趁设备播放时说：别说了讲短一点"
    $found = Wait-SerialAny @(
        "APP_EVENT_AI_INTERRUPT",
        "APP_EVENT_AI_SPEECH_START",
        "drop stale audio_chunk",
        "audio turn done"
    ) 45
    if ($found) {
        Add-Result $name "PASS" "barge-in marker observed: $found"
    } else {
        Add-Result $name "WARN" "barge-in was not observed; playback guard or AEC/VAD may have suppressed it"
    }
}

function Invoke-ManualStopControl {
    $name = "stop_control"
    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Wait-OperatorCue "请说：停下"
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would verify stop without TTS"
        return
    }

    $ok = Wait-SerialAll @("APP_EVENT_AI_THINKING", "audio turn done", "APP_EVENT_AI_LISTENING") 60
    $text = Get-NewSerialText
    if (-not $ok) {
        Add-Result $name "FAIL" "timeout waiting for stop turn_done/listening"
    } elseif ($text.Contains("audio reply chunk=")) {
        Add-Result $name "FAIL" "stop control produced TTS audio_chunk"
    } else {
        Add-Result $name "PASS" "strict stop text handled without TTS"
    }
}

function Invoke-ManualEndSession {
    Invoke-ManualSpeechAndWaitAll "end_session" "再见" @(
        "remote session ended",
        "APP_EVENT_AI_DONE"
    ) 75
}

function Invoke-ManualNoSpeechTimeout {
    $name = "no_speech_timeout"
    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Wait-OperatorCue "请先说：你好小智。听到问候播放完后不要再说话。"
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would wait for no-speech timeout after LISTENING"
        return
    }

    $listening = Wait-SerialAny @("APP_EVENT_AI_LISTENING", "Listening...") 120
    if (-not $listening) {
        Add-Result $name "FAIL" "LISTENING marker not observed"
        return
    }

    Reset-SerialOffset
    $timeout = Wait-SerialAny @("AI no speech timeout: deactivate session", "APP_EVENT_AI_DONE") 45
    if ($timeout) {
        Add-Result $name "PASS" "found timeout marker: $timeout"
    } else {
        Add-Result $name "FAIL" "no-speech timeout marker not observed"
    }
}

function Invoke-ManualNoiseGuard {
    $name = "noise_guard"
    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Wait-OperatorCue "请不要说话，敲键盘或制造非人声噪声 8 秒"
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would check no valid speech turn is submitted"
        return
    }

    Start-Sleep -Seconds 8
    $text = Get-NewSerialText
    if ($text.Contains("APP_EVENT_AI_THINKING") -or $text.Contains("audio turn done")) {
        Add-Result $name "FAIL" "noise produced an uploaded turn"
    } elseif ($text.Contains("APP_EVENT_AI_SPEECH_START")) {
        Add-Result $name "WARN" "noise triggered speech start but no uploaded turn was observed"
    } else {
        Add-Result $name "PASS" "no valid speech turn observed"
    }
}

function Invoke-StopControl {
    $name = "stop_control"
    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Play-Wav "audio_control1.wav"
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would verify strict stop text: 停下"
        return
    }

    $ok = Wait-SerialAll @("APP_EVENT_AI_THINKING", "audio turn done", "APP_EVENT_AI_LISTENING") 45
    $text = Get-NewSerialText
    if (-not $ok) {
        Add-Result $name "FAIL" "timeout waiting for stop turn_done/listening"
    } elseif ($text.Contains("audio reply chunk=")) {
        Add-Result $name "FAIL" "stop control produced TTS audio_chunk"
    } else {
        Add-Result $name "PASS" "strict stop text handled without TTS"
    }
}

function Invoke-NoiseStep([string]$Name, [string]$Wav) {
    Write-RunLog "SCENARIO START $Name"
    Reset-SerialOffset
    Play-Wav $Wav
    if ($DryRun) {
        Add-Result $Name "DRYRUN" "would check no valid speech turn is submitted"
        return
    }

    Start-Sleep -Seconds 8
    $text = Get-NewSerialText
    if ($text.Contains("APP_EVENT_AI_THINKING") -or $text.Contains("record turn")) {
        Add-Result $Name "FAIL" "noise produced an uploaded turn"
    } elseif ($text.Contains("APP_EVENT_AI_SPEECH_START")) {
        Add-Result $Name "WARN" "noise triggered speech start but no uploaded turn was observed"
    } else {
        Add-Result $Name "PASS" "no valid speech turn observed"
    }
}

function Invoke-ThinkingInterrupt {
    $name = "thinking_interrupt"
    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Play-Wav "audio_long_story.wav"
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would play audio_interrupt1.wav during THINKING"
        return
    }

    $thinking = Wait-SerialAny @("APP_EVENT_AI_THINKING", "message=`"Thinking...`"") 30
    if (-not $thinking) {
        Add-Result $name "FAIL" "THINKING marker not observed before interrupt"
        return
    }

    Reset-SerialOffset
    Play-Wav "audio_interrupt1.wav"
    $found = Wait-SerialAny @("APP_EVENT_AI_INTERRUPT", "APP_EVENT_AI_SPEECH_START", "drop stale audio_chunk", "audio turn done") 90
    if ($found) {
        Add-Result $name "PASS" "found serial marker after interrupt: $found"
    } else {
        Add-Result $name "FAIL" "no interrupt/new-turn marker observed"
    }
}

function Invoke-SpeakingBargeIn {
    $name = "speaking_barge_in"
    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Play-Wav "audio_t3.wav"
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would play audio_interrupt2.wav during SPEAKING"
        return
    }

    $speaking = Wait-SerialAny @("APP_EVENT_AI_SPEAKING", "Speaking...") 60
    if (-not $speaking) {
        Add-Result $name "FAIL" "SPEAKING marker not observed before barge-in"
        return
    }

    Reset-SerialOffset
    Play-Wav "audio_interrupt2.wav"
    $found = Wait-SerialAny @("APP_EVENT_AI_INTERRUPT", "APP_EVENT_AI_SPEECH_START", "drop stale audio_chunk") 20
    if ($found) {
        Add-Result $name "PASS" "barge-in marker observed: $found"
    } else {
        Add-Result $name "WARN" "barge-in was not observed; playback guard may have suppressed it"
    }
}

function Invoke-NoSpeechTimeout {
    $name = "no_speech_timeout"
    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Play-Wav "audio_t1.wav" $WakePlaybackGainDb
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would wait for no-speech timeout after LISTENING"
        return
    }

    $listening = Wait-SerialAny @("APP_EVENT_AI_LISTENING", "Listening...") 75
    if (-not $listening) {
        Add-Result $name "FAIL" "LISTENING marker not observed"
        return
    }

    Reset-SerialOffset
    $timeout = Wait-SerialAny @("AI no speech timeout: deactivate session", "APP_EVENT_AI_DONE") 35
    if ($timeout) {
        Add-Result $name "PASS" "found timeout marker: $timeout"
    } else {
        Add-Result $name "FAIL" "no-speech timeout marker not observed"
    }
}

function Start-CloudNew {
    if ($SkipCloudStart -or $DryRun) {
        Write-RunLog "SKIP cloud_new start"
        return
    }

    $startScript = Join-Path $ScriptDir "start_cloud_new_windows.ps1"
    Write-RunLog "START cloud_new port=$CloudPort runtime=$CloudRuntimeDir"
    try {
        & $startScript -WslDistro $WslDistro -Port $CloudPort -RuntimeDir $CloudRuntimeDir -ReadyTimeoutSec $ReadyTimeoutSec 2>&1 |
            Tee-Object -FilePath (Join-Path $RuntimeDir "cloud_start.log") | Out-Null
        $script:CloudStartedByScript = $true
    } catch {
        if (Test-TcpPort "127.0.0.1" $CloudPort 1000) {
            Write-RunLog "WARN cloud_new start failed but local port is reachable: $($_.Exception.Message)"
        } else {
            throw
        }
    }
}

function Stop-CloudNew {
    $stopScript = Join-Path $ScriptDir "stop_cloud_new_windows.ps1"
    Write-RunLog "STOP cloud_new"
    & $stopScript -WslDistro $WslDistro -Port $CloudPort -RuntimeDir $CloudRuntimeDir 2>&1 |
        Tee-Object -FilePath (Join-Path $RuntimeDir "cloud_stop.log") | Out-Null
}

function Start-SerialMonitor {
    if ($DryRun) {
        Write-RunLog "SKIP serial monitor start"
        return
    }
    if (-not (Test-Path $EspIdfProfile)) {
        throw "ESP-IDF PowerShell profile not found: $EspIdfProfile"
    }

    $command = ". '$EspIdfProfile'; idf.py -p '$Port' monitor"
    Write-RunLog "START serial monitor port=$Port"
    $script:MonitorProcess = Start-Process `
        -FilePath "powershell.exe" `
        -ArgumentList @("-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", $command) `
        -RedirectStandardOutput $SerialLog `
        -RedirectStandardError $SerialErrLog `
        -WindowStyle Hidden `
        -PassThru
    Start-Sleep -Seconds 1
    $script:SerialLineOffset = 0
}

function Wait-DeviceReady {
    if ($DryRun) {
        return
    }

    Write-RunLog "WAIT device ready markers"
    if ($Manual) {
        $ready = Wait-SerialAll @(
            "ai_service: AIService init",
            "sr_service: SR service started",
            "net_service: connected to"
        ) 20
        if (-not $ready) {
            Write-RunLog "WARN device ready markers not seen in current serial window; assuming already booted"
        }
        Reset-SerialOffset
        return
    }

    $ready = Wait-SerialAll @(
        "ai_service: AIService init",
        "sr_service: SR service started",
        "net_service: connected to"
    ) 150
    if (-not $ready) {
        throw "device did not reach AI/SR/network ready state before playback"
    }
    Start-Sleep -Seconds 3
    Reset-SerialOffset
}

function Stop-SerialMonitor {
    if ($null -eq $script:MonitorProcess) {
        return
    }
    if (-not $script:MonitorProcess.HasExited) {
        Write-RunLog "STOP serial monitor pid=$($script:MonitorProcess.Id)"
        & taskkill.exe /PID $script:MonitorProcess.Id /T /F | Out-Null
    }
}

function Invoke-DisconnectScenario {
    $name = "disconnect_error"
    if (-not $IncludeDisconnect) {
        Add-Result $name "SKIP" "use -IncludeDisconnect to stop/restart cloud_new during THINKING"
        return
    }
    if (-not $script:CloudStartedByScript) {
        Add-Result $name "WARN" "cloud_new was not started by this script; skipping destructive disconnect scenario"
        return
    }

    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Play-Wav "audio_t1.wav"
    $listening = Wait-SerialAny @("APP_EVENT_AI_LISTENING", "Listening...") 75
    if (-not $listening) {
        Add-Result $name "FAIL" "LISTENING marker not observed before disconnect scenario"
        return
    }

    Reset-SerialOffset
    Play-Wav "audio_long_story.wav"
    $thinking = Wait-SerialAny @("APP_EVENT_AI_THINKING", "message=`"Thinking...`"") 30
    if (-not $thinking) {
        Add-Result $name "FAIL" "THINKING marker not observed before stopping cloud_new"
        return
    }

    Reset-SerialOffset
    Stop-CloudNew
    $errorMarker = Wait-SerialAny @("Disconnected", "AI Error", "APP_EVENT_AI_ERROR") 60
    if ($errorMarker) {
        Add-Result $name "PASS" "found disconnect/error marker: $errorMarker"
    } else {
        Add-Result $name "FAIL" "no disconnect/error marker observed"
    }

    Start-CloudNew
}

function Invoke-ManualDisconnectRecovery {
    $name = "disconnect_recovery"
    if (-not $IncludeDisconnect) {
        Add-Result $name "SKIP" "use -IncludeDisconnect to stop/restart cloud_new during THINKING"
        return
    }
    if (-not $script:CloudStartedByScript) {
        Add-Result $name "WARN" "cloud_new was not started by this script; skipping destructive disconnect scenario"
        return
    }

    Write-RunLog "SCENARIO START $name"
    Reset-SerialOffset
    Wait-OperatorCue "请说：请用三句话讲一个小故事"
    if ($DryRun) {
        Add-Result $name "DRYRUN" "would stop cloud_new during THINKING"
        return
    }

    $thinking = Wait-SerialAny @("APP_EVENT_AI_THINKING", "message=`"Thinking...`"") 45
    if (-not $thinking) {
        Add-Result $name "FAIL" "THINKING marker not observed before stopping cloud_new"
        return
    }

    Reset-SerialOffset
    Stop-CloudNew
    $errorMarker = Wait-SerialAny @("Disconnected", "AI Error", "APP_EVENT_AI_ERROR") 60
    if ($errorMarker) {
        Add-Result $name "PASS" "found disconnect/error marker: $errorMarker"
    } else {
        Add-Result $name "FAIL" "no disconnect/error marker observed"
    }

    Start-CloudNew
}

function Invoke-Smoke {
    Invoke-WakeGreeting
    Invoke-VoiceTurnStep "single_turn" "audio_t2.wav" 90

    Invoke-VoiceTurnStep "multi_turn_weather_1" "audio_weather1.wav" 90
    Invoke-VoiceTurnStep "multi_turn_weather_2" "audio_weather2.wav" 90
    Invoke-VoiceTurnStep "multi_turn_weather_3" "audio_weather3.wav" 90

    Invoke-VoiceTurnStep "long_reply_chunking" "audio_long_story.wav" 120
    Invoke-ThinkingInterrupt
    Invoke-SpeakingBargeIn

    Invoke-StopControl

    Invoke-NoiseStep "noise_keyboard" "audio_noise_keyboard.wav"
    Invoke-NoiseStep "noise_brownian" "audio_brownian_noise.wav"

    Invoke-SerialSequenceStep "end_session" "audio_control7.wav" @("remote session ended", "APP_EVENT_AI_DONE") 60
    Invoke-NoSpeechTimeout
    Invoke-DisconnectScenario
}

function Invoke-ManualSelectedScenario {
    switch ($Scenario) {
        "wake_greeting" { Invoke-ManualWakeGreeting; break }
        "single_turn" { Invoke-ManualVoiceTurnStep "single_turn" "咋们明天去哪里玩啊" 120; break }
        "multi_turn_weather" { Invoke-ManualMultiTurnWeather; break }
        "long_reply_chunking" { Invoke-ManualVoiceTurnStep "long_reply_chunking" "请用三句话讲一个小故事" 150; break }
        "thinking_interrupt" { Invoke-ManualThinkingInterrupt; break }
        "speaking_barge_in" { Invoke-ManualSpeakingBargeIn; break }
        "stop_control" { Invoke-ManualStopControl; break }
        "end_session" { Invoke-ManualEndSession; break }
        "no_speech_timeout" { Invoke-ManualNoSpeechTimeout; break }
        "noise_guard" { Invoke-ManualNoiseGuard; break }
        "disconnect_recovery" { Invoke-ManualDisconnectRecovery; break }
        "all" {
            Invoke-ManualWakeGreeting
            Invoke-ManualVoiceTurnStep "single_turn" "咋们明天去哪里玩啊" 120
            Invoke-ManualMultiTurnWeather
            Invoke-ManualVoiceTurnStep "long_reply_chunking" "请用三句话讲一个小故事" 150
            Invoke-ManualThinkingInterrupt
            Invoke-ManualSpeakingBargeIn
            Invoke-ManualStopControl
            Invoke-ManualNoiseGuard
            Invoke-ManualEndSession
            Invoke-ManualNoSpeechTimeout
            Invoke-ManualDisconnectRecovery
            break
        }
    }
}

function Invoke-AutoSelectedScenario {
    if ($Scenario -eq "all") {
        Invoke-Smoke
        return
    }

    switch ($Scenario) {
        "wake_greeting" { Invoke-WakeGreeting; break }
        "single_turn" { Invoke-VoiceTurnStep "single_turn" "audio_t2.wav" 90; break }
        "multi_turn_weather" {
            Invoke-VoiceTurnStep "multi_turn_weather_1" "audio_weather1.wav" 90
            Invoke-VoiceTurnStep "multi_turn_weather_2" "audio_weather2.wav" 90
            Invoke-VoiceTurnStep "multi_turn_weather_3" "audio_weather3.wav" 90
            break
        }
        "long_reply_chunking" { Invoke-VoiceTurnStep "long_reply_chunking" "audio_long_story.wav" 120; break }
        "thinking_interrupt" { Invoke-ThinkingInterrupt; break }
        "speaking_barge_in" { Invoke-SpeakingBargeIn; break }
        "stop_control" { Invoke-StopControl; break }
        "end_session" { Invoke-SerialSequenceStep "end_session" "audio_control7.wav" @("remote session ended", "APP_EVENT_AI_DONE") 60; break }
        "no_speech_timeout" { Invoke-NoSpeechTimeout; break }
        "noise_guard" {
            Invoke-NoiseStep "noise_keyboard" "audio_noise_keyboard.wav"
            Invoke-NoiseStep "noise_brownian" "audio_brownian_noise.wav"
            break
        }
        "disconnect_recovery" { Invoke-DisconnectScenario; break }
    }
}

New-Item -ItemType Directory -Force $RuntimeDir | Out-Null
New-Item -ItemType Directory -Force $CloudRuntimeDir | Out-Null

if ($ListScenarios) {
    $ScenarioNames | ForEach-Object { Write-Host $_ }
    exit 0
}

if (-not $Manual) {
    foreach ($wav in Get-RequiredWavs) {
        Assert-WavExists $wav | Out-Null
    }
}

if ($DryRun) {
    Write-RunLog "DRYRUN runtime=$RuntimeDir wav_dir=$WavDir"
    if ($Manual) {
        Invoke-ManualSelectedScenario
    } else {
        Invoke-AutoSelectedScenario
    }
} else {
    try {
        Start-CloudNew
        Start-SerialMonitor
        Wait-DeviceReady
        if ($Manual) {
            Invoke-ManualSelectedScenario
        } else {
            Invoke-AutoSelectedScenario
        }
    } finally {
        Stop-SerialMonitor
        if ($StopCloudOnExit -and $script:CloudStartedByScript) {
            Stop-CloudNew
        }
    }
}

$summary = $script:Results | Format-Table -AutoSize | Out-String
Write-RunLog "`n$summary"

$failCount = @($script:Results | Where-Object { $_.Status -eq "FAIL" }).Count
if ($failCount -gt 0) {
    exit 1
}

exit 0
