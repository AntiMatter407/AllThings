import * as UE from "ue";
import { BS } from "blueprintscript";
import ActorFeatureShowcase from "./BP_ActorFeatureShowcase_Script";

@BS.Blueprint()
@BS.ClassSettings({ displayName: "移动预览台 · 子类", category: "Blueprint Script" })
export default class BP_ActorFeatureChild_Script extends ActorFeatureShowcase {
	// #region Components
	// 挂接到父蓝图的 Root。
	@BS.Component()
	ChildAnchor = BS.component(UE.SceneComponent, {
		attachTo: this.Root,
		defaults: {
			RelativeLocation: { X: 24, Y: -8 },
			RelativeRotation: { Yaw: 30.000000000000043 },
			RelativeScale3D: { Z: 2 },
		},
	});

	@BS.Component()
	override Mesh = {
		RelativeLocation: {
			X: 24,
			Y: -8,
		},
		RelativeRotation: {
			Yaw: 30,
		},
		RelativeScale3D: {
			Z: 2,
		},
	};

	@BS.Component()
	override Marker = {
		bHiddenInGame: true,
	};

	@BS.Component()
	override Root = {
		"RelativeScale3D": {
			"X": 1.1124999751336873
		}
	};
	// #endregion

	// #region Variables
	@BS.Property()
	override InitialLifeSpan: BS.float = 12.5;

	@BS.Property()
	override Speed: BS.float = 0;

	@BS.Property()
	override StepSamples = [2, 4, 6];

	@BS.Property()
	override Offset: BS.Vector = { X: 24 };

	@BS.Field()
	protected override previewCalls: BS.int32 = 0;
	// #endregion

	// #region Construction
	@BS.Construction()
	override UserConstructionScript(): void {
		super.UserConstructionScript();
		this.ChildAnchor.SetHiddenInGame(false);
	}
	// #endregion

	// #region Functions
	@BS.Method()
	protected override recordPreview(): BS.int32 {
		return super.recordPreview();
	}

	// 普通方法引用继承变量、继承组件及父脚本定义的蓝图函数。
	@BS.Method()
	previewStep(): BS.float {
		this.recordPreview();
		this.ChildAnchor.SetHiddenInGame(false);
		this.Marker.SetHiddenInGame(!this.bMovementEnabled);
		return this.DistanceForSteps(1, 0.5);
	}

	@BS.Function()
	override ClampMovementSteps(steps: BS.int32): BS.int32 {
		return super.ClampMovementSteps(steps);
	}
	// #endregion

	// #region Interfaces
	@BS.Implement(UE.BlueprintScriptProbe)
	override ProbeInteract(delta: BS.int32): BS.int32 {
		return super.ProbeInteract(delta);
	}
	// #endregion

	// #region Events
	@BS.EventGraph()
	private EventGraph(): void {
		BS.overrides({
			OnProbeReset: () => {
				super.OnProbeReset();
				this.ProbeInteract(1);
			},
		});
	}
	// #endregion
}
