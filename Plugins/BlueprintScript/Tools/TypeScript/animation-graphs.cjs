const ts = require("./check-dependencies.cjs")();
const { fail } = require("./compiler.cjs");
const fs = require("node:fs");

function parseAnimation(source, filename) {
    const file = ts.createSourceFile(filename, source, ts.ScriptTarget.Latest, true);
    if (file.parseDiagnostics.length) {
        const diagnostic = file.parseDiagnostics[0];
        const pos = file.getLineAndCharacterOfPosition(diagnostic.start);
        throw Error(filename + "(" + (pos.line + 1) + "," + (pos.character + 1) + "): " +
            ts.flattenDiagnosticMessageText(diagnostic.messageText, "\n"));
    }

    const constants = new Map();
    const classes = [];
    function fields(node, names) {
        if (!node || !ts.isObjectLiteralExpression(node)) fail(node ?? file, "Expected an object literal");
        const result = new Map();
        for (const property of node.properties) {
            if (!ts.isPropertyAssignment(property) ||
                !(ts.isIdentifier(property.name) || ts.isStringLiteral(property.name)) ||
                (names && !names.includes(property.name.text)) || result.has(property.name.text))
                fail(property, "Unexpected or duplicate object property");
            result.set(property.name.text, property.initializer);
        }
        return result;
    }

    function value(node) {
        if (!node) fail(file, "Missing animation argument");
        if (ts.isStringLiteralLike(node)) return node.text;
        if (ts.isNumericLiteral(node)) {
            const number = Number(node.text);
            if (Number.isFinite(number)) return number;
        }
        if (node.kind === ts.SyntaxKind.TrueKeyword) return true;
        if (node.kind === ts.SyntaxKind.FalseKeyword) return false;
        if (ts.isAsExpression(node) && node.type.getText() === "const") return value(node.expression);
        if (ts.isIdentifier(node) && constants.has(node.text)) return constants.get(node.text);
        if (ts.isObjectLiteralExpression(node))
            return Object.fromEntries(Array.from(fields(node), ([name, expression]) => [name, value(expression)]));
        if (ts.isPropertyAccessExpression(node) && !node.questionDotToken) {
            const owner = value(node.expression);
            if (owner && typeof owner === "object" && Object.hasOwn(owner, node.name.text)) return owner[node.name.text];
        }
        if (ts.isBinaryExpression(node) && node.operatorToken.kind === ts.SyntaxKind.PlusToken) {
            const left = value(node.left), right = value(node.right);
            if (typeof left === "string" && typeof right === "string") return left + right;
        }
        fail(node, "Expected a static animation value");
    }

    function bindings(statement, add) {
        if (!ts.isVariableStatement(statement) || statement.modifiers?.length ||
            !(statement.declarationList.flags & ts.NodeFlags.Const)) fail(statement, "Expected const declarations");
        for (const declaration of statement.declarationList.declarations) {
            if (!ts.isIdentifier(declaration.name) || !declaration.initializer)
                fail(declaration, "Expected an initialized const name");
            add(declaration.name.text, declaration.initializer);
        }
    }
    for (const statement of file.statements) {
        if (ts.isClassDeclaration(statement)) classes.push(statement);
        else if (ts.isImportDeclaration(statement) &&
            ["ue", "blueprintscript"].includes(statement.moduleSpecifier.text)) continue;
        else bindings(statement, (name, initializer) => {
            if (constants.has(name) || ["BS", "UE"].includes(name)) fail(initializer, "Duplicate or reserved constant");
            constants.set(name, value(initializer));
        });
    }

    function decorator(node, expected) {
        const decorators = ts.getDecorators(node) ?? [];
        if (decorators.length !== 1) fail(node, "Expected " + expected);
        const call = decorators[0].expression;
        if (!ts.isCallExpression(call) || call.expression.getText() !== expected)
            fail(call, "Expected " + expected);
        return call.arguments;
    }
    const cls = classes[0];
    if (classes.length !== 1 || !cls.name || !cls.modifiers?.some(m => m.kind === ts.SyntaxKind.DefaultKeyword) ||
        cls.heritageClauses?.length !== 1 || cls.heritageClauses[0].getText() !== "extends UE.AnimInstance")
        fail(file, "Expected one default class extending UE.AnimInstance");
    const options = decorator(cls, "BS.AnimBlueprint");
    if (options.length !== 1) fail(cls, "Expected animation blueprint options");
    const settings = fields(options[0], ["skeleton", "parent"]);
    const skeleton = value(settings.get("skeleton"));
    const parent = settings.has("parent") ? value(settings.get("parent")) : "";
    if (typeof parent !== "string" || (parent && !parent.startsWith("/"))) fail(cls, "Expected a parent class path");
    if (typeof skeleton !== "string" || !skeleton.startsWith("/")) fail(cls, "Expected a skeleton asset path");

    const methods = new Map();
    for (const method of cls.members) {
        if (!ts.isMethodDeclaration(method) || !ts.isIdentifier(method.name) || !method.body ||
            method.parameters.length || method.typeParameters?.length ||
            method.questionToken || method.asteriskToken || method.modifiers?.some(m =>
                !ts.isDecorator(m) && ![ts.SyntaxKind.PublicKeyword, ts.SyntaxKind.PrivateKeyword,
                    ts.SyntaxKind.ProtectedKeyword].includes(m.kind)) ||
            !["BS.Pose", "boolean"].includes(method.type?.getText()))
            fail(method, "Expected a parameterless animation graph or boolean transition method");
        const name = method.name.text;
        const kind = name === "AnimGraph" ? "BS.AnimGraph" : ts.getDecorators(method)?.length ? "BS.StateMachine" : "";
        if (kind && (method.type.getText() !== "BS.Pose" || decorator(method, kind).length))
            fail(method, "Expected a pose graph without decorator arguments");
        const key = name.toLowerCase();
        if (methods.has(key)) fail(method, "Duplicate graph name");
        methods.set(key, { method, name, kind });
    }

    function reference(node) {
        if (!node || !ts.isPropertyAccessExpression(node) || node.questionDotToken ||
            node.expression.kind !== ts.SyntaxKind.ThisKeyword) fail(node ?? file, "Expected this.Method");
        const target = methods.get(node.name.text.toLowerCase());
        if (!target || target.name !== node.name.text) fail(node, "Unknown graph method");
        return target;
    }

    const active = new Set();
    const used = new Set();
    function graph(target, kind) {
        const { method, name } = target;
        if (target.kind !== kind || method.type.getText() !== "BS.Pose")
            fail(method, "Invalid pose method in this graph");
        if (active.has(target)) fail(method, "Recursive graph reference");
        active.add(target);
        used.add(target);
        const nodes = [];
        const locals = new Map();
        const read = (node, type) => {
            const result = value(node);
            if (typeof result !== type || (type === "string" && !result)) fail(node, "Expected " + type);
            return result;
        };
        const add = (kind, properties) => {
            nodes.push({ kind, ...properties });
            return nodes.length - 1;
        };
        function rule(referenceNode) {
            const { method, kind } = reference(referenceNode);
            if (kind || method.type.getText() !== "boolean") fail(method, "Expected a boolean transition method");
            const [statement, extra] = method.body.statements;
            if (!statement || extra || !ts.isReturnStatement(statement))
                fail(method, "Expected a constant boolean transition return");
            used.add(reference(referenceNode));
            return read(statement.expression, "boolean");
        }
        function call(node, name, count) {
            if (!ts.isCallExpression(node) || node.questionDotToken || node.typeArguments?.length ||
                node.expression.getText() !== "BS." + name || node.arguments.length !== count)
                fail(node, "Expected BS." + name);
            return node.arguments;
        }
        function machine(node, options) {
            if (kind !== "BS.StateMachine") fail(node, "Declare state machines in @BS.StateMachine() methods");
            const config = fields(options, ["entry", "states", "transitions"]);
            const states = config.get("states"), transitions = config.get("transitions");
            if (!states || !transitions || !ts.isArrayLiteralExpression(states) || !ts.isArrayLiteralExpression(transitions))
                fail(node, "Expected state and transition arrays");
            const stateMethods = states.elements.map(reference);
            if (!stateMethods.length || new Set(stateMethods).size !== stateMethods.length) fail(states, "Invalid state list");
            function stateIndex(ref) {
                const index = stateMethods.indexOf(reference(ref));
                if (index < 0) fail(ref, "State is outside this machine");
                return index;
            }
            const entry = stateIndex(config.get("entry"));
            const rules = transitions.elements.map(transition => {
                const [from, to, options] = call(transition, "transition", 3);
                const config = fields(options, ["rule", "blend"]);
                const duration = read(fields(config.get("blend"), ["duration"]).get("duration"), "number");
                if (duration < 0 || duration > 3.402823466e38) fail(options, "Invalid transition duration");
                return { from: stateIndex(from), to: stateIndex(to), duration, enabled: rule(config.get("rule")) };
            });
            return add("machine", { name, entry, transitions: rules,
                states: stateMethods.map(target => ({ name: target.name, graph: graph(target, "") })) });
        }
        function pose(node) {
            if (!node) fail(method, "Missing pose expression");
            if (ts.isIdentifier(node) && locals.has(node.text)) return locals.get(node.text);
            if (!ts.isCallExpression(node) || node.questionDotToken || node.typeArguments?.length)
                fail(node, "Expected a pose node or local pose name");
            const args = node.arguments;
            if (ts.isPropertyAccessExpression(node.expression) && node.expression.expression.kind === ts.SyntaxKind.ThisKeyword) {
                if (args.length) fail(node, "State machine calls have no arguments");
                const child = graph(reference(node.expression), "BS.StateMachine");
                const root = child.nodes[child.output];
                return add(root.kind, root);
            }
            switch (node.expression.getText()) {
                case "BS.sequencePlayer":
                    if (args.length === 1) return add("sequence", { asset: read(args[0], "string") });
                    break;
                case "BS.blendSpacePlayer":
                    if (args.length === 2) return add("blendSpace", { asset: read(args[0], "string"), x: read(args[1], "number") });
                    break;
                case "BS.saveCachedPose":
                    if (args.length === 2 && kind === "BS.AnimGraph")
                        return add("save", { name: read(args[0], "string"), source: pose(args[1]) });
                    break;
                case "BS.useCachedPose":
                    if (args.length === 1 && ts.isIdentifier(args[0])) {
                        const cache = locals.get(args[0].text);
                        if (nodes[cache]?.kind === "save") return add("use", { cache });
                    }
                    break;
                case "BS.slot":
                    if (args.length === 2) return add("slot", { source: pose(args[0]), name: read(args[1], "string") });
                    break;
                case "BS.blendByBool":
                    if (args.length === 1) {
                        const config = fields(args[0], ["active", "whenTrue", "whenFalse"]);
                        return add("bool", { active: read(config.get("active"), "boolean"),
                            whenTrue: pose(config.get("whenTrue")), whenFalse: pose(config.get("whenFalse")) });
                    }
                    break;
                case "BS.stateMachine":
                    if (args.length === 1) return machine(node, args[0]);
                    break;
            }
            fail(node, "Unsupported animation node or arguments");
        }

        const statements = method.body.statements;
        const last = statements.at(-1);
        if (!last || !ts.isReturnStatement(last)) fail(method, "Expected a final pose return");
        if (kind === "BS.StateMachine" && (statements.length !== 1 || last.expression?.expression?.getText() !== "BS.stateMachine"))
            fail(method, "State machine methods return a single BS.stateMachine definition");
        for (const statement of statements.slice(0, -1)) bindings(statement, (local, initializer) => {
            if (locals.has(local) || local === "BS") fail(initializer, "Duplicate or reserved pose name");
            locals.set(local, pose(initializer));
        });
        const output = pose(last.expression);
        if (nodes[output].kind === "save") fail(last, "Return a Use Cached Pose node");
        active.delete(target);
        return { nodes, output };
    }

    const main = methods.get("animgraph");
    if (!main && parent && !methods.size) return { skeleton, parent };
    if (!main || main.name !== "AnimGraph") fail(cls, "Missing AnimGraph method");
    const result = graph(main, "BS.AnimGraph");
    for (const target of methods.values()) if (!used.has(target)) fail(target.method, "Unreferenced animation method");
    return { skeleton, parent, graph: result };
}

module.exports = { parseAnimation };

if (require.main === module) {
    try {
        const [, , input] = process.argv;
        process.stdout.write(JSON.stringify(parseAnimation(fs.readFileSync(input, "utf8"), input)));
    } catch (error) {
        console.error(error.message);
        process.exitCode = 1;
    }
}
