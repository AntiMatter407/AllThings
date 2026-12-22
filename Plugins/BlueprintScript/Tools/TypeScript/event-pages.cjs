const ts = require("./check-dependencies.cjs")();
const native = require("./function-graphs.cjs");
const {isDeepStrictEqual: equal} = require("node:util");
const empty = {parameters:[],returnType:"void"};
const order = (a,b)=>a.event.member.localeCompare(b.event.member);

function scan(cls,fail) {
    const pages=new Map(), names=new Set(cls.members.map(m=>m.name?.text?.toLowerCase()));
    for (const method of cls.members) {
        const tag=ts.getDecorators(method)?.find(d=>d.expression.expression?.getText()==="BS.EventGraph");
        if (!tag || native.explicitBody(method)) continue;
        if (tag.expression.arguments.length>1 || tag.expression.arguments.length &&
            !ts.isStringLiteral(tag.expression.arguments[0]) || !ts.isIdentifier(method.name))
            fail(tag,"Invalid event page name");
        const name=tag.expression.arguments[0]?.text ?? method.name.text;
        if (!ts.isMethodDeclaration(method) || !method.body || method.parameters.length ||
            method.type?.getText()!=="void" || method.modifiers.some(m=>[ts.SyntaxKind.StaticKeyword,ts.SyntaxKind.AsyncKeyword].includes(m.kind)) ||
            [...pages.keys()].some(k=>k.toLowerCase()===name.toLowerCase())) fail(tag,"Invalid or duplicate event page "+name);
        const page={name,method,locals:[],entries:[]};
        pages.set(name,page);
        for (const stmt of method.body.statements) {
            if (ts.isVariableStatement(stmt) && stmt.declarationList.flags & ts.NodeFlags.Const) {
                page.locals.push(stmt);
                continue;
            }
            const call=stmt.expression;
            const kind=call && ts.isCallExpression(call) && /^BS\.(events|overrides|implementsEvents)$/.exec(call.expression.getText())?.[1];
            const owner=kind==="implementsEvents" ? call.arguments[0]?.getText() : undefined;
            if (owner && !cls.heritageClauses?.find(c=>c.token===ts.SyntaxKind.ImplementsKeyword)?.types.some(t=>t.getText()===owner))
                fail(stmt,"Expected an implemented interface");
            if (!kind || call.arguments.length!==(owner?2:1) || !ts.isObjectLiteralExpression(call.arguments.at(-1)))
                fail(stmt,"Expected an event group or page const");
            for (const prop of call.arguments.at(-1).properties) {
                const arrow=prop.initializer;
                if (!ts.isPropertyAssignment(prop) || !ts.isIdentifier(prop.name) || !ts.isArrowFunction(arrow) ||
                    !ts.isBlock(arrow.body) || arrow.modifiers?.length || arrow.type && arrow.type.getText()!=="void" ||
                    arrow.parameters.some(p=>!ts.isIdentifier(p.name)||!p.type||p.initializer||p.questionToken||p.dotDotDotToken))
                    fail(prop,"Expected event identifier and typed block arrow");
                const name=prop.name.text;
                if (names.has(name.toLowerCase())) fail(prop,"Duplicate event "+name);
                names.add(name.toLowerCase());
                page.entries.push({kind,owner,name,arrow,signature:{...native.methodSignature(arrow),returnType:"void"}});
            }
        }
    }
    return pages;
}

function parse(page,types,fail) {
    let scope=new Map();
    const identity={kind:"event",name:page.name,event:{}};
    for (const stmt of page.locals) {
        const [decl]=stmt.declarationList.declarations;
        if (!decl.initializer || !ts.isIdentifier(decl.name) || stmt.declarationList.declarations.length!==1 || scope.has(decl.name.text))
            fail(stmt,"Expected one named page const");
        const fn=decl.initializer;
        if (ts.isArrowFunction(fn)) {
            if (fn.parameters.length || !ts.isBlock(fn.body)) fail(fn,"Expected a parameterless shared block");
            const shared=native.readBody(fn,identity,{scope,eventSignature:empty},fail,types).program;
            if (shared.end) fail(fn,"Empty shared block");
            scope.set(decl.name.text,{shared});
        } else scope=native.readBody(page.method,identity,{scope,locals:[stmt]},fail,types);
    }
    const entries=page.entries.map(({name,kind,owner,arrow,signature})=>{
        const parent=types.member(owner ?? types.parent,name);
        const inherited=kind!=="events";
        if (inherited && (!parent?.event || parent.outputs.length)) fail(arrow,"Unknown or ineligible event "+name);
        const pins=inherited ? parent.inputs : signature.parameters;
        const custom=!inherited || !owner && parent.owner.startsWith("/Game/");
        const event=custom ? {type:"CustomEvent",member:name,...(pins.length ? {pins:Object.fromEntries(
            pins.map(p=>[p.name,{direction:"out",type:p.type}]))} : {})} : {type:"Event",member:name,owner:parent.owner};
        const model=native.readBody(arrow,{name,kind:owner?"interface":inherited?"override":"event",event},
            {scope,eventSignature:signature,signature:{...empty,parameters:pins}},fail,types);
        return {...model,event,kind};
    });
    const used=new Set();
    function visit(value) {
        if (!value || typeof value!=="object" || used.has(value)) return;
        used.add(value);
        Object.values(value).forEach(visit);
    }
    for (const entry of entries) visit(entry.program);
    for (const [name,value] of scope) if (!used.has(value.shared??value))
        fail(page.method,"Unused page binding "+name);
    return {entries:entries.sort(order),pins:[]};
}

function register(graph,types) {
    for (const node of Object.values(graph.nodes)) if (node.type==="CustomEvent")
        types.declared.set(node.member,{inputs:Object.entries(node.pins??{}).map(([name,p])=>({name,type:p.type})),
            outputs:[],static:false,pure:false});
}

function capture(graph,types,cls,fail) {
    const bad=key=>fail(cls,graph.name+": cannot represent "+key+" "+(graph.issue??""));
    if (!graph.nodes || typeof graph.nodes!=="object") bad("native graph");
    const page={visited:new Set(),consumed:new Set(),consumedDefaults:new Set(),paths:new Map(),values:new Map(),pureCalls:new Map()};
    const entries=[], placeholders={nodes:{},links:{}};
    const interfaces=cls.heritageClauses?.find(c=>c.token===ts.SyntaxKind.ImplementsKeyword)?.types.map(t=>t.getText())??[];
    for (const [key,node] of Object.entries(graph.nodes)) {
        if (node.state==="disabled" && node.properties?.userState===false && ["Event","CallParentFunction"].includes(node.type)) {
            placeholders.nodes[key]=node;
            continue;
        }
        if (node.state && node.state!=="enabled" || node.network || node.properties?.displayDisabled) bad(key);
        if (!["Event","CustomEvent"].includes(node.type)) continue;
        const {member:name,type,owner,pins}=node;
        const event={type,member:name,...(owner?{owner}:{}),...(pins?{pins}:{})};
        const parent=types.member(types.parent,name);
        const kind=type==="CustomEvent" ? parent?.event?"overrides":"events" :
            interfaces.includes(owner)?"implementsEvents":"overrides";
        const parameters=type==="CustomEvent" ? Object.entries(pins??{}).map(([name,p])=>({name,type:p.type})) :
            types.member(owner,name)?.inputs;
        if (!parameters || !ts.isIdentifierText(name,ts.ScriptTarget.Latest)) bad(key);
        const model=native.readGraph({...graph,name,owner:owner??parent?.owner,kind:"override",event},
            {...empty,parameters},types,page);
        if (!model) bad(key);
        entries.push({...model,event,kind});
    }
    const hidden=pin=>Object.hasOwn(placeholders.nodes,pin.split(".")[0]);
    for (const [from,to] of Object.entries(graph.links??{})) {
        if (hidden(from) && [to].flat().every(hidden)) placeholders.links[from]=[to].flat();
        else for (const target of [to].flat()) if (hidden(from)||hidden(target)||!page.consumed.has(target)) bad(from+" -> "+target);
    }
    for (const [key,node] of Object.entries(graph.nodes)) if (!Object.hasOwn(placeholders.nodes,key) &&
        (!page.visited.has(key)||Object.keys(node.defaults??{}).some(pin=>!page.consumedDefaults.has(key+"."+pin)))) bad(key);
    return {entries:entries.sort(order),pins:[],placeholders};
}

function same(a,b) {
    return equal(native.canonical({},a),native.canonical({},b));
}

function lower(page,graph,types,cls,fail,synced) {
    const model=parse(page,types,fail);
    const before=graph && capture(graph,types,cls,fail);
    if (before && same(before,model)) return;
    if (before && synced) {
        const old=capture(synced,types,cls,fail);
        if (!same(old,before) && !same(old,model)) fail(page.method,page.name+": both changed since synchronization");
    }
    const result=native.lowerGraph({kind:"event",name:page.name,portable:true},model,before,graph??{nodes:{}});
    if (before) {
        for (const [key,node] of Object.entries(graph.nodes)) if (node.comment && !result.graph.nodes[key] && !before.placeholders.nodes[key])
            fail(page.method,"Cannot remove commented node "+key);
        // An enabled override replaces its automatic disabled entry and its parent stub together.
        const active=new Set(model.entries.map(e=>e.event.member));
        for (const [key,node] of Object.entries(before.placeholders.nodes)) {
            if (!active.has(node.member)) result.graph.nodes[key]=node;
            else if (node.comment) fail(page.method,"Cannot replace commented placeholder "+key);
        }
        for (const [pin,targets] of Object.entries(before.placeholders.links))
            if (Object.hasOwn(result.graph.nodes,pin.split(".")[0])) result.graph.links[pin]=targets;
    }
    return result.graph;
}
module.exports={scan,parse,capture,register,lower,same};
