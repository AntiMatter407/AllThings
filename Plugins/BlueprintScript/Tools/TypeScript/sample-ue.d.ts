// Minimal standalone declarations for P3. Replace with project typings for other classes.
declare module "ue" {
	export class Object {}
	export class Actor extends Object {
		InitialLifeSpan: number;
		ReceiveBeginPlay(): void;
	}
	export class AIController extends Actor {}
	export class ActorComponent extends Object {}
	export class SceneComponent extends ActorComponent { SetHiddenInGame(NewHidden: boolean, PropagateToChildren?: boolean): void }
	export class BoxComponent extends SceneComponent {}
	export class SphereComponent extends SceneComponent {}
	export class StaticMeshComponent extends SceneComponent {}
	export interface BlueprintScriptProbe { ProbeInteract(Delta: number): number }
	export const BlueprintScriptProbe: Function;
}
