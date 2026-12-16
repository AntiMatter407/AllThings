# ScriptBlueprint 的普通 Actor 和 Object 蓝图同步

## P3 单文件编译

在项目根目录执行以下命令。首次安装或锁文件变更后执行 npm ci。

```powershell
Set-Location Plugins/ScriptBlueprint/Tools/TypeScript
npm ci --ignore-scripts
npm test
node compiler.cjs ../../../../Scripts/ScriptBlueprintTests/BP_P1_Script.ts
```

第二个参数可传项目 UE 类型声明文件，替换内置的最小示例声明。按方案使用名为 SB 的导入，接口装饰器参数使用有值声明的接口类。编译器只发射入口文件，依赖模块需另行编译。成功后打印 Intermediate/ScriptBlueprint 下的缓存目录，包含 .asset.json、.bindings.json、CommonJS .js 和 .js.map。失败返回非零状态，诊断失败时旧缓存仍在，调用方须检查退出码。此命令不写蓝图，也不会触发 PIE。

## 蓝图编辑

打开、运行和打包均以蓝图资产为准。脚本是可选的编辑输入。打开资产时只检查脚本是否与资产匹配，不应用脚本。打开时已有差异的脚本不会在保存蓝图时自动覆盖。

项目设置 → Plugins → ScriptBlueprint 使用 `ScriptRoot`、`ScriptSuffix` 和 `bAutoCreateScripts`。本项目根目录为 `Scripts`，后缀填 `Script`，分隔符由插件添加。`/Game/Character/BP_Pawn` 只查找 `Scripts/Character/BP_Pawn_Script.ts`，界面显示 `Character.BP_Pawn_Script`。

关闭自动生成后，仍可在工具栏或脚本页按需创建。改根目录或后缀后按新配置查找，切回来即可恢复。复制有脚本的蓝图会复制脚本，无脚本的副本仍可独立使用。移动或改名时已有目标文件不覆盖。删除蓝图保留脚本。

## 离线导入

先编译 AllThingsEditor，再关闭目标工程编辑器。在工程根目录的 PowerShell 中运行以下命令。省略 `-Apply` 只预览。可通过 `-EngineRoot` 指定 UE 安装目录。

```powershell
.\Tools\ApplyBlueprintScript.ps1 -Script .\Scripts\ScriptBlueprintTests\BP_P1_Script.ts
.\Tools\ApplyBlueprintScript.ps1 -Script .\Scripts\ScriptBlueprintTests\BP_P1_Script.ts -Apply
.\Tools\ApplyBlueprintScript.ps1 -Directory .\Scripts\Character -Apply
.\Tools\ApplyBlueprintScript.ps1 -Asset /Game/ScriptBlueprintTests/BP_P1 -Apply
```

工具使用 UnrealEditor-Cmd，无需打开图形界面。文件和目录模式按当前配置匹配 /Game 蓝图，目录递归扫描 .ts，忽略 .d.ts。遇到无绑定、重复绑定或不支持的蓝图会停止。目录请指向只包含已绑定脚本的目录。脚本模式先在独立进程预检，再按父类优先的顺序逐个保存。原资产备份在 Saved/ScriptBlueprint/Backups。写入阶段中途失败不会撤销已保存的资产。

## 编辑器内操作

- **保存脚本** 只保存 TS。外部 IDE 保存或内嵌编辑器改动不会动态修改蓝图。
- **加载** 重新读取磁盘脚本并将受支持的属性应用到当前蓝图，蓝图进入未保存状态。未保存的脚本编辑会先提示确认。
- **保存蓝图** 成功后将蓝图生成区域写回 TS，保留区域外手写代码。自动保存和烹饪不触发写回。若脚本有未保存编辑或磁盘生成区已独立变化，会保留脚本并提示冲突。

生成区域从 `// <SB.Actor>` 到 `// </SB.Actor>`。手写方法放在结束标记之后、类的右花括号之前。

源码视图默认展开一级。点击行号旁的箭头可折叠或展开多行代码块。工具栏提供“仅一级”“全展开”“全折叠”。折叠保留原始行号，保存时写入完整源码。要替换跨越折叠标记的文本，请先展开相关代码块。

勾选“仅脚本内容”可筛选本文件声明的反射方法。Ctrl+F 聚焦搜索框，↑ 和 ↓ 循环切换结果，也可使用 Shift+F3 和 F3。源码视图搜索隐藏行时自动展开命中的代码块。生成的组件声明按蓝图组件树从父到子排列，变量按蓝图声明顺序排列，省略继承清单和默认值。

本类变量取类型默认值时只保留声明，例如 `Speed!: SB.int32;`。若父类 Speed 为 300，子类设为 0，则子类保留 `@SB.Blueprint({ overrides: {"properties":{"Speed":0}} })`。删除最后一个覆盖项后改回 `@SB.Blueprint()`。当前覆盖数据使用单行 JSON，键名需要双引号。删除项会重置对应属性，请保留其余覆盖。

先编译并保存父蓝图，再加载子类。父脚本导入以绑定路径为准，继承值来自已编译父类。组件差异使用 `components` 下的组件名分组。旧版结构不兼容时需要先备份并迁移。

父蓝图添加的组件允许子类编辑时，可直接在子脚本中首次覆盖。例如父类 Pivot 默认在游戏中可见，子类可以写 `@SB.Blueprint({ overrides: {"components":{"Pivot":{"bHiddenInGame":true}}} })`。保存脚本并点击加载后，插件为子类创建独立模板。删除单个覆盖项会恢复对应的继承值。模板与父层一致时，插件移除本层覆盖记录。当前支持 int32、float、double 和 bool。

保留标记和生成区域格式。

目前只从蓝图读取直接父类、本地 SCS 组件及挂接关系、直接实现的接口和支持的变量。暂不从脚本增删成员。生成的装饰器和类型引用用于描述结构，尚未接入通用 TypeScript 编译和运行时绑定。
