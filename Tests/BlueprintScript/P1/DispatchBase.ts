import * as UE from "ue";
import { BS } from "blueprintscript";

// Test-only declarations for reflected members of the loaded Showcase asset.
declare module "ue" {
    interface Actor {
        ReadRemaining(steps: BS.int32): BS.int32;
        ProbeInteract(delta: BS.int32): BS.int32;
    }
}

@BS.Blueprint()
export default class DispatchBase extends UE.Actor implements UE.BlueprintScriptProbe {
    @BS.Property()
    interactionCount: BS.int32 = 0;

    @BS.Field()
    protected calls: number = 20;

    @BS.Method()
    protected next(): number { return ++this.calls; }
}
