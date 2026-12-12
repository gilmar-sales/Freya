# Upscaler: débito técnico

Pendências conhecidas do upscaling (FSR 3.1 e a base `IUpscaler`). Cada item
diz o que falta, por que importa e o que é preciso para resolver.

## Máscara de transparência e composição (FSR)

**Estado:** o resolve do WBOIT grava a mesma cobertura translúcida em
`transparencyAndComposition` (R8) e na máscara reativa. Ela é passada ao FSR, e
o XeSS não recebe essa máscara.

**Impacto:** o FSR recebe a cobertura duas vezes, uma como peso de acumulação
(reativa) e outra como proteção de histórico (composição). O efeito combinado
ainda não foi medido isoladamente.

**Para resolver:** comparar com e sem a máscara de composição no
`TranslucencyShowcase`. Se não ajudar, remover o campo do resolve.

## Máscara reativa (reactive / responsive pixel mask)

**Estado:** implementada para FSR (`dispatch.reactive`) e XeSS
(`responsivePixelMaskTexture`). Não usa `transparencyAndComposition`.
Validada visualmente no `TranslucencyShowcase`.

**Como funciona:** uma imagem R8 em resolução de render, uma por frame em
voo, é escrita em duas etapas. O resolve do WBOIT grava a cobertura
translúcida (`alpha` do fragmento, derivado de `reveal`). Depois, o HDR do
billboard escreve `alpha` com blend `max`, então billboards sobrepostos
mantêm a maior cobertura. A máscara fica em `ShaderReadOnly` entre passes, e
uma barreira antes do upscaler liga a escrita de cor à leitura em compute.

**Impacto:** pixels de translúcidos e billboards têm velocity zero, então o
histórico não deve ser reaproveitado ali. Sem a máscara havia fantasmas e
rastros atrás de efeitos.

**Limitações:**
- O billboard LDR (pós-composite, sem upscale) não escreve máscara, porque
  não passa pelo upscaler.
- Se o passe translúcido não existir, os billboards HDR não são desenhados
  (o caminho antigo, direto na cena, foi removido). Hoje o passe é sempre
  construído com o renderer.
- O valor é `alpha`, sem ponderação extra.

## Velocity de translúcidos e dilatação

**Estado:** translúcidos (WBOIT) não escrevem no G-buffer de velocity. Antes,
o upscaler lia a velocity do opaco atrás deles. Agora:

- O accum do WBOIT calcula a velocity de cada fragmento com o mesmo esquema do
  gbuffer (inclusive ossos anteriores) e acumula `v · alpha · w / 3000`. O
  resolve divide pela soma de pesos e grava a velocity do translúcido.
- Antes do upscaler, `velocity_dilate.comp` pega, em cada pixel, a velocity do
  ponto mais próximo numa vizinhança 3x3 e mistura a velocity do translúcido
  pela sua cobertura.

**Impacto:** bordas de objetos opacos na frente de outro herdam o próprio
movimento. Translúcidos usam o próprio movimento, com a cobertura como peso.

**Limitações:** a velocity de translúcidos é média ponderada, então várias
camadas no mesmo pixel viram uma média. Billboards continuam sem velocity
própria (a máscara reativa cobre o histórico deles).

**Para resolver:** validar visualmente no `TranslucencyShowcase` e no Sponza.

## Motion blur com jitter

**Estado:** o motion blur (desligado por padrão) lê a velocity, que contém o
jitter quando o upscaler está ativo.

**Impacto:** borrão levemente deslocado a cada frame quando motion blur e
upscaler estão ligados juntos.

**Para resolver:** remover o jitter da velocity lida pelo motion blur, por
exemplo subtraindo a diferença de jitter do frame atual e do anterior.

## Sharpening pós-upscaler

**Estado:** passe RCAS (`Shaders/Post/sharpen.comp`) após o upscaler, igual para
FSR e XeSS. Controlado por `FreyaOptions::sharpness` e pelo slider do overlay.
Com 0 é uma cópia exata. O sharpening próprio do FSR continua desligado.

**Impacto:** o passe roda sempre que há upscaler, mesmo com sharpness 0, então
custa um compute extra por frame.

**Para resolver:** conferir no log de validação que o passe não gera avisos
com sharpness acima de 0, e confirmar as constantes do lobe com o código do
FSR 1.0, porque foram escritas de memória. Se o custo importar, pular o
dispatch quando o valor é 0.

## Aviso de validação `rw_luma_history`

**Estado:** aparece em todo dispatch do FSR. O shader interno do FSR acessa a
imagem como `Rgba8`, e a view é `R16G16B16A16_SFLOAT`.

**Impacto:** não foi determinado se o resultado é usado. Pode ser só um aviso
do SDK, mas não foi verificado contra a versão em uso.

**Para resolver:** comparar com a view esperada pelo SDK 1.1.4 e confirmar se o
aviso existe no exemplo oficial.

## Resolvido

- **Tremulação dependente da resolução:** a causa era o render extent do
  renderer (arredondado com `lround`) não bater com o `ceil` do XeSS. Com isso
  o contexto do XeSS era recriado a cada resize e o upscaler não rodava em
  algumas resoluções. Agora o render extent vem do backend (`QueryRenderExtent`).
- **Presets do XeSS:** Ultra Quality Plus e Ultra Quality, com os fatores do SDK
  1.3+ (`xessGetOptimalInputResolution`).
- **Jitter:** sequência mais longa (32·s² no XeSS, 4× a contagem do SDK no FSR),
  para reduzir o shimmer.

## Corte de câmera por distância fixa

**Estado:** o histórico do upscaler é resetado quando a câmera anda mais de
5 m em um update (`kCameraCutDistance` em `Renderer.cpp`).

**Impacto:** cortes por rotação brusca (sem mudança de posição) não resetam o
histórico. Movimentos rápidos pequenos podem ser tratados como corte.

**Para resolver:** detectar também a mudança de orientação, ou expor um reset
explícito na API.

## Plataformas

**Estado:** FSR 3.1 funciona só no Windows, pela DLL oficial
`amd_fidelityfx_vk.dll`. XeSS também só no Windows, carregado em runtime de
`libxess.dll`. O port do ffx-api para Linux parou porque o compilador de
shaders do SDK depende de headers e executáveis do Windows.

**Impacto:** sem upscaling no Linux.

**Frame generation:** fora do escopo atual. O FSR 3 FG é o candidato. O XeSS-FG
é DirectX 12 apenas, segundo a documentação da Intel, então não entra no
backend Vulkan.

## Testes

**Estado:** a geometria do jitter tem testes unitários. O sinal do
`jitterOffset` e da escala dos motion vectors só foi validado visualmente. Há
testes de smoke para FSR (`FREYA_FSR3_SMOKE=1`) e XeSS (`FREYA_XESS_SMOKE=1`),
ambos com o filtro `Upscaler.*` no `FreyaGpuTests`. Eles cobrem inicialização
e dispatch, não a qualidade.

**Para resolver:** um teste de GPU que renderiza uma cena estática com jitter
e confirma que a saída não oscila.
