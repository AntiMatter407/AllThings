import * as UE from "ue";
import { BS } from "blueprintscript";

@BS.Blueprint()
@BS.ClassSettings({"categoryOrder":["默认","Probe","复制","渲染","Actor","碰撞","HLOD","世界分区","变换","游戏","输入","None","事件图表"]})
export default class BP_ScriptNetworkProbe_Script extends UE.ScriptNetworkProbe {
    // #region Components
    @BS.RootComponent()
    DefaultSceneRoot!: UE.SceneComponent;

    @BS.Component({ attachTo: "DefaultSceneRoot" })
    StaticMesh!: UE.StaticMeshComponent;
    // #endregion

    // #region Variables
    @BS.Field()
    private changes = 0;
    // #endregion

    // #region Functions
    @BS.Method()
    override Calculate(value: BS.int32): BS.int32 {
        return this.DoubleValue(value) + 1;
    }

    @BS.Method()
    override RequestScore(value: BS.int32): void {
        console.log(`[RequestScore] 发送请求，Value = ${value}`);
        this.ServerSubmit(value);
					this.Test();
    }

    @BS.Method()
    override ScoreChanged(value: BS.int32): void {
        this.ScriptValue = value + ++this.changes;
        console.log(`[ScoreChanged] Score = ${value}, ScriptValue = ${this.ScriptValue}`);
    }

		@BS.Method()
    Test(): void {
        console.log(`[Test] 测试`);
    }
    // #endregion
}
