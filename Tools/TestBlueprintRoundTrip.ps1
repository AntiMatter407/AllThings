param([string]$Engine='F:\Unreal\UE_5.9',[string]$BinaryRoot)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
if (!$BinaryRoot) { $BinaryRoot=$root }
$base=Join-Path $root ("Saved\RoundTrip\"+[guid]::NewGuid().ToString('N'))
Write-Host $base
function New-TestProject($stage) {
    $dir="$base\$stage"
    $ts='Plugins\BlueprintScript\Tools\TypeScript'
    foreach ($part in 'Content\Checks','Scripts\Checks',$ts) {
        New-Item -ItemType Directory -Path "$dir\$part" -Force | Out-Null
    }
    Copy-Item "$root\AllThings.uproject","$root\Config" $dir -Recurse
    foreach ($part in '','Plugins\BlueprintScript','Plugins\Puerts') {
        $bin="$dir\$part\Binaries\Win64"
        New-Item -ItemType Directory -Path $bin -Force | Out-Null
        Copy-Item "$BinaryRoot\$part\Binaries\Win64\*.dll","$BinaryRoot\$part\Binaries\Win64\*.modules" $bin
        if ($part) { Copy-Item "$root\$part\*.uplugin" "$dir\$part" }
    }
    Copy-Item "$root\$ts\*.cjs","$root\$ts\*.json","$root\$ts\*.ts" "$dir\$ts"
    Copy-Item "$root\$ts\node_modules\typescript" "$dir\$ts\node_modules\typescript" -Recurse
    return $dir
}
function Get-Snapshot($dir,$part) {
    $rows=foreach ($folder in 'Content','Scripts') {
        if ($folder -notlike $part) { continue }
        Get-ChildItem "$dir\$folder\Checks" -File -Recurse | Sort-Object FullName | ForEach-Object {
            $_.FullName+' '+$_.LastWriteTimeUtc.Ticks+' '+(Get-FileHash $_.FullName).Hash
        }
    }
    return ($rows -join '|')
}
function Invoke-Transfer($dir,$direction,[switch]$Stable) {
    $options=@("$dir\AllThings.uproject",'-run=ApplyBlueprintScript','-Apply','-CreateMissing','-nullrhi','-nop4','-unattended','-nosound','-culture=en')
    if ($direction -eq 'Export') { $options+='-Export','-Folder=/Game/Checks'; $source='Content'; $target='Scripts' }
    else { $options+='-Script=Scripts/Checks'; $source='Scripts'; $target='Content' }
    if ($Stable) { $source='*' }
    $before=Get-Snapshot $dir $source
    & "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" @options | Out-Null
    $code=$LASTEXITCODE
    $log=Get-Content "$dir\Saved\Logs\AllThings.log"
    $log | Select-String 'BlueprintScript: (NO CHANGE|CREATED|SAVED)|Error:' | ForEach-Object { Write-Host $_ }
    if ($code -or !$before -or $before -cne (Get-Snapshot $dir $source)) { throw "$direction failed or rewrote protected files in $dir" }
    if (@(Get-ChildItem "$dir\$target\Checks" -File).Count -ne 4) { throw "Missing $target outputs" }
    if ($Stable -and @($log -match 'BlueprintScript: NO CHANGE').Count -ne 4) { throw 'Expected four unchanged targets' }
}
function Test-BlueprintRoundTrip {
    $a=New-TestProject Seed
    @'
import * as UE from "ue";
import { BS } from "blueprintscript";
@BS.Blueprint()
export default class BP_Base_Script extends UE.Actor implements UE.BlueprintScriptProbe {
    @BS.RootComponent() Root = { Type: UE.SceneComponent };
    @BS.Component() Arm = {Type: UE.BoxComponent, AttachTo: this.Root, Socket: 'Mount', RelativeLocation: {X:12}};
    @BS.Field() protected combo = 1;
    @BS.Method() protected bump(): void { this.combo++; }
    @BS.Override() override ReceiveBeginPlay(): void { super.ReceiveBeginPlay(); this.bump(); }
    @BS.Property() Speed: BS.int32 = 125;
    @BS.Property() OffsetValue: BS.Vector = {X:10,Y:25};
    @BS.Property() Scores: BS.int32[] = [1,2];
    @BS.Property() TableValue: BS.Map<BS.int32> = {left:3};
    @BS.Property() KeysValue: BS.Set<string> = ['a','b'];
    @BS.Property() IconValue: BS.SoftObject = '/Engine/EngineResources/DefaultTexture.DefaultTexture';
    // Preserve this handwritten implementation.
    @BS.Function({category:'Health'}) GetHealth(amount: BS.int32): BS.int32 { return amount; }
}
'@ | Set-Content "$a\Scripts\Checks\BP_Base_Script.ts" -Encoding ascii
    @'
import * as UE from "ue";
import { BS } from "blueprintscript";
import BSParent from "./BP_Base_Script";
@BS.Blueprint()
export default class BP_Child_Script extends BSParent {
    @BS.Override() override Speed: BS.int32 = 0;
    @BS.Override() override OffsetValue: BS.Vector = {X:0};
    @BS.Override() override Scores: BS.int32[] = [];
    @BS.Override() override TableValue: BS.Map<BS.int32> = {};
    @BS.Override() override IconValue: BS.SoftObject = null;
    @BS.Override() override Arm = {RelativeLocation:{Z:30}};
    @BS.Component() Probe = { Type: UE.SceneComponent, AttachTo: this.Arm };
    @BS.Method() protected tickCombo(): void { this.bump(); }
    @BS.Property() EnabledLocal: boolean = true;
}
'@ | Set-Content "$a\Scripts\Checks\BP_Child_Script.ts" -Encoding ascii
    foreach ($name in 'Grand','Sibling') {
        $parent=if ($name -eq 'Grand') { 'Child' } else { 'Base' }
        @"
import * as UE from "ue";
import { BS } from "blueprintscript";
import BSParent from "./BP_$($parent)_Script";
@BS.Blueprint()
export default class BP_$($name)_Script extends BSParent {
}
"@ | Set-Content "$a\Scripts\Checks\BP_$($name)_Script.ts" -Encoding ascii
    }
    # Here strings inherit the checkout line endings. Use uniform CRLF even on LF checkouts.
    foreach ($file in Get-ChildItem "$a\Scripts\Checks\*.ts") {
        $text = [IO.File]::ReadAllText($file.FullName) -replace '\r?\n', [Environment]::NewLine
        [IO.File]::WriteAllText($file.FullName,$text)
    }
    Invoke-Transfer $a Import
    $b=New-TestProject FromAssets
    Copy-Item "$a\Content\Checks\*.uasset" "$b\Content\Checks"
    Invoke-Transfer $b Export
    foreach ($file in Get-ChildItem "$a\Scripts\Checks\*.ts") {
        if ((Get-FileHash $file.FullName).Hash -ne (Get-FileHash "$b\Scripts\Checks\$($file.Name)").Hash) { throw "Handwritten source mismatch $file" }
    }
    $c=New-TestProject FromScripts
    Copy-Item "$b\Scripts\Checks\*.ts" "$c\Scripts\Checks"
    Invoke-Transfer $c Import
    # Compare reflection independently of the embedded source.
    $descriptions=foreach ($project in $a,$c) {
        $log=Get-Content "$project\Saved\Logs\AllThings.log" -Raw
        $blocks=[regex]::Matches($log,'(?ms)^After:\r?\n(.*?^\}\r?$)')
        if ($blocks.Count -ne 4) { throw "Expected four canonical descriptions in $project" }
        $blocks.Value -join '|'
    }
    if ($descriptions[0] -cne $descriptions[1]) { throw 'Rebuilt Blueprint descriptions differ' }
    foreach ($marker in 'UE.BlueprintScriptProbe','"X": 12','socket: "Mount"','GetHealth(amount: BS.int32)','extends BSParent','"Speed": 0','attachTo: "Arm"') {
        if (!$descriptions[0].Contains($marker)) { throw "Missing reflection: $marker" }
    }
    $d=New-TestProject Verify
    Copy-Item "$c\Content\Checks\*.uasset" "$d\Content\Checks"
    Invoke-Transfer $d Export
    foreach ($file in Get-ChildItem "$b\Scripts\Checks\*.ts") {
        if ((Get-FileHash $file.FullName).Hash -ne (Get-FileHash "$d\Scripts\Checks\$($file.Name)").Hash) { throw "Canonical mismatch $file" }
    }
    $parentFile="$d\Scripts\Checks\BP_Base_Script.ts"
    $initial=[IO.File]::ReadAllText($parentFile)
    [IO.File]::WriteAllText($parentFile,$initial.Replace('X:10,Y:25','X:20,Y:50').Replace('[1,2]','[3,4,5]'))
    Invoke-Transfer $d Import
    # Export first so a second import cannot conceal stale inherited defaults.
    Invoke-Transfer $d Export -Stable
    foreach ($round in 1..3) {
        Write-Host "Round $round"
        Invoke-Transfer $d Import -Stable
        Invoke-Transfer $d Export -Stable
    }
    Write-Host 'PASS: cold reconstruction and three independent import/export rounds'
}
Test-BlueprintRoundTrip
