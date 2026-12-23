# BlueprintScript 实施进度与验收

## 当前进度

| 阶段 | 内容 | 状态 |
|---|---|---|
| P0 | 插件骨架 | ✅ 完成 |
| P1 | Puerts 兼容性验证 | ✅ 完成 |
| P2 | 编辑与固定路径绑定 | ✅ 完成 |
| P3 | 单文件 TS 编译 | ✅ 完成 |
| P4 | Actor 双向转换 | 🟡 部分完成 |
| P5 | 脚本运行与函数绑定 | 🟡 原型验证 |
| P6 | 可视化函数 | 🟡 部分完成 |
| P7 | 编辑器完善 | 🟡 部分完成 |
| P8 | 专用蓝图适配 | 🟡 部分完成 |
| P9 | 发布验证 | ⬜ 待实施 |

当前优先推进 P8 动画蓝图与 TS 双向转换。P4 Actor 遗留按各项验收记录保留。

### P0 插件骨架 · ✅ 完成

- [x] Runtime 和 Editor 双模块通过 Editor 与 Game 构建。
- [x] Actor 蓝图可打开和重新打开 Script 页。

### P1 Puerts 兼容性验证 · ✅ 完成

- [x] 探针验证 BeginPlay、接口、属性访问和返回值。
- [x] 验证多实例隔离、PIE 清理和 Game 探针运行。

### P2 编辑与固定路径绑定 · ✅ 完成

- [x] 按根目录和后缀查找脚本，支持自动创建和按需创建。
- [x] 验证草稿编辑、外部磁盘修改隔离和脚本加载流程。
- [x] 验证复制、移动、改名与目标文件冲突保护。
- [x] 验证脚本内存副本、保存脚本仅写回 TS、显式加载更新内存蓝图、保存蓝图同步内存与磁盘脚本。

### P3 单文件 TS 编译 · ✅ 完成

- [x] 使用 TypeScript 5.9.3 解析装饰器，生成资产描述、绑定清单、JS 和源码映射。
- [x] 验证私有字段初始化、UE 属性去重和普通方法隔离。
- [x] 验证编译错误定位和失败后保留上次有效产物。

<a id="p4-actor-双向转换"></a>

### P4 Actor 双向转换 · 🟡 部分完成

- [x] 普通 Actor、独立 ActorComponent／SceneComponent、直接以 UObject 为根的普通蓝图通过类型筛选。独立组件和 UObject 的属性、函数及默认值已通过回写、重建和原生执行验收。

- [x] **01 类定义 Class** · 已实现｜历史双向通过：按固定路径生成类名，解析 C++ 父类、相对导入的父蓝图和原生接口，基础父子样例支持单侧重建。
- [x] **01 类定义 · 创建基线** · 双向验收通过：对照[原生创建链路](BlueprintScript-插件实施方案.md#原生资产生成流程分析)，验证空 Actor 到首个手建函数（无返回值、带参数返回值）的创建、编译、保存和重载；修复 void 函数误建空 Result 节点。
- [x] **01 类定义** · 双向通过：已有资产 Actor 与 Pawn 换父类，拒绝不存在的父类。
- [x] **01 类定义** · 双向通过：原生接口与蓝图接口添加、移除和重建，蓝图接口通过生成类路径定位。
- [x] **01 类定义** · 双向通过：类描述、分类、显示名、命名空间、隐藏分类、抽象、常量、弃用、拖动和 Sequencer 构造开关，恢复默认值后省略。
- [x] **01 类定义 · 迁移与重建** · 双向通过：旧声明预览与原文备份、迁移后首次回导、父子资产两端无缓存重建、三轮跨进程无差异及未加载子类引用保护。
- [x] **01 类定义 · 保存联动** · 编辑器通过：区分自动保存与显式保存，合并同一资产的导出请求，延迟写回并保护草稿、保存后修改及外部编辑。
- [x] **01 类定义 · 联合检查** · 编辑器与离线通过：TS 方法体类型、类默认值、直接成员读写权限、可覆写函数和隔离编译，拒绝错误输入并允许修正后重试。
- [x] **01 类定义 · 配套边界** · 专项通过：跨资产回调 A → B → A 各写一次，只读写入失败后可重试，关卡实例与类默认对象分别遵守 EditInstanceOnly 和 EditDefaultsOnly。

- [x] **02 默认值 Defaults** · 已实现｜双向通过：支持类型按父类有效默认值导出差异，保留显式零、空容器和空引用，移除覆盖后恢复继承。
- [x] **02 默认值** · 已实现｜双向通过：三级继承、向量分轴跟随、兄弟类隔离和修改后反向导出。
- [x] **02 默认值 · Tick** · 双向通过：Tick 间隔、分组和暂停选项按字段导出差异，删除覆盖恢复默认，拒绝隐藏分组及内部字段。
- [x] **02 默认值 · 网络复制** · 双向通过：复制、移动复制、休眠和移动量化，设置复制开关时同步 RemoteRole，拒绝运行时状态字段。
- [x] **02 默认值 · 碰撞** · 双向通过：Actor 生成碰撞策略、组件预设、自定义对象通道与响应、重叠事件。拒绝不存在的预设、追踪通道作为对象类型及非法响应。
- [ ] **02 默认值** · 未实现｜暂缓：关卡实例覆盖、PIE 临时值隔离及 World Partition 外部 Actor，独立于类默认值验收。

- [x] **03 变量 Properties** · 已实现｜双向通过：Count 等标量新增、删除、换型和改名，保留内部 GUID、手写格式和注释。
- [x] **03 变量** · 已实现｜样例双向通过：字符串、Name、Vector、Rotator、LinearColor、UObject 软引用及单层数组、Set、字符串键 Map。
- [x] **03 变量** · 双向通过：实例编辑开关、蓝图只读标志、分类名、提示和数值范围元数据。用已有变量验证蓝图导出、脚本移除与恢复。
- [x] **03 变量 · Map 键** · 双向通过：在字符串键之外支持 Name 和 int32 键。验收含负整数键、蓝图侧修改值及非法整数键拒绝。
- [x] **03 变量 · 通用结构体** · 编辑器与离线双向通过：按 UE 类型路径定位结构体，使用 UE 原生属性文本转换默认值。
- [x] **03 变量 · 枚举** · 编辑器与离线双向通过：按 UE 类型路径定位枚举，以枚举项名称回写默认值。
- [x] **03 变量 · 蓝图自定义类型** · 编辑器双向通过：用蓝图自定义结构体与枚举资产验证导入和反向导出，脚本使用结构体字段名和枚举显示名。
- [x] **03 变量 · 硬对象与硬类引用** · 编辑器与离线双向通过：保留类型约束和持久引用路径，验证硬对象恢复与清空、硬类替换。
- [x] **03 变量 · 生成时暴露** · 双向通过：从蓝图导出 ExposeOnSpawn，脚本移除及恢复后核对生成类元数据。
- [x] **03 变量 · 读写权限** · 双向通过：实例可编辑、蓝图只读和 Private 标志可回写。脚本检查直接成员访问，拒绝写入只读变量或读取父类私有变量。
- [x] **03 变量 · 复制与 RepNotify** · 编辑器与离线双向通过：普通复制、通知回调、复制条件和缺失回调校验。脚本私有字段保持非反射。
- [x] **03 变量 · 分类顺序** · 编辑器与离线双向通过：用类设置读写蓝图分类顺序。旧脚本省略配置可保留当前顺序。

- [x] **04 组件 Components** · 已实现｜双向通过：本类 SCS 组件增删、改名、换型、根节点、挂接和 Socket，保留节点身份并拒绝循环。
- [x] **04 组件** · 已实现｜样例双向通过：蓝图组件类路径、C++ 原生与父蓝图挂接、相对位置分轴修改和继承覆盖重置。
- [x] **04 组件 · 模板属性** · 编辑器双向通过：旋转、缩放、原生组件属性、静态网格引用和 LightingChannels。
- [x] **04 组件 · 未加载引用保护** · 离线通过：父组件改名时拒绝无法确认的未加载蓝图引用，磁盘资产维持原样。
- [x] **04 组件 · 默认子对象** · 编辑器双向通过：在组件原有的一层固定默认子对象上导出与回导可编辑字段，保留对象身份。
- [x] **04 组件 · 动态子对象新建与多层引用** · 离线双向通过：单值 Instanced 属性下的三级对象树、派生类字段、前向引用和回指，冷重建与三轮无差异往返。
- [x] **04 组件 · 动态子对象编辑** · 编辑器双向通过：新增、删除、换型、派生字段、三级 Outer 和循环引用恢复，无变化保留身份，悬空路径拒绝且不替换原对象。

- [x] **05 函数与接口 · 基础签名** · 已验收基础参数、单返回值、分类、函数增删改名、引用保护和 GraphGuid 持久化。UE 追加参数后导出至 TS，再在独立蓝图中重建并核对反射签名。
- [x] **05 函数与接口** · 已实现｜结构双向通过：原生接口独立函数图恢复、捕获和重放，最小 ProbeInteract 调用通过。
- [x] **05 函数与接口 · 可读方法体基线** · UE 5.9 专项通过：用普通函数 `ClampSteps`、父级覆写和原生接口 `ProbeInteract` 验证声明归属、反射签名及原生执行。接口更新当前实例的属性并返回写入节点的输出。
- [x] **05 函数与接口 · 父子样例迁移** · 普通函数与接口实现导出为可读方法或方法内的节点连接，旧 `GraphData` 可读入。隔离工程从新 TS 冷重建后通过 `ShowcaseBehavior`。
- [ ] **05 函数与接口 · 签名扩展** · 已接入基础类型的多输出、引用参数、参数默认值、局部变量及 Pure、Const、访问级别和描述。具名多输出拟由 TS 返回类型声明，待与通用复合类型、已有复杂签名变更及参数引用一并验收。
- [x] **05 函数与接口 · 现有资产运行验收** · ShowcaseBehavior 通过。父接口返回 8、5，子接口返回 12，父子 BeginPlay 后分别返回 0、1，距离返回 800，Mesh 可隐藏。
- [x] **05 函数与接口 · 重建资产运行验收** · 从空内容目录导入父子脚本，独立进程重载后 ShowcaseBehavior 通过。覆盖子接口调用父实现、禁用移动返回 0 和 Mesh 恢复显示。

- [x] **06 事件 Events** · 已实现｜结构双向通过：GraphData 捕获与恢复 BeginPlay、自定义事件、输入引脚和调用关系，最小传参执行通过。
- [x] **06 事件 · 父子样例显式图基线** · 显式表重建继承事件、自定义事件和父调用，父子 BeginPlay 计数分别为 0、1。
- [x] **06 事件 · 可读方法体** · 带标量输入的独立自定义事件与函数共用点号调用及控制流。UE 验证由 Sequence 调用事件，回导保持资产干净。
- [ ] **06.1 页面与入口** · 多页、空页、跨页调用和父事件覆写已通过专项测试。接口事件已通过 TS 往返，待 UE 侧验证。
- [x] **06.2 共享拓扑** · UE 已验证共享条件、执行汇合及交替触发次数。待补同形独立节点及跨页作用域隔离专项。
- [x] **06.3 冷重建与迁移** · 父子样例已迁移并通过冷重建。待验收旧表迁移、特殊绑定、禁用节点与无源码资产导出。
- [x] **06.4 编辑与回归** · 验证单入口修改、删除与迁移、页面改名、共享节点冲突和回滚，三轮无差异往返已通过。
- [ ] **06 事件 · 事件类型覆盖** · 已接入组件绑定、项目 Action、键盘输入、接口事件，以及自定义事件的 RPC 和 Reliable 标志。仍须验证多端网络分派、Enhanced Input 与绑定生命周期。

- [x] **07 图逻辑 Graphs** · 已实现｜结构双向通过：GraphData 基础节点、引脚默认值、执行线和数据线，加法图重建后执行返回 14。
- [x] **07 图逻辑** · 已实现｜基础往返通过：布局修改保留节点和引脚身份，重复导入不标脏，缺失引脚拒绝写入。
- [x] **07 图逻辑 · ClampSteps 最小往返** · UE 5.9 专项通过：[函数图方案](BlueprintScript-蓝图函数图双向转换方案.md)中的手建函数已导出为可读 TS，并在独立蓝图重建同一个共享加法、严格大于比较、Branch 和两个出口，验证返回 5、10、10。无差异回导保留原节点并保持包干净。
- [x] **07 图逻辑 · 点号调用与基础流程** · 已验证组件目标、尾部默认参数省略、显式返回、带类型的接口调用、父级调用，以及带空槽的 Sequence、整数 Switch、布尔 Select 和 For Loop 的上界与 Completed。
- [ ] **07 图逻辑 · 控制流与引脚扩展** · 已接入字符串／名称／枚举 Switch、标量 Select、标准循环声明、宏引用和拆分引脚。继续验证其它索引类型、Break、混合数值类型、布尔求值、潜伏调用及特殊 K2 节点。
- [ ] **07 图逻辑 · 增量编辑** · 新导出省略布局，原生图无变化时保留方法文本和节点。复杂编辑中的节点身份、断点、回滚及缺失依赖仍需逐项核对。

- [x] **08 扩展 Extensions** · 已实现｜结构双向通过：仅含入口的 Construction Script 捕获和恢复。
- [x] **08 扩展 · 隔离工程基线** · 带业务节点的构造图、本地宏调用、折叠图、分发器调用及时间轴节点可以从 TS 重建，并通过独立进程导出、回导 `NO CHANGE`。
- [ ] **08 扩展 · 构造、宏及折叠图** · 已接入 `@BS.Construction`、`@BS.Macro`、本地／外部宏引用及折叠节点的子图描述。构造脚本和本地宏已有冷重建记录，嵌套修改的节点身份仍待验收。
- [ ] **08 扩展 · 分发器与时间轴** · 已接入分发器签名、调用和绑定节点，以及时间轴播放选项、内置／外部曲线、插值和事件轨道。已有被引用签名的变更、委托回调及运行生命周期仍须验收。
- [ ] **08 扩展** · 部分实现｜待集成验收：补齐资产依赖、未知持久化字段的覆盖保护及已脏包后续变更检测。

### P5 脚本运行与函数绑定 · 🟡 原型验证

- [x] 验证已有 UFunction 可分发到探针脚本。
- [x] PIE 自动绑定预放置和动态生成的蓝图 Actor，同时支持多个脚本类并在退出后恢复覆写。
- [ ] 验证 Field、Method 实例隔离和父子脚本继承，保留初始化表达式及 UE 引用。验证 this.Camera 指向真实组件，super 调用父实现一次。脚本自有成员不提供 UE 或 C++ 访问入口。
- [ ] 复用 P4 成员签名生成运行时绑定表，排除脚本私有成员与已有原生图实现，验证每个入口只分发一次。
- [ ] 在 P4 函数验收后用 AddHealth、GetHealth 验证蓝图、C++、TS 调用、两实例隔离、重复 PIE 和打包运行。
- [ ] 验证无脚本中间蓝图的 UE 与脚本双继承链、父调用顺序。覆盖 UObject 销毁、双 GC、关卡切换、重编译替换及 PIE 结束，释放失效引用、异步任务、定时器和委托。
- [ ] 低优先级。验证热重载字段迁移及失败回退，分别测试 UE 属性复制、RPC 和仅本地脚本状态。
- [ ] 低优先级。用 Unreal Insights 对比反射缓存、参数转换、按需实例化与无 Tick 场景的耗时和内存。

### P6 可视化函数 · 🟡 部分完成

- [x] 兼容旧节点文本，结构化图往返验收统一归入 P4 图逻辑。
- [ ] 复用 P4 函数转换，验证仅符合描述约束的新增脚本函数可生成可视化图，已有原生图不因缺少描述而丢失。
- [ ] 验证可视化图反向编辑，结合 P5 检查脚本分发和原生图不会重复执行。

### P7 编辑器完善 · 🟡 部分完成

- [x] 脚本窗口独立编译按钮检查当前草稿并试编译蓝图副本，仅显示诊断，不保存文件。
- [x] 接入内嵌编辑、引擎语言切换、过滤、查找和嵌套折叠。
- [x] 支持按目录批量导入。
- [x] 支持复制状态日志，修复长脚本滚动后的行号和折叠定位。
- [ ] 用父子样例验证默认折叠、长脚本点击定位和“仅脚本内容”下的接口方法显示。
- [ ] 接入 P4 回调保护诊断，展示来源、资产及冲突字段。验证自写与外部编辑并发、关闭、卸载和失败重试时不丢草稿。
- [ ] 扩展状态栏为独立编译结果窗口，依赖 P4 联合检查。验证未保存文本编译、错误及警告定位、依赖变更后结果失效、语言跟随、失败恢复和原资产不标脏。
- [ ] 验证共享书签、缩略图设置及资产元数据的保存与恢复。个人偏好、编译缓存不触发脚本改写，撤销后不产生额外标脏。
- [ ] 低优先级。实现代码与蓝图双向定位、源码映射与断点调试，验证重载后断点定位。
- [ ] 低优先级。建立项目依赖索引，预览跨资产重构范围并验证引用更新。检测 C++ 反射变化，核对 CoreRedirects、换型和权限失效诊断。
- [ ] 验证复杂编辑的撤销恢复，人工核对脚本名称星号和工具栏交互。

### P8 专用蓝图适配 · 🟡 部分完成

- [ ] 按 5.5 核对专用资产及插件扩展拥有的持久化子对象，验收单项改动、外部引用隔离和未知字段保护。
- [ ] 验证行为树往返转换和运行。
- [ ] 验证 StateTree 往返转换和运行。
- [ ] 验证 Widget 蓝图往返转换和运行。
- [x] 更新[动画蓝图双向转换方案](BlueprintScript-动画蓝图双向转换方案.md)，明确递归图的所属关系、命名方法与节点映射、变量复用、编辑器数据及线程边界。
- [x] 接入动画资产适配器的独立识别、UE 原生动画工厂与编译入口。项目自动化测试已验证临时动画蓝图创建、主 AnimGraph 识别、骨架传递和缺失骨架诊断。
- [x] 创建动画蓝图转换样例与配套 TS。验证资产包含嵌套状态机、过渡图、序列、Blend Space、缓存姿势、Slot 和布尔混合，并通过原生编译、保存和独立进程重载。
- [x] 验证 Showcase 从 TS 冷重建并通过 UE 原生编译，核对 7 个主图节点、2 张状态机图和 4 张过渡规则图。
- [ ] **当前优先** 联合验收基础图导入、反向导出和子动画蓝图继承，补齐插件入口、行为采样及失败保护。验证布局改动不影响 TS，增量回导保留已有节点身份和布局。
- [ ] 在递归图模型验证后，验收动画接口层签名与实现图、Linked Anim Graph、同一层的多个调用点及独立输入、BlendStack_Standalone 的节点子图、同图变量绑定与缓存姿势复用。反向导出核对命名方法、图所属关系、节点数量及引脚连接。
- [ ] 验证 Property Access、同步组和父子动画资产覆写，检查回写后连续导入无差异。
- [ ] 验收并行动画与实例生命周期，再评估开放动画脚本页和游戏线程 TS 入口。

### P9 发布验证 · ⬜ 待实施

- [ ] 低优先级。记录脚本格式、转换规则、插件及 UE 版本，验证跨机器、语言、加载顺序的确定性与不兼容版本迁移。
- [ ] 低优先级。验证 Git 拉取、双边修改与合并冲突检测，CI 执行无写入检查和隔离重建。仅提交脚本的模式待引用稳定性和跨机器验证后另行决定。
- [ ] 在空白工程安装插件并验证资产重建。
- [ ] 独立打包最终版本并验证脱离开发目录运行。

## 进度日志

### P8 TS 冷重建与联合验收进度

UE 5.9 隔离工程中，`BlueprintScript.P8.AnimationShowcase` 的 TS 导入测试通过，临时资产通过原生编译，主图节点、嵌套状态机和过渡规则图的数量符合预期。后续递归导出与子类创建代码已通过隔离构建，联合 UE 测试仍待运行。[冷重建日志](../Saved/AnimationBasic.log)

### P8 动画蓝图转换样例

项目样例 ABP_AnimationShowcase 使用 UE 教程角色及其动画。项目测试 BlueprintScript.P8.AnimationShowcase 通过生成、保存与独立进程重载编译。配套 TS 按拟议语法手写，作为后续自动往返的验收输入。[资产](../Content/BlueprintScriptExamples/ABP_AnimationShowcase.uasset) · [脚本](../Scripts/BlueprintScriptExamples/ABP_AnimationShowcase_Script.ts) · [生成日志](../Saved/AnimationShowcase.log) · [重载日志](../Saved/AnimationShowcaseReload.log)

### P8 命名图定义与递归引用

方案采用命名 TS 方法分拆状态机、状态图、过渡规则、层实现和节点子图。主图以方法调用接线，局部变量保留当前图的节点输出身份。已补充层节点独立输入、接口签名、节点子图和缓存姿势的往返验收。适配器和 UE 专项测试待实施。[技术方案](BlueprintScript-动画蓝图双向转换方案.md)

### P8 原生动画资产入口

已加入独立动画蓝图适配入口，使用 UE 5.9 的 UAnimBlueprintFactory 创建临时资产，识别主 AnimGraph，调用原生动画编译并校验生成类目标骨架。项目测试 BlueprintScript.P8.AnimationFactory 通过。TS 声明解析、状态机节点重建和递归图往返仍待实施。[测试日志](../Saved/BlueprintScriptP8Factory.log)

### P8 动画图结构及编辑器数据

沿用 Actor 蓝图函数的可读 TS 往返原则。图连接、共享关系和状态机语义纳入冷重建验收。布局改动须保持 TS 一致，回导须保留既有节点的编辑器数据。适配器与专项测试待实施。[技术方案](BlueprintScript-动画蓝图双向转换方案.md)

### P8 动画蓝图立项

下一阶段优先推进动画蓝图与 TS 双向转换。对照 UE 5.9 的动画资产、工厂和运行实例，已完成技术方案与首轮验收定义，适配器与运行测试尚未实施。[技术方案](BlueprintScript-动画蓝图双向转换方案.md)

### 2026-12-22 · P5 复用 Puerts 运行环境

自动绑定的 TS 类共享 QuickJS 环境，加载、缓存和覆写的安装与卸载使用 Puerts 接口。UE 5.9 隔离构建通过，P1.PIE、P5.Dispatch、P5.Network、P5.Placed、ShowcaseBehavior 通过。Dispatch 两次加载与卸载第二个类，首个类的实例计数连续。主工程编辑器运行中，未替换其 DLL。[测试日志](../Saved/PuertsFinalUE.log)

### 2026-12-22 · P5 自动绑定

插件使用世界子系统在 Actor BeginPlay 前安装 Puerts mixin。项目测试类已移除编译和显式绑定。P5.Placed 验证预放置实例与退出清理，P5.Network 同局绑定两个蓝图，客户端脚本请求 50，双端 Score 101，ScriptValue 102。P1.PIE、P5.Dispatch、ShowcaseBehavior 回归通过。首次编译同步执行，未验证打包及流式关卡。[UE 日志](../Saved/PlacedUE.log)

### 2026-12-22 · P5 脚本实例与父子成员

普通 TS 类、脚本字段初始化和覆写、父脚本方法 super、反射入口分流及双实例隔离通过 Node 和 UE 专项。DispatchBase 与 DispatchProbe 通过相对默认导入加载父模块，父计数 20 被子类覆盖为 0。BS.overrides 保留在蓝图事件图。尚待原始蓝图 super、组件实引用、自动绑定和打包验证。[UE 记录](../Saved/Dispatch.log)



### 2026-12-22 · P5 脚本覆写优先

更新上一版蓝图优先规则。原生 override 与成员装饰器组合，每个入口只保留一种实现。事件图通过 BS.overrides 继承，脚本方法通过 @BS.Method() override 继承。P5.Dispatch 对真实 Showcase 的 ReceiveTick、ReceiveBeginPlay、ReadRemaining、ProbeInteract 验证脚本优先、单次执行和实例隔离。解除绑定后 ShowcaseBehavior 通过。跨模块继承与原图 super 仍未覆盖。



### 2026-12-22 · P5 原生 override 和本地分发

移除覆写装饰器，使用 TS override。BlueprintScript.P5.Dispatch 在真实 Showcase 父蓝图上验证 ReceiveTick 进入脚本、ReceiveBeginPlay 保留图实现、脚本方法无反射入口以及两实例计数隔离。仅验证单模块显式绑定。父子脚本模块加载、自动绑定和打包仍待验证。

2026-12-22 P5 网络测试通过。UE 5.9 同进程双端 PIE 的 `BlueprintScript.P5.Network` 显式绑定 BP_ScriptNetworkProbe。客户端脚本调用 ServerSubmit(7)，服务端脚本覆写将原生结果 14 改为 15。Score 双端 15，ClientConfirm 15，组播双端 15，客户端 RepNotify 一次，ScoreChanged 写入双端独立本地值 16。RPC 仍由 UE 原生执行。未覆盖跨进程、自动绑定和打包。


### 2026-12-22 · C++ 蓝图类开关

编辑器和 PIE 通过共用类型筛选读取最近的原生类 BlueprintScript 元数据。ClassPolicy 验证引擎默认值、继承禁用、子类重新启用、脚本路径筛选和专用资产拒绝。打包后策略持久化待接入。[UE 日志](../Saved/ClassPolicyUE.log)

### 2026-12-22 · 独立组件与 UObject 脚本运行

UE 5.9 的 P4.NonActorClasses 分别编译并显式绑定 UObject、ActorComponent 和 SceneComponent 的 TS 覆写。原始蓝图返回 17，同一对象连续返回 18 和 19，第二个对象返回 18，解绑后恢复 17。P5.Dispatch、Network 和 Placed 一并通过。非 Actor 自动发现、组件注册及 BeginPlay 回调尚待验证。[UE 日志](../Saved/NonActorRuntimeUE.log)

### 2026-12-22 · P4 蓝图类型范围

编辑器和运行时共用类型筛选。仅开放普通 Actor、ActorComponent 派生蓝图及以 UObject 为直接原生基类的普通蓝图。P4.NonActorClasses 验证 UObject、ActorComponent 和 SceneComponent 默认值回写、可读 TS、独立资产重建及函数执行。拒绝函数库、动画实例和 DataAsset。P5.Network、P5.Placed 回归通过。组件和 UObject 的 TS 自动绑定尚未验收。[UE 日志](../Saved/BlueprintClassFinalUE.log)

### 2026-12-22 · P4 Actor 往返与旧格式迁移

统一可读 TS 导出，删除旧 GraphData 文本生成分支。旧数据仍可读入，结构匹配的 BS.nodes 事件页可原地迁移，use blueprint 和 Self 转成可读写法。不能无损表达的图报告错误。UE 验证子蓝图组件旋转和继承默认值从原生修改回写 TS，回导保持包干净并保留父级默认值。多页共享图、子蓝图 super 和已有 Showcase 通过复测。Node 35/35，P4 组和 Showcase 共 13 项首轮通过，Variables 的分组排版断言调整后单项通过。父子 Showcase 从 TS 冷重建并通过运行测试。特殊节点、引脚和扩展行为仍按 P4 未完成清单核对。[专项日志](../Saved/ActorUnifiedFinalUE.log)

### 2026-12-22 · P4 Actor 反向编辑

修复事件页和函数体反向导出时误把字符串中的注释分隔符当成注释的问题，保留对真实注释的保护。UE 5.9 隔离工程中直接改动多个事件入口共享节点的引脚值，验证导回可读 TS、保留空事件页、再次导入时资产未标脏，以及两个事件执行同一修改。验证子蓝图 super 调用导回并再次导入。默认导出无 GraphData 和 BS.nodes，现有旧格式导入回归通过。Node 35/35，P4.ReadableFunctions 和 ShowcaseBehavior 通过。其余特殊节点、引脚和继承组合仍待逐项验收。[UE 测试日志](../Saved/ActorRoundTripFinal.log)

### 2026-12-21 · P4 05–08 事件页和原生 TS 控制流

事件名由对象属性声明，图级 const 复用数据和执行路径。组件支持类型字段与 BS.component，Sequence 保留箭头函数及空出口。用户脚本不再生成节点表。缺少无损表达时阻止导出。先建立父类和成员再解析原生图，父子脚本从空内容目录重建并通过 ShowcaseBehavior。UE 5.9 Win64 Development Editor 在隔离工程构建通过。ReadableFunctions 验证三页、空页、一个共享布尔输出、一个汇合执行输入，交替触发 First、Second、First 后计数由 5 到 8。[专项日志](../Saved/RoundTrip/84d88983692e4871bff8e4760a0553fc/Showcase/Saved/SharedExecution.log)

两份 Showcase 与 BP_Pages 连续三轮独立进程导出、回导均返回 NO CHANGE，哈希与写入时间一致。[第三轮导出](../Saved/RoundTrip/84d88983692e4871bff8e4760a0553fc/Showcase/Saved/Export3.log) · [第三轮导入](../Saved/RoundTrip/84d88983692e4871bff8e4760a0553fc/Showcase/Saved/Import3.log)


### 2026-12-21 · P4 06 事件图作为一级元素

按事件图和函数图同级的要求调整设计。每页一个局部作用域，事件入口作为子项，局部变量和箭头函数分别表示共享数据与共享执行。取代上一稿按入口标页名和类级 Shared 的写法。06.1–06.4 仍待实现和 UE 验收。[事件图方案](BlueprintScript-蓝图函数图双向转换方案.md#事件图与事件方法)

### 2026-12-21 · P4 06 多事件图与共享节点重新规划

对照 UE 5.9 的 UbergraphPages、Kismet 编译合并、K2 连接约束和自定义事件覆写，补充多页、多入口、共享执行和共享数据的脚本示例与验收顺序。脚本层支持同页多入口与共享执行和数据；父子样例包含两张事件图，每页可定义多个事件处理。多页冷建、父子行为专项和导出回写已验证。旧资产原路径已由新版脚本重新生成，未显式覆盖的插件能力仍待验收。[事件图与事件方法](BlueprintScript-蓝图函数图双向转换方案.md#事件图与事件方法)

### 2026-12-21 · P4 普通函数使用装饰器确定图归属

`@BS.Function()` 声明普通函数图，可读方法体直接转换为原生节点。导出普通函数时省略 `"use blueprint"`。脚本自有方法按方案使用 `@BS.Method()`，保留在 JS。TypeScript 27/27 通过，覆盖简单返回值、组件调用、纯 TS 方法及旧指令读入。UE 5.9 隔离工程构建、父子样例冷重建、ShowcaseBehavior、Functions 和 ReadableFunctions 通过。Functions 验证蓝图追加输入后导出保留手写方法体。 [方案](BlueprintScript-蓝图函数图双向转换方案.md) · [UE 函数专项报告](../Saved/RoundTrip/29ff24abf4014a879d376ec6c697e591/Showcase/Saved/Automation/FunctionDecoratorVerified/index.json)

### 2026-12-21 · P4 方法体统一使用 TypeScript this

样例和新导出的可读图方法使用小写 `this`。导出时用方法体首行的 `"use blueprint"` 保留原生图归属。TypeScript 测试 27/27，覆盖旧 `Self` 读入和普通 TS 成员访问。 [函数图方案](BlueprintScript-蓝图函数图双向转换方案.md) · [样例](../Scripts/BlueprintScriptExamples/BP_ActorFeatureShowcase_Script.ts)

隔离工程 UE 5.9 Win64 Development Editor 构建成功。父子样例从空内容目录重建，独立进程的 ReadableFunctions 与 ShowcaseBehavior 均通过。后续独立导出与回导均为 `NO CHANGE`，两份脚本及蓝图的哈希与修改时间相同。 [UE 专项报告](../Saved/RoundTrip/ThisSyntax_2f9f57868b0e427ab7ee963c1d33fdfc/Saved/Automation/ThisSyntax/index.json) · [回导日志](../Saved/RoundTrip/ThisSyntax_2f9f57868b0e427ab7ee963c1d33fdfc/Saved/Logs/ThisSyntax-Import.log)

移除 `SetMeshHidden` 的 `"use blueprint"` 在 UE 导出中复现了冲突。导出现在先比对未标记的 `this` 方法与原生图。逻辑一致时补回标记并保留源码，逻辑有差异时继续报告冲突。隔离工程验证导出补回标记，回导父子资产均为 `NO CHANGE`。TypeScript 27/27 通过。 [复现日志](../Saved/RoundTrip/ThisSyntax_2f9f57868b0e427ab7ee963c1d33fdfc/Saved/Logs/MissingDirective-Before.log) · [修复后回导](../Saved/RoundTrip/ThisSyntax_2f9f57868b0e427ab7ee963c1d33fdfc/Saved/Logs/MissingDirective-Import.log)

### 2026-12-21 · P4 05—08 TypeScript 调用语法与示例

父子 Showcase 展示本实例、组件、函数库、带类型的接口接收者和 `super` 调用，并加入 `if/else`、`switch`、`BS.select`、`BS.sequence`、`BS.forLoop` 和标量事件。父子资产从脚本冷重建后在独立进程通过 ShowcaseBehavior。 [父脚本](../Scripts/BlueprintScriptExamples/BP_ActorFeatureShowcase_Script.ts) · [子脚本](../Scripts/BlueprintScriptExamples/BP_ActorFeatureChild_Script.ts) · [冷重建运行日志](../Saved/RoundTrip/874a788b5daf4810b6ba513cd90d5fc1/Showcase/Saved/Logs/AllThings.log)

UE 5.9 Win64 Development Editor 构建和 Node 测试 27/27 通过。隔离工程 P4 与 ShowcaseBehavior 14/14 通过，其中 ReadableFunctions 验证接口调用、事件、Switch、Select、Sequence 及 For Loop 的原生运行，TimelineTracks 覆盖曲线与事件轨道。 [UE 自动化报告](../Saved/RoundTrip/98c61336b982437a93c7a7caf3943e76/Showcase/Saved/Automation/ReadableP4/index.json)

父蓝图首次使用更新后的转换器回导时保存了一次，随后三轮独立进程导出和回导的 12 项均为 `NO CHANGE`。两份蓝图和两份脚本的 SHA-256 与修改时间一致。 [第三轮回导日志](../Saved/RoundTrip/874a788b5daf4810b6ba513cd90d5fc1/Showcase/Saved/Logs/FinalStable-3-Import.log)

主工程的父子蓝图已应用样例。新版 ShowcaseBehavior 验证三条 Switch 路径、Select 的两种值、Sequence 与循环的结果和 Completed、子图的父调用及传入子实例后的接口分派。ReadableFunctions 与 ShowcaseBehavior 均通过。 [主工程专项报告](../Saved/Automation/P4ReadableShowcaseFinal/index.json)

### 2026-12-21 · P4 05、07 可读脚本语法方案

方案采用点号成员解析、从方法签名声明输入输出，并给出 Sequence、Switch、Select 和标准循环的可读表示。`SetMeshHidden` 的方案保留组件接线、引擎默认参数和显式 Result。新增语法待实现和双向验证，随 P4 05–08 一起验收。 [函数图转换方案](BlueprintScript-蓝图函数图双向转换方案.md)

### 2026-12-21 · P4 05—08 集成

蓝图导出优先生成可读方法。复杂图在所属方法内使用 `BS.nodes` 描述有效节点、引脚、默认值和连线。新导出的 TS 省略坐标、尺寸、注释框和节点显示状态，旧 `@BS.GraphData` 用于兼容导入。无法完整表达的图会给出图、节点和引脚诊断。父子 Showcase 脚本已迁移，并保持现有蓝图行为。 [父子资产冷重建运行报告](../Saved/RoundTrip/P4ShowcaseCold_4a84ee265cae4eada5534f7f793417c7/Saved/Automation/Showcase/index.json)

UE 5.9 Development Editor 构建成功，TypeScript 测试 24/24。扩展专项从空内容目录重建 Pure 函数、标量多输出、默认参数、局部变量、Server Reliable 事件、按键和组件事件、三出口 Sequence、整数 Switch、布尔索引 Select、宏实例、折叠图、分发器和时间轴，独立进程导出和回导均返回 `NO CHANGE`。 [扩展样例](../Saved/RoundTrip/P4Extensions_cea099ed629148ab99de91f87ec3fc58/Scripts/Checks/BP_Extensions_Script.ts) · [回导日志](../Saved/RoundTrip/P4Extensions_cea099ed629148ab99de91f87ec3fc58/Saved/Logs/reimport.log)

冷重建后的父子 Showcase 又完成三轮独立进程导出和回导。两份 TS 和两份蓝图每轮均返回 `NO CHANGE`，SHA-256 和修改时间一致。 [第三轮回导](../Saved/RoundTrip/P4ShowcaseCold_0ffae21633e04e92ba684a81970c91b1/Saved/Logs/Stable-3-import.log)

P4 与 `ShowcaseBehavior` 自动化 14/14，其中 3 项带警告。`TimelineTracks` 验证内置 Float 曲线和事件轨道的关键帧、插值、轨道顺序及曲线归属可往返。 [P4 自动化报告](../Saved/Automation/P4Latest/index.json)

配套 P2 回归里，`InlineEditor` 的 Script 与 Viewport 同栈断言在主工程和隔离工程均失败。该项属于编辑器布局，保留为待修的回归记录。 [隔离复测报告](../Saved/RoundTrip/P4Extensions_662506fa46b24f1cacf6d44bc1f46fdf/Saved/Automation/InlineClean/index.json)

### 2026-12-21 · P4 05、07 可读函数图基线

UE 5.9 Win64 Development Editor 构建通过，TypeScript 23/23。P2、P4 和 `ShowcaseBehavior` 回归通过 18/18，其中 3 项带警告。`BlueprintScript.P4.ReadableFunctions` 将手建 `ClampSteps` 导出为可读方法，再重建两个整数运算节点、两个返回节点及共享加法输出。子蓝图显式调用 `super.ClampSteps`，输入 `(3,2)`、`(7,3)`、`(9,4)` 分别返回 5、10、10。`ProbeInteract` 通过原生接口分派，初值为 10 时连续传入 8、−3 返回 18、15。TypeScript 回归覆盖格式与注释保留、双端逻辑冲突、旧 `GraphData` 冲突和运行绑定排除。[UE 自动化报告](../Saved/Automation/ReadableFunctionsVerified/index.json)

从已导出的 TS 及空内容目录重建父子资产。随后分别启动 UE 命令行进程导出、导入，共三轮。每轮两份 TS、两份蓝图均返回 `NO CHANGE`，SHA-256 与修改时间一致；隔离工程位于 `Saved/RoundTrip/ReadableFunctionsCold_9715a726f5174d17bf8c19564ba8c04b`。[第三轮导入日志](../Saved/RoundTrip/ReadableFunctionsCold_9715a726f5174d17bf8c19564ba8c04b/Saved/Logs/3-Import.log)

该轮可读图以 `Self` 成员访问或同名 `return super.…` 识别，支持 int32 加法和严格大于、`if/else`、返回及受限的属性读写。

### 2026-12-19 · 多返回路径与共享数据输出

结构化图支持同一函数的多个返回节点，签名读取检查各出口的一致性。GraphWindows 验证 ProbeInteract 的同一加法节点连接比较节点和返回节点，两个分支分别返回 12 和 0。结构化图捕获与回导通过，无差异回导保持资产干净。UE 5.9 构建和最新 GraphWindows 专项通过，P2、P4 加 ShowcaseBehavior 全量回归通过，隔离工程 `e6ab62b07bb84e9b911b232af71fc967` 的父子冷重建通过。ClampSteps 的可读方法体转换及通用函数签名仍未验收。

### 2026-12-19 · P4 05 蓝图签名追加参数

修复函数导出对参数数量变化的一律拒绝。蓝图在原参数列表末尾追加输入时，导出只插入新增声明并保留方法体。删除输入仍需先处理脚本引用。UE 5.9 构建、Functions、Graphs、ShowcaseBehavior 专项和 TypeScript 21 项测试通过。隔离工程 `fd55a2cc1786450ab078ea5ebcd4be3a` 的父子冷重建与 ShowcaseBehavior 通过。全量 P2/P4 在修复前发现新增参数回归，修复后单独复验函数专项。

### 2026-12-19 · P4 05 父子样例冷重建验收

冷导入发现无输出函数没有默认返回节点时无法重建 `SetMeshHidden`。结构化图导入现在可创建该返回节点。UE 5.9 编译通过，`Tools/TestBlueprintRoundTrip.ps1 -Showcase` 在隔离工程 `e10ceb471c444c55bfb86b833a7e89cd` 中创建父子资产，独立进程重载并通过 ShowcaseBehavior。该用例使用现有 GraphData，ClampSteps 的可读方法体转换仍待验收。

### 2026-12-19 · P4 05 现有资产的运行验证

`BlueprintScript.P4.Graphs` 通过，覆盖独立接口图的 `ProbeInteract(5) == 12`。现有样例的 `BlueprintScript.ShowcaseBehavior` 最初返回零。测试创建的 Actor 所在世界未初始化玩法，UE 的 `AActor::ProcessEvent` 跳过执行。为测试加上作用域执行许可，并按反射类型分配距离函数的参数内存后，UE 5.9 构建和 ShowcaseBehavior 均通过。ClampSteps 可读方法体的双向转换和样例资产冷重建验收仍待完成。

### 2026-12-19 · P4 04 动态实例化子对象

动态对象以 `$class` 指定具体类，`$ref` 使用同一根属性内的路径，例如 `DynamicData.Child.Child`。省略根属性恢复父模板，显式 `null` 清空。导入先校验类、字段和引用，再按 Outer 顺序创建，最后回填引用。范围为可编辑的单值 Instanced 对象树，不包含容器内实例和跨根引用。

UE 5.9 构建通过，P2 与 P4 自动化回归 16/16。隔离工程 `5185096e6a4f46bfb6123a49275a31ba` 通过磁盘蓝图导出、脚本冷重建、反射描述比对和三轮跨进程无差异往返。

`BlueprintScript.P4.Components` 通过。分别从蓝图模板导出对象树、派生类替换和移除结果，恢复修改前的模板后回导脚本，核对对象类型、字段、Outer、前向引用和回指。错误路径保持原对象不变，删除动态对象保留固定默认子对象。TypeScript 21/21。

### 2026-12-19 · P4 04 组件模板与父类引用

最终自动化 P2 5/5、P4 11/11，退出码 0。[离线往返测试](../Tools/TestBlueprintRoundTrip.ps1) 在 `Saved/RoundTrip/52ca295bec1e4c19b9371a1b8a520fed` 验证静态网格与默认子对象字段可从单侧重建，四个父子资产三轮跨进程往返均未修改哈希或时间戳。未加载引用保护、旧声明迁移和错误输入保护均通过。

UE 5.9 Win64 Development Editor 构建通过，TypeScript 21/21。组件专项验证从蓝图修改旋转、缩放、静态网格、LightingChannels、原生组件的隐藏标志和默认子对象字段后导出，再从脚本恢复。静态网格通过 UE setter 写入并更新内部缓存。一层固定默认子对象的字段回导保留对象身份与原生模板默认值。

父组件改名、换型和删除共用未加载引用检查。隔离项目验证只导入父脚本时拒绝存在未加载引用的改名，蓝图文件哈希和修改时间不变。已有自定义实例化子对象的组件换型也会阻止替换。动态实例化对象的增删、换型和多层引用恢复仍待实现。

### 2026-12-19 · P4 03 蓝图自定义类型、权限与复制

最终 UE 回归 P2 5/5、P4 11/11，进程退出码 0。旧脚本缺少 categoryOrder 时保留现有顺序，显式空数组可清空，单独调整分类顺序无需重编译。使用最终构建回导四个隔离资产均返回 NO CHANGE。

UE 5.9 构建通过。变量专项使用真实蓝图自定义结构体和枚举对象验证脚本导入和反向导出，分别用字段原名和枚举显示名表示，避免暴露内部生成名称。变量专项另测普通复制、RepNotify、OwnerOnly 条件和 Private 设置的导出、替换与恢复，验证缺失回调被编译预览拒绝。TypeScript 21/21，覆盖类内直接访问和反射读写权限。

[离线测试](../Tools/TestBlueprintRoundTrip.ps1) 在 `Saved/RoundTrip/14197786687643d9b5b49ea8db3fbe4a` 验证复制、回调、条件、Private 和分类顺序经过无缓存重建仍一致。四个隔离蓝图三轮跨进程往返无写盘，迁移和错误输入保护通过。离线创建先恢复函数，再绑定变量回调。自定义类型的测试在编辑器包内执行，未覆盖外部资产从磁盘冷加载。复制验收覆盖配置与反射结果，未运行多人网络传输。

### 2026-12-19 · P4 03 结构体、枚举与硬引用

UE 5.9 Win64 Development Editor 构建通过，TypeScript 21/21。BlueprintScript.P4.Variables 专项用 Box、ENetDormancy、Texture 和 Actor 类引用验证反射类型和默认值导入，随后修改蓝图值并导出。修复原生类带临时对象标志时被误拒绝，以及继承组件被识别成普通对象字段的问题。结构体默认值使用 UE 原生属性文本，首次导出会规范化其中的浮点数和布尔值。

扩展类型后，已有资产的默认值更新也按枚举名解码字节型枚举。最终编辑器 P2 5/5、P4 11/11。[离线往返测试](../Tools/TestBlueprintRoundTrip.ps1) 在 `Saved/RoundTrip/6354e1b073c244c69fe747f5bb3d1017` 验证四种声明和默认值从 TS 重建，经资产导回 TS，再次重建得到相同反射快照。父类变更后完成三轮跨进程无差异导入导出，文件哈希和修改时间保持一致。旧声明迁移和错误输入保护也通过。测试样例使用原生 UE 类型，蓝图自定义结构体和枚举资产尚未单独验收。

### 2026-12-19 · P4 03 生成时暴露与 Map 键

UE 5.9 Win64 Development Editor 构建通过，BlueprintScript.P4.Variables 专项通过。生成时暴露覆盖蓝图修改、导出、脚本移除及恢复，检查生成类属性元数据。Map 增加 `BS.Map<值类型, BS.Name>` 和 `BS.Map<值类型, BS.int32>`，保留旧式字符串键语法。专项覆盖两种键的脚本导入、UE 中改值后导出和非规范整数键拒绝。通用结构体、枚举、硬对象和类引用以及读写权限扩展、复制、RepNotify、分类顺序仍待验收。

### 2026-12-19 · P4 03 变量编辑选项

UE 5.9 Win64 Development Editor 构建通过，TypeScript 21/21，编辑器 BlueprintScript.P4.Variables 通过。专项覆盖变量从蓝图导出实例编辑、分类、提示和下限，脚本回导清除这些选项并设置只读，再恢复原选项。生成时暴露尚缺 UE 专项验收。通用结构体、枚举、硬对象和类引用、更多 Map 键类型尚未实现。

### 2026-12-19 · P4 02 Actor 类默认值双向转换

UE 5.9 Win64 Development Editor 构建通过。编辑器回归 P2 5/5、P4 11/11，TypeScript 21/21。新增 [ActorDefaults 专项](../Plugins/BlueprintScript/Source/BlueprintScriptEditor/Private/Tests/ScriptDefaultsTest.cpp)，用真实 Actor 类默认对象和 BoxComponent 模板测试蓝图侧修改、反向导出、脚本回导、删除覆盖恢复继承以及非法输入拒绝。碰撞响应只保留项目配置的有效通道，修复重载后已弃用通道混入脚本并阻断下一次导入的问题。

[离线往返测试](../Tools/TestBlueprintRoundTrip.ps1) 在隔离目录 `Saved/RoundTrip/61f1191ba02545b49e7f285efa858b44` 重建父、子、兄弟和孙四个蓝图。两次冷重建得到相同反射快照，反向导出保留手写样式。修改父类 Tick 间隔、休眠和碰撞预设后，子类显式零值与自定义碰撞保留，其余继承值无需改写脚本。三轮独立进程导入、导出均未写盘，文件哈希和修改时间相同。旧声明迁移及非法 TS 对磁盘资产的保护也通过。

### 2026-12-19 · P4 01 保存回调与编辑权限

UE 5.9 Win64 Development Editor 构建成功，P2 5/5、P4 10/10，自动化进程退出码 0。

此前导出期间会丢弃其他资产的保存通知。现在按请求传递来源集合，另一资产的通知合并后延迟到下一轮处理，回到来源时停止。P2.Session 在两个蓝图编辑器会话中注入重复回调与嵌套刷新，核验第一次刷新只写 A，第二次只写 B，第三次无写入。将临时 TS 文件设为只读时原文保持不变，恢复权限后重试成功。P4.ClassAccess 在编辑器关卡生成临时 Actor，验证两个反射字段在实例和类默认对象上的四种权限组合。

### 2026-12-19 · P4 01 类定义联合检查与跨进程互转

UE 5.9 Win64 Development Editor 构建通过。TypeScript 工具测试 21/21，编辑器自动化 P4 9/9、P2 5/5。ClassDefinition 覆盖换父类、原生和蓝图接口、十项类设置与默认值还原。联合检查覆盖方法体类型、直接成员读写与覆写，预览不改变原 CDO。类型覆盖取决于可用的 UE 声明，未覆盖任意别名间接写入。示例中的裸字段 `hfgh` 触发 TS7008，已保留为注释。

[离线往返测试](../Tools/TestBlueprintRoundTrip.ps1) 在隔离目录 `Saved/RoundTrip/939063e57fe74fbfafdf449264584a78` 完成父、子、同级、孙四个资产的单侧重建。三轮独立进程导入与导出均返回四项 NO CHANGE，内容哈希和修改时间不变。另测未加载子蓝图引用，危险变更被拒绝且原资产哈希不变。

修复旧脚本补齐 ClassSettings 后因排版变化重写资产的问题。仅在设置语义相同时复用资产源码快照中的装饰器。验证预览不写盘、原文备份、保留手写内容及首次回导无变化。注入 TS2322 后离线导入失败且磁盘资产不变，独立重试用例修正后返回 NO CHANGE。

### 2026-12-19 · P4 类创建与首个手建函数基线

主工程 UE 5.9 Win64 Editor 构建成功。新增 [ScriptClassBaselineTest.cpp](../Plugins/BlueprintScript/Source/BlueprintScriptEditor/Private/Tests/ScriptClassBaselineTest.cpp)，覆盖原生空 Actor 的 `GeneratedClass`、`SkeletonGeneratedClass`、CDO、SCS 默认根、`UserConstructionScript`、含三个默认事件的 `EventGraph` 和 `LastEditedDocuments`，并对照最小 TS 与规范化 TS 创建结果。`BlueprintScript.P4.ClassBaseline` 验证原生首个 void 函数和带 `BS.int32` 参数/返回值函数导出 TS 后，经 `PrepareBlueprints` 重建的图节点与规范化源码一致；`BlueprintScript.P4.ClassFunctionResultShape` 验证返回类型 `BS.int32 → void → BS.int32` 时 Result 节点按需删除与重建。

[ScriptFunctions.cpp](../Plugins/BlueprintScript/Source/BlueprintScriptEditor/Private/ScriptFunctions.cpp) 的 `SetPins` 改为仅为有返回值的函数创建 Result 节点；切换到 void 时移除旧的 Result 节点。此前 void 函数被多建一个空 Result，导致带首个手建函数的规范化 `@BS.GraphData` 重建被拒绝（`invalid function entry or return nodes`）。

`BlueprintScript.Regression.ClassBaseline.Write` 与 `.Read` 分进程执行成功：保存并重载原生空 Actor、原生首个手建函数，以及带描述、分类、抽象、常量和弃用设置的脚本类首函数；验证函数图、`UFunction` 参数与返回值、类设置、脚本绑定和规范化 TS 均保持。UE P4 9/9 成功（0 失败，3 项测试合计 5 条既有警告），P2 5/5 成功（0 失败，3 项测试合计 4 条既有警告）。Node TS 测试 18/19 通过，唯一失败仍是主工程样例 `BP_ActorFeatureShowcase_Script.ts` 第 72 行保留的手写 `hfgh` TS7008，本轮未改动。未做人工编辑器点击验收、逐字段保存重载全量审计，以及 DisplayName、Namespace、HideCategories 和构造脚本选项等尚未实现的类设置。

### 2026-12-18 · P4 类定义

隔离工程 UE 5.9 Win64 [ClassDefinition](../Plugins/BlueprintScript/Source/BlueprintScriptEditor/Private/Tests/ScriptClassTest.cpp) 执行通过，覆盖父类、两个接口来源和五项类设置。[自动化日志](../Saved/ClassAudit3f69cbf3eacf40f1b6b7236646c09ccc/Saved/Logs/AllThings.log)。主工程 DLL 被 Rider 与编辑器占用，使用独立链接副本。主工程 TS 样例第 72 行 hfgh 触发 TS7008，保留该手写改动。

### 2026-12-18 · P4 八模块核对

UE 5.9 Win64 隔离工程运行 BlueprintScript.P4，发现 6 项、通过 6 项、失败 0，退出码 0。[本次运行日志](../Saved/AuditP4fa145a38f5c74210acf7cae9a67c83f1/Saved/Logs/AllThings.log) · [自动化测试源码](../Plugins/BlueprintScript/Source/BlueprintScriptEditor/Private/Tests)

- 类定义由 BlueprintCreation.cpp 和 ActorScript.cpp 核对，单侧重建沿用历史记录。本轮未重跑三轮跨进程测试。
- Variables、Inheritance、Components 对应变量、默认值和组件。仅对测试覆盖的属性类型、挂接方式和样例给出往返结论。
- Functions 覆盖脚本生成签名、改名、删除、引用保护与草稿检查，未证明任意 UE 函数反向生成 TS 方法体。
- Graphs、GraphWindows 验证结构化图表的读取和恢复。加法返回 14，事件传参后 Count 为 7，接口输入 5 返回 12。构造图只有入口。未覆盖完整父子业务样例。
- 启动时 MCP 监听端口 8000 被占用，未阻止自动化执行。未测指未找到该项完整双向验收证据。

### 2026-12-18 · P7 保存与编译分离

UE 5.9 主工程构建通过，InlineEditor、SaveSync、Functions 通过 3/3。语法错误允许保存，编译草稿不写回 TS 或原蓝图，显式加载才应用。未人工检查按钮布局。

### 2026-12-18 · P7 保存预检（已由独立编译替代）

UE 5.9 Win64 Development 主工程构建成功。隔离工程与主工程的 BlueprintScript.P4.Functions 各通过 1/1，覆盖语法错误、非法函数签名、有效草稿和原类未提前新增函数。尚未人工点击窗口验收，预检不包含完整 TS 语义类型检查。

### 任务调整 · 函数图优先

普通函数声明、双向转换和冲突保护统一归 P4，取消等待 P6 的前置条件。P5 负责运行时绑定，P6 复用 P4 转换能力。既有 GraphData 和基础往返记录仅证明原测试范围，本次未新增功能验收。

AllThings · UE 5.9 · 核对日期 2026-12-18

[实施方案及验收标准](BlueprintScript-插件实施方案.md) · [当前操作说明](../Plugins/BlueprintScript/README.md)

### 运行边界与验收约定

主线沿用现有解析与 UE 必要编译。每一步就地验证权限、引用、冲突、回调重入及无差异不标脏。遇到无法安全转换的内容，保留原数据并报告。完整工具链另排期。当前仍以已保存蓝图运行和打包，不切换到仅提交脚本的工作流。

**当前边界**　蓝图资产决定运行与打包。打开时不应用脚本。脚本页编辑内存副本；保存脚本只写回 TS，编译仅检查当前草稿，但不保存蓝图资产；保存蓝图会同时更新磁盘蓝图和内存与磁盘脚本，若脚本内存有未保存修改或磁盘脚本已变化则保留脚本并提示冲突。离线工具加 `-Apply` 才写盘。覆盖区支持标量、字符串、名称、软对象引用、向量、旋转、线性颜色及单层数组、集合与字符串键映射，统一多行导出并兼容旧单行脚本。变量、组件和函数图签名已接入资产同步。常规 TS 到 UE 的运行时注册、类型安全 C++ 包装及脚本产物随资产发布仍在后续阶段。

### P4 父子样例执行问题

已接线和重建两套资产的接口和距离返回 `0`，Mesh 隐藏断言失败。[重建资产运行日志](../Saved/BlueprintScript/ShowcaseGraph/FromScripts/Saved/Logs/ShowcaseBehavior.log)

### P4 设计记录

**03 · 明确普通函数图转换规则。** [蓝图函数图双向转换方案](BlueprintScript-蓝图函数图双向转换方案.md)已覆盖节点映射、编辑器补全、增量更新和验收用例。本项仅验收设计，以下实现和测试仍待完成。

### P3 编译验证

固定 TypeScript 5.9.3，解析装饰器并生成资产描述。已核对 BP_P1 的类型、接口和字段默认值。

从同一文件生成 JS。实例仅初始化私有计数，组件与 Speed 无副本，普通方法不进入绑定清单。

用 6 个错误样例验证行列定位和失败后保留上次资产描述。

### P4 资产转换与样例记录

2026-12-17 组件相对变换按轴双向读写。位置和缩放使用 X、Y、Z，旋转使用 Pitch、Yaw、Roll。只导出与基准不同的轴，删除覆盖恢复基准。UE 5.9 主工程编译通过，P2 + P4 回归 6/6，覆盖本类位置随改名和换型保留、子类旋转与缩放覆盖及移除。

2026-12-17 离线目录回归追加验证。旧资产初次改名缺少继承映射，预检拒绝并未写盘。改为批次开始时采集组件身份和原始描述后，父类 Pivot → Arm 同时更新本类 Mesh 与子类 Probe 的 attachTo，保留注释及 Mount Socket。重新启动后导入和导出各 3 个目标均 NO CHANGE。最终主工程 P2 + P4 通过 6/6。

2026-12-17 组件验证范围包括本类 SCS 节点、蓝图组件类型、挂接到 C++ 默认子对象和父蓝图节点。改名保留节点身份。换型仅迁移共同基类可编辑且非默认的属性，类型独有数据不迁移。未扫描未加载的所有外部资产引用。批量改名请将依赖子蓝图一并纳入。

2026-12-17 UE 5.9 隔离工程从单个脚本创建含接口与 Count 的蓝图，目录创建带组件的父蓝图和覆盖 Speed 的子蓝图。重启后 3 个目标均 NO CHANGE。Node 测试 6/6。

2026-12-17 在 Saved/BSHand17 保留原输入副本后，单目标补建 1 个 TS，目录补建另 2 个。重新导入 3 个目标均 NO CHANGE。UE.MissingClass 在预检阶段拒绝，未生成资产。

2026-12-17 主工程 DLL 被 Rider 调试会话占用。Saved/BSHand17 隔离编译、编辑器回归和离线复核通过。BP_P1 副本预览 Count → Amount，反向导出恢复 Count 和 this.Count，保留中文行注释、行尾注释、空格及 0.30。主工程 TS 已迁移，磁盘蓝图未修改。

使用装饰器与 AST 识别手写源码，移除脚本 GUID、哈希和生成区域标记。2026-12-17 Node 测试 5/5，验证局部修改、注释、排版、旧标记迁移、显式改名和歧义拒绝。BP_P1 无标记脚本编译通过。

2026-12-17 隔离 UE 5.9 工程 P2 + P4 通过 5/5。脚本 Count → Amount，蓝图 Amount → Count，内部 GUID 不变，注释、缩进和 0.30 原文完全恢复。显式 renameFrom 同时换型通过，Node 验证歧义拒绝。

2026-12-17 修复验证环境缺失的 npm 依赖。Node 24.14.0、npm 11.9.0 执行 `npm ci --ignore-scripts`，安装 TypeScript 5.9.3。`npm test` 通过 7/7，UE `BlueprintScript.P4.Variables` 成功 1/1。UE 测试记录 2 条类型转换诊断警告，失败和未运行均为 0。

2026-12-17 完成插件依赖审计并加固 Node 工具入口。Node.js 18+ 与 TypeScript 精确版本由统一检查器核验，编辑器在调用前检查工具与本地依赖，Node 不在 PATH 时显示启动提示。UE 5.9 隔离工程插件构建通过，`BlueprintScript.P4.Variables` 成功 1/1，记录 2 条类型转换诊断警告，失败和未运行均为 0。

2026-12-16 UE 5.9 Editor 构建成功，P2 + P4 通过 5/5，含 UE 侧新增 bool、改 double 和删除。Node 测试通过 4/4。真实 BP_P1 写入 Count 0.3 与 Speed 1160，跨进程导入、导出均为 NO CHANGE。Saved/VariableRoundTrip_f2d5f4ae 从旧蓝图和原脚本备份重放，自动回写后 TS 哈希与项目一致。未验证所有未加载资产中的外部引用。

确定一一对应与确定性重建的验收规则，见实施方案 5.0。

2026-12-17 编辑器和离线导入共用 ImportActor，规范描述包含函数签名。UE 5.9 编译通过，P2 + P4 通过 7/7，Node 通过 10/10。[隔离测试](../Tools/TestBlueprintRoundTrip.ps1) 在四份新工程中只传入 TS 或 uasset，核对两次生成的反射描述、接口、组件挂接、位置、父类引用、零值覆盖和手写函数。两个脚本按字节恢复。三轮六个独立进程均使用 -Apply，12 次 NO CHANGE，文件 SHA-256 和写入时间均未变。

范围为当前多行格式、统一 CRLF 的父子 Actor。蓝图编辑器元数据保存导入的源码，旧资产缺少记录时无法恢复手写函数体。旧单行 overrides 自动展开，混合换行会统一。尚未验证任意图逻辑、外部引用身份与运行时行为等价。

验证结构导出、标量往返、继承重置和父组件首次覆盖。

验证离线导入可按文件和目录匹配蓝图。

2026-12-16 UE 5.9 编译通过。ExportBlueprintScript.ps1 支持按资产和目录反向导出。Saved/ExportTestP4 隔离验证目录补建、单资产更新、保留手写方法、备份哈希一致及重复预览 NO CHANGE。项目原始蓝图和脚本哈希未变。

本类标量变量新增、删除、换型和保留 GUID 改名。2026-12-16 UE 5.9 P2 + P4 通过 5/5。Variables 覆盖 Count float 0.3、新名 Amount、int32 12、UE 反向改名、非法值拒绝、删除恢复原文，各脚本结构操作连续三轮往返。

本类组件增删、保留节点 GUID 改名、换型、挂接和 Socket 双向修改。2026-12-17 主工程 UE 5.9 BlueprintScript.P4.Components 通过，覆盖 Box → Sphere、保留相对位置与手写注释、删除后恢复默认根。

同一用例验证 Character 原生根、父蓝图 Boom、子类 Handle 在两种父节点间切换。拒绝循环挂接和覆盖继承根节点。

2026-12-17 主工程 P2 + P4 通过 6/6，Node 通过 7/7。新增组件蓝图类型路径、父节点改名更新已加载子类挂接、阻止删除被子节点引用的父组件。Saved/BSHand17 写入父子资产后跨进程双向预览，3 个目标均 NO CHANGE。

2026-12-17 支持 TS `@BS.Function` 函数图新增、删除、改名和稳定 GraphGuid。UE 5.9 自动化覆盖函数引用保护、离线 schema 创建和签名反射。两个独立 Editor 进程间保存并重载 Blueprint，GraphGuid 与函数所有权元数据保持一致。Node 8/8，主工程 Editor 构建通过。Win64 Editor P2 + P4 回归 7/7 通过，记录 4 条警告，失败和未运行均为 0。

2026-12-17 蓝图保存与反向导出的继承属性逐行写入，组件按名称分组，变换按轴逐行写入。UE 5.9 回归覆盖多个组件、单轴修改、旧单行脚本加载和再次导出、删除覆盖恢复继承默认值。四个 TS 示例编译通过，两个资产结构示例通过同批离线创建预检。Node 回归通过 10/10，覆盖覆写及接口清单和生成 JS 的模拟执行。[示例索引](../Plugins/BlueprintScript/README.md#脚本示例)

2026-12-17 示例合并成 `BlueprintScriptExamples` 下的两个绑定脚本和两个父子蓝图资产。独立 UE 进程重载验证接口、函数签名、组件挂接、BeginPlay 到自定义事件、子事件到父实现的连接及默认值覆盖。两项离线导入预览和两项导出预览均为 NO CHANGE。两个脚本编译通过，Node 回归 10/10，UE 示例验证与 P2 + P4 回归 8/8。[示例索引](../Plugins/BlueprintScript/README.md#脚本示例)

2026-12-17 复杂属性往返与多级继承传播。UE 5.9 P2 + P4 通过 8/8，Node 11/11。Inheritance 验证逐轴跟随、空容器与空引用、覆盖重置、兄弟隔离和非法整数拒绝。隔离父、子、孙、兄弟 4 个蓝图重建后，修改父类向量与数组，重启先导出 4 项无差异。随后三轮跨进程往返 24 次 NO CHANGE，SHA-256 与写入时间不变。编辑器传播至已加载派生类，离线持久化限定于选定批次。[支持类型与示例](../Plugins/BlueprintScript/README.md#复杂属性和继承)

2026-12-17 完成方案修订，明确三类成员、组件属性表及保存回调保护的边界与验收用例。仅文档完成。

2026-12-18 三类成员与组件表。Node 13/13，UE 5.9 隔离工程 P2 + P4 通过 8/8。四个 Actor 冷重建保留手写逻辑，三轮 24 次 NO CHANGE。主工程 DLL 被 Rider 调试会话占用，未更新。Override 方法保留实现与绑定描述，实际运行分发归 P5。未批量迁移旧脚本。

2026-12-18 完成 Actor 类资产的代码路径审计与 TS 规划器探查，记录各类元素的表达、当前覆盖范围、风险和验收动作。UE 5.9 主工程编译成功，Node 回归 13/13，P2 + P4 回归 8/8。后续逐项完成审计中新列出的 UE 保存与重建验证。[Actor 类资产转换审计](BlueprintScript-插件实施方案.md#actor-类资产转换审计)

2026-12-18 迁移父子 Actor 示例和 BP_P1 的绑定脚本。继承属性和组件使用类体内的 `@BS.Override()`，本类组件用组件表，覆写方法去掉旧声明者参数。三份脚本各自编译通过，Node 13/13，UE 离线导入和导出分别 3 项 NO CHANGE，预览前后脚本与资产哈希一致。

**保护脚本仍在使用的变量。** 恢复父脚本的 `interactionCount` 声明。导出发现待移除的反射字段仍被本类方法通过 `this.字段` 访问时报告冲突。2026-12-18 Node 回归 15/15，覆盖这一保护和父子脚本编译。

**接好隔离父子样例的业务节点。** 父蓝图加入 BeginPlay、清零、接口累加、距离计算和 Mesh 隐藏的节点与连线。子蓝图接上父事件和父接口实现。2026-12-18 两份隔离资产通过编译并保存。

**从两份 TS 重建样例资产。** 2026-12-18 在隔离工程从空 `Content` 重建父子蓝图，离线导入输出两项 `CREATED`。运行验证见下列待办。[重建日志](../Saved/BlueprintScript/ShowcaseGraph/FromScripts/Saved/Logs/AllThings.log)

**迁移主工程的父子样例图表。** 原有两组样例的资产和脚本与建立隔离样例时的 SHA256 一致。备份原文件后迁入已验证的两组资产和结构化脚本，补齐父类反射字段 `interactionCount` 以及子类 `ProbeInteract` 声明。原有其他成员、组件及私有方法均保留。主工程回导两项 `NO CHANGE`，四个文件的 SHA256 和修改时间保持一致。[回导日志](../Saved/Logs/BlueprintScriptStructuredMainRoundTrip.log)

### P6 图表恢复记录

**导出 UE 原生图数据到 TS 的原型。** `@BS.GraphData` 保存节点复制文本，记录节点类型、位置、引脚、默认值和 `LinkedTo`。事件图和构造脚本随类声明，有对应方法的函数、覆写和接口图随方法声明。Node 回归验证装饰器位置、手写方法保留和运行时 JS 擦除。

**恢复函数图并跳过相同图数据。** 2026-12-18 UE 5.9 的 `BlueprintScript.P4.Graphs` 基础用例验证导入后的节点位置、引脚和执行线，以及重复导入时节点数量相同、包保持干净。同轮 P2 + P4 回归 10/10，随后包含扩展断言的 Editor 构建通过。[UE 回归日志](../Saved/Logs/BlueprintScriptGraphsP2P4.log)

**确定结构化图表方案。** 每个实际 UE 图窗口对应一张类似 Lua table 的 TS 对象表，事件图容纳多个事件，函数及函数形式的接口实现各有独立图表。以 UE 节点类及反射签名为基准，保留有效属性、位置、引脚默认值和连线。方案包含构造脚本入口、事件图和接口图示例。[实施方案 5.4](BlueprintScript-插件实施方案.md#54-蓝图图表的结构化表示与无差异加载方案)

**实现基础结构化图表导出。** 每个 UE 图窗口使用一张 `nodes`、`links` 表。已验证最小 `UserConstructionScript` 入口、同一事件图的多个事件、独立函数和接口函数的导出。父子样例共 8 张图均导出为结构化表。反射可重建的标准引脚由 UE 生成，不能完整表示的节点和属性通过原生节点文本保留。[导出日志](../Saved/Logs/BlueprintScriptStructuredShowcaseLatest.log)

**实现基础结构化图表恢复。** 基础节点包含入口、返回、原生及自定义事件、函数调用、父类函数调用、变量读取与写入、分支。恢复节点坐标、必要的引脚默认值、用户定义的简单引脚和连线。无效引脚引用在修改图前拒绝。2026-12-18 主工程 Editor 构建成功，Node 回归 16/16，最新 UE `BlueprintScript.P4.Graphs` 与 `BlueprintScript.P4.GraphWindows` 2/2 成功，无警告及失败，覆盖默认值修改、执行与数据连接、事件和接口执行及原生文本兼容。[UE 回归日志](../Saved/Logs/BlueprintScriptStructuredGraphsLatest.log)

**基础图面和逻辑差异处理。** 布局变化保留原节点对象及 GUID，不触发蓝图编译。基础逻辑变化重建节点，恢复可以匹配的节点与引脚 GUID。重复导入相同图表保持包干净，父子示例的主工程回导无文件写入。[主工程回导日志](../Saved/Logs/BlueprintScriptStructuredMainRoundTrip.log)

### P7 编辑器记录

2026-12-17 查找栏置于脚本编辑区上方，状态日志可选中复制。UE 5.9 主工程构建通过，`BlueprintScript.P2.InlineEditor` 成功 1/1，失败、警告和未运行均为 0。

2026-12-17 编辑器启动与关闭钩子改用 UE 5.9 推荐的 `GetOnPostEngineInit` API。主工程构建通过，`BlueprintScript.P0.ActorTab` 与 `BlueprintScript.P2.InlineEditor` 成功 2/2，失败、警告和未运行均为 0。

2026-12-18 修复长脚本滚动后的行号和折叠箭头截断。左栏依据正文的 Slate 行布局绘制可见行并定位点击。UE 5.9 隔离工程构建通过，P2 + P4 成功 9/9。新增 `BlueprintScript.P2.ScriptGutter` 验证 125% 缩放、横向和纵向滚动后第 122 行的行号、折叠箭头和点击定位，警告和错误均为 0。

### P2 固定路径验收

2026-12-16 · 当前配置为 `Scripts` 与 `Script`。DefaultBinding 覆盖自动生成开关、点分名称、目录与后缀切换后恢复、含脚本与无脚本复制、移动改名和目标冲突。InlineEditor 覆盖文件消失及重新发现。离线目录预览匹配 `BP_P1_Script.ts` 与 `/Game/BlueprintScriptTests/BP_P1`，结果无差异。删除蓝图保留源文件。

### 历史测试统计

| 日期 | 验证范围 | 发现 | 执行 | 通过 | 失败 | 跳过 |
|---|---|---:|---:|---:|---:|---:|
| 2026-12-17 | Win64 Editor P2 + P4 函数同步回归 | 7 | 7 | 7 | 0 | 0 |
| 2026-12-16 | Win64 Editor 折叠按钮合并回归 | 7 | 7 | 7 | 0 | 0 |
| 2026-12-16 | Win64 Editor 脚本内存副本与保存同步回归 | 7 | 7 | 7 | 0 | 0 |
| 2026-12-16 | Win64 Editor 更名与脚本风格回归 | 6 | 6 | 6 | 0 | 0 |
| 2026-12-16 | Win64 Editor 主工程离屏回归 | 6 | 6 | 6 | 0 | 0 |
| 2026-12-15 | P1 Game 独立探针 | 1 | 1 | 1 | 0 | 0 |

编辑器回归包含 `AllThings.Startup.Editor`、`BlueprintScript.P0.ActorTab`、`BlueprintScript.P1.PIE`、`BlueprintScript.P2.DefaultBinding`、`BlueprintScript.P2.InlineEditor`、`BlueprintScript.P2.Session`。P4 的部分继承和组件断言在 DefaultBinding 中，折叠断言在 InlineEditor 中。未选入该轮的阶段不计入通过或跳过。

重命名前（2026-12-16 09:52）的编辑器回归记录为 `Saved/Logs/AllThings-backup-2026.12.16-09.52.24.log`，当时用例名为 `ScriptBlueprint.*`。历史 Game 验证来自 `Saved/Automation/ScriptBlueprintGame/index.json`。编辑器回归报告位于 `Saved/Automation/BlueprintScriptEditorRegression/index.json`，以下筛选条件用于复测当前编辑器组。

```text
Automation RunTests AllThings.Startup+BlueprintScript.P0+BlueprintScript.P1.PIE+BlueprintScript.P2
```

### 编辑器、离线工具与编译记录

**2026-12-16 更名与脚本风格**　插件目录、模块、类、配置节、测试资产路径及文档统一改为 BlueprintScript，装饰器命名空间与生成标记缩写统一改为 BS。生成脚本、示例和编辑器回写统一使用 Tab 缩进，每个变量和函数之间空一行，脚本页 Tab 键插入制表符。Tools/TypeScript 下 `node --test compiler.test.cjs` 通过 3/3，BP_P1_Script.ts 编译成功。Win64 Editor 构建通过，`BlueprintScript.Fixture.Create` 通过并重建 `/Game/BlueprintScriptTests/BP_P1`；编辑器回归筛选发现并执行 6 项，6 项成功（4 项无警告，2 项为预期日志警告），失败和跳过均为 0。更名后的 Game 打包探针未重跑。

**2026-12-16 脚本内存副本与保存同步**　脚本文档改为蓝图会话中的内存副本；脚本名称后的 `*` 表示未保存修改。保存脚本会写回 TS 并应用到内存蓝图，但不保存磁盘蓝图；保存蓝图会将蓝图生成区域写回内存与磁盘脚本。移除了脚本页重复的加载按钮和“仅一级”折叠按钮。新增 `BlueprintScript.P2.SaveSync`，覆盖保存蓝图同步脚本、关闭重开脚本页后内存副本保留、保存脚本只更新磁盘脚本与内存蓝图、保存蓝图同时更新内存与磁盘脚本。Win64 Editor 构建通过；编辑器回归筛选发现并执行 7 项，7 项成功（5 项无警告，2 项为预期日志警告），失败和跳过均为 0。报告位于 `Saved/Automation/BlueprintScriptEditorRegression/index.json`。Game 打包探针未重跑。

**2026-12-16 折叠按钮合并**　“全展开”和“全折叠”合并为单个按钮：当前存在折叠代码时显示“全展开”，全部展开后显示“全折叠”，点击后按当前状态展开全部或折叠全部代码块。InlineEditor 增加对应的展开/折叠断言。Win64 Editor 构建通过；编辑器回归筛选发现并执行 7 项，7 项成功（5 项无警告，2 项为预期日志警告），失败和跳过均为 0。

**离线专项**　独立副本中已验证预览不写盘、单文件导入将 Speed 从 120 改为 347、生成备份、重新启动后递归目录预览无差异。目录样例只含一个绑定目标。多资产中途失败的全批次回滚尚未实现。

**2026-12-16 P3**　Windows、Node 25.9.0、TypeScript 5.9.3。插件 Tools/TypeScript 下 npm test 通过 3/3，覆盖 Actor 示例的 JS 实例与清单、父类覆盖零值、六类诊断与失败保护。另成功编译项目 BP_P1_Script.ts。运行测试使用 Node 模拟 UE 类，未接入 PIE。


新版功能脚本替换与回归：BP_ActorFeatureShowcase 和 BP_ActorFeatureChild 已按原名及原路径从脚本重建并覆盖，旧资产保留在 Saved/RoundTrip/PageBuild/BeforeReplacement/Content。Node 编译器测试 31/31。两份蓝图的脚本导出和导入预览均为 NO CHANGE。带中断循环和可变长度整数 Select 暂不在本版可读样例内，根因为 UE 动态引脚重建约束。其余已支持的分支、switch、静态 Select、Sequence、循环和函数引用仍体现在样例中。
