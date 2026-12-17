import * as UE from "ue";
import { BS } from "blueprintscript";
import ActorFeatureShowcase from "./BP_ActorFeatureShowcase_Script";

@BS.Blueprint({
	overrides: {
		"properties": {
			"InitialLifeSpan": 12.5,
			"Speed": 0,
		},
		"components": {
			"Mesh": {
				"RelativeLocation": {
					"X": 24,
					"Y": -8,
				},
				"RelativeRotation": {
					"Yaw": 30,
				},
				"RelativeScale3D": {
					"Z": 2,
				},
			},
			"Marker": {
				"bHiddenInGame": true,
			},
		},
	},
})
export default class BP_ActorFeatureChild_Script extends ActorFeatureShowcase {
	// 挂接到父蓝图的 Mesh。
	@BS.Component({ attachTo: "Mesh" })
	ChildAnchor!: UE.SceneComponent;

	// 普通方法引用继承变量、继承组件及父脚本定义的蓝图函数。
	previewStep(): BS.float {
		this.ChildAnchor.SetHiddenInGame(false);
		this.Marker.SetHiddenInGame(!this.bMovementEnabled);
		return this.DistanceForSteps(1, 0.5);
	}

	// 子类覆写父脚本声明的事件，并显式调用父实现。
	@BS.Override(BS.Parent(ActorFeatureShowcase))
	override OnProbeReset(): void {
		super.OnProbeReset();
		this.ProbeInteract(1);
	}
}
