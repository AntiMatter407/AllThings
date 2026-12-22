param([string]$Engine='F:\Unreal\UE_5.9',[string]$BinaryRoot,[switch]$Showcase)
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
    if (!(Test-Path "$dir\$ts\ue.d.ts")) {
        Copy-Item "$dir\$ts\sample-ue.d.ts" "$dir\$ts\ue.d.ts"
    }
    Add-Content "$dir\$ts\ue.d.ts" ([IO.File]::ReadAllText("$root\Scripts\ue.d.ts"))
    Add-Content "$dir\$ts\ue.d.ts" 'declare module "ue" { export class ScriptNestedComponent extends SceneComponent {} }'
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
@BS.ClassSettings({description: "Round trip base", category: "Checks", abstract: true, displayName: "Round Trip Actor", namespace: "Tests.RoundTrip", hideCategories: ["Physics"], categoryOrder: ["Network","Other"], runOnDrag: false, runInSequencer: true})
export default class BP_Base_Script extends UE.Actor implements UE.BlueprintScriptProbe {
    @BS.Override() override PrimaryActorTick = { TickInterval: 0.25, TickGroup: "TG_PostPhysics", bTickEvenWhenPaused: true };
    @BS.Override() override bReplicates = true;
    @BS.Override() override NetDormancy = "DORM_Initial";
    @BS.Override() override ReplicatedMovement = {LocationQuantizationLevel: "RoundTwoDecimals"};
    @BS.Override() override SpawnCollisionHandlingMethod = "DontSpawnIfColliding";
    @BS.RootComponent() Root = { Type: UE.SceneComponent };
    @BS.Component() Arm = {Type: UE.BoxComponent, AttachTo: this.Root, Socket: 'Mount', RelativeLocation: {X:12}, BodyInstance: {Profile: "BlockAllDynamic"}};
    @BS.Component() DisplayMesh = {Type: UE.StaticMeshComponent, AttachTo: this.Root, StaticMesh: "/Engine/BasicShapes/Cube.Cube", RelativeScale3D: {Z:2}};
    @BS.Component() SettingsNode = {Type: UE.ScriptNestedComponent, AttachTo: this.Root, Settings: {Threshold:42},
        DynamicData: {$class:"/Script/BlueprintScriptEditor.ScriptNestedComponentData", Link:{$ref:"DynamicData.Child.Child"},
            Child:{$class:"/Script/BlueprintScriptEditor.ScriptNestedComponentData",
                Child:{$class:"/Script/BlueprintScriptEditor.ScriptNestedDerivedData",Extra:71,Link:{$ref:"DynamicData"}}}}};
    @BS.Field() protected combo = 1;
    @BS.Method() protected bump(): void { this.combo++; }
    @BS.Override() override ReceiveBeginPlay(): void { super.ReceiveBeginPlay(); this.bump(); }
    @BS.Property() Speed: BS.int32 = 125;
    @BS.Property() OffsetValue: BS.Vector = {X:10,Y:25};
    @BS.Property() Scores: BS.int32[] = [1,2];
    @BS.Property() TableValue: BS.Map<BS.int32> = {left:3};
    @BS.Property() KeysValue: BS.Set<string> = ['a','b'];
    @BS.Property() IconValue: BS.SoftObject = '/Engine/EngineResources/DefaultTexture.DefaultTexture';
    @BS.Property() BoundsValue: BS.Struct<"/Script/CoreUObject.Box"> = "(Min=(X=1,Y=2,Z=3),Max=(X=4,Y=5,Z=6),IsValid=1)";
    @BS.Property() DormancyValue: BS.Enum<"/Script/Engine.ENetDormancy"> = "DORM_Initial";
    @BS.Property() TextureValue: BS.Object<"/Script/Engine.Texture"> = "/Engine/EngineResources/DefaultTexture.DefaultTexture";
    @BS.Property() ActorType: BS.Class<"/Script/Engine.Actor"> = "/Script/Engine.Pawn";
    @BS.Property({category: "Network", private: true, repNotify: "OnRep_Value", replicationCondition: "COND_OwnerOnly"}) NetworkValue: BS.int32 = 1;
    @BS.Function() OnRep_Value(): void {}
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
    @BS.Override() override PrimaryActorTick = { TickInterval: 0 };
    @BS.Override() override Speed: BS.int32 = 0;
    @BS.Override() override OffsetValue: BS.Vector = {X:0};
    @BS.Override() override Scores: BS.int32[] = [];
    @BS.Override() override TableValue: BS.Map<BS.int32> = {};
    @BS.Override() override IconValue: BS.SoftObject = null;
    @BS.Override() override Arm = {RelativeLocation:{Z:30}, BodyInstance:{Profile:"Custom",Enabled:"QueryOnly",ObjectType:"ECC_Pawn",Responses:{ECC_Visibility:"ECR_Ignore"}}};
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
        # UE creates default graphs on first import. Only their new decorators may differ.
        $exported=[IO.File]::ReadAllText("$b\Scripts\Checks\$($file.Name)")
        $handwritten=[regex]::Replace($exported,'(?ms)^([ \t]*)@BS\.GraphData\(\{\r?\n.*?^\1\}\)\r?\n','')
        $expected=[IO.File]::ReadAllText($file.FullName).Replace(
            '(Min=(X=1,Y=2,Z=3),Max=(X=4,Y=5,Z=6),IsValid=1)',
            '(Min=(X=1.000000,Y=2.000000,Z=3.000000),Max=(X=4.000000,Y=5.000000,Z=6.000000),IsValid=True)')
        if ($handwritten -cne $expected) { throw "Handwritten source mismatch $file" }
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
    foreach ($marker in '/Engine/BasicShapes/Cube.Cube','"Threshold": 42','UE.ScriptNestedComponent','DynamicData.Child.Child','"Extra": 71') {
        if (!$descriptions[0].Contains($marker)) { throw "Missing component template data: $marker" }
    }
    foreach ($marker in '"categoryOrder":["Network","Other"]','"repNotify":"OnRep_Value"','"replicationCondition":"COND_OwnerOnly"','"private":true') {
        if (!$descriptions[0].Contains($marker)) { throw "Missing variable settings: $marker" }
    }
    foreach ($marker in 'BS.Struct<"/Script/CoreUObject.Box">','BS.Enum<"/Script/Engine.ENetDormancy">','BS.Object<"/Script/Engine.Texture">','BS.Class<"/Script/Engine.Actor">') {
        if (!$descriptions[0].Contains($marker)) { throw "Missing variable type: $marker" }
    }
    foreach ($marker in 'TickInterval','TG_PostPhysics','bTickEvenWhenPaused','bReplicates','DORM_Initial','LocationQuantizationLevel','DontSpawnIfColliding','BlockAllDynamic','QueryOnly','ECC_Visibility','ECR_Ignore') {
        if (!$descriptions[0].Contains($marker)) { throw "Missing class defaults: $marker" }
    }
    foreach ($marker in 'Round trip base','"category":"Checks"','"abstract":true','"displayName":"Round Trip Actor"','"namespace":"Tests.RoundTrip"','"hideCategories":["Physics"]','"runOnDrag":false','"runInSequencer":true','UE.BlueprintScriptProbe','"X": 12','socket: "Mount"','GetHealth(amount: BS.int32)','extends BSParent','"Speed": 0','attachTo: "Arm"') {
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
    [IO.File]::WriteAllText($parentFile,$initial.Replace('X:10,Y:25','X:20,Y:50').Replace('[1,2]','[3,4,5]').Replace('TickInterval: 0.25','TickInterval: 0.5').Replace('BlockAllDynamic','NoCollision').Replace('DORM_Initial','DORM_DormantAll'))
    Invoke-Transfer $d Import
    # Export first so a second import cannot conceal stale inherited defaults.
    Invoke-Transfer $d Export -Stable
    foreach ($round in 1..3) {
        Write-Host "Round $round"
        Invoke-Transfer $d Import -Stable
        Invoke-Transfer $d Export -Stable
    }
    Write-Host 'PASS: cold reconstruction and three independent import/export rounds'

    # A parent-only import must protect attachment references in unopened child assets.
    $parentSource = [IO.File]::ReadAllText($parentFile)
    $packageSnapshot = Get-Snapshot $d Content
    try {
        [IO.File]::WriteAllText($parentFile,$parentSource.Replace('@BS.Component() Arm =','@BS.Component({renameFrom: "Arm"}) RenamedArm ='))
        & "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$d\AllThings.uproject" -run=ApplyBlueprintScript '-Asset=/Game/Checks/BP_Base' -Apply -nullrhi -nop4 -unattended -nosound -culture=en | Out-Null
        if (!$LASTEXITCODE -or !(Select-String -Path "$d\Saved\Logs\AllThings.log" -Pattern 'Cannot verify unloaded Blueprint reference') -or
            $packageSnapshot -cne (Get-Snapshot $d Content)) { throw 'Parent component rename did not protect unloaded references' }
        Write-Host 'PASS: component rename protected unloaded Blueprint references'
    } finally {
        [IO.File]::WriteAllText($parentFile,$parentSource)
    }

    # Simulate a script authored before the class settings decorator existed.
    $original=[IO.File]::ReadAllText($parentFile)
    $legacy=$original -replace '(?m)^@BS\.ClassSettings\(.*\)\r?\n',''
    if ($legacy -ceq $original) { throw 'Missing class settings fixture' }
    [IO.File]::WriteAllText($parentFile,$legacy)
    $argsUE=@("$d\AllThings.uproject",'-run=ApplyBlueprintScript','-Asset=/Game/Checks/BP_Base','-nullrhi','-nop4','-unattended','-nosound','-culture=en')
    $before=Get-Snapshot $d '*'
    & "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" @argsUE -Export | Out-Null
    if ($LASTEXITCODE -or $before -cne (Get-Snapshot $d '*')) { throw 'Migration preview changed files' }
    $oldHash=(Get-FileHash $parentFile).Hash
    $assets=Get-Snapshot $d Content
    & "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" @argsUE -Export -Apply | Out-Null
    if ($LASTEXITCODE -or $assets -cne (Get-Snapshot $d Content)) { throw 'Migration changed assets' }
    $backups=Get-ChildItem "$d\Saved\BlueprintScript\Backups" -Recurse -Filter BP_Base_Script.ts
    if (!($backups | Where-Object { (Get-FileHash $_.FullName).Hash -eq $oldHash })) { throw 'Missing exact migration backup' }
    $updated=[IO.File]::ReadAllText($parentFile)
    if (!$updated.Contains('Round Trip Actor') -or ($updated -replace '(?m)^@BS\.ClassSettings\(.*\)\r?\n','') -cne $legacy) {
        throw 'Migration did not preserve handwritten code'
    }
    Invoke-Transfer $d Import -Stable
    Write-Host 'PASS: class migration preview, backup, handwritten source and stable reimport'
    try {
        [IO.File]::WriteAllText($parentFile,$updated.Replace('this.combo++;','this.combo = "wrong";'))
        & "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" @argsUE -Apply | Out-Null
        if (!$LASTEXITCODE -or !(Select-String -Path "$d\Saved\Logs\AllThings.log" -Pattern 'TS2322') -or
            $assets -cne (Get-Snapshot $d Content)) { throw 'Invalid method was not rejected before asset save' }
        Write-Host 'PASS: offline class type error protected disk assets'
    } finally {
        [IO.File]::WriteAllText($parentFile,$updated)
    }
}
if ($Showcase) {
    $dir=New-TestProject Showcase
    Copy-Item "$root\Scripts\BlueprintScriptExamples" "$dir\Scripts" -Recurse
    $editor="$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
    $common=@("$dir\AllThings.uproject",'-unattended','-nop4','-nosound','-culture=en')
    & $editor @common -nullrhi -run=ApplyBlueprintScript -Apply -CreateMissing '-Script=Scripts/BlueprintScriptExamples' | Out-Null
    if ($LASTEXITCODE) { throw "Showcase import failed in $dir" }
    foreach ($asset in 'BP_ActorFeatureShowcase','BP_ActorFeatureChild') {
        if (!(Test-Path "$dir\Content\BlueprintScriptExamples\$asset.uasset")) { throw "Missing $asset" }
    }
    & $editor @common -RenderOffscreen '-ExecCmds=Automation RunTests BlueprintScript.ShowcaseBehavior;Quit' '-TestExit=Automation Test Queue Empty' | Out-Null
    if ($LASTEXITCODE -or !(Select-String -Path "$dir\Saved\Logs\AllThings.log" -SimpleMatch 'Result={Success} Name={ShowcaseBehavior}')) {
        throw "ShowcaseBehavior failed in $dir"
    }
    Write-Host 'PASS: cold-rebuilt parent and child ShowcaseBehavior'
} else {
    Test-BlueprintRoundTrip
}
