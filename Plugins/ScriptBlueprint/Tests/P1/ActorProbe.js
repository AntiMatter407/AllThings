// Development-only CommonJS fixture. The host passes the already compiled Actor class.
const target = puerts.blueprint.tojs(puerts.argv.getByName("Target"));
class ActorProbe {
    ReceiveBeginPlay() {
        this.BeginCount += 1;
        this.calls = 0;
    }
    ProbeInteract(delta) {
        this.calls++;
        this.Speed += delta;
        return this.Speed;
    }
    ReadCalls() {
        return this.calls;
    }
}
puerts.blueprint.mixin(target, ActorProbe, { objectTakeByNative: true });
