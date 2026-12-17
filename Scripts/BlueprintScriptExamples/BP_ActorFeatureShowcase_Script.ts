import * as UE from "ue";
import { BS } from "blueprintscript";

@BS.Blueprint()
export default class BP_ActorFeatureShowcase_Script extends UE.Actor implements UE.BlueprintScriptProbe {
	@BS.RootComponent()
	Root!: UE.SceneComponent;

	@BS.Component({ attachTo: "Root" })
	Mesh!: UE.StaticMeshComponent;

	@BS.Component({ attachTo: "Mesh", socket: "Grip" })
	Marker!: UE.SceneComponent;

	@BS.Property({ editable: true })
	Speed: BS.float = 160;

	@BS.Property({ editable: true })
	SpeedMultiplier: number = 1.25;

	@BS.Property()
	bMovementEnabled: boolean = true;

	@BS.Property()
	MaxSteps: BS.int32 = 8;

	private interactionCount: BS.int32 = 0;

	// 蓝图函数图的输入和输出来自签名。
	@BS.Function({ category: "Movement" })
	DistanceForSteps(steps: BS.int32, secondsPerStep: BS.float): BS.float {
		return this.bMovementEnabled ? this.Speed * this.SpeedMultiplier * this.clampSteps(steps) * secondsPerStep : 0;
	}

	@BS.Function({ category: "Movement" })
	SetMeshHidden(hidden: boolean): void {
		this.Mesh.SetHiddenInGame(hidden);
	}

	// 原生反射事件以 C++ 声明者 UE.Actor 标识。
	@BS.Override(BS.Native(UE.Actor))
	override ReceiveBeginPlay(): void {
		super.ReceiveBeginPlay();
		this.OnProbeReset();
	}

	@BS.Implement(UE.BlueprintScriptProbe)
	ProbeInteract(delta: BS.int32): BS.int32 {
		this.interactionCount += delta;
		return this.interactionCount;
	}

	@BS.Event()
	OnProbeReset(): void {
		this.interactionCount = 0;
	}

	// 接口类型可用于引用其他对象并调用接口方法。
	interactWith(target: UE.BlueprintScriptProbe, delta: BS.int32): BS.int32 {
		return target.ProbeInteract(delta);
	}

	// 普通 TS 方法可以读取同一对象上的反射变量。
	private clampSteps(steps: number): number {
		return Math.max(0, Math.min(steps, this.MaxSteps));
	}
}
