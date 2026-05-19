[CmdletBinding()]
param(
    [string]$Port = "COM6",
    [int]$CloudPort = 8765,
    [switch]$SkipCloudStart,
    [switch]$StopCloudOnExit,
    [switch]$NoReadHost
)

$Runner = Join-Path (Split-Path -Parent $PSScriptRoot) "run_app_ai_scenario_smoke.ps1"
& $Runner -Manual -Scenario thinking_interrupt -Port $Port -CloudPort $CloudPort -SkipCloudStart:$SkipCloudStart -StopCloudOnExit:$StopCloudOnExit -NoReadHost:$NoReadHost
exit $LASTEXITCODE
