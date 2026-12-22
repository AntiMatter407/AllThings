const test = require("node:test");
const { sync, declaration } = require("../../Plugins/BlueprintScript/Tools/TypeScript/variables.cjs");
const assert = require("node:assert/strict");

const componentReflection = {classes:{
    "UE.StaticMeshComponent":{base:"UE.SceneComponent",members:{}},
    "UE.SceneComponent":{members:{SetHiddenInGame:{inputs:[{name:"NewHidden",type:"boolean"},
        {name:"bPropagateToChildren",type:"boolean",default:"false"}],outputs:[],pure:false,static:false}}}
}};

test("draft type diagnostics use memory and emit nothing",()=>{
    const current="@BS.Blueprint() class T extends UE.Actor {\n";
    const check=body=>sync({current,desired:current+body+"}",load:true,checkDraft:"NoDiskSource.ts"});
    assert.throws(()=>check('@BS.Field() Count: number = "invalid";'),/TS2322/);
    assert.throws(()=>check('@BS.Method() wrong(): number { return "invalid"; }'),/TS2322/);
    assert.doesNotThrow(()=>check("@BS.Field() Count: number = 1;"));
    assert.throws(()=>check("override Missing(): void {}"),/Override target missing/);
    assert.throws(()=>check("override ReceiveBeginPlay(): number {return 1;}"),/Override signature mismatch/);
    assert.doesNotThrow(()=>check("override ReceiveBeginPlay(): void {super.ReceiveBeginPlay();}"));
});

test("reflection access differentiates default values, reads and writes",()=>{
    const current="@BS.Blueprint() class T extends UE.Actor {\n";
    const check=body=>sync({current,desired:current+body+"}",load:true,checkDraft:"Reflected.ts",
        propertyAccess:{InitialLifeSpan:"read",bCanBeDamaged:"write",Hidden:"hidden"},
        allowedOverrides:["ReceiveBeginPlay"]});
    assert.doesNotThrow(()=>check("@BS.Method() ok(){this.bCanBeDamaged = this.InitialLifeSpan > 0;}"));
    assert.throws(()=>check("@BS.Method() bad(){this['InitialLifeSpan'] += 1;}"),/does not allow writing/);
    assert.throws(()=>check("@BS.Method() bad(){return this.Hidden;}"),/does not allow reading/);
    assert.throws(()=>check("override Fake(){}"),/not overridable/);
    assert.doesNotThrow(()=>check("override InitialLifeSpan: number = 10;"));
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

test("readable native methods preserve shared output and reject a second graph implementation", () => {
    const current = '@BS.Blueprint()\nexport default class Ball extends UE.Actor {\n';
    const body = '\t@BS.Function()\n\tClampSteps(steps: BS.int32, delta: BS.int32): BS.int32 {\n'+
        '\t\tconst total = steps + delta;\n\t\tif (total > this.MaxSteps) {\n'+
        '\t\t\treturn this.MaxSteps;\n\t\t} else {\n\t\t\treturn total;\n\t\t}\n\t}\n';
    const source = current + body + '}\n';
    const {functions,graphs:[graph]} = declaration(source);
    const add = Object.entries(graph.nodes).find(([,node]) => node.member === "Add_IntInt")[0];
    assert.equal(graph.links[add+".ReturnValue"].length,2);
    assert.equal(Object.values(graph.nodes).filter(node => node.type === "FunctionResult").length,2);
    assert.equal(Object.values(graph.nodes).filter(node => node.type === "VariableGet").length,2);
    const {bodySignature,...captured} = graph;
    const asset = {...captured,signature:bodySignature};
    asset.nodes[add].pos = [320,192];
    const nativeData = '@BS.GraphData('+JSON.stringify(captured)+')\n';
    const blueprint = current.replace('@BS.Blueprint()','@BS.Blueprint()\n'+nativeData.trimEnd());
    const exported = sync({current:blueprint,desired:current+'}\n',functions,graphs:[asset]}).source;
    assert.equal(exported,source);
    const reformatted = source.replace('const total = steps + delta;','// preserve this comment\n\t\tconst sum = (steps + delta);').replaceAll('total','sum');
    assert.equal(sync({current:blueprint,desired:reformatted,load:true,functions,graphs:[asset]}).graphDataChanges,false);
    assert.equal(sync({current:blueprint,desired:reformatted,functions,graphs:[asset]}).source,reformatted);
    assert.throws(() => declaration(source.replace(body,nativeData+body.replaceAll("this.","Self."))),/conflicts with @BS.GraphData/);
    assert.throws(() => declaration(source.replace('return total','return unknown(total)')),/ClampSteps: unsupported graph expression/);
    const assetEdit = structuredClone(captured);
    assetEdit.links[add+".ReturnValue"].pop();
    const exit = Object.keys(assetEdit.nodes).filter(key => assetEdit.nodes[key].type === "FunctionResult").at(-1);
    assetEdit.nodes[exit].defaults = {ReturnValue:3};
    const changedBlueprint = blueprint.replace(JSON.stringify(captured),JSON.stringify(assetEdit));
    const scriptEdit = source.replace('return total','return 4');
    assert.throws(() => sync({current:changedBlueprint,desired:scriptEdit,load:true,functions,
        graphs:[{...assetEdit,signature:bodySignature}],syncedBody:blueprint}),/both changed since synchronization/);
});

test("reflected component and interface calls use typed receivers and resolved Blueprint pins",()=>{
    const current='@BS.Blueprint() class Owner extends UE.Actor {\n'+
        '@BS.RootComponent() Root!: UE.SceneComponent;\n'+
        '@BS.Component() Mesh!: UE.StaticMeshComponent;\n'+
        '@BS.Property() Count: BS.int32 = 0;\n';
    const reflection={classes:{
        "UE.Actor":{members:{}},
        "UE.SceneComponent":{members:{SetHiddenInGame:{inputs:[{name:"NewHidden",type:"boolean"},
            {name:"bPropagateToChildren",type:"boolean",default:"false"}],outputs:[],pure:false,static:false}}},
        "UE.StaticMeshComponent":{base:"UE.SceneComponent",members:{}},
        "UE.BlueprintScriptProbe":{members:{ProbeInteract:{inputs:[{name:"Delta",type:"BS.int32"}],
            outputs:[{name:"ReturnValue",type:"BS.int32"}],pure:false,static:false}}}
    }};
    const source=current+'@BS.Function() SetMeshHidden(hidden: boolean): void {\n'+
        '  this.Mesh.SetHiddenInGame(hidden);\n  return;\n}\n'+
        '@BS.Function() AddProbe(target: UE.BlueprintScriptProbe, delta: BS.int32): BS.int32 {\n'+
        '  return target.ProbeInteract(delta);\n}\n}\n';
    const result=declaration(source,reflection);
    const mesh=result.graphs.find(graph=>graph.name==="SetMeshHidden");
    assert.ok(mesh);
    const call=Object.entries(mesh.nodes).find(([,node])=>node.type==="CallFunction")[1];
    assert.equal(call.owner,"UE.SceneComponent");
    assert.deepEqual(mesh.links[Object.keys(mesh.links).find(pin=>pin.endsWith(".Mesh"))],
        [Object.keys(mesh.nodes).find(key=>mesh.nodes[key]===call)+".self"]);
    assert.equal(Object.values(mesh.nodes).some(node=>node.defaults?.bPropagateToChildren !== undefined),false);
    assert.equal(Object.values(mesh.nodes).filter(node=>node.type==="FunctionResult").length,1);

    const iface=result.graphs.find(graph=>graph.name==="AddProbe");
    assert.ok(iface);
    assert.equal(Object.values(iface.nodes).filter(node=>node.type==="CallFunction").length,1);
    const probe = Object.keys(iface.nodes).find(key=>iface.nodes[key].member==="ProbeInteract");
    const entry = Object.keys(iface.nodes).find(key=>iface.nodes[key].type==="FunctionEntry");
    assert.deepEqual(iface.links[entry + ".target"],[probe + ".self"]);
    const graphs=result.graphs.map(({bodySignature,portable,...graph})=>({...graph,signature:bodySignature}));
    const baseline=current.replace("@BS.Blueprint()","@BS.Blueprint()\n"+
        graphs.map(({signature,...graph})=>"@BS.GraphData("+JSON.stringify(graph)+")").join("\n")+"\n");
    const roundTrip=sync({current:baseline,desired:source,graphs,
        functions:result.functions,load:true,reflection});
    assert.equal(roundTrip.graphDataChanges,false);
    assert.equal(roundTrip.nativeGraphChanges,false);
    const exported=sync({current:baseline,desired:source,graphs,functions:result.functions,portable:true,reflection});
    assert.equal(exported.source,source);

    const commented=source.replace('  this.Mesh','  // Keep the component target.\n  this.Mesh');
    const exportSource=desired=>sync({current:baseline,desired,graphs,functions:result.functions,portable:true,reflection}).source;
    assert.equal(exportSource(commented),commented);
    assert.equal(exportSource(source.replace('  this.Mesh','  "use blueprint";\n  this.Mesh')),
        source);
    assert.throws(()=>exportSource(commented.replace("SetHiddenInGame(hidden)","SetHiddenInGame(hidden, true)")),
        /SetMeshHidden: cannot replace a commented method body safely/);
    assert.throws(()=>exportSource(source.replace('@BS.Function() SetMeshHidden','@BS.Method() SetMeshHidden')),
        /Script member conflicts with reflected member SetMeshHidden/);
    assert.throws(()=>declaration(source.replace("SetHiddenInGame(hidden)","SetHiddenInGame(hidden, true, false)"),reflection),/invalid arguments/);
});

test("readable Sequence, Select, Switch and standard loop bodies lower to native declarations",()=>{
    const source='@BS.Blueprint() class T extends UE.Actor {\n'+
        '@BS.Property() MaxSteps: BS.int32 = 8;\n'+
        '@BS.Property() Count: BS.int32 = 0;\n'+
        '@BS.Function() Sequence(): void {\n'+
        '  BS.sequence(() => { this.Count = this.Count + 1; }, () => {}, () => { this.Count = this.Count + 2; });\n'+
        '}\n'+
        '@BS.Function() Flow(mode: BS.int32, enabled: boolean): BS.int32 {\n'+
        '  switch (mode) { case 0: return BS.select(enabled, { false: this.MaxSteps, true: 0 }); '+
        'case 1: return this.MaxSteps; default: return 0; }\n'+
        '}\n'+
        '@BS.Function() Loop(last: BS.int32): void { BS.forLoop(0, last, index => { this.Count = index; }); }\n'+
        '}';
    const result=declaration(source);
    const sequence=result.graphs.find(graph=>graph.name==="Sequence");
    assert.ok(Object.values(sequence.nodes).some(node=>node.type==="Sequence" && node.outputs===3));
    const flow=result.graphs.find(graph=>graph.name==="Flow");
    assert.ok(Object.values(flow.nodes).some(node=>node.type==="SwitchInteger"));
    assert.ok(Object.values(flow.nodes).some(node=>node.type==="Select" && node.select.index==="boolean"));
    const loop=result.graphs.find(graph=>graph.name==="Loop");
    const macro=Object.values(loop.nodes).find(node=>node.type==="MacroInstance");
    assert.equal(macro.macro,"/Engine/EditorBlueprintResources/StandardMacros.StandardMacros:ForLoop");
});

test("shared execution and data, cross-page calls and empty pages", t=>{
    const {build,read}=fixture(t);
    const fields="@BS.Property() Count: BS.int32 = 0;\n@BS.Property() Enabled: boolean = true;\n";
    const source=actor(fields+`@BS.EventGraph() private Main(): void {
        const enabled = this.Enabled;
        const reset = () => { this.Count = 0; };
        BS.events({
            First: () => { if (enabled) { reset(); } },
            Second: () => { if (enabled) { reset(); } },
        });
    }
    @BS.EventGraph() private Other(): void {
        BS.events({ Start: (n: BS.int32) => { this.Count = n; this.First(); } });
    }
    @BS.EventGraph() private Empty(): void {}`);
    const {graphs}=declaration(source);
    assert.deepEqual(graphs.map(g=>g.name),["Main","Other","Empty"]);
    const [g]=graphs;
    for (const type of ["VariableSet","VariableGet"]) assert.equal(Object.values(g.nodes).filter(n=>n.type===type).length,1);
    const write=Object.keys(g.nodes).find(k=>g.nodes[k].type==="VariableSet");
    assert.equal(Object.values(g.links).flat().filter(pin=>pin===write+".execute").length,2);
    const current=actor(fields).trimEnd().slice(0,-1);
    const exported=sync({current,desired:actor(fields),graphs}).source;
    assert.doesNotMatch(exported,/GraphData|BS\.nodes|use blueprint/);
    assert.deepEqual(declaration(exported).graphs,graphs);
    const legacy = actor(fields+'@BS.EventGraph("Main") private LegacyMain(): void { BS.nodes('+
        JSON.stringify({nodes:Object.fromEntries(Object.entries(g.nodes).map(([key,{pos,...node}])=>[key,node])),links:g.links})+'); }');
    assert.equal(declaration(legacy).graphs[0].name,"Main");
    const migrated = sync({current,desired:legacy,graphs}).source;
    assert.match(migrated,/private LegacyMain/);
    assert.doesNotMatch(migrated,/GraphData|BS\.nodes/);
    assert.deepEqual(declaration(migrated).graphs,graphs);
    assert.equal(sync({current,desired:source,graphs,portable:true,load:true}).nativeGraphChanges,false);
    assert.deepEqual(build(exported).methods,[]);
    assert.doesNotMatch(read("Ball.js"),/First|Second|BS\.events/);
    assert.throws(()=>build(source.replace("this.First()","this.Start(false)")),/TS2345/);
    assert.throws(()=>declaration(source.replace("Second:","first:")),/Duplicate event/);
});

test("native event edits can replace string literals containing comment delimiters", () => {
    const fields='@BS.Property() Address: string = "";';
    const original=actor(fields+'\n@BS.EventGraph() private EventGraph(): void {\n'+
        '    BS.events({ Update: () => { this.Address = "https://old.example"; } });\n}');
    const updated=original.replace("old.example","new.example");
    const graphs=declaration(updated).graphs;
    const current=actor(fields).trimEnd().slice(0,-1);
    const result=sync({current,desired:original,graphs,portable:true}).source;
    assert.match(result,/https:\/\/new\.example/);
    assert.doesNotMatch(result,/GraphData|BS\.nodes/);
    const withComment=original.replace("    BS.events","    // Preserve this note\n    BS.events");
    assert.throws(()=>sync({current,desired:withComment,graphs,portable:true}),/Cannot replace commented event page/);
});

test("native method bodies are type-checked and omitted from JavaScript and runtime bindings", t => {
    const {build,read}=fixture(t);
    const body='@BS.Property() MaxSteps: BS.int32 = 10;\n' +
        '@BS.Function() ClampSteps(steps: BS.int32): BS.int32 { return this.MaxSteps + steps; }\n' +
        '@BS.Function() Constant(): BS.int32 { return 3; }\n' +
        '@BS.Method() ReadStepsInScript(): BS.int32 { return this.MaxSteps; }\n' +
        '@BS.Method() scriptOnly() { return this.MaxSteps; }';
    const asset=build(actor(body));
    assert.deepEqual(asset.methods,[]);
    assert.doesNotMatch(read("Ball.js"),/ClampSteps|Constant|const Self/);
    assert.match(read("Ball.js"),/ReadStepsInScript/);
    assert.match(read("Ball.js"),/scriptOnly/);
    assert.throws(() => build(actor(body.replace('this.MaxSteps','this.Missing'))),/TS2339/);
    const legacy = body.replace('return this.MaxSteps + steps','"use blueprint"; return Self.MaxSteps + steps');
    assert.deepEqual(declaration(actor(legacy)).graphs,declaration(actor(body)).graphs);
    const legacyInput = actor(legacy);
    const {graphs,functions} = declaration(actor(body));
    const baseline = actor('@BS.Property() MaxSteps: BS.int32 = 10;').trimEnd().slice(0,-1);
    const migrated = sync({current:baseline,desired:legacyInput,graphs,functions}).source;
    assert.doesNotMatch(migrated,/use blueprint|\bSelf\./);
    assert.deepEqual(build(actor(legacy)).methods,[]);
});

test("portable export migrates legacy graphs without writing editor layout", () => {
    const cls = '@BS.Blueprint()\nexport default class Ball extends UE.Actor {\n';
    const graph = {kind:"event",name:"EventGraph",nodes:{
        Start:{type:"CustomEvent",member:"Start",pos:[800,40],comment:"Editor note"},
        Run:{type:"Sequence",outputs:3,pos:[900,40]},
        End:{type:"VariableSet",member:"Count",defaults:{Count:9}}
    },links:{"Start.then":"Run.execute","Run.then_1":"End.execute"}};
    const previous = cls.replace('@BS.Blueprint()','@BS.Blueprint()\n@BS.GraphData('+JSON.stringify(graph)+')');
    const source = sync({current:previous,desired:previous+'}\n',graphs:[graph],portable:true}).source;
    assert.match(source,/@BS.EventGraph\(\)/);
    assert.match(source,/BS\.sequence/);
    assert.doesNotMatch(source,/GraphData|Editor note|"pos"/);
    const result = declaration(source).graphs[0];
    const seq=Object.keys(result.nodes).find(k=>result.nodes[k].type==="Sequence");
    assert.equal(result.nodes[seq].outputs,3);
    assert.equal(result.links[seq+".then_1"].length,1);
    assert.equal(sync({current:previous,desired:source,graphs:[graph],load:true,portable:true}).graphDataChanges,false);
    assert.equal(sync({current:previous,desired:source,graphs:[{...graph,nodes:{...graph.nodes,
        Start:{...graph.nodes.Start,pos:[1200,40]}}}],portable:true}).source,source);
    assert.throws(() => sync({current:previous,desired:source,graphs:[{...graph,nodes:"raw text",issue:"Unknown.CustomPin"}],portable:true}),/Unknown\.CustomPin/);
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

test("legacy graph text is accepted on import but never generated on export", () => {
    const header = "@BS.Blueprint()\nexport default class Test extends UE.Actor {\n";
    const nodeText = 'Begin Object Class=/Script/BlueprintGraph.K2Node_FunctionEntry Name="Entry"\n  NodePosX=304\nEnd Object\n';
    const graph = {kind:"function",name:"PreviewStep",schema:"/Script/BlueprintGraph.EdGraphSchema_K2",nodes:nodeText};
    const source = header + "\t@BS.GraphData("+JSON.stringify(graph)+")\n"+
        "\t@BS.Function() PreviewStep(): void {}\n}\n";
    const fn = {name:"PreviewStep",returnType:"void",parameters:[],category:"",id:"preview-id"};
    const imported = sync({current:header,desired:source,load:true,functions:[fn]});
    assert.equal(imported.graphs[0].nodes,nodeText);
    assert.throws(() => sync({current:header,desired:source,graphs:[graph],functions:[fn]}),
        /unsupported Blueprint node or pin configuration/);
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
    const implementation={kind:"interface",name:"ProbeInteract",owner:"/Script/AllThings.BlueprintScriptProbe",
        nodes:{Entry:{type:"FunctionEntry"},Return:{type:"FunctionResult",pos:[320,-64]}},
        links:{"Entry.then":"Return.execute","Entry.Delta":"Return.ReturnValue"}};
    const graphs=[event,construction,implementation];
    implementation.signature={parameters:[{name:"Delta",type:"BS.int32"}],returnType:"BS.int32"};
    const reflection={classes:{"UE.Actor":{members:{ReceiveBeginPlay:{inputs:[],outputs:[],event:true,pure:false}}}}};
    const source=sync({current:header,desired:header+method+"}\n",graphs,reflection,portable:true}).source;
    assert.match(source,/BS\.overrides\(\{/);
    assert.match(source,/this.OnProbeReset\(\)/);
    assert.doesNotMatch(source,/GraphData|BS\.nodes/);
    assert.equal(sync({current:header,desired:source,graphs,reflection,portable:true}).source,source);
    assert.throws(()=>sync({current:header,desired:source,graphs:[{...event,nodes:{...event.nodes,
        Unknown:{type:"CustomNode"}}}],reflection,portable:true}),/Unknown/);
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
const { compile } = require("../../Plugins/BlueprintScript/Tools/TypeScript/compiler.cjs");

function fixture(t) {
    const dir = fs.mkdtempSync(path.join(require("node:os").tmpdir(), "BlueprintScript-test-"));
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

test("editor tables are not public script APIs",t=>{
    const {build}=fixture(t);
    assert.throws(()=>build(actor('@BS.GraphData({nodes:{}}) @BS.Function() F(): void {}')),/TS2339/);
    assert.throws(()=>build(actor('@BS.Function() F(): void {BS.nodes({nodes:{}});}')),/TS2339/);
});

test("fresh Blueprint source uses member overrides and tables",()=>{
    const current='@BS.Blueprint({ overrides:{properties:{Speed:0},components:{Arm:{RelativeLocation:{Z:30}},Mesh:{bVisible:false}}}})\n'+
        'export default class Test extends UE.Actor {\n@BS.Component({attachTo:"Mesh"}) Arm!: UE.BoxComponent;\n';
    const desired=sync({current,desired:current+"}",fresh:true}).source;
    assert.match(desired,/override Speed = 0/);
    assert.match(desired,/override Mesh =/);
    assert.match(desired,/attachTo: "Mesh"/);
    assert.match(desired,/defaults: /);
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
    override Speed = 0;
    override Root = {RelativeLocation:{Z:30}};
    @BS.Component() Arm = {Type:UE.BoxComponent, AttachTo:this.Root, Socket:"Grip"};
    @BS.Field() private history: number[] = [];
    @BS.Method() run():void { this.hit(); this.history.push(this.hits); this.Arm.SetHiddenInGame(true); }
    override ReceiveBeginPlay():void { super.ReceiveBeginPlay(); }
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
    const examples = path.join(__dirname, "../../Scripts/BlueprintScriptExamples");
    const baseName = "BP_ActorFeatureShowcase_Script";
    const childName = "BP_ActorFeatureChild_Script";
    const base = compile(path.join(examples,baseName + ".ts"),dir);
    compile(path.join(examples,childName + ".ts"),dir);
    assert.deepEqual(base.fields.filter(field => field.kind === "Property").slice(-5).map(field => field.type),
        ["BS.float","number","boolean","BS.int32","BS.int32"]);
    assert.deepEqual(base.methods.filter(method => method.kind === "Function").map(method => method.name),
        []);
    assert.deepEqual(base.fields.find(field=>field.name==="Marker").args[0],{attachTo:"Mesh",socket:"Grip"});
    const child = JSON.parse(read(childName + ".asset.json"));
    assert.deepEqual(child.decorators[0].args,[]);
    const overrides = Object.fromEntries(child.fields.filter(field => field.kind === "Override")
        .map(field => [field.name,field.default]));
    assert.deepEqual(overrides,{
        StepSamples:[2,4,6], Offset:{X:24}, InitialLifeSpan:12.5,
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
    assert.deepEqual(reflected,[]);
    assert.deepEqual(JSON.parse(read(childName+".bindings.json")).methods,[]);
    const reflection = {self:"/Game/BlueprintScriptExamples/BP_ActorFeatureChild.BP_ActorFeatureChild_C",classes:{...componentReflection.classes,
        "UE.Actor":{members:{ReceiveBeginPlay:{inputs:[],outputs:[],event:true,pure:false}}},
        "UE.KismetSystemLibrary":{members:{PrintString:{inputs:[],outputs:[],static:true,pure:false}}},
        "/Game/BlueprintScriptExamples/BP_ActorFeatureChild.BP_ActorFeatureChild_C":{base:"/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C",members:{}},
        "/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C":{base:"UE.Actor",members:{
            OnProbeReset:{inputs:[],outputs:[],pure:false,event:true},
            ClampMovementSteps:{inputs:[{name:"steps",type:"BS.int32"}],outputs:[{name:"ReturnValue",type:"BS.int32"}],pure:false,static:false},
            ProbeInteract:{inputs:[{name:"delta",type:"BS.int32"}],outputs:[{name:"ReturnValue",type:"BS.int32"}],pure:false,static:false}
        }},
        "UE.BlueprintScriptProbe":{members:{ProbeInteract:{inputs:[{name:"Delta",type:"BS.int32"}],
            outputs:[{name:"ReturnValue",type:"BS.int32"}],pure:false,static:false}}}
    }};
    for (const [name,expected] of [[baseName,17],[childName,4]]) {
        const source = fs.readFileSync(path.join(examples,name+".ts"),"utf8");
        assert.doesNotMatch(source,/@BS\.GraphData|\bpos:/);
        const {graphs} = declaration(source,name===baseName?{...reflection,self:"/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C"}:reflection);
        assert.equal(graphs.length,expected);
        assert.ok(graphs.every(graph => graph.nodes && typeof graph.nodes === "object"));
        assert.equal(graphs.find(graph=>graph.name==="ProbeInteract").kind,"interface");
    }

    const modules = new Map([["ue",{Actor:class {
        ReceiveBeginPlay() { this.began = true; }
        ProbeInteract(delta) { return this.interactionCount += delta; }
        DistanceForSteps(steps,seconds) { return steps * seconds * this.Speed * this.SpeedMultiplier; }
    }}]]);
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
    assert.equal(Object.hasOwn(Child.prototype,"DistanceForSteps"),false);

    const Base = modules.get("./"+baseName).default;
    assert.equal(Object.hasOwn(Base.prototype,"ProbeInteract"),false);
    const target = new Base();
    target.interactionCount = 0;
    const instance = new Child();
    instance.interactionCount = 0;
    instance.ProbeInteract(8);
    instance.ReceiveBeginPlay();
    assert.equal(instance.began,true);
    assert.equal(instance.ProbeInteract(0),8);
    assert.equal(instance.interactWith(target,3),3);
    assert.equal(instance.ProbeInteract(0),8);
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

	override ReceiveBeginPlay(): void { this.calls = 0; }

	@BS.Method()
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
    assert.deepEqual(bindings.methods.map(m => m.name), ["Use","ReceiveBeginPlay","Distance","ResetSpeed"]);
    assert.equal(bindings.methods[1].args[0].source, "Native");
    assert.equal(bindings.methods[2].parameters[0].type, "BS.float");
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
        ['override ReceiveBeginPlay(x?: number): void {}', /\(5,1\).*signature/],
        ['@BS.Function() @BS.Graph({description:" "}) Run(): void {}', /\(5,1\).*Graph/],
        ['@BS.Property() X: BS.int32 = Math.random();', /\(5,\d+\).*literal/]
    ]) {
        assert.throws(() => build(actor(body)), expected);
        assert.equal(read("Ball.asset.json"), before);
    }
});

test("typed and factory components can coexist and survive reparenting",t=>{
    const {build}=fixture(t);
    const initial="@BS.RootComponent() Root!: UE.SceneComponent;\n@BS.Component({attachTo:'Root'}) Arm!: UE.SceneComponent;\n";
    const current=actor(initial+"@BS.Component({attachTo:'Root'}) Mesh!: UE.StaticMeshComponent;").trimEnd().slice(0,-1);
    const source=actor(initial+"@BS.Component() Mesh = BS.component(UE.StaticMeshComponent, {attachTo:this.Root});");
    assert.equal(declaration(source).nodes[2].attach,"Root");
    assert.equal(build(source).fields[2].table.type,"UE.StaticMeshComponent");
    assert.equal(sync({current,desired:source}).source,source);
    assert.match(sync({current:current.replace("Root'}) Mesh","Arm'}) Mesh"),desired:source}).source,/attachTo: this.Arm/);
    assert.doesNotMatch(sync({current,desired:actor(""),fresh:true}).source,/BS\.component\(|Type:/);
});

test("interface events and native loops round trip without string entry names",()=>{
    const current="@BS.Blueprint() class T extends UE.Actor implements UE.Notice {\n"+
        "@BS.Property() Count: BS.int32 = 0;\n@BS.Property() Enabled: boolean = true;\n"+
        "@BS.Property() Items: BS.int32[] = [];\n";
    const source=current+"@BS.EventGraph() private Notifications(): void {\n"+
        "BS.implementsEvents(UE.Notice, { Changed: (value: BS.int32) => {\n"+
        "for (let i = 1; i <= value; i++) { this.Count = i; }\n"+
        "for (const item of this.Items) { this.Count = item; }\n"+
        "while (this.Enabled) { this.Enabled = false; }\n"+
        "} });\n} }";
    const reflection={classes:{"UE.Notice":{members:{Changed:{event:true,inputs:[{name:"Value",type:"BS.int32"}],outputs:[]}}}}};
    const {graphs}=declaration(source,reflection);
    const result=sync({current,desired:current+"}",graphs,portable:true,reflection}).source;
    assert.match(result,/BS.implementsEvents\(UE.Notice/);
    assert.match(result,/for \(const item of this.Items\)/);
    assert.match(result,/while \(this.Enabled\)/);
    assert.deepEqual(declaration(result,reflection).graphs,graphs);
    assert.throws(()=>declaration(source.replace("i <= value","i < value"),reflection),/expected for/);
});

test("page bindings stay lexical and equal expressions remain independent",()=>{
    const current="@BS.Blueprint() class T extends UE.Actor {\n@BS.Property() Count: BS.int32 = 0;\n";
    const page="@BS.EventGraph() private Main(): void {\n"+
        "const value=this.Count;\nconst reset=()=>{this.Count=value;};\n"+
        "BS.events({ One:()=>{reset();}, Two:()=>{this.Count=this.Count;} });\n}\n";
    const second=page.replace("Main","Other").replace("One","Three").replace("Two","Four");
    const {graphs}=declaration(current+page+second+"}");
    for (const graph of graphs) for (const type of ["VariableGet","VariableSet"])
        assert.equal(Object.values(graph.nodes).filter(n=>n.type===type).length,2);
    assert.throws(()=>declaration(current+page+second.replace("const value=this.Count;","")+"}"),/unsupported graph expression/);
    assert.throws(()=>declaration(current+page.replace("reset();","reset();this.Count=1;")+"}"),/must end the path/);
    assert.throws(()=>declaration(current+page.replace("reset();","this.Count=1;")+"}"),/Unused page binding/);
});

test("one call can target two components and a write can feed a later expression",t=>{
    const fields="@BS.RootComponent() Root!: UE.SceneComponent;\n"+
        "@BS.Component({attachTo:'Root'}) Mesh!: UE.StaticMeshComponent;\n"+
        "@BS.Property() Count: BS.int32 = 0;\n";
    const source=actor(fields+"@BS.EventGraph() private Main(): void { BS.events({ Reset: () => {"+
        "BS.targets(this.Root,this.Mesh).SetHiddenInGame(true);"+
        "const zero=(this.Count=0); this.Count=zero+50; } }); }");
    const {graphs}=declaration(source,componentReflection);
    const [graph]=graphs;
    assert.equal(Object.values(graph.nodes).filter(n=>n.type==="CallFunction").length,1);
    assert.equal(Object.values(graph.links).flat().filter(p=>p.endsWith(".self")).length,2);
    assert.ok(Object.keys(graph.links).some(p=>p.endsWith(".Output_Get")));
    const exported=sync({current:actor(fields).trimEnd().slice(0,-1),desired:actor(fields),graphs,
        reflection:componentReflection,portable:true}).source;
    assert.deepEqual(declaration(exported,componentReflection).graphs,graphs);
    fixture(t).build(exported);
});

test("one class binds script overrides without creating duplicate graph members", t=>{
    const {read,build,dir}=fixture(t);
    const source=fs.readFileSync(path.join(__dirname,"P1/DispatchProbe.ts"),"utf8");
    fs.writeFileSync(path.join(dir,"DispatchBase.ts"),fs.readFileSync(path.join(__dirname,"P1/DispatchBase.ts")));
    const asset=build(source);
    assert.deepEqual(asset.methods,[]);
    const manifest=JSON.parse(read("Ball.bindings.json"));
    assert.ok(!("scriptClass" in manifest));
    assert.deepEqual(manifest.methods.map(m=>m.name),["ReceiveTick","ReceiveBeginPlay","ReadRemaining","ProbeInteract"]);
    assert.ok(manifest.methods.every(m=>m.kind==="Method" && m.override));
    assert.doesNotMatch(read("Ball.js"),/BS\.overrides|8 - steps|this\.interactionCount = 0/);
    assert.deepEqual(declaration(source).graphs,[]);
    const page="@BS.EventGraph() private EventGraph(): void { BS.overrides({ReceiveBeginPlay: () => {}}); }";
    assert.throws(()=>build(actor(page+" @BS.Method() override ReceiveBeginPlay(): void {}")),/Duplicate event ReceiveBeginPlay/);
    build(actor(page));
    assert.deepEqual(JSON.parse(read("Ball.bindings.json")).methods,[]);
});

test("plain class fields and methods are per-instance and never become reflected bindings",t=>{
    const {read,build}=fixture(t);
    const asset=build(header+'export default class Counter { @BS.Field() value = 2; @BS.Method() tick(){ return ++this.value; } }');
    const exports={};
    vm.runInNewContext(read("Ball.js"),{exports});
    const a=new exports.default(), b=new exports.default();
    assert.deepEqual([a.tick(),a.tick(),b.tick()],[3,4,3]);
    assert.deepEqual(asset.fields,[]);
    assert.deepEqual(JSON.parse(read("Ball.bindings.json")).methods,[]);
});

test("script overrides inherit locally, including field initializers, without creating UFunctions",t=>{
    const {read,build,write}=fixture(t);
    write("Parent.ts",header+'@BS.Blueprint() export default class Parent extends UE.Actor { '+
        '@BS.Field() count: number = 7; @BS.Field() state: number[] = []; '+
        '@BS.Method() add(){ this.state.push(++this.count); return this.count; } '+
        '@BS.Method() override ReceiveBeginPlay(): void { this.add(); } }');
    const source=header+'import Parent from "./Parent"; @BS.Blueprint() export default class Ball extends Parent { '+
        '@BS.Field() override count = 0; @BS.Method() override add(){ return super.add() + 1; } }';
    const asset=build(source);
    assert.deepEqual(asset.fields,[]);
    const manifest=JSON.parse(read("Ball.bindings.json"));
    assert.deepEqual(manifest.methods.map(m=>m.name),["ReceiveBeginPlay"]);
    const exports={};
    vm.runInNewContext(read("Ball.runtime.js"),{exports,require:()=>({Actor:class {}})});
    const a=new exports.default(), b=new exports.default();
    a.ReceiveBeginPlay();
    assert.equal(a.add(),3);
    assert.deepEqual([...a.state],[1,2]);
    assert.equal(b.state.length,0);
    assert.throws(()=>build(actor("@BS.Field() override bCanBeDamaged = false;")),/inherited script fields only/);
});
