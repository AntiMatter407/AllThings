# AllThings C++ 目录约定

- 主工程 `Source/AllThings` 和 `Source/AllThingsEditor` 按功能组织目录。同一类的 `.h` 与 `.cpp` 放在一起，默认不建 `Public`、`Private` 目录。
- `Plugins` 下自研插件按模块划分 `Public` 与 `Private`。对外头文件放 `Public`，内部头文件与实现放 `Private`。第三方插件沿用上游布局。

## 计划同步

- 开始或继续已有计划前，先按 `.agents/skills/plan/SKILL.md` 的刷新流程同步 git 远端进度。刷新不提交、不推送，推送由人工决定。
