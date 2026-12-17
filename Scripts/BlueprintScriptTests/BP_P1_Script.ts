import * as UE from "ue";
import { BS } from "blueprintscript";

@BS.Blueprint()
export default class BP_P1_Script extends UE.Actor implements UE.BlueprintScriptProbe {
	@BS.Property()
	Speed: BS.int32 = 160;

	@BS.Property()
	BeginCount: BS.int32;

	@BS.Property()
	Count: BS.float = 0.3;
}
