# Guia de uso

## Abrir um arquivo .scalar

Ao abrir um arquivo pelo Windows ou pelo comando Importar quadro, o Scalar procura uma versão idêntica na biblioteca, inclusive dentro de pastas. Se encontrar, abre o quadro existente na pasta original e mantém a data da última edição. O nome do arquivo pode ser diferente.

Se o conteúdo ou os metadados do quadro forem diferentes, o Scalar importa uma cópia independente. Quadros na lixeira ficam fora da busca. Para criar outra cópia de propósito, arraste o arquivo para uma pasta na biblioteca.

## Uso previsto

Cada página mantém seu zoom e posição durante a sessão. Páginas novas herdam o zoom anterior e começam no topo; ao reiniciar o aplicativo, a vista volta ao ajuste padrão. A escrita livre usa curvas adaptativas já durante o desenho, com transições suaves de pressão, incluindo no PDF exportado. O zoom reutiliza a geometria da caneta e as imagens dos marcadores; o refinamento dos marcadores é preparado em segundo plano.

A função Apagar/Erase do Wacom Center e a ponta de borracha da caneta ativam temporariamente a borracha quando o driver informa o modo Eraser. Ao voltar à ponta normal ou retirar a caneta da proximidade do tablet, a ferramenta anterior é restaurada. O atalho de teclado E continua selecionando a borracha.

No Linux, os botões laterais da stylus têm atalhos padrão no quadro: o inferior (evento de botão direito) ativa a borracha enquanto pressionado e restaura a ferramenta anterior ao soltar; o superior (evento de botão do meio) seleciona a caneta. Os botões funcionam em suspensão, mas só desenham/apagam com a ponta em contato. Sair da proximidade da mesa ou desativar a janela também encerra a borracha temporária. O mapeamento usa os eventos de tablet recebidos do sistema, sem alterar os botões do mouse nem exigir configuração no Wacom Center; um remapeamento prévio no driver pode mudar qual botão físico envia esses eventos.

Clique em Mover quadro para selecionar a ferramenta, ou segure H fora dos campos de texto para usá-la temporariamente; ao soltar H, a ferramenta anterior volta. O cursor mostra uma mão aberta e se fecha durante o arraste.

Crie um quadro na Home; escolha página, orientação e fundo, ou use “Criar com padrão”. Seleção, caneta, borracha, imagens, formas e mão ficam na toolbar flutuante. As opções da ferramenta ativa ficam na barra contextual superior: cores, cinco espessuras predefinidas, estilo e pressão. A caneta começa em 0,4 mm; a primeira espessura, 0,1 mm, serve para traços auxiliares. A borracha mantém o controle de tamanho por slider. A rolagem sem modificadores dá zoom; Ctrl + rolagem move a página verticalmente e Alt + rolagem move na horizontal. Espaço + arraste move a página. Touch move o quadro e dois dedos fazem pinch. Salvar como cria uma cópia em local escolhido; quadros novos já possuem arquivo gerenciado na pasta de dados do aplicativo.

Texto: selecione T e arraste para definir a caixa. Escreva diretamente no quadro; clique fora ou use Ctrl+Enter para concluir, e Esc para cancelar. Duplo clique em um texto existente ativa a ferramenta de texto e inicia a edição. Uma caixa vazia é descartada ao clicar fora, voltando à seleção. Os quatro cantos da caixa permitem redimensioná-la. Escolha um tamanho de fonte predefinido no dropdown ou dê duplo clique no campo para digitar um valor. O espaçamento entre linhas oferece 1, 1,15, 1,5, 2, 2,5 e 3 e é salvo no quadro. A barra contextual superior reúne fonte, tamanho, espaçamento entre linhas, cor, alinhamento (esquerda, centro, direita ou justificado), negrito e itálico; os quatro ícones de alinhamento ficam lado a lado e destacam o alinhamento atual; o alinhamento afeta os parágrafos selecionados ou o parágrafo do cursor quando não há seleção; a fonte LaTeX é o padrão e a lista inclui Lobster Two e as fontes instaladas no sistema. Use $...$ ou $$...$$ para matemática LaTeX, convertida em geometria vetorial ao concluir a edição. O botão LaTeX na barra superior desativa a interpretação de fórmulas, permitindo digitar valores como R$ normalmente; a escolha é salva por texto.

Imagens: ao selecionar uma imagem, os quatro quadrados nos centros das bordas alteram só a largura ou só a altura, permitindo achatá-la. As quatro alças dos cantos sempre preservam a proporção, sem precisar de Shift. Apenas as alças nos pontos médios das bordas permitem distorcer a imagem, alterando um único eixo, inclusive com Shift.

Seleções de objetos e trechos usam contorno pontilhado animado, sem alterar a cor do conteúdo selecionado. Ctrl+C também fornece uma imagem PNG com transparência para colar em outros aplicativos.

É possível copiar seleções grandes, fechar o quadro de origem e colar em outro quadro mantendo os objetos editáveis enquanto o aplicativo permanece aberto. Se o quadro de destino ainda estiver preparando o conteúdo, Ctrl+V aguarda o término do carregamento; sair da página cancela essa colagem pendente.

Recortar trecho: use o botão na barra inferior e arraste para desenhar uma seleção retangular sobre imagens, formas ou traços. Arraste dentro da seleção para destacar o trecho e movê-lo, deixando um buraco transparente na origem. Ctrl+C copia sem alterar a origem; Ctrl+X recorta para a área de transferência e Ctrl+V cola na posição atual do cursor. O trecho extraído é uma imagem com transparência. O menu do botão direito oferece Copiar seleção, Recortar seleção, Colar aqui e Desfazer seleção; Esc também cancela a seleção sem alterar o conteúdo. Ctrl+Z desfaz o movimento ou recorte completo. Objetos bloqueados e textos ficam preservados.

Recorte: use **Cortar imagem** na barra contextual, no menu de contexto ou no painel de propriedades. Arraste as alças em formato de traços para definir a área mantida; a parte descartada fica escurecida. **Aplicar recorte**, Enter ou um clique fora da imagem no canvas confirma; **Cancelar** ou Esc descarta a prévia. Ao ativar o recorte novamente, a imagem original reaparece com a área descartada escurecida para permitir reajustes, inclusive depois de salvar e reabrir o quadro. Ctrl+Z desfaz o recorte.

Alinhamento: os controles permitem alinhar à esquerda, ao centro horizontal, à direita, ao topo, ao centro vertical ou à base. Para uma imagem, a referência é a página; em páginas infinitas, é a área visível do quadro. Seleções múltiplas, inclusive misturas de imagens, formas e traços, usam seus próprios limites como referência. Na barra contextual e no menu de contexto, o seletor permite trocar para a página ou para a área visível.

Distribuição: com três ou mais objetos selecionados, os botões de distribuição horizontal e vertical igualam os espaços entre eles, preservando os tamanhos e as posições dos objetos das extremidades. Objetos bloqueados também permanecem fixos. Funciona com imagens, formas e traços, inclusive em páginas infinitas; Ctrl+Z desfaz toda a distribuição de uma vez. A seleção permanece ativa ao navegar e dar zoom, mesmo quando seus objetos saem da área visível.

Blocos de código: em uma caixa de texto, abra uma linha com três crases seguidas de `python`, `javascript`, `java` ou `typescript` e feche o bloco com outra linha de três crases. Os aliases `py`, `js` e `ts` também são aceitos. O código usa fonte monoespaçada e destaca palavras-chave, strings, comentários, números e funções durante a edição, no quadro e na exportação. As linhas de abertura e fechamento aparecem apenas na edição; ao concluir, o quadro e a exportação mostram somente o código, sem reservar linhas vazias para os delimitadores. O conteúdo permanece literal, inclusive os símbolos `$`; a opção LaTeX não interfere no realce do código.

````text
```java
public class Main {
    public static void main(String[] args) {
        System.out.println("Olá, mundo!");
    }
}
```
````

Atalhos: V seleção, P caneta, M marcador, E borracha, T texto, H mão; Ctrl+Z/Ctrl+Shift+Z, Ctrl+D duplicar, Delete excluir selecionados, Ctrl+C copiar seleção, Ctrl+X recortar seleção, Ctrl+V colar na posição do cursor, Ctrl+S, Ctrl+Shift+S, Ctrl+O e Ctrl+N. Escape cancela a operação ativa.

Ao criar, mover ou editar uma reta, o quadro mostra seu ângulo de 0° a 360°, medido no sentido anti-horário a partir da horizontal para a direita. Segure Ctrl ao criar, girar ou arrastar uma extremidade para encaixar em múltiplos de 15°. O menu de formas e as propriedades do objeto permitem ajustar o comprimento dos traços, o intervalo do tracejado e a distância entre os pontos, em milímetros. Ao selecionar um setor circular, marque “Mostrar ângulo” para exibir sua abertura no quadro; essa opção fica salva por objeto.

Desenhe e mantenha pressionado por 1 segundo no final para reconhecer linha, círculo, elipse, triângulo, retângulo, quadrado, paralelogramo, trapézios e quadriláteros convexos, setores circulares e polígonos regulares de 5 a 12 lados. Arcos circulares reconhecidos fecham um setor com dois raios e preenchimento translúcido de 10%. O tempo é configurável. Segurar solicita sempre a melhor candidata, mesmo com tremor; Shift aplica tracejado. Linhas separadas com endpoints próximos (3 mm) fecham um polígono preenchido automaticamente; Ctrl+Z restaura as linhas. Uma linha reconhecida acompanha o ponteiro enquanto pressionado. Ao soltar, a conversão é confirmada; Ctrl+Z restaura o traço original. Em seleção, Shift alterna objetos; arrastar no vazio seleciona uma área. Da direita para a esquerda, basta contato parcial com o objeto; da esquerda para a direita, é necessário envolvê-lo por inteiro. Handles editam endpoints, vértices de triângulo, centro/raio, escala proporcional e rotação.

A borracha preserva os segmentos fora da região apagada; cada gesto completo pode ser desfeito. Ela acompanha todo o caminho entre os eventos, incluindo movimentos rápidos, e preserva a pressão do pincel e a transparência do marcador. Para apagar formas, marque “Apagar formas também” ou segure Ctrl; Shift restaura os trechos apagados nesta sessão do quadro. Ao fechar o quadro ou o aplicativo, o histórico recuperável é descartado; o arquivo conserva apenas o resultado consolidado do apagamento. Imagens são incorporadas ao arquivo e não dependem de caminho externo. PNG/JPEG/BMP usam Qt; WebP usa plugin Qt ou libwebp, e SVG requer Qt SVG ou seu plugin de imagem.

O botão de páginas abre miniaturas, adiciona uma página ou duplica a atual. Cada miniatura tem um botão neutro de excluir no canto superior direito; excluir a última página cria uma página em branco. Ctrl+PgUp/PgDown navega entre páginas. Importe PDF pela Home, pelo painel de páginas ou arrastando o arquivo; escolha todas as páginas ou um intervalo como `1, 3-5`. Cada página mantém seu tamanho físico, o PDF original é incorporado e as anotações ficam acima dele. Undo/redo é separado por página.

Para desenhar gráficos e curvas livres, segure **S** enquanto desenha com a caneta e mantenha a ponta parada no final: o traço recebe uma suavização adicional, preservando as extremidades e a pressão, sem virar uma forma geométrica. O modo vale até levantar a caneta, mesmo se soltar S antes. O atalho pode ser alterado na paleta de comandos em **Suavizar curva sem reconhecer forma enquanto segura**. Movimentos circulares repetidos para pintar um ponto ou preencher uma região permanecem como tinta, mesmo ao pausar.

Retângulos e quadrados reconhecidos ficam alinhados à horizontal ou à vertical quando a inclinação em relação ao eixo mais próximo é de até 30°. Acima desse limite, o reconhecimento preserva a inclinação desenhada.

Para navegar rapidamente ou adicionar páginas, use os controles no canto inferior direito; o botão Páginas no topo abre as miniaturas. Arquivo → Exportar PDF salva **todas as páginas em PDF**, em sua ordem e tamanho físico, incluindo fundos, grades e conteúdo. Traços, formas, texto e matemática são vetoriais; imagens e a base PDF importada permanecem raster. Veja [exportação PDF](docs/PDF_EXPORT.md).

Uma seleção pode ser movida arrastando qualquer ponto dentro da sua caixa. Cor do contorno, cor do preenchimento, espessura, estilo da linha, duplicar e excluir ficam diretamente na barra superior. Contorno e preenchimento usam as mesmas cores adaptativas e a cor personalizada da caneta. O botão Mais opções abre um painel à direita com alinhamento, camadas, ajustes do traçado, opacidade, construções e exportação. O painel reduz a área da página e pode ser redimensionado arrastando sua divisória esquerda. “Alinhar em” permite escolher Entre objetos ou Na página (Na área visível no quadro infinito). Exportar e o menu do botão direito permitem salvar apenas os objetos selecionados como PDF ou SVG, recortados ao conteúdo e sem o fundo do quadro. O SVG mantém transparência; partes apagadas usam imagens com alpha, enquanto os demais traços e formas permanecem vetoriais.

Régua: arraste o corpo para mover, use os controles de rotação próximos às duas extremidades para girar e o controle na ponta para alterar o comprimento. O botão central inverte o lado das graduações. Segure Ctrl durante a rotação para ajustar o ângulo em passos de 15°; ao soltar Ctrl, a rotação volta a ser livre. Com a régua visível, desenhe perto de uma borda com a caneta: o traço permanece preso até soltar e para nos limites da régua. Um traço livre também pode se prender ao alcançar a borda.

Compasso: arraste a dobradiça ou a haste metálica para mover; arraste a haste azul para ajustar abertura e orientação com a ponta seca fixa. Segure Ctrl durante o ajuste para usar raios em milímetros inteiros. Arraste o controle de desenho junto à ponta do lápis para descrever um arco. Uma volta completa cria uma circunferência vetorial; uma volta parcial mantém o arco como traço. O compasso marca o centro com um ponto de tinta apagável por padrão; desative “Marcar centro” na barra superior para manter essa escolha durante a sessão do quadro. Medidas, centralização, ocultação e “Traçar círculo” ficam na barra contextual. Escape cancela o gesto e volta à seleção; Ctrl+Z desfaz o desenho.

Transferidor: selecione seu ícone na toolbar inferior. Arraste o corpo para posicionar e o controle de rotação para girar ao redor do centro. Clicar no transferidor com a seleção ativa troca para essa ferramenta. A barra superior permite ajustar escala, ângulo e visibilidade dos números. As duas escalas de 0° a 180° compartilham um único 90 central; números e graduações acompanham o zoom e têm margem nas extremidades. Com a caneta, aproxime-se do arco para manter o traço preso ao contorno até soltar. Ao ultrapassar a base, a ponta fica na extremidade alcançada; retorne ao arco por esse lado para continuar, sem completar o semicírculo automaticamente.

Na tela inicial, abra **Configurações** na sidebar e, na seção **Escrita e instrumentos**, ative **Encurtar traço ao voltar** para corrigir o comprimento enquanto desenha pela régua ou pelo arco do transferidor. Sem levantar a ponta, volte sobre o traço: o trecho excedente é removido até a posição atual. Avançar novamente estende o traço. O mesmo checkbox também está em **Mais opções** da caneta, sincronizado com as configurações gerais. A opção começa desativada e fica salva como preferência global para todos os quadros; ela atua no traço em andamento, com mouse ou stylus.

Ímã: o botão na toolbar inferior ativa o encaixe da ponta seca do compasso e do centro do transferidor em interseções ou extremidades. A régua encaixa somente ao soltar o movimento, a rotação ou o redimensionamento, pelo lado graduado ativo. Duas interseções têm prioridade sobre extremidades; uma interseção também tem prioridade como âncora de rotação. Com apenas um ponto próximo, ele pode servir como âncora. Indicadores azuis mostram os encaixes. Traços de ida e volta e sobreposições colineares não devem gerar extremidades intermediárias artificiais.

Gravação: clique no ícone de câmera na toolbar inferior para começar a registrar os passos da construção e novamente para parar. A timeline inferior permite reproduzir, pausar, avançar, retroceder e escolher um passo diretamente no canvas. Clique com o botão direito na agulha e escolha “Apagar passo” para retirar aquele estado da gravação; isso não apaga objetos do quadro nem reescreve os estados posteriores. Escolher uma ferramenta retorna ao quadro atual. Exportar oferece GIF ou MP4 e requer FFmpeg disponível no PATH. A gravação fica apenas na sessão e não é armazenada no arquivo .scalar; exporte antes de descartá-la ou encerrar o aplicativo.

Arquivo → Novo quadro salva e fecha o quadro atual e cria outro no mesmo diretório e pasta da biblioteca. Fundo e grade abre o painel lateral redimensionável. Esse painel e o navegador usam o mesmo espaço à direita: abrir um fecha o outro. Fechar o painel devolve o espaço à página. As configurações gerais ficam na tela inicial. A barra contextual mantém uma única linha; em janelas estreitas, use as setas, a roda do mouse ou um gesto horizontal para acessar opções restantes. O painel de páginas continua acessível pelas miniaturas.

Selecione uma linha e abra Mais opções para criar uma paralela, perpendicular ou mediatriz na seção Construções geométricas. Selecione um triângulo para criar sua circunferência inscrita ou circunscrita. As construções são objetos editáveis independentes; régua, compasso e transferidor são guias temporários e não aparecem na exportação.

Ao redimensionar o navegador com mouse ou caneta, uma imagem pequena e desfocada do conteúdo atual mantém a página visível enquanto a divisória é arrastada. O conteúdo real volta ao soltar ou cancelar o gesto, sem recarregar a página. A imagem temporária fica apenas na memória e é descartada ao terminar.

## Documentação

- [Arquitetura](ARCHITECTURE.md)
- [Design System](DESIGN_SYSTEM.md)
- [Build e execução](BUILDING.md)
- [Formato do projeto](FILE_FORMAT.md)
- [Entrega inicial](docs/MILESTONE_1.md)
- [Milestone 2, borracha e imagens](docs/MILESTONE_2.md)
- [Milestone 3, lixeira e validação](docs/MILESTONE_3.md)
- [Milestone 4, PDF e páginas](docs/MILESTONE_4.md)
- [Milestone 5, régua e compasso](docs/MILESTONE_5.md)

Fundo e grade: botão de grade no topo. A cor é independente do preset de grade; trocar a grade preserva as cores, opacidade e espessura ajustadas. Novos quadros usam grade pautada por padrão e começam brancos no tema claro e pretos no escuro; mudar o tema não recolore páginas salvas. Ajustes são aplicados em tempo real. Texto: T, arraste para criar uma caixa e escreva; `$...$` insere matemática no texto e `$$...$$` em destaque. Seleção → “Editar texto / LaTeX” reabre a fonte.

Nomes: o botão de ajustes no card abre a edição do quadro. No quadro aberto, clique no título para renomear; Enter ou um clique fora salva o nome. A busca da biblioteca encontra quadros em todas as pastas e ignora maiúsculas e acentos. “Recentes” mostra os 12 quadros alterados mais recentemente; “Todos os quadros” inclui toda a biblioteca.

Lixeira: o botão de excluir fica no modal de edição do quadro, pede confirmação e move o arquivo e thumbnail. Na lixeira é possível restaurar ou excluir permanentemente. A expiração após 30 dias é verificada na abertura e a cada hora com o app aberto; com o app fechado, a limpeza ocorre na próxima abertura.

Pastas: “Nova pasta” cria uma pasta no nível atual, com nome e cinco cores (azul, verde, ocre, roxo e rosa). A navegação lateral permite abrir e expandir subpastas. Arraste um card para uma pasta ou para Voltar para subir um nível. No ícone de ajustes, altere nome/cor ou exclua a pasta; o conteúdo volta ao nível anterior. Ao sair de um quadro, a navegação retorna à pasta de origem. Organização é local no SQLite, sem mover arquivos; salvamento e restauração da lixeira preservam a pasta. A interface usa azul primário nos temas claro e escuro.

Não há serviços em nuvem ou telemetria. O build prepara automaticamente o MathJax e Node locais. Para preparar explicitamente o executável de desenvolvimento: `cmake --build build --target math_runtime`. A instalação/CPack exige e incorpora o runtime completo; o usuário final não precisa instalar npm/Node e a conversão funciona offline.

Texto: Latin Modern Roman acompanha o aplicativo como fonte padrão, exibida como **LaTeX**; Lobster Two permanece como segunda opção, com seu nome original. As duas fontes funcionam offline e suportam os acentos do português. O seletor pesquisa as fontes instaladas e mostra seus nomes na própria fonte. Na barra contextual superior, os botões de **negrito** e *itálico* formatam o trecho selecionado (Ctrl+B/Ctrl+I); a formatação é preservada ao salvar e reabrir. As licenças estão em `assets/fonts/LatinModern-GUST-LICENSE.txt` e `assets/fonts/LobsterTwo-OFL.txt`.

Marcador (M): desenhe com cor, largura e opacidade próprias, começando em 10%. Use a barra contextual superior para ajustar a cor, as espessuras predefinidas e a opacidade. Ctrl + clique tenta preencher uma região delimitada por traços ou contornos de formas, inclusive duas linhas e um arco. Pontas com aberturas de até 2 mm podem ser conectadas. Regiões que alcançam a borda da página são recusadas; grade, imagens e traços do marcador não formam barreiras. Preenchimentos preservam vazios internos, podem ser movidos ou excluídos pela seleção e suportam desfazer/refazer e salvar/reabrir.
