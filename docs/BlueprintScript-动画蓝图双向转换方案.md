# BlueprintScript 动画蓝图与 TS 双向转换方案

适用版本为 UE 5.9。目标是从已有动画蓝图导出可读 TS，从 TS 冷重建原生动画蓝图，并通过相同输入下的姿势、状态与事件行为验收。阶段状态见[实施进度与验收](BlueprintScript-实施进度与验收.md)。

## 除图结构以外的差异

| 方面 | 动画蓝图需要额外处理的内容 |
| --- | --- |
| 资产与生成类 | 使用 UAnimBlueprint、UAnimBlueprintGeneratedClass 和 UAnimInstance。创建、编译、保存及重载走 UE 动画蓝图工厂和编译链。一个组件可以同时拥有主实例、链接实例和后处理实例。 |
| 骨架和资源依赖 | TargetSkeleton 决定动画序列等资产能否使用。模板动画蓝图可以没有目标骨架。动画序列、Blend Space、Montage 及关联类使用完整资产路径，导入前校验类型和骨架兼容性。 |
| 类默认值和资产设置 | 除反射成员外，还要读取动画蓝图自身的设置，例如同步组、并行动画更新开关和链接层实例共享。蒙太奇 Slot 和部分同步配置由骨架或其他资源拥有，导入只引用外部资源。 |
| 继承与资产覆写 | 子动画蓝图可以替换父图里的动画资源，UE 用父节点 GUID 记录覆写。TS 使用可读且稳定的节点标识，导入时解析到当前资产节点。测试父图重建后子类能否重新定位，以及目标失效时是否拒绝写入。 |
| 生命周期与数据来源 | 动画实例随 SkeletalMeshComponent 初始化，可因网格或动画类切换重新创建。初始化、逐帧更新和评估分属不同阶段，预览也可能驱动动画实例。验收以真实组件上的实例为准。 |
| 并行更新和属性访问 | UE 可以在线程池更新动画并评估姿势。Property Access 有属性路径、绑定和执行时机，原生编译器负责生成访问数据。TS 表达访问语义，动画编译器负责线程检查和 Fast Path。 |
| 外部事件与行为 | Notifies、曲线、同步标记、根运动、Slot 和骨架兼容性会改变实际播放结果。采样对比应同时记录姿势、状态和首轮范围内的事件顺序。 |
| 编辑器预览与调试 | Preview Mesh 和预览动画蓝图影响编辑器预览。节点坐标、调试实例及编辑器状态由资产或 UE 编辑器保存。预览配置与运行逻辑分开验收。 |

UE 5.9 源码核对入口包括 [AnimBlueprint.h](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Classes/Animation/AnimBlueprint.h>)、[AnimInstance.h](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Runtime/Engine/Classes/Animation/AnimInstance.h>)、[AnimBlueprintFactory.cpp](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/UnrealEd/Private/Factories/AnimBlueprintFactory.cpp>) 和 [AnimBlueprintCompiler.cpp](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/AnimGraph/Private/AnimBlueprintCompiler.cpp>)。

## 技术方案

### 资产适配与入口

为动画蓝图增加独立适配器，复用现有脚本文件关联、源码比较、冲突保护、脚本面板及普通 K2 成员转换。动画适配器接管资产创建、动画设置、姿势图和编译。用 UAnimBlueprint 资产类型与 UAnimInstance 继承链双重识别，保存前检查实际生成类和编译结果。适配器首轮验收通过后再开放动画编辑器入口。现有类型筛选和 C++ 元数据规则作为接入条件，动画类型需同时满足动画适配器的覆盖范围。

### TS 表达与图转换

源码继续采用合法 TS。拟用动画专属类声明表达目标骨架及动画设置，普通变量、K2 函数和事件沿用既有语法。姿势图用有类型的表达式表示数据流，使用局部变量表示可复用的姿势节点。状态机以显式状态、入口、过渡顺序和规则表达。需跨资产引用的节点提供可读稳定标识，内部 GUID 与布局随 UE 资产维护。等最小原生样例往返后再确定具体 API 名和语法。

首轮覆盖单骨架、主 AnimGraph、Sequence Player、布尔混合、输出节点和布尔过渡，并用状态内嵌套状态机验证递归图模型。随后验收动画层、动画层接口、Linked Anim Graph 及带子图节点，再扩展 Property Access、同步组及父子动画资产覆写。模板和后处理实例单独验收。

### 图定义、调用与复用

动画图方法使用原生 TS 的装饰器、参数、`return` 和 `this.Method(...)`。导出默认将状态机、状态图、过渡规则、动画层实现及节点子图提取为同一类中的命名方法，调用方保留节点调用及引脚连接。装饰器和引用位置确定方法对应的图类型与用途。以下 API 为拟议语法。

```ts
@BS.AnimGraph()
AnimGraph(): BS.Pose {
    const locomotion = this.Locomotion();
    return this.UpperBody(locomotion, this.AimWeight);
}

@BS.StateMachine()
private Locomotion(): BS.Pose {
    return BS.stateMachine({
        entry: this.Idle,
        states: [this.Idle, this.Move],
        transitions: [
            BS.transition(this.Idle, this.Move, { rule: this.CanMove }),
            BS.transition(this.Move, this.Idle, { rule: this.ShouldStop }),
        ],
    });
}

@BS.AnimLayer({ interface: AnimationInterfaces.CharacterLayers })
UpperBody(basePose: BS.Pose, aimWeight: number): BS.Pose {
    const aim = BS.sequencePlayer(Animations.Aim);
    return BS.blendByFloat(basePose, aim, aimWeight);
}
```

- `this.Locomotion()` 对应一个状态机节点。状态机图由该节点拥有，状态与过渡分别拥有自己的姿势图和规则图。状态图可以继续包含状态机。方法引用采用符号解析，导入时按引用位置建立 UE 所属关系。
- `this.UpperBody(...)` 的每个调用点对应一个独立的 Linked Anim Layer 节点。调用参数对应输入引脚，可以在不同调用点配置不同的姿势及数据。层实现保留为独立图，并与动画接口资产及对应层签名关联。Linked Anim Graph 同样保留目标动画蓝图类和引脚映射。
- `BS.blendStackStandalone({ graph: this.BlendStackGraph })` 以方法引用提供节点拥有的子图。子图方法的参数和返回值按 UE 5.9 节点的原生输入输出还原，父图保留一个 Blend Stack 节点。
- `const locomotion = this.Locomotion()` 绑定当前图中的一个节点输出。重复读取局部变量保持节点身份，连接数量遵循 UE 的引脚规则。需要在原生允许的作用域中跨图复用姿势时，使用具名缓存姿势，定义对应 Save Cached Pose，每个使用点对应 Use Cached Pose。

转换器分别记录图的所属关系与引用。每个生成节点独立拥有其原生子图。层调用点通过签名引用定义。递归捕获与重建依据各图类型的创建和编译规则，先建立所属层级及签名，再恢复连线与引用。导入时校验所属关系环、引脚类型、变量作用域和原生限制。这里的方法和回调用于源码解析，动画图由 UE 原生执行。

### 图结构往返与编辑器数据

沿用 Actor 蓝图函数的原则。用可读 TS 表达可重建的图语义，转换器内部使用结构化模型。模型须记录受支持节点的种类与参数、姿势和数据引脚的连接与默认值、输出根节点、复用关系，以及状态机入口、状态、过渡方向、规则、优先级和混合设置。具有相同参数的独立节点与被多个输入共用的节点分别保留。连接可以由 TS 表达式、变量引用及状态关系推导。

导出源码省略节点坐标、尺寸、注释框、视口、缩放、选中状态、断点和内部 GUID。源码格式禁止生成 `@BS.GraphData`、`BS.nodes` 及原生节点剪贴板文本。父子资产覆写需要跨资产定位时，源码使用可读标识，UE GUID 映射由资产侧维护。

回导已有资产时，复用未变节点及其位置、身份与关联的编辑器数据。冷重建和新增节点由适配器在 UE 资产内安排布局。遇到无法无损表达的节点、引脚或过渡配置，报告具体位置并阻止写入。

### 原生编译与写入保护

TS 解析成结构化编辑计划。适配器先解析资产引用、反射类型、骨架、引脚与状态机规则，在隔离副本上应用并走 UE 原生动画编译。通过后将变更应用到目标资产，重新保存并加载校验。增量编辑优先复用 UE 节点及身份映射。双边同时编辑时定位到图、状态或属性报告冲突。遇到未知节点、不可表达的持久化字段或解析失败的引用时终止对应转换并保留源文件和资产。

### TS 运行边界

动画图、过渡、Property Access 和线程安全更新由 UE 原生执行。首轮验收只要求从 TS 重建并运行原生动画蓝图。后续若接入 Puerts，逐个审核游戏线程入口与实例生命周期，在适当的游戏线程阶段交接数据。工作线程路径禁止调用 Puerts，发现这类调用在导入时报告错误。运行时的动画脚本绑定须按 AnimInstance 生命周期另行验证。

## 验收

- 从 UE 创建最小动画蓝图，导出 TS，在空目标目录用相同骨架和动画资源冷重建，再以独立编辑器进程重载。
- 给原件和重建件输入相同参数与固定时间步，采样骨骼局部变换和状态路径。对比状态进入顺序、切换时刻与混合区间。
- 在 UE 修改状态规则或资源引用并回写 TS，再导入两轮。核对可读源码、姿势语义、已有节点身份和包干净状态。
- 单独移动节点、改变缩放或添加注释框后再导出，TS 内容应保持一致。回导无语义改动的 TS，图资产应保持干净，既有节点位置和身份应保留。
- 冷重建后比较规范化的图结构与运行采样，覆盖两个独立同形节点、共享输出和过渡优先级。检查导出源码没有坐标、GUID 或旧式图表。
- 冷重建主图引用的状态机，覆盖状态内嵌套状态机、独立过渡规则及节点拥有的子图，比较图所属关系和引脚映射。再导出时检查主图保留节点调用，子图以命名方法呈现。
- 同一接口层构造两个传入不同姿势与权重的调用点，重载后核对二者各自的 Linked Anim Layer 节点、连线和共同的层签名。核对同图变量绑定与具名缓存姿势的节点数量及允许的引用范围。
- 核对骨架不匹配、缺失动画资源、未知动画节点、无效过渡及线程不安全的调用。失败时检查资产与 TS 均保持原内容。
- 单独验证父子动画蓝图替换资源、Property Access 与并行更新，并记录首轮尚未覆盖的扩展。
