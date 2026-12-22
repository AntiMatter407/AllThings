declare module "ue" {
	export class ScriptNetworkProbe extends Actor {
		readonly Score: number;
		ScriptValue: number;
		DoubleValue(value: number): number;
		Calculate(value: number): number;
		RequestScore(value: number): void;
		ScoreChanged(value: number): void;
		ServerSubmit(value: number): void;
	}
	export interface BlueprintScriptProbe { ProbeInteract(Delta: number): number }
	export const BlueprintScriptProbe: Function;
}
