// P8 转换验收输入。BS 动画声明采用拟议语法。
import * as UE from "ue";

const Character = "/Engine/Tutorial/SubEditors/TutorialAssets/Character/";
const Assets = {
    skeleton: Character + "TutorialTPP_Skeleton.TutorialTPP_Skeleton",
    idle: Character + "Tutorial_Idle.Tutorial_Idle",
    walk: Character + "Tutorial_Walk_Fwd.Tutorial_Walk_Fwd",
    speedBlend: Character + "NewBlendSpace1D.NewBlendSpace1D",
} as const;

@BS.AnimBlueprint({ skeleton: Assets.skeleton })
export default class ABP_AnimationShowcase extends UE.AnimInstance {
    @BS.AnimGraph()
    AnimGraph(): BS.Pose {
        const locomotion = BS.saveCachedPose("LocomotionPose", this.Locomotion());
        const direct = BS.useCachedPose(locomotion);
        const montage = BS.slot(BS.useCachedPose(locomotion), "DefaultSlot");
        return BS.blendByBool({ active: false, whenTrue: direct, whenFalse: montage });
    }

    @BS.StateMachine()
    private Locomotion(): BS.Pose {
        return BS.stateMachine({
            entry: this.Idle,
            states: [this.Idle, this.Move],
            transitions: [
                BS.transition(this.Idle, this.Move, { rule: this.CanAdvance, blend: { duration: 0.2 } }),
                BS.transition(this.Move, this.Idle, { rule: this.Hold, blend: { duration: 0.15 } }),
            ],
        });
    }

    private Idle(): BS.Pose {
        return BS.sequencePlayer(Assets.idle);
    }

    private Move(): BS.Pose {
        return this.Gait();
    }

    @BS.StateMachine()
    private Gait(): BS.Pose {
        return BS.stateMachine({
            entry: this.Walk,
            states: [this.Walk, this.SpeedBlend],
            transitions: [
                BS.transition(this.Walk, this.SpeedBlend, { rule: this.CanAdvance, blend: { duration: 0.2 } }),
                BS.transition(this.SpeedBlend, this.Walk, { rule: this.Hold, blend: { duration: 0.15 } }),
            ],
        });
    }

    private Walk(): BS.Pose {
        return BS.sequencePlayer(Assets.walk);
    }

    private SpeedBlend(): BS.Pose {
        return BS.blendSpacePlayer(Assets.speedBlend, 0);
    }

    private CanAdvance(): boolean {
        return true;
    }

    private Hold(): boolean {
        return false;
    }
}
