const loadTypeScript = require("./check-dependencies.cjs");
let ts;
try {
    ts = loadTypeScript();
} catch (error) {
    if (require.main === module) {
        console.error(error.message);
        process.exit(1);
    }
    throw error;
}
const path = require("node:path");
const fs = require("node:fs");
const crypto = require("node:crypto");

function location(node) {
    const file = node.getSourceFile();
    const pos = file.getLineAndCharacterOfPosition(node.getStart());
    return { line: pos.line + 1, column: pos.character + 1 };
}

function fail(node, message) {
    const { line, column } = location(node);
    throw Error(node.getSourceFile().fileName + "(" + line + "," + column + "): " + message);
}

// Only read literal data. Never import the input or evaluate expressions.
function literal(n) {
    if (ts.isStringLiteralLike(n)) return n.text;
    if (ts.isNoSubstitutionTemplateLiteral(n)) return n.text;
    if (ts.isNumericLiteral(n)) return Number(n.text);
    if (n.kind === ts.SyntaxKind.TrueKeyword) return true;
    if (n.kind === ts.SyntaxKind.FalseKeyword) return false;
    if (n.kind === ts.SyntaxKind.NullKeyword) return null;
    if (ts.isPrefixUnaryExpression(n) && n.operator === ts.SyntaxKind.MinusToken &&
        ts.isNumericLiteral(n.operand)) return -Number(n.operand.text);
    if (ts.isArrayLiteralExpression(n)) return n.elements.map(literal);
    if (ts.isObjectLiteralExpression(n)) return Object.fromEntries(n.properties.map(p => {
        if (!ts.isPropertyAssignment(p) || ts.isComputedPropertyName(p.name)) fail(p, "Expected static property");
        return [p.name.text, literal(p.initializer)];
    }));
    fail(n, "Expected static literal");
}

function argument(n, kind, index) {
    if (index === 0 && ["Defaults", "ComponentDefaults", "Override"].includes(kind)) {
        if (kind === "ComponentDefaults" && n.getText() === "BS.Self") return { source: "Self" };
        if (ts.isCallExpression(n) && /^BS\.(Native|Parent)$/.test(n.expression.getText()) &&
            n.arguments.length === 1 && /^[\w$.]+$/.test(n.arguments[0].getText())) {
            return { source: n.expression.name.text, type: n.arguments[0].getText() };
        }
        fail(n, "Expected declaring owner");
    }
    if (!index && ["Implement", "Bind"].includes(kind) && /^[\w$.]+$/.test(n.getText()))
        return { symbol: n.getText() };
    return literal(n);
}

function annotations(node, allowed) {
    return (ts.getDecorators(node) || []).map(d => {
        const call = d.expression;
        const match = ts.isCallExpression(call) && /^BS\.(\w+)$/.exec(call.expression.getText());
        if (!match || !allowed.includes(match[1])) fail(d, "Unsupported decorator");
        const kind = match[1];
        return { kind, args: call.arguments.map((a, i) => argument(a, kind, i)), ...location(d) };
    });
}

function fieldSignature(n) {
    if (!ts.isIdentifier(n.name) || !n.type || n.dotDotDotToken || n.questionToken)
        fail(n, "Expected named member with explicit type");
    const type = n.type.getText();
    if (["any", "unknown"].includes(type)) fail(n, "Missing reflection type");
    const result = { name: n.name.text, type, ...location(n) };
    if (n.initializer) {
        const value = literal(n.initializer);
        if (type === "BS.int32" && (!Number.isInteger(value) || value < -2147483648 || value > 2147483647))
            fail(n.initializer, "Invalid int32 default");
        result.default = value;
    }
    return result;
}

function describe(file, removed, checker) {
    const classes = file.statements.filter(n => ts.isClassDeclaration(n) &&
        n.modifiers?.some(m => m.kind === ts.SyntaxKind.DefaultKeyword));
    const cls = classes[0];
    if (classes.length !== 1 || !cls.name) fail(file, "Expected one named default class");
    const decorators = annotations(cls, ["Blueprint", "ClassSettings", "Defaults", "ComponentDefaults", "GraphData"]);
    if (decorators.filter(d => d.kind === "Blueprint").length !== 1) fail(cls, "Expected one @BS.Blueprint()");
    const heritage = token => cls.heritageClauses?.find(c => c.token === token)?.types.map(t => t.getText()) || [];
    const parent = heritage(ts.SyntaxKind.ExtendsKeyword)[0];
    if (!parent) fail(cls, "Missing parent class");
    const base = checker.getTypeAtLocation(cls).getBaseTypes()[0];
    const asset = { name: cls.name.text, parent, interfaces: heritage(ts.SyntaxKind.ImplementsKeyword),
        decorators, fields: [], methods: [], ...location(cls) };
    for (const member of cls.members) {
        const field = ts.isPropertyDeclaration(member);
        const ds = annotations(member, field ? ["Property", "RootComponent", "Component", "Dispatcher","Field","Override"] :
            ["Function", "Event", "Override", "Implement", "Bind", "Graph", "GraphData", "Method"]);
        if (ds.some(d=>["Field","Method"].includes(d.kind))) {
            if (ds.length!==1 || ds[0].args.length || member.modifiers.some(m=>m.kind===ts.SyntaxKind.StaticKeyword))
                fail(member,"Expected script instance member");
            continue;
        }
        if (!ds.length) continue;
        const inherited = base?.getProperty(member.name?.getText());
        const override = ds.find(d => d.kind === "Override");
        if (override && !inherited) fail(member, "Override target missing");
        if (inherited && !override) fail(member, "Inherited member requires Override or Defaults");
        if (override && !field) {
            const method = checker.getTypeAtLocation(member);
            const original = checker.getTypeOfSymbolAtLocation(inherited, member);
            const signature = t => t.getCallSignatures()[0];
            if (!signature(original) || signature(original).parameters.length !== signature(method)?.parameters.length ||
                !checker.isTypeAssignableTo(original, method) || !checker.isTypeAssignableTo(method, original))
                fail(member, "Override signature mismatch");
        }
        if (member.modifiers.some(m => m.kind === ts.SyntaxKind.StaticKeyword)) fail(member, "Expected instance member");
        if (field) {
            if (ds.length !== 1) fail(member, "Conflicting field decorators");
            asset.fields.push({ ...fieldSignature(member), ...ds[0] });
            removed.add(member);
            continue;
        }
        if (!ts.isMethodDeclaration(member) || !member.body) fail(member, "Expected method body");
        const primary = ds.filter(d => !["Graph", "GraphData"].includes(d.kind));
        const graph = ds.find(d => d.kind === "Graph");
        const graphData = ds.find(d => d.kind === "GraphData");
        if (primary.length !== 1 || ds.filter(d => d.kind === "Graph").length > 1 ||
            ds.filter(d => d.kind === "GraphData").length > 1 ||
            (graph && (primary[0].kind === "Bind" || !graph.args[0].description.trim())) ||
            (graphData && primary[0].kind === "Bind"))
            fail(member, "Graph metadata requires a reflected method");
        asset.methods.push({ ...fieldSignature(member), ...primary[0],
            parameters: member.parameters.map(fieldSignature), graph: graph?.args[0],
            graphData: graphData?.args[0] });
    }
    return asset;
}

// Read declaration-only component tables without evaluating their expressions.
function componentTable(n) {
    if (!ts.isObjectLiteralExpression(n.initializer)) fail(n,"Expected component table");
    const result={props:Object.create(null)}, seen=new Set();
    for (const p of n.initializer.properties) {
        if (!ts.isPropertyAssignment(p) || ts.isComputedPropertyName(p.name)) fail(p,"Expected static component property");
        const k=p.name.text, v=p.initializer;
        if (seen.has(k)) fail(p,"Duplicate component option "+k);
        seen.add(k);
        if (k==="Type") {
            if (!/^UE\.[\w$]+$/.test(v.getText())) fail(v,"Expected UE component type");
            result.type=v.getText();
        } else if (k==="AttachTo") {
            if (!ts.isPropertyAccessExpression(v) || v.expression.kind!==ts.SyntaxKind.ThisKeyword) fail(v,"Expected this.Component");
            result.attachTo=v.name.text;
        } else if (k==="Socket" || k==="ClassPath") {
            if (!ts.isStringLiteralLike(v) || !v.text) fail(v,"Expected string");
            result[k==="Socket"?"socket":"classPath"]=v.text;
        } else result.props[k]=literal(v);
    }
    if (!result.type) fail(n,"Missing component Type");
    return result;
}

function view(text,fileName,records) {
    const file=ts.createSourceFile(fileName,text,ts.ScriptTarget.Latest,true);
    const edits=[];
    for (const cls of file.statements.filter(ts.isClassDeclaration)) {
        const base=cls.heritageClauses?.find(h=>h.token===ts.SyntaxKind.ExtendsKeyword)?.types[0]?.expression.getText();
        for (const n of cls.members) {
            if (!ts.isPropertyDeclaration(n) || !n.initializer) continue;
            const kind=ts.getDecorators(n)?.map(d=>d.expression.expression?.getText()).find(k=>["BS.Component","BS.RootComponent","BS.Override"].includes(k));
            if (!kind) continue;
            let type, data;
            if (kind==="BS.Override") {
                if (!base) fail(n,"Missing parent");
                type=n.type?.getText() ?? base+'['+JSON.stringify(n.name.getText())+']';
                data={default:literal(n.initializer)};
            } else {
                const table=componentTable(n);
                type=table.type;
                data={table};
            }
            records.set(cls.name.text+"."+n.name.getText(),data);
            const end=n.name.end;
            const replacement="!: "+type+";";
            edits.push([end,n.end,replacement+"\n".repeat((text.slice(end,n.end).match(/\n/g)||[]).length)]);
        }
    }
    for (const [a,b,s] of edits.reverse()) text=text.slice(0,a)+s+text.slice(b);
    return text;
}

function compile(input, output, typings = path.join(__dirname, "sample-ue.d.ts"), draft) {
    input = path.resolve(input);
    if (!input.endsWith(".ts") || input.endsWith(".d.ts")) throw Error("Expected a .ts source file");
    const options = {
        target: ts.ScriptTarget.ES2020, module: ts.ModuleKind.CommonJS, strict: true,
        experimentalDecorators: true, sourceMap: true, inlineSources: true,
        // Diagnostics are checked below before emit, except UE-initialized fields.
        types: [], outDir: output
    };
    const records=new Map(), compilerHost=ts.createCompilerHost(options);
    const read=compilerHost.readFile;
    compilerHost.readFile=name=>{
        const text=draft!==undefined && path.resolve(name)===input ? draft : read(name);
        if (!text || name.endsWith(".d.ts") || !text.includes("@BS.")) return text;
        return view(text,name,path.resolve(name)===input?records:new Map());
    };
    const program=ts.createProgram([input,path.join(__dirname,"bs.d.ts"),path.resolve(typings)],options,compilerHost);
    const errors = ts.getPreEmitDiagnostics(program).filter(d => {
        // K2 owns missing interface stubs. The preview Blueprint compiler verifies them.
        // A declared method with an incompatible signature still reports TS2416.
        if (draft!==undefined && d.code===2420 && d.file) {
            const cls=ts.getTokenAtPosition(d.file,d.start).parent;
            if (ts.isClassDeclaration(cls) && ts.getDecorators(cls)?.some(dec=>
                dec.expression.expression?.getText()==="BS.Blueprint") &&
                cls.heritageClauses?.find(c=>c.token===ts.SyntaxKind.ImplementsKeyword)?.types
                    .every(t=>t.getText().startsWith("UE."))) return false;
        }
        if (d.code !== 2564 || !d.file) return true;
        const n = ts.getTokenAtPosition(d.file,d.start).parent;
        return !ts.isPropertyDeclaration(n) || !ts.getDecorators(n)?.some(dec =>
            ts.isCallExpression(dec.expression) && /^BS\.(Property|Component|RootComponent)$/.test(dec.expression.expression.getText()));
    });
    const host = { getCurrentDirectory: ts.sys.getCurrentDirectory, getCanonicalFileName: s => s,
        getNewLine: () => ts.sys.newLine };
    if (errors.length) throw Error(ts.formatDiagnostics(errors, host));
    const file = program.getSourceFile(input);
    if (draft!==undefined) {
        const checker=program.getTypeChecker();
        for (const cls of file.statements.filter(ts.isClassDeclaration)) {
            const base=checker.getTypeAtLocation(cls).getBaseTypes()?.[0];
            for (const method of cls.members.filter(ts.isMethodDeclaration)) {
                if (!ts.getDecorators(method)?.some(d=>d.expression.expression?.getText()==="BS.Override")) continue;
                const target=base?.getProperty(method.name.getText());
                if (!target) fail(method,"Override target missing");
                const actual=checker.getTypeAtLocation(method), expected=checker.getTypeOfSymbolAtLocation(target,method);
                const count=t=>t.getCallSignatures()[0]?.parameters.length;
                if (count(actual)!==count(expected) || !checker.isTypeAssignableTo(actual,expected) ||
                    !checker.isTypeAssignableTo(expected,actual)) fail(method,"Override signature mismatch");
            }
        }
        return;
    }
    const removed = new Set();
    const checker = program.getTypeChecker();
    const asset = describe(file, removed, checker);
    for (const f of asset.fields) Object.assign(f,records.get(asset.name+"."+f.name));
    // TypeScript counts decorator arguments as value uses before custom transforms.
    // Drop imports referenced exclusively by erased metadata.
    const live = new Set();
    function collect(n) {
        if (removed.has(n) || ts.isDecorator(n) || ts.isImportDeclaration(n) ||
            (ts.isHeritageClause(n) && n.token === ts.SyntaxKind.ImplementsKeyword) ||
            (ts.isTypeNode(n) && !ts.isExpressionWithTypeArguments(n))) return;
        if (ts.isIdentifier(n)) live.add(checker.getSymbolAtLocation(n));
        ts.forEachChild(n, collect);
    }
    collect(file);
    const version = { schema: 1, typescript: ts.version,
        sha256: crypto.createHash("sha256").update(fs.readFileSync(input)).digest("hex") };
    const artifacts = new Map();
    const result = program.emit(file, (name, data) => artifacts.set(path.basename(name), data),
        undefined, false, { before: [context => {
            function visit(n) {
                if (removed.has(n)) return undefined;
                if (ts.isDecorator(n) && /^@BS\./.test(n.getText())) return undefined;
                if (ts.isImportDeclaration(n) && n.importClause) {
                    if (n.moduleSpecifier.text === "blueprintscript") return undefined;
                    const clause = n.importClause;
                    const used = id => id && live.has(checker.getSymbolAtLocation(id));
                    const name = used(clause.name) ? clause.name : undefined;
                    let bindings = clause.namedBindings;
                    if (bindings && ts.isNamedImports(bindings)) {
                        const keep = bindings.elements.filter(e => used(e.name));
                        bindings = keep.length ? ts.factory.updateNamedImports(bindings, keep) : undefined;
                    } else if (bindings && !used(bindings.name)) bindings = undefined;
                    if (!name && !bindings) return undefined;
                    return ts.factory.updateImportDeclaration(n, n.modifiers,
                        ts.factory.updateImportClause(clause, clause.isTypeOnly, name, bindings),
                        n.moduleSpecifier, n.attributes);
                }
                if (ts.isPropertyAccessExpression(n) && n.expression.getText() === "BS")
                    fail(n, "BS metadata cannot be used at runtime");
                return ts.visitEachChild(n, visit, context);
            }
            return root => ts.visitNode(root, visit);
        }] });
    if (result.emitSkipped) throw Error(ts.formatDiagnostics(result.diagnostics, host));
    const stem = path.basename(input, ".ts");
    const bindings = { ...version, className: asset.name, module: stem, methods: asset.methods };
    for (const [suffix, data] of [["asset", { ...version, ...asset }], ["bindings", bindings]])
        artifacts.set(stem + "." + suffix + ".json", JSON.stringify(data, null, 2) + "\n");
    fs.mkdirSync(output, { recursive: true });
    for (const [name, data] of artifacts) fs.writeFileSync(path.join(output, name), data);
    return asset;
}

module.exports = { compile, annotations, fieldSignature, literal, fail, componentTable };
if (require.main === module) {
    try {
        const [, , input, typings] = process.argv;
        if (!input) throw Error("Usage: node compiler.cjs <input.ts> [ue.d.ts]");
        const output = path.resolve(__dirname, "../../../../Intermediate/BlueprintScript", path.basename(input, ".ts")
            + "-" + crypto.createHash("sha256").update(path.resolve(input)).digest("hex").slice(0, 12));
        compile(input, output, typings);
        console.log(output);
    } catch (error) {
        console.error(error.message);
        process.exitCode = 1;
    }
}
