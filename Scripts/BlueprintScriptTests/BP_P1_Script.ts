import * as UE from "ue";
import { BS } from "blueprintscript";

@BS.Blueprint()
export default class BP_P1_Script extends UE.Actor implements UE.BlueprintScriptProbe {
	// 运行时探针使用蓝图上已有的接口入口。
	declare ProbeInteract: UE.BlueprintScriptProbe["ProbeInteract"];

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
	StaticMesh = {
		Type: UE.StaticMeshComponent,
	};

	@BS.Component()
	Plane = {
		Type: UE.StaticMeshComponent,
		AttachTo: this.StaticMesh,
		RelativeLocation: {
			X: 77,
		},
		RelativeRotation: {
			Roll: -5.0888874903416262e-14,
		},
	};

	@BS.Component()
	Cube = {
		Type: UE.StaticMeshComponent,
		AttachTo: this.StaticMesh,
		RelativeLocation: {
			X: 190,
		},
		bHiddenInGame: true,
	};
}
