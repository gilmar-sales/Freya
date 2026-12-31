# Application

How Freya is structured from an application's point of view: the app class
and its lifecycle, how components are built, which services you can resolve,
and how input and UI reach your code.

## Suggested reading order

1. [Core](core.md): `AbstractApplication`, the renderer, the frame path, lights and shadows.
2. [Services](services.md): which services are scoped per window and which are singletons.
3. [Builders](builders.md): the builder pattern and `FreyaExtension` hooks.
4. [Events](events.md), [Screen UI](ui.md) and [Platform](platform.md) when you handle input, draw UI or touch the OS.

[Containers](containers.md) is internal. It is documented for contributors and
is not part of the public API.
