// Minimal standalone declarations for P3. Replace with project typings for other classes.
declare module "ue" {
    export class Object {}
    export class Actor extends Object { ReceiveBeginPlay(): void }
    export class AIController extends Actor {}
    export class SceneComponent extends Object {}
    export class StaticMeshComponent extends SceneComponent {}
    export interface ScriptBlueprintProbe {}
}
