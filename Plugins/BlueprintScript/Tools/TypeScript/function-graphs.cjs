const ts = require("./check-dependencies.cjs")();

const math = "UE.KismetMathLibrary";
const operators = new Map([
    ["+", "Add_IntInt"], ["-", "Subtract_IntInt"], ["*", "Multiply_IntInt"], ["/", "Divide_IntInt"],
    [">", "Greater_IntInt"], [">=", "GreaterEqual_IntInt"], ["<", "Less_IntInt"], ["<=", "LessEqual_IntInt"],
    ["===", "EqualEqual_IntInt"], ["!==", "NotEqual_IntInt"]
]);
const precedence = new Map([["*",4],["/",4],["+",3],["-",3],[">",2],[">=",2],["<",2],["<=",2],["===",1],["!==",1]]);
const returnPin = "ReturnValue";
const switchTypes = {"BS.int32":"SwitchInteger",string:"SwitchString","BS.Name":"SwitchName"};
const standardMacro = "/Engine/EditorBlueprintResources/StandardMacros.StandardMacros:";
const standardLoops = {
    forLoop:{macro:"ForLoop",inputs:["FirstIndex","LastIndex"],outputs:[["Index","index","BS.int32"]]},
    forLoopWithBreak:{macro:"ForLoopWithBreak",inputs:["FirstIndex","LastIndex"],outputs:[["Index","index","BS.int32"]],stop:true},
    forEach:{macro:"ForEachLoop",inputs:["Array"],outputs:[["Array Element","item"],["Array Index","index","BS.int32"]],array:true},
    forEachWithBreak:{macro:"ForEachLoopWithBreak",inputs:["Array"],outputs:[["Array Element","item"],["Array Index","index","BS.int32"]],array:true,stop:true},
    whileLoop:{macro:"WhileLoop",inputs:["Condition"],outputs:[],condition:true}
};

const id = /^[A-Za-z_$][\w$]*$/;
const scalar = ["BS.int32", "boolean", "BS.float", "number", "string", "BS.Name"];
const pinType = type => typeof type === "string" && (scalar.includes(type) || /^UE\.[A-Za-z_]\w*$/.test(type) ||
    /^BS\.(?:Struct|Enum|Object|Class)<"\/[\w/.]+">$/.test(type) || /^BS\.(?:Vector|Rotator|LinearColor|SoftObject)$/.test(type) ||
    type.endsWith("[]") && !type.endsWith("[][]") && pinType(type.slice(0,-2)));
const inputType = type => pinType(type) || typeof type === "string" && type.startsWith("BS.Ref<") &&
    type.endsWith(">") && pinType(type.slice(7,-1));
const receiverType = type => /^(?:UE\.\w+|BS\.Object<"\/[\w/.]+">)$/.test(type);
const isLiteral = value => Number.isFinite(value) || typeof value === "boolean" || typeof value === "string" || value === null;
const zero = type => type === "boolean" ? false : ["BS.Name","string"].includes(type) ? "" : 0;
const property = (node, target) => ts.isPropertyAccessExpression(node) && !node.questionDotToken &&
    node.expression.getText() === target;

function graphTypes(script, reflection = {}) {
    const base = script.cls.heritageClauses?.find(clause => clause.token === ts.SyntaxKind.ExtendsKeyword)?.types[0]?.getText();
    const self = reflection.self ?? base;
    const classes = reflection.classes ?? {};
    const declared = new Map();
    for (const [name, field] of script.fields ?? []) declared.set(name,{type:field.type,readOnly:field.metadata?.readOnly});
    for (const [name, component] of script.components ?? []) declared.set(name,{type:component.classPath || component.type,readOnly:true});
    for (const [name, fn] of script.functions ?? []) {
        const outputs = Object.entries(fn.options?.outputs ?? {}).map(([name,type]) => ({name,type}));
        if (fn.returnType !== "void") outputs.unshift({name:returnPin,type:fn.returnType});
        const inputs = fn.parameters.map(pin => ({...pin, ...(Object.hasOwn(pin,"default") ? {default:String(pin.default)} : {})}));
        declared.set(name,{inputs,outputs,pure:!!fn.options?.pure,static:false});
    }
    for (const method of script.cls.members) {
        if (!ts.isMethodDeclaration(method) || !ts.isIdentifier(method.name) ||
            declared.has(method.name.text) || !method.modifiers?.some(m=>m.kind===ts.SyntaxKind.OverrideKeyword) && !["Event","Implement"].some(kind=>ts.getDecorators(method)?.some(dec=>
                dec.expression.expression?.getText() === "BS."+kind))) continue;
        const signature = methodSignature(method);
        const params = method.parameters.map(parameter=>({name:parameter.name.getText(),type:parameter.type?.getText(),
            ...(parameter.initializer ? {default:parameter.initializer.getText()} : {})}));
        const inputs = signature.parameters.map(pin=>params.find(parameter=>parameter.name === pin.name) ?? pin);
        const iface=ts.getDecorators(method)?.find(d=>d.expression.expression?.getText()==="BS.Implement");
        const reflected=member(iface?.expression.arguments[0]?.getText() ?? classes[self]?.base,method.name.text);
        declared.set(method.name.text,{inputs:reflected?.inputs ?? inputs,outputs:returnPins(signature),pure:false,static:false});
    }
    for (const page of script.pages?.values() ?? []) for (const e of page.entries)
        declared.set(e.name,{inputs:e.signature.parameters,outputs:[],pure:false,static:false});
    function member(type, name, instance = false) {
        if (instance && declared.has(name)) return declared.get(name);
        const object = /^BS\.Object<"(.+)">$/.exec(type);
        if (object) type = object[1];
        for (let current = type; current; current = classes[current]?.base) {
            const members = classes[current]?.members;
            if (members && Object.hasOwn(members,name)) return {...members[name],owner:current};
        }
    }
    return { self, declared, parent:classes[self]?.base ?? base, member, enums:reflection.enums ?? {} };
}

function pinDefault(pin) {
    if (pin.required || pin.type?.startsWith("BS.Ref<")) return;
    if (pin.type === "boolean") return pin.default === undefined || /^(true|false)$/i.test(pin.default) ?
        /^true$/i.test(pin.default) : undefined;
    if (["BS.int32","BS.float","number"].includes(pin.type)) {
        const number = Number(pin.default ?? 0);
        return Number.isFinite(number) ? number : undefined;
    }
    if (pin.type === "BS.Name" || pin.type === "string") return pin.default ?? "";
    if (pin.type?.startsWith("UE.") && pin.default === "None") return null;
}

function invocation(spec, member, owner, receiver, args) {
    return {invocation:member,owner,receiver,args,inputs:spec.inputs.map(pin=>pin.name),
        defaults:spec.inputs.map(pinDefault),outputs:spec.outputs,pure:spec.pure};
}

function ownerMatches(left,right) {
    if (!left || !right) return left === right;
    if (left.startsWith("UE.") && right.startsWith("/")) return right.endsWith("." + left.slice(3));
    if (right.startsWith("UE.") && left.startsWith("/")) return left.endsWith("." + right.slice(3));
    return left === right;
}

function enumConstant(node, types) {
    if (!ts.isPropertyAccessExpression(node) || node.questionDotToken) return;
    const type = node.expression.getText();
    const entry = types?.enums[type]?.entries.find(item=>item.name === node.name.text);
    if (entry) return {type,literal:entry.value ?? entry.pin,enumPin:entry.pin,source:type + "." + entry.name};
}

function valueType(value) {
    if (value.type) return value.type;
    if (typeof value.literal === "number") return Number.isInteger(value.literal) ? "BS.int32" : "number";
    if (typeof value.literal === "string" || typeof value.literal === "boolean") return typeof value.literal;
}

function selectPins(index, count, enumeration) {
    if (enumeration) return enumeration.entries.map(entry=>entry.pin);
    if (index !== "BS.int32" && (index !== "boolean" || count !== 2)) return;
    if (count >= 2 && count <= 128) return Array.from({length:count}, (_,i)=>"Option " + i);
}

const libraryCalls = new Map([
    ...[...operators.values()].map(member => [member, ["A","B"]]),
    ...["Add_DoubleDouble","Subtract_DoubleDouble","Multiply_DoubleDouble","Divide_DoubleDouble",
        "Greater_DoubleDouble","GreaterEqual_DoubleDouble","Less_DoubleDouble","LessEqual_DoubleDouble",
        "BooleanAND","BooleanOR","BooleanXOR","Min","Max"].map(member => [member,["A","B"]]),
    ["Not_PreBool",["A"]], ["Conv_IntToDouble",["InInt"]], ["SelectFloat",["A","B","bPickA"]],
    ["Clamp",["Value","Min","Max"]], ["FClamp",["Value","Min","Max"]]
]);

function explicitBody(method) {
    const statements = method.body?.statements;
    if (statements?.length !== 1) return;
    const [statement] = statements;
    const call = (ts.isReturnStatement(statement) || ts.isExpressionStatement(statement)) && statement.expression;
    if (call && ts.isCallExpression(call) && property(call.expression,"BS") && call.expression.name.text === "nodes") return call;
}

function nativeDirective(method) {
    const first = method.body?.statements[0];
    return first && ts.isExpressionStatement(first) && ts.isStringLiteral(first.expression) && first.expression.text === "use blueprint";
}

function legacySelfAccess(node) {
    return (ts.isPropertyAccessExpression(node) || ts.isElementAccessExpression(node)) &&
        ts.isIdentifier(node.expression) && node.expression.text === "Self";
}

function usesLegacySelf(node) {
    return legacySelfAccess(node) || !!ts.forEachChild(node,child=>usesLegacySelf(child) || undefined);
}

function usesThis(node) {
    return node.kind === ts.SyntaxKind.ThisKeyword || !!ts.forEachChild(node,child=>usesThis(child) || undefined);
}

function graphStub(method) {
    const statements = method.body?.statements;
    if (statements?.length !== 1 || !ts.isThrowStatement(statements[0])) return false;
    const expression = statements[0].expression;
    return ts.isNewExpression(expression) && ts.isIdentifier(expression.expression) &&
        expression.expression.text === "Error" && expression.arguments?.length === 1 &&
        ts.isStringLiteral(expression.arguments[0]) &&
        expression.arguments[0].text === "Implement "+method.name.getText()+" in TypeScript";
}

function hasNativeBody(method, legacy) {
    if (!method.body) return false;
    const decorators = ts.getDecorators(method)?.map(dec=>dec.expression.expression?.getText()) ?? [];
    if (!legacy && decorators.includes("BS.Implement") && ts.getDecorators(method).some(d=>d.expression.arguments?.[0]?.getText().startsWith("UE.")) && method.body.statements.length && !graphStub(method)) return true;
    if (method.modifiers?.some(m=>m.kind===ts.SyntaxKind.OverrideKeyword) && !decorators.length)
        return !!(explicitBody(method) || nativeDirective(method));
    const isFunction = decorators.includes("BS.Function");
    if (decorators.includes("BS.Construction") || decorators.includes("BS.EventGraph")) return true;
    if (isFunction && decorators.includes("BS.Graph")) return false;
    if (explicitBody(method) || nativeDirective(method)) return true;
    if (isFunction && !legacy && method.body.statements.length && !graphStub(method)) return true;
    if (!legacy && methodSignature(method).options?.outputs) return true;
    let self = false;
    const isEvent = ts.getDecorators(method)?.some(dec=>dec.expression.expression?.getText() === "BS.Event");
    const receivers = new Set(method.parameters.filter(param=>ts.isIdentifier(param.name) &&
        receiverType(param.type?.getText())).map(param=>param.name.text));
    function visit(node) {
        if (legacySelfAccess(node)) self = true;
        if (ts.isSwitchStatement(node) && !isEvent) self = true;
        if (!legacy && ts.isPropertyAccessExpression(node)) {
            let target = node.expression;
            while (ts.isPropertyAccessExpression(target)) target = target.expression;
            if (ts.isIdentifier(target) && receivers.has(target.text)) self = true;
        }
        if (ts.isCallExpression(node) && (ts.isPropertyAccessExpression(node.expression) && property(node.expression.expression,"UE") || property(node.expression,"BS") &&
            (["sequence","select","caseSensitive"].includes(node.expression.name.text) || Object.hasOwn(standardLoops,node.expression.name.text)))) self = true;
        ts.forEachChild(node, visit);
    }
    visit(method.body);
    const first = method.body.statements[0];
    return self || (!legacy && first && ts.isReturnStatement(first) && first.expression &&
        ts.isCallExpression(first.expression) && property(first.expression.expression, "super") &&
        first.expression.expression.name.text === method.name.getText());
}

function methodSignature(method) {
    const result = method.type;
    const output = result && ts.isTypeLiteralNode(result) && result.members.length > 0 &&
        result.members.every(field=>ts.isPropertySignature(field) && ts.isIdentifier(field.name) && !field.questionToken &&
            !field.modifiers?.length && pinType(field.type?.getText())) ? result.members.map(field=>[field.name.text,field.type.getText()]) : undefined;
    const outputs = output && Object.fromEntries(output.filter(([name])=>name !== returnPin));
    const valid = output && output.length === new Set(output.map(([name])=>name.toLowerCase())).size &&
        (!output.some(([name])=>name === returnPin) || output[0][0] === returnPin) && Object.keys(outputs).length;
    return { parameters: method.parameters.map(parameter => ({
        name: parameter.name.getText(), type: parameter.type?.getText()
    })), returnType:valid ? output[0][0] === returnPin ? output[0][1] : "void" : result?.getText(),
        ...(valid ? {options:{outputs}} : {}) };
}

function readBody(method, identity, actual, fail, types) {
    const signature = actual?.eventSignature ?? methodSignature(method);
    const {parameters, returnType} = signature;
    const outputs = returnPins(actual?.signature ?? signature);
    const reject = (node, message) => fail(node, identity.name + ": " + message);
    const base = actual?.signature;
    if (base && (base.returnType !== returnType || base.parameters.length !== parameters.length ||
        base.parameters.some((param, i) => param.type !== parameters[i].type) || signature.options &&
        JSON.stringify(returnPins(signature)) !== JSON.stringify(outputs)))
        reject(method, "method signature does not match the Blueprint declaration");
    if (!parameters.every((param, i) => id.test(param.name) && inputType(param.type) &&
        !method.parameters[i].dotDotDotToken && !method.parameters[i].questionToken) ||
        !(returnType === "void" || pinType(returnType)) || method.typeParameters?.length || method.asteriskToken ||
        method.modifiers?.some(modifier => [ts.SyntaxKind.AsyncKeyword, ts.SyntaxKind.StaticKeyword].includes(modifier.kind)))
        reject(method, "unsupported function signature");
    const pins = base?.parameters ?? parameters;
    const bindings = new Map(actual?.scope);
    for (const [i,param] of parameters.entries()) bindings.set(param.name,{pin:pins[i].name,type:param.type});
    const aliases = new Set();
    const used = new Set();
    let loopId = 0;
    function assignment(node, scope) {
        while (ts.isParenthesizedExpression(node)) node = node.expression;
        if (!ts.isBinaryExpression(node) || node.operatorToken.kind !== ts.SyntaxKind.EqualsToken ||
            !ts.isPropertyAccessExpression(node.left) || node.left.questionDotToken) return;
        const target = memberAccess(node.left,scope);
        if (!target || target.spec?.inputs || target.spec?.readOnly)
            return reject(node.left,"expected a writable Blueprint property");
        const value = expression(node.right,scope);
        return {write:node.left.name.text, owner:target.owner, receiver:target.receiver, value};
    }
    function memberAccess(node, scope, method = false) {
        const member = node.name.text;
        if (node.expression.kind === ts.SyntaxKind.ThisKeyword || node.expression.getText() === "Self")
            return {spec:types?.member(types.self,member,true)};
        if (!types) return;
        if (method && property(node.expression,"UE")) {
            const spec = types.member(node.expression.getText(),member);
            return spec?.static ? {spec, owner:spec.owner} : undefined;
        }
        if (method && ts.isCallExpression(node.expression) && node.expression.expression.getText()==="BS.targets") {
            const targets=node.expression.arguments.map(arg=>expression(arg,scope));
            const specs=targets.map(v=>types.member(v.type,member));
            const spec=specs[0];
            if (targets.length<2 || !spec?.inputs || spec.static || spec.pure || spec.outputs.length ||
                specs.some(s=>s?.owner!==spec.owner)) reject(node,"expected compatible instance targets for a void call");
            return {spec,owner:spec.owner,receiver:{targets}};
        }
        const receiver = expression(node.expression,scope);
        const spec = types.member(receiver.type,member);
        if (spec && !spec.static) return {spec, owner:spec.owner, receiver};
    }
    function reflectedCall(node, scope) {
        if (!ts.isCallExpression(node) || node.questionDotToken || !ts.isPropertyAccessExpression(node.expression) ||
            node.expression.questionDotToken || property(node.expression,"BS") || property(node.expression,"super")) return;
        const target = memberAccess(node.expression,scope,true);
        if (!target?.spec?.inputs || target.spec.callable === false || target.spec.static && !target.owner) return;
        const {spec,owner,receiver} = target;
        if (node.arguments.length > spec.inputs.length || node.arguments.some(ts.isSpreadElement) ||
            spec.inputs.slice(node.arguments.length).some(pin=>pin.required || pin.type?.startsWith("BS.Ref<")))
            return reject(node,"invalid arguments for Blueprint function " + node.expression.getText());
        const args = spec.inputs.map((pin,i)=>i < node.arguments.length ? expression(node.arguments[i],scope,pin.type) :
            pinDefault(pin) === undefined ? {omitted:true} : {literal:pinDefault(pin)});
        return invocation(spec,node.expression.name.text,owner,receiver,args);
    }
    function parentCall(node,scope) {
        if (!ts.isCallExpression(node) || node.questionDotToken || !property(node.expression,"super") ||
            !["override","interface"].includes(identity.kind)) return;
        const name = node.expression.name.text;
        const spec = types?.member(types.parent,name) ?? (name==="UserConstructionScript" ? {inputs:[],outputs:[],owner:types.parent,pure:false}:undefined) ?? (name === identity.name ? types?.member(types.self,name,true) : undefined);
        if (!spec?.inputs || spec.pure || node.arguments.length > spec.inputs.length || node.arguments.some(ts.isSpreadElement) ||
            spec.inputs.slice(node.arguments.length).some(pin=>pin.required || pin.type?.startsWith("BS.Ref<")))
            return reject(node,"cannot resolve parent Blueprint function " + name);
        if (spec.outputs.some(pin=>pin.name !== returnPin)) return reject(node,"parent call has unsupported named outputs");
        const args = spec.inputs.map((pin,i)=>i < node.arguments.length ? expression(node.arguments[i],scope,pin.type) :
            {literal:pinDefault(pin)});
        return {...invocation(spec,name,spec.owner,undefined,args),parent:true};
    }
    function callOutput(call, name) {
        const pin = call.outputs.find(pin=>pin.name === name);
        if (pin) return {targetCall:call,output:name,type:pin.type};
    }
    function expression(node, scope, expected) {
        if (ts.isParenthesizedExpression(node)) return expression(node.expression, scope, expected);
        const name = node.getText();
        if (ts.isIdentifier(node) && scope.has(name)) {
            const value = scope.get(name);
            if (value.stopLoop !== undefined) return reject(node,"loop stop can only be called");
            if (value.resultCall) return reject(node,"select a named Blueprint output");
            if (aliases.has(value)) used.add(value);
            return value;
        }
        if (node.kind === ts.SyntaxKind.TrueKeyword || node.kind === ts.SyntaxKind.FalseKeyword)
            return { literal: node.kind === ts.SyntaxKind.TrueKeyword };
        if (ts.isStringLiteral(node)) return {literal:node.text};
        if (node.kind === ts.SyntaxKind.NullKeyword) return {literal:null};
        if ((ts.isNumericLiteral(node) || (ts.isPrefixUnaryExpression(node) && node.operator === ts.SyntaxKind.MinusToken &&
            ts.isNumericLiteral(node.operand))) && Number.isFinite(Number(name))) return { literal: Number(name) };
        const enumerator = enumConstant(node,types);
        if (enumerator) return enumerator;
        if (ts.isPropertyAccessExpression(node) && !node.questionDotToken) {
            const call = ts.isIdentifier(node.expression) ? scope.get(node.expression.text)?.resultCall :
                ts.isCallExpression(node.expression) ? reflectedCall(node.expression,scope) : undefined;
            if (call && (call.pure || ts.isIdentifier(node.expression))) {
                if (aliases.has(call)) used.add(call);
                return callOutput(call,node.name.text) ?? reject(node,"unknown Blueprint output " + node.name.text);
            }
            const target = memberAccess(node,scope);
            if (target && !target.spec?.inputs) return {member:node.name.text,owner:target.owner,
                receiver:target.receiver,type:target.spec?.type};
        }
        if (ts.isBinaryExpression(node) && operators.has(node.operatorToken.getText())) {
            const op = node.operatorToken.getText();
            return {op,args:[expression(node.left,scope),expression(node.right,scope)],type:precedence.get(op) > 2 ? "BS.int32" : "boolean"};
        }
        if (ts.isCallExpression(node) && property(node.expression,"BS") && node.expression.name.text === "select")
            return selectExpression(node,scope,expected);
        if (ts.isCallExpression(node) && !node.questionDotToken && property(node.expression, math)) {
            const member = node.expression.name.text;
            const inputs = libraryCalls.get(member);
            if (inputs && node.arguments.length === inputs.length) return {call:member,inputs,args:node.arguments.map(arg=>expression(arg,scope))};
        }
        const call = reflectedCall(node,scope);
        if (call?.pure && call.outputs.length === 1 && call.outputs[0].name === returnPin)
            return callOutput(call,returnPin);
        return reject(node, "unsupported graph expression " + name);
    }
    function selectExpression(node,scope,expected) {
        if (node.arguments.length !== 2) return reject(node,"BS.select requires an index and options");
        const [selection,list] = node.arguments;
        const index = expression(selection,scope);
        const indexType = valueType(index);
        const enumeration = types?.enums[indexType];
        let args;
        if (indexType === "BS.int32" && ts.isArrayLiteralExpression(list)) {
            args = list.elements.map(item=>expression(item,scope,expected));
        } else if ((indexType === "boolean" || enumeration) && ts.isObjectLiteralExpression(list)) {
            const values = new Map();
            for (const prop of list.properties) {
                if (!ts.isPropertyAssignment(prop)) return reject(prop,"expected a named Select option");
                const name = enumeration && ts.isComputedPropertyName(prop.name) ? enumConstant(prop.name.expression,types) : undefined;
                const key = enumeration ? name?.type === indexType && name.enumPin : prop.name.getText().replace(/^["']|["']$/g,"");
                if (!key || values.has(key)) return reject(prop,"invalid Select option");
                values.set(key,expression(prop.initializer,scope,expected));
            }
            const keys = enumeration ? enumeration.entries.map(entry=>entry.pin) : ["false","true"];
            if (keys.length === values.size && keys.every(key=>values.has(key))) args = keys.map(key=>values.get(key));
        }
        const pins = args && selectPins(indexType,args.length,enumeration);
        if (!pins || pins.length !== args.length) return reject(list,"Select options must match the Blueprint index type");
        const typed = new Set(args.filter(arg=>!("literal" in arg)).map(valueType).filter(Boolean));
        const inferred = typed.size ? [...typed] : [...new Set(args.map(valueType).filter(Boolean))];
        const result = expected ?? (inferred.length === 1 ? inferred[0] : undefined);
        if (!scalar.includes(result) || [...typed].some(type=>type !== result)) return reject(list,"Select options require one supported Blueprint output type");
        return {select:{index:indexType,result,options:args.length,...(enumeration ? {enum:enumeration.path} : {})},
            pins,index,args,type:result,enumKeys:enumeration?.entries.map(entry=>indexType + "." + entry.name)};
    }
    function readSwitch(node, scope) {
        let selection = node.expression;
        const sensitive = ts.isCallExpression(selection) && property(selection.expression,"BS") && selection.expression.name.text === "caseSensitive";
        if (sensitive) {
            if (selection.arguments.length !== 1) return reject(selection,"BS.caseSensitive requires one string selector");
            [selection] = selection.arguments;
        }
        const value = expression(selection,scope);
        const type = valueType(value), enumeration = types?.enums[type];
        if ((!switchTypes[type] && !enumeration) || sensitive && type !== "string") return reject(selection,"unsupported Blueprint Switch index");
        const cases = [], branches = [];
        let hasDefault = false;
        for (const clause of node.caseBlock.clauses) {
            let pin, label;
            if (ts.isDefaultClause(clause)) { pin = "Default"; hasDefault = true; }
            else {
                const entry = expression(clause.expression,scope);
                if (!("literal" in entry) || (enumeration ? entry.type !== type :
                    type === "BS.int32" ? !Number.isInteger(entry.literal) || entry.literal < -2147483648 || entry.literal > 2147483647 :
                    typeof entry.literal !== "string" || !entry.literal.length || /^default$/i.test(entry.literal)))
                    return reject(clause.expression,"invalid Blueprint Switch case");
                pin = entry.enumPin ?? String(entry.literal);
                label = entry.source ?? JSON.stringify(entry.literal);
                cases.push(pin);
            }
            const statements = [...clause.statements];
            const last = statements.at(-1);
            if (last && ts.isBreakStatement(last) && !last.label) statements.pop();
            else if (!last || !(ts.isReturnStatement(last) || ts.isIfStatement(last))) return reject(clause,"Blueprint Switch cases require break or return");
            branches.push({pin,label,flow:flow(statements,new Map(scope),true)});
        }
        const start = type === "BS.int32" ? Number(cases[0]) : undefined;
        if (new Set(branches.map(branch=>branch.pin.toLowerCase())).size !== branches.length ||
            type === "BS.int32" && (!cases.length || cases.some((pin,i)=>Number(pin) !== start + i)) ||
            enumeration && (enumeration.entries.length !== cases.length || enumeration.entries.some((entry,i)=>entry.pin !== cases[i])))
            return reject(node,"Switch cases must match the native pin order and names");
        const options = enumeration ? {default:hasDefault,enum:enumeration.path} : {default:hasDefault,cases};
        if (type === "BS.int32") options.start = start;
        if (type === "string") options.caseSensitive = sensitive;
        return {switchType:switchTypes[type] ?? "SwitchEnum",switch:options,selection:value,branches,indexType:type};
    }
    function readLoop(node,scope) {
        const name = node.expression.name.text;
        const spec = standardLoops[name];
        const args = [...node.arguments];
        const body = args.pop();
        const arrow = (fn,count) => fn && ts.isArrowFunction(fn) && !fn.modifiers?.length && !fn.typeParameters?.length &&
            fn.parameters.length === count && fn.parameters.every(param=>ts.isIdentifier(param.name) && !param.dotDotDotToken && !param.initializer && !param.questionToken);
        if (args.length !== spec.inputs.length || !arrow(body,spec.outputs.length+(spec.stop ? 1 : 0)) || !ts.isBlock(body.body))
            return reject(node,"invalid BS." + name + " arguments or loop body");
        if (spec.condition) {
            if (!arrow(args[0],0) || ts.isBlock(args[0].body)) return reject(args[0],"While Loop requires a condition expression");
            args[0] = args[0].body;
        }
        const values = args.map(arg=>expression(arg,scope));
        const arrayType = spec.array ? valueType(values[0]) : undefined;
        if (spec.array && !arrayType?.endsWith("[]") || !spec.array && values.some(value=>{
            const type = valueType(value);
            return type && type !== (spec.condition ? "boolean" : "BS.int32");
        })) return reject(node,"loop inputs must match the Blueprint macro pins");
        const id = loopId++;
        const bindings = new Map(scope);
        for (const [i,[pin,,type]] of spec.outputs.entries())
            bindings.set(body.parameters[i].name.text,{loopData:id,pin,type:type ?? arrayType.slice(0,-2)});
        if (spec.stop) bindings.set(body.parameters.at(-1).name.text,{stopLoop:id});
        return {loop:name,id,args:values,arrayType,body:flow(body.body.statements,bindings,true)};
    }
    function nativeLoop(node,scope) {
        const body=node.statement;
        if (!ts.isBlock(body)) reject(node,"expected a block loop body");
        let name, args, variable;
        if (ts.isWhileStatement(node)) {
            name="whileLoop";
            args=[node.expression];
        } else {
            const init=node.initializer;
            if (!init || !ts.isVariableDeclarationList(init) || init.declarations.length!==1 ||
                !ts.isIdentifier(init.declarations[0].name)) reject(node,"expected one loop variable");
            const decl=init.declarations[0];
            variable=decl.name.text;
            if (ts.isForOfStatement(node)) {
                if (!(init.flags & ts.NodeFlags.Const) || node.awaitModifier) reject(node,"expected for (const item of items)");
                name="forEach";
                args=[node.expression];
            } else {
                const test=node.condition, step=node.incrementor;
                if (!(init.flags & ts.NodeFlags.Let) || !decl.initializer || !test || !ts.isBinaryExpression(test) ||
                    test.left.getText()!==variable || test.operatorToken.kind!==ts.SyntaxKind.LessThanEqualsToken ||
                    !step || !(ts.isPostfixUnaryExpression(step)||ts.isPrefixUnaryExpression(step)) ||
                    step.operator!==ts.SyntaxKind.PlusPlusToken || step.operand.getText()!==variable)
                    reject(node,"expected for (let index = first; index <= last; index++)");
                name="forLoop";
                args=[decl.initializer,test.right];
            }
        }
        const values=args.map(arg=>expression(arg,scope));
        const arrayType=name==="forEach"?valueType(values[0]):undefined;
        if (name==="forEach" ? !arrayType?.endsWith("[]") :
            values.some(v=>valueType(v) && valueType(v)!==(name==="whileLoop"?"boolean":"BS.int32")))
            reject(node,"invalid loop input type");
        const id=loopId++, inner=new Map(scope);
        if (variable) inner.set(variable,{loopData:id,pin:arrayType?"Array Element":"Index",type:arrayType?.slice(0,-2)??"BS.int32"});
        return {loop:name,id,args:values,arrayType,body:flow(body.statements,inner,true)};
    }
    function flow(statements, scope, allowEnd = false) {
        for (const [index, node] of statements.entries()) {
            if (ts.isForStatement(node)||ts.isWhileStatement(node)||ts.isForOfStatement(node))
                return {...nativeLoop(node,scope),next:flow(statements.slice(index+1),scope,allowEnd)};
            if (ts.isVariableStatement(node) && (node.declarationList.flags & ts.NodeFlags.Const) && !node.modifiers?.length) {
                for (const decl of node.declarationList.declarations) {
                    const directCall = decl.initializer && (reflectedCall(decl.initializer,scope) || parentCall(decl.initializer,scope));
                    const bindCall = directCall && (!directCall.pure || directCall.outputs.some(pin=>pin.name !== returnPin));
                    if (bindCall) {
                        const fields = ts.isObjectBindingPattern(decl.name) ? decl.name.elements : undefined;
                        const bind = (name,value) => {
                            if (!ts.isIdentifier(name) || scope.has(name.text) || !value) reject(decl,"invalid Blueprint output binding");
                            scope.set(name.text,value);
                        };
                        if (fields) {
                            if (!fields.length || directCall.outputs.every(pin=>pin.name === returnPin)) reject(decl,"expected named Blueprint outputs");
                            for (const field of fields) {
                                if (field.dotDotDotToken || field.initializer || field.propertyName && !ts.isIdentifier(field.propertyName))
                                    reject(field,"invalid Blueprint output binding");
                                bind(field.name,callOutput(directCall,(field.propertyName ?? field.name).getText()));
                            }
                        } else if (directCall.outputs.some(pin=>pin.name !== returnPin)) bind(decl.name,{resultCall:directCall});
                        else bind(decl.name,callOutput(directCall,returnPin));
                        if (directCall.pure) {
                            aliases.add(directCall);
                            continue;
                        }
                        if (node.declarationList.declarations.length !== 1) reject(decl,"expected a single executable Blueprint call");
                        return {invoke:directCall,next:flow(statements.slice(index+1),scope,allowEnd)};
                    }
                    if (!ts.isIdentifier(decl.name) || !decl.initializer || scope.has(decl.name.text))
                        reject(decl, "expected a fresh const pin alias with an initializer");
                    const write = assignment(decl.initializer,scope);
                    const value = write ? {written:write} : expression(decl.initializer, scope,decl.type?.getText());
                    if (value.pin || "literal" in value || aliases.has(value)) reject(decl, "alias must name a data node output");
                    aliases.add(value);
                    scope.set(decl.name.text, value);
                    if (write) {
                        if (node.declarationList.declarations.length !== 1) reject(node,"expected a single assignment output alias");
                        const next = flow(statements.slice(index+1),scope,allowEnd);
                        return {...write, output:value, next};
                    }
                }
                continue;
            }
            if (ts.isExpressionStatement(node)) {
                const write = assignment(node.expression,scope);
                if (write) return {...write,next:flow(statements.slice(index+1),scope,allowEnd)};
                const call = node.expression;
                const construct = ts.isCallExpression(call) && property(call.expression,"BS") && call.expression.name.text;
                if (construct === "sequence") {
                    if (index !== statements.length-1 || call.arguments.length < 2 || call.arguments.some(arg=>
                        !ts.isArrowFunction(arg) || arg.parameters.length || !ts.isBlock(arg.body) || arg.modifiers?.length))
                        reject(call,"Expected a terminal sequence of at least two parameterless block callbacks");
                    return {sequence:call.arguments.map(arg=>flow(arg.body.statements,new Map(scope),true))};
                }
                if (construct && Object.hasOwn(standardLoops,construct))
                    return {...readLoop(call,scope),next:flow(statements.slice(index+1),scope,allowEnd)};
                if (ts.isCallExpression(call) && ts.isIdentifier(call.expression)) {
                    const bound = scope.get(call.expression.text);
                    if (bound?.shared) {
                        if (call.arguments.length || index !== statements.length-1) reject(call,"shared execution must end the path");
                        return bound.shared;
                    }
                    if (bound?.stopLoop !== undefined) {
                        if (call.arguments.length || index !== statements.length-1) return reject(call,"loop stop must end its execution path");
                        return bound;
                    }
                }
                const invoked = reflectedCall(call,scope) ?? parentCall(call,scope);
                if (invoked && !invoked.pure) return {invoke:invoked,next:flow(statements.slice(index+1),scope,allowEnd)};
            }
            if (index !== statements.length - 1) reject(node, "expected a terminal if/else or return");
            if (ts.isSwitchStatement(node)) return readSwitch(node,scope);
            if (ts.isIfStatement(node) && ts.isBlock(node.thenStatement) &&
                (node.elseStatement && ts.isBlock(node.elseStatement) || !node.elseStatement && (allowEnd || returnType === "void"))) {
                return { condition: expression(node.expression, scope),
                    yes: flow(node.thenStatement.statements, new Map(scope),allowEnd),
                    no: node.elseStatement ? flow(node.elseStatement.statements,new Map(scope),allowEnd) : {end:true} };
            }
            if (ts.isReturnStatement(node) && !node.expression && !outputs.length) return identity.event ? {end:true} : {exitVoid:true};
            if (ts.isReturnStatement(node) && node.expression && outputs.length) {
                const result = node.expression;
                if (outputs.some(pin=>pin.name !== returnPin)) {
                    if (!ts.isObjectLiteralExpression(result)) return reject(result,"expected a named Blueprint result");
                    const values = new Map();
                    for (const prop of result.properties) {
                        if (!(ts.isPropertyAssignment(prop) || ts.isShorthandPropertyAssignment(prop)) || values.has(prop.name.getText()))
                            return reject(prop,"expected a unique Blueprint output property");
                        const pin = outputs.find(pin=>pin.name === prop.name.getText());
                        if (!pin) return reject(prop,"unknown Blueprint output " + prop.name.getText());
                        values.set(pin.name,expression(ts.isPropertyAssignment(prop) ? prop.initializer : prop.name,scope,pin.type));
                    }
                    if (values.size !== outputs.length) return reject(result,"missing Blueprint output");
                    return {results:outputs.map(pin=>({...pin,value:values.get(pin.name)}))};
                }
                if (ts.isCallExpression(result) && !result.questionDotToken && property(result.expression, "super") &&
                    ["override","interface"].includes(identity.kind)) {
                    const call = parentCall(result,scope);
                    if (!call?.pure && call?.outputs.length === 1 && call.outputs[0].name === returnPin)
                        return {invoke:call,next:{result:{targetCall:call,output:returnPin,type:call.outputs[0].type}}};
                    return reject(result,"parent call must match a Blueprint function");
                }
                const call = reflectedCall(result,scope);
                if (call && !call.pure && call.outputs.length === 1 && call.outputs[0].name === returnPin)
                    return {invoke:call,next:{result:callOutput(call,returnPin)}};
                return { result: expression(result,scope,returnType) };
            }
            reject(node, "unsupported graph statement " + ts.SyntaxKind[node.kind]);
        }
        if (!outputs.length || allowEnd) return {end:true};
        return reject(method, "every execution path must return a value");
    }
    if (actual?.locals) {
        const end = flow(actual.locals,bindings);
        if (!end.end) reject(method,"page data must be pure");
        return bindings;
    }
    const program = flow(nativeDirective(method) ? method.body.statements.slice(1) : method.body.statements, bindings);
    if (used.size !== aliases.size) reject(method, "unused const pin alias");
    return {program, signature:{...signature,...(actual?.signature?.options ? {options:actual.signature.options} : {})}, pins};
}

function returnPins(signature) {
    const pins = Object.entries(signature.options?.outputs ?? {}).map(([name,type])=>({name,type}));
    if (signature.returnType !== "void") pins.unshift({name:returnPin,type:signature.returnType});
    return pins;
}

// Follow execution first, and read data backwards from the inputs used on those paths.
function readGraph(graph, signature, types, page) {
    if (!graph?.nodes || typeof graph.nodes !== "object" || !signature ||
        !(signature.returnType === "void" || pinType(signature.returnType)) ||
        !signature.parameters.every(param => id.test(param.name) && inputType(param.type))) return;
    const {nodes} = graph;
    const outputs = returnPins(signature);
    if (signature.options?.pure || outputs.some(pin=>!id.test(pin.name) || !pinType(pin.type)) || Object.values(nodes).some(node=>node.split)) return;
    const links = new Map(Object.entries(graph.links ?? {}).map(([output, targets]) => [output, [targets].flat()]));
    const incoming = new Map(), receivers = new Map();
    for (const [output, targets] of links) for (const target of targets) {
        if (target.endsWith(".self") && nodes[target.split(".")[0]]?.type==="CallFunction") {
            if (!receivers.has(target)) receivers.set(target,[]);
            receivers.get(target).push(output);
        } else if (incoming.has(target) && !(page && target.endsWith(".execute"))) return;
        incoming.set(target, output);
    }
    const visited = page?.visited ?? new Set();
    const consumed = page?.consumed ?? new Set();
    const consumedDefaults = page?.consumedDefaults ?? new Set();
    const values = page?.values ?? new Map();
    const pureCalls = page?.pureCalls ?? new Map();
    const visiting = new Set();
    const activeLoops = new Map();
    let loopId = 0;
    const entries = Object.keys(nodes).filter(key => graph.event ? nodes[key].type === graph.event.type &&
        nodes[key].member === graph.event.member : nodes[key].type === "FunctionEntry");
    if (entries.length !== 1) return;
    const [entry] = entries;
    const addr = name => [name.slice(0, name.indexOf(".")), name.slice(name.indexOf(".") + 1)];
    const take = endpoint => {
        consumed.add(endpoint);
        return incoming.get(endpoint);
    };
    function value(key, pin, fallback = 0) {
        const endpoint = key + "." + pin;
        if (Object.hasOwn(nodes[key].defaults ?? {}, pin)) consumedDefaults.add(endpoint);
        const defaultValue = Object.hasOwn(nodes[key].defaults ?? {},pin) ? nodes[key].defaults[pin] : fallback;
        const source = take(endpoint);
        if (!source) return isLiteral(defaultValue) ? {literal: defaultValue} : undefined;
        if (Object.hasOwn(nodes[key].defaults ?? {}, pin)) return;
        const [from, output] = addr(source);
        const loop = activeLoops.get(from);
        if (loop?.outputs.has(output)) return loop.outputs.get(output);
        if (values.has(source)) return values.get(source);
        if (visiting.has(source)) return;
        visiting.add(source);
        const node = nodes[from];
        if (!node) return;
        visited.add(from);
        let result;
        const parameter = from === entry && signature.parameters.find(param => param.name === output);
        if (parameter) result = {pin:output,type:parameter.type};
        if (node.type === "VariableGet" && !node.local && id.test(node.member) && output === node.member) {
            const target = graphMember(from,node);
            if (target) result = {member:node.member,key:from,owner:node.owner,receiver:target.receiver,type:target.spec?.type};
        }
        if (["PromotableOperator", "CallFunction"].includes(node.type) && node.owner === math && output === returnPin) {
            const op = [...operators].find(([, member]) => member === node.member)?.[0];
            const inputs = node.type === "CallFunction" ? libraryCalls.get(node.member) : op ? ["A","B"] : undefined;
            const args = inputs?.map(pin => value(from,pin,pin === "bPickA" || node.member.includes("Bool") ? false : 0));
            if (args?.every(Boolean)) result = node.type === "CallFunction" ? {call:node.member,inputs,args,key:from} : {op,args,key:from};
        }
        if (!result && node.type === "CallFunction") {
            const call = pureCalls.get(from) ?? graphInvocation(from,node,true);
            if (call) {
                pureCalls.set(from,call);
                const pin = call.outputs.find(pin=>pin.name === output);
                if (pin) result = {targetCall:call,output,type:pin.type};
            }
        }
        if (node.type === "Select" && output === returnPin) {
            const options = node.select;
            const enumeration = types?.enums[options?.index];
            const pins = options && selectPins(options.index,options.options,enumeration);
            const index = options && readIndex(from,"Index",options.index);
            const args = pins?.map(pin=>value(from,pin,zero(options.result)));
            if (index && pins?.length === options.options && args.every(Boolean) && scalar.includes(options.result))
                result = {select:options,pins,index,args,type:options.result,key:from,
                    enumKeys:enumeration?.entries.map(entry=>options.index + "." + entry.name)};
        }
        if (result) values.set(source, result);
        visiting.delete(source);
        return result;
    }
    function readIndex(key,pin,indexType) {
        const enumeration = types?.enums[indexType];
        const index = value(key,pin,enumeration?.entries[0]?.value ?? enumeration?.entries[0]?.pin ?? zero(indexType));
        if (!index || !("literal" in index) && valueType(index) && valueType(index) !== indexType) return;
        if (enumeration && "literal" in index) {
            const entry = enumeration.entries.find(item=>(item.value ?? item.pin) === index.literal || item.pin === index.literal);
            if (!entry || !indexType.startsWith("UE.")) return;
            return {...index,type:indexType,literal:entry.value ?? entry.pin,source:indexType + "." + entry.name};
        }
        // A literal Name cannot carry its pin type without a typed source expression.
        if (indexType === "BS.Name" && "literal" in index || !valueType(index)) return;
        return index;
    }
    function graphMember(key,node) {
        const pin=key+".self", sources=receivers.get(pin);
        if (sources?.length>1) {
            const targets=sources.map(source=>{
                incoming.set(pin,source);
                return value(key,"self",null);
            });
            const spec=types?.member(node.owner,node.member);
            if (!spec?.inputs || spec.static || spec.pure || spec.outputs.length ||
                targets.some(v=>!v || types.member(v.type,node.member)?.owner!==spec.owner)) return;
            return {spec,receiver:{targets}};
        }
        const connected = incoming.has(key + ".self");
        const receiver = connected ? value(key,"self",null) : undefined;
        if (connected && (!receiver || !node.owner)) return;
        const spec = types?.member(receiver?.type ?? node.owner ?? types.self,node.member,!receiver && !node.owner);
        if (node.owner && (!spec || !ownerMatches(spec.owner,node.owner) || !receiver && !spec.static)) return;
        return {spec,receiver};
    }
    function graphInvocation(key,node,pure) {
        const target = graphMember(key,node);
        if (!target?.spec?.inputs || target.spec.pure !== pure) return;
        const args = target.spec.inputs.map(pin => {
            const fallback = pinDefault(pin);
            if (fallback === undefined && !incoming.has(key + "." + pin.name) && !Object.hasOwn(node.defaults ?? {},pin.name))
                return pin.required || pin.type.startsWith("BS.Ref<") ? undefined : {omitted:true};
            return value(key,pin.name,fallback);
        });
        if (args.some(arg=>!arg)) return;
        const firstOmitted = args.findIndex(arg=>arg.omitted);
        if (firstOmitted >= 0 && args.slice(firstOmitted).some((arg,i)=>!arg.omitted &&
            !("literal" in arg && arg.literal === pinDefault(target.spec.inputs[firstOmitted+i])))) return;
        return {...invocation(target.spec,node.member,node.owner,target.receiver,args),key};
    }
    function flow(output, allowEnd = false) {
        const target = links.get(output)?.[0];
        if (!page || !target?.endsWith(".execute")) return trace(output,allowEnd);
        if (links.get(output).length !== 1) return;
        if (page.paths.has(target)) return page.paths.get(target);
        const result = trace(output,allowEnd);
        if (result) page.paths.set(target,result);
        return result;
    }
    function trace(output, allowEnd) {
        const targets = links.get(output);
        if (!targets && (!outputs.length || allowEnd)) return {end:true};
        if (targets?.length !== 1) return;
        const [key, pin] = addr(targets[0]);
        const active = activeLoops.get(key);
        if (pin === "Break" && active?.spec.stop) {
            take(targets[0]);
            return {stopLoop:active.id};
        }
        const node = nodes[key];
        if (!node || visited.has(key) || pin!=="execute" && !(node.type==="MacroInstance" && pin==="Exec")) return;
        take(targets[0]);
        visited.add(key);
        if (node.type === "IfThenElse") {
            const condition = value(key, "Condition", true);
            const yes = flow(key + ".then",allowEnd), no = flow(key + ".else",allowEnd);
            if (condition && yes && no) return {condition, yes, no, key};
        }
        if (node.type === "Sequence") {
            const count = node.outputs ?? 2;
            if (!Number.isInteger(count) || count < 2 || count > 128) return;
            const sequence = Array.from({length:count},(_,i)=>flow(key+".then_"+i,true));
            if (sequence.every(Boolean)) return {sequence,key};
        }
        if (node.type === "MacroInstance" && node.macro?.startsWith(standardMacro)) {
            const name = Object.keys(standardLoops).find(name=>standardMacro + standardLoops[name].macro === node.macro);
            if (!name) return;
            const spec = standardLoops[name];
            const args = spec.inputs.map(pin=>value(key,pin,spec.array ? null : spec.condition ? false : 0));
            const arrayType = spec.array ? node.arrayType : undefined;
            if (args.some(arg=>!arg) || spec.array && (!arrayType?.endsWith("[]") || valueType(args[0]) !== arrayType)) return;
            const id = loopId++;
            activeLoops.set(key,{id,spec,outputs:new Map(spec.outputs.map(([pin,,type])=>[pin,{loopData:id,pin,type:type ?? arrayType.slice(0,-2)}]))});
            const body = flow(key + ".LoopBody",true);
            activeLoops.delete(key);
            const next = flow(key + ".Completed",allowEnd);
            if (body && next) return {loop:name,id,body,next,args,arrayType,key};
        }
        if (node.switch && Object.values(switchTypes).concat("SwitchEnum").includes(node.type)) {
            const options = node.switch;
            const indexType = Object.keys(switchTypes).find(type=>switchTypes[type] === node.type) ??
                Object.keys(types?.enums ?? {}).find(type=>type.startsWith("UE.") && types.enums[type].path === options.enum);
            const enumeration = types?.enums[indexType];
            const selection = indexType && readIndex(key,"Selection",indexType);
            const pins = options.cases ?? enumeration?.entries.map(entry=>entry.pin);
            if (!selection || !pins || !pins.length && indexType === "BS.int32") return;
            const branches = pins.map((pin,i)=>({pin,label:enumeration ? indexType + "." + enumeration.entries[i].name :
                JSON.stringify(indexType === "BS.int32" ? Number(pin) : pin),flow:flow(key + "." + pin,true)}));
            if (options.default) branches.push({pin:"Default",flow:flow(key + ".Default",true)});
            if (branches.every(branch=>branch.flow)) return {switchType:node.type,switch:options,selection,branches,indexType,key};
        }
        if (node.type === "FunctionResult") {
            if (!outputs.length) return {exitVoid:true,key};
            if (outputs.some(pin=>pin.name !== returnPin)) {
                const results = outputs.map(pin=>({...pin,value:value(key,pin.name,pinDefault(pin))}));
                if (results.every(pin=>pin.value)) return {results,key};
                return;
            }
            const result = value(key, returnPin, zero(signature.returnType));
            if (result) return {result, key};
        }
        if (node.type === "VariableSet" && !node.local && id.test(node.member)) {
            const target = graphMember(key,node);
            if (!target) return;
            const fallback = pinDefault(target.spec ?? {});
            if (fallback === undefined && !incoming.has(key + "." + node.member) &&
                !Object.hasOwn(node.defaults ?? {},node.member)) return;
            const input = value(key,node.member,fallback);
            if (!input) return;
            const write = {write:node.member,owner:node.owner,receiver:target.receiver,value:input,key};
            const source = key + ".Output_Get";
            const output = {written:write};
            values.set(source,output);
            const next = flow(key + ".then",allowEnd);
            values.delete(source);
            if (next) return {...write,output:links.has(source) ? output : undefined,next};
        }
        if (node.type === "CallFunction") {
            const call = graphInvocation(key,node,false);
            if (!call) return;
            for (const pin of call.outputs) values.set(key + "." + pin.name,{targetCall:call,output:pin.name,type:pin.type});
            const next = flow(key + ".then",allowEnd);
            for (const pin of call.outputs) values.delete(key + "." + pin.name);
            if (next) return {invoke:call,next};
        }
        if (node.type === "CallParentFunction" && ["override","interface"].includes(graph.kind) &&
            node.member === graph.name && (ownerMatches(node.owner,graph.owner) || ownerMatches(node.owner,types?.parent))) {
            const targets = links.get(key + ".then");
            if (targets?.length === 1) {
                const [exit, input] = addr(targets[0]);
                if (input === "execute" && !visited.has(exit) && nodes[exit]?.type === "FunctionResult" &&
                    incoming.get(exit + "." + returnPin) === key + "." + returnPin) {
                    take(targets[0]);
                    take(exit + "." + returnPin);
                    visited.add(exit);
            const parent = signature.parameters.map(param=>value(key,param.name,pinDefault(param) ?? zero(param.type)));
                    return parent.every(Boolean) ? {parent,key,exit,parentOwner:node.owner} : undefined;
                }
            }
            const spec = types?.member(types.parent,node.member) ?? (node.member==="UserConstructionScript"?{inputs:[],outputs:[],pure:false}:undefined);
            if (!spec?.inputs || spec.pure || spec.outputs.some(pin=>links.has(key + "." + pin.name))) return;
            const args = spec.inputs.map(pin=>value(key,pin.name,pinDefault(pin)));
            if (args.some(arg=>!arg)) return;
            const next = flow(key + ".then",allowEnd);
            if (next) return {invoke:{...invocation(spec,node.member,node.owner,undefined,args),parent:true,key},next};
        }
    }
    visited.add(entry);
    const program = flow(entry + ".then");
    if (page && program) return {program,signature,pins:signature.parameters,entry};
    if (!program || visited.size !== Object.keys(nodes).length || [...incoming.keys()].some(target => !consumed.has(target)) ||
        Object.entries(nodes).some(([key, node]) => key !== entry && (node.state && !(node.state==="developmentOnly" && node.member==="PrintString" &&
            node.owner==="UE.KismetSystemLibrary" && node.properties?.userState===false) || node.properties?.displayDisabled) ||
            Object.keys(node.defaults ?? {}).some(pin => !consumedDefaults.has(key + "." + pin)))) return;
    return {program, signature, pins: signature.parameters, entry};
}

function lowerGraph(identity, model, existingModel, existing) {
    const nodes = {}, links = {}, originals = new Map(), lowered = new Map(), loops = new Map();
    const usedKeys = new Set(Object.keys(existing?.nodes ?? {}));
    let serial = 0;
    function node(type, original, fields = {}) {
        const index = serial++;
        let name = original ?? type + index;
        if (!original) while (usedKeys.has(name) || Object.hasOwn(nodes, name)) name += "_";
        nodes[name] = {type, ...fields};
        originals.set(index, name);
        return name;
    }
    const {event,...graphIdentity} = identity;
    let entry;
    const execution = new Map();
    function connect(output, input) {
        (links[output] ??= []).push(input);
    }
    function wire(value, key, pin, fallback) {
        if (value.omitted) return;
        if ("literal" in value) {
            if (value.literal !== fallback) (nodes[key].defaults ??= {})[pin] = value.literal;
            return;
        }
        if (value.loopData !== undefined) return connect(loops.get(value.loopData) + "." + value.pin,key + "." + pin);
        if (value.pin) return connect(entry + "." + value.pin, key + "." + pin);
        if (value.targetCall) {
            const from = lowered.get(value.targetCall) ?? lowerCall(value.targetCall);
            connect(from + "." + value.output,key + "." + pin);
            return;
        }
        if (value.written) return connect(lowered.get(value.written) + ".Output_Get",key + "." + pin);
        if (!lowered.has(value)) {
            const from = value.member ? node("VariableGet", value.key, {member:value.member,...(value.owner ? {owner:value.owner} : {})}) :
                value.select ? node("Select",value.key,{select:value.select}) :
                value.invocation ? lowerCall(value) :
                node(value.call ? "CallFunction" : "PromotableOperator", value.key, {owner: math, member: value.call ?? operators.get(value.op)});
            lowered.set(value, from);
            if (value.receiver && !value.invocation) wire(value.receiver,from,"self");
            if (value.select) {
                wire(value.index,from,"Index",value.enumKeys ? undefined : zero(value.select.index));
                value.args.forEach((arg,i)=>wire(arg,from,value.pins[i],zero(value.select.result)));
            } else if (value.args && !value.invocation) {
                const inputs = value.inputs ?? ["A","B"];
                value.args.forEach((arg,i) => wire(arg,from,inputs[i],value.call && (inputs[i] === "bPickA" || value.call.includes("Bool")) ? false : 0));
            }
        }
        connect(lowered.get(value) + "." + (value.member ?? value.outputs?.[0]?.name ?? returnPin), key + "." + pin);
    }
    function lowerCall(call) {
        const key = node(call.parent ? "CallParentFunction" : "CallFunction",call.key,{member:call.invocation,...(call.owner ? {owner:call.owner} : {})});
        if (call.invocation==="PrintString" && call.owner==="UE.KismetSystemLibrary") {
            nodes[key].state="developmentOnly";
            nodes[key].properties={userState:false};
        }
        lowered.set(call,key);
        if (call.receiver?.targets) call.receiver.targets.forEach(target=>wire(target,key,"self"));
        else if (call.receiver) wire(call.receiver,key,"self");
        call.args.forEach((arg,i)=>wire(arg,key,call.inputs[i],call.defaults[i]));
        return key;
    }
    function flow(statement, output) {
        if (statement.end) return;
        if (execution.has(statement)) return connect(output,execution.get(statement));
        emit(statement,output);
        if (links[output]) execution.set(statement,links[output][0]);
    }
    function emit(statement,output) {
        if (statement.stopLoop !== undefined) {
            connect(output,loops.get(statement.stopLoop) + ".Break");
        } else if (statement.loop) {
            const spec = standardLoops[statement.loop];
            const macro = node("MacroInstance",statement.key,{macro:standardMacro + spec.macro,...(spec.array ? {arrayType:statement.arrayType} : {})});
            loops.set(statement.id,macro);
            connect(output,macro + (spec.array?".Exec":".execute"));
            statement.args.forEach((arg,i)=>wire(arg,macro,spec.inputs[i],spec.condition ? false : 0));
            flow(statement.body,macro + ".LoopBody");
            flow(statement.next,macro + ".Completed");
        } else if (statement.write) {
            const write = node("VariableSet",statement.key,{member:statement.write,...(statement.owner ? {owner:statement.owner} : {})});
            connect(output,write + ".execute");
            if (statement.receiver) wire(statement.receiver,write,"self");
            if ("literal" in statement.value) (nodes[write].defaults ??= {})[statement.write] = statement.value.literal;
            else wire(statement.value,write,statement.write);
            if (statement.output) lowered.set(statement.output.written,write);
            flow(statement.next,write + ".then");
        } else if (statement.invoke) {
            const call = lowerCall(statement.invoke);
            connect(output,call + ".execute");
            flow(statement.next,call + ".then");
        } else if (statement.switch) {
            const selected = node(statement.switchType,statement.key,{switch:statement.switch});
            connect(output,selected + ".execute");
            wire(statement.selection,selected,"Selection",statement.switch.enum ? undefined : zero(statement.indexType));
            statement.branches.forEach(branch=>flow(branch.flow,selected + "." + branch.pin));
        } else if (statement.sequence) {
            const count = statement.sequence.length;
            const sequence = node("Sequence",statement.key,count===2 ? {} : {outputs:count});
            connect(output,sequence+".execute");
            statement.sequence.forEach((branch,i)=>flow(branch,sequence+".then_"+i));
        } else if (statement.condition) {
            const branch = node("IfThenElse", statement.key);
            connect(output, branch + ".execute");
            wire(statement.condition, branch, "Condition", true);
            flow(statement.yes, branch + ".then");
            flow(statement.no, branch + ".else");
        } else if (statement.parent) {
            const parent = node("CallParentFunction", statement.key, {member: identity.name, owner: statement.parentOwner ?? identity.owner});
            connect(output, parent + ".execute");
            statement.parent.forEach((value, i) => wire(value, parent, model.pins[i].name, zero(model.pins[i].type)));
            const exit = node("FunctionResult", statement.exit);
            connect(parent + ".then", exit + ".execute");
            connect(parent + "." + returnPin, exit + "." + returnPin);
        } else {
            const exit = node("FunctionResult", statement.key);
            connect(output, exit + ".execute");
            if (statement.results) statement.results.forEach(pin=>wire(pin.value,exit,pin.name,pinDefault(pin)));
            else if (!statement.exitVoid) wire(statement.result, exit, returnPin, zero(model.signature.returnType));
        }
    }
    for (const item of model.entries ?? [{...model,event}]) {
        entry = node(item.event?.type ?? "FunctionEntry",item.entry,item.event);
        flow(item.program,entry+".then");
    }
    const graph = {...graphIdentity,nodes,links};
    if (!existing) return {graph, originals};
    const before = existingModel ? lowerGraph(identity, existingModel) : undefined;
    // Keep old node keys only when the same slot still describes the same UE node.
    const renamed = new Map();
    for (const [index, name] of originals) {
        const next = nodes[name];
        const eventKey=model.entries && ["Event","CustomEvent"].includes(next.type) ?
            existingModel?.entries.find(e=>e.event.member===next.member)?.entry : undefined;
        const prior = eventKey ?? before?.originals.get(index) ?? (before ? undefined : Object.keys(existing.nodes)
            .find(key => existing.nodes[key].type === next.type && ![...renamed.values()].includes(key)));
        const old = existing.nodes[prior];
        if (old && ![...renamed.values()].includes(prior) && old.type === next.type && old.member === next.member && old.owner === next.owner) {
            for (const field of ["pos", "size", "comment", "properties"])
                if (old[field] !== undefined) next[field] = old[field];
            renamed.set(name, prior);
        }
    }
    // Lay out from producers to consumers. An execution branch uses the same columns
    // as its data dependencies, and multiple nodes in one column get separate rows.
    const dependencies = new Map();
    const nodeKey = pin => pin.slice(0,pin.indexOf("."));
    for (const [from,targets] of Object.entries(links)) for (const target of targets) {
        const key = nodeKey(target);
        if (nodes[key].type === "MacroInstance" && target.endsWith(".Break")) continue;
        if (!dependencies.has(key)) dependencies.set(key,[]);
        dependencies.get(key).push(nodeKey(from));
    }
    const columns = new Map();
    function column(name) {
        if (!columns.has(name)) columns.set(name,Math.max(-1,...(dependencies.get(name) ?? []).map(column)) + 1);
        return columns.get(name);
    }
    const occupied = [...renamed.keys()].map(key => nodes[key].pos ?? [0,0]);
    const withLayout = {};
    for (const name of originals.values()) {
        const next = nodes[name];
        if (!renamed.has(name)) {
            const x = column(name) * 256;
            let y = ["VariableGet","PromotableOperator","CallFunction"].includes(next.type) ? 192 : 0;
            while (occupied.some(([left,top]) => Math.abs(left-x) < 224 && Math.abs(top-y) < 160)) y += 192;
            next.pos = [x,y];
            occupied.push(next.pos);
        }
        withLayout[renamed.get(name) ?? name] = next;
    }
    const rename = pin => (renamed.get(pin.slice(0, pin.indexOf("."))) ?? pin.slice(0, pin.indexOf("."))) + pin.slice(pin.indexOf("."));
    return {graph: {...graph, nodes: withLayout,
        links: Object.fromEntries(Object.entries(links).map(([from, to]) => [rename(from), to.map(rename)]))}, originals, renamed};
}

function canonical(identity, model) {
    // Retain object identity when removing editor keys. Repeated output references become one node.
    const copies = new Map();
    function copy(value) {
        if (Array.isArray(value)) return value.map(copy);
        if (!value || typeof value !== "object") return value;
        if (!copies.has(value)) copies.set(value, Object.fromEntries(Object.entries(value)
            .filter(([key]) => !["key", "exit"].includes(key)).map(([key, item]) => [key, copy(item)])));
        return copies.get(value);
    }
    if (model.entries) return lowerGraph(identity,{entries:model.entries.map(item=>({
        event:item.event,program:copy(item.program)
    }))}).graph;
    return lowerGraph(identity, {...model, program: copy(model.program), entry: undefined}).graph;
}

function bodySource(model, parameters, indent, method, directive = true) {
    const count = new Map();
    function collect(node) {
        count.set(node, (count.get(node) ?? 0) + 1);
        if (count.get(node) === 1) {
            if (node.targetCall) collect(node.targetCall);
            if (node.receiver) collect(node.receiver);
            node.targets?.forEach(collect);
            if (node.select) collect(node.index);
            node.args?.forEach(collect);
        }
    }
    const visits = new Map(), helpers = new Map();
    function inspect(node) {
        if (model.entries && !node.end) {
            visits.set(node,(visits.get(node) ?? 0)+1);
            if (visits.get(node)>1) return;
        }
        if (node.write) { if (node.receiver) collect(node.receiver); collect(node.value); inspect(node.next); }
        else if (node.invoke) { collect(node.invoke); inspect(node.next); }
        else if (node.switch) { collect(node.selection); node.branches.forEach(branch=>inspect(branch.flow)); }
        else if (node.loop) { node.args.forEach(collect); inspect(node.body); inspect(node.next); }
        else if (node.sequence) node.sequence.forEach(inspect);
        else if (node.condition) { collect(node.condition); inspect(node.yes); inspect(node.no); }
        else if (node.parent) node.parent.forEach(collect);
        else if (node.results) node.results.forEach(pin=>collect(pin.value));
        else if (node.result) collect(node.result);
    }
    if (model.entries) model.entries.forEach(e=>inspect(e.program)); else inspect(model.program);
    const aliases = new Map(), declarations = [], loopScopes = new Map();
    const names = new Set(parameters.map(param => param.name));
    let pins = new Map(model.pins.map((param, i) => [param.name, parameters[i].name]));
    function uniqueName(base) {
        let name = base;
        for (let i = 2; names.has(name) || ts.stringToToken(name) !== undefined; ++i) name = base + i;
        names.add(name);
        return name;
    }
    function dependsOn(value,id) {
        return value.loopData === id || value.targetCall && dependsOn(value.targetCall,id) ||
            value.receiver && dependsOn(value.receiver,id) || value.index && dependsOn(value.index,id) ||
            value.args?.some(arg=>dependsOn(arg,id));
    }
    function declareAlias(node,name,text,type) {
        const scope = [...loopScopes].reverse().find(([id])=>dependsOn(node,id))?.[1];
        (scope?.declarations ?? declarations).push((scope?.margin ?? indent + "\t") + "const " + name +
            (type ? ": " + type : "") + " = " + text + ";");
    }
    function callSource(node) {
        let count = node.args.length;
        while (count && (node.args[count-1].omitted || "literal" in node.args[count-1] &&
            node.args[count-1].literal === node.defaults[count-1])) --count;
        const receiver = node.parent ? "super" : node.receiver ? expression(node.receiver) : node.owner ?? "this";
        return receiver + "." + node.invocation + "(" + node.args.slice(0,count).map(arg=>expression(arg)).join(", ") + ")";
    }
    function expression(node, minimum = 0) {
        if (node.targets) return "BS.targets("+node.targets.map(v=>expression(v)).join(", ")+")";
        if (node.loopData !== undefined) return loopScopes.get(node.loopData).names.get(node.pin);
        if (node.pin) return pins.get(node.pin);
        if ("literal" in node) return node.source ?? JSON.stringify(node.literal);
        if (node.targetCall) {
            const call = node.targetCall;
            const named = call.outputs.some(pin=>pin.name !== returnPin);
            if (!aliases.has(call) && call.pure && !named && count.get(call) === 1 && count.get(node) === 1) return callSource(call);
            if (!aliases.has(call)) {
                const name = uniqueName("result");
                const text = callSource(call);
                aliases.set(call,name);
                declareAlias(call,name,text);
            }
            return aliases.get(call) + (named ? "." + node.output : "");
        }
        if (aliases.has(node)) return aliases.get(node);
        const order = precedence.get(node.op);
        const text = node.member ? (node.receiver ? expression(node.receiver) : "this") + "." + node.member :
            node.select ? selectSource(node) :
            node.invocation ? callSource(node) : node.call ?
            math + "." + node.call + "(" + node.args.map(arg => expression(arg)).join(", ") + ")" :
            expression(node.args[0], order) + " " + node.op + " " + expression(node.args[1], order + 1);
        if (count.get(node) > 1) {
            const base = node.op === "+" ? "total" : node.member ? node.member[0].toLowerCase() + node.member.slice(1) : "condition";
            const name = uniqueName(base);
            aliases.set(node, name);
            declareAlias(node,name,text,node.select?.result);
            return name;
        }
        return node.op && order < minimum ? "(" + text + ")" : text;
    }
    function selectSource(node) {
        const args = node.args.map(arg=>expression(arg));
        const options = node.enumKeys ? "{ " + args.map((arg,i)=>"[" + node.enumKeys[i] + "]: " + arg).join(", ") + " }" :
            node.select.index === "boolean" ? "{ false: " + args[0] + ", true: " + args[1] + " }" : "[" + args.join(", ") + "]";
        return "BS.select(" + expression(node.index) + ", " + options + ")";
    }
    function flow(node, margin) {
        if (node.end) return [];
        if (visits.get(node)>1) {
            if (!helpers.has(node)) {
                const name=uniqueName("shared");
                helpers.set(node,name);
                visits.set(node,1);
                const body=flow(node,indent+"\t\t");
                visits.set(node,2);
                declarations.push(indent+"\tconst "+name+" = () => {",...body,indent+"\t};");
            }
            return [margin+helpers.get(node)+"();"];
        }
        if (node.stopLoop !== undefined) return [margin + loopScopes.get(node.stopLoop).stop + "();"];
        if (node.loop) {
            const spec = standardLoops[node.loop];
            const args = node.args.map(arg=>expression(arg));

            const scope = {names:new Map(),declarations:[],margin:margin + "\t"};
            const params = spec.outputs.map(([pin,base])=>{
                const name = uniqueName(base);
                scope.names.set(pin,name);
                return name;
            });
            if (spec.stop) params.push(scope.stop = uniqueName("stop"));
            loopScopes.set(node.id,scope);
            const body = flow(node.body,scope.margin);
            loopScopes.delete(node.id);
            const header=node.loop==="forLoop" ? "for (let "+params[0]+" = "+args[0]+"; "+params[0]+" <= "+args[1]+"; "+params[0]+"++)" :
                node.loop==="whileLoop" ? "while ("+args[0]+")" :
                node.loop==="forEach" && ![...scope.declarations,...body].some(line=>line.includes(params[1])) ?
                    "for (const "+params[0]+" of "+args[0]+")" : undefined;
            if (header) return [margin+header+" {",...scope.declarations,...body,margin+"}",...flow(node.next,margin)];
            return [margin + "BS." + node.loop + "(" + [...args,params.length === 1 ? params[0] : "(" + params.join(", ") + ")"].join(", ") + " => {",
                ...scope.declarations,...body,margin + "});",...flow(node.next,margin)];
        }
        if (node.exitVoid) return [margin + "return;"];
        if (node.invoke) {
            const text = callSource(node.invoke);
            let binding = "";
            if (count.get(node.invoke) > 1) {
                const name = uniqueName("result");
                aliases.set(node.invoke,name);
                binding = "const " + name + " = ";
            }
            return [margin + binding + text + ";",...flow(node.next,margin)];
        }
        if (node.switch) {
            const selection = expression(node.selection);
            const input = node.switch.caseSensitive ? "BS.caseSensitive(" + selection + ")" : selection;
            return [margin + "switch (" + input + ") {", ...node.branches.flatMap(branch=>{
                const label = branch.label === undefined ? "default:" : "case " + branch.label + ":";
                return [margin + "\t" + label,...flow(branch.flow,margin + "\t\t"),
                    ...(branch.flow.end || branch.flow.next || branch.flow.sequence ? [margin + "\t\tbreak;"] : [])];
            }),margin + "}"];
        }
        if (node.sequence) return [margin+"BS.sequence(",...node.sequence.flatMap((branch,i)=>[
            margin+"\t() => {",...flow(branch,margin+"\t\t"),margin+"\t}"+(i+1 < node.sequence.length ? "," : "")]),margin+");"];
        if (node.write) {
            const assignment = (node.receiver ? expression(node.receiver) : "this") + "." + node.write + " = " + expression(node.value);
            if (node.output) {
                // Place the write at its execution point. The alias names the set node's data output.
                let name = "written";
                for (let i = 2; names.has(name); ++i) name = "written" + i;
                names.add(name);
                aliases.set(node.output,name);
                return [margin + "const " + name + " = (" + assignment + ");", ...flow(node.next,margin)];
            }
            return [margin + assignment + ";", ...flow(node.next,margin)];
        }
        if (node.condition) return [margin + "if (" + expression(node.condition) + ") {",
            ...flow(node.yes, margin + "\t"), margin + "} else {", ...flow(node.no, margin + "\t"), margin + "}"];
        if (node.parent) return [margin + "return super." + method + "(" + node.parent.map(arg => expression(arg)).join(", ") + ");"];
        if (node.results) return [margin + "return { " + node.results.map(pin=>pin.name + ": " + expression(pin.value)).join(", ") + " };"];
        return [margin + "return " + expression(node.result) + ";"];
    }
    if (model.entries) {
        const lines=[];
        let group;
        for (const item of model.entries) {
            const call=item.kind==="implementsEvents" ? "implementsEvents("+item.event.owner+", " : item.kind+"(";
            if (group!==call) {
                if (group) lines.push(indent+"\t});");
                lines.push(indent+"\tBS."+call+"{");
                group=call;
            }
            pins=new Map(item.pins.map(p=>[p.name,p.name]));
            const args=item.pins.map(p=>p.name+": "+p.type).join(", ");
            lines.push(indent+"\t\t"+item.event.member+": ("+args+") => {",
                ...flow(item.program,indent+"\t\t\t"),indent+"\t\t},");
        }
        if (group) lines.push(indent+"\t});");
        return ["{",...declarations,...lines,indent+"}"].join("\n");
    }
    const statements = flow(model.program, indent + "\t");
    return ["{", ...(directive ? [indent + '\t"use blueprint";'] : []), ...declarations, ...statements, indent + "}"].join("\n");
}

module.exports = { explicitBody, nativeDirective, hasNativeBody, graphStub, usesLegacySelf, usesThis, methodSignature, pinType, inputType, returnPins, graphTypes, readBody, readGraph, lowerGraph, canonical, bodySource };
