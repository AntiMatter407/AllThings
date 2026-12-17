const packageManifest = require("./package.json");

const minimumNodeMajor = 18;
function loadTypeScript() {
    const nodeMajor = Number(process.versions.node.split(".")[0]);
    if (nodeMajor < minimumNodeMajor) {
        throw new Error(`BlueprintScript tools require Node.js ${minimumNodeMajor} or newer. Current version is ${process.versions.node}.`);
    }

    let typescript;
    try {
        typescript = require("typescript");
    } catch (error) {
        if (error.code !== "MODULE_NOT_FOUND" || !error.message.includes("Cannot find module 'typescript'")) {
            throw error;
        }

        throw new Error(`TypeScript ${packageManifest.dependencies.typescript} is missing. Run "npm ci --ignore-scripts" in "${__dirname}".`);
    }

    const expectedVersion = packageManifest.dependencies.typescript;
    if (typescript.version !== expectedVersion) {
        throw new Error(`BlueprintScript requires TypeScript ${expectedVersion}. Run "npm ci --ignore-scripts" in "${__dirname}". Found ${typescript.version}.`);
    }

    return typescript;
}

if (require.main === module) {
    try {
        const typescript = loadTypeScript();
        console.log(`BlueprintScript dependencies ready. Node.js ${process.versions.node}, TypeScript ${typescript.version}.`);
    } catch (error) {
        console.error(error.message);
        process.exitCode = 1;
    }
} else {
    module.exports = loadTypeScript;
}
