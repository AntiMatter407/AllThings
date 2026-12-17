# BlueprintScript 插件实施方案

AllThings · UE 5.9 · 设计与验收标准

**当前状态**见 [BlueprintScript 实施进度与验收](BlueprintScript-实施进度与验收.md)。下文示例包含目标语法，实际可用范围以进度表为准。

## 1. 目标与交付边界

在 `Plugins/BlueprintScript/` 开发可迁移的 UE 插件。开发者在蓝图编辑器或外部 IDE 维护同一个 TS 文件。组件、变量和接口可以从两侧修改。业务逻辑默认在脚本中执行，只有显式标记的函数和事件才生成可编辑的蓝图函数体。运行时不要求用户手写第二份脚本。

首个验收对象是普通 Actor 蓝图。首个可用版本须在 AllThings 和另一个空白 C++ 工程验证，插件不引用游戏模块、不修改引擎源码、不强制已有蓝图更换父类。后续逐类扩展专用资产编辑器。

### 已知条件与待验证项

- AllThings 已启用 BlueprintScript 的 Runtime 与 Editor 模块。普通 Actor 蓝图的 Script 页与视口、事件图表共用中央标签组。若已关闭，可从蓝图编辑器的窗口菜单重新打开 Script。
- 本机 UE 5.9 的 `Kismet/Public/BlueprintEditorModule.h` 提供 `OnRegisterTabsForEditor`、`OnRegisterLayoutExtensions`、`OnGatherBlueprintMenuExtensions`。需逐个验证编辑模式是否广播这些扩展事件。
- P1 固定 UE 5.9.0 CL 61469031 和 [Puerts 928e7056](https://github.com/Tencent/puerts/tree/928e7056e93e99bfd28181911fd743fd20f58f08/unreal/Puerts) 随附的 QuickJS 源码。Win64 Development 编辑器和独立打包样例已通过。P1 直接执行 CommonJS 探针，P3 已锁定 TypeScript 5.9.3，见[单文件编译说明](../Plugins/BlueprintScript/README.md)。
- 现有二进制资产继续保留。只有通过干净工作区重建、依赖引用和打包测试的资产类型，才评估是否停止提交生成资产。

## 2. 一个脚本，两条编译路径

项目设置 → Plugins → BlueprintScript 使用 `ScriptRoot`、`ScriptSuffix` 和 `bAutoCreateScripts`。本项目根目录为 `Scripts`，后缀填 `Script`，分隔符由插件添加。`/Game/Character/BP_Pawn` 只查找 `Scripts/Character/BP_Pawn_Script.ts`，界面显示 `Character.BP_Pawn_Script`。

文件存在即匹配。插件不读取旧的自定义绑定元数据。切换根目录或后缀只改变查找位置，不移动文件。恢复配置后重新发现原文件。没有脚本的蓝图可以独立使用。

在 Script 页编辑内存副本，Ctrl+F 查找，Enter 查找下一处，Tab 插入制表符。脚本名称后的 `*` 表示内存副本有未保存修改；关闭标签页会将未保存内容暂存到 `Saved/BlueprintScript/Drafts`。工具栏的加载会从磁盘读取脚本到内存并应用到内存蓝图，丢弃未保存的脚本修改前提示确认；脚本页不重复提供加载按钮。Ctrl+S 或 Save Script 将内存脚本写回磁盘并同步内存蓝图，但不保存蓝图资产；保存蓝图会以当前蓝图状态局部更新脚本声明，同时更新内存与磁盘脚本。当前不编译或热重载 TS。

脚本统一使用 Tab 缩进，每个变量和函数之间空一行。

### 脚本只记录相对默认状态的变化

**省略即默认。** 蓝图的有效内容由父类和模板提供的默认状态、本蓝图新增的结构与逻辑、脚本显式覆盖的值共同决定。此规则用于所有资产适配器的反射数据。普通 TS 私有状态、函数体和用户注释按原文保留。

- 新建普通 Actor 没有任何修改时，只生成必要的导入、类标记和继承声明。省略引擎自动提供的默认根组件、未覆盖的继承成员、未实现的事件及反射清单注释。
- 新增变量、组件、接口、函数及非默认挂接关系本身就是变化，保留重建所需的声明。新增变量取类型默认值时省略初始化式。新增组件使用默认配置时仅声明组件。删除整个声明属于结构删除，单独预览引用影响。
- 左侧目录、自动补全和属性面板从 UE 反射读取完整层级、当前值与默认值。展开目录、搜索和查看继承成员均不写入源码。脚本正文只展开实际存在的内容。

| 操作 | 脚本表示 | 蓝图结果 |
|---|---|---|
| 本类新增 float 变量 Speed，初值为 0 | 保留 `@BS.Property()` 和 `Speed!: BS.float;` | 变量存在，初值为 0 |
| 将 Speed 调为 200 | `Speed: BS.float = 200;` | 保存本类初值 200 |
| 删除初始化式或在 Details 重置 | 恢复 `Speed!: BS.float;` | 保留变量，恢复类型默认值 |
| 父类 Speed 为 100，子类改成 0 | 子类覆盖区显式记录 `Speed: 0` | 0 与父类不同，必须保留 |
| 删除子类的 Speed 覆盖项 | 子类不再出现 Speed | 恢复继承 100，之后跟随父类变化 |

以下是拟定的最小验收样例。预置接口 BPI_Interactable 声明无参 Interact，示例中的类型由插件生成声明。

```ts
import * as UE from "ue";
import { BS } from "blueprintscript";
import { BPI_Interactable } from "./BPI_Interactable";

@BS.Blueprint()
export default class BP_PhysicsBall_Script extends UE.Actor implements BPI_Interactable {
	@BS.RootComponent()
	Root!: UE.SceneComponent;

	@BS.Component({ attachTo: "Root" })
	Mesh!: UE.StaticMeshComponent;

	@BS.Property({ flags: ["EditAnywhere"], category: "Physics" })
	Speed: BS.float = 100;

	private interactions = 0;

	@BS.Override(BS.Native(UE.Actor))
	override ReceiveBeginPlay(): void { this.interactions = 0; }

	@BS.Implement(BPI_Interactable)
	Interact(): void { this.recordInteraction(); }

	private recordInteraction(): void { this.interactions++; }

	@BS.Function()
	GetCount(): BS.int32 { return this.interactions; }

	@BS.Function({ flags: ["BlueprintPure"] })
	@BS.Graph({ description: "按速度和时间计算距离" })
	Distance(time: BS.float): BS.float { return this.Speed * time; }

	@BS.Event()
	@BS.Graph({ description: "恢复初始速度" })
	ResetSpeed(): void { this.Speed = 100; }
}
```

| 声明 | 编辑器映射 | 运行时行为 |
| --- | --- | --- |
| Blueprint、extends、implements | 蓝图类、父类、实现接口 | 关联已有 UObject 与 TS 实例 |
| RootComponent、Component | SCS 组件树、挂接点、组件默认属性 | 读取 UE 创建的组件 |
| Property | 变量说明、类型、标记、类默认值 | 读写 UE 属性，移除 JS 同名字段初始化 |
| 普通成员 | 不生成蓝图成员 | JS 按实例持有，可使用普通 TS 语法 |
| Override、Bind | 校验现有反射事件、接口或委托签名 | 分发到 TS，解绑时解除委托 |
| Function、Event | 生成可调用签名与必要分发入口 | 调用 TS，函数体不展开 |
| Graph | 依据基础成员种类和描述生成函数图或事件节点 | TS 调用改为执行 UE 函数，避免执行两次 |
| Dispatcher、Interface、Struct、Enum | 后续支持分发器和独立类型资产 | 使用 UE 对应类型及签名 |

**编辑器路径**　TypeScript Compiler API 静态读取类型、装饰器、常量及源码位置，不执行用户模块。解析 UE 反射符号后生成中间表示，交给资产适配器更新编辑器数据并调用原生编译器。区分 float、double、int32、引用、容器及默认值，禁止凭显示名推断类型。

**运行时路径**　从同一语法树生成 JS、源码映射及绑定清单。去掉编辑器专用声明和 UE 字段初始化，保留普通成员及 TS 函数体。编译期解析接口和装饰器，不能依赖已经被 JS 擦除的类型。编辑器缓存放在 Intermediate 下，打包显式暂存运行产物并验证版本匹配。游戏不加载 Node.js、TS 编译器或编辑器模块。

### 2.1 装饰器规范草案

本节规定下一版目标语法。与前文原型及后续阶段描述有差异时，以本节为准。当前工具仍使用旧格式，示例不能直接用于现有离线导入。

**成员身份由声明者决定，装饰器说明本层操作。** C++ 声明的属性在子蓝图中只能覆盖允许编辑的默认值。只有 UE 允许覆写的函数或事件才能替换实现。禁止通过同名字段遮蔽父类成员。

| 本层意图 | 写法 | UE 对应语义 |
|---|---|---|
| 定义蓝图类型 | `@BS.Blueprint()`、`extends`、`implements` | 类、直接父类和本层新增接口 |
| 新增本类变量 | `@BS.Property({ flags: ["EditAnywhere","BlueprintReadWrite"] })` | 本蓝图声明的属性，类型来自 TS 签名 |
| 新增本类组件 | `@BS.RootComponent()`、`@BS.Component({ attachTo: "Root" })` | 本层创建节点，字段类型决定组件类型 |
| 改继承属性 | `@BS.Defaults(声明者, { 属性名: 值 })` | 在当前类设置差异，不创建字段 |
| 改组件模板 | `@BS.ComponentDefaults(声明者, "组件名", { 属性名: 值 })` | 修改当前层的组件模板差异 |
| 新增本类函数、事件 | `@BS.Function()`、`@BS.Event()` | 创建本层反射入口 |
| 覆写继承实现 | `@BS.Override(声明者)` | 复用原签名，保留最近父实现的调用关系 |
| 实现接口成员 | `@BS.Implement(接口类型)` | 按接口身份和方法签名定位 |
| 声明或监听委托 | `@BS.Dispatcher()`、`@BS.Bind(目标, "委托名")` | 声明分发器或订阅现有委托 |
| 展开业务节点 | 附加 `@BS.Graph({ description: "说明" })` | 在已声明的函数、事件、覆写或接口实现上生成可视化函数体 |
| 普通 TS 成员 | 无装饰器 | 私有辅助状态与逻辑，不生成 UE 成员 |

#### 声明者与默认值

- `BS.Native(UE.Actor)` 表示 C++ 声明者，解析到原生类路径。`BS.Parent(BP_Base_Script)` 表示声明该成员的祖先蓝图，解析到蓝图资产及成员 GUID。`BS.Self` 仅用于本类新增组件的模板配置。以上都是静态语法，解析时不执行 TS。
- 声明者沿继承链查找最初定义。默认值始终取第 5.1 节规定的直接上游有效值。祖父 C++ 类声明、父蓝图已修改的属性，子类仍标注原生声明者，重置后恢复父蓝图的值。
- 组件声明者是创建该组件的 Actor 类。父蓝图创建的 C++ 组件仍用 `BS.Parent` 定位。同一个组件蓝图类型可以有多个实例，每个实例独立定位。组件内部字段的声明者从组件类型的反射链解析。
- 新增成员的来源固定为当前蓝图，无需重复写 `Self`。从现有蓝图导出和从脚本新增的本类成员使用同一套语法。另存稳定映射记录成员是否由插件接管，不能仅凭名称认领已有成员。

#### 示例

假设父蓝图 BP_Base 定义了 Speed、Pivot 和可覆写的 OnActivated。Speed 当前值为 300，Pivot 是父蓝图创建的 C++ 场景组件。本层只写实际变化。

```ts
import * as UE from "ue";
import { BS } from "blueprintscript";
import BP_Base_Script from "./BP_Base_Script";

@BS.Blueprint()
@BS.Defaults(BS.Native(UE.Actor), { InitialLifeSpan: 10 })
@BS.Defaults(BS.Parent(BP_Base_Script), { Speed: 0 })
@BS.ComponentDefaults(BS.Parent(BP_Base_Script), "Pivot", { bHiddenInGame: true })
export default class BP_Player_Script extends BP_Base_Script {
	@BS.Property({ flags: ["EditDefaultsOnly", "BlueprintReadOnly"], category: "Gameplay" })
	MaxHealth: BS.int32 = 100;

	@BS.Override(BS.Native(UE.Actor))
	override ReceiveBeginPlay(): void { this.initializeState(); }

	@BS.Override(BS.Parent(BP_Base_Script))
	override OnActivated(): void { super.OnActivated(); }

	@BS.Function({ flags: ["BlueprintPure"], category: "Gameplay" })
	@BS.Graph({ description: "计算剩余生命比例" })
	HealthRatio(current: BS.int32): BS.float { return current / this.MaxHealth; }

	private initializeState(): void {}
}
```

#### 修饰符、转换和冲突

1. **类型与权限**　采用 UE 熟悉的修饰符名称，静态白名单按成员类型校验。属性编辑范围在 `EditAnywhere`、`EditDefaultsOnly`、`EditInstanceOnly` 中至多选一。读写权限在 `BlueprintReadOnly`、`BlueprintReadWrite` 中至多选一。函数首批支持 `BlueprintCallable`、`BlueprintPure`。纯函数禁止副作用。分类用 `category`，展示名、提示和数值约束用 `meta`。仅写偏离插件映射默认值的选项。原生专用标记、网络复制等未支持能力给出行列诊断，不静默丢弃。
2. **签名与执行**　TS 的 `override` 负责类型检查，`@BS.Override` 负责 UE 身份检查。普通 C++ 虚函数或仅有 BlueprintCallable 的函数不自动获得覆写权限。校验参数顺序、引用方向、返回类型和最终函数限制。父调用必须显式书写，分发到最近上游实现。接口实现与委托订阅分别验证，不能按同名替代。
3. **可视化**　成员来源与可视化独立。只有显式 Graph 且 description 非空才展开业务节点。普通注释、ToolTip、函数分类不触发展开。原型的 GraphEvent 迁移为 Event 加 Graph，旧 Graph 需补齐基础成员种类及描述。没有可用执行后端时拒绝导入方法体并保留原图，不能用空实现代替。
4. **资产权威**　打开、运行、打包使用已保存蓝图。打开时不应用脚本，显式加载或保存脚本才把脚本应用到内存蓝图。保存脚本不保存蓝图资产。运行时脚本后端如后续启用，只执行与已发布资产匹配的编译产物。蓝图导出按组件树、变量分类与声明顺序、函数与事件原顺序生成，保留手写代码。省略同值覆盖，保留新增声明和显式实现。
5. **迁移**　旧 overrides 按反射关系拆分为 Defaults 和 ComponentDefaults。旧 Override 按原生、祖先、接口分别解析。来源不唯一、父成员删除或换型、同名遮蔽和重复覆盖均暂停该资产写入。先预览差异，禁止从旧脚本缺项推断删除未接管成员。

验收覆盖 C++ → 父蓝图 → 子蓝图、父蓝图创建原生组件、父类同类型双组件、接口同名冲突、非可覆写函数、删除覆盖恢复继承、图与逻辑单次执行，以及连续三轮导出无额外差异。

## 3. 插件分工

| 位置 | 负责内容 |
| --- | --- |
| BlueprintScript.uplugin | 注册 Runtime、Editor 模块及必要依赖 |
| Source/BlueprintScriptRuntime | 后端接口、Puerts 适配、类与实例绑定、反射调用、委托、异常定位和资源释放 |
| Source/BlueprintScriptEditor | 资产适配器、K2 转换、编译协调、同步、编辑器 UI、批量 Commandlet |
| Tools/TypeScript | 静态分析、类型生成、源码局部修改、运行时转换及单元测试 |
| Resources、Config、Tests | 图标、默认路径与同步策略、可重复使用的测试夹具 |

Runtime 仅依赖运行时能力。按游戏实例隔离脚本环境，区分 PIE 世界、类默认对象、预览实例和实际游戏实例。在首个目标事件前完成绑定。处理父类调用、重入、对象销毁、GC、蓝图重新编译和 PIE 结束。第一版只允许游戏线程进入 JS。

P1 已验证 Puerts 的 mixin 要求类上存在 UFunction。新增函数采用编辑器先声明签名、原生蓝图编译器生成反射入口、运行时脚本接管的方式。P1 样例 ReadCalls 只在蓝图中声明返回引脚，实际返回脚本私有计数。P3～P5 需把手工探针替换为从装饰器生成签名和绑定表的通用流程。

### P1 复测与边界

在项目根目录运行以下命令。省略 `-Packaged` 可仅运行编辑器验证。

```powershell
.\Plugins\BlueprintScript\Tests\P1\Verify.ps1 -EngineRoot F:\Unreal\UE_5.9 -Project .\AllThings.uproject -Packaged
```

测试使用专用资产 `/Game/BlueprintScriptTests/BP_P1`，缺失时创建，已有时复用。单独的编辑器进程从磁盘重新加载该资产。在两轮 PIE 中，每轮生成两个 Actor。两者 BeginPlay 次数应为 1 和 1，ProbeInteract 调用后 Speed 应为 103 和 207，ReadCalls 应为 1 和 1。A 首次调用后 B 仍须为 0。缺少反射签名和重复绑定必须被拒绝。退出后核对原生入口、函数标记、字节码和 mixin 清理。

打包验证使用 `/Engine/Maps/Entry` 和专用测试资产，运行无渲染的 Win64 Development 进程。报告位于 `Saved/Automation`，临时打包目录为 `Saved/P1Stage`。测试脚本检查退出码、当前运行的报告时间、用例名及状态。

P1 每个 GameInstance 只绑定一个类。Puerts 修改共享 UClass，两个并存的脚本环境不能同时接管同一类。顺序 PIE 重启已验证。并行多世界、蓝图重编译后的实例重建、模块导入、Shipping 和其他平台留待后续验证。

## 4. 编辑器接入

1. 通过 BlueprintEditor 模块注册 Script 工作流标签页、布局及菜单，关闭编辑器或卸载模块时释放回调。普通、仅数据、接口、宏库、函数库、关卡、动画及 Widget 蓝图分别检查。不能嵌入的模式从资产操作打开同一停靠面板。
2. 工具栏和脚本页显示点分模块名，脚本名称后的 `*` 表示内存脚本有未保存修改，缺失时提供创建按钮。打开或预览不得写入资产。
3. 首版用 Slate 提供脚本编辑、行号、高亮、查找替换、保存、重新加载、外部 IDE 定位及诊断跳转。面板显示脚本路径、脏状态、冲突和最近编译结果。后续接入 TS Language Service 补全、悬浮提示和引用搜索。
4. 工具栏提供加载，脚本页不重复放置加载按钮。普通蓝图打开时保留资产内容，加载把磁盘脚本复制到内存并应用到内存蓝图并标记未保存。保存脚本将内存副本写回磁盘并应用到内存蓝图，不保存蓝图资产。后续补充比较、验证和源码与节点双向定位。
5. 脚本页 Ctrl+S 默认写回 TS 并更新内存蓝图，不保存蓝图资产。显式保存蓝图成功后，在绑定及冲突检查通过时按 AST 局部修改内存和磁盘脚本。自动保存不写脚本。PIE 与打包以蓝图资产为准，不自动导入 TS。

## 5. 双向转换与保护规则

### 5.0 一一对应与确定性重建（目标约束）

蓝图和脚本共享同一份规范化描述。编辑器、离线导入和离线导出必须使用同一套读写与比较规则。固定目标资产路径、引擎及插件版本、项目配置、父类和依赖版本后，转换结果不得取决于历史缓存、已有目标内容、加载顺序或其他脚本是否碰巧存在。

- 对已有手写 TS 按语义比较，保留注释、缩进、数值拼写和成员位置。初次生成按蓝图顺序输出。变量身份使用 UE VarGuid 和包内编辑器元数据，源码不含 GUID、哈希或区域边界。无歧义时按唯一同类型、同值、同编辑权限的变化识别改名。其余情况使用一次性 renameFrom 或拒绝修改。
- 同一脚本应用到已有资产、空工程同路径新建或删除后重建，重新加载后应得到相同的类、成员身份、顺序、接口、组件拓扑、继承差异、函数和行为。省略的覆盖恢复上游默认值，已移除的受管成员不得残留。新身份必须可复现，已有外部引用必须保持有效。比较规范化内容与行为，不要求 UE 包内时间戳等非业务字节一致。
- 完整往返要求蓝图 → TS → 蓝图与原蓝图语义相等，规范 TS → 蓝图 → TS 与原规范 TS 逐字节相等。为恢复无法从反射推导的手写方法、注释和导入，计划在蓝图包内保存仅编辑器使用的源码片段及映射，随资产保存，不进入运行包。反射内容由当前蓝图生成。旧 TS 和 Intermediate 不能作为完整重建的必要输入。
- 无差异不写盘、不标脏。无法无损表达的数据或冲突必须列明，阻止有损重建。当前只验证了局部标量声明，不能据此认定完整往返已通过。
- 验收时在隔离副本移除目标文件和缓存，分别从两端独立重建，跨进程连续往返三轮，对比脚本字节、蓝图规范描述、引用和运行结果，并核对无变化时文件未被重写。

### 5.1 类继承和组件继承

**省略即继承当前层的上游有效值。** 本层只保存自己新增的结构、实现和相对于上游的差异。计算有效值时必须同时回答两个问题：组件是什么类型，哪个 Actor 最初创建了这个组件。组件的挂接父节点只决定空间层级，不提供属性默认值。

#### 类的解析顺序

1. 从 C++ 基类沿直接父类逐级解析到当前类。已绑定父蓝图的脚本先与父资产完成同步和编译，父脚本产生的有效值就是子脚本的默认值。父脚本中省略的字段继续向上解析。未绑定的中间蓝图使用其已编译资产，不能跳过这一层。普通 UObject 也遵循此规则。
2. 脚本的 `extends` 指向直接父类。已绑定父类通过导入父脚本的导出类表示；未绑定蓝图通过资产标识解析生成的 TS 类型；C++ 使用 UE 原生类型。校验它们与 UE 的 ParentClass 一致。更换父类单独预览迁移，不通过修改字符串静默重设父类。
3. 编辑器按依赖顺序解析父类和组件类型，再构造本类模板。父脚本未保存时可计算预览，不能提交依赖它的子类。父资产与脚本有冲突、编译失败、依赖缺失或出现继承循环时停止受影响分支，保留最后成功版本。禁止执行用户 TS 构造函数来求默认值。
4. 本类新变量以 UE 类型初始化值为基准。继承字段以父类同步成功后的类默认对象（CDO）为基准。子类不重复声明父变量、父接口、组件和函数。未覆写的函数沿用父实现，覆写方法按显式父调用执行，运行时避免重复分发。类默认值不采集关卡实例、构造脚本运行结果或 PIE 临时状态。

#### 组件的两个独立维度

| 组件来源 | 比较基准与写入目标 |
|---|---|
| 本层新增 C++ 组件 | 以具体原生组件类的创建模板为基准，本层声明类型、身份和必要挂接，差异写入本层 SCS 节点模板 |
| 本层新增蓝图组件 | 先解析该组件蓝图自身的父类链及脚本，以最终组件生成类的有效创建模板为基准。保存具体蓝图类型引用，不能退化成其 C++ 基类 |
| 父 Actor 的蓝图组件节点，组件类型可为 C++ 或蓝图 | 用原始声明节点在直接父 Actor 类上解析出的有效模板作基准，包含中间各代覆盖。本层只写允许编辑的属性差异，不再创建同名 SCS 节点 |
| C++ Actor 构造函数创建的默认子对象 | 以直接父 Actor 的对应默认子对象为基准，保留构造函数设置与实际子对象类型。通过原生子对象的 UE 编辑路径写本层可编辑值，不能用组件类 CDO 替代或伪造 SCS 节点 |

**组件身份与拓扑。** 蓝图节点以声明资产 ID 和 SCS 节点 GUID 定位，保留原始变量名供 UE 解析。原生子对象以声明类和稳定子对象路径定位。同类多个实例独立保存差异。子类新增场景组件可以挂到继承组件，记录挂接目标身份、Socket 和本地变换差异。非场景组件没有空间挂接。只省略未修改且可自动重建的默认根节点。不得通过省略继承组件来删除、换型、替换根或更改其挂接。尊重 UE 的继承编辑权限和属性限制，不支持的操作保留原资产并提示。

**UE 5.9 实现依据。** 对父蓝图 SCS 节点分别调用 `USCS_Node::GetActualComponentTemplate(ParentBPGC)` 和当前类版本，比较父层与本层。使用 `FComponentKey` 和本层 `UInheritableComponentHandler` 管理继承覆盖。重置单字段时保留同组件其他差异，确认没有其他必要记录后才移除本层模板。原生默认子对象单独处理。禁止写入父模板或其他子类。引擎核对位置为 `Engine/Source/Runtime/Engine/Private/SCS_Node.cpp` 和 `Classes/Engine/InheritableComponentHandler.h`。

#### 示例与传播规则

假设 C++ 组件的 Capacity 为 50，组件蓝图将其改为 80。父 Actor 蓝图添加两个该类型组件，只有 Main 改为 100。子 Actor 只将 Main 改成 0，孙 Actor 不修改。下表各行依次发生。

| 操作 | 父 Main | 子 Main | 孙 Main | 各层 Spare |
|---|---:|---:|---:|---:|
| 首次同步 | 100 | 0 | 0 | 80 |
| 组件蓝图改为 90 | 100 | 0 | 0 | 90 |
| 父脚本 Main 改为 120 | 120 | 0 | 0 | 90 |
| 子脚本删除 Main 的 Capacity 覆盖 | 120 | 120 | 120 | 90 |
| 父脚本也删除该覆盖 | 90 | 90 | 90 | 90 |

拟定子脚本写法如下。覆盖区是编译器静态读取的元数据，不生成 JS 字段。名称由符号表映射至稳定身份。删除最后一个覆盖后省略整个装饰器参数，保留类声明。

```ts
import { BS } from "blueprintscript";
import BP_Parent_Script from "./BP_Parent_Script";

@BS.Blueprint()
@BS.Defaults(BS.Parent(BP_Parent_Script), { Speed: 0 })
@BS.ComponentDefaults(BS.Parent(BP_Parent_Script), "Main", { Capacity: 0 })
export default class BP_Child_Script extends BP_Parent_Script {}
```

**传播与重建。** 同步基准分别保存上次的上游有效值和本层差异。上游变化时先用旧基准辨别本层修改，再把差异应用到新基准。禁止拿尚未刷新的子类旧值与新父值直接比较，否则会产生虚假覆盖。未覆盖字段自动跟随，已有覆盖继续保留。若覆盖恰好等于新默认值，按省略规则清除并提示以后将随父变化。父成员改名沿稳定身份迁移。删除、换型或换父导致覆盖失去目标时保留差异并报告，禁止按同名自动绑定或静默丢弃。

### 5.2 通用同步与保护

- **默认值来源**　普通类遵循 5.1。专用资产由适配器解析相应模板。禁止把当前资产已修改的值当作默认值。无法可靠求得默认值时保留原数据并报告。
- **写出差异**　按 UE 属性类型比较有效值，避免比较格式化字符串。结构体按字段递归省略，容器首版按整体比较。零、false、空容器和空引用只要与基准不同就显式写出。与默认值相同的显式赋值也归一化为省略，后续跟随上游默认值变化。
- **读取省略项**　对已接管且成功解析的范围，从默认状态应用覆盖。删除此前同步的覆盖项要执行 UE 重置或清除继承覆盖，不能保留旧值。首次绑定先导出现有差异。未接管、不支持、解析失败、文件丢失或空文件都不能推断为批量重置。
- **迁移与冲突**　旧版完整生成区先备份并预览精简差异，仅移除插件生成的默认项和反射清单。保留手写内容。记录父类及模板版本，区分上游默认变化与本地修改。双方同时修改同一覆盖项时按并发规则处理。

- **基准**　保存上次成功同步的规范化中间表示、源码及资产摘要。优先复用 UE GUID，补充稳定成员与节点映射。布局、注释框和折叠信息独立于业务语义，允许生成布局数据文件，无需维护第二份脚本。
- **转换**　只修改已接管的成员。先建类型、组件和函数签名，再恢复连接及默认值。区分继承值和显式覆盖。反向写入时按语法树位置局部修改，保留导入、注释、私有成员及外部格式。新绑定已有图时须显式选择导出为 Graph 或保留原图。
- **图语法**　首批支持参数、变量读写、算术、比较、反射函数调用、结构化分支和返回。执行线决定顺序，数据线决定表达式，保持副作用次数。宏、异步、任意跳转及第三方节点先保留原图并报告具体节点，后续增加专用规则。
- **并发**　比较上次基准、当前脚本、当前资产。单边变化直接生成补丁，双边独立变化合并后预览，同一成员冲突显式选择。基准缺失时先比较，不能按时间戳覆盖。文件监听和编译回调按同步批次去重。
- **失败恢复**　在临时副本校验，应用前复查摘要。使用 UE 事务和文件备份，编译或写入失败恢复已修改侧，保留用户草稿。源文件与资产均保存成功后更新基准。重启时检测未完成的同步。
- **资产生命周期**　普通新建遵循自动生成设置。复制、移动和改名只处理当前配置下存在的源脚本。目标已存在时保留两份文件并提示。删除蓝图保留脚本。

## 6. 实施顺序与验收

各步骤按依赖推进。P1 与 P2 可独立验证，优先排查运行时兼容性。每一步须能单独复测。

| 步骤 | 依赖 | 交付与通过条件 |
| --- | --- | --- |
| P0 插件骨架 | UE 5.9 工程基线 | 双模块分别通过 Win64 Editor 和 Game 构建。普通 Actor 蓝图能打开 Script 页，关闭重开不重复注册 |
| P1 运行时探针 | P0 | 固定可构建的后端版本。在已有 Actor 蓝图验证 BeginPlay、接口、反射属性及新增函数分发。PIE 两实例各执行一次，结束后无残留绑定。尽早用打包样例复测 |
| P2 编辑与绑定 | P0 | 固定路径、可选创建、根目录与后缀切换、编辑、保存、重开、外部修改检测。验证复制隔离、移动改名、冲突保护，无脚本蓝图不强制创建 |
| P3 单文件编译 | P1、P2 | 示例同源生成资产描述和 JS。类型错误定位到行列，组件和 Speed 没有 JS 副本。普通 TS 方法不生成图 |
| P4 Actor 往返 | P3 | 空 Actor 无默认清单。生成组件、属性、接口并编译。Details 将 Speed 改为 200 仅写对应值，重置后保留声明。验证父类 100、子类覆盖 0、删除覆盖后跟随父类。验证组件单字段重置、空容器覆盖、旧脚本迁移。由精简脚本重建后有效值一致，连续同步三轮无新增差异，冲突和编译失败不丢数据 |
| P5 脚本运行 | P4 | UE 调两次 Interact，蓝图调用 GetCount 返回 2，另一实例返回 0。重编译、销毁、重复 PIE 后无重复回调。正式运行测试不能依赖编辑器 |
| P6 可视化函数 | P5 | 仅 Distance 和 ResetSpeed 生成业务节点。Speed 为 200 时 Distance(2) 返回 400。编辑图并反向生成 TS，重建后结果一致。ResetSpeed 只执行一次 |
| P7 编辑器完善 | P4、P6 | 验证双向定位、撤销、外部冲突、模式切换、批量校验及错误恢复。逐类记录嵌入页、独立面板和转换覆盖情况 |
| P8 专用适配器 | P4，涉及图时依赖 P6 | 按下表逐类实现，各自通过原生编译、往返和行为测试，不以打开面板代替转换验收 |
| P9 发布验证 | P5、P6、P7，按发布范围纳入 P8 | 在空白工程安装插件，从源码重建受支持资产。Win64 打包后脱离开发目录运行，确认脚本可加载、引用有效、无编辑器依赖 |

**交付节点**　P5 提供单文件脚本运行版。P6 完成 Actor 可视化函数双向转换。P9 验证可迁移与发布。P8 各适配器独立声明覆盖范围。

### P4 继承专项验收

使用 C++ Actor → 父蓝图 → 子蓝图 → 孙蓝图及独立兄弟类，另测普通 UObject 和未绑定的中间父类。覆盖原生默认子对象、蓝图添加的原生组件、蓝图组件及同类双实例。逐行验证 5.1 示例，另测子组件挂接到继承节点、禁止继承编辑、只重置一个字段、父节点改名和删除、父编译失败、换父冲突及兄弟类隔离。保存后重启编辑器，再由脚本按依赖顺序重建，比较类默认值、组件身份、挂接、模板差异及实例初始值。连续同步三轮不得产生冗余声明或覆盖。

## 7. 专用资产扩展

复用脚本面板、类型解析、同步和验证流程。各适配器独立实现读取、校验、应用及编译，使用各自的原生数据结构。

| 顺序 | 资产 | 首轮范围与验收 |
| --- | --- | --- |
| 1 | Blackboard、Behavior Tree | 键类型、组合节点、Task、Decorator、Service。往返后比对执行顺序、黑板值及中断行为 |
| 2 | StateTree | Schema、层级状态、条件、任务、转移和属性绑定。原生编译后回放相同事件，比对状态路径与绑定值 |
| 3 | Widget Blueprint | 控件树、Slot、样式和事件。修改布局后回写，比较控件层级，点击只触发一次 TS 回调 |
| 4 | Animation Blueprint | 骨架、基础姿势节点、状态机、过渡条件及属性访问。对比采样姿势和切换时刻，工作线程不直接进入 JS |
| 5 | 其他蓝图和图资产 | 专项验证关卡绑定、宏库和函数库。Control Rig、材质、PCG、Niagara、MetaSound、EQS、Sequencer 按项目需求立项，分别准备原生样例和行为判据 |

## 8. 验收记录要求

自动化测试按解析、资产往返、运行分发、编辑器交互和打包分组。报告实际发现、执行、成功、失败和跳过数量，零用例不能通过。每组至少包含一个失败保护样例。对比规范化语义和实际行为，保留编译诊断及失败样例。标签页可见性、输入体验、节点布局与调试体验另做有渲染界面的人工验收。
