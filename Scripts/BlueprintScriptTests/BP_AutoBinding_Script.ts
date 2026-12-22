import * as UE from "ue";
import { BS } from "blueprintscript";

@BS.Blueprint()
export default class BP_AutoBinding_Script extends UE.Actor {
    @BS.Method()
    override ReceiveBeginPlay(): void {
        this.bCanBeDamaged = false;
    }
}
