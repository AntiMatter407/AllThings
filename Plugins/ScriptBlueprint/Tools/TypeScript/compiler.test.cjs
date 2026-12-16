const test = require("node:test");
const assert = require("node:assert/strict");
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

const header = 'import * as UE from "ue";\nimport {SB} from "scriptblueprint";\n';
const actor = body => header + '@SB.Blueprint()\nexport default class Ball extends UE.Actor {\n' + body + '\n}';

test("single source emits the asset, bindings, executable JS and map", t => {
    const {read, write, build} = fixture(t);
    write("Interact.ts", "export abstract class Interact { abstract Use(): void }");
    const source = header + `
import {Interact} from "./Interact";
@SB.Blueprint()
export default class Ball extends UE.Actor implements Interact {
    @SB.RootComponent() Root!: UE.SceneComponent;
    @SB.Component({attachTo:"Root"}) Mesh!: UE.StaticMeshComponent;
    @SB.Property({flags:["EditAnywhere"]}) Speed: SB.float = 100;
    private calls = 0;
    private record() { this.calls++; }
    @SB.Implement(Interact) Use(): void { this.record(); }
    @SB.Override(SB.Native(UE.Actor)) override ReceiveBeginPlay(): void { this.calls = 0; }
    @SB.Function() GetCount(): SB.int32 { return this.calls; }
    @SB.Function() @SB.Graph({description:"distance"})
    Distance(time: SB.float): SB.float { return this.Speed * time; }
    @SB.Event() ResetSpeed(): void { this.Speed = 100; }
}`;
    build(source);
    const asset = JSON.parse(read("Ball.asset.json"));
    assert.equal(asset.fields[2].default, 100);
    assert.equal(asset.fields[1].args[0].attachTo, "Root");
    const bindings = JSON.parse(read("Ball.bindings.json"));
    assert.equal(bindings.sha256, asset.sha256);
    assert.deepEqual(bindings.methods.map(m => m.name), ["Use","ReceiveBeginPlay","GetCount","Distance","ResetSpeed"]);
    assert.equal(bindings.methods[1].args[0].source, "Native");
    assert.equal(bindings.methods[3].parameters[0].type, "SB.float");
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
@SB.Blueprint()
@SB.Defaults(SB.Parent(Base), {Speed:0})
@SB.ComponentDefaults(SB.Self,"Root",{visible:false})
export default class Ball extends Base {
    @SB.Override(SB.Parent(Base)) override Run(): void {}
}`);
    assert.equal(asset.methods[0].args[0].source, "Parent");
    assert.equal(asset.decorators[1].args[1].Speed, 0);
});

test("invalid scripts report line and column and preserve previous output", t => {
    const {build,read} = fixture(t);
    build(actor(""));
    const before = read("Ball.asset.json");
    for (const [body, expected] of [
        ['@SB.Property() Speed: SB.float = "bad";', /Ball.ts\(5,16\).*TS2322/],
        ['@SB.Unknown() Run(): void {}', /Ball.ts\(5,\d+\).*TS2339/],
        ['@SB.Function() ReceiveBeginPlay(): void {}', /\(5,1\).*Inherited/],
        ['@SB.Override(SB.Native(UE.Actor)) ReceiveBeginPlay(x?: number): void {}', /\(5,1\).*signature/],
        ['@SB.Function() @SB.Graph({description:" "}) Run(): void {}', /\(5,1\).*Graph/],
        ['@SB.Property() X: SB.int32 = Math.random();', /\(5,\d+\).*literal/]
    ]) {
        assert.throws(() => build(actor(body)), expected);
        assert.equal(read("Ball.asset.json"), before);
    }
});
