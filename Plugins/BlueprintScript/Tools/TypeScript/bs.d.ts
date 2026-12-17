declare module "blueprintscript" {
	export namespace BS {
		type int32 = number;
		type float = number;
		type double = number;
		type Ref<T> = T;
		type Out<T> = T;
		type Options = { flags?: string[], category?: string, editable?: boolean };
		type Owner = { source: "Native" | "Parent" };
		function Native(type: Function): Owner;
		function Parent(type: Function): Owner;
		const Self: unique symbol;
		function Blueprint(options?: { overrides?: object }): ClassDecorator;
		function Defaults(owner: Owner, values: object): ClassDecorator;
		function ComponentDefaults(owner: Owner | typeof Self, name: string, values: object): ClassDecorator;
		function Property(options?: Options & { renameFrom?: string }): PropertyDecorator;
		type ComponentOptions = { renameFrom?: string, classPath?: string };
		function RootComponent(options?: ComponentOptions): PropertyDecorator;
		function Component(options?: ComponentOptions & { attachTo?: string, socket?: string }): PropertyDecorator;
		function Dispatcher(): PropertyDecorator;
		function Function(options?: Options & { renameFrom?: string }): MethodDecorator;
		function Event(options?: Options): MethodDecorator;
		function Override(owner: Owner): MethodDecorator;
		function Implement(type: unknown): MethodDecorator;
		function Bind(target: unknown, name: string): MethodDecorator;
		function Graph(options: {description: string}): MethodDecorator;
	}
}
