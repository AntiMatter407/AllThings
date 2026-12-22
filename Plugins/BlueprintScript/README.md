# BlueprintScript 的普通 Actor 和 Object 蓝图同步

## 依赖总览

| 范围 | 模块或工具 | 用途与安装方式 |
|---|---|---|
| UE Runtime | Core、CoreUObject、Engine、Projects、Puerts 928e7056 的 ScriptEnv 与 PapiQuickjs | 运行时脚本环境和 QuickJS。BlueprintScript 插件声明依赖 Puerts，项目启用 BlueprintScript 时由 UE 解析插件依赖。 |
| UE Editor | Core、CoreUObject、Engine、Slate、SlateCore、UnrealEd、Kismet、BlueprintGraph、BlueprintScriptRuntime、AssetRegistry、DeveloperSettings、InputCore、Json、UMG、RenderCore、Projects | 蓝图同步、编辑器界面、反射和离线命令。由 Editor 模块 Build.cs 声明。 |
| TS 结构工具 | Node.js 18 或更新版本、npm 9 或更新版本、TypeScript 5.9.3 | Node.js 需在启动 Unreal Editor 的进程 PATH 中。TypeScript 5.9.3 包本体由 Git 同步到本工具目录的 `node_modules`。 |
| Node 内置模块 | `node:fs`、`node:path`、`node:crypto`、`node:test` | 文件读写、路径、哈希和自动化测试，不需要额外 npm 包。 |

Node 与 TypeScript 用于单文件编译、变量和组件结构同步、离线 TS 导入预检。它们属于编辑和开发工具依赖，游戏运行时不加载 Node 或 npm 包。仓库只跟踪 BlueprintScript 所需的 TypeScript 5.9.3 包本体，其它 npm 安装产物和缓存仍保持忽略。新检出后确认 Node 已安装并在 PATH 中，运行依赖检查：

```powershell
Set-Location Plugins/BlueprintScript/Tools/TypeScript
npm run check
```

如需按锁文件重新安装依赖，可运行 `npm ci --ignore-scripts`。编辑器的结构同步会在调用 Node 前检查 TypeScript 文件是否存在。Node 不在 PATH 时，请先更新 PATH 并重新启动 Unreal Editor。

## P3 单文件编译

类设置使用可选的 `@BS.ClassSettings`。父类由 `extends` 和相对导入确定，接口由 `implements` 确定。资产路径不能从原生类名推导时，导出器会补充 `parentPath` 或 `interfacePaths`。

```ts
@BS.Blueprint()
@BS.ClassSettings({
    description: "巡逻单位", category: "AI", displayName: "巡逻兵",
    namespace: "Game.AI", hideCategories: ["Physics"],
    abstract: true, runOnDrag: false, runInSequencer: true
})
export default class BP_Patrol_Script extends UE.Actor {}
```

还可设置 `constant` 和 `deprecated`。省略设置会恢复 UE 默认值。旧脚本首次迁移应先从蓝图预览导出，再用 `-Apply` 生成备份并补全设置，以免直接导入清空已有设置。

编译草稿时从 `Tools/TypeScript/ue.d.ts` 读取项目类型声明，缺少时使用有限的 `sample-ue.d.ts`。声明文件没有覆盖的类型可能报错。编辑类默认值与逻辑写入的权限独立，例如 `InitialLifeSpan` 允许配置默认值，逻辑里只读。保存脚本不触发编译或导入。

在项目根目录执行以下命令。TypeScript 5.9.3 已随仓库同步。需要按锁文件重装时先执行 `npm ci --ignore-scripts`。

```powershell
Set-Location Plugins/BlueprintScript/Tools/TypeScript
node --test ../../../../Tests/BlueprintScript/compiler.test.cjs
node compiler.cjs ../../../../Scripts/BlueprintScriptTests/BP_P1_Script.ts
```

第二个参数可传项目 UE 类型声明文件，替换内置的最小示例声明。按方案使用名为 BS 的导入，接口装饰器参数使用有值声明的接口类。编译器只发射入口文件，依赖模块需另行编译。成功后打印 Intermediate/BlueprintScript 下的缓存目录，包含 .asset.json、.bindings.json、CommonJS .js 和 .js.map。失败返回非零状态，诊断失败时旧缓存仍在，调用方须检查退出码。此命令不写蓝图，也不会触发 PIE。

## 脚本示例

在 UE 内容浏览器的 `BlueprintScriptExamples` 文件夹打开这对父子蓝图，再切到 **Script** 页查看各自绑定的脚本。

| 蓝图 | 脚本示例 |
|---|---|
| [BP_ActorFeatureShowcase](../../Content/BlueprintScriptExamples/BP_ActorFeatureShowcase.uasset) | `DistanceForSteps` 根据移动开关、速度和步数返回距离。`SetMeshHidden` 操作 `Mesh` 组件。`ReceiveBeginPlay` 调用父实现后触发 `OnProbeReset`，将 `interactionCount` 清零。接口图 `ProbeInteract` 将输入 `Delta` 累加到该属性并返回结果。`interactWith` 演示从 TS 调用接口。[父脚本](../../Scripts/BlueprintScriptExamples/BP_ActorFeatureShowcase_Script.ts) |
| [BP_ActorFeatureChild](../../Content/BlueprintScriptExamples/BP_ActorFeatureChild.uasset) | 覆盖 C++ 的 `InitialLifeSpan`、父蓝图的 `Speed` 和继承组件的默认值。`ChildAnchor` 挂到父蓝图的 `Root`，`previewStep` 引用本类组件、继承组件、变量和父类函数。子事件 `OnProbeReset` 调用父实现后执行 `ProbeInteract(1)`，子接口图将调用交给父实现。[子脚本](../../Scripts/BlueprintScriptExamples/BP_ActorFeatureChild_Script.ts) |

父脚本的 `ClampMovementSteps` 演示 `if/else` 和 UE 函数库调用，`CallProbe` 演示带类型的接口接收者。`PreviewMovement` 用 `switch` 选择执行路径，用 `BS.select` 选择数据，再调用 `OnPreviewVisibility` 事件。`PreviewSteps` 展示三出口 `BS.sequence`、空分支、包含上界的 for 循环 和 Completed 路径。子脚本的 `ClampMovementSteps` 用 `super.ClampMovementSteps(steps)` 调用父图。

从项目根目录执行以下命令可以编译这两个脚本。

```powershell
Set-Location Plugins/BlueprintScript/Tools/TypeScript
foreach ($script in Get-ChildItem ../../../../Scripts/BlueprintScriptExamples -Filter '*_Script.ts') {
    node compiler.cjs $script.FullName
    if ($LASTEXITCODE -ne 0) { throw "Compile failed for $($script.Name)" }
}
```

父子样例的原生函数、接口、事件和构造逻辑可以由 TS 重建。普通函数使用可读方法，共享执行段用页内箭头函数，数据输出用 const 复用。UE 对普通 TS 方法由脚本实例执行，P5 的网络测试由插件自动加载，P1 探针继续使用显式绑定。[ActorProbe.js](../../Tests/BlueprintScript/P1/ActorProbe.js)

## 蓝图编辑

打开、运行和打包均以蓝图资产为准。脚本面板显示磁盘脚本的内存副本，打开资产时不自动应用脚本。脚本名称后的 `*` 表示内存副本有未保存修改。工具栏的加载会重新读取磁盘脚本到内存并应用到内存蓝图；保存脚本只写回 TS，编译仅检查当前草稿；保存蓝图会以当前蓝图状态局部更新对应的反射声明。

项目设置 → Plugins → BlueprintScript 使用 `ScriptRoot`、`ScriptSuffix` 和 `bAutoCreateScripts`。本项目根目录为 `Scripts`，后缀填 `Script`，分隔符由插件添加。`/Game/Character/BP_Pawn` 只查找 `Scripts/Character/BP_Pawn_Script.ts`，界面显示 `Character.BP_Pawn_Script`。

关闭自动生成后，仍可在工具栏或脚本页按需创建。改根目录或后缀后按新配置查找，切回来即可恢复。复制有脚本的蓝图会复制脚本，无脚本的副本仍可独立使用。移动或改名时已有目标文件不覆盖。删除蓝图保留脚本。

## 离线导出（磁盘蓝图 → TS）

编译 AllThingsEditor 后，在项目根目录运行。默认仅预览，追加 `-Apply` 会先预检再写入。可用 `-EngineRoot` 指定引擎目录。

```powershell
.\Tools\ExportBlueprintScript.ps1 -Asset /Game/BlueprintScriptTests/BP_P1
.\Tools\ExportBlueprintScript.ps1 -Asset .\Content\BlueprintScriptTests\BP_P1.uasset -Apply
.\Tools\ExportBlueprintScript.ps1 -Directory /Game/BlueprintScriptTests
.\Tools\ExportBlueprintScript.ps1 -Directory .\Content\BlueprintScriptTests -CreateMissing -Apply
```

单个目标允许创建缺失脚本。目录递归处理普通蓝图，默认只更新已有脚本，`-CreateMissing` 才补建。按当前根目录和后缀定位。按 AST 定位手写声明，无法安全匹配时报告冲突。导出使用可读方法或方法内的节点连接，图面坐标、注释框和断点留在蓝图资产中。

已有文件变更前备份至 `Saved/BlueprintScript/Backups/<批次>/`。批量写入逐个完成，失败时已写文件不会自动回滚。导出不会保存蓝图，也不会读取编辑器未保存的修改。

## 离线导入（TS → 磁盘蓝图）

先编译 AllThingsEditor，再关闭目标工程编辑器。在工程根目录的 PowerShell 中运行以下命令。省略 `-Apply` 只预览。可通过 `-EngineRoot` 指定 UE 安装目录。

```powershell
.\Tools\ApplyBlueprintScript.ps1 -Script .\Scripts\BlueprintScriptTests\BP_P1_Script.ts
.\Tools\ApplyBlueprintScript.ps1 -Script .\Scripts\BlueprintScriptTests\BP_P1_Script.ts -Apply
.\Tools\ApplyBlueprintScript.ps1 -Directory .\Scripts\Character -Apply
.\Tools\ApplyBlueprintScript.ps1 -Directory .\Scripts\Character -CreateMissing -Apply
.\Tools\ApplyBlueprintScript.ps1 -Asset /Game/BlueprintScriptTests/BP_P1 -Apply
```

单文件或单个 `-Asset` 目标默认允许补建，目录需显式添加 `-CreateMissing` 才允许创建蓝图，否则遇到缺失目标时停止。该选项也会更新已有目标。没有 `-Apply` 只预览，日志中 CREATE 表示计划创建，CREATED 表示已写盘。

按项目根目录和后缀反推包名。例如 `Scripts/Character/BP_Pawn_Script.ts` 对应 `/Game/Character/BP_Pawn`，文件路径决定资产名。目录递归扫描 .ts，忽略 .d.ts。补建模式跳过不符合绑定规则的辅助文件。需要 Node.js 与插件 TypeScript 依赖。

创建支持普通蓝图、已加载的原生父类和接口、相对默认导入的父脚本、本地组件、标量字段与覆盖，以及 `@BS.Function()` 函数图签名。父脚本必须已绑定现存蓝图，或与子脚本在同一批次。组件按挂接依赖排序，组件蓝图类型需先编译。类、组件及成员准备完成后，插件从方法体和事件页恢复原生图。缺少原始脚本和源码快照时，可从蓝图导出反射数据和受支持的图；手写代码及注释依赖原脚本或源码快照。

写入前使用独立 UnrealEditor-Cmd 进程预检，再按父类优先的顺序保存。原资产备份在 Saved/BlueprintScript/Backups。写入阶段中途失败不会撤销已保存的资产。

## 编辑器内操作

- **保存脚本** 只写回 TS 文件，允许保存有错误的源码。需要应用到内存蓝图时使用加载。
- **编译** 检查当前草稿的语法和蓝图转换，在副本上试编译，不保存文件。
- **加载** 工具栏的加载从磁盘读取脚本到内存副本，并将受支持的属性应用到当前蓝图；丢弃未保存的脚本修改前会提示确认。脚本窗口不重复放置加载按钮。
- **保存蓝图** 保存蓝图后局部修改内存和磁盘脚本中的对应声明，保留手写代码。自动保存和烹饪不触发写回。若脚本内存副本有未保存修改或磁盘已变化，会保留脚本并提示冲突。

脚本使用一个 `@BS.Blueprint()` 类，按 `@BS.Property()` 定位本地变量，允许变量与方法交错。无需生成区域标记、GUID 或摘要。

源码视图默认展开一级。点击行号旁的箭头可展开方法体。工具栏的单个按钮在当前存在折叠代码时显示“全展开”，全部展开后显示“全折叠”。折叠保留原始行号，保存时写入完整源码。要替换跨越折叠标记的文本，请先展开相关代码块。

勾选“仅脚本内容”可筛选本文件声明的反射方法。Ctrl+F 聚焦搜索框，↑ 和 ↓ 循环切换结果，也可使用 Shift+F3 和 F3。源码视图搜索隐藏行时自动展开命中的代码块。生成的组件声明按蓝图组件树从父到子排列，变量按蓝图声明顺序排列，省略继承清单和默认值。

本类变量取类型默认值时只保留声明，例如 `@BS.Property() Speed!: BS.int32;`。继承覆盖也直接声明在类体里。如果父类的 `Speed` 为 160，子类设为 0，则写 `override Speed: BS.float = 0;`。继承组件的覆盖放在对应组件成员的对象表中。相对位置、旋转和缩放分别分组，每个变化轴各占一行。[完整覆盖示例](../../Scripts/BlueprintScriptExamples/BP_ActorFeatureChild_Script.ts)

组件表可记录静态网格等持久资产引用和可编辑的结构体模板。组件原本拥有一层固定默认子对象时，可通过对应属性名修改其字段，例如 `Settings: { Threshold: 42 }`。动态实例化子对象增删、换型和多层引用恢复仍待实现。父组件改名、换型或删除时，若引用蓝图尚未加载，转换会报告相关资产并取消改动。

Actor 和组件的 Tick 设置以及 Actor 的移动复制量化按字段继承。枚举使用 UE 名称，例如 `override PrimaryActorTick = { TickInterval: 0.25, TickGroup: "TG_PostPhysics" };`。组件碰撞设置在该组件表的 `BodyInstance` 中。命名预设只写 `{ Profile: "BlockAllDynamic" }`。自定义碰撞同时声明模式和对象通道，例如 `{ Profile: "Custom", Enabled: "QueryOnly", ObjectType: "ECC_Pawn", Responses: { ECC_Visibility: "ECR_Ignore" } }`。未列出的响应使用项目默认响应。删除整个 `BodyInstance` 条目会恢复父类或组件原生默认碰撞设置。

一般结构体、枚举和硬引用变量用 UE 对象路径声明类型。结构体默认值使用 UE 原生属性文本，枚举使用枚举项名，硬引用使用持久资产或类路径。硬对象须匹配声明类型，硬类须继承声明的基类。空引用可省略初值或写 `null`。

蓝图自定义结构体也可用对象字面量填写字段，例如 `{ Enabled: true }`，其中键是编辑器中的字段名。蓝图自定义枚举使用显示项名。重命名字段或枚举项后，对应脚本也需要更新。

变量的 `readOnly` 对应蓝图只读，`private` 对应蓝图的 Private 设置。普通复制使用 `replicated: true`，通知复制使用 `repNotify: "OnRep_Value"`，回调通过蓝图函数或 `@BS.Function()` 声明。支持可选的 `replicationCondition: "COND_OwnerOnly"`。分类排列使用 `@BS.ClassSettings({ categoryOrder: ["Network", "Other"] })`。

```ts
@BS.Property() Bounds: BS.Struct<"/Script/CoreUObject.Box"> = "(Min=(X=1,Y=2,Z=3),Max=(X=4,Y=5,Z=6),IsValid=1)";
@BS.Property() Dormancy: BS.Enum<"/Script/Engine.ENetDormancy"> = "DORM_Initial";
@BS.Property() Icon!: BS.Object<"/Script/Engine.Texture">;
@BS.Property() PawnType: BS.Class<"/Script/Engine.Actor"> = "/Script/Engine.Pawn";
```

先编译并保存父蓝图，再加载子类。父脚本导入以绑定路径为准，继承值来自已编译父类。旧脚本的集中 `overrides` 仍可加载，同一文件迁移时将该块中的值移到对应成员声明。

父蓝图添加的组件允许子类编辑时，可在子脚本中写 `override Mesh = { bHiddenInGame: true };`。保存脚本后，插件为子类创建独立模板。删除单个覆盖项会恢复对应的继承值，删除覆盖成员会恢复该成员的全部继承值。

首次生成使用 Tab 缩进。已有脚本允许手写排版。同值的 `0.30` 和 `0.3` 不触发格式化。

## 本类变量的双向修改

结构编辑需要 PATH 中的 Node.js 和仓库同步的 TypeScript 5.9.3 包。直接在类内声明字段即可。

```ts
	@BS.Property()
	Count: BS.float = 0.3;
```

UE 的 VarGuid 和上次名称映射只在蓝图内部使用。反向导出会移除旧版标记和 id。迁移旧文件前先预览，避免以错误方向覆盖尚未同步的编辑。

- 简单改名时，同一批只有一个消失和一个新增变量，且类型、初值、编辑权限相同即可推断。多个候选或同时换型时写 `@BS.Property({ renameFrom: "Count" })`，下一次成功反向同步会移除提示。
- 换型同时调整字面量。支持 `BS.int32`、`BS.float`、`number`（double）、`boolean` 以及下文列出的复杂属性。省略初值恢复类型默认值。
- 删除整组装饰器和声明可删除变量。删除需要插件已有该变量的同步记录。检测到当前蓝图或已加载子蓝图的变量引用时，拒绝删除和换型。未扫描所有外部资产引用。
- 蓝图侧增删、改名和换型后保存蓝图，或离线导出，TS 按本类变量顺序更新。蓝图改名时同步修改本类直接的 `this.Count` 访问。动态属性、解构和其他文件的引用需另行检查。

结构修改与继承覆盖变更分次同步。变量改名暂不支持仅大小写改名或同批交换两个变量名。

## P4 蓝图函数图

用 `@BS.Function({ category: "Movement" })` 声明函数图。插件根据签名建立引脚，并把可读方法体转换成原生图。脚本可新增、删除和改名已托管的函数图。改名时可以在装饰器上填写 `renameFrom: "旧名"`。脚本自有方法使用 `@BS.Method()`，保留在 JS，由 TS 实例调用。 [函数示例](../../Scripts/BlueprintScriptExamples/BP_ActorFeatureShowcase_Script.ts)

普通函数、覆写和接口实现优先导成可读方法。共享执行段用页内箭头函数，数据输出用 const 复用。事件图、构造脚本和宏分别由 `@BS.EventGraph`、`@BS.Construction`、`@BS.Macro` 声明。无法完整表达的图会报告所在图及节点。[父样例脚本](../../Scripts/BlueprintScriptExamples/BP_ActorFeatureShowcase_Script.ts)

可读方法用 TypeScript 的 `this` 访问当前实例，如 `this.Mesh.SetHiddenInGame(hidden)`。普通函数用 `@BS.Function()` 确定原生图归属。事件页通过 BS.events、BS.overrides 和 BS.implementsEvents 收集入口。

## P4 组件双向编辑

本类创建的组件用字段声明，脚本只记录本层新增的节点。可在脚本或蓝图中增删、改名、换型和修改挂接。示例中的 Pivot 是本类根节点。

```ts
@BS.RootComponent()
Pivot!: UE.SceneComponent;

@BS.Component({ attachTo: "Pivot" })
Mesh!: UE.StaticMeshComponent;

@BS.Component()
Handle = BS.component(UE.SceneComponent, { attachTo: this.Mesh, socket: "Grip" });
```

- **新增与删除**　场景组件指定一个本类根或挂接目标。非场景组件用 `@BS.Component()`，无需挂接。删除声明前先处理其子节点和引用。脚本与蓝图的先后书写顺序可以不同，组件不能形成环。
- **改名**　单个同类型节点改名可自动识别。多处变化或改名同时换型时在目标装饰器上加 `renameFrom: "旧名"`。同步使用蓝图内部 GUID，脚本不保存 ID。反向写回时更新本类直接的 `this` 引用和 `AttachTo`，保留其余源码。
- **换型**　修改字段类型或 BS.component 的第一个参数。换型保留节点身份和共同基类的可编辑非默认属性，例如相对位置。原类型独有的字段不迁移，换型前请备份。蓝图定义的组件还需在表中为 `Type: UE.BP_Grip_C` 提供 `ClassPath: "/Game/Parts/BP_Grip.BP_Grip_C"`。类型需已存在，独立 TS 编译需有项目类型声明。
- **继承**　C++ 默认子对象使用实际子对象名，父蓝图节点使用变量名。子类通过 `AttachTo: this.组件名` 将新增组件挂到祖先组件。继承组件使用 `override` 对象表记录本层可编辑属性。组件结构的改动在其声明类进行。
- **边界**　脚本的变量结构与组件结构分次修改。引用保护覆盖当前蓝图和已加载子蓝图，离线修改父组件请把依赖脚本放在同一批次。未加载资产、动态引用和跨文件手写代码不自动重构。组件变换等属性仍按现有属性转换范围处理，元数据和任意复杂类型不能从零重建。

## Actor 成员与组件表

以下类成员示例假定父类已有 Speed 和 Mesh。新旧组件写法分文件使用，旧脚本仍可读取。

```ts
@BS.Property() override Speed: BS.float = 0;
@BS.Component() override Mesh = { RelativeLocation: { Z: -90 } };
@BS.Property() Health: BS.int32 = 100;
@BS.Component() Sensor = {
    Type: UE.BoxComponent,
    AttachTo: this.Mesh,
    Socket: "Grip",
    RelativeLocation: { X: 12 }
};
@BS.Field() protected hits = 0;
@BS.Method() protected countHit(): void { this.hits++; }
@BS.Method() attack(): void { this.countHit(); }
```

根组件用 `@BS.RootComponent()` 和 `Type`。蓝图组件可加 `ClassPath` 指定生成类路径。脚本专有 `@BS.Field()` 和 `@BS.Method()` 保留在 JS，组件表用于资产配置。覆写方法使用 `override`，本地分发见下文。

## 复杂属性和继承

父蓝图可以声明以下属性。

```ts
@BS.Property() OffsetValue: BS.Vector = { X: 10, Y: 25 };
@BS.Property() Scores: BS.int32[] = [1, 2];
@BS.Property() KeysValue: BS.Set<string> = ["a", "b"];
@BS.Property() TableValue: BS.Map<BS.int32> = { left: 3 };
@BS.Property() IconValue: BS.SoftObject = "/Engine/EngineResources/DefaultTexture.DefaultTexture";
```

子蓝图只写覆盖。下面的 X 固定为零，Y 和 Z 跟随父类。删除 Scores 后重新继承父数组。孙类按子类的有效值计算差异。

```ts
@BS.Blueprint()
export default class BP_Child_Script extends BSParent {
    @BS.Property() override OffsetValue: BS.Vector = { X: 0 };

    @BS.Property() override Scores: BS.int32[] = [];

    @BS.Property() override TableValue: BS.Map<BS.int32> = {};

    @BS.Property() override IconValue: BS.SoftObject = null;
}
```

支持 `string`、`BS.Name`、`BS.SoftObject`（UObject 软引用）、`BS.Vector`、`BS.Rotator`、`BS.LinearColor`。结构体逐字段比较。单层数组和字符串键 Map 支持上述类型与基础标量。Set 支持 string、BS.Name、BS.int32，使用无重复项的数组表示。容器整体替换。自定义结构体、嵌套容器、强对象引用和任意枚举未接入。

脚本导入时按父类优先更新已加载的派生蓝图。离线批量更新请将相关父子脚本放入同一输入目录，单文件操作只保存指定资产。旧脚本仍有对应 Unsupported 注释时请先从蓝图导出，防止旧脚本误删新支持的字段。

## P4 隔离重建测试

编译 AllThingsEditor 并安装插件的 TypeScript 依赖后，在项目根目录运行 `powershell -NoProfile -ExecutionPolicy Bypass -File Tools/TestBlueprintRoundTrip.ps1`。可用 `-Engine` 指定 UE 安装目录。测试在 Saved/RoundTrip 创建隔离工程，保留日志和样本。每次转换启动独立进程，三轮使用实际写入模式，核对目标文件字节和写入时间。

新建或导入反射变化的蓝图在包内编辑器元数据中保存一份 TS 源码，包含手写实现与注释。恢复缺失脚本时按当前蓝图重新匹配声明。已有记录的蓝图也会保存仅源码变化。无记录的旧资产在无差异导入时保持原样，缺失脚本时只能恢复可反射的声明与占位函数。旧单行 overrides 会展开，混合换行会统一。测试覆盖当前多行格式，未验证任意业务图或运行时等价性。

## 本地覆写和调用

TypeScript override 表示继承关系。继承的属性与组件分别标注 @BS.Property() 和 @BS.Component()。蓝图函数覆写使用 @BS.Function() override，接口实现使用 @BS.Implement，事件入口保留在 @BS.EventGraph 中。

### 支持的蓝图类型

编辑器脚本页、自动创建脚本及导入导出支持普通 Actor 蓝图、独立 ActorComponent 和 SceneComponent 蓝图，以及直接继承 UObject 的普通蓝图和它的蓝图后代。专用蓝图资产和有独立框架的 UObject 原生子类暂缓开放，包括 Widget、动画蓝图、行为树节点、StateTree 和 DataAsset。蓝图内使用现有接口和函数库仍按各自的转换能力处理。

### C++ 类开关

在支持范围内，可以用 `UCLASS(Blueprintable, meta = (BlueprintScript = "Disabled"))` 关闭该类及其蓝图后代的 BlueprintScript 功能。C++ 子类可用 `meta = (BlueprintScript = "Enabled")` 重新开放。插件从最近的原生类开始查找标记。继承链没有标记时使用默认类型规则。值须写成 Enabled 或 Disabled，其他值会记录警告并关闭该分支。专用资产依旧受类型筛选约束。这个开关在含有 UE 类元数据的构建中生效，打包后的策略持久化待接入打包流程。

### PIE 自动绑定

把项目蓝图 Actor 放进关卡或通过 SpawnActor 创建即可。当前 PIE 自动绑定由 Actor 生命周期触发。插件按配置的 ScriptRoot 和 ScriptSuffix 查找已保存脚本。默认情况下，/Game/Folder/BP_Name 对应 Scripts/Folder/BP_Name_Script.ts。脚本中使用 @BS.Method() override 覆写反射入口。普通本地方法只在脚本实例内调用。

首次遇到该类时编辑器同步调用 Node 编译。插件在世界开始运行前检查关卡内的 Actor，在动态 Actor 初始化前检查其类。自动绑定的 TS 类共享 Puerts QuickJS 环境。Puerts 通过 CommonJS require 加载编译产物、缓存模块，通过 blueprint.mixin 和 blueprint.unmixin 安装与恢复类覆写。BlueprintScript 负责查找资产、筛选反射入口和隔离实例字段。模块全局状态由该环境共享，实例状态请使用 @BS.Field()。旧版显式 JS 入口保留独立环境。同进程 PIE 的多个游戏实例共享同一类的绑定，最后一个使用者退出后恢复原函数。保存脚本后重新开始 PIE 即可加载修改。输出日志搜索 BlueprintScript: bound 和 Puerts。打包运行需要另行提供预编译产物。

一个蓝图对应一个默认导出类。每个继承入口只选一种实现。蓝图事件在 @BS.EventGraph() 中用 BS.overrides 声明，脚本事件直接在类中用 @BS.Method() override 声明。同一入口重复声明会报错。参考 [DispatchProbe.ts](../../Tests/BlueprintScript/P1/DispatchProbe.ts)。本地分发优先使用脚本实现，未接管的函数、事件和接口沿用 UE 实现。脚本自有方法无须注册 UFunction。

宿主向 UBlueprintScriptSubsystem::BindCompiled 传入蓝图生成类和 compiler.cjs 输出的 .bindings.json 路径。编译器沿相对路径的默认导入收集父蓝图脚本，存在父模块时生成 .runtime.js，并由绑定入口加载。脚本层的 super 不能直接调用被接管的原始图体。

### 脚本成员和变量覆写

@BS.Field() 保存每个脚本实例的状态，@BS.Method() 定义脚本方法。父类字段可用 protected 或 public，子类用 @BS.Field() override 和初始化表达式覆盖，支持零值与数组。脚本方法用 @BS.Method() override 调用 super 时，沿 TS 原型链执行父脚本。纯脚本成员不会创建 UE 反射入口。覆盖 UE 默认值请使用 @BS.Property() override 或 @BS.Component() override。

没有 extends 的普通 TS 默认导出类不需要 @BS.Blueprint()。它可以用 new 创建，独立编译和执行，不生成 UE 资产。脚本继承示例见 [父脚本](../../Tests/BlueprintScript/P1/DispatchBase.ts) 和 [子脚本](../../Tests/BlueprintScript/P1/DispatchProbe.ts)。事件图仍使用 BS.overrides，脚本入口与事件图不能在同一个类里重复声明。

项目自动化测试与探针见 [AllThings 测试说明](../../Tests/BlueprintScript/README.md)。
