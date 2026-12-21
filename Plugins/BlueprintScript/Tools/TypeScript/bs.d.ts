declare module "blueprintscript" {
	export namespace BS {
		type int32 = number;
		type float = number;
		type double = number;
		type Name = string;
		type SoftObject = string | null;
		type Vector = { X?: number, Y?: number, Z?: number };
		type Rotator = { Pitch?: number, Yaw?: number, Roll?: number };
		type LinearColor = { R?: number, G?: number, B?: number, A?: number };
		type Set<T> = T[];
		type Map<T, K extends string | number = string> = Record<K,T>;
		type Struct<Path extends string> = string | Record<string, unknown>;
		type Enum<Path extends string> = string;
		type Object<Path extends string> = string | null;
		type Class<Path extends string> = string | null;
		type Ref<T> = T;
		type Out<T> = T;
		type Options = { flags?: string[], category?: string, editable?: boolean, tooltip?: string, readOnly?: boolean, private?: boolean,
			replicated?: boolean, repNotify?: string, replicationCondition?: string, exposeOnSpawn?: boolean, clampMin?: number, clampMax?: number };
		type Owner = { source: "Native" | "Parent" };
		function Native(type: Function): Owner;
		function Parent(type: Function): Owner;
		const Self: unique symbol;
		function Blueprint(options?: { overrides?: object }): ClassDecorator;
		function ClassSettings(options: {
			description?: string; category?: string; displayName?: string; namespace?: string;
			hideCategories?: string[]; categoryOrder?: string[]; runOnDrag?: boolean; runInSequencer?: boolean;
			abstract?: boolean; constant?: boolean; deprecated?: boolean;
			interfacePaths?: Record<string,string>; parentPath?: string;
		}): ClassDecorator;
		type GraphNode = {
			type: string;
			member?: string;
			owner?: string;
			pos?: [number, number];
			defaults?: Record<string, string | number | boolean | null | { object?: string | null; text?: string; value?: string }>;
			pins?: Record<string, { direction: "in" | "out", type: string }>;
			state?: "enabled" | "disabled" | "developmentOnly";
			comment?: string;
			size?: [number, number];
			properties?: Record<string, unknown>;
		};
		function GraphData(graph: {
			kind?: "event" | "construction" | "function" | "override" | "interface" | "macro" | "subgraph";
			name?: string;
			parent?: string[];
			owner?: string;
			schema?: string;
			nodes: string | Record<string, GraphNode>;
			links?: Record<string, string | string[]>;
		}): ClassDecorator & MethodDecorator;
		function Defaults(owner: Owner, values: object): ClassDecorator;
		function ComponentDefaults(owner: Owner | typeof Self, name: string, values: object): ClassDecorator;
		function Property(options?: Options & { renameFrom?: string }): PropertyDecorator;
		type ComponentOptions = { renameFrom?: string, classPath?: string };
		function RootComponent(options?: ComponentOptions): PropertyDecorator;
		function Component(options?: ComponentOptions & { attachTo?: string, socket?: string }): PropertyDecorator;
		function Dispatcher(): PropertyDecorator;
		function Function(options?: Options & { renameFrom?: string }): MethodDecorator;
		function Event(options?: Options): MethodDecorator;
		function Override(owner?: Owner): MethodDecorator & PropertyDecorator;
		function Field(): PropertyDecorator;
		function Method(): MethodDecorator;
		function Implement(type: unknown): MethodDecorator;
		function Bind(target: unknown, name: string): MethodDecorator;
		function Graph(options: {description: string}): MethodDecorator;
	}
}
