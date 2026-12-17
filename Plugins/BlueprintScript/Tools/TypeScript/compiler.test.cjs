const test = require("node:test");
const { sync, declaration } = require("./variables.cjs");
const assert = require("node:assert/strict");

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
    assert.throws(()=>declaration(body.replace("@BS.Property()", "@BS.Function() Run(): void {}\n@BS.Property()")), /Unsupported reflected/);
    assert.throws(()=>declaration(child.replace("./BP_Base_Script","unknown")), /relative/);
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

test("human formatting, comments and references survive Count rename", () => {
    const current = "@BS.Blueprint()\nexport default class Test extends UE.Actor {\n\t@BS.Property()\n\tCount: BS.float = 0.3;\n";
    const desired = current.split("\t")[0] + '  // Count\n  @BS.Property() Count : BS.float=0.30; // hi\n  read(){ return this.Count; }\n}\n';
    const ids = {Count:"internal"};
    assert.equal(sync({current,desired,ids}).source,desired);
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
    return { read, write, build };
}

const header = 'import * as UE from "ue";\nimport { BS } from "blueprintscript";\n';
const actor = body => header + '@BS.Blueprint()\nexport default class Ball extends UE.Actor {\n' + body + '\n}';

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
