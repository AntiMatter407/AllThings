# BlueprintScript 蓝图函数图双向转换方案

[原生资产转换设计](BlueprintScript-原生蓝图资产与脚本双向转换设计.md) · [实施进度与验收](BlueprintScript-实施进度与验收.md#p4-actor-双向转换)

函数图规则适用于 UE 5.9 Actor 蓝图。普通函数、覆写和接口实现优先使用可读方法。事件图、构造脚本、宏和折叠图复用原生节点与引脚规则。动画图和行为树由各自的资产适配器处理。实现范围见实施进度。

## 1. 最小往返样例

### 点号引用与函数签名

```ts
@BS.Function({ category: "Movement" })
SetMeshHidden(hidden: boolean): void {
    this.Mesh.SetHiddenInGame(hidden);
    return;
}
```

`this.Mesh` 读取组件，读取引脚接到 `SetHiddenInGame` 的调用目标。`hidden` 从方法入口接到 `NewHidden`。末尾 `return;` 对应源图中显式连接的 `FunctionResult`，直接结束方法体则保留空的执行出口。可省略由原生引脚恢复的尾部默认值。若 `bPropagateToChildren` 已连线或值不同于原生默认值，则按参数顺序写出来。

- 小写 `this` 指代当前实例。`this.Health`、`this.Mesh` 和 `target.Health` 按接收者类型解析属性。`this.Health = value` 生成属性写入，并保留执行位置。
- `@BS.Function()` 将方法体编译为原生蓝图图。`@BS.Method()` 声明脚本自有方法，保留在 JS 并由 TS 实例调用。旧脚本中的 `Self` 和 `"use blueprint"` 仍可导入。
- `this.Reset()`、`target.ProbeInteract(delta)`、`this.Mesh.SetHiddenInGame(hidden)`、`UE.KismetMathLibrary.Min(a, b)` 和 `super.Reset()` 共用调用语法。成员、目标、参数引脚、纯度和输出由 UE 反射与蓝图声明确定。
- 方法参数按名称、顺序、类型和 `= 默认值` 恢复输入引脚。引用输入用 `BS.Ref<T>`，普通返回用 `: T` 与 `return value`，无输出用 `: void`。父类和接口签名还要与实际声明核对。

多输出写成具名返回值，按签名中的字段名、顺序和类型生成多个结果引脚。调用处用点号或解构读取，同一次调用只生成一个节点。单个 UE 结构体输出使用其反射类型，内联对象返回类型保留给多个结果引脚。原生返回值和具名输出同时存在时，按反射保留 `ReturnValue` 和各输出引脚的身份。

```ts
@BS.Function()
CheckSteps(steps: BS.int32 = 1): { allowed: boolean; remaining: BS.int32 } {
    return { allowed: steps <= this.MaxSteps, remaining: this.MaxSteps - steps };
}

@BS.Function()
CanMove(): boolean {
    const result = this.CheckSteps();
    return result.allowed;
}
```

### 共享数据引脚

假定 `MaxSteps` 是 int32。

```ts
@BS.Function()
ClampSteps(steps: BS.int32, delta: BS.int32): BS.int32 {
    const total = steps + delta;
    if (total > this.MaxSteps) {
        return this.MaxSteps;
    } else {
        return total;
    }
}
```

执行线从 Entry 到 Branch，再分别到两个 Result。数据线从两个参数到同一个加法节点，其输出分别接比较节点和 False 路径的 Result。两次独立书写的 this.MaxSteps 分别生成读取节点。若源图只读取一次并分线，导出时对该输出也引入局部别名。

图模式的 const 在此表示引脚别名，不承诺缓存求值。真正的蓝图局部变量需要保留声明、读写和执行位置。函数只由生成的原生图执行一次。脚本私有方法不进入图转换。已有原生函数不因缺少描述而丢图，新增脚本逻辑的可视化入口沿用 P6 的显式选择规则。

## 2. 从 UE 节点推导脚本

以引擎 Engine/Source/Editor/BlueprintGraph/Private 下对应 K2Node_*.cpp 为入口，逐类核对引脚初始化、节点展开或编译处理器。每个适配器记录节点类、有效配置、输入输出、编译语义、TS 表达、导出规则、反建规则、编辑器补全、增量匹配和测试样例。

| UE 节点 | 图 → TS | TS → 图及必须保留的区别 |
|---|---|---|
| FunctionEntry / FunctionResult | 方法签名、局部声明、各路径的 `return` | 根据所属类和签名建立入口，保留参数顺序、方向、引用、默认值、纯函数标志和多个出口 |
| VariableGet / VariableSet | `A.B`、`A.B = value` | 按作用域、声明类和目标实例解析成员，保留写入执行线及被使用的输出 |
| CallFunction / CallParentFunction | `A.B(...)`、`super.B(...)`、点号或解构输出 | 解析实际 `UFunction`、调用目标、纯度与输出引脚。父级调用必须显式存在 |
| PromotableOperator 等运算节点 | 加减乘除、比较、布尔表达式 | 按 UE 类型选择函数，保留操作数顺序、转换、精度和额外引脚。重载不唯一时显式指定目标函数 |
| IfThenElse | if / else | Execute、Condition、Then、Else 分别还原。区分空出口和实际 Return，禁止凭缩进猜测汇合点 |
| ExecutionSequence | BS.sequence 的有序回调 | 按 Then 引脚序号恢复分支和空槽，不能降为普通调用链 |
| Switch 系列 | switch / case | 保留具体类型、枚举或名称、起始值、大小写选项和 Default 是否存在，拒绝无对应语义的贯穿执行 |
| Select | `BS.select` | 按索引类型恢复选项键、顺序和输出类型 |
| 标准循环宏 | `BS.forLoop`、`BS.forEach`、`BS.whileLoop` 及带中断的对应形式 | 只对确认匹配的宏转换，保留边界、Break、Completed 和宏来源 |

运算符按 UE 编译语义解释。例如 int32 的 5 / 2 得 2。布尔节点不能直接按 JS 短路规则改写。存在求值差异时使用显式 UE 调用。不能靠移除括号、合并相同表达式或复制节点简化源图。

### Sequence

```ts
BS.sequence(
    () => { this.ResetMovement(); },
    () => {},
    () => { this.UpdateMesh(); },
);
```

三个块按顺序对应 `Then 0`、`Then 1` 和 `Then 2`，空块保留未连接的输出。最后一段后续逻辑写在最后一个块里，显式保留它从哪个引脚起步。各块声明原生执行路径，按 UE 的 Sequence 语义执行。

### Switch

```ts
switch (mode) {
    case 0:
        this.ResetMovement();
        break;
    case 1:
        this.UpdateMesh();
        break;
    default:
        break;
}
```

`mode` 的 UE 类型决定 `Switch on Int`、`Enum`、`String` 或 `Name`。从蓝图声明和引脚类型区分 `BS.Name` 与 `string`。整数分支按原生起始值连续列出，枚举分支写成 `case UE.EMovementMode.MOVE_Walking:`。空的 `default: break;` 保留未连接的 Default 引脚，省略 `default` 表示没有该引脚。字符串沿用 UE 的默认忽略大小写规则，需要区分大小写时写 `switch (BS.caseSensitive(action))`。各分支以 `break` 或 `return` 终止，`break` 表示该出口到此结束。多个分支连到同一个后续节点时需保留实际汇合关系。

### Select

```ts
const speed = BS.select(mode, [this.WalkSpeed, this.RunSpeed]);
const visibleSpeed = BS.select(hidden, { false: speed, true: 0 });
```

`BS.select` 生成一个数据输出。整数用数组下标对应选项引脚，布尔用 `false` 和 `true` 作为键，枚举用 `[UE.SomeEnum.Member]` 作为键。反建按 UE 类型和引脚顺序连接各项，越界时沿用 UE 行为。

### 循环

优先使用包含上界的递增 for、for...of 和 while。需要数组索引或 Break 入口时使用对应的 BS 回调。

```ts
for (let index = 0; index <= lastIndex; index++) {
    this.UpdateStep(index);
}

BS.forEachWithBreak(items, (item, index, stop) => {
    if (item.IsComplete()) {
        stop();
    } else {
        this.ProcessItem(item, index);
    }
});

this.FinishProcessing();
```

- `BS.forLoop(first, last, body)` 对应标准 `For Loop`。`last` 包含在循环范围内，`body` 的参数对应 `Index` 引脚。
- `BS.forEach(items, body)` 对应标准 `For Each Loop`。`body` 的两个参数依次对应 `Array Element` 和 `Array Index`。
- `BS.forLoopWithBreak` 和 `BS.forEachWithBreak` 对应带 Break 入口的宏。示例中的 `stop()` 将当前路径接到该入口，调用结束当前块的路径。
- `BS.whileLoop(() => this.HasPendingWork(), () => { this.ProcessNext(); })` 对应标准 `While Loop`。条件块提供条件输入，每次循环按 UE 宏规则读取。

循环后的第一条可执行语句连接 `Completed` 引脚。只对确认来自 UE 标准宏库且引脚匹配的循环导出这些形式。回调的参数用于命名数据引脚，回调体描述从 `Loop Body` 开始的执行路径。带特殊接线或由自定义宏提供的循环保留实际的宏引用及连线。

## 3. 双向处理

**导出。** 从函数图读取签名、节点配置、引脚类型、默认值及 LinkedTo。先追踪执行路径，再从数据输入反向追踪生产节点，记录共享输出。只有可唯一恢复的结构才生成普通语句。默认值相对 UE 初始化后的同型引脚比较，省略默认值，显式保留非默认的 0、false 和空引用。使用 AST 局部修改方法，保留注释、风格及私有逻辑。

**反建。** 静态解析方法和 UE 引用，将控制流声明编译进原生图。先建立签名与局部变量，再按节点类型配置成员、运算目标和动态引脚。先接确定类型所需的线，再核对重建后的引脚并连接其余数据线与执行线。通过 K2 Schema 校验和连接，检查是否意外断开旧线或插入转换节点。编译后重新读取原生图比较。

**无法唯一恢复时**，报告图和相关节点，保留原图与源码。禁止将编辑器节点表、引脚或连接写入用户脚本。原生图的布局、注释和断点归资产保存。

组件默认生成带类型的字段，例如 `@BS.Component({ attachTo: "Root" }) Mesh!: UE.StaticMeshComponent;`。手写也可使用 `@BS.Component() Mesh = BS.component(UE.StaticMeshComponent, { attachTo: this.Root });`。两者均支持 defaults 保存模板属性。

### 函数归属与接口实现

| 归属 | 反建规则 |
|---|---|
| 本类普通函数 | 由脚本声明建立签名，再按方法体生成节点和连接 |
| 父类覆写 | 从实际父级声明恢复签名，沿用 UE 覆写入口。方法体显式调用 `super` 时才生成父级调用节点 |
| 接口实现 | 先解析蓝图实现的接口，再从接口函数恢复签名与归属。同名方法不能凭名称推断归属。UE 允许通过事件实现的接口成员由事件模块处理 |

三类成员共用节点和引脚的转换规则。验收时从 UE 导出并反建，核对所属声明、反射签名、调用结果和执行次数。普通函数先用 ClampSteps 验证共享输出和两个返回路径，接口沿用 ProbeInteract 验证动态分派，再跑父子资产的 ShowcaseBehavior 用例。

### 事件图与事件方法

**P4 06 事件页。** 在脚本的类成员层，`@BS.Function()` 和 `@BS.EventGraph()` 各自定义一张图。函数图有一个函数签名，事件图有自己的局部作用域和零到多个事件入口。每张事件图只写一次名称，图内用普通局部变量复用节点。事件入口属于图，事件的可调用签名属于蓝图类。

UE 5.9 将每个事件图页作为独立的 `UEdGraph` 放在 `UBlueprint.UbergraphPages` 中。Kismet 编译器将各页复制到临时的 `ConsolidatedEventGraph` 并收集入口。双向转换读取编译前的页面，保留页面顺序、空页和节点归属。窗口名取图对象名，界面本地化标题和当前活动标签页不参与匹配。[添加页面](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/UnrealEd/Private/Kismet2/BlueprintEditorUtils.cpp:2500>) · [合并页面](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/KismetCompiler/Private/KismetCompiler.cpp:3814>) · [编译入口](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/KismetCompiler/Private/KismetCompiler.cpp:4056>)

#### 一张图一个作用域

下面的类片段包含一个普通函数和两张事件图。假设已有 Mesh 组件、布尔属性 bMovementEnabled 和整数属性 interactionCount。

```ts
@BS.Function()
SetMeshHidden(hidden: boolean): void {
    this.Mesh.SetHiddenInGame(hidden);
}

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
            this.OnPreviewVisibility(false);
        },
    });
}

@BS.EventGraph()
private Preview(): void {
    const enabled = this.bMovementEnabled;
    const hide = () => {
        this.SetMeshHidden(true);
        this.interactionCount = 0;
    };

    BS.events({
        OnPreviewVisibility: (hidden: boolean) => {
            if (hidden) {
                hide();
            } else {
                this.SetMeshHidden(false);
            }
        },
    });

    BS.events({
        OnPreviewStarted: () => {
            if (enabled) {
                this.SetMeshHidden(false);
            }
        },
    });

    BS.events({
        OnPreviewEnded: () => {
            if (enabled) {
                hide();
            }
        },
    });
}
```

| 源码 | 原生图中的对应关系 |
| --- | --- |
| `private Preview(): void` 配合 `@BS.EventGraph()` | 一张名为 Preview 的事件页。外层方法只提供词法作用域，编译器静态读取并擦除，禁止调用它或生成同名 UFunction |
| `BS.events({ OnPreviewVisibility: (hidden: boolean) => … })` | 一个 CustomEvent，参数顺序和类型决定入口的数据输出引脚 |
| `BS.overrides({ ReceiveBeginPlay: … })` | 从父类声明和原始入口解析事件。原生事件保留 EventReference，父蓝图自定义事件覆写保留 CustomEvent。显式 `super` 生成父调用 |
| `BS.implementsEvents(UE.X, { OnUse: … })` | 事件形式的接口实现，校验接口和 K2 事件资格。函数图形式沿用类方法 `@BS.Implement(UE.X)` |
| `this.OnPreviewVisibility(false)` | 从当前页发起事件调用。调用节点留在调用者页，入口留在 Preview 页 |
| `const enabled = this.bMovementEnabled` | 一个 VariableGet 的输出接到 Started 和 Ended 两个 Branch 的 Condition 引脚 |
| `const hide = () => …` | 一个共享执行段。Visibility 的 True 和 Ended 的 True 连接同一个 SetMeshHidden(true) 的 execute 输入，随后共用同一个写零节点 |

两个 `this.SetMeshHidden(false)` 分别生成独立调用节点。只有引用同一局部声明才表示复用。分别触发两个到达 `hide` 的入口时，隐藏和清零各执行两次，图中各有一个节点。这里的共享指节点及连线身份，运行时求值和执行次数由 UE 决定。

#### 声明与类型检查

- 页名默认取外层方法名，按声明顺序恢复页面。空方法表达空页。页名包含空格、非标识符字符或与类成员冲突时，使用 `@BS.EventGraph("实际页名")` 和合法的私有方法名。默认页同样只声明一次。冷建时复用对应的原生初始页，核对空页、改名和页序。
- 图内顶层只放局部声明、入口。入口用箭头函数保留蓝图实例的 `this` 和 `super`。入口体共用函数图的赋值、点号调用、if、switch、Sequence、Select 和循环。入口参数仅在自身回调内可见。图外逻辑使用 `@BS.Method()` 或反射方法。
- TS 原生类型系统不会把回调名称自动注册成类成员。编译器先扫描所有页的入口，向类型检查视图补充可调用签名，供本类、跨页和子类调用。覆写和接口按声明者校验参数、返回值和权限。按 UE 名称规则检查全类重名和引用，诊断映射回原入口。独立编辑器的补全需要同源声明或语言服务支持。源码只写一次事件实现。
- 图级 `const` 绑定数据输出或无参 void 执行段，作用域限于当前页。单入口内部的别名就近放在回调内。共享纯输出不创建缓存属性、局部存储或初始化执行线。共享执行段只允许在路径末尾引用，直接汇入首节点。禁止捕获其他入口参数、递归展开、跨页引用局部节点。需要持久状态时显式使用蓝图属性。
- 新导出统一使用图内声明。旧 `@BS.Event()`、事件式覆写及接口方法、旧窗口表和 `"use blueprint"` 作为迁移输入。以资产原始归属恢复窗口，重复实现先比对语义，冲突时报告两处位置。父子样例按原生行为验证父类 Reset 清零、子类调用父实现后加一。[事件资格](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/BlueprintGraph/Private/EdGraphSchema_K2.cpp:934>) · [自定义事件覆写](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/BlueprintGraph/Private/K2Node_CustomEvent.cpp:314>) · [K2 连接约束](<D:/Program Files/Epic Games/UE_5.9/Engine/Source/Editor/BlueprintGraph/Private/EdGraphSchema_K2.cpp:2083>)

#### 双向转换与保护

1. **采集整页。** 枚举所有事件页，建立每页唯一的节点表和有方向的引脚连接表。分别索引执行输入的所有来源与数据输出的所有消费者。用节点对象和引脚身份判定共享。事件调用节点按反射引用解析，遍历执行线时在调用者一侧继续。组件、输入、接口、RPC 和时间轴入口保留具体类型、绑定、网络标志及各自执行出口。
2. **从入口求共享范围。** 从每个入口沿执行线传播入口集合，遇到环用工作队列迭代到集合稳定。由各消费引脚反向追踪数据依赖，记录生产引脚的使用者。执行汇合点只定义一次，汇合后的连续节点归同一段。局部独占路径留在方法体。多个执行来源即使来自同一入口的不同分支也要保留汇合。单纯共用数据的两个入口仍各有独立执行体。
3. **保护复杂区域。** 仅自动忽略 UE 创建的禁用占位事件。用户禁用、特殊绑定、未连接的业务节点等无法无损表达时停止导出，保留资产和脚本。
4. **两遍建图。** 先创建父类、接口、属性、函数签名和事件页，收集全类入口与共享引用，完成父子声明解析。再按页分配节点和动态引脚，每个共享声明只分配一次。全部节点就绪后统一接线，检查 K2 的连接响应和最终 LinkedTo 集合，拒绝隐式断开已有连线。每页只提交一次，整类预检、编译、回读成功后提交资产与脚本。检查预览和离线创建共用的处理路径。
5. **增量修改。** 以上次同步、当前 UE 和当前 TS 的整页拓扑三方比较，区分节点修改与单条边修改。移除一个入口只释放其独占部分，保留仍有引用的共享节点。移动入口到另一页时校验整个共享范围，拒绝产生跨页裸线或静默复制共享节点。页面改名、删除与最后一个引用移除须核对外部引用和旧页内容，匹配有歧义时停止。无变化保留原对象、布局、注释、断点和源码格式。两端改到同一共享节点或互斥连线时列出所有受影响入口，失败恢复整批变更。

#### 实施顺序与验收

| 顺序 | 交付与验证 |
| --- | --- |
| 06.1 页面与入口 | 将 `variables.cjs` 中固定的 `eventWindowKey` 改为逐页处理，从无脚本资产生成每页一个作用域，预收集入口签名。用两张有入口的图和一张空页，核对页序、五个入口、跨页事件调用、父调用和接口归属。调整 TS 声明、装饰器校验和 JS 擦除 |
| 06.2 共享拓扑 | 替换 `eventTree` 的无向连通分组，扩展 `function-graphs.cjs` 当前单来源的输入索引。用局部 const 和箭头函数恢复复用关系，验证同名局部量跨页隔离。手工在 UE 创建两入口汇合、一输出多消费者、两者并存、同形独立节点四组图。检查节点数、逐引脚连接和每个入口单独触发及交替触发的执行次数 |
| 06.3 冷重建与迁移 | 让 BlueprintCreation 在父类和签名可用后解析方法，ScriptGraphs 和 StructuredGraphs 按页更新。迁移父子 Showcase 和旧显式表，验证默认占位、用户禁用、特殊绑定与共享段共存。仅保留 TS 和仅保留资产两种起点都要重建 |
| 06.4 编辑与回归 | 改一个入口、断开一条共享边、删一个入口、改共享段、移动入口、改页名、制造双边冲突。检查其他入口和其他页、失败回滚及节点身份。独立进程往返三轮，核对语义、文件哈希、写入时间、编译和标脏次数，纳入 05–08 统一验收 |

## 4. 脚本未保存的信息如何补齐

| 信息 | 更新已有图 | 仅有脚本时 |
|---|---|---|
| 节点与引脚身份 | 优先复用原对象，重建时核对引脚对应关系及外部引用 | 由 UE 原生创建流程分配，脚本不写 GUID、哈希或区域标记 |
| 引脚和默认值 | 先更新配置，清除已删除的覆盖，恢复原生默认值 | 用原生节点初始化生成标准引脚，按脚本补动态引脚和非默认值 |
| 节点外观 | 保留已有显示设置 | 标题、颜色、图标、尺寸使用 UE 节点和控件默认规则 |
| 位置和走线 | 保留可复用节点、注释框和兼容的路由，仅为新增节点找空位 | 执行流从左向右，数据源置于使用者左侧，分支按出口自上而下，结果置于各路径末端 |
| 注释、断点和视图 | 保留能匹配的原节点及编辑器状态，删除受引用节点前提示 | 不虚构原注释、断点或视口，采用编辑器默认状态 |

创建节点可用 FGraphNodeCreator 或对应的原生 Schema 动作，按节点要求在初始化前设置引用。若原生流程已调用 AllocateDefaultPins，不再手动重复分配。共享数据源只布局一次，分支预留子树高度，按稳定顺序避让重叠。无头转换不能依赖打开 Slate 窗口，可使用估算尺寸。

增量匹配按所属函数、节点类、成员引用、具名输出和相邻连接逐步缩小范围。相同节点无法唯一匹配且涉及引用或调试状态时报告冲突。纯布局变动允许 UE 保存资产，但不重写 TS，不由插件触发编译。仅改 TS 排版不标脏蓝图。保存回调按资产防重入，双端同时改同一逻辑时保留双方并停止自动覆盖。

## 5. 实现验收

先打通反射成员解析和脚本签名，再复用已有节点适配器实现控制流声明。用同一套导出与反建规则核对函数、事件和扩展样例，纳入 P4 05–08 集中验收。

| 用例 | 检查方法与通过条件 |
|---|---|
| 最小函数 | MaxSteps=10，分别输入 (3,2)、(7,3)、(9,4)，返回 5、10、10。另检查比较为严格大于、两个出口及加法输出的两条连线 |
| 实例调用与签名 | `SetMeshHidden` 导出为点号调用，冷重建后核对组件目标、第二个参数的默认与显式覆盖、空执行出口与显式 Result，运行隐藏及恢复。对照手建图验证单结构体输出与具名多输出、默认参数和引用参数 |
| 运算和流程 | 对照 UE 手建图验证整数除法、混合数值类型、布尔求值、Sequence 顺序及空槽、Switch 空 Default 与无 Default、字符串大小写、Select 类型及选项顺序，以及循环的空数组、包含上界、Break 和 Completed。比较调用轨迹与返回值 |
| 增量编辑 | 分别只移动节点、改注释框、改常量、改一条线。检查写盘、编译次数、未改节点身份和布局，确认脚本注释不丢失 |
| 失败保护 | 类型冲突、不可解析的节点、双端冲突和不允许的潜伏调用应给出定位信息。原资产与脚本均不被覆盖 |
| 冷重建 | 隔离项目中分别仅保留资产或 TS，删除转换缓存，跨进程往返三轮。每轮保存重载后比较签名、节点配置、有效引脚、共享关系、执行与数据连接及运行结果 |
| 稳定性 | 再次无差异导入导出，包保持干净，编译计数不增加，资产和脚本文件内容及修改时间不变。新建图允许不同的 GUID 和坐标 |
