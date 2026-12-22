import * as UE from "ue";
import { BS } from "blueprintscript";

import DispatchBase from "./DispatchBase";

@BS.Blueprint()
export default class DispatchProbe extends DispatchBase {
    @BS.Method()
    override ReceiveTick(deltaSeconds: number): void {
        this.ReceiveBeginPlay();
        this.interactionCount += this.ReadRemaining(deltaSeconds);
    }

    @BS.Field()
    protected override calls: number = 0;

    @BS.Method()
    protected override next(): number { return super.next(); }

    @BS.Method()
    override ReceiveBeginPlay(): void { this.interactionCount = 10; }

    @BS.Method()
    override ReadRemaining(steps: BS.int32): BS.int32 { return this.next() + steps; }

    @BS.Method()
    override ProbeInteract(delta: BS.int32): BS.int32 { return 100 + this.interactionCount + delta; }
}
