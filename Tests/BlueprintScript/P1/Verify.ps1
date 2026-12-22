# Run from a PowerShell session with the UE editor closed.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $EngineRoot,
    [Parameter(Mandatory)][string] $Project,
    [switch] $Packaged
)

$ErrorActionPreference = 'Stop'
$Project = (Resolve-Path -LiteralPath $Project).Path
$Root = Split-Path -Parent $Project
$Name = [IO.Path]::GetFileNameWithoutExtension($Project)
$Engine = Join-Path (Resolve-Path -LiteralPath $EngineRoot).Path 'Engine'
$Editor = Join-Path $Engine 'Binaries/Win64/UnrealEditor-Cmd.exe'
$Stage = Join-Path $Root 'Saved/P1Stage'

function Invoke-BlueprintScriptProbe {
    param([string]$Executable, [string[]]$PrefixArgs, [string]$Case, [string]$Report)
    $Directory = Join-Path $Root "Saved/Automation/$Report"
    $StartTime = [DateTime]::UtcNow
    # Out-Host keeps PowerShell waiting for the GUI-subsystem game executable.
    & $Executable @PrefixArgs -unattended -nop4 -nosplash -nosound -NullRHI -culture=en `
        "-ExecCmds=Automation RunTests $Case;Quit" '-TestExit=Automation Test Queue Empty' `
        "-ReportExportPath=$Directory" | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "$Case exited with $LASTEXITCODE" }
    $Index = Get-Item -LiteralPath (Join-Path $Directory 'index.json')
    if ($Index.LastWriteTimeUtc -lt $StartTime) { throw "Stale report for $Case" }
    $Results = Get-Content -LiteralPath $Index.FullName -Raw | ConvertFrom-Json
    $Passed = @($Results.tests | Where-Object { $_.fullTestPath -eq $Case -and $_.state -eq 'Success' })
    if ($Passed.Count -ne 1 -or $Results.failed -or $Results.notRun) { throw "$Case did not pass" }
    Write-Output "$Case passed ($Directory)"
}

& (Join-Path $Engine 'Build/BatchFiles/Build.bat') "${Name}Editor" Win64 Development "-Project=$Project" -WaitMutex -NoHotReloadFromIDE
if ($LASTEXITCODE -ne 0) { throw 'Editor build failed' }
Invoke-BlueprintScriptProbe $Editor @($Project) 'BlueprintScript.Fixture.Create' 'BlueprintScriptFixture'
Invoke-BlueprintScriptProbe $Editor @($Project) 'BlueprintScript.P1.PIE' 'BlueprintScriptPIE'
if ($Packaged) {
    & (Join-Path $Engine 'Build/BatchFiles/RunUAT.bat') BuildCookRun "-project=$Project" -noP4 -unattended `
        -platform=Win64 -clientconfig=Development -build -skipbuildeditor -cook -map=/Engine/Maps/Entry `
        "-CookDir=$Root/Content/BlueprintScriptTests" -stage -pak -package "-stagingdirectory=$Stage" -NoCompileEditor -nocompileuat
    if ($LASTEXITCODE -ne 0) { throw 'Packaging failed' }
    # UE stages no HTML report template for game builds. Add it only to the test copy.
    $Templates = Join-Path $Stage 'Windows/Engine/Content/Automation'
    New-Item -ItemType Directory -Force -Path $Templates | Out-Null
    Copy-Item -LiteralPath (Join-Path $Engine 'Content/Automation/Report-Template.html') -Destination $Templates
    $Game = Join-Path $Stage "Windows/$Name/Binaries/Win64/$Name.exe"
    Invoke-BlueprintScriptProbe $Game @('/Engine/Maps/Entry') 'BlueprintScript.P1.Game' 'BlueprintScriptGame'
}
