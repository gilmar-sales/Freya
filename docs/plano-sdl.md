# Plano de evolução da camada SDL da Freya

**Objetivo** — Fazer a Freya cobrir, por meio de uma API própria e sem SDL nos
headers públicos, tudo o que o Frigga (Editor e jogos) hoje chama diretamente
no SDL3. Assim o Frigga deixa de depender de `SDL_*` no código de aplicação, e
a UI da Freya ganha os recursos de sistema que hoje só o backend do ImGui usa.

**Status** — Fases 0 a 6 implementadas; a Fase 7 segue sob demanda. A API
está descrita em [platform.md](platform.md). As seções 1.x descrevem o estado
anterior à implementação.

Decisões tomadas e desvios em relação à proposta:

- Tudo fica na Freya (`include/Freya/Platform/`), sem módulo separado.
- P2: `KeyCode` não mudou; o evento ganhou `layoutKey` para atalhos.
- `WindowFlags` ganhou `NotResizable` e `LowPixelDensity` (em vez de
  `Resizable` e `HighPixelDensity`) para preservar o padrão de quem já chama
  `SetWindowFlags`.
- `Window::Sync` é público: o layout do Editor precisa dele antes de ler a
  posição de volta.
- `FileDialog` entrega o resultado em `Poll()`, chamado pelo `Update()` do app.
- DPI: o evento existe, mas o Editor continua chamando `Sync` a cada frame.
- Splash: `fra::SplashWindow` em software; o caminho pelo renderer não foi
  medido.

Pendente: publicar uma versão da Freya e atualizar `FRIGGA_FREYA_TAG`; checklist
manual no Editor (multi-monitor, borderless, maximizar, IME, diálogos).

**Relacionado** — [IPlatform](../include/Freya/Core/IPlatform.hpp),
[Window](../include/Freya/Core/Window.hpp), [Eventos](events.md),
[Fronteira da API](api-boundary.md), [Plano de temas da UI](plano-temas-ui.md).

---

## 1. Levantamento

### 1.1 Uso de SDL dentro da Freya

A Freya já encapsula o SDL em `IPlatform` (`SdlPlatform`) e em `Window`. O que
está coberto hoje:

| Área | Chamadas SDL | Onde |
|---|---|---|
| Init / shutdown e loader Vulkan | `SDL_Init`, `SDL_Quit`, `SDL_Vulkan_LoadLibrary`, `SDL_Vulkan_UnloadLibrary`, `SDL_Vulkan_GetInstanceExtensions`, `SDL_Vulkan_CreateSurface` | `SdlPlatform.cpp:29-48`, `Builders/InstanceBuilder.hpp`, `Builders/SurfaceBuilder.cpp:15` |
| Criação e destruição de janela | `SDL_CreateWindow`, `SDL_DestroyWindow`, `SDL_GetWindowProperties`, `SDL_GetWindowID` | `SdlPlatform`, `Builders/WindowBuilder.cpp` |
| Estado da janela | `SDL_GetWindowFlags`, `SDL_SetWindowFullscreen`, `SDL_SetWindowBordered`, `SDL_GetWindowSizeInPixels`, `SDL_GetWindowPixelDensity`, `SDL_GetDisplayForWindow`, `SDL_GetDisplayContentScale` | `Core/Platform/Window.cpp` |
| Mouse grab | `SDL_SetWindowRelativeMouseMode`, `SDL_SetWindowMouseGrab` | `Window.cpp:208-209` |
| Eventos | `SDL_PollEvent`, `SDL_WaitEvent`, `SDL_GetPerformanceCounter` e tradução de: close, resize, pixel size, teclado, mouse (motion/button/wheel), texto e IME (`TEXT_INPUT`, `TEXT_EDITING`), gamepad (button, axis, added, removed) | `Window.cpp:213-355`, `SdlPlatform` |
| Cursor do sistema | `SDL_CreateSystemCursor`, `SDL_SetCursor`, `SDL_DestroyCursor` (7 formas) | `SdlPlatform` |
| Texto (IME) | `SDL_StartTextInput`, `SDL_StopTextInput` | `SdlPlatform` |
| Gamepad | `SDL_GetGamepads`, `SDL_IsGamepad`, `SDL_OpenGamepad`, `SDL_CloseGamepad` | `Builders/WindowBuilder.cpp:47-52`, `Window.cpp` |
| Escala de tela | `SDL_GetDisplayContentScale` | `SdlPlatform::GetDisplayContentScale` |

Pontos fortes: ponteiro nativo é `void*` (sem `SDL_*` no header público), há
um observer de eventos brutos para o ImGui e a entrega de eventos é por
`WindowId`.

### 1.2 Uso direto de SDL no Frigga (fora da abstração)

O Frigga chama o SDL diretamente em 20+ arquivos. Quase tudo que vai além do
básico acima passa por aí:

| Área | Chamadas | Arquivos do Frigga | Situação |
|---|---|---|---|
| Diálogos de arquivo | `SDL_ShowOpenFileDialog`, `SDL_ShowSaveFileDialog`, `SDL_ShowOpenFolderDialog`, `SDL_DialogFileFilter` | `App/EditorFileDialog.hpp` (wrapper), e 8 chamadas em `HomeLayer`, `MainLayer`, `ResourcesLayer`, `HierarchyLayer`, `ProfilerLayer`, `MaterialPropertiesLayer`, `AudioAssetsLayer`, `TerrainPanel` | Wrapper do Editor; não é específico do Editor |
| Janela (layout) | `SDL_SetWindowSize`, `SDL_SetWindowPosition`, `SDL_GetWindowPosition`, `SDL_GetWindowSize`, `SDL_SetWindowTitle`, `SDL_ShowWindow`, `SDL_HideWindow`, `SDL_RaiseWindow`, `SDL_RestoreWindow`, `SDL_MaximizeWindow`, `SDL_SyncWindow`, `SDL_GetWindowBordersSize`, `SDL_GetWindowDisplayScale`, `SDL_GetDisplayUsableBounds`, `SDL_GetCurrentVideoDriver` | `App/EditorWindowLayout.cpp` (arquivo inteiro) | Maior lacuna; o restante do Frigga depende disso |
| Splash | `SDL_InitSubSystem`, `SDL_CreateWindow` (borderless), `SDL_GetWindowSurface`, `SDL_CreateSurfaceFrom`, `SDL_BlitSurface*`, `SDL_FillSurfaceRect`, `SDL_UpdateWindowSurface`, `SDL_PumpEvents`, `SDL_DestroyWindow` | `App/StartupSplash.cpp` | Uma janela SDL separada, antes da Freya inicializar |
| Mouse / foco | `SDL_GetGlobalMouseState`, `SDL_GetMouseState`, `SDL_GetKeyboardFocus`, `SDL_GetMouseFocus`, `SDL_GetWindowRelativeMouseMode`, `SDL_WarpMouseInWindow`, `SDL_SetWindowRelativeMouseMode` | `Gui/DragCursorLock.cpp`, `Panels/GameplayLayer.cpp` | Bypassa `Window::SetMouseGrab` |
| Caminhos | `SDL_GetPrefPath`, `SDL_GetUserFolder`, `SDL_free`, `SDL_Init(0)` | `Paths/EditorPaths.cpp:20,31,134` | Facade só no Editor |
| Escala / DPI | `SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED` e polling de `SDL_GetDisplayContentScale` | `Theme/UiScale.hpp`, `Viewport/ViewportDpi.hpp` | Frigga contorna evento não confiável com polling por frame |

Observação: o `imgui_impl_sdl3.cpp` vendorizado chama clipboard, IME, cursores,
`SDL_OpenURL`, `SDL_SetHint` e `SDL_GetGamepads` diretamente. Isso é do ImGui,
não código nosso, mas mostra quais recursos uma UI completa precisa.

### 1.3 Lacunas na Freya (API SDL disponível, mas não exposta)

Cada item abaixo existe no SDL 3.4.16 (verificado nos headers). Nenhum está na
Freya hoje.

| Recurso | API SDL | Uso esperado |
|---|---|---|
| Minimizar / maximizar / restaurar / mostrar / ocultar / elevar | `SDL_MinimizeWindow`, `SDL_MaximizeWindow`, `SDL_RestoreWindow`, `SDL_ShowWindow`, `SDL_HideWindow`, `SDL_RaiseWindow` | `EditorWindowLayout` |
| Título, posição, tamanho mínimo | `SDL_SetWindowTitle`, `SDL_SetWindowPosition`, `SDL_GetWindowPosition`, `SDL_SetWindowMinimumSize` | Layout e janelas secundárias |
| Opacidade e ícone | `SDL_SetWindowOpacity`, `SDL_SetWindowIcon` | Splash, janelas de ferramenta |
| Hit test (barra de título customizada) | `SDL_SetWindowHitTest`, evento `SDL_EVENT_WINDOW_HIT_TEST` | Janela borderless com título próprio |
| Progresso na barra de tarefas | `SDL_SetWindowProgressState` | Publish, importação de assets |
| Janela pai | `SDL_SetWindowParent`, `SDL_GetWindowParent` | Janelas secundárias do Editor |
| Grab de teclado | `SDL_SetWindowKeyboardGrab`, `SDL_GetWindowKeyboardGrab` | Modo jogo |
| Displays | `SDL_GetDisplays`, `SDL_GetDisplayName`, `SDL_GetDisplayUsableBounds`, `SDL_GetCurrentDisplayMode`, `SDL_GetWindowSafeArea`, `SDL_GetWindowICCProfile` | Layout e DPI |
| Mouse relativo e warp | `SDL_GetRelativeMouseState`, `SDL_WarpMouseInWindow` | `DragCursorLock`, câmera de jogo |
| Visibilidade do cursor | `SDL_ShowCursor`, `SDL_HideCursor` | Jogo em primeira pessoa |
| Cursor colorido | `SDL_CreateColorCursor` | Cursor de ferramenta |
| Clipboard | `SDL_GetClipboardText`, `SDL_SetClipboardText`, `SDL_HasClipboardText` | Ver 2.3 |
| Posição do IME | `SDL_SetTextInputArea`, `SDL_SetTextInputRect` | Ver 2.3 |
| Gamepad: rumble e sensores | `SDL_RumbleGamepad`, `SDL_GetGamepadSensorData`, `SDL_GetGamepadTouchpadFinger` | Feedback háptico, giroscópio |
| Drag and drop | `SDL_EVENT_DROP_FILE`, `SDL_EVENT_DROP_TEXT`, `SDL_EVENT_DROP_BEGIN`, `SDL_EVENT_DROP_COMPLETE` | Importar arquivos arrastados para o Editor |
| Foco, visibilidade e estado | `SDL_EVENT_WINDOW_FOCUS_GAINED/LOST`, `_MINIMIZED`, `_RESTORED`, `_MOVED`, `_OCCLUDED`, `_SAFE_AREA_CHANGED` | Pausa de jogo, economia de frames |
| Displays | `SDL_EVENT_DISPLAY_ADDED/REMOVED/MOVED/DESKTOP_MODE_CHANGED`, `SDL_EVENT_WINDOW_DISPLAY_CHANGED`, `SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED` | Reaplicar DPI sem polling |
| Dispositivos | `SDL_EVENT_KEYBOARD_ADDED/REMOVED`, `SDL_EVENT_MOUSE_ADDED/REMOVED`, `SDL_EVENT_SENSOR_UPDATE` | Hot-plug |
| Touch e caneta | `SDL_EVENT_FINGER_*`, `SDL_EVENT_PEN_*` | Entrada em tablet |
| Clipboard | `SDL_EVENT_CLIPBOARD_UPDATE` | Cache de clipboard |
| Caminhos e sistema | `SDL_GetPrefPath`, `SDL_GetUserFolder`, `SDL_OpenURL`, `SDL_SetHint`, `SDL_GetVersion`, `SDL_GetTicksNS`, `SDL_GetError` | Diagnóstico, links, configuração |

### 1.4 Problemas encontrados na implementação atual

| # | Problema | Evidência | Gravidade |
|---|---|---|---|
| P1 | **Remoção de gamepad não fecha o dispositivo.** `SDL_EVENT_GAMEPAD_REMOVED` chama `SDL_OpenGamepad(which)` no ID já removido. Esse ID não tem mapeamento, então a função retorna `NULL` (`SDL_gamepad.c:3345-3348`), e o ramo de `CloseGamepad` e `erase` nunca roda. O ponteiro fica em `gamepads` até a janela ser destruída. | `Core/Platform/Window.cpp:332-340` | Média. Vazamento de handle e lista inconsistente em hot-plug. Correção: usar `SDL_GetGamepadFromID` (existe no SDL 3.4.16), que retorna o gamepad já aberto. |
| P2 | **Atalhos usam scancode, não keycode.** `KeyCode` tem os valores de scancode (`A = 4`), e `key.scancode` é o que chega à UI. Atalhos como Ctrl+C dependem da posição física da tecla, não do caractere. Em layouts AZERTY ou Dvorak o atalho fica errado. | `Window.cpp:250-262`, `Events/KeyCode.hpp` | Média. Decisão de design: manter scancode para jogo e usar `key.key` para atalhos da UI. |
| P3 | **Auto-repeat não é distinguido.** `SDL_EVENT_KEY_DOWN` é publicado sem olhar `key.repeat`, e o evento não tem modificadores (Shift, Ctrl, Alt). | `Window.cpp:250-256` | Baixa a média. Falta `repeat` e `mod` no `KeyPressedEvent`. |
| P4 | **Clipboard da UI é interno.** `UiContext` guarda `mClipboard` e trata Ctrl+C/X/V sem passar pelo SO. Copiar de um campo e colar no navegador não funciona. | `UiContext.cpp:444-459`, `UiContext.hpp:310` | Alta para qualquer UI de ferramenta. |
| P5 | **IME incompleto na UI.** A UI assina só `TextInputEvent` (`UiContext.cpp:197`). `TextEditingEvent` (composição, japonês, chinês, teclados mortos) é publicado pela Freya mas não consumido, e não há `SDL_SetTextInputArea`, então a janela de candidatos aparece no lugar errado. | `UiContext.cpp:197-198`, `Window.cpp:305-315` | Média. |
| P6 | **Fechar janela é imediato.** `SDL_EVENT_WINDOW_CLOSE_REQUESTED` destrói a janela nativa na hora (`Window.cpp:224-231`). Não há como o app recusar o fechamento para perguntar sobre alterações não salvas. | `Window.cpp:224-231` | Média para o Editor. |
| P7 | **`WindowFlags` incompleto.** Só `VSync`, `Fullscreen` e `Borderless` são expostos. `Maximized`, `Hidden`, `Resizable` e `HighPixelDensity` existem no SDL: a Freya usa `Resizable` e `HighPixelDensity` internamente sem expor, e o Frigga usa `Maximized` e `Hidden` direto no SDL. | `WindowOptions.hpp:211-219`, `Core/Platform/SdlPlatform.cpp` |
| P8 | **Eixo do gamepad normalizado com `int16_max`.** O mínimo de `int16` (-32768) vira -1.00003. | `Window.cpp:350-355` | Baixa. Dividir por `32767.f` e limitar a [-1, 1]. |
| P9 | **Duas inicializações de SDL.** O splash do Frigga chama `SDL_InitSubSystem` antes da Freya e cria uma janela SDL própria. A ordem de `SDL_Quit` depende de um comentário (`StartupSplash.cpp:132`). | `App/StartupSplash.cpp:133-214` | Média. Frágil. |
| P10 | **Sem eventos de drop, foco e display.** Nenhum `SDL_EVENT_DROP_*`, `FOCUS_*`, `DISPLAY_*` é traduzido. O Frigga consulta foco e DPI por polling. | `Window.cpp:219-355` | Média. |

---

## 2. Princípios

1. **Nenhum `SDL_*` nos headers públicos.** Mantém a regra atual de ponteiros
   opacos (`void*`) e de `FRA_API` em [Export.hpp](../include/Freya/Export.hpp).
   Tipos novos (`DisplayInfo`, `FileDialogFilter`, `ClipboardService`) são
   próprios da Freya.
2. **Um dono por recurso.** A Freya é a única que chama SDL. O Frigga usa só a
   API da Freya, como já acontece com `AudioController` e `AudioSystem`.
3. **Eventos, não polling, quando o SDL tem evento.** Polling fica como
   fallback documentado (caso do DPI no Frigga).
4. **Mudanças de ABI.** `IPlatform` e `Window` são classes exportadas. Cada
   fase que muda a ABI deve registrar a mudança em `CHANGELOG.md` e manter o
   build do Frigga verde no mesmo commit.

---

## 3. Fases

### Fase 0 — Correções pontuais (baixo risco)

- [ ] **P1**: trocar o ramo `GAMEPAD_REMOVED` por `SDL_GetGamepadFromID`, fechar
      e remover da lista. Teste: simular remoção via `SDL_PushEvent` (padrão já
      usado em `tests/integration/Rendering/SharedWindowsSpec.cpp:382-385`).
- [ ] **P8**: normalização de eixo com `32767.f` e clamp.
- [ ] **P3**: incluir `repeat` em `KeyPressedEvent` e `mod` (modificadores) no
      evento de tecla. Mudança aditiva: não quebra quem ignora os campos novos.
- [ ] Teste unitário de tradução de eventos, sem janela. Hoje
      `Events/EventManagerSpec.cpp` cobre só o barramento.

### Fase 1 — Janela e displays

- [ ] Estender `Window` com: `Minimize`, `Maximize`, `Restore`, `Show`, `Hide`,
      `Raise`, `SetTitle`, `GetPosition`, `SetPosition`, `SetMinimumSize`,
      `SetOpacity`, `SetIcon`, `SetAlwaysOnTop`, `SetParent`.
- [ ] Novo `DisplayInfo` (id, nome, bounds, usable bounds, content scale,
      pixel density) e `Window::GetDisplay()`.
- [ ] Ampliar `WindowFlags`: `Maximized`, `Hidden`, `Resizable`,
      `HighPixelDensity`.
- [ ] Migrar `EditorWindowLayout` para a API nova. Esse arquivo deixa de
      incluir `SDL3/SDL.h`.
- [ ] `SyncWindow` passa a ser uma operação interna do `Window`, chamada depois
      de `SetBorderless`/`SetFullscreen` (hoje o Frigga chama direto).

**Critério de pronto:** `grep -r "SDL_" src/Editor/App/EditorWindowLayout.cpp`
sem resultados, e o comportamento de janela do Editor igual ao atual (teste
manual: maximizar, mover entre monitores com escalas diferentes, borderless).

### Fase 2 — Eventos de sistema

- [ ] Traduzir `FOCUS_GAINED/LOST`, `MINIMIZED`, `RESTORED`, `MOVED`,
      `OCCLUDED`, `DISPLAY_SCALE_CHANGED`, `DISPLAY_CHANGED`.
- [ ] `WindowCloseRequestedEvent` **cancelável**: o app recebe o pedido e
      decide. Só depois a janela é destruída (resolve P6).
- [ ] `DropFileEvent`, `DropTextEvent`, com `DROP_BEGIN` e `DROP_COMPLETE`.
- [ ] `DisplayAddedEvent`, `DisplayRemovedEvent`.
- [ ] `ClipboardUpdateEvent`.
- [ ] `KeyboardAddedEvent` e `MouseAddedEvent` (hot-plug).
- [ ] Hit test: `Window::SetHitTest(callback)` para barra de título própria.

Decisão a confirmar: o evento de DPI passa a ser a fonte primária e o polling
por frame do Frigga fica só como fallback. Isso exige o teste de arrastar entre
monitores que o `AGENTS.md` do Editor descreve.

### Fase 3 — Entrada, texto e clipboard

- [ ] Clipboard: `fra::Clipboard` com `GetText`, `SetText`, `HasText`. A
      `UiContext` usa esse serviço nos atalhos Ctrl+C/X/V (resolve P4). Mantém
      `mClipboard` só como fallback quando o SDL não estiver inicializado.
- [ ] Atalhos da UI por keycode (`key.key`), com scancode para o jogo (resolve P2).
- [ ] IME: `TextEditingEvent` consumido pela UI (texto de composição
      desenhado sobre o campo) e `Window::SetTextInputArea(rect)` chamado a
      cada frame com a posição do cursor de texto (resolve P5).
- [ ] Mouse: `Window::SetRelativeMouseMode(bool)`, `WarpMouse(x, y)`,
      `GetGlobalMouseState()`, `GetRelativeMouseState()`, `SetKeyboardGrab`.
      Substitui os usos diretos de `DragCursorLock` e `GameplayLayer`.
- [ ] Cursor: `SetCursorVisible(bool)` e `SetCustomCursor(image, hotX, hotY)`
      (via `SDL_CreateColorCursor`).
- [ ] Gamepad: `Rumble(low, high, durationMs)`, `GetSensorData(type)`.
      Expor por `GamepadHandle` (ID estável), não por `SDL_Gamepad*`.

### Fase 4 — Diálogos de arquivo

- [ ] Mover `EditorFileDialog` para `include/Freya/Platform/FileDialog.hpp` e
      `src/Freya/Core/Platform/FileDialog.cpp`. A API é `Show(Kind, window,
      filters, location, callback)` com `Kind` = `OpenFile`, `SaveFile`,
      `OpenFolder`, e `FileDialogFilter` próprio (sem `SDL_DialogFileFilter`).
- [ ] O callback do SDL roda em outra thread. A Freya guarda o resultado e
      entrega no próximo `Update()`, como o Frigga já faz (decisão já tomada em
      `EditorFileDialog.hpp:15`). Isso fica documentado na API.
- [ ] Migrar os 8 arquivos do Editor para a API nova.

### Fase 5 — Sistema e utilitários

- [ ] `fra::Paths`: `PrefPath(org, app)`, `UserFolder(kind)`. Substitui o
      `EditorPaths` com SDL (o facade do Editor continua, só troca a origem).
- [ ] `fra::Platform::OpenUrl(url)`, `Platform::Version()`,
      `Platform::GetError()` para o logger, `Platform::SetHint(name, value)`
      com lista fechada de hints. Hoje `SetHint` é espalhado.
- [ ] `Platform::Ticks()` (`SDL_GetTicksNS`) para medição fora de `Window`.

### Fase 6 — Splash e segunda inicialização

- [ ] Mover `StartupSplash` para a Freya (`fra::SplashWindow`), usando o mesmo
      `SdlPlatform`. Com isso sai o `SDL_InitSubSystem` duplicado e a ordem de
      `SDL_Quit` deixa de depender de comentário (resolve P9).
- [ ] Alternativa a avaliar: desenhar o splash pelo próprio renderer da Freya
      (uma janela só). Maior custo, mas remove o caminho de software. Decidir
      antes da fase começar, com medição do tempo até a primeira tela nos dois
      caminhos.

### Fase 7 — Touch, caneta e sensores (opcional)

- [ ] `TouchEvent` (`FINGER_DOWN/UP/MOTION`) e `PenEvent` (`PEN_*`).
- [ ] `SensorEvent` para giroscópio e acelerômetro de gamepads.

Entra só quando houver um projeto que precise. Não é pré-requisito de nada.

---

## 4. Testes

| Nível | O que cobre | Onde |
|---|---|---|
| Unitário, sem janela | Tradução `SDL_Event` → evento da Freya (P1, P3, P8), conversão de `DisplayInfo`, `FileDialogFilter`, `Paths` | `tests/unit/Events/`, `tests/unit/Core/` |
| Integração com janela | `SDL_PushEvent` de drop, foco, display, close cancelável | `tests/integration/Rendering/` (padrão do `SharedWindowsSpec`) |
| Manual (Editor) | Multi-monitor com escalas diferentes, borderless, maximizar, IME japonês, diálogos | Checklist no PR |

Testes que dependem de display (`GpuCullSpec`, `TexturePoolConcurrencySpec`)
já tratam falha com `SDL` na mensagem. Os novos testes de janela devem seguir
o mesmo padrão (`gRunError`) para não quebrar em CI headless.

---

## 5. Riscos e decisões em aberto

- **Escopo da Freya.** Fase 1 a 4 aproximam a Freya de uma camada de plataforma
  completa. Confirmar se isso fica na Freya ou se há um módulo separado
  `Freya/Platform`, com o `SdlPlatform` atrás dele.
- **Scancode versus keycode.** P2 exige duas tabelas (jogo e UI). Confirmar
  antes de mudar `KeyCode`, porque o Frigga e os exemplos usam os valores atuais.
- **Eventos cancelável (P6).** Mudança de contrato. Os exemplos que fecham a
  janela direto precisam ser ajustados.
- **Ordem de `SDL_Quit`.** Enquanto houver duas janelas (splash e Freya),
  qualquer mudança em `SdlPlatform` precisa ser testada com as duas.
- **Custo de ABI.** Cada método novo em `IPlatform` ou `Window` quebra quem
  já compilou contra a Freya. Agrupar as mudanças em uma única versão.
- **Thread do diálogo.** O callback do SDL não pode tocar em estado da UI.
  Qualquer uso novo de diálogo segue o padrão de `EditorFileDialog`.

## 6. Ordem sugerida

1. **Fase 0** (correções pequenas, sem mudar ABI pública) em um PR.
2. **Fase 1** e migração do `EditorWindowLayout`, em um PR com checklist manual.
3. **Fase 3** (clipboard e IME primeiro, porque afetam a UI de todos os projetos).
4. **Fase 2** e **Fase 4** em paralelo, por serem independentes.
5. **Fase 5** e **Fase 6** depois que a superfície estiver estável.
6. **Fase 7** só sob demanda.
