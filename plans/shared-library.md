# Plano: Freya como DLL com exports explícitos

Estado de partida: Freya v0.73.1 (static only). Este plano cobre o que falta
para entregar `Freya.dll` (Windows) / `libFreya.so` (Linux) / `libFreya.dylib`
(macOS) com exports explícitos (`FRA_API`), e a fase seguinte no Frigga.

## 1. Estado atual (working tree, **não commitado**, sem tag)

Branch `main`, base `663a15d`. Mudanças já feitas e verificadas:

- `CMakeLists.txt`: versão `0.74.0`; opção `FREYA_BUILD_SHARED` (padrão `ON`);
  `CMAKE_POSITION_INDEPENDENT_CODE ON` quando shared (antes de buscar deps).
  Fontes compiladas uma vez em `FreyaObjects` (OBJECT library), arquivadas em
  `Freya` (SHARED ou STATIC) e, no modo shared, `FreyaStatic` (STATIC, para
  testes internos). `Freya::Internal` aponta para o alvo com símbolos internos.
  `FRA_BUILDING_DLL` só no shared; `FRA_STATIC` nos objetos e no alvo estático
  quando não-shared. `CXX_VISIBILITY_PRESET hidden` e
  `VISIBILITY_INLINES_HIDDEN ON` ficam em `FreyaObjects` (é onde a compilação
  acontece). Windows: `PREFIX ""` (sai `Freya.dll`, em Debug `Freyad.dll`).
  MinGW shared: `-static-libgcc -static-libstdc++`. Função
  `freya_copy_runtime_dlls(<target>)` copia `Freya.dll` ao lado dos exes.
- `include/Freya/Export.hpp` (novo): `FRA_API` com `FRA_STATIC`,
  `FRA_BUILDING_DLL`, `visibility("default")` fora do Windows.
- 46 headers públicos com `FRA_API`. Critério: **toda classe/struct e função
  livre declarada em `include/Freya/` com definição fora de linha em `src/`**
  (16 classes e 65 funções além das 29 classes e 5 funções de luz iniciais).
  `EventManager` ficou de fora (só template/inline, nada para exportar).
  Nenhum `Impl`, nenhum helper interno em `src/`.
- `Examples/Common/AddFreyaExample.cmake`: chama `freya_copy_runtime_dlls`.
- `tests/unit/CMakeLists.txt` e `tests/integration/CMakeLists.txt`: passam a
  linkar `Freya::Internal` (precisam de símbolos não exportados).
- `tests/CMakeLists.txt` + `tests/exports/` (novo):
  - `CheckFreyaExports.cmake`: despeja a export table (`objdump -p` no PE,
    `nm -D` no ELF, `nm -gU` no Mach-O), exige o padrão
    `_Z(TV|TI|TS)?NK?3fra<len><Nome>` para cada nome esperado (115 nomes em
    `tests/exports/CMakeLists.txt`) e rejeita `BloomPass`,
    `DeferredCompressedPass`, `RenderFrameContext`.
  - `ExportsConsumer.cpp`: consumidor que linka `Freya::Freya` (DLL) e roda.
- Docs: `docs/shared-library.md` (novo), `docs/api-boundary.md`,
  `zensical.toml` (nav), `AGENTS.md` (bullet sobre build estática).

Resultados:

| Verificação | Resultado |
|---|---|
| Build ON, todos os alvos (exemplos, testes, GPU) | OK, 0 erros de link |
| `ctest -L unit` ON | 358/358 passam |
| `ctest -L exports` ON | 2/2 passam |
| `ctest -L integration` (GPU) | 23/23 passam (2 skipped por SDK ausente) |
| Build OFF, todos os alvos | OK (após corrigir `FRA_STATIC` nos objetos) |
| `ctest -L unit` OFF | 356/356 passam |
| Exemplo IndustrialPipeLamp OFF, janela normal | roda 15 s sem crash |
| Exemplo IndustrialPipeLamp ON (DLL), janela normal | **crash no startup** (ver §2) |

Observação de método: rodar o exemplo minimizado dá swapchain 0×0 e crash
falso. Sempre testar em janela normal.

## 2. Bloqueio: estado do Skirnir duplicado entre exe e DLL

Sintoma: `Freya.dll` + exemplo → `0xC0000005` no startup. Backtrace (gdb):

```
#0 skr::LoggerOptions::ConfigVersion (this=0xabababab…)     <- memória não inicializada
#2 skr::Logger<skr::ServiceProvider>::CurrentLogLevel        (na DLL)
#5 skr::ServiceProvider::GetServiceImpl<Logger<SdlPlatform>> (na DLL)
#7 CreateServiceFactory<fra::SdlPlatform,…>                  (na DLL)
#12 skr::ServiceProvider::GetServiceImpl<MainApp>            (no exe)
#16 fra::RunApp<MainApp>                                     (no exe)
```

Causa: Skirnir é linkado estaticamente em `Freya.dll` **e** no exe. Cada imagem
tem a sua cópia do estado de processo. Exemplo concreto em
`Skirnir/src/DependencyInjection/ServiceId.cpp`: `RegisterTypeName` guarda
`ids` e `nextId` em statics de função. A DLL resolve os serviços contra a sua
tabela e a sua cópia de `LoggerOptions` nunca é inicializada.

Não se corrige isso só no Freya: exe e DLL continuam com duas cópias do Skirnir.
A correção é o Skirnir exportar o estado de processo (build shared).

Memória registrada: `memory/freya-dll-skirnir-state.md`.

## 3. Plano de execução

### Fase A: Skirnir compartilhado (repo `D:/dev/Skirnir`, v0.25.0 → v0.26.0)

1. Criar `include/Skirnir/Export.hpp` com `SKR_API`, no padrão do
   `Freya/Export.hpp` (`SKIRNIR_BUILDING_DLL` → dllexport; consumidor →
   dllimport; `SKIRNIR_STATIC` → vazio; fora do Windows → visibility default).
2. Adicionar `option(SKIRNIR_BUILD_SHARED …)`. Com ON:
   `add_library(skirnir SHARED …)` com `SKIRNIR_BUILDING_DLL` no alvo;
   com OFF, `SKIRNIR_STATIC` no `INTERFACE`. Manter `skirnir::skirnir`.
3. Exportar o estado de processo e as funções não-template dos 16 `.cpp`:
   `RegisterTypeName` (prioridade: é a causa), `Logger`/`LogScope`/sinks,
   `ConfigurationOptions`/builders/sources, `ServiceProvider`/`ServiceScope`
   (membros não-template). Templates com static local que só cacheiam o
   resultado de uma função exportada (`GetServiceId<T>`, `GetOpenGenericId`)
   ficam por imagem, mas ficam consistentes porque o valor vem da tabela única.
4. Auditar `include/Skirnir` por outro estado mutável de processo: statics
   de função em `inline`, membros `static` de templates. Cada um vira `.cpp`
   exportado ou é justificado por escrito.
5. Confirmar que o total de exports fica abaixo de 65535 no PE.
6. Testes da Skirnir: passam em shared e static. Adicionar um teste de
   consistência cruzada: a tabela de IDs chamada pela DLL e pelo exe devolve o
   mesmo ID para o mesmo tipo (`RegisterTypeName`). Esse teste é o que faltou
   no Freya (o consumidor atual não inicia um service provider).
7. Tag `v0.26.0` **local**. Push só com aprovação do usuário.

### Fase B: Freya (este working tree)

1. Trocar o pin do Skirnir em `CMakeLists.txt` (`GIT_TAG "v0.25.0"` →
   `"v0.26.0"`) e a linha da tabela de dependências em `AGENTS.md`.
2. Com Skirnir shared, o exe e os testes que usam `Freya::Freya` precisam do
   `skirnir.dll` ao lado. Trocar `freya_copy_runtime_dlls` para copiar também
   o `skirnir`: `$<TARGET_RUNTIME_DLLS:target>` cobre os dois. Conferir
   `Freya::Internal` (estático) x skirnir compartilhado. Testes internos usam
   o mesmo skirnir, então precisam do mesmo modo.
3. Rebuild ON e OFF, todos os alvos, com `--parallel`.
4. Matriz de verificação: unit ON/OFF, `-L exports`, `-L integration`, e
   **exemplo em janela normal** (ON e OFF). Os três primeiros não pegaram o
   bug de §2; só o exemplo pega.
5. Se o exemplo ON rodar: manter `FREYA_BUILD_SHARED=ON` como padrão. Se não,
   parar e reportar, sem mudar o padrão.
6. Atualizar `docs/shared-library.md`: remover a nota de bloqueio, documentar
   o skirnir compartilhado, `libmcfgthread-2.dll` (runtime MinGW exigido pelo
   `Freya.dll` e pelos exes) e o caso `libstdc++-6.dll` que os exes importam
   (ver riscos).
7. `clang-format -i` só nos arquivos alterados (`git diff --name-only`), nunca
   `scripts/format.sh` inteiro.
8. Commit em branch (`feat/shared-library`, não `main`) com o trailer de
   co-autoria exigido. Tag `v0.74.0` **local**. Nada de push sem aprovação.

### Fase C: Frigga (repo `D:/dev/Frigga`, fora deste plano de Freya)

Só depois da Fase B verde:

1. Atualizar `FRIGGA_FREYA_TAG` (e o de Skirnir) em `cmake/FriggaDependencies.cmake`.
2. Remover o filtro de símbolos do Freya: `FRIGGA_FREYA_MODULE_FILTER` e
   `FRIGGA_FREYA_MODULE_EXCLUDE` em `cmake/FreyaModuleExports.cmake`, a entrada
   `LIB4` / `FILTER4` / `EXCLUDE4` em `src/Editor/CMakeLists.txt` e em
   `cmake/FriggaSdk.cmake`. Com Freya como DLL, o Editor linka `Freya.dll`.
3. Publish: empacotar `Freya.dll` junto ao exe e ao SDK. Ajustar
   `cmake/PackFriggaSdk.cmake`.
4. `AGENTS.md` do Frigga: a nota "Freya is filtered by a mangled-name allowlist"
   deixa de valer.
5. O repo Frigga tem alterações não commitadas (`AGENTS.md`,
   `cmake/FriggaSdk.cmake`, `cmake/PackFriggaSdk.cmake`). Não tocar nelas sem
   ver antes.

## 4. Riscos e pontos em aberto

- **Skirnir duplicado** (§2): bloqueia o modo DLL padrão. Sem a Fase A, não
  ship de `Freya.dll` para o Frigga.
- **libstdc++ mista**: `Freya.dll` linka libstdc++ estaticamente, mas os exes
  importam `libstdc++-6.dll` (vem de `-lstdc++exp` no link dos exes, que já
  existia antes). Duas cópias de libstdc++ cruzando a fronteira, com `std::string`
  na API, é risco. Decidir: static nos dois lados (como o Frigga faz nos módulos)
  ou dinâmico nos dois.
- **Runtime MinGW**: `Freya.dll` importa `libmcfgthread-2.dll` (mcf thread model).
  Precisa estar no pacote.
- **Linux e macOS não verificados**: o ambiente é Windows com GCC 16.2 MinGW.
  O CI roda Ubuntu em Debug. Mach-O usa `nm -gU` (não testado). Rodar
  `ctest -L exports` no Ubuntu antes de tag.
- **Nome Debug**: `Freyad.dll` / `libFreyad.so` em Debug (postfixo `d`, igual
  aos archives). Frigga define `CMAKE_DEBUG_POSTFIX ""`. Confirmar antes do Frigga.
- **Lista de exports manual**: 115 nomes em `tests/exports/CMakeLists.txt`.
  Ao anotar algo novo, adicionar ali (está no `docs/shared-library.md`).
- **Sem tag e sem commit até aqui**: o working tree tem 54 arquivos alterados e
  2 novos (`include/Freya/Export.hpp`, `tests/exports/`), e `plans/shared-library.md`.
