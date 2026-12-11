# Upscaler: débito técnico

Pendências conhecidas do upscaling (FSR 3.1 e a base `IUpscaler`). Cada item
diz o que falta, por que importa e o que é preciso para resolver.

## Máscara reativa (reactive / transparency-and-composition)

**Estado:** não implementada. O `UpscaleFrameInputs` não tem reactive mask e o
`Fsr3Upscaler` não passa `reactive` nem `transparencyAndComposition` ao
dispatch.

**Impacto:** pixels de translúcidos (OIT), billboards e partículas não escrevem
velocity, então o FSR reaproveita histórico errado neles. Resultado esperado:
fantasmas e rastros atrás de efeitos.

**Para resolver:** os passes de translúcido e billboard escrevem uma máscara
R8 (render resolution), limpa a cada frame, e o `Fsr3Upscaler` a passa como
`reactive` (e, se necessário, `transparencyAndComposition`). A alternativa
mais barata é o `ffxDispatchDescUpscaleGenerateReactiveMask` do SDK, menos
preciso.

## Velocity de objetos sem motion vector

**Estado:** pixels sem geometria opaca (translúcidos, billboards) têm velocity
zero. O jitter não é cancelado neles.

**Impacto:** tremor residual nesses pixels, a ser verificado visualmente.

**Para resolver:** junto com a máscara reativa acima.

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
