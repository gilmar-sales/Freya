# Upscaler: débito técnico

Pendências conhecidas do upscaling (FSR 3.1 e a base `IUpscaler`). Cada item
diz o que falta, por que importa e o que é preciso para resolver.

## Máscara reativa (reactive / responsive pixel mask)

**Estado:** implementada para FSR (`dispatch.reactive`) e XeSS
(`responsivePixelMaskTexture`). Não usa `transparencyAndComposition`.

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
- O valor é `alpha`, sem ponderação extra. Ainda não validado visualmente:
  conferir no `TranslucencyShowcase`.

## Velocity de objetos sem motion vector

**Estado:** a velocity dos pixels translúcidos continua zero. A máscara acima
cobre o efeito de histórico, mas não corrige a velocity em si.

**Impacto:** residual apenas onde a máscara é parcial (bordas de translúcido).

## Motion blur com jitter

**Estado:** o motion blur (desligado por padrão) lê a velocity, que contém o
jitter quando o upscaler está ativo.

**Impacto:** borrão levemente deslocado a cada frame quando motion blur e
upscaler estão ligados juntos.

**Para resolver:** remover o jitter da velocity lida pelo motion blur, por
exemplo subtraindo a diferença de jitter do frame atual e do anterior.

## Aviso de validação `rw_luma_history`

**Estado:** aparece em todo dispatch do FSR. O shader interno do FSR acessa a
imagem como `Rgba8`, e a view é `R16G16B16A16_SFLOAT`.

**Impacto:** não foi determinado se o resultado é usado. Pode ser só um aviso
do SDK, mas não foi verificado contra a versão em uso.

**Para resolver:** comparar com a view esperada pelo SDK 1.1.4 e confirmar se o
aviso existe no exemplo oficial.

## Corte de câmera por distância fixa

**Estado:** o histórico do upscaler é resetado quando a câmera anda mais de
5 m em um update (`kCameraCutDistance` em `Renderer.cpp`).

**Impacto:** cortes por rotação brusca (sem mudança de posição) não resetam o
histórico. Movimentos rápidos pequenos podem ser tratados como corte.

**Para resolver:** detectar também a mudança de orientação, ou expor um reset
explícito na API.

## Plataformas

**Estado:** FSR 3.1 funciona só no Windows, pela DLL oficial
`amd_fidelityfx_vk.dll`. O port do ffx-api para Linux parou porque o compilador
de shaders do SDK depende de headers e executáveis do Windows.

**Impacto:** sem upscaling no Linux.

## Testes

**Estado:** a geometria do jitter tem testes unitários. O sinal do
`jitterOffset` e da escala dos motion vectors só foi validado visualmente. O
teste de smoke do FSR cobre inicialização e dispatch, não a qualidade.

**Para resolver:** um teste de GPU que renderiza uma cena estática com jitter
e confirma que a saída não oscila.
