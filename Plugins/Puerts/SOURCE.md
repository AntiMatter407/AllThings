# Puerts for BlueprintScript

上游为 [Tencent/puerts](https://github.com/Tencent/puerts/tree/928e7056e93e99bfd28181911fd743fd20f58f08/unreal/Puerts)，固定提交 `928e7056e93e99bfd28181911fd743fd20f58f08`。使用该提交内的 QuickJS 后端和内嵌 C 源码。保留上游 LICENSE 及各源码头部的许可声明。

本地仅引入 ScriptEnv、PapiQuickjs、ParamDefaultValueMetas、CSharpParamDefaultValueMetas 和 Content/JavaScript/puerts。插件描述文件只启用所需模块。宿主项目不需要 V8、Node.js 运行库或外部下载的脚本引擎二进制。

升级时保留以下适配，并复跑 BlueprintScript 的 P1 验证。

- ScriptEnv.Build.cs 将引导脚本作为 UFS 依赖暂存，避免构建时写入宿主的 Content、Typing 目录。BlueprintScript 的加载器从插件目录读取。
- ParamDefaultValueMetas.Build.cs 去除 Launcher UE 5.9 缺失的旧 UHT 头文件目录。
- CSharpParamDefaultValueMetas.cs 优先读取 CPP_Default_ 元数据，排除与 Comment 参数同名的文档注释，转义 C++ 字符串中的反斜线、引号和换行。否则 UE 5.9 生成的 InitParamDefaultMetas.inl 会出现跨行字符串。
