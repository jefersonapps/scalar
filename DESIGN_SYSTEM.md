# Design System — Scalar

Fonte de verdade: `qml/theme/Theme.qml`. Tokens semânticos separam interface e página. A interface usa a fonte do sistema do Qt. O texto do quadro usa Latin Modern Roman como padrão, exibida como LaTeX, com Lobster Two como segunda opção. Ambas acompanham o aplicativo para garantir acentos e funcionamento offline, sob GUST Font License e SIL OFL, respectivamente.

| Token | Light | Dark |
|---|---|---|
| background | #f3f5f7 | #09090b |
| workspace | #e9eef1 | #111113 |
| surface | #ffffff | #18181b |
| glass | branco, alpha 0.93 | #18181b, alpha 0.93 |
| accent | #167b69 | #fafafa |
| accentSoft | #dcefe9 | #27272a |
| text | #243345 | #fafafa |
| secondary | #66798b | #a1a1aa |
| border | #dce5e9 | #303033 |

Espaçamento: 4/8/12/16/24/32; seção: 48. Raios: 8/12/18/24. Alvos da toolbar: 44 pixels lógicos; campos e controles compactos: 40. Escala tipográfica: título 36, heading 20, body 14, caption 13. Segmentos compartilham uma única superfície, sem bordas repetidas; os ícones usam traço 1,6 com terminais e junções arredondados. Breakpoints e dimensões da janela/toolbar/cards são centralizados no singleton. Números geométricos dos ícones e valores físicos de páginas não são tokens de layout.

Animações: 100 ms para hover/press; 160 ms para abrir superfícies. Selected icon scale 1.06; pressed 0.96. Reduzir efeitos zera essas durações e remove a camada de sombra. Superfícies usam borda discreta, transparência e uma camada deslocada de sombra simples. Este ciclo não tem blur; a camada de sombra não é um desfoque difuso real. Isso exige avaliação visual antes de aprovar o design.

## Componentes

No Windows, `NativeWindowFrame` integra os menus à área da barra de título e preserva os alvos nativos de arraste, redimensionamento, encaixe e controles da janela. No Linux, o Scalar desenha a mesma barra e solicita ao gerenciador de janelas as operações de arraste e redimensionamento. `CaptionButtons` apresenta minimizar, maximizar/restaurar e fechar nessa mesma linha. Os menus usam `TitleBarMenu`, com superfície do tema, cantos arredondados, destaque azul e atalhos alinhados à direita. A faixa de título fica oculta em tela cheia nas duas plataformas.

Os menus Ver e Sobre ficam na barra superior; a barra de título conserva apenas o ícone do aplicativo. Sobre oferece o perfil do desenvolvedor e a Paleta de comandos (Ctrl+Shift+P por padrão). A paleta reúne comandos pesquisáveis, captura combinações pelo teclado, bloqueia conflitos e teclas reservadas, permite remover vínculos e restaurar os padrões. `CommandShortcuts` centraliza os vínculos, persiste as preferências e atualiza os atalhos e as dicas das ferramentas em tempo real. Gestos com modificadores e navegação são apresentados como fixos; campos de texto mantêm os comandos nativos de edição.

As telas da biblioteca, configurações e lixeira compartilham `PageLayout`: largura máxima de 1280 px, margens horizontais de 24 px e verticais de 32 px. Abaixo de 700 px de conteúdo, as margens passam a 16 px. Cabeçalhos têm 44 px de altura, títulos de 20 px e intervalo de 12 px para o conteúdo seguinte. Nas configurações, títulos de seção usam 16 px, controles mantêm intervalos de 8 px e divisores compartilham as mesmas margens. O formulário ocupa a mesma largura útil das demais telas.

Espaçamento de superfícies: painéis usam `panelPadding` (12 px), diálogos usam `dialogPadding` (16 px), controles usam `controlGap` (8 px) e grupos usam `groupGap` (12 px). Menus usam linhas de `menuItemHeight` (32 px) e intervalo `menuGap` (2 px). A barra contextual ocupa uma única linha no cabeçalho existente, com controles de 32 px. Os ajustes frequentes ficam visíveis; os demais ficam no painel lateral. ContextRow oferece setas de 24 px e rolagem horizontal quando necessário em janelas estreitas.

GlassPanel: superfície flutuante. GlassPopover: fechamento externo/Escape e fade. ModernDialog: modal, centrado, largura limitada. IconButton/ToolButton: normal, hover, pressed, selected e disabled; seleção tem borda além de cor. ActionButton: botão textual normal/primário. Field e SelectField: entradas próprias, com foco visível. ModernSlider: track e handle consistentes. SegmentedControl: escolhas mutuamente exclusivas. ColorButton/ColorPicker: cores com indicação adicional de check. ColorMenu: submenu compacto de cores com acesso à cor personalizada. ProjectCard: thumbnail, título e data. FloatingToolbar: seleção, caneta, borracha, importação, formas, mão, undo e redo. SelectionOptionsBar: cores, espessura e estilo diretamente na barra. SelectionDetails e ToolDetails: ajustes menos frequentes em um painel lateral redimensionável, aberto por Mais opções. BackgroundOptions: formulário de fundo e grade no mesmo painel. O painel e o navegador compartilham o espaço da direita, com divisória de 6 px; a largura do canvas diminui para reservar esse espaço. PenOptions mantém o modelo da paleta adaptativa e seu diálogo de cor personalizada.

Ícones têm um único estilo linear, desenhado com Qt Quick Shapes, traço 1.7, pontas/junções arredondadas e base 24 × 24. Não há emojis. Buttons expõem Accessible.name; campos e navegação por teclado precisam de revisão com leitor de tela. A Home é responsiva por Flow/GridView; criação tem Flickable para caber em alturas menores.

O contorno da seleção oferece a paleta da caneta diretamente na barra, com as cores visíveis e acesso à cor personalizada. Os botões Mais opções usam `selectionSurface` e `selectionBorder` quando ativos. `PropertySection` agrupa os ajustes do painel; alinhamento e distribuição ocupam a largura disponível e a exportação permanece no rodapé. A divisória lateral mantém 6 px visuais, com alvo de 30 px voltado para o canvas e exclusão de entrada da caneta nessa área.

Durante o redimensionamento do navegador, uma captura de até 160 px no lado maior gera duas texturas pequenas: a imagem original e sua versão desfocada. Blur e codificação acontecem uma vez, fora da thread da interface. A superfície nativa só é ocultada depois que a captura está pronta e apresentada; a versão desfocada entra em 140 ms. Durante o gesto, só as texturas são esticadas, sem novas capturas ou reflow web. Soltar ou cancelar descarta as imagens em memória e restaura o navegador sem recarregar.

## Temas

Light/Dark/System são preferências SQLite. Sistema usa QStyleHints colorScheme em Qt >= 6.5 e luminância de palette em Qt 6.4. O fundo do documento é independente. Uma página branca continua branca em tema dark. Mudanças do tema atualizam superfícies e ícones, sem modificar dados do documento.

## Revisão executada e pendências

Home light, criação, editor light/dark, popover da caneta e configurações dark foram executados e capturados em offscreen. A revisão corrigiu o alinhamento do cabeçalho da Home e o texto dos botões primários, renomeando o token para accentText. O teste verifica contraste do texto primário e que dark mantém a página branca.

Pendente: revisão em sessão gráfica acelerada, teclado/leitor de tela, hover/pressed em uso real e DPI 100/125/150/200%. O backend software da captura não exibiu os meshes dos traços; screenshots não validam o renderer GPU.

## Revisão 0.2

Dark usa uma paleta neutral/zinc inspirada no [theming do shadcn/ui](https://ui.shadcn.com/docs/theming), adaptada a QML: fundo #09090b, workspace #111113, superfície #18181b, hover #27272a, borda #303033, texto #fafafa e texto secundário #a1a1aa. O destaque dark é claro com texto escuro; Light conserva o acento verde do Scalar. Não foi adicionada dependência web/React. O scrim dark é preto; transparências continuam discretas e sem blur.

Settings e criação têm scroll em telas menores. Toolbar expandida ainda cabe na largura mínima de 520 px. Handles têm 12 px visuais e tolerância de 12 px lógicos para hit test. Novas capturas: build/screenshots/milestone2-dark-images.png e settings-dark.png. Elas validam UI/texture de imagem em software; a aparência de meshes de shapes/strokes precisa de sessão acelerada.

Configurações organizam rótulo e controle na mesma linha, com divisores discretos. Tamanho e orientação padrão ficam lado a lado. O seletor de formas fica na barra contextual; o grupo Estilo da linha oferece Contínuo, Tracejado e Pontilhado. Shift durante o hold aplica tracejado à forma reconhecida.

Propriedades da forma distinguem contorno, preenchimento e opacidade. Os submenus usam a paleta adaptativa da caneta, incluindo a cor personalizada, e destacam a cor atual. Os controles da barra contextual também atendem polígonos genéricos; o painel de páginas permanece independente.

## Componentes do ciclo 3

BackgroundOptions reúne preset, paleta de nove fundos, hexadecimal, CustomColorDialog com HSV e preview, tipo de grade, cor/espessura/espaçamento/opacidade. O formulário tem largura vinculada ao viewport, Flow quebra a paleta em linhas e ScrollView tem apenas rolagem vertical. Paletas claras usam check escuro para contraste.

InlineTextEditor permite desenhar a caixa e escrever diretamente no canvas, com margens locais que acompanham o zoom. Um botão de formatação no canto superior esquerdo abre TextDialog, que reutiliza ModernDialog/Field/ActionButton/ColorPicker/SelectField para fontes do sistema, tamanho, alinhamento e cor personalizada. Negrito e itálico ficam acima da caixa e atuam sobre o trecho selecionado; Ctrl+B/Ctrl+I oferecem a mesma ação. FontSelector reúne variantes da mesma família, oculta sufixos técnicos de fornecedor na interface e preserva o identificador real no documento. A lista abre no início, inclui busca, contagem, nome na própria fonte e identificação legível na fonte da interface. Os delegates são reutilizados com cache pequeno; a roda do mouse, trackpad e barra vertical navegam a lista. Clique fora e Esc fecham o seletor. No Qt 6.4, o modal de formatação cede a captura de entrada ao seletor para não interceptar sua rolagem. O código LaTeX é editado na própria caixa. Clique fora ou Ctrl+Enter conclui; Esc cancela. Entrada de desenho e atalhos de ferramentas ficam suspensos enquanto se escreve. Tema não muda a página.

ProjectCard inclui ação acessível de lixeira. DeleteProjectDialog informa nome, caminho e retenção/irreversibilidade antes de confirmar; TrashDialog apresenta expiração, restaurar e excluir. Superfícies, margens, duração, typography e touch targets usam Theme, incluindo estados disabled/pressed/checked.

Paletas e seletor de cores: `Theme.backgroundColors` inclui preto puro; matizes e saturações da caneta são compartilhadas entre variantes claras e escuras, com luminosidade adaptada ao fundo da página. `CustomColorDialog` oferece plano saturação/luminosidade, barra de matiz, cores básicas, prévia anterior/nova, RGB e hexadecimal, além de ajuste por setas. Fundo e caneta usam o mesmo componente. Cancelar restaura a cor anterior; confirmar preserva a seleção. Ajustes de fundo são aplicados imediatamente, sem botão Aplicar.

## Componentes do ciclo 4

PageThumbnail usa miniatura, número, tamanho físico e indicação PDF; a página selecionada tem borda e check. PagesPanel apresenta duas colunas, rolagem vertical, criação, duplicação e importação. Largura e altura dos cards usam os tokens pagesPanelWidth/pageTileHeight; a largura se adapta à janela. ImportPdfDialog reutiliza superfícies, campos e controles existentes, mostra leitura assíncrona e erros sem fechar a entrada do intervalo.

Cor do fundo é um controle separado do preset de grade, inclusive na criação. O padrão inicial é branco no tema claro e preto no escuro; o documento aberto conserva sua cor. A seleção de grade preserva cor de fundo, cor da grade, opacidade e espessura. Capturas offscreen da M4 validam alinhamento, dimensões e textura PDF; não comprovam qualidade dos meshes no backend GPU.

PageNavigator mantém setas e contador sempre acessíveis no cabeçalho, com limites desabilitados e targets de 44 px. Clicar no contador abre PagesPanel. O canvas começa abaixo dos controles; sua exclusão de input cobre somente a toolbar inferior. Em larguras abaixo do token navigationInlineBreakpoint, o navegador ocupa uma segunda linha superior. Na janela estreita, o botão de miniaturas do topo fica oculto, pois o contador já oferece acesso; exportação PDF permanece visível. `build/screenshots/quick-pages-dark-small.png` documenta o layout em 520 × 640; `quick-pages-dark-top.png` mostra o cabeçalho largo.

## Componentes do ciclo 5

RulerGuide usa guideSurface, guideInk e guideHandle nos temas claro/escuro: superfície translúcida com divisões mm/cm, comprimento e ângulo. CompassGuide usa compassMetal, compassMetalEdge, compassHighlight, compassGrip e compassPencil para duas hastes com gradiente discreto, dobradiça, ponta seca e lápis. A área interior permanece aberta. A haste azul indica ajuste de abertura; a ponta desenha. Áreas de captura são calculadas em pixels lógicos, independente do zoom. Os guias não recebem blur nem alteram o fundo.

GeometryOptions reutiliza GlassPopover, campos e sliders. O conteúdo rola verticalmente quando a janela é pequena. A toolbar mantém targets de 44 px e permite rolagem horizontal quando as ferramentas excedem a largura disponível. Construções aparecem somente nas propriedades de linhas e triângulos selecionados. Ícones de régua, compasso e rotação seguem os paths lineares com caps arredondados existentes.

ModernCheckBox apresenta indicador arredondado, check vetorial, borda neutra e label em Theme.text. O snap da régua usa este componente, com target de 44 px e estados de hover/foco/disabled próprios do tema.

Home: conteúdo centralizado com largura máxima homeContentWidth, painel de criação com ilustração geométrica vetorial e três atalhos em cards. Projetos recentes mantêm miniaturas, data e acesso à lixeira, com contagem na seção. Altura do painel e espaçamentos se adaptam à janela; em dimensões compactas, textos secundários e ilustração cedem espaço aos projetos. Tokens homeHeroHeight/homeHeroMediumHeight/homeHeroCompactHeight/homeActionHeight centralizam as medidas.

Seleção de ferramenta usa selectionBorder e selectionSurface neutros, preservando destaque de ícone e fundo. A área de rolagem da toolbar tem margem vertical xs e horizontal sm, garantindo altura suficiente para botões de 44 px e suas bordas sem corte.

Marca no cabeçalho: Scalar. Azul primário: #087caa em ambos os temas, com texto branco em ações primárias e superfícies accentSoft correspondentes. A paleta folderColors contém cinco matizes; FolderCard usa ícone na cor escolhida, tint suave e destaque no alvo de drop. FolderDialog reutiliza campos e ColorPicker para nome/cor. Pastas ficam numa faixa horizontal rolável; ao abrir uma pasta, o painel de criação cede espaço à organização. Em janelas pequenas com pastas, a Home prioriza a lista de quadros. Arraste apresenta um preview no overlay, sem deslocar os cards do grid.

Quadros sem pasta aparecem diretamente na Home, sem uma pasta virtual. O botão Nova pasta usa ícone de pasta e espaçamento lg em relação à contagem. Dentro de uma pasta, arrastar um quadro para o botão Voltar o move para a pasta pai ou para a Home se não houver pasta pai.

A logo usa icon.png incorporado aos recursos. Branding aplica cantos arredondados com transparência em tempo de execução à logo da Home e ao ícone da janela, mantendo a imagem original. O ícone da janela fornece tamanhos de 16 a 512 px para a barra de tarefas e HiDPI.

Biblioteca: barra lateral com Início, Recentes, Todos os quadros e árvore expansível de pastas em janelas a partir de hintBreakpoint, sem abas duplicadas no conteúdo. O painel de apresentação da Home ajusta sua altura ao conteúdo e mantém margens superiores e inferiores iguais. Busca global por nome tem ícone de lupa e ação para limpar. Cards usam ajustes para abrir EditProjectDialog; a exclusão fica no modal. No editor, o título permite edição em Field com Enter/clique fora para salvar e Esc para cancelar. O azul primário #087caa com texto branco é usado em ambos os temas para preservar contraste.
