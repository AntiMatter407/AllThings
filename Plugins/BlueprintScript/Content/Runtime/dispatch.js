(function () {
    // Older editor DLLs embed this file as a callable expression. Keep the final expression unterminated.
    const host = puerts.argv.getByName("Host");
    if (!host) {
        return (Script, methods, depth = 0) =>
            install(puerts.argv.getByName("Target"), Script, methods, depth);
    }

    const installed = new Set();
    host.Release.Add((cls, path) => {
        if (installed.delete(path)) puerts.blueprint.unmixin(puerts.blueprint.tojs(cls));
        puerts.module.deleteModuleCache(path);
    });
    host.Install.Add((cls, path, methods, depth) => {
        const names = Array.from({length: methods.Num()}, (_, i) => methods.Get(i));
        install(cls, require(path, true).default, names, depth);
        installed.add(path);
    });

    function install(cls, Script, methods, depth) {
        const target = puerts.blueprint.tojs(cls);
        const instances = new WeakMap();
        // Run field initializers without constructing a second UObject.
        class Instance {
            constructor(actor) {
                return new Proxy(this, {
                    get(local, name, receiver) {
                        if (Reflect.has(local, name)) return Reflect.get(local, name, receiver);
                        const value = actor[name];
                        return typeof value === "function" ? value.bind(actor) : value;
                    },
                    set(local, name, value) {
                        if (Reflect.has(local, name) || !(name in actor)) local[name] = value;
                        else actor[name] = value;
                        return true;
                    }
                });
            }
        }
        let root = Script;
        for (let i=0;i<depth;i++) root = Object.getPrototypeOf(root);
        Object.setPrototypeOf(root, Instance);
        Object.setPrototypeOf(root.prototype, Instance.prototype);
        class Binding {}
        for (const name of methods) {
            if (typeof Script.prototype[name] !== "function") throw Error("Missing script override " + name);
            Binding.prototype[name] = function(...args) {
                let instance = instances.get(this);
                if (!instance) {
                    instance = new Script(this);
                    instances.set(this, instance);
                }
                return instance[name](...args);
            };
        }
        puerts.blueprint.mixin(target, Binding, {objectTakeByNative:true});
    }
})()
