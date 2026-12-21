import * as UE from "ue";
import { BS } from "blueprintscript";

@BS.Blueprint()
@BS.GraphData({
	kind: "event",
	name: "EventGraph",
	nodes: {
		ActorBeginOverlap: {
			type: "Event",
			member: "ReceiveActorBeginOverlap",
			owner: "UE.Actor",
			pos: [0, 208],
			comment: "This node is disabled and will not be called.\nDrag off pins to build functionality.",
			state: "disabled",
			properties: { commentPinned: true, commentVisible: true, userState: false },
		},
		BeginPlay: {
			type: "Event",
			member: "ReceiveBeginPlay",
			owner: "UE.Actor",
			comment: "This node is disabled and will not be called.\nDrag off pins to build functionality.",
			state: "enabled",
			properties: { commentPinned: true, commentVisible: true },
		},
		CallOnProbeReset: { type: "CallFunction", member: "OnProbeReset", pos: [592, 0] },
		OnProbeReset: { type: "CustomEvent", member: "OnProbeReset", pos: [0, 640] },
		ParentReceiveBeginPlay: { type: "CallParentFunction", member: "ReceiveBeginPlay", owner: "UE.Actor", pos: [288, 0] },
		Tick: {
			type: "Event",
			member: "ReceiveTick",
			owner: "UE.Actor",
			pos: [0, 416],
			comment: "This node is disabled and will not be called.\nDrag off pins to build functionality.",
			state: "disabled",
			properties: { commentPinned: true, commentVisible: true, userState: false },
		},
		WriteInteractionCount: { type: "VariableSet", member: "interactionCount", pos: [320, 640] },
	},
	links: {
		"BeginPlay.then": "ParentReceiveBeginPlay.execute",
		"OnProbeReset.then": "WriteInteractionCount.execute",
		"ParentReceiveBeginPlay.then": "CallOnProbeReset.execute",
	},
})
@BS.GraphData({
	kind: "construction",
	name: "UserConstructionScript",
	nodes: {
		Entry: { type: "FunctionEntry" },
	},
})
export default class BP_ActorFeatureShowcase_Script extends UE.Actor implements UE.BlueprintScriptProbe {
	@BS.RootComponent()
	Root = {
		Type: UE.SceneComponent,
	};

	@BS.Component()
	Mesh = {
		Type: UE.StaticMeshComponent,
		AttachTo: this.Root,
	};

	@BS.Component()
	Marker = {
		Type: UE.SceneComponent,
		AttachTo: this.Mesh,
		Socket: "Grip",
	};

	// hfgh

	@BS.Property({ editable: true })
	Speed: BS.float = 160;

	@BS.Property({ editable: true })
	SpeedMultiplier: number = 1.25;

	@BS.Property()
	bMovementEnabled: boolean = true;

	@BS.Property()
	MaxSteps: BS.int32 = 8;

	// 接口函数图需要读写这个蓝图属性，私有 TS 状态由子类 previewCalls 单独演示。
	@BS.Property()
	interactionCount: BS.int32 = 0;

	// 蓝图函数图的输入和输出来自签名。
	@BS.GraphData({
		nodes: {
			CallConv_IntToDouble: { type: "CallFunction", member: "Conv_IntToDouble", owner: "UE.KismetMathLibrary", pos: [736, 352] },
			CallMax: { type: "CallFunction", member: "Max", owner: "UE.KismetMathLibrary", pos: [512, 344] },
			CallMin: { type: "CallFunction", member: "Min", owner: "UE.KismetMathLibrary", pos: [288, 344] },
			CallMultiply_DoubleDouble: { type: "CallFunction", member: "Multiply_DoubleDouble", owner: "UE.KismetMathLibrary", pos: [288, 96] },
			CallMultiply_DoubleDouble2: { type: "CallFunction", member: "Multiply_DoubleDouble", owner: "UE.KismetMathLibrary", pos: [960, 96] },
			CallMultiply_DoubleDouble3: { type: "CallFunction", member: "Multiply_DoubleDouble", owner: "UE.KismetMathLibrary", pos: [1152, 96] },
			CallSelectFloat: { type: "CallFunction", member: "SelectFloat", owner: "UE.KismetMathLibrary", pos: [1328, 224] },
			Entry: { type: "FunctionEntry", pos: [-160, -64] },
			ReadBMovementEnabled: { type: "VariableGet", member: "bMovementEnabled", pos: [960, 384] },
			ReadMaxSteps: { type: "VariableGet", member: "MaxSteps", pos: [32, 432] },
			ReadSpeed: { type: "VariableGet", member: "Speed", pos: [32, 104] },
			ReadSpeedMultiplier: { type: "VariableGet", member: "SpeedMultiplier", pos: [32, 208] },
			Return: { type: "FunctionResult", pos: [1456, -64] },
		},
		links: {
			"CallConv_IntToDouble.ReturnValue": "CallMultiply_DoubleDouble2.B",
			"CallMax.ReturnValue": "CallConv_IntToDouble.InInt",
			"CallMin.ReturnValue": "CallMax.B",
			"CallMultiply_DoubleDouble.ReturnValue": "CallMultiply_DoubleDouble2.A",
			"CallMultiply_DoubleDouble2.ReturnValue": "CallMultiply_DoubleDouble3.A",
			"CallMultiply_DoubleDouble3.ReturnValue": "CallSelectFloat.A",
			"CallSelectFloat.ReturnValue": "Return.ReturnValue",
			"Entry.then": "Return.execute",
			"Entry.steps": "CallMin.A",
			"Entry.secondsPerStep": "CallMultiply_DoubleDouble3.B",
			"ReadBMovementEnabled.bMovementEnabled": "CallSelectFloat.bPickA",
			"ReadMaxSteps.MaxSteps": "CallMin.B",
			"ReadSpeed.Speed": "CallMultiply_DoubleDouble.A",
			"ReadSpeedMultiplier.SpeedMultiplier": "CallMultiply_DoubleDouble.B",
		},
	})
	@BS.Function({ category: "Movement" })
	DistanceForSteps(steps: BS.int32, secondsPerStep: BS.float): BS.float {
		return this.bMovementEnabled ? this.Speed * this.SpeedMultiplier * this.clampSteps(steps) * secondsPerStep : 0;
	}

	@BS.GraphData({
		nodes: {
			CallSetHiddenInGame: { type: "CallFunction", member: "SetHiddenInGame", owner: "UE.SceneComponent", pos: [288, 0] },
			Entry: { type: "FunctionEntry" },
			ReadMesh: { type: "VariableGet", member: "Mesh", pos: [32, 176] },
			Return: { type: "FunctionResult", pos: [592, 0] },
		},
		links: {
			"CallSetHiddenInGame.then": "Return.execute",
			"Entry.then": "CallSetHiddenInGame.execute",
			"Entry.hidden": "CallSetHiddenInGame.NewHidden",
			"ReadMesh.Mesh": "CallSetHiddenInGame.self",
		},
	})
	@BS.Function({ category: "Movement" })
	SetMeshHidden(hidden: boolean): void {
		this.Mesh.SetHiddenInGame(hidden);
	}

	// 覆写从 UE.Actor 继承的原生事件。
	@BS.Override()
	override ReceiveBeginPlay(): void {
		super.ReceiveBeginPlay();
		this.OnProbeReset();
	}

	@BS.GraphData({
		nodes: {
			CallAdd_IntInt: { type: "CallFunction", member: "Add_IntInt", owner: "UE.KismetMathLibrary", pos: [192, 144] },
			Entry: { type: "FunctionEntry" },
			ReadInteractionCount: { type: "VariableGet", member: "interactionCount", pos: [0, 160] },
			Return: { type: "FunctionResult", pos: [720, 0] },
			WriteInteractionCount: { type: "VariableSet", member: "interactionCount", pos: [432, 0] },
		},
		links: {
			"CallAdd_IntInt.ReturnValue": "WriteInteractionCount.interactionCount",
			"Entry.then": "WriteInteractionCount.execute",
			"Entry.Delta": "CallAdd_IntInt.B",
			"ReadInteractionCount.interactionCount": "CallAdd_IntInt.A",
			"WriteInteractionCount.then": "Return.execute",
			"WriteInteractionCount.Output_Get": "Return.ReturnValue",
		},
	})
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
	@BS.Method()
	interactWith(target: UE.BlueprintScriptProbe, delta: BS.int32): BS.int32 {
		return target.ProbeInteract(delta);
	}

	// 普通 TS 方法可以读取同一对象上的反射变量。
	@BS.Method()
	private clampSteps(steps: number): number {
		return Math.max(0, Math.min(steps, this.MaxSteps));
	}
}
