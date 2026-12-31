# Screen UI

Freya’s game UI is **not** Dear ImGui (ImGui stays in examples for
debug tools). Use `Renderer::GetUiContext()` (main-thread widgets) and
`GetUiDraw()` (thread-safe screen-space quads).

Drawn by the `ScreenUi` frame stage after `BillboardUi`, into the LDR
swapchain / viewport.

Pointer hit-tests use framebuffer pixel space (same as `Begin`'s
`fbExtent`). When the host draws into an offscreen RT shown inside another
UI (editor viewport), remap the cursor and call
`SetPointerFramebuffer(fbX, fbY)` after `PumpEvents` / before `Begin`.

```cpp
auto& ui = mRenderer->GetUiContext();
ui.Style().font = &font; // FontAtlas from TexturePool
// Optional: ui.SetPointerFramebuffer(fbX, fbY);
ui.Begin(dt, { width, height });

ui.BeginAnchor(fra::UiAnchor::TopLeft, { 24, 24 });
ui.Label("HP");
ui.ProgressBar(hp01, { 220, 18 });
ui.EndAnchor();

if (ui.BeginModal("pause", { 480, 320 })) {
    if (ui.Button("Resume")) { /* ... */ }
    ui.EndModal();
}

ui.End();
```

## 3D model preview (`UiModelPreview`)

Embed a deferred + shadows (+ skinned) panel without
`SetViewportTarget` (that path redirects the whole scene for ImGui).

1. Create `fra::UiModelPreview(windowServices, *texturePool, {512,512})`.
2. Fill `PreviewScene()` (skinned instances use `boneOffset` /
   `UploadBoneMatrices` on the shared `BoneMatrixResources`).
3. `renderer->AddModelPreview(preview)` — `ModelPreviewFrameStage` runs
   **before** `ScreenUi`. Call `renderer->RemoveModelPreview(preview)`
   to detach it (e.g. on shutdown), before destroying the preview.
4. Live sample: `ui.ModelPreview(id, preview->Texture(), size, preview)`.
   Pass `drawFrame = false` as a fifth argument to skip the `FrameBg` rect
   and border, so a transparent preview shows the panel behind it.
5. Static HUD photo: `preview->CaptureSnapshot(*pool, {96,96})` →
   owned `TextureHandle` (survives after removing the preview).

Generic static textures still use `CreateTextureFromFile` /
`CreateTextureFromMemory`.

Orbit (`UiModelPreviewOrbit`): drag button, sensitivity, yaw/pitch
clamps, distance, optional `autoRotate`. `FeedMouse*` / `SetOrbit` are
UI-thread; `Record` is render-thread only.
`Orbit()` returns a synchronized copy: edit it and call `SetOrbit(copy)`.
It no longer exposes a mutable reference to render-thread state.

Camera (extra `UiModelPreviewOrbit` fields): `orthographic` +
`orthoHeight` (visible world height; width follows the aspect), `up`, and
optional `customView` / `customProjection`. Custom matrices bypass the
orbit; either one may be set alone. `customProjection` must already use
the Vulkan convention (depth 0..1, Y flipped) and the window's ReverseZ.

Look (`UiModelPreviewLook`, `Look()` / `SetLook(copy)`, UI-thread): per
preview overrides for `ssao`, `bloom`, `shadows`, `ssaoRadius` /
`ssaoBias` / `ssaoPower` / `ssaoIntensity`, `ambientColor` /
`ambientIntensity` and `background` (RGBA composite clear; alpha 0 keeps
the panel transparent). Every empty optional falls back to the window's
`WindowOptions`. Toggling SSAO/Bloom creates or destroys those passes on
the next `Record` (with a `WaitIdle`), so avoid flipping it every frame.

```cpp
auto look       = preview->Look();
look.bloom      = false;
look.background = fra::Vec4(0.1f, 0.1f, 0.12f, 1.f);
preview->SetLook(look);
```

Custom post-processing (`PostProcess` from `PostProcessBuilder`, see
[Builders](builders.md)): `AddPostProcess(effect)`, `RemovePostProcess(effect)`
and `ClearPostProcesses()`. Effects run in insertion order on the
preview's HDR scene color, after lighting and before bloom, and
`BindMaterial` masks match the preview's own G-buffer. Create a dedicated
`PostProcess` per preview (do not share it with the main renderer: both
extents would force a rebuild every frame). Add/Remove are
coordinator-only, between frames, like `Resize`.

```cpp
auto cell = serviceProvider->GetService<fra::PostProcessBuilder>()
                ->SetName("Cell")
                .SetFragment("Cell/cell.frag.spv")
                .Build();
cell->BindMaterial(materialId);
preview->AddPostProcess(cell);
```

Not overridable per preview: bloom resolution/strength, exposure /
tonemap and the IBL environment (shared with the window).

**Cost:** each preview owns a mini deferred/shadow/composite stack
(plus SSAO / shadow-mask / Bloom when enabled by `WindowOptions` or
`UiModelPreviewLook`). Prefer one paper-doll; N stacks scale linearly.

### Thread-safety contract

| Surface | Rule |
|---------|------|
| `UiDraw::Image` (live or snapshot handle) | SpinLock; workers OK between `BeginFrame` and `EndScene` |
| `TexturePool::RegisterExternal` / `Unregister` / snapshot create | Same pool lock as `CreateTextureFromMemory`; do not race `Destroy` on the same id |
| `UiModelPreview::Record` | Frame stage / render thread only |
| Orbit / Look / `FeedMouse*` / `SetOrbit` / `SetLook` | UI thread; entire configuration and drag state synchronized; `Record` uses one snapshot |
| `UiContext::ModelPreview` | Main-thread only |
| `CaptureSnapshot` | Main/render thread after ≥1 `Record`; GPU copy finishes before the handle is used (or use next frame) |
| `AddModelPreview` / `RemoveModelPreview` | Removal waits for active `Record`; remove before destroying; never mutate registration from a `Record` callback |

Resize/destruction stays on the render coordinator between submitted frames:
`waitIdle` does not retire references in an unsubmitted command buffer.
`SetActive(false)` only disables future recording; resources stay allocated
until resize/destruction, so a UI hide cannot invalidate an in-progress frame.

## Performance window (`PerformanceWindow`)

Shows FPS, frame time, GPU time and the GPU time of each frame stage, to find
what is expensive in a scene. Keep one instance and draw it inside the UI
frame, with a font set:

```cpp
// Member: fra::PerformanceWindow mPerformance;
auto& ui = renderer->GetUiContext();
ui.Style().font = &mFont;
ui.Begin(window->GetDeltaTime(), { window->GetWidth(), window->GetHeight() });
mPerformance.Draw(ui, *renderer, window->GetDeltaTime() * 1000.f);
ui.End();
```

"Frame ms" is the time between frames, including waits on the GPU and VSync;
it is not the CPU cost alone.

## Thread-safety (widgets)

`UiDraw::Rect` / `Image` / `Text` / `ProgressBar` / `CooldownRadial` may
run from workers between `BeginFrame` and `EndScene`. Interactive
widgets on `UiContext` are main-thread only. `WantCaptureMouse` /
`WantTextInput` gate camera / IME.

See **GameUiShowcase** for inventory paper-doll, HUD portrait snapshot,
dialogue, chat, and ability bar (radial cooldown) recipes.

## Game themes and custom painting

GameUiShowcase opens the theme gallery. F5 toggles it and F6 toggles the
debug overlay during gameplay. F7 switches between the illustrated
background and the live 3D scene. F1 opens the inventory. Use Left/Right to switch themes, Up/Down
to navigate and Enter or Space to activate a control. Click any setting
to change it. The HUD keeps its settings when the theme changes.

Run from the example binary directory. For example, on Linux

```sh
cd build/Examples/GameUiShowcase
FREYA_UI_THEME=Gothic ./GameUiShowcase
FREYA_UI_SCREEN=inventory ./GameUiShowcase
FREYA_UI_SCREEN=hud ./GameUiShowcase
FREYA_UI_SCREEN=effects ./GameUiShowcase
```

The example checks the active file under `./Resources/Themes/` every
half second. Edit the **binary directory** copy for live changes. Keep
permanent changes in the source tree and configure CMake to copy them.
The presets are Royal, Gothic, Arcane, Cybernetic and Retro. INI files
supply colors and variables. The example's `ThemeGallery.hpp` supplies
fonts, ornaments and painting logic.

Install a painter on a context's style. Return true to handle the entire
widget drawing or false to keep the standard drawing. Layout, clipping,
hit testing and value changes still run in the context.

```cpp
ui.Style().painter = [](const fra::UiPaintContext& c) {
    if (c.widget != fra::UiWidget::Progress || c.variant != "health")
        return false;

    auto bar = c.rect;
    c.draw.Rect(bar, c.style.Color(fra::UiCol::FrameBg), 4.f);
    bar.w *= c.progress;
    c.draw.Fill(bar, { { .4f, .05f, .1f, 1.f },
                       fra::Vec4{ 1.f, .3f, .2f, 1.f } });
    return true;
};
ui.SetNextVariant("health");
ui.ProgressBar(.72f, { 220.f, 18.f });
```

The next supported widget consumes the variant. Supported widgets are
buttons, checkboxes, selectables, panels, collapsing headers, sliders
using `SliderFloatImpl`, progress bars, item slots and ability slots. Use the sized checkbox overload
to make an entire settings row interactive. Call `FocusNextItem()` before
the first enabled control when opening a menu. The painter receives
borrowed references and string views valid only during the call.
The application owns the required font and texture resources. Rebuild
clients and shaders alongside the library when upgrading its UI types.

`UiDraw::Fill` uses a texture when supplied, otherwise a gradient if
`endColor` is present, otherwise a solid color. Use `UiBrush::image`
for image fitting, UVs and slice margins, and `UiBrush::rounding` for
the corner radius. Gradients can be horizontal, vertical or radial.
`Line` draws a round-ended segment. `Shadow` draws a soft rounded
rectangle that can also be used for glows. Each of these procedural
primitives uses a single quad and respects the current clip.

### Inventory and ability icons

`UiSprite` pairs a borrowed texture handle with a normalized UV rectangle.
A plain texture handle still selects the entire image. The example uses
one atlas for both inventory and abilities. Pass the same sprite to
`BeginDragDropSource` to retain the icon crop while dragging.

```cpp
// Top-left quarter of a file texture flipped vertically during upload.
fra::UiSprite potion{atlas, {0.f, 1.f, .5f, .5f}};
ui.ItemSlot("potion", potion, 3, false);
ui.BeginDragDropSource("items", 1, potion);
```

For both slot types, the painter receives the widget ID as `label` and
the sprite in `slot.icon`. Item slots supply `slot.stackCount` and
`slot.dragging`. Ability slots supply `slot.hotkey` and the remaining
cooldown fraction in `progress`. Returning true replaces all visual
elements, including the badges, cooldown sweep and focus ring.

### Sprite materials and animation

Open **F8** in GameUiShowcase to compare masks and effects on the same
illustration. Drag the timeline to pause, or use Left/Right to step
by 1/60 second. Play resumes at the current time and Restart replays
the 2.4-second track. With motion disabled in F5, the preview starts
paused. F8 and Escape return to gameplay.

`UiDraw::Sprite` draws one quad. The mask follows the sprite through
rotation and scaling. `UiMask` supports rectangles with optional rounding,
ellipses, diamonds and hexagons. A supplied `alphaMask` multiplies coverage
by a second texture's alpha, sampled over its full UV range. Its first UV
corner is (0,0) at the sprite's top left. The icon can occupy a separate
atlas region. See `EffectsPreview.hpp` for a procedural eight-lobed mask.

```cpp
const fra::UiKeyframe keys[] = {
    {0.f, {{0.f, 12.f}, .8f, -.15f, 0.f}, fra::UiEase::OutCubic},
    {.25f, {{0.f, -4.f}, 1.05f, .03f, 1.f}},
    {.5f, {}}
};
fra::UiMaterial material{};
material.mask = fra::UiMask::Hexagon;
material.effect = fra::UiEffect::Shimmer;
material.phase = elapsedSeconds / .5f;
material.strength = .5f;
draw.Sprite(bounds, icon, material,
            fra::SampleUiAnimation(keys, elapsedSeconds));
draw.Burst(bounds.Center(), elapsedSeconds, {.seed = 42});
```

Each sprite selects one effect. Shimmer moves a diagonal highlight
across the icon, Dissolve controls visibility from hidden to visible, and
Scanlines shifts a pattern by one cycle. Phase and strength are clamped
to [0, 1]. The default effect is None. The material shares the UI pipeline.
Rebuild the library and both UI shaders together because the instance stride
changed to 112 bytes.

Keyframes use ascending seconds. The outgoing key selects linear, smooth
or cubic ease-out interpolation. Offset is in logical pixels, scale and
rotation are applied around the center, and positive radians rotate clockwise.
These visual transformations leave hit testing and layout unchanged.
An empty track returns the identity pose. Outside the time range the nearest
endpoint is held.

`Burst` uses the supplied seed and elapsed time to reproduce particle
positions without storing frame history. Speed is in logical pixels per
second and gravity acts downwards in logical pixels per second squared.
A burst submits up to 256 quads, subject to the normal queue limit and
clipping. No quads are emitted outside the burst lifetime.

## Game feedback and audio

Subscribe once to the window's EventManager. The game owns cue selection,
volume, rate limiting and playback. A project can also use the same events
for controller vibration or narration. Here `playCue` is a game callback.

```cpp
auto token = manager.Subscribe<fra::UiInteractionEvent>(
    [playCue](const fra::UiInteractionEvent& e) {
        if (e.type == fra::UiEventType::Clicked && e.tag == "preview.action")
            playCue("menu.confirm");
    });

// Each frame between Begin and End
ui.SetNextEventTag("preview.action");
ui.Button("Test feedback");

// When removing the listener
manager.Unsubscribe<fra::UiInteractionEvent>(token);
```

Keep widget IDs unique. Tags are independent of labels and consumed by the
next observed widget. Events are queued until `End()`. Hover and focus
changes fire on transitions. Use `Clicked` for activation and `ValueChanged`
for slider or toggle changes, with `previousValue` and `currentValue`.
Use `SuppressNextEvents()` to silence a widget or `SetEventsEnabled(false)`
to silence a context. For standalone contexts, pair `BindEvents(manager)`
with `UnbindEvents(manager)` before destroying either object.

Use `Notify(UiEventType::Error, "inventory.full")` for game decisions.
`AnimationMarker(animation, marker, seconds, previous, current)` queues a
separate `UiAnimationEvent` when time crosses the marker going forward.
Supply all three time values in the same units.

## Vector icons

`UiDraw::Icon` centers a symbol in the supplied rectangle. Its rounded
strokes scale with the shorter side and use the current clip. No font
or texture is required. The default controls use these same symbols.

```cpp
draw.Icon(fra::UiIcon::Check, { 12, 12, 20, 20 },
          ui.Style().Color(fra::UiCol::CheckMark));
```

## Composition and showcase controls

- `UiDraw::Layers` draws visible layers in order. Each can have its own
  sprite, material, left/top/right/bottom insets and pose.
- `UiDraw::RichText` accepts runs with individual font atlases, colors,
  sizes, tracking, outlines and icons. It wraps to the available width.
  Use a clip rectangle for a fixed-height region.
- `UiTransition::Advance` returns eased progress. Reverse the direction
  with the open flag or jump to the endpoint with reduced motion.
- F8 shows material effects. Extend `customUiColor` in
  `Shaders/Ui/Material.inc` and rebuild with CMake. Select
  `UiEffect::Custom` with the matching `customId`. ID zero is a ripple.
  `UiEffect::Blur` samples the supplied sprite texture. The inventory,
  wheel and editor use the illustrated backdrop for this effect.
- F9 shows a skill tree with local prerequisites. Learning nodes is
  independent of the ability shortcuts. F10 opens a playable radial menu.
- F11 previews four colors, corner radius and high contrast. The palette
  uses `BeginResponsiveGrid`. Apply updates the reset point. Save copy
  writes colors and variables to a new Theme-*.ini in the working directory.
  Load last copy rereads the file saved during this session.
- F12 toggles the event history and HUD training target. Use keys 1–6
  to damage the target and F7 to switch to the 3D scene. `ProjectUiPoint`
  maps the world anchor into the UI viewport and rejects out-of-frustum
  points. It does not test scene depth.

Enable `FREYA_BUILD_BENCHMARKS` and build `UiBench` to measure CPU cost
for layer composition and a 128-button frame with events enabled or disabled.
Run `build/benchmarks/Ui/UiBench` from the repository root.

## Extended widgets (groups 1/2/3/6/7)

Input: `RadioButton`, `ToggleSwitch`, `SliderInt`, `SpinBox`, `ComboBox`
(overlay dropdown), `ColorEdit` (3 sliders + swatch), `SearchBox`
(`TextInput` + clear button).
Display: `Heading`, `Bullet`, `LabelColored`, `CollapsingHeader`
(persistent open state), `Spinner` (time-animated), `ShowToast`
(auto-fading overlay, drawn in `End()`).
Layout: `BeginRow`/`NextCell`/`EndRow` (weight flex), `BeginMargin`/`
EndMargin`, `BeginCenter`/`EndCenter`, `BeginVStack`/`EndVStack`
(custom `ItemSpacing`).
Interaction: `IsItemDoubleClicked` (0.4s), `IsItemLongPressed(0.6s)`,
`BeginDisabled`/`EndDisabled` (`DisabledAlpha`), internal clipboard
(`SetClipboard`/`Clipboard`, Ctrl+C/X/V in `TextInput`), cursor
Left/Right/Home/End/Delete, `IBeam` cursor on text fields, `HSize`/
`VSize` cursors available.
Style: `UiStyle::SaveIni`/`LoadIni` (`Color.*` / `Var.*` lines),
`UiVar::DisabledAlpha` / `AnimSpeed`, hover-animated `Button`
(`hoverT` lerp), `UiCol::ToastBg` / `HeaderBg`.

## Windows / navigation (group 4)

`BeginWindow` / `EndWindow` (`UiWindowOpts`): floating panel with title
bar, drag-to-move (title grab), resize grip (bottom-right, `HSize`
cursor), collapse chevron, optional close `x`. Position/size persist in
`WidgetState`; `WindowRect(id)`, `IsWindowOpen` / `SetWindowOpen`.
`BeginSwitcher` / `EndSwitcher`: fixed-size stacked page container.
`BeginWizard` / `EndWizard` + `WizardNav`: numbered step header plus
Back / Next-or-Finish row (`-1` / `+1` / `0`).
`BeginDrawer` / `EndDrawer` (`UiAnchor::Left` / `Right`): full-height
side panel with collapse strip; `IsDrawerOpen` / `OpenDrawer`.
`Paginate` (`< 1/5 >`, fixed `{220,32}` layout) + `PageRange` helper.
`OpenFileDialog` + `FileDialog` (`UiFileDialogOpts`: start directory,
extension filter, `..` entry): modal `std::filesystem` picker, single
click selects, double-click / Select confirms, Cancel / Esc aborts.
Out of scope: docking layout and multi-viewport (host-level windows
via `CreateWindow` cover this).

## Clipping

Containers clip their content with GPU scissors, no shader changes:
`BeginWindow` / `BeginDrawer` / `BeginModal` reset the clip to their own
rect (the modal dim covers the full screen); `BeginPanel`,
`BeginScrollView` (`BeginList`), `BeginSwitcher` and `BeginWizard`
intersect. Quads carry `clipRect` + `UiFlags::ClipRect`; `UiPass` batches
consecutive same-clip runs with one `draw` + `setScissor` each, skipping
empty intersections. Overlay content (tooltips, popups, combo dropdowns,
toasts, drag previews) bypasses clipping, and `Hit()` ignores clipped-away
areas, so scrolled-out items are neither drawn nor clickable. Custom
`UiDraw::Rect` / `Image` calls inherit the active container clip unless
wrapped in `BeginOverlay`.
