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
const fs = require("node:fs");
const { annotations, fieldSignature, fail } = require("./compiler.cjs");

const decorator = (n, kind) => ts.getDecorators(n)?.find(d =>
    ts.isCallExpression(d.expression) && d.expression.expression.getText() === "BS." + kind);
const same = (a,b) => a.type === b.type && a.value === b.value && a.editable === b.editable;
const key = (n) => n.toLowerCase();

function parse(text) {
    const file = ts.createSourceFile("Blueprint.ts",text,ts.ScriptTarget.Latest,true);
    if (file.parseDiagnostics.length) {
        const d = file.parseDiagnostics[0], pos = file.getLineAndCharacterOfPosition(d.start);
        throw Error("Blueprint.ts(" + (pos.line+1) + "," + (pos.character+1) + "): " + d.messageText);
    }
    const classes = file.statements.filter(n => ts.isClassDeclaration(n) && decorator(n,"Blueprint"));
    if (classes.length !== 1) throw Error("Expected one @BS.Blueprint class");
    const cls = classes[0], blueprint = decorator(cls,"Blueprint");
    const opts = annotations(cls,["Blueprint","Defaults","ComponentDefaults"]).find(d=>d.kind==="Blueprint").args[0] ?? {};
    if (Object.keys(opts).some(k=>k!=="overrides")) fail(cls,"Unsupported Blueprint options");
    const fields = new Map(), components = new Map(), names = new Set();
    for (const n of cls.members) {
        if (ts.isPropertyDeclaration(n)) {
            for (const d of ts.getDecorators(n)??[]) {
                if (d.expression.getText().startsWith("BS.") &&
                    (!ts.isCallExpression(d.expression) || !/^BS\.(Property|Component|RootComponent|Dispatcher)$/.test(d.expression.expression.getText())))
                    fail(d,"Unknown BS field decorator");
            }
        }
        if (decorator(n,"RootComponent") || decorator(n,"Component")) {
            if (!ts.isPropertyDeclaration(n) || !ts.isIdentifier(n.name) || !n.type || n.initializer ||
                n.modifiers.length!==1 || n.questionToken) fail(n,"Expected a typed component field");
            const [{kind,args}]=annotations(n,["Component","RootComponent"]);
            const o=args.length?args[0]:{}, root=kind==="RootComponent";
            if (args.length>1 || !o || typeof o!=="object" || Array.isArray(o) ||
                Object.entries(o).some(([k,v])=>!["renameFrom","attachTo","classPath","socket"].includes(k) ||
                    typeof v!=="string" || !v) || (root && o.attachTo) || (o.socket && !o.attachTo))
                fail(n,"Invalid component options");
            const name=n.name.text;
            if (names.has(key(name))) fail(n,"Duplicate name "+name);
            names.add(key(name));
            components.set(name,{n,dec:decorator(n,kind),name,type:n.type.getText(),root,rename:o.renameFrom,
                socket:o.socket??"",attach:o.attachTo??"",classPath:o.classPath??""});
            continue;
        }
        const dec = decorator(n,"Property");
        if (!dec) continue;
        if (!ts.isPropertyDeclaration(n) || n.modifiers.length!==1) fail(n,"Unsupported reflected member");
        const args = annotations(n,["Property"])[0].args, options = args.length ? args[0] : {};
        if (args.length>1 || !options || typeof options!=="object" || Array.isArray(options) ||
            Object.keys(options).some(k=>!["id","editable","renameFrom"].includes(k)) ||
            ("editable" in options && typeof options.editable!=="boolean") ||
            ("renameFrom" in options && (typeof options.renameFrom!=="string" || !options.renameFrom)) ||
            ("id" in options && !/^[a-f0-9]{32}$/i.test(options.id))) fail(n,"Invalid property options");
        const f = fieldSignature(n), name=f.name, type=f.type==="BS.double"?"number":f.type;
        if (!["number","BS.int32","BS.float","boolean"].includes(type)) fail(n,"Unsupported type " + type);
        const bool = type==="boolean", value = n.initializer ? f.default : (bool ? false : 0);
        if (bool ? typeof value!=="boolean" : !Number.isFinite(value) ||
            (type==="BS.float" && !Number.isFinite(Math.fround(value)))) fail(n,"Invalid default for " + type);
        if (names.has(key(name))) fail(n,"Duplicate name " + name);
        names.add(key(name));
        fields.set(name,{n,dec,name,type,editable:!!options.editable,rename:options.renameFrom,
            value:type==="BS.float"?Math.fround(value):Number(value)});
    }
    function typeIdentity(t) {
        const name=t.getText();
        const imp=file.statements.find(n=>ts.isImportDeclaration(n) && n.importClause?.name?.text===name);
        return imp ? imp.moduleSpecifier.text : name;
    }
    return {text,cls,blueprint,fields,components,overrides:opts.overrides ?? {},
        parent:cls.heritageClauses?.map(c=>[c.token,c.types.map(typeIdentity)])};
}

function match(bp,script,ids,previous,load,component=false) {
    const linked = new Map(), taken = new Set();
    function link(f,b) {
        if (!b || taken.has(b)) fail(f.n,"Ambiguous or missing rename target");
        linked.set(f,b);
        taken.add(b);
    }
    for (const f of script.fields.values()) {
        const exact = bp.fields.get(f.name);
        if (f.rename && bp.fields.has(f.rename) && f.rename!==f.name) {
            if (exact) fail(f.n,"Rename destination exists");
            link(f,bp.fields.get(f.rename));
        } else if (exact) link(f,exact);
        else if (f.rename) fail(f.n,"Unknown renameFrom: " + f.rename);
        else if (!load) {
            const b = [...bp.fields.values()].find(v=>ids[v.name] && previous[ids[v.name]]===f.name);
            if (b) link(f,b);
        }
    }
    const missing = [...bp.fields.values()].filter(b=>!taken.has(b));
    const added = [...script.fields.values()].filter(f=>!linked.has(f));
    if (missing.length && added.length) {
        const f=added[0], b=missing[0];
        if (missing.length!==1 || added.length!==1 || !same(f,b) || (component && f.classPath!==b.classPath))
            fail(f.n,"Ambiguous rename. Specify renameFrom or split changes");
        link(f,b);
    }
    return {linked,removed:missing.filter(b=>!taken.has(b)),extra:added.filter(f=>!linked.has(f))};
}

function patch(script,bp,links,nodes) {
    const {text,cls} = script, edits=[], renames=new Map();
    const edit = (start,end,s)=>edits.push({start,end,s});
    const replace = (n,s)=>edit(n.getStart(),n.end,s);
    for (const [f,b] of nodes.linked) {
        if (f.name!==b.name) { replace(f.n.name,b.name); renames.set(f.name,b.name); }
        if (f.rename && f.rename!==b.name) renames.set(f.rename,b.name);
        if (f.type!==b.type) replace(f.n.type,b.type);
        if (f.root!==b.root || f.attach!==b.attach || f.socket!==b.socket || f.classPath!==b.classPath || f.rename) {
            const original=f.dec.expression, target=b.dec.expression;
            if (f.root!==b.root) replace(original.expression.name,target.expression.name.text);
            const arg=original.arguments[0], wanted=target.arguments[0];
            if (!arg) edit(original.end-1,original.end-1,wanted?.getText()??"");
            else {
                const props=new Map(wanted?.properties.map(p=>[p.name.text,p.initializer])??[]);
                if (props.size===arg.properties.length && arg.properties.every(p=>props.has(p.name.text))) {
                    for (const p of arg.properties) {
                        const next=props.get(p.name.text);
                        if (next.text!==p.initializer.text) {
                            const q=p.initializer.getText()[0];
                            replace(p.initializer,q+next.text.replaceAll("\\","\\\\").replaceAll(q,"\\"+q)+q);
                        }
                    }
                } else {
                    const comments=arg.getText().match(/\/\*[\s\S]*?\*\/|\/\/[^\n]*\n/g)??[];
                    replace(arg,comments.join(" ")+(wanted?.getText()??""));
                }
            }
        }
    }
    links.extra.push(...nodes.extra);
    links.removed.unshift(...nodes.removed);
    for (const [f,b] of links.linked) {
        const n=f.n;
        if (f.name!==b.name) { replace(n.name,b.name); renames.set(f.name,b.name); }
        if (f.rename && f.rename!==b.name) renames.set(f.rename,b.name);
        if (f.type!==b.type) replace(n.type,b.type);
        if (f.value!==b.value || (f.type!==b.type && n.initializer)) {
            const literal = b.n.initializer?.getText() ?? (b.type==="boolean"?"false":"0");
            if (n.initializer) {
                if (!b.value && !text.slice(n.type.end,n.initializer.end).includes("/")) {
                    edit(n.type.end,n.initializer.end,"");
                    if (!n.exclamationToken) edit(n.name.end,n.name.end,"!");
                } else replace(n.initializer,literal);
            } else if (b.value) {
                if (n.exclamationToken) replace(n.exclamationToken,"");
                edit(n.type.end,n.type.end," = "+literal);
            }
        }
        const arg = f.dec.expression.arguments[0];
        if (arg && (f.rename || f.editable!==b.editable || arg.properties.some(p=>p.name.text==="id"))) {
            const comments = arg.getText().match(/\/\*[\s\S]*?\*\/|\/\/[^\n]*\n/g) ?? [];
            replace(arg,comments.join(" ") + (b.editable?"{ editable: true }":""));
        } else if (!arg && b.editable) edit(f.dec.end-1,f.dec.end-1,"{ editable: true }");
    }
    function visit(n) {
        if (ts.isPropertyAccessExpression(n) && n.expression.kind===ts.SyntaxKind.ThisKeyword && renames.has(n.name.text))
            replace(n.name,renames.get(n.name.text));
        if (n!==cls && (ts.isClassLike(n) || ts.isFunctionExpression(n) || ts.isFunctionDeclaration(n))) return;
        ts.forEachChild(n,visit);
    }
    visit(cls);
    for (const f of links.extra) {
        let start=f.n.getStart(), end=f.n.end;
        const line=text.lastIndexOf("\n",start-1)+1;
        if (!text.slice(line,start).trim() && text[end]==="\n") {
            start=line; end++;
            if (text[start-2]==="\n") start--;
        }
        const comments = f.n.getText().match(/\/\*[\s\S]*?\*\/|\/\/[^\n]*\n/g) ?? [];
        edit(start,end,comments.length?comments.join(" ")+"\n":"");
    }
    if (links.removed.length) {
        const pos=cls.end-1;
        const indent=cls.members[0]?.getFullText().match(/\n([ \t]+)\S/)?.[1] ?? "\t";
        const lines=links.removed.map(b=>indent+b.n.getText().replace(/\n\t/g,"\n"+indent));
        edit(pos,pos,(text[pos-1]==="\n"?"":"\n")+(cls.members.length?"\n":"")+lines.join("\n\n")+"\n");
    }
    if (JSON.stringify(script.overrides)!==JSON.stringify(bp.overrides)) {
        const old=script.blueprint.expression.arguments[0], next=bp.blueprint.expression.arguments[0];
        function patchOptions(a,b) {
            if (ts.isObjectLiteralExpression(a) && ts.isObjectLiteralExpression(b)) {
                const byName=new Map(b.properties.map(p=>[p.name.text,p]));
                if (a.properties.length===b.properties.length && a.properties.every(p=>byName.has(p.name.text))) {
                    for (const p of a.properties) patchOptions(p.initializer,byName.get(p.name.text).initializer);
                    return;
                }
            }
            if (a.getText()===b.getText()) return;
            if (a.getText().includes("/")) fail(a,"Cannot replace commented override structure safely");
            replace(a,b.getText());
        }
        if (old && next) patchOptions(old,next);
        else if (old) {
            if (old.getText().includes("/")) fail(old,"Cannot remove commented overrides safely");
            replace(old,"");
        } else edit(script.blueprint.end-1,script.blueprint.end-1,next.getText());
    }
    let out=text;
    for (const e of edits.sort((a,b)=>b.start-a.start || b.end-a.end)) out=out.slice(0,e.start)+e.s+out.slice(e.end);
    return out;
}

function componentReferences(script,components,renamed) {
    const edits=[];
    for (const [f,b] of components.linked) if (f.name!==b.name) renamed.set(b.name,f.name);
    if (!renamed.size) return script.text;
    const rewrite=n=>{
        const next=renamed.get(n.text);
        if (!next) return;
        const q=ts.isIdentifier(n)?"":n.getText()[0];
        edits.push([n.getStart(),n.end,q+next+q]);
    };
    for (const f of script.components.values()) {
        const arg=f.dec.expression.arguments[0];
        for (const p of arg?.properties??[]) if (p.name.text==="attachTo") rewrite(p.initializer);
    }
    const child=(n,key)=>n?.properties?.find(p=>p.name.text===key)?.initializer;
    const group=child(child(script.blueprint.expression.arguments[0],"overrides"),"components");
    for (const p of group?.properties??[]) rewrite(p.name);
    function visit(n) {
        if (ts.isPropertyAccessExpression(n) && n.expression.kind===ts.SyntaxKind.ThisKeyword) rewrite(n.name);
        if (n!==script.cls && (ts.isClassLike(n)||ts.isFunctionExpression(n)||ts.isFunctionDeclaration(n))) return;
        ts.forEachChild(n,visit);
    }
    visit(script.cls);
    let text=script.text;
    for (const [a,b,s] of edits.sort((a,b)=>b[0]-a[0])) text=text.slice(0,a)+s+text.slice(b);
    return text;
}

function sync({current,desired,ids={},previous={},load=false}) {
    const source=desired.replace(/^[ \t]*\/\/ <BS\.Actor> [a-f0-9]{32}[ \t]*\n/im,"")
        .replace(/^[ \t]*\/\/ <\/BS\.Actor>[ \t]*\n/m,"");
    const bp=parse(current+"}\n"), script=parse(source);
    if (JSON.stringify(bp.parent)!==JSON.stringify(script.parent)) fail(script.cls,"Parent or interfaces differ");
    const links=match(bp,script,ids,previous,load);
    const components=match({fields:bp.components},{fields:script.components},ids,previous,load,true);
    if (!load) return {source:patch(script,bp,links,components)};
    for (const f of components.removed) {
        if (script.cls.members.some(n=>n.name?.getText()===f.name))
            fail(script.cls,"Refusing to delete component with missing decorator: "+f.name);
    }
    const aliases=new Map();
    for (const [name,id] of Object.entries(ids)) {
        const old=previous[id];
        if (old && old!==name && !Object.hasOwn(ids,old) && !bp.fields.has(name) && !bp.components.has(name))
            aliases.set(old,name);
    }
    const normalized=componentReferences(script,components,aliases);
    const targets=normalized===source?script:parse(normalized);
    const nodes=componentRows(script.components,components.linked);
    for (const row of nodes) row.attach=targets.components.get(row.name).attach;
    const graphChanged=!!(components.extra.length || components.removed.length ||
        [...components.linked].some(([f,b])=>f.name!==b.name || f.type!==b.type || f.classPath!==b.classPath ||
            f.root!==b.root || targets.components.get(f.name).attach!==b.attach || f.socket!==b.socket));
    const rows=[];
    let structure=!!(links.extra.length || links.removed.length);
    let body=current;
    const edits=[];
    for (const f of script.fields.values()) {
        const b=links.linked.get(f);
        rows.push({name:f.name,type:f.type,value:f.value,editable:f.editable,id:b?ids[b.name]:""});
        if (!b || b.type!==f.type || b.name!==f.name || b.editable!==f.editable) structure=true;
        else if (f.value!==b.value) {
            const literal=f.type==="boolean"?String(!!f.value):String(f.value);
            edits.push([b.n.name.getStart(),b.n.end,b.name+(f.value?": "+b.type+" = "+literal:"!: "+b.type)+";"]);
        }
    }
    if (JSON.stringify(targets.overrides)!==JSON.stringify(bp.overrides)) {
        if (structure) fail(script.cls,"Separate structural edits from inherited overrides");
        const opts=Object.keys(targets.overrides).length?"{ overrides: "+JSON.stringify(targets.overrides)+" }":"";
        edits.push([bp.blueprint.getStart(),bp.blueprint.end,"@BS.Blueprint("+opts+")"]);
    }
    for (const [a,b,s] of edits.sort((a,b)=>b[0]-a[0])) body=body.slice(0,a)+s+body.slice(b);
    if (graphChanged && structure) fail(script.cls,"Separate component and variable structural edits");
    return {rows,body,structure,nodes,graphChanged,normalized};
}
function componentRows(components,links) {
    return [...components.values()].map(f=>{
        if (!links && f.rename) fail(f.n,"Cannot rename on a missing Blueprint");
        return {name:f.name,type:f.type,attach:f.attach,root:f.root,socket:f.socket,classPath:f.classPath,
            old:links?.get(f)?.name??""};
    });
}
function declaration(source) {
    const {cls,components,fields}=parse(source);
    const parent=cls.heritageClauses?.find(c=>c.token===ts.SyntaxKind.ExtendsKeyword)?.types[0]?.getText();
    const interfaces=cls.heritageClauses?.find(c=>c.token===ts.SyntaxKind.ImplementsKeyword)?.types.map(t=>t.getText()) ?? [];
    if (!parent || !cls.name) fail(cls,"Expected a named @BS.Blueprint class with extends");
    let module="";
    if (!parent.startsWith("UE.")) {
        const imp=cls.getSourceFile().statements.find(n=>ts.isImportDeclaration(n) && n.importClause?.name?.text===parent);
        module=imp?.moduleSpecifier.text ?? "";
        if (!/^\.\.?\//.test(module)) fail(cls,"Expected a relative parent script import");
    }
    if (ts.getDecorators(cls).length!==1) fail(cls,"Unsupported class decorators during creation");
    for (const n of cls.members) {
        if (ts.getDecorators(n)?.length && !["Property","Component","RootComponent"].some(k=>decorator(n,k)))
            fail(n,"Unsupported reflected member during creation");
    }
    const nodes=componentRows(components);
    const rows=[...fields.values()].map(({name,type,value,editable,rename,n})=>{
        if (rename) fail(n,"Cannot rename a property on a missing Blueprint");
        return {name,type,value,editable,id:""};
    });
    return {parent,module,interfaces,nodes,rows};
}
module.exports={sync,declaration};
if (require.main===module) {
    try {
        const input=JSON.parse(fs.readFileSync(process.argv[2],"utf8"));
        fs.writeFileSync(process.argv[3],JSON.stringify(input.declaration?declaration(input.desired):sync(input)));
    } catch (e) {
        console.error(e.message);
        process.exitCode=1;
    }
}
