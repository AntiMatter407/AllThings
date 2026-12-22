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
const {hasNativeBody, usesLegacySelf} = require("./function-graphs.cjs");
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
    if (index === 0 && ["Defaults", "ComponentDefaults"].includes(kind)) {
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

const overrides = n => n.modifiers?.some(m=>m.kind===ts.SyntaxKind.OverrideKeyword);

function checkOverride(checker,base,method) {
    const target=base?.getProperty(method.name.getText());
    if (!target) fail(method,"Override target missing");
    const actual=checker.getTypeAtLocation(method), expected=checker.getTypeOfSymbolAtLocation(target,method);
    const count=t=>t.getCallSignatures()[0]?.parameters.length;
    if (count(actual)!==count(expected) || !checker.isTypeAssignableTo(actual,expected) ||
        !checker.isTypeAssignableTo(expected,actual)) fail(method,"Override signature mismatch");
}

function scriptBinding(method) {
    return {...fieldSignature(method),kind:"Method",override:true,parameters:method.parameters.map(fieldSignature)};
}

const tagged=(node,name)=>ts.getDecorators(node)?.some(d=>d.expression.expression?.getText()==="BS."+name);

// Follow the declaration chain, not the spelling of override on just the leaf.
function localMember(base,name,kind) {
    for (let type=base;type;type=type.getBaseTypes?.()?.[0]) {
        const member=type.getProperty(name)?.valueDeclaration;
        if (!member || !ts.isClassDeclaration(member.parent) || member.getSourceFile().isDeclarationFile) return false;
        if (!tagged(member,kind)) return !ts.getDecorators(member)?.length && !overrides(member);
        if (!overrides(member)) return true;
    }
    return false;
}

function describe(file, removed, checker, scriptMethods) {
    const classes = file.statements.filter(n => ts.isClassDeclaration(n) &&
        n.modifiers?.some(m => m.kind === ts.SyntaxKind.DefaultKeyword));
    const cls = classes[0];
    if (classes.length !== 1 || !cls.name) fail(file, "Expected one named default class");
    const decorators = annotations(cls, ["Blueprint", "ClassSettings", "Defaults", "ComponentDefaults"]);
    const standalone=!decorators.length && !cls.heritageClauses?.some(h=>h.token===ts.SyntaxKind.ExtendsKeyword);
    if (!standalone && decorators.filter(d => d.kind === "Blueprint").length !== 1) fail(cls, "Expected one @BS.Blueprint()");
    const heritage = token => cls.heritageClauses?.find(c => c.token === token)?.types.map(t => t.getText()) || [];
    const parent = heritage(ts.SyntaxKind.ExtendsKeyword)[0];
    if (!parent && !standalone) fail(cls, "Missing parent class");
    const base = checker.getTypeAtLocation(cls).getBaseTypes()[0];
    const asset = { name: cls.name.text, parent, interfaces: heritage(ts.SyntaxKind.ImplementsKeyword),
        decorators, fields: [], methods: [], ...location(cls) };
    for (const member of cls.members) {
        const field = ts.isPropertyDeclaration(member);
        const ds = annotations(member, field ? ["Property", "RootComponent", "Component", "Dispatcher","Field"] :
            ["Function", "Event", "Implement", "Bind", "Graph", "Method", "EventGraph", "Construction", "Macro", "Dispatcher"]);
        if (standalone && ds.some(d=>!["Field","Method"].includes(d.kind))) fail(member,"Plain classes only support script members");
        if (!field && ds.some(d => ["EventGraph","Construction","Macro","Dispatcher"].includes(d.kind))) {
            if (ds.length !== 1 || !ts.isMethodDeclaration(member) ||
                (ds[0].kind === "Dispatcher" ? member.body?.statements.length !== 0 : !member.body)) fail(member,"Expected a native graph method");
            removed.add(member);
            continue;
        }
        const inherited = base?.getProperty(member.name?.getText());
        if (overrides(member) && (!ds.length || (field && ds.length===1 && ["Property","Component","RootComponent"].includes(ds[0].kind)))) {
            const role=ds.pop();
            if (role?.args.length) fail(member,"Inherited defaults cannot redeclare metadata");
            const owner=inherited?.declarations?.[0]?.getSourceFile();
            ds.push({kind:"Override",role:role?.kind,args:[{source:owner?.isDeclarationFile?"Native":"Parent",type:parent}],...location(member)});
        }
        if (ds.some(d=>["Field","Method"].includes(d.kind))) {
            if (ds.length!==1 || ds[0].args.length || member.modifiers.some(m=>m.kind===ts.SyntaxKind.StaticKeyword))
                fail(member,"Expected script instance member");
            if (field !== (ds[0].kind==="Field")) fail(member,"Wrong script member decorator");
            if (inherited && !overrides(member)) fail(member,"Inherited member requires override");
            if (field && overrides(member) && (!member.initializer || !localMember(base,member.name.text,"Field")))
                fail(member,"Use @BS.Field() override with an initializer for inherited script fields only");
            if (!field && overrides(member) && !localMember(base,member.name.text,"Method")) {
                checkOverride(checker,base,member);
                scriptMethods.push(scriptBinding(member));
            }
            continue;
        }
        if (!ds.length) continue;
        const override = overrides(member);
        if (override && !inherited) fail(member, "Override target missing");
        if (inherited && !override) fail(member, "Inherited member requires override");
        if (override && !field) checkOverride(checker,base,member);
        if (member.modifiers.some(m => m.kind === ts.SyntaxKind.StaticKeyword)) fail(member, "Expected instance member");
        if (field) {
            if (ds.length !== 1) fail(member, "Conflicting field decorators");
            const factory=["Component","RootComponent"].includes(ds[0].kind) && member.initializer && ts.isCallExpression(member.initializer) && member.initializer.expression.getText()==="BS.component";
            const fieldData=factory ? {name:member.name.text,type:componentTable(member).type,...location(member)} : fieldSignature(member);
            asset.fields.push({ ...fieldData, ...ds[0] });
            removed.add(member);
            continue;
        }
        if (!ts.isMethodDeclaration(member) || !member.body) fail(member, "Expected method body");
        const primary = ds.filter(d => d.kind !== "Graph");
        const graph = ds.find(d => d.kind === "Graph");
        if (primary.length !== 1 || ds.filter(d => d.kind === "Graph").length > 1 ||
            (graph && (primary[0].kind === "Bind" || !graph.args[0].description.trim())))
            fail(member, "Graph metadata requires a reflected method");
        if (["Function", "Override", "Implement", "Event"].includes(primary[0].kind) && hasNativeBody(member,false)) {
            removed.add(member);
            continue;
        }
        asset.methods.push({ ...fieldSignature(member), ...primary[0],
            parameters: member.parameters.map(fieldSignature), graph: graph?.args[0] });
    }
    return asset;
}

// Read declaration-only component tables without evaluating their expressions.
function componentTable(n) {
    const result={props:Object.create(null)}, seen=new Set();
    if (ts.isCallExpression(n.initializer) && n.initializer.expression.getText()==="BS.component") {
        const [type,options,extra]=n.initializer.arguments;
        if (!type || !/^UE\.[\w$]+$/.test(type.getText()) || extra) fail(n,"Expected BS.component(UE.Type, options)");
        result.type=type.getText();
        if (options) {
            if (!ts.isObjectLiteralExpression(options)) fail(options,"Expected component options");
            for (const p of options.properties) {
                if (!ts.isPropertyAssignment(p) || ts.isComputedPropertyName(p.name)) fail(p,"Expected static component option");
                const key=p.name.text, value=p.initializer;
                if (seen.has(key)) fail(p,"Duplicate component option "+key);
                seen.add(key);
                if (key==="attachTo") {
                    if (!ts.isPropertyAccessExpression(value) || value.expression.kind!==ts.SyntaxKind.ThisKeyword) fail(value,"Expected this.Component");
                    result.attachTo=value.name.text;
                } else if (key==="defaults" && ts.isObjectLiteralExpression(value)) {
                    Object.assign(result.props,literal(value));
                } else if (key==="socket" || key==="classPath") {
                    if (!ts.isStringLiteralLike(value) || !value.text) fail(value,"Expected string");
                    result[key]=value.text;
                } else fail(p,"Unknown component option "+key);
            }
        }
        return result;
    }
    if (!ts.isObjectLiteralExpression(n.initializer)) fail(n,"Expected component table or BS.component expression");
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
        const entries=require("./event-pages.cjs").scan(cls,fail);
        for (const n of cls.members) {
            if (ts.isMethodDeclaration(n) && n.body && ts.getDecorators(n)?.some(d=>
                ["BS.Function","BS.Implement","BS.Event","BS.Construction"].includes(d.expression.expression?.getText()))) {
                if (hasNativeBody(n,false) && usesLegacySelf(n.body))
                    edits.push([n.body.getStart()+1,n.body.getStart()+1," const Self = this;"]);
            }
            // A page is a lexical scope, never an inherited class method.
            if (ts.getDecorators(n)?.some(d=>d.expression.expression?.getText()==="BS.EventGraph"))
                edits.push([n.name.getStart(),n.name.end,"__page_"+cls.name.text+"_"+n.name.text]);
            if (!ts.isPropertyDeclaration(n) || !n.initializer) continue;
            const kind=overrides(n) && !ts.getDecorators(n)?.some(d=>d.expression.expression?.getText()==="BS.Field") ? "inherited" : ts.getDecorators(n)?.map(d=>d.expression.expression?.getText()).find(k=>["BS.Component","BS.RootComponent"].includes(k));
            if (!kind) continue;
            let type, data;
            if (kind==="inherited") {
                if (!base) fail(n,"Missing parent");
                type=n.type?.getText() ?? base+'['+JSON.stringify(n.name.getText())+']';
                data={default:literal(n.initializer)};
            } else {
                const table=componentTable(n);
                type=table.type;
                data={table};
            }
            records.set(cls.name.text+"."+n.name.getText(),data);
            if (ts.isCallExpression(n.initializer) && n.initializer.expression.getText()==="BS.component") continue;
            const end=n.name.end, replacement="!: "+type+";";
            edits.push([end,n.end,replacement+"\n".repeat((text.slice(end,n.end).match(/\n/g)||[]).length)]);
        }
        // Append declarations only in the checker view, including imported parent scripts.
        const signatures = [...entries.values()].flatMap(page=>page.entries.map(e=>
            (e.kind==="overrides" ?  "override " : "@BS.Event() ")+e.name+
            "("+e.arrow.parameters.map(p=>p.getText()).join(", ")+'): void { "use blueprint"; }'));
        if (signatures.length) edits.push([cls.end-1,cls.end-1,"\n"+signatures.join("\n")+"\n"]);
    }
    for (const [a,b,s] of edits.reverse()) text=text.slice(0,a)+s+text.slice(b);
    return text;
}

function compile(input, output, typings = path.join(__dirname, "sample-ue.d.ts"), draft, allowedOverrides) {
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
    const projectTypings = path.resolve(__dirname, "../../../../Scripts/ue.d.ts");
    const roots = [input, path.join(__dirname, "bs.d.ts"), path.resolve(typings)];
    if (path.resolve(typings) === path.join(__dirname, "sample-ue.d.ts") && fs.existsSync(projectTypings))
        roots.push(projectTypings);
    const program=ts.createProgram(roots,options,compilerHost);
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
    for (const d of errors) if (d.code===4113 && d.file) fail(ts.getTokenAtPosition(d.file,d.start),"Override target missing");
    if (errors.length) throw Error(ts.formatDiagnostics(errors, host));
    const file = program.getSourceFile(input);
    if (draft!==undefined) {
        const checker=program.getTypeChecker();
        for (const cls of file.statements.filter(ts.isClassDeclaration)) {
            const base=checker.getTypeAtLocation(cls).getBaseTypes()?.[0];
            for (const field of cls.members.filter(ts.isPropertyDeclaration)) {
                if (overrides(field) && tagged(field,"Field") &&
                    (!field.initializer || !localMember(base,field.name.text,"Field")))
                    fail(field,"Use @BS.Field() override with an initializer for inherited script fields only");
            }
            for (const method of cls.members.filter(ts.isMethodDeclaration)) {
                if (!overrides(method)) continue;
                if (allowedOverrides && tagged(method,"Method") && !allowedOverrides.includes(method.name.text) &&
                    !localMember(base,method.name.text,"Method"))
                    fail(method,"UE function is not overridable: "+method.name.text);
                checkOverride(checker,base,method);
            }
        }
        return;
    }
    const removed = new Set();
    const checker = program.getTypeChecker();
    const scriptMethods = [];
    const asset = describe(file, removed, checker, scriptMethods);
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
    const transforms = { before: [context => {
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
        }] };
    const result=program.emit(file,(name,data)=>artifacts.set(path.basename(name),data),undefined,false,transforms);
    if (result.emitSkipped) throw Error(ts.formatDiagnostics(result.diagnostics, host));
    const stem = path.basename(input, ".ts");
    const bindings = { ...version, className: asset.name, module: stem, methods: [...asset.methods,...scriptMethods] };
    // Collect relative Blueprint ancestors for the embedded VM. Keep ordinary CommonJS output usable independently.
    const runtime=[];
    let cursor=file;
    const shadowed=new Set();
    while (cursor) {
        const cls=cursor.statements.find(n=>ts.isClassDeclaration(n) && n.modifiers?.some(m=>m.kind===ts.SyntaxKind.DefaultKeyword));
        const expr=cls?.heritageClauses?.find(h=>h.token===ts.SyntaxKind.ExtendsKeyword)?.types[0]?.expression;
        if (!expr || !ts.isIdentifier(expr)) break;
        const imp=cursor.statements.find(n=>ts.isImportDeclaration(n) && n.importClause?.name?.text===expr.text);
        if (!imp || !imp.moduleSpecifier.text.startsWith(".")) break;
        const parent=checker.getTypeAtLocation(expr).symbol?.valueDeclaration;
        if (!parent || !ts.isClassDeclaration(parent) || !tagged(parent,"Blueprint")) break;
        cursor=parent.getSourceFile();
        const inheritedMethods=[];
        describe(cursor,removed,checker,inheritedMethods);
        for (const m of cls.members) shadowed.add(m.name?.text);
        for (const row of inheritedMethods)
            if (!shadowed.has(row.name) && !bindings.methods.some(m=>m.name===row.name)) bindings.methods.push(row);
        collect(cursor);
        let js;
        program.emit(cursor,(name,data)=>{if (name.endsWith(".js")) js=data;},undefined,false,transforms);
        if (!js) fail(parent,"Cannot emit script parent");
        runtime.unshift({request:imp.moduleSpecifier.text,js});
    }
    if (runtime.length) {
        bindings.depth=runtime.length;
        const modules=[...runtime,{js:artifacts.get(stem+".js")}];
        const bundle=modules.map(({js},i)=>{
            const resolve=i ? "id=>id==="+JSON.stringify(runtime[i-1].request)+"?base"+(i-1)+":require(id)" : "require";
            return "const base"+i+"=((exports,require)=>{\n"+js+"\nreturn exports;})({},"+resolve+");";
        }).join("\n");
        artifacts.set(stem+".runtime.js",bundle+"\nexports.default=base"+runtime.length+".default;\n");
    }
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
