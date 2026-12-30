# Plano: translúcidos desalinhados com a câmera em movimento

**Objetivo**: vidros e billboards devem ser ocluídos pela geometria opaca do
próprio frame, com a câmera parada ou em movimento.

**Status**: corrigido e reproduzido em `TransmissionSpec` (oclusão em
translúcidos e billboards, vento no vidro). Falta conferir à mão o movimento da
câmera, o redimensionamento e o rastro com FSR/XeSS. O problema já existia na
`main`. As referências de linha abaixo são do código anterior à correção.

## Sintoma

Com a câmera em movimento, o vidro ganha uma faixa preta numa das bordas, ou
aparece por cima de uma coluna que deveria escondê-lo. O lado da faixa muda com
o sentido do movimento. Parado, o resultado fica correto.

## Causa

A passada de translúcidos faz o depth test contra o depth de **outro frame em
voo**.

Cada frame em voo tem a sua imagem de depth
(`DeferredCompressedPass::GetDepthImage(frameIndex)`), mas
`TranslucentFrameStage::Rebuild` (`FrameStages.cpp:533`) entrega ao builder só a
do slot corrente na hora da reconstrução. `TranslucentPassBuilder` usa essa mesma
imagem nos framebuffers de todos os slots (`TranslucentPassBuilder.cpp:827`).

Só o frame que cai naquele slot testa contra o depth certo. Os demais testam
contra o depth de um frame anterior, desenhado com outra câmera:

- onde o depth antigo tinha um oclusor que já saiu, o vidro é rejeitado, e sobra
  o fundo opaco (preto, se atrás houver só o céu escuro);
- onde o depth antigo não tinha o oclusor atual, o vidro passa por cima dele.

## Problemas relacionados

1. **Billboards** têm o mesmo erro: `BillboardVfxFrameStage::Rebuild`
   (`FrameStages.cpp:581`) e `BillboardUiFrameStage::Rebuild` (`:646`, `:652`)
   fixam um único depth, usado no depth test e no input attachment das soft
   particles (`BillboardPass.cpp:142-227`).
2. **Motion vectors dos translúcidos saem zerados.** `ctx.projection` aponta para
   `mCurrentProjection`, que não passou por `prepareDeferredProjection`
   (`Renderer.cpp:1384`). `TranslucentPass::UpdateProjection` envia então
   `renderParams`, `prevViewProjection` e `windParams` sem preencher. Como
   `oit_accum.vert` escala a velocidade por `renderParams.zw`, ela dá zero. Isso
   causa rastro no vidro com FSR/XeSS, anula o mip bias e congela o vento em
   folhagem translúcida.

## Correção

### 1. Teste que falha

Novo caso em `tests/integration/Rendering/TransmissionSpec.cpp`:

- vidro, fundo emissivo e um oclusor opaco na frente, cobrindo parte do vidro;
- mover a câmera lateralmente por alguns frames e capturar na posição final;
- comparar com a captura da mesma posição com a câmera parada;
- capturar em frames consecutivos, para passar por todos os slots.

### 2. Depth por frame nos translúcidos

- `TranslucentPassBuilder::Build` passa a receber um depth por slot
  (`std::span<const skr::Arc<Image>>`).
- O framebuffer de acumulação `i` usa `depth[i]`.
- `TranslucentFrameStage::Rebuild` monta o vetor com `GetDepthImage(i)`.

### 3. Depth por frame nos billboards

- HDR: o framebuffer `i` usa `depth[i]`.
- Soft particles: um descriptor set de input attachment por slot, ligado por
  `frameIndex` no `Draw`.
- LDR na swapchain: hoje há um framebuffer por **imagem** da swapchain, e o
  depth varia por **slot**. Criar `imagens × frameCount` framebuffers, indexados
  pelos dois.
- LDR offscreen: um framebuffer por slot.

### 4. Uniforms completos para os translúcidos

- Preparar a projeção uma vez no `EndScene`, depois de `advanceWind`, guardar em
  um membro e apontar `ctx.projection` para ele. O deferred envia o mesmo valor.
- Conferir os outros leitores de `ctx.projection`. Os vistos usam só `view` e
  `projection`, que não mudam.

### 5. Verificação

- Teste novo falhando antes e passando depois, mais `TransmissionSpec` e
  `UpscalerSpec`.
- `ctest --test-dir build -L unit`.
- Rodar `ChurchShowcase` e `TranslucencyShowcase` em Debug, movendo a câmera,
  sem erros de validação; repetir com redimensionamento de janela.
- Com FSR ligado, conferir que o vidro não deixa rastro.
- `bash scripts/format.sh --check`.

## Commits sugeridos

1. `fix(render): depth-test translucents against the frame's own depth`
2. `fix(render): depth-test billboards against the frame's own depth`
3. `fix(render): give the translucent pass the prepared camera uniforms`

O teste entra no primeiro commit.
