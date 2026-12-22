# BlueprintScript 原生蓝图资产与脚本双向转换设计

普通 K2 函数的节点映射、编辑器信息补全与测试见[蓝图函数图双向转换方案](BlueprintScript-蓝图函数图双向转换方案.md)。

## 1. 目标与范围

从 UE 5.9 原生创建 Actor 蓝图的流程出发，先确认蓝图定义、编辑器数据与编译产物的归属，再据此设计脚本声明和双向转换。当前范围是普通 Actor 蓝图类资产，覆盖父子蓝图、C++ 父类和蓝图接口。关卡中的 Actor 实例留到后续阶段。

TS 保存可读的蓝图定义，包括成员、默认值及节点之间的逻辑连接。函数签名和图逻辑写在同一个方法里。图面布局与文档视图随 `.uasset` 保存。新建资产时生成默认布局，回写已有资产时尽量复用原节点及布局。

本文记录原生资产与脚本转换的设计和 UE 源码分析，包含基础导入导出、语句式函数图和往返规则。 [实施方案](BlueprintScript-插件实施方案.md#原生资产生成流程分析) · [实施进度与验收](BlueprintScript-实施进度与验收.md#p4-actor-双向转换)

## 2. 原生创建、编译和保存

1. 内容浏览器通过 `UBlueprintFactory::FactoryCreateNew` 选择父类及蓝图类型，再调用 `FKismetEditorUtilities::CreateBlueprint`。普通 Actor 蓝图会建立生成类、组件构造树、Construction Script 和 Event Graph，并执行首次编译。编辑器设置和注册回调会影响默认事件节点，蓝图父类还可能带来默认的父级 Construction Script 调用。 [蓝图工厂](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/UnrealEd/Private/Factories/EditorFactories.cpp:7039>) · [创建流程](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/UnrealEd/Private/Kismet2/Kismet2.cpp:439>)
2. 编辑器以 `UBlueprint` 作为资产入口，从它找到变量声明、函数图、事件图和接口。编译器据此生成 `BP_…_C` 上的反射属性和函数。`UBlueprint.GeneratedClass` 指向生成类，生成类在编辑器里通过 `ClassGeneratedBy` 关联来源蓝图。骨架类 `SkeletonGeneratedClass` 是编辑器使用的临时类。 [蓝图与生成类关联](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/UnrealEd/Private/Kismet2/Kismet2.cpp:454>) · [生成类字段](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Classes/Engine/BlueprintCore.h:21>)
3. `.uasset` 持久化同一个包中的蓝图对象及相关对象。保存前 UE 可能按需编译，编译结果也可能随包更新。做单项修改实验时，先保存新建蓝图作为基线，再修改一项、保存并重新加载。资产在创建时就会被标脏。 [创建标脏](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Developer/AssetTools/Private/AssetTools.cpp:1851>) · [保存前处理](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Private/Blueprint.cpp:386>)

```text
BP_ActorFeatureShowcase.uasset 对应的资产包
├─ BP_ActorFeatureShowcase（UBlueprint）
│  ├─ ParentClass、NewVariables、ImplementedInterfaces
│  ├─ FunctionGraphs、UbergraphPages、接口实现图 → UEdGraph
│  │  └─ Nodes → UEdGraphNode
│  │     ├─ 节点类型、成员引用、坐标和注释
│  │     └─ Pins → 类型、默认值、LinkedTo
│  └─ LastEditedDocuments → 打开的图、视图偏移和缩放
└─ BP_ActorFeatureShowcase_C（UBlueprintGeneratedClass）
   ├─ FProperty → 编译生成的属性声明
   ├─ UFunction.Script → 编译生成的函数字节码
   └─ ClassDefaultObject（CDO）→ 属性默认值及默认子对象
```

函数和事件的执行逻辑由生成类上的 `UFunction` 提供。以 `BeginPlay → Branch(bMovementEnabled) → OnProbeReset` 为例，编译器把执行线变成指令顺序与跳转目标，把数据线变成指令操作数。事件入口通常跳到 `ExecuteUbergraph_…` 中的对应位置。运行时以当前 Actor 实例为 `Self` 读取 `bMovementEnabled`，CDO 上的值负责初始化新实例。图面坐标由编辑器读取。 [函数图编译](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/KismetCompiler/Private/KismetCompiler.cpp:4528>) · [事件图编译](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/KismetCompiler/Private/KismetCompiler.cpp:4052>) · [CDO 保存](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Private/BlueprintGeneratedClass.cpp:722>)

## 3. 哪些数据要在互转中保留

| 内容 | UE 中的来源 | 脚本表达 |
| --- | --- | --- |
| 类声明及设置 | `UBlueprint` 上的父类、已实现接口和类选项 | 记录显式选择和相对原生创建基线的设置，例如类说明、抽象标志及 Construction Script 设置 |
| 本类变量声明 | `NewVariables` 中的 `FBPVariableDescription` | 声明变量名、UE 类型、分类、反射权限、复制设置等，并维护引用所需的成员标识 |
| 类默认值和继承覆盖 | 生成类的 CDO | 本类默认值随对应属性声明。继承的 C++ 或蓝图属性按成员表达子类覆盖，基线取父类的实际默认值 |
| 组件及组件覆盖 | SCS 树与组件模板、`UInheritableComponentHandler`、原生默认子对象 | 保存组件类型、名称、根、挂接和插槽，属性差异归入对应组件。移动继承的 `Mesh` 时，记录其 `RelativeLocation` |
| 函数、事件和接口 | `FunctionGraphs`、`UbergraphPages`、`ImplementedInterfaces` 持有的图及入口节点 | 保存签名、元数据、局部变量和图逻辑。普通函数和函数形式的接口实现各有一张图，多个事件入口可以共用一张事件图 |
| 节点、引脚和连接 | `UEdGraphNode` 及其 `UEdGraphPin` | 保存节点类型、具体成员引用、有效节点选项、用户设置的引脚默认值、动态引脚以及精确到引脚的连线 |
| 时间轴等专用定义 | `UTimelineTemplate` 及其内嵌曲线或外部曲线引用 | 保存播放设置、轨道、关键帧、插值和依赖引用，使用对应的专用声明 |

变量定义里的 `DefaultValue` 可以是编译前的暂存值。完整编译把它应用到 CDO 并清空暂存字段，因此导出实际默认值时应读 CDO。原生创建流程可以产生的默认根、图入口及标准引脚由 UE 按声明重建。用户留下的断开节点、删除过的默认内容和修改过的有效选项仍要反映在重建结果中。 [变量定义与图列表](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Classes/Engine/Blueprint.h:194>) · [默认值转入 CDO](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/KismetCompiler/Private/KismetCompiler.cpp:1293>) · [组件覆写记录](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Classes/Engine/InheritableComponentHandler.h:22>)

**布局与连线的归属。** 节点的 `NodePosX`、`NodePosY`、可编辑尺寸及图注释留在资产。窗口的平移和缩放由 `LastEditedDocuments` 记录。节点通过自定义序列化保存引脚，`LinkedTo` 写入对端的节点引用和引脚 `PinId`，两端加载后由编辑器绘制连线。移动节点只改变坐标。改接引脚、改变引脚默认值或添加转接节点会改变原图结构，应体现在转换结果里。组件的 `RelativeLocation` 属于组件模板上的实际属性。 [节点字段](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Classes/EdGraph/EdGraphNode.h:294>) · [引脚序列化](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Private/EdGraph/EdGraphPin.cpp:1860>) · [连线端点](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Private/EdGraph/EdGraphPin.cpp:2194>)

**标脏与差异。** 拖动节点调用 `Modify()`，改接引脚等操作可走 `MarkBlueprintAsModified()`，新增变量或改签名等结构修改还可能触发骨架类更新。包的 Dirty 状态表示待保存，蓝图的 `BS_Dirty` 关联编译状态。转换以各对象的有效定义作比较，标脏事件只作为检查时机。仅移动节点时，导出的规范 TS 内容相同。共享书签、分类顺序、缩略图和插件扩展等资产编辑信息可继续在持久化审计中逐项确认。 [移动节点](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/GraphEditor/Private/SGraphNode.cpp:585>) · [蓝图修改入口](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/UnrealEd/Private/Kismet2/BlueprintEditorUtils.cpp:1906>)

## 4. 用 TS 语法表达原生蓝图图表

一个蓝图函数写成一个方法。签名和装饰器定义入口、参数与函数元数据，方法体直接表示图的实现。TypeScript 的 `this` 表示当前蓝图实例，成员读写和调用可写成 `this.Count`、`this.Reset()` 和 `this.Mesh.SetVisibility(true)`。函数库调用保留反射所有者，例如 `UE.KismetMathLibrary.Min(a, b)`。`super.ReceiveBeginPlay()` 对应父级调用节点。

| UE 原生节点 | 拟议 TS 写法 | 图中的含义 |
| --- | --- | --- |
| `Function Entry` | `@BS.Function()` 下的方法签名 | 参数由入口节点的数据引脚输出 |
| `Function Result` | `return value` 或 `return` | 从执行路径到达出口，返回值接到对应引脚。多个出口按原图保留 |
| `Branch` | `if (condition) { … } else { … }` | `condition` 接 `Condition`，两段对应 `True` 和 `False` |
| `Switch on Int / Enum / String / Name` | `switch (value)`、`case`、`default` | 选择引脚类型决定原生节点，每个分支映射到实际执行引脚 |
| `Sequence` | `BS.sequence(() => { … }, () => { … })` | 各段依次对应 `Then 0`、`Then 1` 等执行引脚 |
| `Select` | `BS.select(index, options)` | 按布尔、整数或枚举索引选择数据值 |
| 标准循环 | `BS.forLoop`、`BS.forEach`、`BS.whileLoop` | 恢复循环体、数据引脚和 `Completed`，带中断的宏使用对应的 `WithBreak` 形式 |
| `Variable Get / Set` | `this.Count`、`this.Count = value` | 生成变量读取与写入节点 |
| `Call Function / Call Parent Function` | `this.Update()`、`UE.KismetMathLibrary.Min(a, b)`、`super.ReceiveBeginPlay()` | 解析实际函数归属，按输入参数与调用目标连接数据线 |
| 事件图与入口 | 每个 `@BS.EventGraph()` 成员定义一页，内部用 `BS.event`、`BS.override`、`BS.implement` 声明入口 | 共享节点由图内局部变量引用，函数式接口实现进入独立函数图 |

`switch` 采用可还原成 UE 执行出口的写法。空接的分支、可选的 `Default` 引脚、整数 `StartIndex` 和字符串大小写规则有需要时应明确记录。一个引脚输出接到多处时，可用 `const` 为该输出命名。图中两个独立的同名变量读取节点仍各有一个节点身份。复杂接线或专用节点可在方法体内保留局部的显式节点和引脚描述，使同一个方法仍然表达完整图。 [Branch 引脚](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/BlueprintGraph/Private/K2Node_IfThenElse.cpp:109>) · [Switch 引脚](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/BlueprintGraph/Private/K2Node_Switch.cpp:206>) · [Sequence 引脚](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/BlueprintGraph/Private/K2Node_ExecutionSequence.cpp:155>)

### 函数图示例

```ts
@BS.Function()
ResolveSteps(mode: BS.int32, steps: BS.int32): BS.int32 {
  if (this.bMovementEnabled) {
    switch (mode) {
      case 0:
        return steps
      case 1:
        return UE.KismetMathLibrary.Min(steps, this.MaxSteps)
      default:
        return 0
    }
  } else {
    return 0
  }
}
```

```mermaid
flowchart LR
    Entry["函数入口"] --> Branch{"Branch · bMovementEnabled"}
    Branch -->|True| Switch{"Switch on Int · mode"}
    Branch -->|False| Disabled["返回 0"]
    Switch -->|0| Steps["返回 steps"]
    Switch -->|1| Clamped["返回 Min 的结果"]
    Switch -->|Default| Fallback["返回 0"]
```

`mode` 从函数入口接到 `Switch.Selection`。`steps` 接到 `case 0` 的返回引脚和 `Min.A`，`this.MaxSteps` 的输出接到 `Min.B`。两个 `return 0` 对应不同的出口节点，分别来自 `Branch.False` 与 `Switch.Default`。

### 事件图示例

```ts
@BS.EventGraph()
private EventGraph(): void {
    BS.overrides({
        ReceiveBeginPlay: () => {
            super.ReceiveBeginPlay();
            this.OnProbeReset();
        },
    });

    BS.events({
        OnProbeReset: () => {
            this.interactionCount = 0;
        },
    });
}
```

上述设计将事件图和函数图作为类中的同级元素。图内两个入口通过事件调用关联。多窗口归属、局部变量复用节点和验收范围见[事件图与事件方法](BlueprintScript-蓝图函数图双向转换方案.md#事件图与事件方法)。

## 5. 双向转换与布局保留

两个方向共用同一图模型，记录图的类型和归属、签名、节点身份与配置、具体引脚及其连线。UE 原生节点数据是导出、比较和回写的依据。TS 采用上节的可读语法表示这些结构。

1. **脚本 → 蓝图。** 静态解析 TS 和 UE 反射引用，确定父类和资产依赖。先创建或更新成员声明及图签名，再建立 UE 节点与动态引脚，然后连接执行线和数据线，最后交给 UE 编译。类默认值和继承覆盖写入有效的 CDO 或组件模板，并在编译后核对结果。
2. **蓝图 → 脚本。** 从 `UBlueprint` 和实际图读取声明、入口、节点和 `LinkedTo`，从 CDO 与模板读取有效默认值。沿执行线识别 `if`、`switch` 和 `return`，沿数据线还原参数和表达式。原图中汇合的路径可以用共用的后续语句表达，原图中独立的节点与引脚仍需能分别重建。自动生成的标准引脚可按节点类型和反射签名推导。
3. **回写已有蓝图。** 按稳定的图和节点身份匹配原对象，优先就地更新。相同类型、相同属性名的多个读取节点也各自匹配。保留原节点坐标、图注释和视图状态，新增节点自动排布。新建蓝图可从 TS 恢复有效图结构并生成一套布局。
4. **差异与冲突。** 将脚本定义和资产定义与同一同步基线比较。仅在蓝图里拖动 `CallMin`、同时在 TS 修改其输入值时，可以合并。两边都把同一个输入接到不同来源时，报告具体图、节点和引脚。定义一致时跳过重写和重复编译。无法准确表达的节点停止写回并给出诊断。

## 6. 按现有计划继续验证

- **空 Actor 基线。** 对照原生创建、首次编译、保存和重载时的蓝图对象、生成类、CDO、SCS 和默认图，再核对插件 `BlueprintCreation.cpp` 的对应步骤。
- **逐项测试有效数据。** 每次只改一项，比较保存重载后从哪个对象读到差异、编辑时由什么入口标脏。至少覆盖本类变量默认值、继承属性覆盖、`Mesh` 位置、函数签名、引脚默认值和接口实现。
- **复用父子 Actor 样例检查函数图。** 先用 `ResolveSteps` 一类包含 `Branch`、`Switch` 和多个出口的函数验证逐引脚往返，再用事件图验证继承事件、父级调用、自定义事件和接口。分别验证仅改布局、仅改接线及两端修改同一输入的结果。
- **验证保存后的结果。** 蓝图 → TS → 蓝图检查图、引用和运行结果，已有资产核对原布局。TS → 蓝图 → TS 检查规范脚本的稳定性。沿用计划中的跨进程三轮往返验收。 [已有验收项](BlueprintScript-实施进度与验收.md#p4-actor-双向转换)

上述引擎机制来自 UE 5.9 源码。空 Actor 基线和首个手建函数的创建、编译、保存重载已由 [ScriptClassBaselineTest.cpp](../Plugins/BlueprintScript/Source/BlueprintScriptEditor/Private/Tests/ScriptClassBaselineTest.cpp) 对照验证；逐字段保存重载、其余类设置以及新语法的完整双向转换仍待实测。
