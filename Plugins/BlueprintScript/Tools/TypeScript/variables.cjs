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
const { isDeepStrictEqual } = require("node:util");
const { annotations, fieldSignature, literal, fail } = require("./compiler.cjs");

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
    const fields = new Map(), components = new Map(), functions = new Map(), names = new Set();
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
        const functionDecorator = decorator(n,"Function");
        if (functionDecorator) {
            if (!ts.isMethodDeclaration(n) || !n.body || n.modifiers.some(m => m.kind === ts.SyntaxKind.StaticKeyword))
                fail(n,"Expected an instance function with a body");
            const [{args}] = annotations(n,["Function"]);
            const options = args.length ? args[0] : {};
            if (args.length > 1 || !options || typeof options !== "object" || Array.isArray(options) ||
                Object.keys(options).some(k => !["category","renameFrom"].includes(k)) ||
                ("category" in options && typeof options.category !== "string") ||
                ("renameFrom" in options && (typeof options.renameFrom !== "string" || !options.renameFrom)))
                fail(n,"Invalid function options");
            if (!n.type) fail(n,"Function requires an explicit return type");
            const resultType = n.type.getText();
            if (!["void","number","BS.int32","BS.float","boolean"].includes(resultType))
                fail(n,"Unsupported function return type " + resultType);
            const parameters = n.parameters.map(parameter => {
                if (parameter.initializer) fail(parameter,"Function parameters cannot have default values");
                const signature = fieldSignature(parameter);
                if (!["number","BS.int32","BS.float","boolean"].includes(signature.type))
                    fail(parameter,"Unsupported function parameter type " + signature.type);
                return {name:signature.name,type:signature.type};
            });
            const name = n.name.getText();
            if (!ts.isIdentifier(n.name) || names.has(key(name))) fail(n,"Duplicate or unsupported function name " + name);
            names.add(key(name));
            functions.set(name,{n,dec:functionDecorator,name,returnType:resultType,parameters,
                category:options.category??"",rename:options.renameFrom??""});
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
    return {text,cls,blueprint,fields,components,functions,overrides:opts.overrides ?? {},
        parent:cls.heritageClauses?.map(c=>[c.token,c.types.map(typeIdentity)])};
}

function sameFunctionSignature(a,b) {
    return a.returnType === b.returnType && a.parameters.length === b.parameters.length &&
        a.parameters.every((parameter,index) => parameter.type === b.parameters[index].type &&
            parameter.name === b.parameters[index].name);
}

function sameFunctionTypes(a,b) {
    return a.returnType === b.returnType && a.parameters.length === b.parameters.length &&
        a.parameters.every((parameter,index) => parameter.type === b.parameters[index].type);
}

function matchFunctions(currentRows,scriptFunctions,previous,load) {
    const current = new Map(currentRows.map(row => [row.name,row]));
    const linked = new Map(), taken = new Set();
    const link = (f,b) => {
        if (!b || taken.has(b)) fail(f.n,"Ambiguous function identity");
        linked.set(f,b);
        taken.add(b);
    };
    for (const f of scriptFunctions.values()) {
        if (f.rename && current.has(f.rename) && f.rename !== f.name) {
            if (current.has(f.name)) fail(f.n,"Function rename destination already exists");
            link(f,current.get(f.rename));
            continue;
        }
        const exact = current.get(f.name);
        if (exact) {
            link(f,exact);
            continue;
        }
        if (f.rename) fail(f.n,"Unknown function renameFrom: " + f.rename);
        const prior = currentRows.find(row => row.id && previous[row.id] === f.name);
        if (prior) link(f,prior);
    }
    const missing = currentRows.filter(row => !taken.has(row));
    const added = [...scriptFunctions.values()].filter(f => !linked.has(f));
    if (missing.length && added.length) {
        const matches = [];
        for (const f of added) for (const b of missing)
            if (sameFunctionTypes(f,b)) matches.push([f,b]);
        if (missing.length === 1 && added.length === 1 && matches.length === 1) link(...matches[0]);
        else if (matches.length) fail(matches[0][0].n,"Ambiguous function rename. Specify renameFrom or split changes");
    }
    return {linked,removed:currentRows.filter(row => !taken.has(row) && (!load || row.managed)),
        extra:added.filter(f => !linked.has(f))};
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

function compactOptions(node) {
    if (!ts.isObjectLiteralExpression(node)) return false;
    const file = node.getSourceFile();
    const lineAt = position => file.getLineAndCharacterOfPosition(position).line;
    let lastLine = lineAt(node.getStart());
    for (const property of node.properties) {
        if (lineAt(property.getStart()) === lastLine || compactOptions(property.initializer)) return true;
        lastLine = lineAt(property.end);
    }
    return false;
}

function patch(script,bp,links,nodes,functions) {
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
    const functionStubs = [];
    for (const [f,b] of functions.linked) {
        if (f.name !== b.name) {
            replace(f.n.name,b.name);
            renames.set(f.name,b.name);
        }
        if (f.returnType !== b.returnType) replace(f.n.type,b.returnType);
        if (f.parameters.length !== b.parameters.length)
            fail(f.n,"Function parameter count changed in Blueprint. Split the signature edit from other changes.");
        for (let index = 0; index < f.parameters.length; ++index) {
            const oldParameter = f.n.parameters[index];
            const nextParameter = b.parameters[index];
            if (oldParameter.name.getText() !== nextParameter.name)
                replace(oldParameter.name,nextParameter.name);
            if (oldParameter.type.getText() !== nextParameter.type)
                replace(oldParameter.type,nextParameter.type);
        }
        if (f.category !== b.category) {
            const optionText = b.category ? "{ category: " + JSON.stringify(b.category) + " }" : "";
            const argument = f.dec.expression.arguments[0];
            if (argument) replace(argument,optionText);
            else if (optionText) edit(f.dec.expression.end-1,f.dec.expression.end-1,optionText);
        }
    }
    for (const f of functions.extra) {
        let start=f.n.getStart(), end=f.n.end;
        const line=text.lastIndexOf("\n",start-1)+1;
        if (!text.slice(line,start).trim() && text[end]==="\n") {
            start=line; end++;
            if (text[start-2]==="\n") start--;
        }
        const comments=f.n.getFullText().match(/\/\*[\s\S]*?\*\/|\/\/[^\n]*\n/g)??[];
        edit(start,end,comments.join(" "));
    }
    if (functions.removed.length) {
        const indent=cls.members[0]?.getFullText().match(/\n([ \t]+)\S/)?.[1]??"\t";
        for (const f of functions.removed) {
            const parameters=f.parameters.map(parameter => parameter.name+": "+parameter.type).join(", ");
            const options=f.category?"({ category: "+JSON.stringify(f.category)+" })":"()";
            functionStubs.push(indent+"@BS.Function"+options+"\n"+indent+f.name+"("+parameters+"): "+
                f.returnType+" {\n"+indent+"\tthrow new Error(\"Implement "+f.name+" in TypeScript\");\n"+indent+"}");
        }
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
    if (functionStubs.length) {
        const pos=cls.end-1;
        edit(pos,pos,(text[pos-1]==="\n"?"":"\n")+(cls.members.length?"\n":"")+
            functionStubs.join("\n\n")+"\n");
    }
    const old=script.blueprint.expression.arguments[0], next=bp.blueprint.expression.arguments[0];
    if (old && next && compactOptions(old) && !old.getText().includes("/")) {
        if (old.getText() !== next.getText()) replace(old,next.getText());
    } else if (!isDeepStrictEqual(script.overrides,bp.overrides)) {
        function patchOptions(a,b) {
            if (ts.isObjectLiteralExpression(a) && ts.isObjectLiteralExpression(b)) {
                const byName=new Map(b.properties.map(p=>[p.name.text,p]));
                if (a.properties.length===b.properties.length && a.properties.every(p=>byName.has(p.name.text))) {
                    for (const p of a.properties) patchOptions(p.initializer,byName.get(p.name.text).initializer);
                    return;
                }
            }
            if (isDeepStrictEqual(literal(a),literal(b))) return;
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

function sync(options) {
    const {current,desired,ids={},previous={},load=false}=options;
    const source=desired.replace(/^[ \t]*\/\/ <BS\.Actor> [a-f0-9]{32}[ \t]*\n/im,"")
        .replace(/^[ \t]*\/\/ <\/BS\.Actor>[ \t]*\n/m,"");
    const bp=parse(current+"}\n"), script=parse(source);
    if (JSON.stringify(bp.parent)!==JSON.stringify(script.parent)) fail(script.cls,"Parent or interfaces differ");
    const links=match(bp,script,ids,previous,load);
    const components=match({fields:bp.components},{fields:script.components},ids,previous,load,true);
    const blueprintFunctions=options.functions??[];
    const functionLinks=matchFunctions(blueprintFunctions,script.functions,options.previousFunctions??{},load);
    if (!load) return {source:patch(script,bp,links,components,functionLinks),functions:blueprintFunctions};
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
    const variableStructure=!!(links.extra.length || links.removed.length ||
        [...links.linked].some(([f,b])=>f.name!==b.name || f.type!==b.type || f.editable!==b.editable));
    const functionChanges=!!(functionLinks.extra.length || functionLinks.removed.length ||
        [...functionLinks.linked].some(([f,b])=>f.name!==b.name || !sameFunctionSignature(f,b) || f.category!==b.category));
    let structure=variableStructure || functionChanges;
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
    const functionRows=[...script.functions.values()].map(f=>{
        const b=functionLinks.linked.get(f);
        return {name:f.name,returnType:f.returnType,parameters:f.parameters,category:f.category,
            renameFrom:f.rename,id:b?.id??""};
    });
    for (const [f,b] of functionLinks.linked)
        if (f.name!==b.name || !sameFunctionSignature(f,b) || f.category!==b.category) structure=true;
    const overridesChanged = !isDeepStrictEqual(targets.overrides,bp.overrides);
    if (overridesChanged && structure) fail(script.cls,"Separate structural edits from inherited overrides");
    for (const [a,b,s] of edits.sort((a,b)=>b[0]-a[0])) body=body.slice(0,a)+s+body.slice(b);
    if (graphChanged && structure) fail(script.cls,"Separate component and reflected member structural edits");
    if (variableStructure && functionChanges) fail(script.cls,"Separate function and variable structural edits");
    return {rows,functions:functionRows,removedFunctions:functionLinks.removed.map(f=>f.id),
        body,structure,variableStructure,functionChanges,nodes,graphChanged,normalized,
        ...(overridesChanged ? {overrides:targets.overrides} : {})};
}
function componentRows(components,links) {
    return [...components.values()].map(f=>{
        if (!links && f.rename) fail(f.n,"Cannot rename on a missing Blueprint");
        return {name:f.name,type:f.type,attach:f.attach,root:f.root,socket:f.socket,classPath:f.classPath,
            old:links?.get(f)?.name??""};
    });
}
function declaration(source) {
    const {cls,components,fields,functions}=parse(source);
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
        if (ts.getDecorators(n)?.length && !["Property","Component","RootComponent","Function"].some(k=>decorator(n,k)))
            fail(n,"Unsupported reflected member during creation");
    }
    const nodes=componentRows(components);
    const rows=[...fields.values()].map(({name,type,value,editable,rename,n})=>{
        if (rename) fail(n,"Cannot rename a property on a missing Blueprint");
        return {name,type,value,editable,id:""};
    });
    const methods=[...functions.values()].map(({name,returnType,parameters,category,rename,n})=>{
        if (rename) fail(n,"Cannot rename a function on a missing Blueprint");
        return {name,returnType,parameters,category,id:""};
    });
    return {parent,module,interfaces,nodes,rows,functions:methods};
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
