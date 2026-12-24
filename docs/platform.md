# Platform

Freya owns the platform layer (SDL3). Applications use the types below and
never include SDL headers. Everything here is called from the main thread.

## Windows

`fra::Window` covers state (`Minimize`, `Maximize`, `Restore`, `Show`, `Hide`,
`Raise`), title, position, size, opacity, icon, parent, display and scale
queries, hit testing for custom title bars, relative mouse mode, pointer warp
and keyboard grab.

```cpp
window->SetTitle("Project");
window->SetSize({ 1280, 720 });   // window coordinates
window->Sync();                   // wait before reading it back
window->SetHitTest([](int, int y) {
    return y < 32 ? fra::HitTestResult::Draggable
                  : fra::HitTestResult::Normal;
});
```

Creation-only settings are `WindowOptionsBuilder::SetMaximized`, `SetHidden`,
`SetResizable` and `SetHighPixelDensity`. A default set with
`EngineOptionsBuilder` applies to every new window, so secondary windows of an
application that starts hidden need `SetHidden(false)`.

Wayland neither reports nor honors window positions.

## System services

| Type | Covers |
|---|---|
| `fra::Platform` | displays, global/relative mouse state, gamepad rumble and sensors, URLs, hints, version, ticks, video driver |
| `fra::Clipboard` | system clipboard text |
| `fra::Paths` | per-application data directory and user folders |
| `IPlatform` | cursor shape, cursor visibility, custom cursor, text input |

## File dialogs

`fra::FileDialog` never blocks. The OS answers on another thread; the callback
runs inside `Poll()`, so poll once per frame.

```cpp
static constexpr fra::FileDialogFilter kScenes[] { { "Scene", "scene" } };

mDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(), kScenes, "",
             [this](const std::filesystem::path& path) {
                 if (!path.empty()) // empty means cancelled
                     Open(path);
             });

// in Update()
mDialog.Poll();
```

## Splash window

`fra::SplashWindow` paints a borderless window on the CPU while the renderer
starts, and may be created before the application is built.

```cpp
fra::SplashWindow splash({ .title = "App", .width = 480, .height = 300 });
splash.Fill(0, 0, 480, 300, { 22, 22, 22 });
splash.CenteredText("Font.ttf", "Starting...", 16, 268, { 168, 168, 168 });
splash.Present();
```

Coordinates are in units of 100% display scale. `FREYA_HEADLESS=1` disables it.
