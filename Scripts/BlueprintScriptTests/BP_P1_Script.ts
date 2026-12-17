import * as UE from "ue";
import { BS } from "blueprintscript";

@BS.Blueprint({
	overrides: {
		"components": {
			"Plane": {
				"RelativeLocation": {
					"X": 77
				},
				"RelativeRotation": {
					"Roll": -5.0888874903416262e-14
				}
			},
			"Cube": {
				"RelativeLocation": {
					"X": 190
				},
				"bHiddenInGame": true
			}
		}
	}
})
export default class BP_P1_Script extends UE.Actor implements UE.BlueprintScriptProbe {
	@BS.Property()
	Speed: BS.int32 = 160;

	@BS.Property()
	BeginCount: BS.int32;

	@BS.Property()
	Count: BS.float = 0.3;

	@BS.Function()
	ReadCalls(): BS.int32 {
		throw new Error("Implement ReadCalls in TypeScript");
	}

	@BS.RootComponent()
	StaticMesh!: UE.StaticMeshComponent;

	@BS.Component({ attachTo: "StaticMesh" })
	Plane!: UE.StaticMeshComponent;

	@BS.Component({ attachTo: "StaticMesh" })
	Cube!: UE.StaticMeshComponent;
}
