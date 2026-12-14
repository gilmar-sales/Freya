# Plano de implementação — Roadmap de renderização

Documento para o agente implementador. Cada fase é independente e entrega um PR
próprio (branch `feat/<nome>`), na ordem abaixo. Não comece a fase N+1 antes de
a N compilar, passar nos testes e ter exemplo + doc atualizados.

Antes de qualquer fase, leia `AGENTS.md` (convenções obrigatórias: `skr::Arc`,
GCC 16.2, formato 80 colunas, shaders só via CMake, `cmake --build --parallel`).

## Ordem das fases

| # | Entrega | Esforço | Depende de |
|---|---|---|---|
| 0 | Convenções e checklist comum | — | — |
| 1 | Auto-exposição | pequeno | — |
| 2 | Fog de altura/distância + volumétrico | médio | VSM (fase 2b) |
| 3 | SSR | médio | Hi-Z existente |
| 4 | IBL em cubemap + probes locais | grande | — |
| 5 | Decals | médio | G-buffer |

## Fase 0 — Mapa da arquitetura (já verificado)

Pontos de integração reais, para não precisar redescobrir:

- **Ordem dos stages**: `src/Freya/Core/Frame/Renderer.cpp:333-348`:
  GpuAnim → Pick → DeferredGeometry → Ssao → VirtualShadow → Lighting →
  MotionBlur → Translucent → BillboardVfx → Upscale → Bloom → Composite →
  BillboardUi → ModelPreview → ScreenUi → DebugDraw.
- **Stage** = classe `IFrameStage` (`include/Freya/Core/IFrameStage.hpp`) com
  `Rebuild(ctx, sp)` (recursos dependentes de extent, chamado em resize) e
  `Execute(ctx)`. Implementações em `src/Freya/Core/Frame/FrameStages.{hpp,cpp}`.
  `RenderFrameContext` (`RenderFrameContext.hpp`) carrega ponteiros para as passes.
- **Pass** = classe em `src/Freya/Core/Passes/` (ex.: `BloomPass`) + **builder**
  privado em `src/Freya/Builders/` (ex.: `BloomPassBuilder`). Copie esse par.
- **Composite** (`CompositePass.cpp`, `Shaders/DeferredCompressed/composing.frag`):
  soma bloom, ACES + gamma 2.2 e FXAA. Descriptor com 2 imagens (scene, bloom).
- **Exposição atual**: `WindowOptions::exposure` (padrão 0.7) → `LightService` →
  UBO `lights.exposure`, multiplicado dentro de
  `Shaders/Include/lighting_deferred.inc` (linhas ~385-399) e em `oit_accum.frag`.
  O `Shaders/Post/color_grade.frag` tem outro `exposure` (push constant, EV).
- **Hi-Z**: `HiZPyramid` (`src/Freya/Core/Gpu/HiZPyramid.hpp`) — `Build`,
  `GetSampledView`, `GetSampler`, `GetMipLevels`.
- **IBL**: `IBLService` + `Shaders/Include/pbr_ibl.inc` (equirect GGX prefilter,
  irradiância por SH de ordem 2, `brdfLUT`).
- **Flags**: `RenderFlags` em `include/Freya/WindowOptions.hpp:165` (usados:
  1, 2, 8, 32, 64, 128). Use bits novos (256, 512, …); confirme se 4 e 16 são
  reservados antes de reaproveitar.
- **Upscaler**: roda depois de Translucent/Billboard, antes de Bloom. Efeitos que
  alteram a cor da cena devem ficar **antes** do Upscale (resolução de render);
  efeitos de exibição (exposição, tonemap) **depois**.

### Checklist obrigatório em toda fase

1. Nova pass + builder privado; novo `IFrameStage` registrado em `Renderer.cpp`
   na posição correta; `Rebuild` trata resize e recriação de device.
2. Shader novo em `Shaders/<Variante>/`; nunca compilar com `glslc` à mão
   (o CMake faz). Verificar que o `.spv` sai em `Resources/Shaders` e é copiado
   por `add_freya_example()`.
3. Opção pública em `WindowOptions` + `WindowOptionsBuilder` (+ `RenderFlags` se
   for liga/desliga). Padrão **desligado** (não mudar a aparência dos exemplos
   existentes sem opt-in), exceto onde a fase disser o contrário.
4. Layouts CPU↔GPU (UBO/push constants) com `static_assert` de tamanho e teste
   em `tests/unit/Rendering/`. Unit tests não criam device Vulkan: isole a
   matemática e os structs em headers puros para poder testá-los.
5. Teste de integração GPU em `tests/integration/Rendering/*Spec.cpp` quando
   houver resultado observável (readback), atrás de `FREYA_BUILD_GPU_TESTS`.
6. Debug view: estender `DeferredDebugView` quando fizer sentido (ex.: SSR raw).
7. Documentação: seção em `docs/` + atualizar "Residual roadmap" em
   `docs/flexibility.md`; atualizar a contagem de testes/shaders no `AGENTS.md`
   se mudar.
8. Demonstração em exemplo existente (ver cada fase) com tecla de toggle.
9. `bash scripts/format.sh`, `cmake --build build --parallel`,
   `ctest --test-dir build -L unit --output-on-failure` verdes. Com a Vulkan
   validation ativa (Debug), **zero** mensagens novas de validação.
10. Perfil: registrar custo (ms) em 1080p no PR; se não houver timestamp
    queries, usar o que existir ou adicionar um helper mínimo (ver "Riscos").

---

## Fase 1 — Auto-exposição

**Objetivo**: adaptação automática de exposição por histograma de luminância, com
suavização temporal, sem leitura CPU.

### Design

- Compute de 2 passos, em `Shaders/Post/`:
  1. `exposure_histogram.comp`: lê a cena HDR (pós-upscale, resolução de
     saída), calcula `log2(lum)` em 256 bins (faixa configurável, ex. −8..+4 EV),
     `atomicAdd` em shared memory, depois merge em SSBO global. Ignorar uma
     fração de pixels extremos e ponderar o centro (opcional, flag).
  2. `exposure_resolve.comp` (1 workgroup): média ponderada dos bins entre
     percentis (padrão 50%–95%), calcula EV alvo, adapta com
     `ev = ev + (target - ev) * (1 - exp(-dt * speed))` (velocidades separadas
     para subir/descer), escreve o multiplicador em um SSBO de 1 float (+ EV
     anterior), zera o histograma.
- **Aplicação**: a exposição manual atual continua sendo multiplicada na etapa de
  iluminação. A auto-exposição é um **fator relativo** aplicado no Composite
  (e no input do threshold do Bloom, para o bloom não ficar fora de escala).
  Isso evita mexer no `lighting_deferred.inc` e mantém o caminho desligado
  idêntico ao atual (fator = 1.0).
- Recursos: SSBO histograma (256×uint), SSBO resultado (por frame-in-flight, o
  Composite lê o valor calculado no frame anterior ou do mesmo frame com
  barreira — escolha o mesmo frame com barreira compute→fragment).
- Composite: adicionar binding de SSBO (ou UBO) com o fator; quando desligado,
  bindar um buffer de fallback com 1.0 (padrão já usado com `bloomFallbackImage`).
- Stage: `AutoExposureFrameStage` entre `Upscale` e `Bloom`. `Rebuild` não
  precisa recriar buffers (independentes de extent), só os descriptors.

### API pública

`WindowOptions`: `autoExposure` (bool), `autoExposureMinEv`, `autoExposureMaxEv`,
`autoExposureSpeedUp`, `autoExposureSpeedDown`, `autoExposureCompensationEv`.
`RenderFlags::AutoExposure`. Builder: `SetAutoExposure(...)`. Setters em runtime
via `LightService` (junto de `SetExposure`) para o app alterar compensação.

### Testes

- Unit: função pura de resolve (bins → EV, adaptação temporal) em header
  `AutoExposureMath.hpp`, espelhada no shader; testar cena uniforme, cena com
  50% preto/50% claro, clamp min/max, convergência em N frames.
- GPU: cena sintética de cor constante conhecida; após ~N frames o fator
  converge para `0.18/lum` (dentro de tolerância).

### Aceite

Desligado = imagem idêntica à atual. Ligado: entrar/sair de ambiente
claro/escuro (IndustrialPipeLamp) adapta suavemente, sem cintilação, sem
dependência da resolução do upscaler.

---

## Fase 2 — Fog e volumétricos

Dividida em duas entregas.

### 2a — Fog analítico (distância + altura)

- Parâmetros em um UBO de cena (ou no UBO de luzes, se couber): cor, densidade,
  altura base, falloff de altura, distância inicial/máxima, intensidade do
  in-scatter solar (usa direção/cor do sol já presentes em `LightService`).
- Aplicação: no `Lighting` (fim de `lighting_deferred.inc`, usando a profundidade
  reconstruída) **e** nos shaders de translucência/billboards, para não haver
  objetos "furando" o fog. Mantenha um `Shaders/Include/fog.inc` com a função
  única `ApplyFog(vec3 color, vec3 worldPos, vec3 viewPos)` e inclua nos
  shaders `oit_accum`, `billboard*.frag`.
- Opção: `FogSettings` em `WindowOptions` + `LightService::SetFog(...)`
  (runtime). Desligado por padrão (densidade 0).

### 2b — Volumétrico (froxels)

- Grid 3D (ex.: 160×90×64, profundidade exponencial), formato `RGBA16F`.
- Passes compute (em `Shaders/DeferredCompressed/` ou nova `Shaders/Volumetric/`;
  se criar diretório novo, atualizar `AGENTS.md` e `CompileShaders.cmake` se
  necessário):
  1. `vol_inject.comp`: densidade/extinção (fog de altura + ruído 3D opcional),
     luz do sol amostrando a **VSM** (reusar `Shaders/Include/vsm_lookup.inc` /
     `shadows.inc`), luzes locais do tile list (`light_cull.comp`), jitter
     temporal.
  2. `vol_integrate.comp`: integração ao longo de Z (scattering acumulado e
     transmitância).
  3. Aplicação: no fim do `Lighting` ou em um fullscreen próprio:
     `color = color * transmittance + inscatter`, amostrando o 3D por
     `(uv, depth)`.
- Reprojeção temporal do grid (history, lerp 0.9) com rejeição por velocidade.
- Stage: `VolumetricFrameStage` depois de `VirtualShadow` (precisa das páginas
  de sombra) e antes/dentro de `Lighting`.
- Cuidado: o VSM só renderiza páginas pedidas pelos pixels visíveis. O
  volumétrico amostra pontos que não correspondem a pixels do G-buffer, então
  pode pedir páginas não residentes. Decisão a documentar: (a) aceitar
  sombra faltante nos froxels fora de páginas residentes (fallback = lit) ou
  (b) adicionar solicitação de páginas pelo inject (mais complexo). Comece com
  (a) e meça.

### Testes

Unit: math de slice exponencial (z↔slice), struct do UBO. GPU: com densidade
constante, transmitância medida ≈ `exp(-d*dist)`.

### Aceite

Fog respeita Upscale/FSR sem ghosting evidente; objetos translúcidos e
billboards coerentes com o fog; custo do volumétrico < ~1 ms em 1080p (alvo,
registrar no PR).

---

## Fase 3 — SSR

**Objetivo**: reflexos de tela para superfícies com baixa rugosidade, caindo no
IBL quando o raio falha.

### Design

- Pass compute `ssr.comp` (`Shaders/DeferredCompressed/`), em resolução cheia ou
  meia (opção), **depois do Lighting** (precisa da cor iluminada) e antes de
  Translucent.
- Entradas: profundidade (Hi-Z existente), normal e rugosidade do G-buffer
  (`Shaders/Include/gbuffer.inc` — ler o formato comprimido antes), cor HDR da
  cena, velocity.
- Trace: hierárquico no Hi-Z (HiZ trace, mip descendo/subindo) com limite de
  passos, espessura configurável, fade nas bordas da tela e por rugosidade;
  `ReverseZ` precisa ser tratado (olhar como `HiZPyramid` e `ssao.comp`
  tratam).
- Resolve: sample de cor do hit **do frame anterior** (reprojetado por
  velocity) para evitar cor de sujeira de objeto refletido já ser refletivo;
  alternativa inicial mais simples: cor do frame atual pré-SSR.
- Composição: `reflection = mix(IBLspecular, ssrColor, ssrConfidence)`. Hoje o
  IBL é somado dentro do `lighting_deferred.inc`; o SSR deve **substituir a
  parcela especular IBL onde confiança > 0**, e não somar por cima (evita
  energia duplicada). Plano: o Lighting exporta a parcela especular IBL em um
  segundo attachment (ou buffer) — avaliar custo — ou aplicar `lerp` no passo
  de composição subtraindo o IBL especular recomputado pelo SSR pass (que lê
  rugosidade, F0, `brdfLUT`). Escolha e documente.
- Denoise: blur dependente de rugosidade (cone) + acumulação temporal.
- Hi-Z precisa estar construído antes do Lighting hoje? Verifique em que ponto
  `HiZPyramid::Build` roda (é usado para culling GPU-driven); se for do frame
  anterior, a SSR usa o Hi-Z do frame atual e exige um build pós-geometry.

### API

`RenderFlags::Ssr`, `WindowOptions::ssr{ maxRoughness, maxSteps, thickness,
halfRes, intensity }`. Debug view `DeferredDebugView::SsrRaw`.

### Testes

Unit: layout de struct de params. GPU: cena com plano espelhado e esfera —
pixel refletido tem a cor esperada; raio fora da tela cai no IBL.

### Aceite

Chão molhado/metal polido no `IndustrialPipeLamp` refletem a geometria visível;
sem halos em bordas; custo meia-res < ~1 ms em 1080p.

---

## Fase 4 — IBL em cubemap e probes locais

### 4a — Cubemap

- Converter o pipeline do `IBLService`: equirect HDR → cubemap (compute) →
  prefiltro GGX por mip em cubemap → irradiância SH (já existe; manter) → LUT.
- `pbr_ibl.inc`: trocar `SampleSphericalMap` + `sampler2D prefilterMap` por
  `samplerCube`. Manter caminho equirect atrás de `#ifdef` até validar paridade;
  remover depois.
- Atenção a quem consome `prefilterMap`: `lighting_deferred.inc`,
  `oit_accum.frag`, shaders Cell/Material. Fazer busca por `prefilterMap` e
  `SampleSphericalMap`.
- Sky/skybox: verificar `IBLService` (já usa o ambiente como fundo?); passar a
  amostrar cubemap também.

### 4b — Probes locais (reflexão)

- Entidade `ReflectionProbe` (posição, raio de influência, caixa de correção de
  paralaxe, prioridade) gerenciada por `LightService` ou novo
  `ProbeService` (root singleton, resolvido por `serviceProvider`).
- Captura: render da cena em 6 faces (reusar o caminho deferred com viewport
  pequeno, 128–256 px) → prefiltro GGX por mip. Capturar sob demanda
  (`probe.MarkDirty()`) e na criação; nunca todo frame.
- Armazenamento: array de cubemaps (`samplerCubeArray`) com capacidade fixa;
  tabela de probes em SSBO; seleção/blend por pixel via **tile/cluster** (reusar
  a infraestrutura de `light_cull.comp`) ou por teste simples com limite baixo
  de probes por pixel (2) na primeira versão.
- Blend: probes locais por peso de influência; o restante vem do IBL global.
  Parallax correction por AABB.
- Sem GI/lightmaps nesta fase: apenas reflexão especular + irradiância SH por
  probe opcional (começar só com especular).

### Testes

Unit: seleção/peso de probes (função pura), layout do SSBO. GPU: probe em cena
com cor conhecida; refletido em esfera espelhada bate com a cor.

### Aceite

Paridade visual com o IBL equirect atual na ausência de probes; probe local
corrige reflexo de interior vs. HDR do céu; recaptura não causa stall visível.

---

## Fase 5 — Decals

### Design

- **Deferred decals** projetados em caixa: render de cubo por decal depois do
  `DeferredGeometry` e **antes** de SSAO/Lighting, lendo profundidade e
  escrevendo no G-buffer (albedo, normal, rugosidade/metal conforme máscara).
- Primeiro passo obrigatório: ler `Shaders/Include/gbuffer.inc` e
  `DeferredCompressedPass` para entender o formato comprimido. Se o formato não
  permitir *blend parcial* de atributos (ex.: normal octaédrica compactada com
  outros dados), decida entre: (a) reencode no shader do decal (lê, mistura,
  re-escreve em framebuffer com input attachment), ou (b) um segundo G-buffer
  só para decals mesclado no Lighting. Documente a escolha.
- Dados: `DecalDesc` (transform, tamanho, material com albedo/normal/ORM,
  opacidade, ângulo máximo de fade, máscara por camada/ID de objeto opcional)
  em `DecalPool`/`Scene` com handle (seguir padrão de handles de assets, ver
  testes "Handles").
- Instâncias via MDI + SSBO (reusar `IndirectDrawSystem` se couber; senão draw
  instanciado simples com limite alto, ex. 4096).
- Interação: `SkinnedMesh` — decida (provavelmente ignorar decals ou usar
  máscara); Pick pass — decals não participam.
- Stage: `DecalFrameStage` entre `DeferredGeometry` e `Ssao`.
- Motion vectors/velocity: o decal não deve sobrescrever velocity.

### API

`Scene`/`Renderer`: `CreateDecal(desc)`, `UpdateDecal`, `DestroyDecal` (idempotente
como a remoção de instâncias). `WindowOptions::maxDecals`.

### Testes

Unit: matriz de projeção/caixa, fade por ângulo, reuso de slot. GPU: decal sobre
plano; pixel dentro da caixa muda, fora não.

### Aceite

Decal em parede/chão, sem esticar em bordas de ângulo alto (fade), sem vazar
sobre objetos fora da caixa; custo linear no número de decals visíveis.

---

## Riscos e decisões pendentes (confirmar com o usuário antes de avançar)

- **Profiling**: não encontrei timestamps por passe no código. Se a meta de
  custo (ms) for exigida, adicionar um helper de `vk::QueryPool` por stage é uma
  tarefa prévia (pequena) — peça confirmação.
- **Interação com upscaler**: FSR/XeSS esperam cor sem exposição manual?
  Hoje a exposição é aplicada na luz (pré-upscale); manter assim.
- **Compat. de plataforma**: sem mudanças de requisitos de feature Vulkan; se
  uma fase exigir extensão nova (ex.: `samplerCubeArray` já é core), validar em
  `PhysicalDeviceBuilder`.
- **Tamanho dos PRs**: fases 2 e 4 devem ser divididas em 2a/2b e 4a/4b (PRs
  separados).
