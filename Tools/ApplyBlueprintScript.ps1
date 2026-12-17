[CmdletBinding()]
param(
    [Parameter(Mandatory,ParameterSetName='Asset')][ValidatePattern('^/Game/[\p{L}\p{N}_/]+$')][string]$Asset,
    [Parameter(Mandatory,ParameterSetName='Script',Position=0)][Alias('Path','Directory')][string]$Script,
    [switch]$CreateMissing,
    [switch]$Apply,
    [string]$EngineRoot = 'F:\Unreal\UE_5.9'
)
$ErrorActionPreference = 'Stop'
$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\AllThings.uproject')).Path
$editor = (Resolve-Path -LiteralPath (Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe')).Path
if ($Apply) {
    $running = Get-CimInstance Win32_Process -Filter "Name='UnrealEditor.exe' OR Name='UnrealEditor-Cmd.exe'"
    foreach ($process in $running) {
        if (!$process.CommandLine -or $process.CommandLine.Replace('/','\').IndexOf($project,[StringComparison]::OrdinalIgnoreCase) -ge 0) {
            throw "Close this project's editor before applying changes ($project)."
        }
    }
}
$target = if ($Script) { "-Script=$((Resolve-Path -LiteralPath $Script).Path)" } else { "-Asset=$Asset" }
$options = @($project, '-run=ApplyBlueprintScript', $target, '-unattended', '-nop4', '-nullrhi', '-nosound', '-culture=en')
if ($CreateMissing -or !$Script -or (Test-Path -LiteralPath $Script -PathType Leaf)) { $options += '-CreateMissing' }
if ($Apply) {
    & $editor @options
    if ($LASTEXITCODE -ne 0) { throw "Preflight failed. No assets written." }
}
if ($Apply) { $options += '-Apply' }
& $editor @options
if ($LASTEXITCODE -ne 0) { throw "Blueprint import failed ($LASTEXITCODE)." }
