import * as UE from "ue";
import { BS } from "blueprintscript";
import ActorFeatureShowcase from "./BP_ActorFeatureShowcase_Script";

@BS.Blueprint()
@BS.GraphData({
	kind: "event",
	name: "EventGraph",
	nodes: {
		ActorBeginOverlap: { type: "Event", member: "ReceiveActorBeginOverlap", owner: "UE.Actor", pos: [0, 208], comment: "This node is disabled and will not be called.\nDrag off pins to build functionality.", state: "disabled", properties: { commentPinned: true, commentVisible: true, userState: false } },
		BeginPlay: { type: "Event", member: "ReceiveBeginPlay", owner: "UE.Actor", comment: "This node is disabled and will not be called.\nDrag off pins to build functionality.", state: "disabled", properties: { commentPinned: true, commentVisible: true, userState: false } },
		CallProbeInteract: { type: "CallFunction", member: "ProbeInteract", pos: [624, 640], defaults: { Delta: 1 } },
		OnProbeReset: { type: "CustomEvent", member: "OnProbeReset", pos: [0, 640] },
		ParentOnProbeReset: { type: "CallParentFunction", member: "OnProbeReset", owner: "/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C", pos: [320, 640] },
		ParentReceiveActorBeginOverlap: { type: "CallParentFunction", member: "ReceiveActorBeginOverlap", owner: "/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C", pos: [200, 208], comment: "This node is disabled and will not be called.\nDrag off pins to build functionality.", state: "disabled", properties: { userState: false } },
		ParentReceiveBeginPlay: { type: "CallParentFunction", member: "ReceiveBeginPlay", owner: "/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C", pos: [200, 0], comment: "This node is disabled and will not be called.\nDrag off pins to build functionality.", state: "disabled", properties: { userState: false } },
		ParentReceiveTick: { type: "CallParentFunction", member: "ReceiveTick", owner: "/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C", pos: [200, 416], comment: "This node is disabled and will not be called.\nDrag off pins to build functionality.", state: "disabled", properties: { userState: false } },
		Tick: { type: "Event", member: "ReceiveTick", owner: "UE.Actor", pos: [0, 416], comment: "This node is disabled and will not be called.\nDrag off pins to build functionality.", state: "disabled", properties: { commentPinned: true, commentVisible: true, userState: false } },
	},
	links: {
		"ActorBeginOverlap.then": "ParentReceiveActorBeginOverlap.execute",
		"ActorBeginOverlap.OtherActor": "ParentReceiveActorBeginOverlap.OtherActor",
		"BeginPlay.then": "ParentReceiveBeginPlay.execute",
		"OnProbeReset.then": "ParentOnProbeReset.execute",
		"ParentOnProbeReset.then": "CallProbeInteract.execute",
		"Tick.then": "ParentReceiveTick.execute",
		"Tick.DeltaSeconds": "ParentReceiveTick.DeltaSeconds",
	},
})
@BS.GraphData({
	kind: "construction",
	name: "UserConstructionScript",
	nodes: {
		Entry: { type: "FunctionEntry" },
		ParentUserConstructionScript: { type: "CallParentFunction", member: "UserConstructionScript", owner: "/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C", pos: [200, 0] },
	},
	links: {
		"Entry.then": "ParentUserConstructionScript.execute",
	},
})
export default class BP_ActorFeatureChild_Script extends ActorFeatureShowcase {
	@BS.Override()
	override InitialLifeSpan: BS.float = 12.5;

	@BS.Override()
	override Speed: BS.float = 0;

	@BS.Override()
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

	@BS.Override()
	override Marker = {
		bHiddenInGame: true,
	};

	// 挂接到父蓝图的 Root。
	@BS.Component()
	ChildAnchor = {
		Type: UE.SceneComponent,
		AttachTo: this.Root,
		"RelativeLocation": {
			"X": 24,
			"Y": -8
		},
		"RelativeRotation": {
			"Yaw": 30.000000000000043
		},
		"RelativeScale3D": {
			"Z": 2
		}
	};

	@BS.Field()
	private previewCalls: BS.int32 = 0;

	// 普通方法引用继承变量、继承组件及父脚本定义的蓝图函数。
	@BS.Method()
	previewStep(): BS.float {
		this.previewCalls++;
		this.ChildAnchor.SetHiddenInGame(false);
		this.Marker.SetHiddenInGame(!this.bMovementEnabled);
		return this.DistanceForSteps(1, 0.5);
	}

	// 子类覆写父脚本声明的事件，并显式调用父实现。
	@BS.Override()
	override OnProbeReset(): void {
		super.OnProbeReset();
		this.ProbeInteract(1);
	}

	@BS.GraphData({
		kind: "interface",
		owner: "/Script/BlueprintScriptRuntime.BlueprintScriptProbe",
		nodes: {
			CallPrintString: {
				type: "CallFunction",
				member: "PrintString",
				owner: "UE.KismetSystemLibrary",
				pos: [208, -128],
				state: "developmentOnly",
				properties: { userState: false },
			},
			Entry: { type: "FunctionEntry" },
			ParentProbeInteract: {
				type: "CallParentFunction",
				member: "ProbeInteract",
				owner: "/Game/BlueprintScriptExamples/BP_ActorFeatureShowcase.BP_ActorFeatureShowcase_C",
				pos: [288, 144],
			},
			Return: { type: "FunctionResult", pos: [608, 0] },
		},
		links: {
			"CallPrintString.then": "ParentProbeInteract.execute",
			"Entry.then": "CallPrintString.execute",
			"Entry.Delta": "ParentProbeInteract.Delta",
			"ParentProbeInteract.then": "Return.execute",
			"ParentProbeInteract.ReturnValue": "Return.ReturnValue",
		},
	})
	@BS.Override()
	override ProbeInteract(delta: BS.int32): BS.int32 {
		return super.ProbeInteract(delta);
	}

	@BS.Override()
	override Root = {
		"RelativeScale3D": {
			"X": 1.1124999751336873
		}
	};

}
