import * as UE from "ue";
import { BS } from "blueprintscript";

@BS.Blueprint()

export default class NewBlueprint1_Script extends UE.Object {
	// #region Events
	@BS.EventGraph()
	private EventGraph(): void {
	}
	// #endregion
}
