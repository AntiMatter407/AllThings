# AllThings BlueprintScript 测试

在项目根目录执行 `node --test Tests/BlueprintScript/compiler.test.cjs`。

### 脚本覆写与网络复制

在编辑器控制台执行 `Automation RunTests BlueprintScript.P5.Network`。需要 Node.js 和已构建的 AllThingsEditor。测试会编译 `Scripts/BlueprintScriptTests/BP_ScriptNetworkProbe_Script.ts`，启动同进程监听服务器和一个客户端，插件在 Actor 初始化前自动绑定两个不同蓝图类，测试代码和 Actor 均无需调用绑定接口。普通 PIE 请放置 `BP_ScriptNetworkProbe` 蓝图。无 Owner 时由权威端本地提交，验证客户端 RPC 时需在服务端生成并指定远程玩家控制器为 Owner。

客户端的 `RequestScore(50)` 脚本调用原生 Server RPC。服务器调用 `Calculate` 的脚本覆写，通过反射函数 `DoubleValue` 得到 100，再加 1。服务器写入复制属性 `Score` 并发送客户端回执和组播。服务器主动触发 `ScoreChanged`，客户端在 `OnRep_Score` 中触发同一事件。两端脚本分别递增私有计数，将本地非复制属性 `ScriptValue` 写成 102。RPC 传输和所有权检查由 UE 处理，脚本覆写普通事件和 BlueprintNativeEvent。
