declare module "scriptblueprint" {
    export namespace SB {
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
        function Property(options?: Options): PropertyDecorator;
        function RootComponent(): PropertyDecorator;
        function Component(options?: { attachTo?: string }): PropertyDecorator;
        function Dispatcher(): PropertyDecorator;
        function Function(options?: Options): MethodDecorator;
        function Event(options?: Options): MethodDecorator;
        function Override(owner: Owner): MethodDecorator;
        function Implement(type: unknown): MethodDecorator;
        function Bind(target: unknown, name: string): MethodDecorator;
        function Graph(options: {description: string}): MethodDecorator;
    }
}
