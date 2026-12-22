# Navegação rápida e exportação PDF

Use as setas no topo do editor para a página anterior/próxima. O contador indica a posição e abre as miniaturas. Em janelas estreitas, a navegação ocupa uma segunda linha do cabeçalho, acima do canvas. Ctrl+PgUp/PgDown continua disponível. Os controles nas extremidades ficam desabilitados e não iniciam traços no canvas.

O botão no topo com seta para cima abre “Exportar todas as páginas como PDF”. Escolha o destino: a exportação inclui todas as páginas em ordem, com tamanho físico individual, margens zero, fundo, grade, imagens e objetos visíveis. A operação roda em worker sobre um snapshot; alterações posteriores ficam para a próxima exportação. O status informa sucesso ou erro.

Traços, formas e preenchimentos são vetoriais. Texto comum permanece selecionável e equações usam a geometria SVG armazenada.

Em páginas PDF com as dimensões originais, o QPDF reutiliza o conteúdo da página e o Scalar acrescenta uma camada com as anotações. O texto original continua pesquisável e selecionável. Para páginas redimensionadas ou infinitas, a exportação renderiza a base PDF como imagem para preservar o enquadramento. O arquivo original continua no quadro.

O Scalar procura o QPDF no pacote e no PATH. Quando o QPDF é necessário e está indisponível, a exportação informa a dependência e preserva o arquivo de destino.

O Scalar valida a contagem e as dimensões das páginas com o Qt PDF antes de substituir o destino de forma atômica. Zoom, deslocamento e posição dos painéis não interferem no resultado.

Testes executados verificam PDF com A4 retrato, A4 paisagem e Carta; medidas físicas, contagem, texto selecionável, geometria sem imagens raster para documentos vetoriais, base PDF com anotação acima, exportação assíncrona e preservação do destino em falha. A navegação foi exercitada na UI e capturada no tema escuro em janela de 520 × 640. Testes offscreen não validam GPU, stylus física ou Windows.

Este fluxo exporta todas as páginas com configurações fixas. Intervalos, qualidade configurável, margens adicionais, desligar fundo/grade e exportação PNG permanecem para um ciclo futuro. O Milestone 5 segue o escopo revisado de régua, compasso e construções geométricas.

No modo Infinito, cada página do PDF usa os limites de todo o conteúdo visível com margem de 10 mm, incluindo traços, contornos, textos, imagens e a base PDF. Coordenadas negativas são transladadas apenas durante a exportação. Quadros vazios usam o tamanho físico de referência; quadros acima de 5000 mm são reduzidos proporcionalmente para respeitar os limites da página PDF. A página original e seus objetos permanecem intactos.

A base PDF é composta sobre papel branco no cache de renderização. Alterar a cor do quadro muda apenas o espaço ao redor do PDF, preservando o texto e os elementos da página importada.
