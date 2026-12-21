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
const { annotations, fieldSignature, literal, fail, componentTable } = require("./compiler.cjs");

const decorator = (n, kind) => ts.getDecorators(n)?.find(d =>
    ts.isCallExpression(d.expression) && d.expression.expression.getText() === "BS." + kind);
const same = (a,b) => a.type === b.type && isDeepStrictEqual(a.value,b.value) && a.editable === b.editable;
const axes={"BS.Vector":"X Y Z","BS.Rotator":"Pitch Yaw Roll","BS.LinearColor":"R G B A"};
const graphKinds = ["event","construction","function","override","interface","macro","subgraph"];
const methodGraphKinds = ["function","override","interface"];
const graphKey = ({kind,parent = [],name}) => JSON.stringify([kind,...parent,name]);
const table = value => value !== null && typeof value === "object" && !Array.isArray(value);
const named = value => typeof value === "string" && value.length > 0;
const ownerMatches = (left, right) => left === right || (left && right &&
    ((left.startsWith("UE.") && right.startsWith("/Script/") && right.endsWith(left.slice(2))) ||
     (right.startsWith("UE.") && left.startsWith("/Script/") && left.endsWith(right.slice(2)))));

function methodGraphIdentity(method, known) {
    if (!ts.isMethodDeclaration(method) || !ts.isIdentifier(method.name)) return undefined;
    const name = method.name.text;
    if (decorator(method,"Function")) return { kind:"function", name };
    const implement = decorator(method,"Implement");
    if (implement) {
        const owner = implement.expression.arguments[0]?.getText();
        return { kind:"interface", name, owner };
    }
    const override = decorator(method,"Override");
    if (override) {
        const declaration = override.expression.arguments[0];
        const owner = declaration && ts.isCallExpression(declaration) &&
            declaration.expression.getText() === "BS.Native" ? declaration.arguments[0]?.getText() : undefined;
        return { kind:known?.kind === "interface" ? "interface" : "override", name, owner:owner ?? known?.owner };
    }
}

function readGraphLiteral(node) {
    function visit(value) {
        if (ts.isObjectLiteralExpression(value)) {
            const names = new Set();
            for (const prop of value.properties) {
                if (!ts.isPropertyAssignment(prop) ||
                    !(ts.isIdentifier(prop.name) || ts.isStringLiteralLike(prop.name) || ts.isNumericLiteral(prop.name)))
                    fail(prop,"Expected a graph table field");
                if (names.has(prop.name.text)) fail(prop,"Duplicate graph table field " + prop.name.text);
                names.add(prop.name.text);
                visit(prop.initializer);
            }
        } else if (ts.isArrayLiteralExpression(value)) {
            for (const element of value.elements) visit(element);
        }
    }
    visit(node);
    return literal(node);
}

function validateGraphTable(graph, dec) {
    const fields = ["kind","name","parent","owner","schema","nodes","links"];
    if (Object.keys(graph).some(name => !fields.includes(name))) fail(dec,"Unknown Blueprint graph field");
    if (typeof graph.nodes === "string") {
        if (graph.links !== undefined) fail(dec,"Native node text cannot include a links table");
        return;
    }
    if (!table(graph.nodes) || (graph.links !== undefined && !table(graph.links)))
        fail(dec,"Blueprint graph requires a nodes table and optional links table");
    const endpoint = pin => named(pin) && pin.indexOf(".") > 0 && pin.indexOf(".") < pin.length - 1 &&
        Object.hasOwn(graph.nodes,pin.slice(0,pin.indexOf(".")));
    for (const [name,node] of Object.entries(graph.nodes)) {
        if (!name || name.includes(".") || !table(node) || !named(node.type))
            fail(dec,"Invalid Blueprint graph node " + name);
    }
    for (const [from,to] of Object.entries(graph.links ?? {})) {
        const targets = Array.isArray(to) ? to : [to];
        if (!endpoint(from) || !targets.length || !targets.every(endpoint) || new Set(targets).size !== targets.length)
            fail(dec,"Invalid Blueprint graph link " + from);
    }
}

function readGraphs(cls, knownGraphs) {
    const graphs = new Map();
    const hosts = [cls, ...cls.members];
    for (const host of hosts) for (const dec of ts.getDecorators(host) ?? []) {
        if (dec.expression.expression?.getText() !== "BS.GraphData") continue;
        const graph = dec.expression.arguments.length === 1 ? readGraphLiteral(dec.expression.arguments[0]) : undefined;
        if (!table(graph)) fail(dec,"Invalid Blueprint graph data");
        if (host !== cls) {
            const known = knownGraphs.find(item => item.name === host.name?.getText() &&
                methodGraphKinds.includes(item.kind) && !item.parent?.length);
            const method = methodGraphIdentity(host,known);
            if (!method || (graph.name !== undefined && graph.name !== method.name) ||
                (graph.kind !== undefined && graph.kind !== method.kind &&
                    !(graph.kind === "interface" && decorator(host,"Override"))) || graph.parent?.length)
                fail(dec,"Function graph data must be attached to its matching reflected method");
            graph.kind ??= method.kind;
            graph.name ??= method.name;
            graph.owner ??= graph.kind === method.kind ? method.owner : known?.owner;
            if (graph.owner === undefined) delete graph.owner;
        }
        if (!named(graph.name) || !graphKinds.includes(graph.kind) ||
            (graph.parent !== undefined && (!Array.isArray(graph.parent) || !graph.parent.every(named))) ||
            (graph.owner !== undefined && !named(graph.owner)) || (graph.schema !== undefined && !named(graph.schema)))
            fail(dec,"Invalid Blueprint graph data");
        validateGraphTable(graph,dec);
        if (table(graph.nodes) && !Object.keys(graph.links ?? {}).length) delete graph.links;
        const id = graphKey(graph);
        if (graphs.has(id)) fail(dec,"Duplicate Blueprint graph " + graph.name);
        graphs.set(id,{dec,graph,host});
    }
    return graphs;
}

function graphSource(graph, indent="", method) {
    const lines = [indent+"@BS.GraphData({"];
    const field = (name,value) => {
        if (value !== undefined) lines.push(indent+"\t"+name+": "+JSON.stringify(value)+",");
    };
    const native = typeof graph.nodes === "string";
    if (native || method?.kind !== graph.kind) field("kind",graph.kind);
    if (native || method?.name !== graph.name) field("name",graph.name);
    field("parent",graph.parent);
    if (native || !ownerMatches(method?.owner,graph.owner)) field("owner",graph.owner);
    field("schema",graph.schema);
    if (native) {
        const nodes = graph.nodes.replaceAll("\\", "\\\\").replaceAll("`", "\\`").replaceAll("${", "\\${");
        lines.push(indent+"\tnodes: `" + nodes + "`,");
    } else {
        const writeTable = (name,entries,format) => {
            if (!entries.length) {
                lines.push(indent+"\t"+name+": {},");
                return;
            }
            lines.push(indent+"\t"+name+": {");
            for (const [key,value] of entries) {
                const label=/^[A-Za-z_$][\w$]*$/.test(key) ? key : JSON.stringify(key);
                lines.push(indent+"\t\t"+label+": "+format(value)+",");
            }
            lines.push(indent+"\t},");
        };
        const inline = value => Array.isArray(value) ? "["+value.map(inline).join(", ")+"]" : table(value) ?
            "{ "+Object.entries(value).map(([key,item]) => {
                const label=/^[A-Za-z_$][\w$]*$/.test(key) ? key : JSON.stringify(key);
                return label+": "+inline(item);
            }).join(", ")+" }" : JSON.stringify(value);
        function nodeSource(node) {
            const compact = inline(node);
            if (compact.length <= 116) return compact;
            return "{\n"+Object.entries(node).map(([key,value]) =>
                indent+"\t\t\t"+key+": "+inline(value)+",").join("\n")+"\n"+indent+"\t\t}";
        }
        writeTable("nodes",Object.entries(graph.nodes),nodeSource);
        if (Object.keys(graph.links ?? {}).length) writeTable("links",Object.entries(graph.links),inline);
    }
    lines.push(indent+"})");
    return lines.join("\n");
}

function sameGraph(left,right) {
    if (!left || !right) return false;
    const {owner:leftOwner,schema:leftSchema,...leftTable} = left;
    const {owner:rightOwner,schema:rightSchema,...rightTable} = right;
    return (!leftOwner || !rightOwner || ownerMatches(leftOwner,rightOwner)) &&
        (!leftSchema || !rightSchema || leftSchema === rightSchema) && isDeepStrictEqual(leftTable,rightTable);
}

function patchGraphs(script,graphs,removedMethods,edit,replace) {
    const {cls,text} = script;
    const remaining = new Map(graphs.map(graph => [graphKey(graph),graph]));
    const graphMethod = graph => {
        if (!graph || !methodGraphKinds.includes(graph.kind) || graph.parent?.length) return undefined;
        const kinds = graph.kind === "function" ? ["Function"] : graph.kind === "override" ? ["Override"] : ["Implement","Override"];
        return cls.members.find(member => ts.isMethodDeclaration(member) && ts.isIdentifier(member.name) &&
            member.name.text === graph.name && !removedMethods.has(member) && kinds.some(kind=>decorator(member,kind)));
    };
    const graphIndent = node => {
        const line = text.lastIndexOf("\n",node.getStart()-1)+1;
        return text.slice(line,node.getStart()).match(/^[ \t]*/)?.[0] ?? "";
    };
    const attachToMethod = (graph,member) => {
        const indent=graphIndent(member);
        const start=member.getStart();
        edit(start,start,graphSource(graph,indent,methodGraphIdentity(member)).slice(indent.length)+"\n"+indent);
    };
    const removeDecorator = dec => {
        const start=dec.getStart();
        const line=text.lastIndexOf("\n",start-1)+1;
        if (!text.slice(line,start).trim() && text[dec.end]==="\n") edit(line,dec.end+1,"");
        else edit(start,dec.end,"");
    };
    for (const [id,{dec,graph,host}] of script.graphs) {
        if (removedMethods.has(host)) continue;
        const current = remaining.get(id);
        if (current) {
            const target = graphMethod(current);
            if (target && script.cls === host) {
                removeDecorator(dec);
                attachToMethod(current,target);
            } else if (!sameGraph(graph,current)) {
                const indent=graphIndent(dec);
                const method=host===cls ? undefined : methodGraphIdentity(host);
                replace(dec,graphSource(current,indent,method).slice(indent.length));
            }
            remaining.delete(id);
        } else removeDecorator(dec);
    }
    if (!remaining.size) return;
    const classGraphSources=[];
    for (const graph of remaining.values()) {
        const method=graphMethod(graph);
        if (method) attachToMethod(graph,method);
        else classGraphSources.push(graphSource(graph));
    }
    if (classGraphSources.length) {
        const token = cls.modifiers?.find(n => n.kind === ts.SyntaxKind.ExportKeyword) ??
            cls.getChildren().find(n => n.kind === ts.SyntaxKind.ClassKeyword);
        const classStart = token.getStart();
        edit(classStart,classStart,classGraphSources.join("\n")+"\n");
    }
}

function graphStub(member) {
    const statements = member.n.body.statements;
    if (statements.length !== 1 || !ts.isThrowStatement(statements[0])) return false;
    const expression = statements[0].expression;
    return ts.isNewExpression(expression) && ts.isIdentifier(expression.expression) &&
        expression.expression.text === "Error" && expression.arguments?.length === 1 &&
        ts.isStringLiteral(expression.arguments[0]) &&
        expression.arguments[0].text === "Implement "+member.name+" in TypeScript";
}

function propertyValue(n,type,input) {
    const invalid=()=>fail(n,"Invalid default for "+type);
    const assetType=/^BS\.(Struct|Enum|Object|Class)<"\/[\w/]+\.\w+">$/.exec(type);
    if (assetType) {
        if (input===undefined) return null;
        if (["Object","Class"].includes(assetType[1])) {
            if (input===null || (typeof input==="string" && /^\/[\w/]+\.\w+$/.test(input))) return input;
        } else if (typeof input==="string" && input && !/[\r\n\0]/.test(input)) return input;
        else if (assetType[1]==="Struct" && input && typeof input==="object" && !Array.isArray(input)) return input;
        invalid();
    }
    const container=/^BS\.(Set|Map)<([\w.]+(?:<"\/[\w/]+\.\w+">)?)(?:,\s*(BS\.Name|BS\.int32))?>$/.exec(type);
    if (container || type.endsWith("[]")) {
        const inner=container?.[2]??type.slice(0,-2);
        if (!/^[\w.]+(?:<"\/[\w/]+\.\w+">)?$/.test(inner)) invalid();
        propertyValue(n,inner,undefined);
        if (container?.[1]==="Map") {
            if (input===undefined) return {};
            if (!input || typeof input!=="object" || Array.isArray(input)) invalid();
            const entries=Object.entries(input);
            const keyType=container[3];
            if (keyType==="BS.int32" && entries.some(([k])=>String(propertyValue(n,keyType,Number(k)))!==k)) invalid();
            if (keyType==="BS.Name" && new Set(entries.map(([k])=>propertyValue(n,keyType,k).toLowerCase())).size!==entries.length) invalid();
            return Object.fromEntries(entries.map(([k,v])=>[keyType==="BS.Name"?propertyValue(n,keyType,k):k,propertyValue(n,inner,v)]));
        }
        if (container && (container[3] || !["string","BS.Name","BS.int32"].includes(inner))) invalid();
        if (input===undefined) return [];
        if (!Array.isArray(input)) invalid();
        const items=input.map(v=>propertyValue(n,inner,v));
        if (container) {
            if (new Set(items.map(v=>inner==="BS.Name"?String(v).toLowerCase():v)).size!==items.length) invalid();
            items.sort();
        }
        return items;
    }
    if (Object.hasOwn(axes,type)) {
        if (input===undefined) return {};
        if (!input || typeof input!=="object" || Array.isArray(input)) invalid();
        const result={};
        for (const [k,v] of Object.entries(input)) {
            if (!axes[type].split(" ").includes(k) || !Number.isFinite(v)) invalid();
            if (v) result[k]=propertyValue(n,type==="BS.LinearColor"?"BS.float":"number",v);
        }
        return result;
    }
    if (type==="BS.SoftObject") {
        if (input==null) return null;
        if (typeof input!=="string" || !/^\/[\w/]+\.\w+$/.test(input)) invalid();
        return input;
    }
    if (type==="string" || type==="BS.Name") {
        if (input===undefined) return "";
        if (typeof input!=="string" || input.includes("\0") || (type==="BS.Name" && input.length>=1024)) invalid();
        return type==="BS.Name" && /^none$/i.test(input)?"":input;
    }
    if (type==="boolean") return input===undefined?false:typeof input==="boolean"?input:invalid();
    if (!["number","BS.int32","BS.float"].includes(type)) fail(n,"Unsupported type "+type);
    if (input===undefined) return 0;
    if (!Number.isFinite(input) || (type==="BS.int32" && (!Number.isInteger(input)||input<-2147483648||input>2147483647))) invalid();
    if (type==="BS.float" && !Number.isFinite(Math.fround(input))) invalid();
    return type==="BS.float"?Math.fround(input):input;
}
const key = (n) => n.toLowerCase();

function parse(text,componentNames=[],knownGraphs=[]) {
    const file = ts.createSourceFile("Blueprint.ts",text,ts.ScriptTarget.Latest,true);
    if (file.parseDiagnostics.length) {
        const d = file.parseDiagnostics[0], pos = file.getLineAndCharacterOfPosition(d.start);
        throw Error("Blueprint.ts(" + (pos.line+1) + "," + (pos.character+1) + "): " + d.messageText);
    }
    const classes = file.statements.filter(n => ts.isClassDeclaration(n) && decorator(n,"Blueprint"));
    if (classes.length !== 1) throw Error("Expected one @BS.Blueprint class");
    const cls = classes[0], blueprint = decorator(cls,"Blueprint");
    const tags=annotations(cls,["Blueprint","ClassSettings","Defaults","ComponentDefaults","GraphData"]);
    const blueprintAnnotation=tags.find(d=>d.kind==="Blueprint");
    const settingTag=tags.find(d=>d.kind==="ClassSettings");
    const settings=settingTag ? settingTag.args[0] : {};
    if (tags.filter(d=>d.kind==="ClassSettings").length>1 || (settingTag && settingTag.args.length!==1) ||
        !settings || typeof settings!=="object" || Array.isArray(settings))
        fail(cls,"Expected one ClassSettings object");
    for (const [k,v] of Object.entries(settings)) {
        if (["description","category","parentPath","displayName","namespace"].includes(k) && typeof v==="string") continue;
        if (["abstract","constant","deprecated","runOnDrag","runInSequencer"].includes(k) && typeof v==="boolean") continue;
        if (k==="hideCategories" && Array.isArray(v) && v.every(x=>typeof x==="string" && x.trim())) continue;
        if (k==="categoryOrder" && Array.isArray(v) && v.every(x=>typeof x==="string" && x.trim()) &&
            new Set(v.map(x=>x.toLowerCase())).size===v.length) continue;
        if (k==="interfacePaths" && v && typeof v==="object" && !Array.isArray(v) &&
            Object.values(v).every(p=>typeof p==="string")) continue;
        fail(cls,"Invalid class setting: "+k);
    }
    const opts = blueprintAnnotation.args[0] ?? {};
    if (Object.keys(opts).some(k=>k!=="overrides")) fail(cls,"Unsupported Blueprint options");
    const graphs = readGraphs(cls,knownGraphs);
    const fields = new Map(), components = new Map(), functions = new Map(), names = new Set();
    const overrides=opts.overrides??{}, inherited=new Map();
    let modern=false, legacy=!!opts.overrides;
    for (const n of cls.members) {
        const field=ts.isPropertyDeclaration(n);
        const own=decorator(n,"Field")||decorator(n,"Method");
        const over=decorator(n,"Override");
        if (own || over) {
            if (!n.name || !ts.isIdentifier(n.name) || names.has(key(n.name.text)) ||
                n.modifiers.some(m=>m.kind===ts.SyntaxKind.StaticKeyword)) fail(n,"Invalid or duplicate member");
            const name=n.name.text;
            names.add(key(name));
            if (own) {
                if (own.expression.arguments.length || ts.getDecorators(n).length!==1 ||
                    (field?!decorator(n,"Field"):!ts.isMethodDeclaration(n)||!decorator(n,"Method"))) fail(n,"Invalid script member");
                modern=true;
                continue;
            }
            if (!field) {
                if (!ts.isMethodDeclaration(n) || !n.body || decorator(n,"Function")) fail(n,"Invalid override method");
                if (!over.expression.arguments.length) modern=true;
                continue;
            }
            if (!n.initializer || over.expression.arguments.length || ts.getDecorators(n).length!==1) fail(n,"Expected @BS.Override() with a value");
            const value=literal(n.initializer);
            const group=componentNames.includes(name) || (!n.type && ts.isObjectLiteralExpression(n.initializer) && !componentNames.includes("property:"+name))
                ?"components":"properties";
            if (group==="components" && (!ts.isObjectLiteralExpression(n.initializer) ||
                ["Type","AttachTo","Socket","ClassPath"].some(k=>Object.hasOwn(value,k)))) fail(n,"Inherited components only accept property overrides");
            if (Object.hasOwn(overrides[group]??{},name)) fail(n,"Duplicate override");
            (overrides[group]??={})[name]=value;
            inherited.set(name,{n,group,value});
            modern=true;
            continue;
        }
        if (ts.isPropertyDeclaration(n)) {
            for (const d of ts.getDecorators(n)??[]) {
                if (d.expression.getText().startsWith("BS.") &&
                    (!ts.isCallExpression(d.expression) || !/^BS\.(Property|Component|RootComponent|Dispatcher)$/.test(d.expression.expression.getText())))
                    fail(d,"Unknown BS field decorator");
            }
        }
        if (decorator(n,"RootComponent") || decorator(n,"Component")) {
            if (field && n.initializer && ts.isIdentifier(n.name)) {
                const table=componentTable(n), name=n.name.text, root=!!decorator(n,"RootComponent");
                const [d]=annotations(n,["Component","RootComponent"]);
                if (ts.getDecorators(n).length!==1 || d.args.length>1 || Object.keys(d.args[0]??{}).some(k=>k!=="renameFrom") ||
                    names.has(key(name)) || (root && table.attachTo) || (table.socket && !table.attachTo)) fail(n,"Invalid component table");
                names.add(key(name));
                if (Object.keys(table.props).length) (overrides.components??={})[name]={...table.props};
                components.set(name,{n,name,root,table,dec:decorator(n,d.kind),type:table.type,attach:table.attachTo??"",
                    socket:table.socket??"",classPath:table.classPath??"",rename:d.args[0]?.renameFrom});
                modern=true;
                continue;
            }
            legacy=true;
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
            const memberDecorators=annotations(n,["Function","GraphData"]);
            const functionAnnotations=memberDecorators.filter(item=>item.kind==="Function");
            if (functionAnnotations.length!==1 || memberDecorators.filter(item=>item.kind==="GraphData").length>1)
                fail(n,"Invalid function graph metadata");
            const {args} = functionAnnotations[0];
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
            Object.keys(options).some(k=>!["id","editable","renameFrom","category","tooltip","readOnly","private","replicated","repNotify","replicationCondition","exposeOnSpawn","clampMin","clampMax"].includes(k)) ||
            ["repNotify","replicationCondition"].some(k=>k in options && (typeof options[k]!=="string" || !options[k])) ||
            (options.replicated && options.repNotify) ||
            (options.replicationCondition && !options.replicated && !options.repNotify) ||
            ["category","tooltip"].some(k=>k in options && typeof options[k]!=="string") ||
            ["readOnly","private","replicated","exposeOnSpawn"].some(k=>k in options && typeof options[k]!=="boolean") ||
            ["clampMin","clampMax"].some(k=>k in options && !Number.isFinite(options[k])) ||
            (options.clampMin > options.clampMax) ||
            (options.exposeOnSpawn && (!options.editable || options.readOnly || options.private)) ||
            ("editable" in options && typeof options.editable!=="boolean") ||
            ("renameFrom" in options && (typeof options.renameFrom!=="string" || !options.renameFrom)) ||
            ("id" in options && !/^[a-f0-9]{32}$/i.test(options.id))) fail(n,"Invalid property options");
        const f = fieldSignature(n), name=f.name;
        const type=f.type==="BS.double"?"number":f.type.replace(
            /^(BS\.(?:Struct|Enum|Object|Class))<\s*(['"])(\/[\w/]+\.\w+)\2\s*>$/,
            '$1<"$3">');
        const value=propertyValue(n,type,f.default);
        if (names.has(key(name))) fail(n,"Duplicate name " + name);
        names.add(key(name));
        const metadata=Object.fromEntries(Object.entries(options).filter(([k,v])=>!["id","editable","renameFrom"].includes(k) && v!==false && v!==""));
        fields.set(name,{n,dec,name,type,editable:!!options.editable,metadata,rename:options.renameFrom,
            value:type==="boolean"?Number(value):value});
    }
    function typeIdentity(t) {
        const name=t.getText();
        const imp=file.statements.find(n=>ts.isImportDeclaration(n) && n.importClause?.name?.text===name);
        return imp ? imp.moduleSpecifier.text : name;
    }
    if (legacy && (inherited.size || [...components.values()].some(c=>c.table))) fail(cls,"Do not mix legacy defaults and component tables");
    return {text,cls,blueprint,settings,fields,components,functions,overrides,inherited,modern:modern&&!legacy,legacy,graphs,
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

function patch(script,bp,links,nodes,functions,graphs,priorSource) {
    const {text,cls} = script, edits=[], renames=new Map();
    const edit = (start,end,s)=>edits.push({start,end,s});
    const replace = (n,s)=>edit(n.getStart(),n.end,s);
    if (!isDeepStrictEqual(script.settings,bp.settings)) {
        const old=decorator(cls,"ClassSettings"), next=decorator(bp.cls,"ClassSettings");
        if (old) {
            if (/\/\*|\/\//.test(old.getText().replace(/"(?:[^"\\]|\\.)*"/g,""))) fail(old,"Preserve commented class settings manually");
            replace(old,next?.getText()??"");
        } else if (next) {
            let spelling=next.getText();
            if (priorSource) {
                const file=ts.createSourceFile("Previous.ts",priorSource,ts.ScriptTarget.Latest,true);
                const cls=file.statements.find(n=>ts.isClassDeclaration(n) && decorator(n,"Blueprint"));
                const tag=cls && decorator(cls,"ClassSettings");
                const args=tag?.expression.arguments;
                if (!file.parseDiagnostics.length && args?.length===1 &&
                    isDeepStrictEqual(literal(args[0]),bp.settings)) spelling=tag.getText();
            }
            edit(script.blueprint.end,script.blueprint.end,"\n"+spelling);
        }
    }
    if (!isDeepStrictEqual(script.parent,bp.parent)) {
        const a=cls.heritageClauses,b=bp.cls.heritageClauses;
        if (!a?.length || !b?.length || /\/\*|\/\//.test(text.slice(a[0].getStart(),a.end)))
            fail(cls,"Cannot safely rewrite class heritage");
        const imports=c=>c.getSourceFile().statements.filter(n=>ts.isImportDeclaration(n) && n.importClause?.name);
        const parent=c=>c.heritageClauses.find(h=>h.token===ts.SyntaxKind.ExtendsKeyword)?.types[0].getText();
        const old=imports(cls).find(n=>n.importClause.name.text===parent(cls));
        const next=imports(bp.cls).find(n=>n.importClause.name.text===parent(bp.cls));
        let header=bp.text.slice(b[0].getStart(),b.end);
        if (next && old) {
            header=header.replace(parent(bp.cls),parent(cls));
            replace(old.moduleSpecifier,next.moduleSpecifier.getText());
        } else if (next) {
            if (imports(cls).some(n=>n.importClause.name.text===parent(bp.cls))) fail(cls,"Parent import collision");
            edit(0,0,next.getText()+"\n");
        } else if (old && !old.importClause.namedBindings &&
            !text.slice(a.end).includes(parent(cls))) replace(old,"");
        edit(a[0].getStart(),a.end,header);
    }
    const format=v=>JSON.stringify(v,null,"\t").replace(/\n/g,"\n\t");
    const tableText=b=>{
        const parts=["Type: "+b.type];
        if (b.classPath) parts.push("ClassPath: "+JSON.stringify(b.classPath));
        if (b.attach) parts.push("AttachTo: this."+b.attach);
        if (b.socket) parts.push("Socket: "+JSON.stringify(b.socket));
        for (const [k,v] of Object.entries(bp.overrides.components?.[b.name]??{}))
            parts.push(JSON.stringify(k)+": "+format(v).replace(/\n/g,"\n\t"));
        return "{\n\t\t"+parts.join(",\n\t\t")+"\n\t}";
    };
    const componentText=b=>"@BS."+(b.root?"RootComponent":"Component")+"()\n\t"+b.name+" = "+tableText(b)+";";
    function updateValue(n,wanted) {
        if (ts.isObjectLiteralExpression(n) && ts.isObjectLiteralExpression(wanted)) {
            const map=new Map(wanted.properties.map(p=>[p.name.text,p.initializer]));
            if (n.properties.length===map.size && n.properties.every(p=>map.has(p.name.text))) {
                for (const p of n.properties) updateValue(p.initializer,map.get(p.name.text));
                return;
            }
        }
        if (n.getText()===wanted.getText()) return;
        if (/\/[/*]/.test(n.getText())) fail(n,"Preserve comments before changing table structure");
        replace(n,wanted.getText());
    }
    for (const [f,b] of nodes.linked) {
        if (script.modern && !f.table) { replace(f.n,componentText(b)); continue; }
        if (f.name!==b.name) { replace(f.n.name,b.name); renames.set(f.name,b.name); }
        if (f.table) {
            if (f.root!==b.root || f.rename) replace(f.dec,"@BS."+(b.root?"RootComponent":"Component")+"()");
            if (f.type!==b.type || f.attach!==b.attach || f.socket!==b.socket || f.classPath!==b.classPath ||
                !isDeepStrictEqual({...f.table.props},bp.overrides.components?.[b.name]??{})) {
                const target=ts.createSourceFile("table.ts","const t="+tableText(b),ts.ScriptTarget.Latest,true);
                updateValue(f.n.initializer,target.statements[0].declarationList.declarations[0].initializer);
            }
            continue;
        }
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
        if (!isDeepStrictEqual(f.value,b.value) || (f.type!==b.type && n.initializer)) {
            const literal = b.n.initializer?.getText() ?? JSON.stringify(propertyValue(n,b.type,undefined));
            if (n.initializer) {
                if (!b.n.initializer && !text.slice(n.type.end,n.initializer.end).includes("/")) {
                    edit(n.type.end,n.initializer.end,"");
                    if (!n.exclamationToken) edit(n.name.end,n.name.end,"!");
                } else replace(n.initializer,literal);
            } else if (b.n.initializer) {
                if (n.exclamationToken) replace(n.exclamationToken,"");
                edit(n.type.end,n.type.end," = "+literal);
            }
        }
        const arg = f.dec.expression.arguments[0];
        const settings = {...(b.editable ? {editable:true} : {}),...b.metadata};
        const settingsText = Object.keys(b.metadata).length ? format(settings) : b.editable ? "{ editable: true }" : "";
        if (arg && (f.rename || f.editable!==b.editable || !isDeepStrictEqual(f.metadata,b.metadata) || arg.properties.some(p=>p.name.text==="id"))) {
            const comments = arg.getText().match(/\/\*[\s\S]*?\*\/|\/\/[^\n]*\n/g) ?? [];
            replace(arg,comments.join(" ") + settingsText);
        } else if (!arg && settingsText) edit(f.dec.end-1,f.dec.end-1,settingsText);
    }
    const functionStubs = [], attachedGraphs = new Set();
    for (const [f,b] of functions.linked) {
        if (f.name !== b.name) {
            replace(f.n.name,b.name);
            renames.set(f.name,b.name);
        }
        if (f.returnType !== b.returnType) replace(f.n.type,b.returnType);
        if (f.parameters.length < b.parameters.length) {
            const prefixMatches = f.parameters.every((parameter,index) =>
                parameter.name === b.parameters[index].name && parameter.type === b.parameters[index].type);
            if (!prefixMatches) fail(f.n,"Blueprint signature additions must follow the existing parameters.");
            const parameters = f.n.parameters;
            const separator = parameters.length && !parameters.hasTrailingComma ? ", " : parameters.length ? " " : "";
            const appended = b.parameters.slice(parameters.length).map(parameter => parameter.name + ": " + parameter.type);
            edit(parameters.end, parameters.end, separator + appended.join(", "));
        } else if (f.parameters.length > b.parameters.length) {
            fail(f.n,"Blueprint removed a parameter. Update the script signature and its references before exporting.");
        }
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
    const removedMethods=new Set(functions.extra.map(f=>f.n));
    for (const f of functions.extra) {
        let start=f.n.getStart(), end=f.n.end;
        const line=text.lastIndexOf("\n",start-1)+1;
        if (!text.slice(line,start).trim() && text[end]==="\n") {
            start=line; end++;
            if (text[start-2]==="\n") start--;
        }
        const methodText=f.n.getFullText();
        const nativeDecorators=(ts.getDecorators(f.n)??[]).filter(dec=>dec.expression.expression?.getText()==="BS.GraphData");
        let preservedText=methodText;
        for (const dec of nativeDecorators.reverse())
            preservedText=preservedText.slice(0,dec.getStart()-f.n.getFullStart())+preservedText.slice(dec.end-f.n.getFullStart());
        const comments=preservedText.match(/\/\*[\s\S]*?\*\/|\/\/[^\n]*\n/g)??[];
        edit(start,end,comments.join(" "));
    }
    if (functions.removed.length) {
        const indent=cls.members[0]?.getFullText().match(/\n([ \t]+)\S/)?.[1]??"\t";
        for (const f of functions.removed) {
            const parameters=f.parameters.map(parameter => parameter.name+": "+parameter.type).join(", ");
            const options=f.category?"({ category: "+JSON.stringify(f.category)+" })":"()";
            const graph=graphs?.find(graph=>graph.kind==="function" && !graph.parent?.length && graph.name===f.name);
            if (graph) attachedGraphs.add(graph);
            const data=graph?graphSource(graph,indent,{kind:"function",name:f.name})+"\n":"";
            functionStubs.push(data+indent+"@BS.Function"+options+"\n"+indent+f.name+"("+parameters+"): "+
                f.returnType+" {\n"+indent+"\tthrow new Error(\"Implement "+f.name+" in TypeScript\");\n"+indent+"}");
        }
    }
    const removedFields=new Set(links.extra.map(field=>field.name));
    function visit(n) {
        if (removedMethods.has(n)) return;
        if (ts.isPropertyDeclaration(n) && script.components.get(n.name.getText())?.table) return;
        if (ts.isPropertyAccessExpression(n) && n.expression.kind===ts.SyntaxKind.ThisKeyword) {
            if (renames.has(n.name.text)) replace(n.name,renames.get(n.name.text));
            else if (removedFields.has(n.name.text))
                fail(n,"Blueprint member "+n.name.text+" is missing from the asset and is still used by the script");
        }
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
        const lines=links.removed.map(b=>indent+(script.modern && bp.components.has(b.name)?componentText(b):b.n.getText()).replace(/\n\t/g,"\n"+indent));
        edit(pos,pos,(text[pos-1]==="\n"?"":"\n")+(cls.members.length?"\n":"")+lines.join("\n\n")+"\n");
    }
    if (functionStubs.length) {
        const pos=cls.end-1;
        edit(pos,pos,(text[pos-1]==="\n"?"":"\n")+(cls.members.length?"\n":"")+
            functionStubs.join("\n\n")+"\n");
    }
    const old=script.blueprint.expression.arguments[0], next=bp.blueprint.expression.arguments[0];
    if (script.modern) {
        if (old) replace(old,"");
        const pending=new Map(script.inherited);
        for (const group of ["properties","components"]) for (const [name,value] of Object.entries(bp.overrides[group]??{})) {
            if (group==="components" && bp.components.has(name)) continue;
            const prev=pending.get(name);
            if (prev) {
                pending.delete(name);
                if (!isDeepStrictEqual(prev.value,value)) {
                    const target=ts.createSourceFile("override.ts","const t="+format(value),ts.ScriptTarget.Latest,true);
                    updateValue(prev.n.initializer,target.statements[0].declarationList.declarations[0].initializer);
                }
            } else {
                if (cls.members.some(n=>n.name?.getText()===name)) fail(cls,"Override collision: "+name);
                edit(cls.end-1,cls.end-1,"\n\t@BS.Override()\n\toverride "+name+" = "+format(value)+";\n");
            }
        }
        for (const {n} of pending.values()) {
            if (/\/[/*]/.test(n.getText())) fail(n,"Cannot remove commented override safely");
            replace(n,"");
        }
    } else if (old && next && compactOptions(old) && !old.getText().includes("/")) {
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
    if (graphs) patchGraphs(script,graphs.filter(graph=>!attachedGraphs.has(graph)),removedMethods,edit,replace);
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

function checkAccess(cls,{propertyAccess={},allowedOverrides}) {
    function visit(n) {
        if ((ts.isPropertyAccessExpression(n)||ts.isElementAccessExpression(n)) &&
            (n.expression.kind===ts.SyntaxKind.ThisKeyword || n.expression.getText()==="Self")) {
            const name=ts.isPropertyAccessExpression(n)?n.name.text:n.argumentExpression?.text;
            if (Object.hasOwn(propertyAccess,name)) {
                let ref=n;
                while (ts.isParenthesizedExpression(ref.parent)||ts.isNonNullExpression(ref.parent)) ref=ref.parent;
                const p=ref.parent;
                const writing=(ts.isBinaryExpression(p) && p.left===ref && ts.isAssignmentOperator(p.operatorToken.kind)) ||
                    ts.isDeleteExpression(p) || ts.isPostfixUnaryExpression(p) ||
                    (ts.isPrefixUnaryExpression(p) && [ts.SyntaxKind.PlusPlusToken,ts.SyntaxKind.MinusMinusToken].includes(p.operator));
                if (propertyAccess[name]==="hidden" || (writing && propertyAccess[name]!=="write"))
                    fail(n,"UE property "+name+" does not allow "+(writing?"writing":"reading"));
            }
        }
        ts.forEachChild(n,visit);
    }
    for (const n of cls.members) {
        if (ts.isMethodDeclaration(n) && decorator(n,"Override") && allowedOverrides &&
            !allowedOverrides.includes(n.name.getText())) fail(n,"UE function is not overridable: "+n.name.getText());
        if (n.body) visit(n.body);
        if (n.initializer && !decorator(n,"Component") && !decorator(n,"RootComponent")) visit(n.initializer);
    }
}

function sync(options) {
    const {current,desired,ids={},previous={},load=false}=options;
    const source=desired.replace(/^[ \t]*\/\/ <BS\.Actor> [a-f0-9]{32}[ \t]*\n/im,"")
        .replace(/^[ \t]*\/\/ <\/BS\.Actor>[ \t]*\n/m,"");
    const bp=parse(current+"}\n");
    const knownGraphs=[...bp.graphs.values()].map(({graph})=>graph);
    const script=parse(source,options.componentNames,knownGraphs);
    if (options.checkDraft && (!options.checkLogicOnly || script.cls.members.some(n=>
        ts.isMethodDeclaration(n) || decorator(n,"Field") || decorator(n,"Override") ||
        (ts.isPropertyDeclaration(n) && !ts.getDecorators(n)?.length)))) {
        if (isDeepStrictEqual(bp.parent,script.parent)) {
            const propertyAccess={...options.propertyAccess};
            for (const field of script.fields.values()) propertyAccess[field.name]=field.metadata.readOnly?"read":"write";
            checkAccess(script.cls,{...options,propertyAccess});
        }
        // Keep relative imports rooted at the real file, but never emit or read its stale text.
        const path=require("node:path");
        const declarations=path.join(__dirname,"ue.d.ts");
        const typing=fs.existsSync(declarations)?declarations:undefined;
        const file=script.cls.getSourceFile();
        const imports=file.statements.filter(ts.isImportDeclaration);
        const prelude=(imports.some(i=>i.moduleSpecifier.text==="ue")?"":'import * as UE from "ue";')+
            (imports.some(i=>i.moduleSpecifier.text==="blueprintscript")?"":'import {BS} from "blueprintscript";');
        const paths=script.settings.interfacePaths??{};
        const aliases=Object.keys(paths).filter(name=>/^[A-Za-z_]\w*$/.test(name))
            .map(name=>"export interface "+name+" {}").join("\n");
        const extra=aliases?'\ndeclare module "ue" { '+aliases+' }':"";
        require("./compiler.cjs").compile(options.checkDraft,undefined,typing,prelude+source+extra);
    }
    if (options.fresh || (!script.legacy && bp.components.size)) script.modern=true;
    for (const n of script.cls.members) {
        if (!decorator(n,"Field") && !decorator(n,"Method")) continue;
        const name=n.name.text;
        if (bp.fields.has(name) || bp.components.has(name) || options.functions?.some(f=>f.name===name) ||
            options.componentNames?.includes("property:"+name))
            fail(n,"Script member conflicts with reflected member "+name);
    }
    if (load) for (const name of bp.fields.keys()) {
        if (!script.fields.has(name) && source.includes("// Unsupported: "+name+" ("))
            fail(script.cls,"Export the legacy declaration before importing "+name);
    }
    let classEdit;
    if (load && (!isDeepStrictEqual(bp.parent,script.parent) || !isDeepStrictEqual(bp.settings,script.settings))) {
        const get=(c,t)=>c.parent?.find(([token])=>token===t)?.[1]??[];
        const parent=get(script,ts.SyntaxKind.ExtendsKeyword)[0];
        if (!parent) fail(script.cls,"Missing Blueprint parent");
        classEdit={parent,interfaces:get(script,ts.SyntaxKind.ImplementsKeyword),settings:script.settings};
    }
    const links=match(bp,script,ids,previous,load);
    const components=match({fields:bp.components},{fields:script.components},ids,previous,load,true);
    const graphFunctions = new Map((options.graphs ?? [])
        .filter(graph => graph.kind === "interface" || graph.kind === "override")
        .map(graph => [key(graph.name),graph]));
    const obsoleteStubs = [];
    for (const [name,method] of script.functions) {
        const graph = graphFunctions.get(key(name));
        if (!graph) continue;
        if (!graphStub(method)) fail(method.n,"Blueprint "+graph.kind+" graph "+graph.name+" is not an ordinary function");
        obsoleteStubs.push(method);
        script.functions.delete(name);
    }
    const blueprintFunctions=options.functions??[];
    const functionLinks=matchFunctions(blueprintFunctions,script.functions,options.previousFunctions??{},load);
    if (!load) {
        functionLinks.extra.push(...obsoleteStubs);
        return {source:patch(script,bp,links,components,functionLinks,options.graphs,options.priorSource),functions:blueprintFunctions};
    }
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
    const targets=normalized===source?script:parse(normalized,options.componentNames,knownGraphs);
    const nodes=componentRows(script.components,components.linked);
    for (const row of nodes) row.attach=targets.components.get(row.name).attach;
    const graphChanged=!!(components.extra.length || components.removed.length ||
        [...components.linked].some(([f,b])=>f.name!==b.name || f.type!==b.type || f.classPath!==b.classPath ||
            f.root!==b.root || targets.components.get(f.name).attach!==b.attach || f.socket!==b.socket));
    const rows=[];
    const variableStructure=!!(links.extra.length || links.removed.length ||
        [...links.linked].some(([f,b])=>f.name!==b.name || f.type!==b.type || f.editable!==b.editable || !isDeepStrictEqual(f.metadata,b.metadata)));
    const functionChanges=!!(functionLinks.extra.length || functionLinks.removed.length ||
        [...functionLinks.linked].some(([f,b])=>f.name!==b.name || !sameFunctionSignature(f,b) || f.category!==b.category));
    let structure=variableStructure || functionChanges;
    let body=current;
    const edits=[];
    for (const f of script.fields.values()) {
        const b=links.linked.get(f);
        rows.push({name:f.name,type:f.type,value:f.value,editable:f.editable,metadata:f.metadata,id:b?ids[b.name]:""});
        if (!b || b.type!==f.type || b.name!==f.name || b.editable!==f.editable || !isDeepStrictEqual(f.metadata,b.metadata)) structure=true;
        else if (!isDeepStrictEqual(f.value,b.value)) {
            const literal=f.type==="boolean"?String(!!f.value):JSON.stringify(f.value);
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
    const graphRows=[...script.graphs.values()].map(({graph})=>graph);
    const graphDataChanges=!options.keepBlueprintGraphs && graphRows.some(graph => {
        const previous=bp.graphs.get(graphKey(graph))?.graph;
        return !sameGraph(previous,graph);
    });
    const overridesChanged = !isDeepStrictEqual(targets.overrides,bp.overrides);
    if (overridesChanged && structure) fail(script.cls,"Separate structural edits from inherited overrides");
    for (const [a,b,s] of edits.sort((a,b)=>b[0]-a[0])) body=body.slice(0,a)+s+body.slice(b);
    if (graphChanged && structure) fail(script.cls,"Separate component and reflected member structural edits");
    if (graphDataChanges && (graphChanged || variableStructure || overridesChanged))
        fail(script.cls,"Separate Blueprint graph edits from component, property and inherited-default edits");
    if (variableStructure && functionChanges) fail(script.cls,"Separate function and variable structural edits");
    return {classEdit,rows,functions:functionRows,removedFunctions:functionLinks.removed.map(f=>f.id),graphs:graphRows,
        body,structure,variableStructure,functionChanges,nodes,graphChanged,graphDataChanges,normalized,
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
    const {cls,components,fields,functions,graphs,settings}=parse(source);
    const parent=cls.heritageClauses?.find(c=>c.token===ts.SyntaxKind.ExtendsKeyword)?.types[0]?.getText();
    const interfaces=cls.heritageClauses?.find(c=>c.token===ts.SyntaxKind.ImplementsKeyword)?.types.map(t=>t.getText()) ?? [];
    if (!parent || !cls.name) fail(cls,"Expected a named @BS.Blueprint class with extends");
    let module="";
    if (!parent.startsWith("UE.")) {
        const imp=cls.getSourceFile().statements.find(n=>ts.isImportDeclaration(n) && n.importClause?.name?.text===parent);
        module=imp?.moduleSpecifier.text ?? "";
        if (!/^\.\.?\//.test(module)) fail(cls,"Expected a relative parent script import");
    }
    if (ts.getDecorators(cls).some(dec => dec.expression.expression?.getText()!=="BS.ClassSettings" && dec.expression.expression?.getText()!=="BS.Blueprint" &&
        dec.expression.expression?.getText()!=="BS.GraphData")) fail(cls,"Unsupported class decorators during creation");
    for (const n of cls.members) {
        if (ts.getDecorators(n)?.length && !["Property","Component","RootComponent","Function","Field","Method","Override","GraphData","Event","Implement"].some(k=>decorator(n,k)))
            fail(n,"Unsupported reflected member during creation");
    }
    const nodes=componentRows(components);
    const rows=[...fields.values()].map(({name,type,value,editable,metadata,rename,n})=>{
        if (rename) fail(n,"Cannot rename a property on a missing Blueprint");
        return {name,type,value,editable,metadata,id:""};
    });
    const methods=[...functions.values()].map(({name,returnType,parameters,category,rename,n})=>{
        if (rename) fail(n,"Cannot rename a function on a missing Blueprint");
        return {name,returnType,parameters,category,id:""};
    });
    return {parent,module,interfaces,settings,nodes,rows,functions:methods,
        graphs:[...graphs.values()].map(({graph})=>graph)};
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
