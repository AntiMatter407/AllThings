[CmdletBinding()]
param(
    [Parameter(Mandatory,ParameterSetName='Asset',Position=0)][string]$Asset,
    [Parameter(Mandatory,ParameterSetName='Directory')][string]$Directory,
    [switch]$CreateMissing,
    [switch]$Apply,
    [string]$EngineRoot = 'F:\Unreal\UE_5.9'
)
$ErrorActionPreference = 'Stop'
$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\AllThings.uproject')).Path
$editor = (Resolve-Path -LiteralPath (Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe')).Path
$batch = $PSCmdlet.ParameterSetName -eq 'Directory'
$target = if ($batch) { $Directory } else { $Asset }
if ($target -notmatch '^/Game(/|$)') {
    $item = Get-Item -LiteralPath $target
    $root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\Content')).Path
    if ($item.PSIsContainer -ne $batch -or (!$batch -and $item.Extension -ne '.uasset') -or
        ($item.FullName -ne $root -and !$item.FullName.StartsWith($root + '\',[StringComparison]::OrdinalIgnoreCase))) {
        throw 'Expected a .uasset or directory under project Content.'
    }
    $target = '/Game' + $item.FullName.Substring($root.Length).Replace('\','/')
    if (!$batch) { $target = $target.Substring(0,$target.Length - 7) }
}
$target = $target.TrimEnd('/')
if ($target -cnotmatch '^/Game(/[\p{L}\p{N}_-]+)*$' -or (!$batch -and $target -eq '/Game')) {
    throw 'Invalid /Game package or folder.'
}
$selector = if ($batch) { "-Folder=$target" } else { "-Asset=$target" }
$options = @($project,'-run=ApplyBlueprintScript','-Export',$selector,'-unattended','-nop4','-nullrhi','-nosound','-culture=en')
if ($CreateMissing) { $options += '-CreateMissing' }
& $editor @options
if ($LASTEXITCODE -ne 0) { throw 'Export preview failed. No scripts written.' }
if ($Apply) {
    & $editor @options '-Apply'
    if ($LASTEXITCODE -ne 0) { throw 'Export failed. Check the log for saved scripts and backups.' }
}
