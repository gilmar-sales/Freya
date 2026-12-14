# Escalabilidade das animações na GPU

## Objetivo

Permitir que uma cena mantenha muitos clipes curtos e alguns longos na GPU.
O aplicativo escolhe, ao criar o renderer, quantos clipes podem ficar
residentes e quantos bytes pode gastar com amostras. Uma biblioteca maior
pode continuar na CPU e carregar clipes sob demanda.

Primeira meta de validação proposta — 256 clipes simultâneos de 60 frames
com 64 juntas. São 983.040 amostras, ou 15 MiB quantizados e 45 MiB em
float, fora cabeçalhos e demais buffers. Usar 16 e 48 MiB nos respectivos
testes. Manter o custo padrão atual para aplicações existentes.

## Diagnóstico

| Recurso | Situação atual | Consequência |
|---|---|---|
| Contrato público | `kGpuAnimMaxClips = 24` em `include/Freya/Core/Limits.hpp` | O SkinnedFox simula pressão com 28 clipes e pode contar expulsões antes de o cache encher. |
| Passe interno | `kMaxClips = 32` em `src/Freya/Core/Gpu/GpuAnimPass.hpp` | O builder dimensiona os cabeçalhos e o Impl mantém um array fixo. |
| Amostras float | 65.536 × 48 bytes = 3 MiB | 2.048 amostras por slot, ou 32 frames com 64 juntas. |
| Amostras quantizadas | 196.608 × 16 bytes = 3 MiB | 6.144 amostras por slot, ou 96 frames com 64 juntas. |

Em `src/Freya/Core/Gpu/GpuAnimPass.cpp`, `JointsPerClipSlot()` divide
o total de amostras pelo número de slots. Um clipe de 120 frames com 64
juntas precisa de 7.680 amostras e falha nos dois formatos mesmo com o
cache vazio. Dobrar apenas o número de slots reduz pela metade cada fatia.

`EnsureClipResident` faz buscas lineares sob spinlock, pode expulsar antes
de validar o novo clipe e espera o dispositivo inteiro na expulsão.
`UploadBakes` limpa o cache, trunca a quantidade e pula entradas grandes.
Os dois caminhos precisam adotar a mesma política de capacidade.

## Decisão de arquitetura

Separar o **índice do cabeçalho** da **posição das amostras**. Cada clipe
residente ocupa um índice estável e um intervalo contíguo de
`frameCount × jointCount` amostras. O índice só muda de dono após a
última referência terminar. O endereço pode variar entre carregamentos.

`Shaders/Anim/skin_bake_body.inc` já usa `clips[]` e lê
`jointsBase + frame * jointCount + joint`. Preservar o layout de
`GpuClipHeader`, o formato das instâncias e as duas variantes do shader.
Começar com um buffer de amostras alocado na inicialização. Adiar crescimento
em execução, paginação e compactação até medir a necessidade.

## Etapas de implementação

### 1. Extrair e testar a política de residência na CPU

- Criar um componente privado sem Vulkan. Usar vetor de slots, mapa de
  chave para índice, lista de índices livres e fila LRU com atualização
  em tempo constante. Manter chave, pin, início e tamanho por residente.
- Gerir intervalos livres ordenados por endereço. Começar com o primeiro
  intervalo que comporta o pedido, dividir a sobra e unir vizinhos ao liberar.
- Validar chave, dimensões, tamanho da origem e produtos em 64 bits antes
  de alterar o cache. Planejar as expulsões em memória temporária somente
  quando faltar espaço. Confirmar apenas se houver índice e intervalo.
  Preservar os residentes se o pedido falhar.
- Testar em `FreyaTests` o encaixe exato, liberação em ordens diferentes,
  fragmentação, múltiplas vítimas, pins, chaves repetidas, overflow e falta
  de cabeçalhos com amostras livres. Simular também o inverso.

**Aceite** — em sequências aleatórias, intervalos residentes nunca se
sobrepõem, a soma de livres e ocupados fecha o orçamento e nenhum pedido
recusado remove um residente.

### 2. Integrar configuração e uploads em uma única entrega

- Adicionar a `WindowOptions` e `WindowOptionsBuilder` as opções propostas
  `gpuAnimClipCapacity` e `gpuAnimBakeBytes`, com padrões de 32 e 3 MiB.
  Em `GpuAnimPassBuilder.cpp`, calcular a capacidade em amostras pelo
  stride ativo. Validar tamanhos contra `maxStorageBufferRange`, limites
  dos tipos do builder e índices do shader. Rejeitar configurações inválidas
  com diagnóstico antes de alocar. Informar os valores efetivos na API.
- Substituir `mClipSlots` fixo em `GpuAnimPassImpl.hpp` e todos os usos
  de `kMaxClips` e `kMaxBakedJoints*`, inclusive reset e snapshot.
  Migrar juntos `EnsureClipResident`, `UploadClipSlot` e `UploadBakes`.
  Escrever as amostras antes de publicar o cabeçalho com o novo `jointsBase`.
- No lote, validar todos os intervalos de origem e a soma dos destinos
  antes do reset. Preservar índices e pins. Expor uma operação com resultado
  e manter a chamada antiga como wrapper com diagnóstico de falha.
- Preservar o retorno `0xffffffffu` da API antiga em falhas individuais.
  Distinguir internamente dados inválidos, pedido maior que o orçamento,
  falta de slots, fragmentação e memória temporariamente em uso.
- Manter os 24 como valor legado obsoleto para compatibilidade de fonte.
  Migrar consumidores para a capacidade consultada em `GpuAnimationSystem`
  via `Renderer` e `RendererApi`. Descontinuar `GetJointsPerClipSlot()`
  e o campo equivalente do snapshot, mantendo a média apenas como
  informação legada. Atualizar `LimitsSpec.cpp` e `docs/animation.md`.

**Aceite** — o clipe de 7.680 amostras cabe no orçamento padrão nos dois
formatos. Alterar apenas o número de cabeçalhos não altera o tamanho máximo
de um clipe em cache vazio. Um lote inválido mantém o cache anterior.

### 3. Proteger referências e remover esperas globais do streaming

- Manter a regra de nenhuma expulsão durante o staging. Proteger também
  as referências entre `EndInstanceUploads` e a submissão. Registrar por
  frame os índices usados pelas instâncias, incluindo `clipA`, `clipB`,
  `clipC`, `clipMask` e `clipAdd`. O shader lê os cinco cabeçalhos.
  Validar índices e garantir um cabeçalho seguro para canais inativos.
- Integrar a liberação ao sinal de conclusão do frame do renderer. Cobrir
  submissão imediata, frames cancelados e reuso de instâncias em novos
  dispatches. Não sobrescrever cabeçalhos nem amostras ainda referenciados.
  Se todos os candidatos estiverem protegidos, retornar falha temporária e
  permitir nova tentativa no próximo frame. Manter espera explícita para
  reset global até existir um caminho seguro equivalente.
- Tirar a conversão de amostras do spinlock. Em um miss, preparar os
  dados, readquirir o lock e conferir a chave novamente antes de reservar
  e publicar. Não expor uploads parciais. Para clipes persistentes, guardar
  a chave e resolver o índice a cada frame ou manter o slot fixado.

**Aceite** — com dois e três frames em voo, alternar conjuntos maiores
que o cache sem trocar poses entre instâncias, sem expulsar pins e sem
`WaitIdle()` por substituição. Testar workers pedindo a mesma chave.

### 4. Medir e demonstrar

- Estender `GpuAnimDebugSnapshot` com capacidade, bytes usados e livres,
  maior intervalo livre, hits, misses, expulsões reais, bytes enviados e
  recusas por motivo. Coletar detalhes por slot apenas sob demanda.
- Em `Examples/SkinnedFox/Main.cpp`, substituir as estimativas baseadas
  em 24 pelos contadores reais. Criar cenários reproduzíveis de cache
  quente, clipes de durações variadas e alternância acima da capacidade.
- Comparar a revisão inicial e a nova na mesma GPU e com a mesma carga
  que cabe nas duas. Medir p50/p95/p99 do tempo de CPU de residência,
  tempo de GPU do passe e uploads por frame. Medir separadamente a meta
  de 256 clipes. Publicar configuração, resultados e limitações na doc.
- Em `FreyaGpuTests`, comparar matrizes lidas por `ReadbackBones` com a
  referência CPU para o primeiro e o último slot, um slot acima de 31 e
  intervalos reutilizados. Cobrir blends e os dois formatos com tolerâncias
  próprias. Executar em Debug com validação Vulkan.

**Aceite** — os 256 clipes ficam residentes nos orçamentos propostos.
Após aquecimento, repetir o mesmo conjunto não envia novas amostras
nem causa expulsões. Sob pressão, toda falha é observável e recuperável.

## Validação por entrega

Usar o build Ninja do projeto com GCC 16.2. A partir da integração, incluir
os testes de GPU em uma máquina com ICD Vulkan e executar o SkinnedFox
a partir do diretório do binário.

```powershell
cmake -S . -B build -G Ninja -DFREYA_BUILD_TESTS=ON -DFREYA_BUILD_GPU_TESTS=ON
cmake --build build --parallel --target FreyaTests FreyaSceneTests FreyaGpuTests SkinnedFox
ctest --test-dir build -L unit --output-on-failure
ctest --test-dir build --output-on-failure
Set-Location build/Examples/SkinnedFox
./SkinnedFox.exe
```

## Próximos limites

O número de clipes residentes é independente dos tetos de 8 esqueletos,
128 juntas por esqueleto e 2.048 instâncias. Para ampliar multidões, medir
separadamente paletas, buffers temporários e custo do dispatch. Se as
recusas ocorrerem com muitos bytes livres e intervalos pequenos, avaliar
compactação entre frames. Se o conjunto ativo exceder o limite de um único
buffer, avaliar páginas e o impacto nos descritores e shaders.
