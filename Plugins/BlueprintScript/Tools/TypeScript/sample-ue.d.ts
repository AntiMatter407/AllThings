// Minimal standalone declarations for P3. Replace with project typings for other classes.
declare module "ue" {
	export class Object {}
	export class Actor extends Object {
		readonly InitialLifeSpan: number;
		bCanBeDamaged: boolean;
		readonly bReplicates: boolean;
		readonly bReplicateMovement: boolean;
		bAlwaysRelevant: boolean;
		readonly bOnlyRelevantToOwner: boolean;
		readonly NetDormancy: number;
		NetUpdateFrequency: number;
		SpawnCollisionHandlingMethod: number;
		readonly PrimaryActorTick: object;
		readonly ReplicatedMovement: object;
		ReceiveBeginPlay(): void;
	}
	export class AIController extends Actor {}
	export class Pawn extends Actor {}
	export class Character extends Pawn {}
	export class ActorComponent extends Object {}
	export class SceneComponent extends ActorComponent { SetHiddenInGame(NewHidden: boolean, PropagateToChildren?: boolean): void }
	export class BoxComponent extends SceneComponent {}
	export class SphereComponent extends SceneComponent {}
	export class StaticMeshComponent extends SceneComponent {}
	export interface BlueprintScriptProbe { ProbeInteract(Delta: number): number }
	export const BlueprintScriptProbe: Function;
}
