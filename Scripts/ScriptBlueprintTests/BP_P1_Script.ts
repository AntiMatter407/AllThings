import * as UE from "ue";
import { SB } from "scriptblueprint";

// <SB.Actor> 24259126cdd0e71078cec39190503f7e
@SB.Blueprint()
export default class BP_P1_Script extends UE.AIController implements UE.ScriptBlueprintProbe {
    @SB.Property()
    Speed: SB.int32 = 120;
    @SB.Property()
    BeginCount!: SB.int32;
    // </SB.Actor>
}
