# Plano de evolução da interface da Freya

**Objetivo** — Permitir que cada projeto defina sua identidade visual sem
modificar a engine ou duplicar a lógica dos widgets. A mesma tela de inventário
deve funcionar em um RPG medieval, um jogo de ficção científica e um jogo casual.

**Status** — Proposta de arquitetura e implementação. Os exemplos de C++ e INI
ilustram a API desejada. Para consultar a API disponível, veja [Screen UI](ui.md).

## 1. Diagnóstico da implementação atual

A UI da Freya usa o modelo de modo imediato. O painel de diagnóstico dos
exemplos usa um contexto separado da interface do jogo.

| Recurso | Situação atual |
|---|---|
| Cores e variáveis globais | Disponíveis em `UiStyle` |
| Sobrescrita local | Disponível com Push/Pop |
| Serialização INI | Cobre as chaves `Color.*` e `Var.*` |
| Nine-Slice | Disponível no desenho de imagens |
| Tipografia | Fontes por trecho, ícones e contornos via `UiDraw::RichText` |
| Estilos individuais, estados e animações | Suporte parcial |
| Variantes nomeadas e temas completos com recursos | A implementar |
| Desenho customizado dos widgets padrão | Parcial via `UiStyle::painter` e `SetNextVariant` |
| Editor visual de temas | Parcial no F11 do GameUiShowcase, com cores, arredondamento, contraste e exportação INI |

Hoje, parte das decisões visuais fica dentro dos widgets. Um botão aceita
cores, arredondamento e textura, mas criar categorias com tipografia, dimensões,
bordas, animações e texturas independentes exige ajustes locais.

### Arquivos de referência

- [UiContext.hpp](../include/Freya/Core/UiContext.hpp) e [UiContext.cpp](../src/Freya/Core/Ui/UiContext.cpp) — API, interação, layout e desenho dos widgets.
- [UiStyle.hpp](../include/Freya/Core/UiStyle.hpp) e [UiStyle.cpp](../src/Freya/Core/Ui/UiStyle.cpp) — valores padrão e persistência.
- [UiTypes.hpp](../include/Freya/Core/UiTypes.hpp) — cores, variáveis e tipos de UI.
- [UiDraw.hpp](../include/Freya/Core/UiDraw.hpp) — primitivas de desenho.
- [GameUiShowcase](../Examples/GameUiShowcase/Main.cpp) — exemplo para validar a proposta.

## 2. Resultado esperado

O projeto descreve a função de cada elemento. O tema determina sua aparência.

| Característica | Fantasia medieval | Ficção científica | Casual | Minimalista |
|---|---|---|---|---|
| Fundo | Couro e pergaminho | Vidro escuro | Creme | Branco |
| Bordas | Ornamentadas | Angulares | Arredondadas | Finas |
| Tipografia | Serifada | Tecnológica | Arredondada | Sem serifa |
| Destaque | Dourado | Ciano neon | Coral | Azul |
| Botões | Madeira e metal | Holográficos | Volumosos | Planos |
| Animação | Brilho gradual | Pulso luminoso | Movimento elástico | Transição suave |
| Barra de vida | Moldura | Segmentada | Cápsula | Linha contínua |

O código da tela permanece igual nos quatro casos.

```cpp
ui.BeginPanel("Inventory");

ui.Title("Inventory");
ui.ProgressBar(health, "health");
ui.ProgressBar(mana, "mana");

if (ui.Button("Equip", "primary"))
    EquipItem();

if (ui.Button("Discard", "danger"))
    DiscardItem();

ui.EndPanel();
```

## 3. Arquitetura proposta

Preservar o `UiContext`, a interação e o layout em modo imediato.
Separar a configuração visual da resolução de estilos e do desenho.

```mermaid
flowchart TD
    A["Projeto / Jogo"] --> B["UiTheme"]
    B --> C["Design Tokens"]
    B --> D["Estilos e variantes"]
    B --> E["Fontes, ícones e texturas"]
    C --> F["Resolução de estilos"]
    D --> F
    E --> F
    F --> G["UiContext — Widgets"]
    G --> H["Renderizadores de componentes"]
    H --> I["UiDraw"]
    I --> J["Vulkan"]
```

| Camada | Responsabilidade |
|---|---|
| `UiTheme` | Reunir a identidade visual completa do projeto |
| `UiTokens` | Compartilhar cores, tamanhos e espaçamentos |
| `UiComponentStyle` | Descrever a aparência de cada componente |
| `UiPainter` | Executar o desenho padrão ou customizado |
| `UiDraw` | Emitir primitivas gráficas para a renderização Vulkan |

## 4. Fase 1 — Design tokens e tipografia

**P0 · Complexidade baixa**

### 4.1. Paleta de cores

Adicionar propriedades semânticas reutilizáveis às cores de widgets já
representadas por `UiCol`.

```cpp
struct UiPalette
{
    fra::Vec4 primary;
    fra::Vec4 secondary;
    fra::Vec4 accent;

    fra::Vec4 background;
    fra::Vec4 surface;
    fra::Vec4 surfaceElevated;

    fra::Vec4 text;
    fra::Vec4 textMuted;
    fra::Vec4 textInverse;

    fra::Vec4 success;
    fra::Vec4 warning;
    fra::Vec4 danger;
    fra::Vec4 info;

    fra::Vec4 border;
    fra::Vec4 focus;
};
```

Permitir que o projeto registre conceitos específicos do jogo.

```cpp
theme.SetColor("rarity.common", commonColor);
theme.SetColor("rarity.epic", epicColor);
theme.SetColor("rarity.legendary", legendaryColor);
theme.SetColor("resource.health", red);
theme.SetColor("resource.mana", blue);
```

### 4.2. Espaçamentos e dimensões

```cpp
theme.spacing.xs = 4.f;
theme.spacing.sm = 8.f;
theme.spacing.md = 16.f;
theme.spacing.lg = 24.f;
theme.spacing.xl = 32.f;

theme.radius.sm = 4.f;
theme.radius.md = 8.f;
theme.radius.lg = 16.f;
```

Substituir gradualmente dimensões fixas internas por valores do tema.
Preservar as dimensões passadas explicitamente pela aplicação e as medidas
atuais no tema padrão.

### 4.3. Tipografia

```cpp
theme.typography.title = { .font = fantasyFont, .size = 36.f };
theme.typography.body = { .font = regularFont, .size = 18.f };
theme.typography.caption = { .font = regularFont, .size = 14.f };
theme.typography.damage = { .font = boldFont, .size = 24.f };
```

Prever família, tamanho, espaçamento entre caracteres, altura de linha, cor,
contorno, sombra, alinhamento e fontes alternativas para caracteres ausentes.
Usar as mesmas métricas para medir e desenhar o texto.

**Critério de conclusão** — Alterar a paleta, a tipografia e os espaçamentos
de toda a interface em uma configuração central.

## 5. Fase 2 — Estilos por componente

**P0 · Complexidade média**

### 5.1. Superfícies

Compartilhar uma representação de fundos, bordas, cantos e sombras.

```cpp
enum class UiBrushType
{
    None,
    Solid,
    LinearGradient,
    RadialGradient,
    Texture,
    NineSlice,
    Tiled
};

struct UiSurfaceStyle
{
    fra::Vec4 color;
    UiBorderStyle border;
    UiCornerRadius radius;
    UiShadowStyle shadow;
    UiBrush background;
};
```

### 5.2. Estados visuais

| Estado | Utilização |
|---|---|
| `Normal` | Aparência padrão |
| `Hovered` | Cursor sobre o componente |
| `Pressed` | Componente pressionado |
| `Focused` | Navegação por teclado ou controle |
| `Disabled` | Interação desabilitada |
| `Selected` | Item selecionado |
| `Checked` | Opção marcada |

O foco deve coexistir com a seleção e outros estados. Um botão selecionado
precisa continuar indicando que recebe comandos do teclado ou controle.

```cpp
struct UiButtonStyle
{
    UiButtonVisual normal;
    UiButtonVisual hovered;
    UiButtonVisual pressed;
    UiButtonVisual disabled;
    UiFocusStyle focus;
    UiPadding padding;
    fra::Vec2 minSize;
    UiTransition transition;
};
```

### 5.3. Cobertura de componentes

| Componente | Propriedades customizáveis |
|---|---|
| Button | Fundo, texto, ícone, borda e estados |
| Panel | Fundo, textura, espaçamento interno e sombra |
| Window | Cabeçalho, moldura, controles e fundo |
| Label | Tipografia, contorno e sombra |
| Checkbox | Caixa, marcador e animação |
| RadioButton | Indicador, seleção e tamanho |
| Slider | Trilho, preenchimento e indicador |
| ProgressBar | Fundo, preenchimento, moldura e segmentos |
| TextInput | Fundo, cursor, seleção e texto de exemplo |
| Scrollbar | Trilho, espessura e indicador |
| Tooltip | Fundo, borda e tipografia |
| Modal | Fundo, moldura e escurecimento |
| Toast | Ícone, aparência e duração |
| Tabs | Indicador, fundo e seleção |
| Selectable | Fundo, seleção e destaque |

Começar pelos quatro componentes da [primeira entrega](#16-primeira-entrega)
e ampliar a cobertura após validar a arquitetura.

## 6. Fase 3 — Variantes e herança

**P0 · Complexidade média**

Registrar variantes nomeadas para ações principais, secundárias, destrutivas,
botões de fechar, habilidades, itens de inventário e botões de ícone.

```cpp
theme.Button("primary")
    .Background(gold)
    .TextColor(black)
    .Radius(6.f)
    .Padding(24.f, 12.f);

theme.Button("danger")
    .Background(red)
    .TextColor(white)
    .Radius(6.f);

theme.Button("ghost")
    .Background(transparent)
    .Border(1.f, white);

theme.Button("legendary")
    .Inherit("primary")
    .Border(2.f, gold)
    .Shadow(goldenGlow);
```

```cpp
ui.Button("Play", "primary");
ui.Button("Settings", "secondary");
ui.Button("Delete save", "danger");
ui.Button("Back", "ghost");
```

Aplicar a seguinte ordem de precedência, da menor para a maior.

1. Estilo padrão da Freya.
2. Tema do projeto.
3. Estilo padrão do componente.
4. Variante e suas propriedades herdadas.
5. Estado de interação.
6. Sobrescrita local explícita.

Resolver e validar a herança ao carregar o tema. Disponibilizar identificadores
tipados para evitar buscas por nome a cada frame.

```cpp
const auto primary = theme.FindButtonStyle("primary");
ui.Button("Play", primary);
```

Definir o comportamento dos identificadores quando o tema for recarregado,
evitando referências inválidas.

## 7. Fase 4 — Skins e recursos gráficos

**P1 · Complexidade média/alta**

### 7.1. Nine-Slice por componente e estado

Expandir o desenho Nine-Slice existente para aceitar margens independentes por
textura, preservando os cantos ao redimensionar o componente.

```cpp
theme.Button("fantasy")
    .Normal(NineSlice("button_normal", 12.f))
    .Hovered(NineSlice("button_hover", 12.f))
    .Pressed(NineSlice("button_pressed", 12.f))
    .Disabled(NineSlice("button_disabled", 12.f));
```

```text
┌─────┬──────────────────┬─────┐
│  1  │        2         │  3  │
├─────┼──────────────────┼─────┤
│  4  │        5         │  6  │
├─────┼──────────────────┼─────┤
│  7  │        8         │  9  │
└─────┴──────────────────┴─────┘
```

Os cantos 1, 3, 7 e 9 conservam os detalhes. As bordas se adaptam em um eixo
e o centro se adapta nos dois.

### 7.2. Atlas e ícones

Registrar ícones por nome e permitir regiões UV de um atlas para reduzir
trocas de textura.

```cpp
theme.RegisterIcon("sword", swordIcon);
theme.RegisterIcon("shield", shieldIcon);
theme.RegisterIcon("gold", goldIcon);
theme.RegisterIcon("close", closeIcon);

ui.Icon("gold", { 24.f, 24.f });
ui.IconButton("sword", "ability");
```

### 7.3. Primitivas gráficas

| Prioridade | Recursos para o UiDraw |
|---|---|
| Alta | Gradientes lineares, raio por canto, sombras externas e espessura por borda |
| Média | Gradientes radiais, sombras internas, brilho, polígonos e máscaras de recorte |
| Baixa | Desfoque de fundo, materiais e shaders customizados |

Priorizar as primitivas compatíveis com o fluxo de renderização existente.
Avaliar separadamente o custo de efeitos que amostram ou copiam o framebuffer.

## 8. Fase 5 — Temas externos e hot reload

**P1 · Complexidade média**

Organizar os recursos dentro do projeto.

```text
Resources/UI/
├── Themes/
│   ├── Default.theme.ini
│   ├── Fantasy.theme.ini
│   └── HighContrast.theme.ini
├── Fonts/
│   ├── Body.ttf
│   └── Title.ttf
├── Icons/
│   ├── Icons.png
│   └── Icons.atlas
└── Skins/
    ├── Button.png
    ├── ButtonHover.png
    ├── Panel.png
    └── Progress.png
```

Expandir o suporte INI com seções e referências a propriedades. Manter a
leitura dos arquivos antigos sem tornar JSON uma dependência da biblioteca.

```ini
[Theme]
Name = Eldoria
Version = 1
Extends = Default

[Colors]
Primary = #D4AF37
Background = #18130F
Surface = #30241C
Text = #F5E6C8
Danger = #B83A32

[Fonts]
Body = ../Fonts/Body.ttf
Title = ../Fonts/Title.ttf

[Typography.Title]
Font = Title
Size = 32
Color = @Colors.Primary

[Button]
Padding = 16, 10
Radius = 4
Font = Body
TextColor = @Colors.Text

[Button.primary]
Background = @Colors.Primary
Texture = ../Skins/Button.png
SliceMargins = 12, 12, 12, 12

[Button.primary.Hovered]
Texture = ../Skins/ButtonHover.png
Scale = 1.04

[Button.danger]
Background = @Colors.Danger

[Panel]
Texture = ../Skins/Panel.png
SliceMargins = 24, 24, 24, 24
Padding = 20
```

Carregar o tema na aplicação e habilitar a atualização durante o desenvolvimento.

```cpp
auto theme = themeLoader.Load(
    "./Resources/UI/Themes/Fantasy.theme.ini");

ui.SetTheme(theme);
themeLoader.EnableHotReload(true);
```

O carregador deve validar propriedades e recursos, detectar herança circular,
resolver caminhos relativos ao tema e informar arquivo e linha nos erros.
Preparar a nova versão separadamente e aplicá-la entre frames apenas quando
estiver válida. Em caso de falha, manter o último tema válido. Gerenciar fontes
e texturas enquanto houver referências em uso.

## 9. Fase 6 — Animações e microinterações

**P1 · Complexidade média**

```cpp
theme.Button("primary")
    .HoverScale(1.05f)
    .PressScale(0.96f)
    .Transition(0.15f, UiEasing::EaseOutCubic);
```

Animar cor, opacidade, escala, deslocamento, espessura de borda, intensidade
de sombra e brilho e preenchimento de barras.

```cpp
enum class UiEasing
{
    Linear,
    EaseIn,
    EaseOut,
    EaseInOut,
    EaseOutCubic,
    EaseOutBack,
    Elastic,
    Spring
};
```

Manter as animações por identificador de widget no `UiContext`. Transformações
visuais devem preservar o layout e a área de interação. Oferecer uma opção
global para reduzir ou desabilitar animações.

## 10. Fase 7 — Desenho customizado de componentes

**P1 · Complexidade alta**

Permitir que o projeto substitua o desenho de um widget padrão por uma função
própria, chamada de *painter*.

```cpp
theme.SetButtonPainter(
    [](UiDraw& draw, const UiButtonPaintArgs& args)
    {
        const auto& rect = args.rect;
        DrawFantasyFrame(draw, rect);

        if (args.hovered)
            DrawMagicGlow(draw, rect);

        if (args.pressed)
            DrawPressedEffect(draw, rect);

        DrawButtonText(draw, args);
    });
```

A Freya preserva layout, detecção de clique, navegação por teclado e controle,
foco, estado desabilitado, recorte e identificação. O projeto desenha a
apresentação visual a partir do retângulo e dos estados recebidos.

Aplicações possíveis incluem barras circulares de vida, botões hexagonais,
inventários ornamentados, indicadores holográficos, barras de mana animadas,
recarga de habilidades e molduras de personagens.

## 11. Fase 8 — Editor visual de temas

**P2 · Complexidade alta**

Criar o exemplo opcional `UiThemeEditor` com Dear ImGui para os controles
do editor e a UI real da Freya para a pré-visualização.

```text
┌────────────────────────────────────────────────────────────────┐
│ Freya Theme Editor          Open   Save   Reload   Export      │
├──────────────────┬──────────────────────────┬──────────────────┤
│ THEME            │ PREVIEW                  │ INSPECTOR        │
│ ▾ Colors         │   ┌──────────────────┐   │ Button.primary   │
│ ▾ Typography     │   │    Inventory     │   │ Background  ■    │
│ ▾ Spacing        │   │ HP ███████░░░    │   │ Text        ■    │
│ ▾ Components     │   │ MP █████░░░░░    │   │ Border      ■    │
│   ▾ Button       │   │                  │   │ Radius     6     │
│     Default      │   │   [  Equip  ]    │   │ Padding   16     │
│     primary      │   │   [ Discard ]    │   │ State            │
│     secondary    │   └──────────────────┘   │ [ Hovered    ▼ ] │
│     danger       │                          │ Texture          │
│   ▸ Panel        │                          │ [ Choose...    ] │
├──────────────────┴──────────────────────────┴──────────────────┤
│ Fantasy.theme.ini                            No errors         │
└────────────────────────────────────────────────────────────────┘
```

- Criar, editar, importar e exportar temas.
- Selecionar cores, configurar fontes e importar texturas.
- Editar margens Nine-Slice e criar variantes.
- Simular estados dos componentes e testar diferentes resoluções.
- Comparar temas, desfazer e refazer alterações.

Manter o Dear ImGui fora das dependências obrigatórias da biblioteca.

## 12. Organização de arquivos proposta

```text
include/Freya/
├── Core/
│   ├── UiContext.hpp
│   ├── UiDraw.hpp
│   ├── UiStyle.hpp
│   └── UiTypes.hpp
└── Ui/
    ├── UiTheme.hpp
    ├── UiThemeBuilder.hpp
    ├── UiThemeLoader.hpp
    ├── UiTokens.hpp
    ├── UiTypography.hpp
    ├── UiBrush.hpp
    ├── UiTransition.hpp
    ├── UiPainter.hpp
    └── Styles/
        ├── UiButtonStyle.hpp
        ├── UiPanelStyle.hpp
        ├── UiWindowStyle.hpp
        ├── UiInputStyle.hpp
        ├── UiSliderStyle.hpp
        └── UiProgressBarStyle.hpp

src/Freya/Core/Ui/
├── UiContext.cpp
├── UiDraw.cpp
├── UiDrawText.cpp
├── UiStyle.cpp
├── Theme/
│   ├── UiTheme.cpp
│   ├── UiThemeLoader.cpp
│   ├── UiThemeResolver.cpp
│   └── UiThemeValidation.cpp
├── Painters/
│   ├── UiButtonPainter.cpp
│   ├── UiPanelPainter.cpp
│   └── UiProgressBarPainter.cpp
└── Widgets/
    ├── UiButtons.cpp
    ├── UiInputs.cpp
    ├── UiContainers.cpp
    ├── UiNavigation.cpp
    └── UiFeedback.cpp
```

Dividir o `UiContext.cpp` progressivamente, separando comportamento, desenho e
resolução de estilos. Preservar os caminhos públicos existentes.

## 13. Temas de referência

| Tema | Objetivo |
|---|---|
| Freya Classic | Preservar a aparência atual |
| Nordic | Interface escura e minimalista |
| Arcane | RPG medieval com texturas ornamentadas |
| Neon | Ficção científica com gradientes e iluminação |
| Pastel | Interface casual, colorida e arredondada |
| High Contrast | Demonstrar acessibilidade e foco visível |

Adicionar ao `GameUiShowcase` a troca de tema em tempo real. Reutilizar o
inventário, os diálogos, a HUD e os menus para comparar os temas sob as mesmas
condições.

## 14. Compatibilidade, desempenho e testes

### Compatibilidade

- Preservar `UiStyle::Default()`, `SetStyle()`, `PushStyleColor`, `PushStyleVar` e os respectivos métodos de restauração.
- Manter a leitura de INI legado e as chamadas atuais dos widgets.
- Usar `skr::Arc` para propriedade compartilhada e manter propriedade única onde aplicável.

### Desempenho

- Resolver herança durante o carregamento.
- Evitar alocações por widget e leitura de arquivos no fluxo de desenho.
- Compartilhar fontes e texturas entre variantes.
- Preservar o agrupamento de comandos gráficos.
- Manter efeitos avançados opcionais.
- Comparar o custo de CPU e GPU antes e depois com a mesma tela e resolução.

### Testes

Expandir a cobertura de [testes unitários de UI](../tests/unit/Ui/).

| Arquivo proposto | Verificação principal |
|---|---|
| `UiThemeSpec.cpp` | Valores padrão e aplicação do tema por contexto |
| `UiThemeLoaderSpec.cpp` | Arquivos inválidos, caminhos e preservação do último tema válido |
| `UiThemeResolverSpec.cpp` | Precedência, estados e sobrescritas locais |
| `UiThemeInheritanceSpec.cpp` | Herança de variantes e detecção de ciclos |
| `UiTypographySpec.cpp` | Métricas de texto e fontes alternativas |
| `UiTransitionSpec.cpp` | Interpolação, redução de movimento e estabilidade da área de clique |
| `UiPainterSpec.cpp` | Substituição do desenho preservando interação e recorte |
| `UiThemeCompatibilitySpec.cpp` | INI legado, API existente e aparência padrão |

Complementar com testes visuais de integração em GPU para detectar regressões
de aparência, escalonamento, recorte e estados de interação.

## 15. Roadmap de implementação

Estimativas preliminares para um desenvolvedor familiarizado com a Freya,
incluindo implementação e testes.

| Fase | Entrega | Prioridade | Dias úteis |
|---|---|---|---:|
| 1 | Design tokens e tipografia | P0 | 3–5 |
| 2 | Estilos individuais por componente | P0 | 6–10 |
| 3 | Variantes e herança | P0 | 3–5 |
| 4 | Skins, ícones e primitivas gráficas | P1 | 7–12 |
| 5 | Temas externos e hot reload | P1 | 4–7 |
| 6 | Animações e transições | P1 | 4–6 |
| 7 | Custom painters | P1 | 5–8 |
| 8 | Editor visual | P2 | 10–15 |
| 9 | Temas de referência e documentação | P1 | 5–8 |
| | **Total estimado** | | **47–76** |

O prazo depende da complexidade dos efeitos gráficos, da produção de recursos
artísticos e do alcance do editor visual.

### v1 — Fundação dos temas

Entregar design tokens, múltiplas fontes, estilos por componente, variantes,
estados visuais e compatibilidade. Cada projeto poderá definir sua identidade
visual em C++.

### v2 — Skins para jogos

Entregar Nine-Slice por componente e estado, ícones, atlas, gradientes, sombras,
temas externos, hot reload e transições. Artistas poderão modificar a aparência
sem recompilar o jogo.

### v3 — Customização avançada

Entregar desenho customizado, formas complexas, efeitos avançados, editor
visual e biblioteca de temas. Os projetos poderão criar interfaces próprias
com as ferramentas da Freya.

## 16. Primeira entrega

Implementar o fluxo completo de customização primeiro em `Button`, `Panel`,
`Label` e `ProgressBar`. Esses quatro componentes permitem montar um menu,
uma HUD e um inventário simplificado para validar a arquitetura.

### Critérios de aceite

- [ ] Criar três temas visualmente distintos com os quatro componentes.
- [ ] Alternar entre os temas no `GameUiShowcase` sem alterar o código das telas.
- [ ] Preservar foco, interação, seleção e valores dos controles durante a troca.
- [ ] Validar que o tema padrão mantém a aparência e a API atuais.
- [ ] Verificar legibilidade, recorte e áreas de interação em diferentes escalas.
- [ ] Comparar desempenho e executar os testes de compatibilidade antes de expandir a cobertura.

A Freya controla o comportamento da interface. Cada projeto define sua
apresentação visual.
