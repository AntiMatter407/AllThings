import * as UE from "ue";
import { BS } from "blueprintscript";

@BS.Blueprint()
@BS.ClassSettings({
	displayName: "移动预览台",
	description: "步数、显示状态与交互计数的蓝图脚本示例",
	category: "Blueprint Script",
	runOnDrag: false,
})
export default class BP_ActorFeatureShowcase_Script extends UE.Actor implements UE.BlueprintScriptProbe {
	// #region Components
	@BS.RootComponent()
	Root!: UE.SceneComponent;

	@BS.Component({
		attachTo: "Root",
		defaults: {
			StaticMesh: "/Engine/BasicShapes/Cube.Cube",
			RelativeScale3D: { X: 1.5, Y: 0.75, Z: 0.2 },
		},
	})
	Mesh!: UE.StaticMeshComponent;

	@BS.Component({ attachTo: "Mesh", socket: "Grip" })
	Marker!: UE.SceneComponent;

	@BS.Component()
	Trigger = BS.component(UE.BoxComponent, {
		attachTo: this.Root,
		defaults: {
			RelativeLocation: { Z: 60 },
			BodyInstance: { Profile: "BlockAllDynamic" },
		},
	});
	// #endregion

	// #region Variables
	@BS.Field()
	protected previewCalls: BS.int32 = 1;

	@BS.Property()
	override PrimaryActorTick = { TickInterval: 0.25, TickGroup: "TG_PostPhysics" };

	@BS.Property()
	override bReplicates = true;

	@BS.Property({ editable: true, category: "Preview", tooltip: "预览时使用的步数" })
	StepSamples: BS.int32[] = [1, 3, 5];

	@BS.Property({ category: "Preview" })
	Presets: BS.Map<BS.int32> = { Walk: 2, Run: 5 };

	@BS.Property()
	Actions: BS.Set<string> = ["Hide", "Show"];

	@BS.Property()
	PreviewName: BS.Name = "Walk";

	@BS.Property()
	PreviewLabel: string = "移动预览";

	@BS.Property()
	Offset: BS.Vector = { X: 10, Z: 25 };

	@BS.Property()
	Facing: BS.Rotator = { Yaw: 45 };

	@BS.Property()
	Tint: BS.LinearColor = { R: 1, G: 0.5, A: 1 };

	@BS.Property()
	Icon: BS.SoftObject = "/Engine/EngineResources/DefaultTexture.DefaultTexture";

	@BS.Property()
	PreviewTexture: BS.Object<"/Script/Engine.Texture"> = "/Engine/EngineResources/DefaultTexture.DefaultTexture";

	@BS.Property()
	PreviewActor: BS.Class<"/Script/Engine.Actor"> = "/Script/Engine.Pawn";

	@BS.Property()
	PreviewDormancy: BS.Enum<"/Script/Engine.ENetDormancy"> = "DORM_Initial";

	@BS.Property()
	PreviewBounds: BS.Struct<"/Script/CoreUObject.Box"> = "(Min=(X=0.000000,Y=0.000000,Z=0.000000),Max=(X=100.000000,Y=50.000000,Z=20.000000),IsValid=True)";

	@BS.Property({ category: "Network", repNotify: "OnRep_PreviewMode", replicationCondition: "COND_OwnerOnly" })
	PreviewMode: BS.int32 = 1;

	@BS.Property({ editable: true, category: "Movement", clampMin: 0, clampMax: 1000 })
	Speed: BS.float = 160;

	@BS.Property({ editable: true })
	SpeedMultiplier: number = 1.25;

	@BS.Property()
	bMovementEnabled: boolean = true;

	@BS.Property()
	MaxSteps: BS.int32 = 8;

	@BS.Property()
	interactionCount: BS.int32 = 0;
	// #endregion

	// #region Functions
	@BS.Method()
	protected recordPreview(): BS.int32 {
		return ++this.previewCalls;
	}

	@BS.Function()
	OnRep_PreviewMode(): void {
		this.PreviewMovement(this.PreviewMode);
	}

	// 蓝图函数图的输入和输出来自签名。
	@BS.Function({ category: "Movement" })
	DistanceForSteps(steps: BS.int32, secondsPerStep: BS.float): BS.float {
		const clamped = UE.KismetMathLibrary.Max(0, UE.KismetMathLibrary.Min(steps, this.MaxSteps));
		const speed = UE.KismetMathLibrary.Multiply_DoubleDouble(this.Speed, this.SpeedMultiplier);
		const totalSpeed = UE.KismetMathLibrary.Multiply_DoubleDouble(speed, UE.KismetMathLibrary.Conv_IntToDouble(clamped));
		const distance = UE.KismetMathLibrary.Multiply_DoubleDouble(totalSpeed, secondsPerStep);
		return UE.KismetMathLibrary.SelectFloat(distance, 0, this.bMovementEnabled);
	}

	@BS.Function({ category: "Movement" })
	SetMeshHidden(hidden: boolean): void {
		this.Mesh.SetHiddenInGame(hidden);
		return;
	}

	// 两条执行分支各自返回值。函数库调用通过 UE 类型限定。
	@BS.Function({ category: "Movement" })
	ClampMovementSteps(steps: BS.int32): BS.int32 {
		if (this.bMovementEnabled) {
			return UE.KismetMathLibrary.Max(0, UE.KismetMathLibrary.Min(steps, this.MaxSteps));
		} else {
			return 0;
		}
	}

	// 同一个实参根据目标实例动态分派到对应的接口实现。
	@BS.Function({ category: "Blueprint Script" })
	CallProbe(target: UE.BlueprintScriptProbe, delta: BS.int32): BS.int32 {
		return target.ProbeInteract(delta);
	}

	// Switch 选择执行出口，Select 选择用于该出口的数据。
	@BS.Function({ category: "Movement" })
	PreviewMovement(mode: BS.int32): void {
		switch (mode) {
			case 0:
				this.OnPreviewVisibility(true);
				break;
			case 1:
				const hidden = BS.select(this.bMovementEnabled, { false: true, true: false });
				this.OnPreviewVisibility(hidden);
				break;
			default:
				this.OnPreviewVisibility(false);
				break;
		}
	}

	// Sequence 第一项是初始化，第二项留空。循环结束后从 Completed 隐藏 Mesh。
	@BS.Function({ category: "Blueprint Script" })
	PreviewSteps(steps: BS.int32): void {
		BS.sequence(
			() => { this.interactionCount = 0; },
			() => {},
			() => {
				const last = this.ClampMovementSteps(steps);
				for (let index = 1; index <= last; index++) { this.interactionCount = index; }
				this.OnPreviewVisibility(true);
			},
		);
	}

	// 接口类型可用于引用其他对象并调用接口方法。
	@BS.Method()
	interactWith(target: UE.BlueprintScriptProbe, delta: BS.int32): BS.int32 {
		return target.ProbeInteract(delta);
	}

	@BS.Function({ category: "Movement", description: "返回是否可移动以及剩余步数" })
	CheckSteps(steps: BS.int32 = 1): { allowed: boolean; remaining: BS.int32 } {
		const limit = this.MaxSteps;
		return { allowed: steps <= limit, remaining: limit - steps };
	}

	@BS.Function({ category: "Preview" })
	ReadRemaining(steps: BS.int32): BS.int32 {
		const result = this.CheckSteps(steps);
		return result.remaining;
	}

	@BS.Function({ category: "Preview" })
	PlaySamples(): void {
		for (const step of this.StepSamples) {
			this.PreviewSteps(step);
		}
	}

	@BS.Function({ category: "Preview" })
	ClearSteps(): void {
		while (this.interactionCount > 0) {
			this.interactionCount = this.interactionCount - 1;
		}
	}

	@BS.Function({ category: "Preview" })
	ApplyAction(action: string): void {
		switch (action) {
			case "Hide":
				this.HidePreview();
				break;
			case "Show":
				this.ShowPreview();
				break;
			default:
				this.OnProbeReset();
				break;
		}
	}

	@BS.Function({ category: "Preview" })
	ApplyPreset(preset: BS.Name): void {
		switch (preset) {
			case "Walk":
				this.PreviewSteps(2);
				break;
			case "Run":
				this.PreviewSteps(5);
				break;
			default:
				this.ClearSteps();
				break;
		}
	}
	// #endregion

	// #region Interfaces
	@BS.Implement(UE.BlueprintScriptProbe)
	ProbeInteract(delta: BS.int32): BS.int32 {
		const written = (this.interactionCount = UE.KismetMathLibrary.Add_IntInt(this.interactionCount, delta));
		return written;
	}
	// #endregion

	// #region Dispatchers
	@BS.Dispatcher()
	OnStepChanged(step: BS.int32): void {}
	// #endregion

	// #region Events
	@BS.EventGraph()
	private EventGraph(): void {
		BS.overrides({
			ReceiveBeginPlay: () => {
				super.ReceiveBeginPlay();
				this.OnProbeReset();
				this.ShowPreview();
			},
		});
		BS.events({
			OnProbeReset: () => {
				this.interactionCount = 0;
			},
		});
	}

	// 两个事件共用 enabled 的读取节点和 hide 的执行路径。
	@BS.EventGraph()
	private Visibility(): void {
		const enabled = this.bMovementEnabled;
		const hide = () => {
			BS.targets(this.Mesh, this.Marker).SetHiddenInGame(true);
		};

		BS.events({
			OnPreviewVisibility: (hidden: boolean) => {
				this.SetMeshHidden(hidden);
			},
			HidePreview: () => {
				if (enabled) {
					hide();
				}
			},
			ShowPreview: () => {
				if (enabled) {
					this.SetMeshHidden(false);
				} else {
					hide();
				}
			},
		});
	}
	// #endregion
}
