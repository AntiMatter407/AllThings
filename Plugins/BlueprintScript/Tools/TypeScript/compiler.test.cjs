const test = require("node:test");
const { sync, declaration } = require("./variables.cjs");
const assert = require("node:assert/strict");

test("draft type diagnostics use memory and emit nothing",()=>{
    const current="@BS.Blueprint() class T extends UE.Actor {\n";
    const check=body=>sync({current,desired:current+body+"}",load:true,checkDraft:"NoDiskSource.ts"});
    assert.throws(()=>check('@BS.Field() Count: number = "invalid";'),/TS2322/);
    assert.throws(()=>check('@BS.Method() wrong(): number { return "invalid"; }'),/TS2322/);
    assert.doesNotThrow(()=>check("@BS.Field() Count: number = 1;"));
    assert.throws(()=>check("@BS.Override() Missing(): void {}"),/Override target missing/);
    assert.throws(()=>check("@BS.Override() ReceiveBeginPlay(): number {return 1;}"),/Override signature mismatch/);
    assert.doesNotThrow(()=>check("@BS.Override() ReceiveBeginPlay(): void {super.ReceiveBeginPlay();}"));
});

test("reflection access differentiates default values, reads and writes",()=>{
    const current="@BS.Blueprint() class T extends UE.Actor {\n";
    const check=body=>sync({current,desired:current+body+"}",load:true,checkDraft:"Reflected.ts",
        propertyAccess:{InitialLifeSpan:"read",bCanBeDamaged:"write",Hidden:"hidden"},
        allowedOverrides:["ReceiveBeginPlay"]});
    assert.doesNotThrow(()=>check("@BS.Method() ok(){this.bCanBeDamaged = this.InitialLifeSpan > 0;}"));
    assert.throws(()=>check("@BS.Method() bad(){this['InitialLifeSpan'] += 1;}"),/does not allow writing/);
    assert.throws(()=>check("@BS.Method() bad(){return this.Hidden;}"),/does not allow reading/);
    assert.throws(()=>check("@BS.Override() Fake(){}"),/not overridable/);
    assert.doesNotThrow(()=>check("@BS.Override() override InitialLifeSpan: number = 10;"));
    assert.throws(()=>check("@BS.Property({readOnly:true}) Count: BS.int32 = 1; @BS.Method() bad(){this.Count++;}"),/does not allow writing/);
    assert.doesNotThrow(()=>check("@BS.Property({readOnly:true}) Count: BS.int32 = 1; @BS.Method() ok(){return this.Count;}"));
    assert.doesNotThrow(()=>check("@BS.Property({private:true}) Count: BS.int32 = 1; @BS.Method() ok(){this.Count++;}"));
});

test("class settings and heritage patch preserve handwritten code",()=>{
    const current='@BS.Blueprint()\n@BS.ClassSettings({category:"Combat",abstract:true})\nclass Demo extends UE.Pawn implements UE.Probe {\n';
    const desired='// class note\n@BS.Blueprint()\nclass Demo extends UE.Actor {\n  helper(){ return 5; }\n}';
    const updated=sync({current,desired}).source;
    assert.match(updated,/extends UE.Pawn implements UE.Probe/);
    assert.ok(updated.includes("// class note") && updated.includes("helper(){ return 5; }"));
    assert.equal(sync({current,desired:updated,load:true}).classEdit,undefined);
    assert.equal(sync({current,desired,load:true}).classEdit.parent,"UE.Actor");
    assert.equal(declaration(updated).settings.category,"Combat");
    for (const s of ['{abstract:1}','{missing:true}','null','{category:123}'])
        assert.throws(()=>declaration(updated.replace('{category:"Combat",abstract:true}',s)),/class ?setting/i);
});

test("relative parent import survives class round trip",()=>{
    const current='import BSParent from "./Next";\n@BS.Blueprint()\nclass Demo extends BSParent {\n';
    const desired='import Old from "./Before";\n@BS.Blueprint()\nclass Demo extends Old {\n}';
    const updated=sync({current,desired}).source;
    assert.match(updated,/import Old from ".\/Next"/);
    assert.equal(sync({current,desired:updated,load:true}).classEdit,undefined);
});

test("restore class decorator spelling only when the saved definition matches",()=>{
    const desired='@BS.Blueprint()\nclass Demo extends UE.Actor {\n}';
    const current='@BS.Blueprint()\n@BS.ClassSettings({"abstract":true,"category":"AI"})\nclass Demo extends UE.Actor {\n';
    const priorSource=desired.replace("class Demo","@BS.ClassSettings({ category: 'AI', abstract:true })\nclass Demo");
    assert.equal(sync({current,desired,priorSource}).source,priorSource);
    assert.equal(sync({current,desired,priorSource:priorSource.replace("'AI'","'Other'")}).source,current+"}");
});

test("complex property literals, equality, and validation",()=>{
    const current='@BS.Blueprint() class Test extends UE.Actor {\n'+
        '@BS.Property() V: BS.Vector = {X:2};\n'+
        '@BS.Property() Names: BS.Set<string> = ["a","b"];\n'+
        '@BS.Property() Table: BS.Map<BS.int32> = {k:4};\n'+
        '@BS.Property() Scores: BS.int32[] = [1,2];\n';
    const desired=current.replace('X:2','Z:0, X:2').replace('"a","b"','"b","a"')+'}';
    assert.equal(sync({current,desired}).source,desired);
    assert.equal(sync({current,desired,load:true}).body,current);
    for (const [a,b] of [['X:2','Bad:2'],['1,2','2.5'],['"b","a"','"b","b"'],['k:4','k:true']])
        assert.throws(()=>declaration(desired.replace(a,b)),/Invalid default/);
});

test("offline creation reads native classes, components and relative parents", () => {
    const body = '@BS.Blueprint() class Test extends UE.Actor implements UE.Example {\n' +
        '@BS.RootComponent() Root!: UE.SceneComponent;\n' +
        '@BS.Component({attachTo:"Root"}) Mesh!: UE.StaticMeshComponent;\n' +
        '@BS.Property() Count: BS.float = 0.3;\n}';
    const desc = declaration(body);
    assert.equal(desc.parent,"UE.Actor");
    assert.deepEqual(desc.interfaces,["UE.Example"]);
    assert.equal(desc.nodes[1].attach,"Root");
    assert.equal(desc.rows[0].value,Math.fround(0.3));
    const child='import Base from "./BP_Base_Script";\n@BS.Blueprint() class Child extends Base {\n}';
    assert.equal(declaration(child).module,"./BP_Base_Script");
    assert.equal(sync({current:child.slice(0,-1).replaceAll(" Base"," BSParent"),desired:child}).source,child);
    const withFunction = declaration(body.replace("@BS.Property()", "@BS.Function() Run(): void {}\n@BS.Property()"));
    assert.deepEqual(withFunction.functions.map(fn => [fn.name,fn.returnType]), [["Run","void"]]);
    assert.throws(()=>declaration(child.replace("./BP_Base_Script","unknown")), /relative/);
});

test("function declarations add, rename, export and delete with stable Blueprint identity", () => {
    const current = "@BS.Blueprint()\nexport default class Test extends UE.Actor {\n";
    const source = current + "\t@BS.Function({ category: 'Health' })\n\tGetHealth(): BS.int32 { return 1; }\n}\n";
    const id = "function-graph-guid";
    const blueprintFunction = {name:"GetHealth",returnType:"BS.int32",parameters:[],category:"Health",id,managed:true};

    const added = sync({current,desired:source,load:true});
    assert.equal(added.structure,true);
    assert.deepEqual(added.functions,[{
        name:"GetHealth",returnType:"BS.int32",parameters:[],category:"Health",renameFrom:"",id:""
    }]);

    const exported = sync({current,desired:source,functions:[blueprintFunction],
        functionIds:{GetHealth:id},previousFunctions:{[id]:"GetHealth"}});
    assert.equal(exported.source,source);

    const renamedSource = source.replaceAll("GetHealth","ReadHealth");
    const renamed = sync({current,desired:renamedSource,functions:[blueprintFunction],
        functionIds:{GetHealth:id},previousFunctions:{[id]:"GetHealth"},load:true});
    assert.equal(renamed.functions[0].name,"ReadHealth");
    assert.equal(renamed.functions[0].id,id);
    assert.deepEqual(renamed.removedFunctions,[]);

    const blueprintRename = sync({current,desired:source,functions:[{...blueprintFunction,name:"ReadHealth"}],
        functionIds:{ReadHealth:id},previousFunctions:{[id]:"GetHealth"}});
    assert.ok(blueprintRename.source.includes("ReadHealth(): BS.int32"));

    const deleted = sync({current,desired:current+"}\n",functions:[{...blueprintFunction,name:"ReadHealth"}],
        functionIds:{ReadHealth:id},previousFunctions:{[id]:"ReadHealth"},load:true});
    assert.deepEqual(deleted.removedFunctions,[id]);

    const exportedBlueprintAddition = sync({current,desired:current+"}\n",functions:[{
        name:"ReadHealth",returnType:"BS.int32",parameters:[],category:"Health",id,managed:false
    }],functionIds:{ReadHealth:id},load:false});
    assert.ok(exportedBlueprintAddition.source.includes("@BS.Function({ category: \"Health\" })"));
    assert.ok(exportedBlueprintAddition.source.includes("throw new Error(\"Implement ReadHealth in TypeScript\")"));

    const parameterized = source.replace("GetHealth():", "GetHealth(amount: BS.int32):");
    const withParameter = {...blueprintFunction,parameters:[{name:"amount",type:"BS.int32"}]};
    const renamedParameter = sync({current,desired:parameterized.replace("amount", "value"),
        functions:[withParameter],previousFunctions:{[id]:"GetHealth"},load:true});
    assert.equal(renamedParameter.functionChanges,true);
    const changedCategory = sync({current,desired:parameterized.replace("Health", "Vitals"),
        functions:[{...withParameter,category:"Health"}],previousFunctions:{[id]:"GetHealth"},load:true});
    assert.equal(changedCategory.functionChanges,true);
});

test("component graph diff keeps source spelling, socket, references and inherited edges", () => {
    const header="@BS.Blueprint()\nclass Ball extends UE.Actor {\n";
    const root="\t@BS.RootComponent()\n\tPivot!: UE.SceneComponent;\n";
    const current=header+root+'\t@BS.Component({ attachTo: "Pivot" })\n\tMesh!: UE.BoxComponent;\n';
    const source=header+root+"  // handwritten\n  @BS.Component({attachTo:'Pivot'}) Mesh!: UE.BoxComponent; // hi\n  read(){return this.Pivot}\n}";
    const load=sync({current,desired:source.replace("Pivot!","Base!"),load:true});
    assert.equal(load.nodes[1].attach,"Base");
    assert.match(load.normalized,/return this.Base/);
    const updated=current.replaceAll("Pivot","Base").replace("BoxComponent","SphereComponent");
    const result=sync({current:updated,desired:source}).source;
    assert.equal(result,source.replaceAll("Pivot","Base").replace("BoxComponent","SphereComponent"));
    const reparent=updated.replace('attachTo: "Base"','attachTo: "NativeRoot", socket: "Grip"');
    const next=sync({current:reparent,desired:result}).source;
    assert.ok(next.includes("socket: \"Grip\"") && next.includes("// handwritten") && next.includes("// hi"));
    assert.equal(sync({current:reparent,desired:next,load:true}).graphChanged,false);
    const removed=sync({current:header+root,desired:source}).source;
    assert.ok(!removed.includes("Mesh!") && removed.includes("// handwritten") && removed.includes("// hi"));
    const added=sync({current,desired:removed}).source;
    assert.equal(sync({current,desired:added,load:true}).graphChanged,false);
    assert.throws(()=>declaration(source.replace("attachTo:","socket:")),/Invalid component/);
    assert.throws(()=>sync({current,desired:source.replace("@BS.Component","@BS.Componnt"),load:true}),/Unknown BS/);
    const child=header+"  @BS.Component({attachTo:'Pivot'}) Grip!: UE.SceneComponent;\n";
    const relink=sync({current:child.replace("Pivot","Arm"),desired:child+"}",load:true,
        ids:{Arm:"inherited"},previous:{inherited:"Pivot"}});
    assert.equal(relink.graphChanged,false);
    assert.equal(relink.nodes[0].attach,"Arm");
    assert.match(relink.normalized,/attachTo:'Arm'/);
});

test("Blueprint graph data preserves native nodes, layout and connections", () => {
    const header = "@BS.Blueprint()\nexport default class Test extends UE.Actor {\n";
    const nodeText = [
        'Begin Object Class=/Script/BlueprintGraph.K2Node_FunctionEntry Name="K2Node_FunctionEntry_0"',
        "  NodePosX=0",
        "  NodePosY=48",
        '  CustomProperties Pin (PinId=A5FFC7D04D488E2DC2CEB19943333A86,PinName="then",Direction="EGPD_Output",PinType.PinCategory="exec")',
        "End Object",
        ""
    ].join("\n");
    const graph = {
        kind: "function",
        name: "PreviewStep",
        schema: "/Script/BlueprintGraph.EdGraphSchema_K2",
        nodes: nodeText
    };
    const empty = header;
    const functionSource = empty + "\t@BS.Function()\n\tPreviewStep(): void {}\n}\n";
    const blueprintFunction={name:"PreviewStep",returnType:"void",parameters:[],category:"",id:"preview-id"};
    const exported = sync({current:empty,desired:functionSource,graphs:[graph],functions:[blueprintFunction]});
    assert.match(exported.source,/@BS\.GraphData\([\s\S]*?\n\t@BS\.Function\(\)\n\tPreviewStep/);
    assert.doesNotMatch(exported.source,/\n@BS\.GraphData\([\s\S]*?PreviewStep/);
    assert.ok(exported.source.includes(nodeText));

    const moved = exported.source.replace("NodePosX=0","NodePosX=304");
    const changed = sync({current:exported.source.slice(0,-2),desired:moved,load:true});
    assert.equal(changed.graphDataChanges,true);
    assert.equal(changed.graphs[0].nodes,nodeText.replace("NodePosX=0","NodePosX=304"));

    const stable = sync({current:moved.slice(0,-2),desired:moved,load:true});
    assert.equal(stable.graphDataChanges,false);
    assert.equal(stable.graphs[0].nodes,changed.graphs[0].nodes);
    assert.equal(sync({current:empty,desired:exported.source,graphs:changed.graphs,
        functions:[blueprintFunction]}).source,moved);
    const generated = sync({current:empty,desired:empty+"}\n",graphs:[graph],functions:[blueprintFunction]}).source;
    assert.match(generated,/\n\t@BS\.GraphData\(\{[\s\S]*?\n\t@BS\.Function\(\)\n\tPreviewStep/);

    const eventGraph={kind:"event",name:"EventGraph",schema:graph.schema,nodes:nodeText};
    const eventExport=sync({current:empty,desired:functionSource,graphs:[graph,eventGraph],functions:[blueprintFunction]});
    assert.match(eventExport.source,/\n@BS\.GraphData\(\{[\s\S]*?kind: "event"[\s\S]*?\}\)\nexport default class/);
    assert.match(eventExport.source,/@BS\.GraphData\([\s\S]*?kind: "function"[\s\S]*?\n\t@BS\.Function/);
    assert.match(eventExport.source,/^\t@BS\.GraphData/m);
    assert.doesNotMatch(eventExport.source,/^\t\t@BS\.GraphData/m);
    assert.deepEqual(declaration(eventExport.source).graphs.map(item=>item.kind).sort(),["event","function"]);
});

test("structured graph tables represent UE windows and infer method identity", () => {
    const header='@BS.Blueprint()\nexport default class Test extends UE.Actor implements UE.BlueprintScriptProbe {\n';
    const method='\t@BS.Implement(UE.BlueprintScriptProbe)\n\tProbeInteract(Delta: BS.int32): BS.int32 { return Delta; }\n';
    const event={kind:"event",name:"EventGraph",nodes:{
        BeginPlay:{type:"Event",owner:"UE.Actor",member:"ReceiveBeginPlay"},
        Reset:{type:"CustomEvent",member:"OnProbeReset",pos:[0,320]},
        Set:{type:"VariableSet",member:"Count",defaults:{Count:0}},
        Call:{type:"CallFunction",member:"OnProbeReset",pos:[250,0]}
    },links:{"BeginPlay.then":"Call.execute","Reset.then":"Set.execute"}};
    const construction={kind:"construction",name:"UserConstructionScript",nodes:{Entry:{type:"FunctionEntry"}}};
    const implementation={kind:"interface",name:"ProbeInteract",owner:"/Script/BlueprintScriptRuntime.BlueprintScriptProbe",
        nodes:{Entry:{type:"FunctionEntry"},Return:{type:"FunctionResult",pos:[320,-64]}},
        links:{"Entry.then":"Return.execute","Entry.Delta":"Return.ReturnValue"}};
    const graphs=[event,construction,implementation];
    const source=sync({current:header,desired:header+method+"}\n",graphs}).source;
    assert.match(source,/BeginPlay: \{ type: "Event", owner: "UE.Actor"/);
    assert.match(source,/"Reset.then": "Set.execute"/);
    assert.match(source,/\t@BS.GraphData\(\{\n\t\tnodes: \{/);
    const parsed=declaration(source).graphs;
    assert.deepEqual(parsed.slice(0,2),[event,construction]);
    assert.deepEqual(parsed[2],{...implementation,owner:"UE.BlueprintScriptProbe"});
    const current=graphs.map(graph=>"@BS.GraphData("+JSON.stringify(graph)+")\n").join("")+header+method;
    assert.equal(sync({current,desired:source,load:true}).graphDataChanges,false);
    assert.equal(sync({current,desired:source.replace("[320, -64]","[480, -64]"),load:true}).graphDataChanges,true);
    assert.equal(sync({current,desired:source,graphs}).source,source);
    assert.throws(()=>declaration(source.replace("Call.execute","Missing.execute")),/Invalid Blueprint graph link/);
    assert.throws(()=>declaration(source.replace('Entry: { type: "FunctionEntry" }','Entry: {type:"FunctionEntry"}, Entry:{type:"FunctionEntry"}')),/Duplicate graph table field/);
    assert.throws(()=>declaration(source.replace('kind: "event",','')),/Invalid Blueprint graph data/);
});

test("human formatting, comments and references survive Count rename", () => {
    const current = "@BS.Blueprint()\nexport default class Test extends UE.Actor {\n\t@BS.Property()\n\tCount: BS.float = 0.3;\n";
    const desired = current.split("\t")[0] + '  // Count\n  @BS.Property() Count : BS.float=0.30; // hi\n  read(){ return this.Count; }\n}\n';
    const ids = {Count:"internal"};
    assert.equal(sync({current,desired,ids}).source,desired);
    assert.throws(()=>sync({current:current.split("\t")[0],desired,ids}),/Count is missing from the asset and is still used/);
    const renamed = desired.replace("Count :","Amount :").replace("this.Count","this.Amount");
    const plan = sync({current,desired:renamed,ids,load:true});
    assert.equal(plan.rows[0].id,ids.Count);
    assert.equal(sync({current,desired:renamed,ids,previous:{internal:"Amount"}}).source,desired);
    assert.equal(sync({current:current.replace("0.3","0.5"),desired,ids}).source,desired.replace("0.30","0.5"));
    assert.throws(()=>sync({current,desired:renamed.replace("0.30","2"),ids,load:true}),/Ambiguous/);
    const explicit = renamed.replace("Property()", "Property({renameFrom:'Count'})").replace("0.30","2");
    assert.equal(sync({current,desired:explicit,ids,load:true}).rows[0].id,ids.Count);
    assert.throws(()=>sync({current,desired:desired.replace("0.30","Math.random()"),ids,load:true}),/literal/);
    assert.throws(()=>sync({current,desired:desired.replace("BS.float","boolean"),ids,load:true}),/Invalid default/);
});

test("legacy overrides expand on export and load separately from local defaults", () => {
    const body = "class Child extends UE.Actor {\n\t@BS.Property()\n\tCount: BS.int32 = 1;\n";
    const metadata = [
        "@BS.Blueprint({",
        "\toverrides: {",
        '\t\t"properties": {',
        '\t\t\t"InitialLifeSpan": 12.5,',
        '\t\t\t"Speed": 0',
        "\t\t},",
        '\t\t"components": {',
        '\t\t\t"Mesh": {',
        '\t\t\t\t"RelativeLocation": {',
        '\t\t\t\t\t"X": 1,',
        '\t\t\t\t\t"Y": 2',
        "\t\t\t\t}",
        "\t\t\t}",
        "\t\t}",
        "\t}",
        "})",
        ""
    ].join("\n");
    const current = metadata + body;
    const handwritten = body + "\t// Keep this method\n\tread() { return this.Count; }\n}\n";
    const legacy = "@BS.Blueprint({ overrides: { components: { Mesh: { RelativeLocation: { Y: 2, X: 1 } } }, " +
        "properties: { Speed: 0, InitialLifeSpan: 12.50 } } })\n" + handwritten;
    assert.equal(sync({current,desired:legacy,load:true}).overrides,undefined);
    const exported = sync({current,desired:legacy}).source;
    assert.equal(exported,metadata + handwritten);
    assert.equal(sync({current,desired:exported}).source,exported);

    const commented = exported.replace('"X": 1,','"X": 1.0, // keep precision and comment');
    assert.equal(sync({current,desired:commented}).source,commented);
    assert.equal(sync({current:current.replace('"Y": 2','"Y": 8'),desired:commented}).source,
        commented.replace('"Y": 2','"Y": 8'));

    const desired = commented.replace('"Y": 2','"Y": 8').replace("= 1;","= 3;");
    const plan = sync({current,desired,load:true});
    assert.equal(plan.body,current.replace("= 1;","= 3;"));
    assert.deepEqual(plan.overrides,{
        properties:{InitialLifeSpan:12.5,Speed:0},
        components:{Mesh:{RelativeLocation:{X:1,Y:8}}}
    });
    assert.deepEqual(sync({current,desired:"@BS.Blueprint()\n"+handwritten,load:true}).overrides,{});
});

test("reject ambiguous bulk renames and migrate generated metadata", () => {
    const current = "@BS.Blueprint()\nclass Test extends UE.Actor {\n@BS.Property() A: number;\n@BS.Property() B: number;\n";
    const desired = current.replace(" A:", " C:").replace(" B:", " D:")+"}";
    assert.throws(()=>sync({current,desired,load:true}),/Ambiguous/);
    const legacy = "// <BS.Actor> "+"a".repeat(32)+"\n"+current.replace("Property()", 'Property({id:"'+"b".repeat(32)+'"})')+"// </BS.Actor>\n}";
    assert.equal(sync({current,desired:legacy}).source,current+"}");
});
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
const { compile } = require("./compiler.cjs");

function fixture(t) {
    const dir = fs.mkdtempSync(path.join(__dirname, "node_modules/test-"));
    t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
    const read = name => fs.readFileSync(path.join(dir, name), "utf8");
    const write = (name, text) => fs.writeFileSync(path.join(dir, name), text);
    const build = text => {
        write("Ball.ts", text);
        return compile(path.join(dir, "Ball.ts"), dir);
    };
    return { dir, read, write, build };
}

const header = 'import * as UE from "ue";\nimport { BS } from "blueprintscript";\n';
const actor = body => header + '@BS.Blueprint()\nexport default class Ball extends UE.Actor {\n' + body + '\n}';

test("function GraphData compiles as editor metadata and is erased from runtime JS",t=>{
    const {build,read}=fixture(t);
    const nodeText='Begin Object Class=/Script/BlueprintGraph.K2Node_FunctionEntry Name="Entry"\n'+
        '  NodePosX=64\n  NodePosY=96\n'+
        '  CustomProperties Pin (PinId=A5FFC7D04D488E2DC2CEB19943333A86,PinName="then",Direction="EGPD_Output")\n'+
        'End Object\n';
    const encoded=JSON.stringify(nodeText).slice(1,-1);
    const source=actor('@BS.GraphData({kind:"function",name:"ReadValue",nodes:"'+encoded+'"})\n'+
        '@BS.Function()\nReadValue(): BS.int32 { return 1; }');
    const asset=build(source);
    assert.deepEqual(asset.methods.map(method=>method.name),["ReadValue"]);
    assert.deepEqual(asset.methods[0].graphData,{kind:"function",name:"ReadValue",nodes:nodeText});
    assert.doesNotMatch(read("Ball.js"),/BS\.GraphData|K2Node_FunctionEntry|NodePosX/);
    assert.equal(declaration(source).graphs[0].nodes,nodeText);
    const structured=actor('@BS.GraphData({nodes:{Entry:{type:"FunctionEntry"},Return:{type:"FunctionResult",defaults:{ReturnValue:0}}},links:{"Entry.then":"Return.execute"}})\n'+
        '@BS.Function()\nReadValue(): BS.int32 { return 1; }');
    const graphAsset=build(structured);
    assert.equal(graphAsset.methods[0].graphData.nodes.Return.defaults.ReturnValue,0);
    assert.doesNotMatch(read("Ball.js"),/BS\.GraphData|FunctionEntry|ReturnValue/);
});

test("fresh Blueprint source uses member overrides and tables",()=>{
    const current='@BS.Blueprint({ overrides:{properties:{Speed:0},components:{Arm:{RelativeLocation:{Z:30}},Mesh:{bVisible:false}}}})\n'+
        'export default class Test extends UE.Actor {\n@BS.Component({attachTo:"Mesh"}) Arm!: UE.BoxComponent;\n';
    const desired=sync({current,desired:current+"}",fresh:true}).source;
    assert.match(desired,/override Speed = 0/);
    assert.match(desired,/override Mesh =/);
    assert.match(desired,/AttachTo: this.Mesh/);
    assert.doesNotMatch(desired,/overrides:/);
    assert.equal(sync({current,desired}).source,desired);
    assert.equal(sync({current,desired,load:true}).overrides,undefined);
    assert.throws(()=>sync({current,desired:desired.replace("override Speed = 0;","override Speed = 0;\n@BS.Field() Arm = 0;"),load:true}),/duplicate|Duplicate/);
});

test("member tables retain script state and erase UE initializers",t=>{
    const {build,read,write}=fixture(t);
    const parent=actor(`@BS.Property() Speed: BS.int32 = 125;
@BS.RootComponent() Root = {Type:UE.SceneComponent};
@BS.Field() protected hits = 1;
@BS.Method() protected hit():void { this.hits++; }`);
    write("Base.ts",parent);
    const child=header+'import Base from "./Base";\n'+`@BS.Blueprint()
export default class Child extends Base {
    @BS.Override() override Speed = 0;
    @BS.Override() override Root = {RelativeLocation:{Z:30}};
    @BS.Component() Arm = {Type:UE.BoxComponent, AttachTo:this.Root, Socket:"Grip"};
    @BS.Field() private history: number[] = [];
    @BS.Method() run():void { this.hit(); this.history.push(this.hits); this.Arm.SetHiddenInGame(true); }
    @BS.Override() override ReceiveBeginPlay():void { super.ReceiveBeginPlay(); }
}`;
    build(child);
    const js=read("Ball.js");
    assert.match(js,/this.history = \[\]/);
    assert.match(js,/this.hit\(\)/);
    assert.doesNotMatch(js,/this\.(Speed|Root|Arm) =|__decorate/);
    assert.deepEqual(JSON.parse(read("Ball.asset.json")).fields.map(f=>f.name),["Speed","Root","Arm"]);
    assert.deepEqual(declaration(child).nodes.map(c=>c.attach),["Root"]);
    const current='import BSParent from "./Base";\n@BS.Blueprint({ overrides: { properties:{Speed:0},components:{Root:{RelativeLocation:{Z:30}}} } })\nexport default class Child extends BSParent {\n@BS.Component({attachTo:"Root",socket:"Grip"}) Arm!: UE.BoxComponent;\n';
    assert.equal(sync({current,desired:child}).source,child);
    assert.equal(sync({current,desired:child,load:true}).overrides,undefined);
    assert.match(sync({current:current.replace("Z:30","Z:40"),desired:child}).source,/Z:40/);
    assert.throws(()=>declaration(child.replace("this.Root","makeRoot()")),/Expected this/);
});

test("showcase scripts emit asset declarations, native and parent bindings, and ordinary JS", t => {
    const {dir, read} = fixture(t);
    const examples = path.join(__dirname, "../../../../Scripts/BlueprintScriptExamples");
    const baseName = "BP_ActorFeatureShowcase_Script";
    const childName = "BP_ActorFeatureChild_Script";
    const base = compile(path.join(examples,baseName + ".ts"),dir);
    compile(path.join(examples,childName + ".ts"),dir);
    assert.deepEqual(base.fields.filter(field => field.kind === "Property").map(field => field.type),
        ["BS.float","number","boolean","BS.int32","BS.int32"]);
    assert.deepEqual(base.methods.filter(method => method.kind === "Function").map(method => method.name),
        ["DistanceForSteps","SetMeshHidden"]);
    assert.deepEqual(base.fields.find(field => field.name === "Marker").table,{
        type:"UE.SceneComponent",attachTo:"Mesh",socket:"Grip",props:Object.create(null)
    });
    const child = JSON.parse(read(childName + ".asset.json"));
    assert.deepEqual(child.decorators[0].args,[]);
    const overrides = Object.fromEntries(child.fields.filter(field => field.kind === "Override")
        .map(field => [field.name,field.default]));
    assert.deepEqual(overrides,{
        InitialLifeSpan:12.5,
        Speed:0,
        Mesh:{RelativeLocation:{X:24,Y:-8},RelativeRotation:{Yaw:30},RelativeScale3D:{Z:2}},
        Marker:{bHiddenInGame:true},
        Root:{RelativeScale3D:{X:1.1124999751336873}}
    });
    const anchor = child.fields.find(field => field.name === "ChildAnchor");
    assert.equal(anchor.table.attachTo,"Root");
    assert.equal(anchor.table.type,"UE.SceneComponent");
    assert.doesNotMatch(read(childName + ".js"),/this\.(InitialLifeSpan|Speed|Mesh|Marker|ChildAnchor)\s*=/);

    const bindings = JSON.parse(read(baseName + ".bindings.json"));
    const reflected = bindings.methods.filter(method => method.kind !== "Function");
    assert.deepEqual(reflected.map(method => [method.name,method.kind]),
        [["ReceiveBeginPlay","Override"],["ProbeInteract","Implement"],["OnProbeReset","Event"]]);
    assert.deepEqual(reflected[0].args,[]);
    assert.deepEqual(reflected[1].args,[{symbol:"UE.BlueprintScriptProbe"}]);
    assert.equal(reflected[1].parameters[0].type,"BS.int32");
    const childBindings = JSON.parse(read(childName + ".bindings.json"));
    assert.deepEqual(childBindings.methods.map(method => [method.name,method.kind,method.args]),
        [["OnProbeReset","Override",[]],["ProbeInteract","Override",[]]]);

    for (const [asset,expected] of [[base,5],[child,3]]) {
        const graphs = asset.decorators.filter(dec => dec.kind === "GraphData").map(dec => dec.args[0])
            .concat(asset.methods.map(method => method.graphData).filter(Boolean));
        assert.equal(graphs.length,expected);
        assert.ok(graphs.every(graph => graph.nodes && typeof graph.nodes === "object"));
    }
    assert.equal(child.methods.find(method => method.name === "ProbeInteract").graphData.kind,"interface");

    const modules = new Map([["ue",{Actor:class { ReceiveBeginPlay() { this.began = true; } }}]]);
    for (const name of [baseName,childName]) {
        const exports = {};
        vm.runInNewContext(read(name + ".js"),{exports,require(id) {
            assert.ok(modules.has(id),"Unexpected runtime import: "+id);
            return modules.get(id);
        }});
        modules.set("./"+name,exports);
    }
    const Child = modules.get("./"+childName).default;
    const childInstance = new Child();
    Object.assign(childInstance,{Speed:12,SpeedMultiplier:1.5,bMovementEnabled:true,MaxSteps:1});
    childInstance.ChildAnchor = {SetHiddenInGame(hidden) { assert.equal(hidden,false); }};
    childInstance.Marker = {SetHiddenInGame(hidden) { assert.equal(hidden,false); }};
    assert.equal(childInstance.previewStep(),9);
    assert.equal(childInstance.DistanceForSteps(5,2),36);

    const Base = modules.get("./"+baseName).default;
    const target = new Base();
    target.interactionCount = 0;
    const instance = new Child();
    instance.interactionCount = 0;
    instance.ProbeInteract(8);
    instance.ReceiveBeginPlay();
    assert.equal(instance.began,true);
    assert.equal(instance.ProbeInteract(0),1);
    assert.equal(instance.interactWith(target,3),3);
    assert.equal(instance.ProbeInteract(0),1);
});

test("single source emits the asset, bindings, executable JS and map", t => {
    const {read, write, build} = fixture(t);
    write("Interact.ts", "export abstract class Interact { abstract Use(): void }");
    const source = header + `
import {Interact} from "./Interact";

@BS.Blueprint()
export default class Ball extends UE.Actor implements Interact {
	@BS.RootComponent()
	Root!: UE.SceneComponent;

	@BS.Component({attachTo:"Root"})
	Mesh!: UE.StaticMeshComponent;

	@BS.Property({flags:["EditAnywhere"]})
	Speed: BS.float = 100;

	private calls = 0;

	private record() { this.calls++; }

	@BS.Implement(Interact)
	Use(): void { this.record(); }

	@BS.Override(BS.Native(UE.Actor))
	override ReceiveBeginPlay(): void { this.calls = 0; }

	@BS.Function()
	GetCount(): BS.int32 { return this.calls; }

	@BS.Function()
	@BS.Graph({description:"distance"})
	Distance(time: BS.float): BS.float { return this.Speed * time; }

	@BS.Event()
	ResetSpeed(): void { this.Speed = 100; }
}`;
    build(source);
    const asset = JSON.parse(read("Ball.asset.json"));
    assert.equal(asset.fields[2].default, 100);
    assert.equal(asset.fields[1].args[0].attachTo, "Root");
    const bindings = JSON.parse(read("Ball.bindings.json"));
    assert.equal(bindings.sha256, asset.sha256);
    assert.deepEqual(bindings.methods.map(m => m.name), ["Use","ReceiveBeginPlay","GetCount","Distance","ResetSpeed"]);
    assert.equal(bindings.methods[1].args[0].source, "Native");
    assert.equal(bindings.methods[3].parameters[0].type, "BS.float");
    assert.deepEqual(bindings.methods.filter(m => m.graph).map(m => m.name), ["Distance"]);
    assert.equal(JSON.parse(read("Ball.js.map")).sourcesContent[0], source);
    const exports = {};
    vm.runInNewContext(read("Ball.js"), {exports, require(id) {
        assert.equal(id, "ue");
        return { Actor: class {} };
    }});
    const ball = new exports.default();
    assert.deepEqual(Object.keys(ball), ["calls"]);
    ball.Speed = 20;
    ball.Use();
    assert.equal(ball.GetCount(), 1);
    assert.equal(ball.Distance(2), 40);
});

test("preserve parent identity and explicit zero without executing user code", t => {
    const {build, write} = fixture(t);
    write("Parent.ts", header + "export default class Base extends UE.Actor { Speed = 100; Run(): void {} }");
    const asset = build(header + `
import Base from "./Parent";
throw Error("must not execute");

@BS.Blueprint()
@BS.Defaults(BS.Parent(Base), {Speed:0})
@BS.ComponentDefaults(BS.Self,"Root",{visible:false})
export default class Ball extends Base {
	@BS.Override(BS.Parent(Base))
	override Run(): void {}
}`);
    assert.equal(asset.methods[0].args[0].source, "Parent");
    assert.equal(asset.decorators[1].args[1].Speed, 0);
});

test("invalid scripts report line and column and preserve previous output", t => {
    const {build,read} = fixture(t);
    build(actor("@BS.Property() BeginCount: BS.int32;"));
    assert.throws(()=>build(actor("private ordinary: number;")),/TS2564/);
    const before = read("Ball.asset.json");
    for (const [body, expected] of [
        ['@BS.Property() Speed: BS.float = "bad";', /Ball.ts\(5,16\).*TS2322/],
        ['@BS.Unknown() Run(): void {}', /Ball.ts\(5,\d+\).*TS2339/],
        ['@BS.Function() ReceiveBeginPlay(): void {}', /\(5,1\).*Inherited/],
        ['@BS.Override(BS.Native(UE.Actor)) ReceiveBeginPlay(x?: number): void {}', /\(5,1\).*signature/],
        ['@BS.Function() @BS.Graph({description:" "}) Run(): void {}', /\(5,1\).*Graph/],
        ['@BS.Property() X: BS.int32 = Math.random();', /\(5,\d+\).*literal/]
    ]) {
        assert.throws(() => build(actor(body)), expected);
        assert.equal(read("Ball.asset.json"), before);
    }
});
