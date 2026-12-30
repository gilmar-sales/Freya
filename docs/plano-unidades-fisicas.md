# Plano: unidades físicas e exposição (Fase 5, item 4)

Continuação de [plano-pbr.md](plano-pbr.md). Objetivo: poder descrever uma cena
com valores de catálogo e de fotômetro (lux, candela, lumen, nits) e expor com
uma câmera (EV100), sem quebrar quem usa a escala atual.

Fora do escopo: perfis IES, temperatura de cor em Kelvin, renderização
espectral, balanço de branco e importação de `KHR_lights_punctual` (ver
"Depois").

**Status:** fases 5.4.0 a 5.4.5 implementadas. O uso está em
[physical-units.md](physical-units.md). As seções abaixo registram o plano como
foi escrito, antes da implementação.

Diferenças em relação ao plano:

- Não existe a função única de exposição para todo produtor: os shaders de
  iluminação e translúcidos usam `PreExpose()`; o emissivo continua exposto
  pela constante de blend (shaders de G-buffer do usuário não mudam).
- A iluminância do HDR é calculada do próprio mapa, não do mapa de irradiância.
- Auto exposição física: não mede o céu pintado pelo composite nem os pixels
  pretos; salta para o alvo nos primeiros `frameCount + 1` quadros.
- FSR3 recebe a pré-exposição. No XeSS `exposureScale` segue 1, porque a
  pré-exposição acompanha a exposição medida (a razão pedida é cerca de 1).
- D3: "nits como opção" virou `BillboardFlags::Nits` e
  `ParticleEmitter::colorInNits`. Superfície em nits é material iluminado com
  albedo preto e emissivo.

Ficou de fora:

- Os fatores dos translúcidos (difuso 0,15 e ambiente 0,25) continuam como
  antes: um translúcido fosco fica mais escuro que um opaco sob a mesma luz.
- FSR3 e XeSS não foram testados em uma janela física.

## 1. O que existe hoje

A forma do cálculo já é quase fotométrica: o difuso é `albedo/π`, a direcional
entra como irradiância e a área LTC como radiância. O que falta é convenção,
câmera e consistência.

| Fonte | Hoje | Equivalente físico |
|---|---|---|
| Direcional | `color * intensity` | iluminância em lux (já bate) |
| Ponto / spot | `color * intensity * radius / (d² + 1)` | candela; `+1` e `radius` sobram |
| Área (LTC) | `color * intensity` | luminância em nits (já bate) |
| Emissivo | `emissiveFactor * textura` | nits (igual ao glTF) |
| IBL | HDR relativo `* iblIntensity` | precisa de calibração |
| Céu procedural, nuvens | cores e `skyIntensity` relativos | nits |
| Ambiente, névoa | constantes relativas | lux / nits |
| Exposição | multiplicador, padrão 0,7 | `1 / (1.2 * 2^EV100)` |
| Exposição automática | relativa, sobre a imagem já exposta | medição em EV100 |

Alcance automático das luzes: distância em que o pico cai abaixo de 0,01
(`LightService.cpp`, `EffectiveLightRange`). Com candelas reais esse corte perde
o sentido.

### B16: a exposição não era aplicada a tudo (corrigido)

A iluminação opaca gravava `radiance * exposure`, mas o emissivo, a reflexão e a
emissão do vidro e o céu iam para a cor da cena sem exposição. Com o padrão 0,7
ficavam 1,43x mais claros que o opaco.

A correção:

- O desenho de iluminação multiplica por uma constante de blend o que o
  G-buffer já deixou na cor da cena (o emissivo).
- `oit_accum.frag` expõe o que o vidro reflete e emite; o transmitido já chega
  exposto.
- `composing.frag` expõe o céu procedural, as nuvens e a névoa do céu. O clear
  color continua referido à tela.
- Unlit, partículas, billboards e UI não mudam (D3).

Cobertura: `PbrExposure.EmissiveLitAndSkyShareOneExposure` e
`Transmission.TheExposureAppliesOnce`.

## 2. Decisões antes de começar

| # | Pergunta | Recomendação |
|---|---|---|
| D1 | Modo físico é o padrão? | Não. `LightUnits::Relative` (atual) e `Physical`, por janela |
| D2 | Como expressar unidades na API? | `Light::intensity` passa a ser lux, candela ou nits conforme o tipo; helpers `LumensToCandela`, etc. No modo físico, `radius` é ignorado |
| D3 | Unlit, partículas, billboards, UI | UI e clear color seguem referidos à tela. Unlit e partículas: brilho relativo à exposição por padrão, nits como opção |
| D4 | Corrigir B16 muda o visual atual | Corrigir, e subir o fator dos emissivos dos exemplos onde preciso |
| D5 | Unidade de distância | 1 unidade = 1 m, como o glTF. Documentar |

Sobre D4: com exposição 0,7, emissivo e vidro escurecem para 0,7x. Quem usa
exposição 1 não vê diferença.

## 3. Fases

Tamanhos: P (pequeno), M (médio), G (grande).

### 5.4.0: rede de segurança (P)

- Imagens de referência dos exemplos no modo atual.
- Feito com a correção do B16: o teste de que um emissivo e um opaco iluminado
  com a mesma radiância, a exposição 0,5, dão o mesmo pixel.

### 5.4.1: um só espaço de exposição (M)

O B16 já está corrigido; falta o que a escala física exige.

- Todo produtor de radiância grava valor **pré-exposto**: emissivo, unlit,
  translúcido (sem expor de novo o que foi transmitido), céu, nuvens, névoa,
  billboards conforme D3.
- Uma função única em `Include/`, no lugar de cada shader multiplicar do seu
  jeito.
- Auditar o que captura radiância (reflection probes, SSR, prévia da UI), para
  guardar valores não expostos ou desfazer a exposição.

### 5.4.2: câmera e EV100 (M/G)

- `exposure = 1 / (1.2 * 2^EV100)`; `EV100 = log2(N²/t * 100/S)` para quem
  preferir abertura, tempo e ISO; compensação em EV.
- Exposição automática em EV100: `EV100 = log2(Lavg * 100 / 12.5)`. O histograma
  desfaz a pré-exposição antes de medir.
- **Realimentar a pré-exposição** com a exposição do quadro anterior, como o
  Frostbite. Sem isso, um `R16G16B16A16Sfloat` não cobre de uma sala a um dia de
  sol: o teto é 65504 (`kMaxHdrRadiance` = 64000) e o escuro perde precisão.
- Ler o valor adaptado com a latência dos frames em voo; tratar o primeiro
  quadro e o corte de câmera.
- Upscalers: informar a pré-exposição (`preExposure` no FSR3, hoje fixo em 1;
  `exposureScale` no XeSS) para o histórico não piscar quando ela muda.

### 5.4.3: luzes analíticas (M)

| Tipo | Entrada | Conversão |
|---|---|---|
| Direcional | lux | nenhuma |
| Ponto | candela ou lumen | `I = Φ / (4π)` |
| Spot | candela ou lumen | `I = Φ / π` (Frostbite: o refletor absorve, o ângulo não muda o brilho) |
| Área retangular | nits ou lumen | `L = Φ / (A π)` |

- Atenuação: `janela(d/alcance) / max(d², 0.01²)`. A janela atual já é a do
  `KHR_lights_punctual`; só troca `radius / (d² + 1)`, e a conversão fica na
  CPU.
- Alcance: preferir explícito. O automático passa a usar um limiar de
  iluminância em lux, configurável; um limiar preso à exposição faria o culling
  mudar com a câmera.
- O OIT percorre todas as luzes e precisa das mesmas regras.

### 5.4.4: emissivo, céu e IBL (M/G)

- Emissivo em nits: `emissiveFactor * KHR_materials_emissive_strength` já é a
  definição do glTF (fator 1 = 1 cd/m²), e `emission_luminance` do OpenPBR
  também. Consequência: no modo físico, um emissivo de fator 1 é quase preto ao
  sol. Isso é correto, e os exemplos precisam de valores reais.
- IBL: calibrar por iluminância, como o HDRP. Escala = lux desejado / lux do
  hemisfério superior do HDR (sai do mapa de irradiância já calculado). Manter
  `iblIntensity` como multiplicador no modo relativo.
- HDR com sol embutido soma com a direcional. Documentar, e avisar quando o pico
  do mapa for muito alto. Remover o sol automaticamente fica para depois.
- Céu procedural em nits. Referência do Frostbite: céu limpo perto de 8000,
  encoberto perto de 2000. A cor do sol das nuvens e da névoa passa a vir da
  direcional, em vez de `skySunIntensity`.
- `ambientIntensity` em lux; névoa volumétrica com as mesmas luzes.

### 5.4.5: exemplos e documentação (P/M)

- Cena no PbrShowcase em unidades reais: sol, céu, lâmpada de 800 lm.
- `docs/`: tabela de unidades, valores típicos e como migrar.

## 4. Como validar

Testes de GPU com valor esperado calculado, pelo `ViewportCapture`:

| Cena | Esperado |
|---|---|
| Lambert branco sob `E` lux de frente | `ρ E / π * 1 / (1.2 * 2^EV)` |
| Sunny 16: 100 000 lux, EV100 15, branco | 31831 nits / 39322 ≈ 0,81 |
| Ponto de `I` candela a `d` metros | igual à direcional com `E = I / d²` |
| Ponto de `4π` lumen | igual a 1 candela |
| EV100 + 1 | metade da radiância |
| Emissivo de `ρ E / π` nits | igual à superfície iluminada |
| Área cobrindo quase o hemisfério, `L` nits | `E ≈ π L` |
| Interior 300 lux e exterior 100 000 lux, auto | sem preto nem estouro após adaptar |
| Modo relativo | idêntico às referências (fora o B16) |

## 5. Riscos

- **Precisão em meia precisão.** É o risco principal; a realimentação da
  pré-exposição (5.4.2) é o que o resolve.
- **Materiais compartilhados entre janelas** em modos diferentes: o emissivo é
  do material (pool global), a exposição é da janela. Uma janela relativa e
  outra física veriam o mesmo emissivo de formas muito diferentes.
- **Shaders de técnica do usuário** que escrevem na cor da cena precisam aplicar
  a pré-exposição. É mudança de contrato; documentar em `flexibility.md`.
- **Exemplos.** Todos usam números relativos; só o PbrShowcase ganha cena física
  nesta fase.

## 6. Ordem

`5.4.0 → 5.4.1 → 5.4.2 → 5.4.3 → 5.4.4 → 5.4.5`

5.4.0 e 5.4.1 valem sozinhas: corrigem um erro que existe hoje, com ou sem
unidades físicas.

## Depois

Importar `KHR_lights_punctual` (candela e lux, direção em -Z do nó), perfis IES,
temperatura de cor, sol como disco (Frostbite 4.6) e bloom em EV.

## 7. Fontes

Lidas nos trechos indicados:

- [Lagarde e de Rousiers, Moving Frostbite to PBR 3.0](https://seblagarde.files.wordpress.com/2015/07/course_notes_moving_frostbite_to_pbr_v32.pdf):
  unidades (4.3), luzes pontuais (4.4), sol (4.6), área (4.7.1), emissivo (4.8),
  sondas (4.9.1), câmera (5.1) e pré-exposição (5.2). As fórmulas de lumen do
  spot e de área foram lidas com o PDF em texto
- [Filament](https://google.github.io/filament/main/filament.html): unidades por
  tipo de luz, validação com fotômetro e pré-exposição das luzes
- [`KHR_lights_punctual`](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_lights_punctual)
  (inteira) e [`KHR_materials_emissive_strength`](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_materials_emissive_strength)
- [Especificação glTF 2.0](https://github.com/KhronosGroup/glTF/blob/main/specification/2.0/Specification.adoc):
  metros e emissivo em cd/m²
- [OpenPBR](https://academysoftwarefoundation.github.io/OpenPBR/):
  `emission_luminance` em nits

Só pelo resultado de busca; conferir antes de implementar:

- [HDRP: HDRI Sky](https://docs.unity3d.com/Packages/com.unity.render-pipelines.high-definition@17.0/manual/hdri-sky-volume-override-reference.html)
  (modo em lux)
- [Unity, HDRI no SIGGRAPH 2016](https://blog.selfshadow.com/publications/s2016-shading-course/unity/s2016_pbs_unity_hdri.pdf)

Não consultadas: a documentação do FSR3 e do XeSS sobre pré-exposição (o campo
foi visto no header e no código).
