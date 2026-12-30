# Plano de melhorias do PBR da Freya

**Objetivo**: corrigir os erros de energia do shading atual e depois evoluir o
modelo até o nível de referência (Filament, Frostbite, Unreal).

**Status**: fases 0 a 5 feitas, com testes, exceto as unidades físicas
(fase 5, item 4), a normal geométrica do clearcoat (fase 2) e a captura de cena
para probes (fase 4). Da fase 6 estão feitas a
transmissão com roughness e os parâmetros do OpenPBR; o resto é sob demanda.
Comparação visual em [Antes e depois](#antes-e-depois).

## 1. O que existe hoje

- Deferred com GGX (D), Schlick-GGX separável (G), Schlick (F) e Lambert.
- IBL split-sum: cubemap prefiltrado, LUT BRDF 256² e irradiância em SH9,
  tudo calculado na CPU com cache em disco.
- Clearcoat, emissivo, area lights por LTC, VSM, SSAO, SSR, WBOIT com refração.
- Exposição (manual ou automática), ACES (ajuste de curva) e gamma 2.2.

A base é boa: G-buffer compacto, luzes com janela de alcance (Karis 2013),
culling por tile e SH para o difuso.

## 2. Bugs

| # | Problema | Onde | Efeito | Confiança |
|---|---|---|---|---|
| B1 | `max(denom, 1e-4)` trunca o D do GGX | `Shaders/Include/pbr_brdf.inc:14` | Highlights de superfícies lisas quase somem | Alta (numérico) |
| B2 | Irradiância gravada numa convenção de direção e lida na antípoda | `IBLService.cpp` (`convolveIrradiance`) e `IrradianceSh.hpp` | O difuso de `N` recebe a luz de `-N` | Alta (espelho numérico) |
| B3 | Difuso do IBL sem `/π` | `pbr_ibl.inc` (`irradiance * albedo`) | Difuso ambiente π vezes mais claro | Alta |
| B4 | Area light dividida por `2π` de novo | `ltc.inc` (retorno de `calculateAreaLight`) | Area lights cerca de 6,3x mais fracas | Alta (numérico) |
| B5 | LUTs LTC são uma aproximação inventada, não o ajuste de Heitz | `IBLService::generateLtcLuts` | Forma e energia do especular erradas; sem clipping de horizonte | Alta |
| B6 | Normal map BC5 sem reconstrução de Z | `gbuffer.frag` | Com BC5, `z = -1` | Alta, se alguém usar BC5 |
| B7 | Tangente sem sinal (`B = cross(N, T)`) | `Vertex.hpp`, `gbuffer.vert` | Normal map invertido em UVs espelhadas | Alta |
| B8 | Material sem textura usa a textura preta em metalness e emissivo | `MaterialPool.cpp` (`resolveIndex`) | `metallicFactor` e `emissiveFactor` ignorados | Alta (renderizado) |
| B9 | Flag global de flip do `stb_image` | `TexturePool.cpp` | HDR carregado depois de um `TexturePool` entra de cabeça para baixo | Alta (teste) |
| B10 | Area light vira luz pontual no clearcoat e no OIT | `resolveLight` (`pbr_light.inc`), `pbr_shade.inc`, `oit_accum.frag` | Brilho e forma não acompanham o LTC das superfícies opacas | Alta (leitura de código) |
| B11 (corrigido) | Instância espelhada: `SceneTransform::FromMatrix` descartava o espelhamento e o shader invertia a normal | `SceneTransform.cpp`, `gbuffer.vert` | Transformação errada; lado visível sombreado como verso | Alta (teste) |
| B12 (corrigido) | Highlight do clearcoat ignora sombra | `calculateClearcoatLight` | Brilho do coat aparece dentro da sombra | Alta (leitura de código) |
| B13 (corrigido) | Destruir a aplicação não liberava a memória de GPU | `~AbstractApplication`: os caches de serviços formavam ciclos com os providers | Nada era destruído, nem o device; cerca de 323 MB por aplicação no mesmo processo, e `FreyaGpuTests` num processo só esgotava a memória | Alta (medido); fora do escopo do PBR |
| B14 (corrigido) | O `UpdateCamera` de 3 argumentos usava o aspecto da janela, não o do viewport | `ClearProjections` e `UpdateCamera` (`Renderer.cpp`) | Depois de `SetViewportTarget` com outra proporção, a imagem saía esticada (um quadrado de 60×60 px aparecia com 96×60) | Alta (medido nos testes); fora do escopo do PBR |
| B15 (corrigido) | Um descriptor set era atualizado enquanto um command buffer ainda o usava | `IndirectDrawSystem`: o índice do frame só avançava quando a cena era enviada, e o crescimento de `prevSources` reescrevia os sets de todos os frames | A validation layer acusava `VUID-vkUpdateDescriptorSets-None-03047` em quatro testes de GPU | Alta (medido); fora do escopo do PBR |

**B1.** Em `NdotH = 1`, o D correto é `1/(π·α²)`. O clamp ativa para roughness
abaixo de ~0,27:

| roughness | D correto | D no shader |
|---|---|---|
| 0,045 | 77 625 | 0,041 |
| 0,10 | 3 183 | 1,0 |
| 0,20 | 199 | 16 |
| 0,35 | 21,2 | 21,2 |

Afeta também o clearcoat, que usa roughness baixa. Correção: a forma do
Filament, com `1 - NdotH²` calculado como `dot(cross(N,H), cross(N,H))`, sem
clamp no denominador.

**B2.** `DirectionFromEquirect` usa `v = 0` para cima e `phi = 2πu`.
`ProjectIrradianceSh` e `SampleSphericalMap` usam `v = 0` para baixo e
`phi = 2π(u - 0,5)`. Para todo texel, a direção lida é o negativo da gravada.
Os testes de `IrradianceShSpec.cpp` passam porque geram o mapa com a convenção
do leitor. O caminho sem SH (`oit_accum.frag`) lê o mesmo mapa e tem o mesmo
erro.

**B3.** `convolveIrradiance` devolve a irradiância `E` (um ambiente constante 1
resulta em π). A radiância Lambertiana é `albedo · E / π`.

**B4.** O ajuste `a/b` de `IntegrateEdgeVec` já vale `θ / (2π·sin θ)` (em
`x = 0` dá 0,25), então a soma já é o fator de forma normalizado.

**Atenção**: B2, B3 e B4 mudam o visual de todos os exemplos. Vários usam
`SetIblIntensity` entre 0,04 e 0,2, possivelmente para compensar B3. Retune
depois das correções. B2 exige subir `kIblCacheVersion`.

**B10.** Fora do LTC, o painel vira um ponto no centro, atenuado por
`radius / (d² + 1)` com o `radius` padrão (10) de `Light`, sem relação com o
tamanho ou a radiância do painel. Depois de B4 a diferença para as superfícies
opacas ficou maior. Correção: avaliar o LTC também no coat (lóbulo com o
roughness do coat) e no `oit_accum.frag`, que precisa das duas LUTs.

**B8** contrariava o glTF, em que o fator sozinho vale. Corrigido: a textura
padrão é branca, e um fator não informado vale 1 com textura e 0 sem ela.

## Antes e depois

`Examples/PbrShowcase` renderiza um cenário por situação, com câmera fixa:

```sh
cmake --build build --parallel --target PbrShowcase
python3 Examples/PbrShowcase/capture.py render build/Examples/PbrShowcase out/after
python3 Examples/PbrShowcase/capture.py compare out/before out/after out/compare
```

![Furnace, orientação, highlights e fatores](images/pbr/antes-depois-1.png)
![Metal/roughness, garrafa, clearcoat e vidro](images/pbr/antes-depois-2.png)
![Normais, emissivo e area light](images/pbr/antes-depois-3.png)
![Highlights ampliados](images/pbr/highlights-zoom.png)

- **furnace**: os dielétricos brancos deixam de brilhar mais que o ambiente. Os
  metais rugosos continuam escurecendo (multiple scattering, fase 2).
- **orientation**: o difuso passa a ter o céu em cima.
- **highlights**: os picos em roughness baixa aparecem.
- **factors**, **emissive**: nas folhas acima ainda mostram B8; o resultado
  corrigido está abaixo.
- **arealight**: nas folhas acima ainda mostra B4 e B5; o resultado corrigido
  está na seção Area lights.

![Fatores sem textura, antes e depois de B8](images/pbr/antes-depois-b8.png)

## Area lights

B4 e B5 corrigidos: a divisão extra por `2π` saiu de `ltc.inc` e as LUTs
inventadas deram lugar às tabelas de Heitz et al.
(`src/Freya/Vendor/ltc`, [licença](third-party-notices.md)).

![Area light, antes e depois](images/pbr/antes-depois-arealight.png)

No piso liso o retângulo da luz passa a ser refletido com bordas nítidas, e o
borrão cresce com o roughness. Os testes `PbrAreaLight` comparam um metal com
a integral numérica do GGX (Smith height-correlated) sobre o retângulo, e uma
luz que cobre o hemisfério com o furnace. Antes: 8 contra 214 esperado
(roughness 0,25) e 7 contra 80 (0,6).

A intensidade de uma area light agora é a radiância do painel. Quem compensava
o erro precisa dividir por cerca de `2π`; o IndustrialPipeLamp foi de 1,5 para
0,24.

## Tangentes espelhadas

B7 no `NormalTangentMirrorTest`: nas colunas com UVs espelhadas o relevo
aparecia invertido.

![UVs espelhadas, antes e depois](images/pbr/antes-depois-tangente.png)

`Vertex` ganhou `tangentSign` logo após `tangent`. Quem monta vértices por
inicialização posicional precisa incluir o campo; a designada e a atribuição
não mudam.

## Energia

![Furnace, metal/roughness, garrafa e clearcoat](images/pbr/antes-depois-energia.png)

No `furnace` as esferas somem no fundo: metais rugosos devolvem toda a luz. Os
testes `PbrEnergy` cobrem um metal branco e um colorido no furnace e o sol
sobre um metal rugoso. Antes: 129 contra 205 esperado, 118 contra 140 e 113
contra 163. Superfícies rugosas ficam mais claras, sobretudo metais.

## Clearcoat

![Clearcoat, antes e depois](images/pbr/antes-depois-clearcoat.png)

Os testes `PbrClearcoat` cobrem o furnace em ângulo rasante, o F0 da base e o
highlight do sol. Antes: 174 contra 146 esperado, 144 contra 118 e 159 contra
174.

## Specular AA

Cenário `specaa`, câmera andando 1 pixel em 8 passos
(`capture.py shimmer`). Número de pixels que variam mais que o limiar:

| Limiar (0 a 255) | Sem filtro | Kernel pela metade | Kernel completo (adotado) |
|---|---|---|---|
| > 32 | 6480 | 7941 | 8494 |
| > 64 | 3717 | 3379 | 2897 |
| > 128 | 925 | 208 | 76 |

As variações fortes (o cintilar) quase somem. As fracas aumentam, porque o
reflexo passa a ocupar mais pixels. O custo: metais lisos pequenos ou muito
curvos, e as bordas das silhuetas, ficam mais rugosos e claros. Se incomodar,
a seção 5.6 do artigo propõe um kernel menor, ou `kSpecularAaMax` pode baixar.

![Sem filtro, meio kernel e kernel completo](images/pbr/specular-aa.png)

## 3. Plano

Tamanho relativo: P, M ou G.

### Fase 0: rede de segurança (M), concluída

- ~~**Furnace test**~~: varredura de roughness x metalness em
  `PbrEnergy.WhiteFurnaceHoldsForEveryRoughnessAndMetalness`. Metalness
  intermediário perde energia pela mistura de F0 do modelo
  metallic-roughness (em 0,5, de 0,76 no liso a 0,66 no roughness 1).
- ~~Teste do bake de irradiância até o SH~~: `IrradianceShSpec.cpp`.
- Capturas de referência: ficaram a cargo do `capture.py compare` do
  PbrShowcase, sem imagens douradas no repositório, que seriam frágeis entre
  GPUs.

### Fase 1: correções (P/M)

1. ~~B1, B2, B3 e B9~~, feitos. Testes em `PbrLightingSpec.cpp` e
   `IrradianceShSpec.cpp`; `kIblCacheVersion` subiu para 3. Junto, a saída HDR
   passou a ser limitada a 64000 para o novo pico não virar infinito.
2. ~~B4 e B5~~, feitos. Tabelas de Heitz em `src/Freya/Vendor/ltc`; testes
   `PbrAreaLight` em `PbrLightingSpec.cpp`.
3. ~~B6~~, feito. O `MaterialPool` marca o material quando o mapa de normais é
   BC5 e o shader reconstrói `z = sqrt(1 - x² - y²)`.
4. ~~B7~~, feito. `Vertex::tangentSign` vem da orientação dos UVs na
   importação (o `mBitangents` do Assimp não serve: o sentido muda conforme o
   arquivo traga ou não `TANGENT`). MikkTSpace continua por avaliar.
5. ~~Trocar a heurística "normal branca > 0,99" por comparação de índice~~, feito.
6. ~~B10~~, feito. `calculateAreaLight` avalia o lóbulo base e o do coat, e o
   passe transparente passou a ter as duas LUTs. Testes `PbrAreaLight` com
   clearcoat e com material `Blend`.

### Fase 2: energia e BRDF (M)

1. ~~**Smith height-correlated**~~, feito, nas luzes diretas e na LUT
   (`kIblCacheVersion` 4).
2. ~~**Multiple scattering** no IBL~~, feito (Fdez-Agüera, JCGT 2019).
3. ~~**Compensação nas luzes diretas**~~, feito: `1 + F0·(1/r - 1)`, também nas
   area lights (com o `r` das tabelas LTC).
4. ~~**Fresnel do split-sum**~~: ficou `F0 · x + y`, o albedo exato de um
   espalhamento para a BRDF da LUT.
5. **Clearcoat**:
   - ~~visibilidade de Kelemen nas luzes diretas, `1 - Fc` sobre toda a base e
     F0 da base sob o coat~~, feito. O F0 segue o Filament; o sample viewer do
     glTF não o altera, e sob o coat um dielétrico quase perde o especular da
     base.
   - **Pendente:** normal geométrica no coat. O G-buffer só guarda uma normal;
     seria preciso um alvo a mais (cerca de 4 B/px).
6. ~~`ssr.comp` repete o especular IBL novo~~, feito.

### Fase 3: aliasing e oclusão (M)

Fazer logo depois de B1: com o D correto, os highlights vão cintilar.

1. ~~**Specular AA geométrico**~~, feito: equação 13 do JCGT 2021 em
   `specular_aa.inc`, nos caminhos deferred, terrain e translúcido. Impostores
   ficam de fora. Ver [medições](#specular-aa).
2. ~~**Variância do normal map nos mips**~~, feito no shader (Toksvig com a
   variância vMF de Han et al.): os mips por blit não renormalizam, então o
   comprimento da amostra mede a divergência. Só vale para normal maps de três
   canais; BC5, triplanar, terrain e impostores ficam de fora.
3. ~~**Specular occlusion**~~, feito (Lagarde/Filament): IBL, coat e SSR.
4. ~~**GTAO**~~, feito (Jimenez, SIGGRAPH 2016): `ssao.comp` integra o
   horizonte de 3 fatias por pixel, e o difuso (IBL e ambiente) recupera o
   multi-bounce pelo albedo. A API de SSAO não mudou; os padrões de
   `ssaoPower` e `ssaoIntensity` passaram a 1.

### Fase 4: qualidade do IBL (M/G)

1. ~~**Filtered importance sampling**~~, feito (GPU Gems 3, cap. 20): o
   ambiente vira um cubo com mips e cada amostra lê o mip do tamanho do ângulo
   sólido que representa. As manchas das superfícies rugosas sumiram.
2. ~~Bake em compute shader~~, feito (`IblBaker`, `Shaders/Ibl/`): faces de
   256². A irradiância e a LUT de BRDF continuam na CPU, com cache em disco.

   ![Prefilter antes e depois](images/pbr/antes-depois-prefilter.png)
3. ~~Ligar o IBL ao céu procedural~~, feito: com `SkyMode::Procedural` o
   ambiente é o gradiente desenhado, sem o disco do sol (ele é uma luz). Lido
   na inicialização; nuvens e névoa não iluminam.
4. ~~**Reflection probes**~~, feito: 4 probes por janela, com caixa,
   fade e correção de paralaxe (`Renderer::SetReflectionProbe`). O ambiente vem
   de um `.hdr` fornecido pela aplicação; **capturar a cena em runtime ficou de
   fora**, e o difuso continua o do ambiente global.

### Fase 5: cor, texturas e unidades (M)

1. ~~Albedo e emissivo em formatos `*_SRGB`~~, feito:
   `TextureColorSpace::Srgb` no `TexturePool`, usado pelo importador e por
   `CreateFromTextureFiles`. O padrão continua `Linear` (UI, partículas,
   dados); o shader decodifica as que ficaram assim.
2. ~~Curva sRGB exata na saída e dithering~~, feito no composite (ruído de
   gradiente intercalado, meio código). Os tons escuros ficam mais escuros que
   com a potência 1/2,2.
3. ~~Tonemapper selecionável~~, feito: `Tonemapper::Aces` (padrão), `AgX` e
   `KhronosNeutral` (`SetTonemapper`).
4. Unidades físicas (lux, lumen, candela, EV100), como no Frostbite. É uma
   **mudança de API**: hoje `radius` funciona como intensidade. Vale um modo
   opcional. **Fora desta rodada**, por decisão do autor.
   Plano detalhado em
   [plano-unidades-fisicas.md](plano-unidades-fisicas.md).

### Fase 6: materiais novos (G, sob demanda)

| Recurso | Referência | Observação |
|---|---|---|
| Difuso EON | SIGGRAPH 2025; JCGT 2025 | Oren-Nayar que conserva energia |
| Anisotropia | Filament | Precisa de tangente no G-buffer |
| Sheen (tecido) | LTC sheen; OpenPBR | Novo lóbulo |
| Transmissão com roughness (feito) | OpenPBR, `KHR_materials_volume` | Refração amostrando mips da cena, com espessura e absorção |
| Parâmetros alinhados ao OpenPBR (feito) | OpenPBR | `OpenPbrSurface`; sem `specular_color`, `coat_ior` e texturas de specular/transmissão |

O RT2 passou a RGBA8 (o B guarda o F0 do dielétrico) e só o A está livre;
anisotropia e sheen exigem um alvo extra ou um caminho forward. Decidir antes de começar.

## 4. Ordem recomendada

`Fase 0 → Fase 1 → Fase 3 (item 1) → Fase 2 → resto da 3 → 4 → 5 → 6`

## 5. Fontes

Lidas nesta revisão:

- [Filament: Physically Based Rendering](https://google.github.io/filament/main/filament.html)
  (GGX, Smith, compensação de energia e F0 do clearcoat lidos na íntegra;
  specular AO, split-sum e atenuação do IBL sob o coat só por resumo)
- [Fdez-Agüera, JCGT 2019](https://www.jcgt.org/published/0008/01/03/paper.pdf)
- [LTC, código de referência de Heitz et al.](https://github.com/selfshadow/ltc_code)
- [GPU Gems 3, cap. 20](https://developer.nvidia.com/gpugems/gpugems3/part-iii-rendering/chapter-20-gpu-based-importance-sampling)
  (as equações são imagens; a fórmula exata do mip precisa ser conferida)
- [SIGGRAPH 2025, Physically Based Shading](https://blog.selfshadow.com/publications/s2025-shading-course/)
  (programa do curso)

Localizadas, mas não lidas; conferir antes de implementar:

- [Hammon, GDC 2017](https://gdcvault.com/play/1024478/contactUs)
- [Lagarde e de Rousiers, Frostbite PBR](https://blog.selfshadow.com/publications/s2014-shading-course/)
- [Tokuyoshi e Kaplanyan, JCGT 2021](https://www.jcgt.org/published/0010/02/02/paper-lowres.pdf)
- [EON](https://arxiv.org/pdf/2410.18026)
- [OpenPBR](https://arxiv.org/html/2512.23696v1)

Citadas de memória: Karis 2013 (split-sum; o PDF excede o limite de download),
Jimenez 2016 (GTAO), Toksvig/LEAN, MikkTSpace, AgX e PBR Neutral.
