# Formato .scalar / .board

“Salvar como…” usa a extensão `.scalar`. “Importar quadro…” e Ctrl+O abrem tanto `.scalar` quanto os antigos `.board`. As duas extensões usam o mesmo arquivo ZIP validado pelo aplicativo; a identificação interna `scalar.board` permanece compatível. O arquivo contém todas as páginas, traços, formas, textos (incluindo a opção LaTeX), imagens e PDFs incorporados. Copiar apenas o `.scalar` para outro computador basta para continuar editando. Preferências locais e histórico de desfazer pertencem à instalação/sessão.

O arquivo adicional `<projeto>.scalar.png` (ou `.board.png`) é apenas uma miniatura regenerável da biblioteca. Ele não é o projeto e não precisa ser transferido. A miniatura só é gerada após o salvamento bem-sucedido do arquivo completo.

Os arquivos novos usam ZIP64 padrão, método STORE sem compressão nem criptografia. O índice central permite acessar cada página diretamente, sem ler os dados das demais. Cabeçalhos local/central, EOCD64, nomes, tamanhos, posições e CRC-32 de cada entrada são validados. Arquivos antigos com uma única entrada `project.json` continuam aceitos e são convertidos em segundo plano ao salvar.

O perfil paginado tem `manifest.json` (`storage: "scalar.paged"`, `storageVersion: 1`), `pages/0.json`, `pages/1.json`, etc., e PDFs binários compartilhados em `assets/0.pdf`, etc. O manifesto mantém os metadados do projeto e das páginas, sem objetos, e acrescenta `assets` (id → entrada e quantidade de páginas do PDF) e `pagePdfs` (referência PDF por página, ou `{}`). Cada entrada de página contém um documento `scalar.board` com uma única página, no esquema descrito abaixo, sem PDF base64; o PDF vem da referência no manifesto. A leitura progressiva valida o índice e a primeira página; valida as demais ao carregá-las. Salvamento e exportação resolvem todas as páginas pendentes e recusam conteúdo corrompido. O salvamento prepara o arquivo completo antes de substituir atomicamente cada destino, incluindo a recuperação da sessão.

Não há cota total de armazenamento, de páginas ou de amostras por quadro. ZIP64 elimina a barreira de 4 GiB do ZIP32; espaço em disco e memória disponíveis continuam determinando a capacidade real. A abertura de arquivos antigos ainda precisa analisar seu JSON único na primeira vez; após a conversão, usa o acesso por página.

```json
{
  "format": "scalar.board",
  "version": 4,
  "units": "mm",
  "id": "project-id",
  "name": "Aula de geometria",
  "createdAt": "2026-10-03T12:00:00.000Z",
  "updatedAt": "2026-10-03T12:01:00.000Z",
  "pdfAssets": {},
  "pages": [{
    "id": "page-id",
    "widthMm": 210,
    "heightMm": 297,
    "background": 4294967295,
    "objects": [{
      "type": "stroke",
      "id": "stroke-id",
      "style": {
        "rgba": 640894463,
        "minWidthMm": 0.15,
        "maxWidthMm": 0.85,
        "gamma": 1.2,
        "sensitivity": 1
      },
      "samples": [[10, 20, 0.7, 0, 0, 0, 1234, 1, 1]],
      "zIndex": 0,
      "locked": false,
      "visible": true
    }]
  }]
}
```

Amostra compacta: `[xMm,yMm,pressure,tiltX,tiltY,rotation,timestamp,buttons,device]`. Device: 0 mouse, 1 stylus, 2 touch. Timestamp é o relógio de eventos do dispositivo/Qt em ms, não data civil. RGBA é inteiro sem sinal `0xRRGGBBAA`, serializado em número JSON. UTF-8 preserva nomes em português. IDs são únicos no documento; pontos não ocupam linhas SQLite individuais.

Validação: tamanho físico 10–5000 mm por dimensão, campos numéricos finitos, pressão 0–1 e larguras positivas e consistentes; versão desconhecida é recusada. Não há cota de 128 MiB nem limite total de amostras por quadro.

## Salvamento

Snapshot recebe datas; JSON é gerado e validado em worker. Bytes ZIP são gerados com CRC. QSaveFile escreve em arquivo temporário e `commit()` faz substituição atômica. Direct write fallback está desabilitado: se não houver substituição segura, retorna erro e mantém o documento dirty. A durabilidade em power loss depende de filesystem/OS; não é uma garantia de proteção contra falha física de disco.

O salvamento prepara, consolida apagamentos, serializa, valida e empacota uma única vez por snapshot. Os mesmos bytes são escritos primeiro na recuperação e depois no projeto, com substituição atômica individual em cada destino. O PDF compartilhado é convertido para base64 apenas uma vez por asset. O formato continua sendo um único `project.json`: o arquivo completo ainda é regravado, mesmo quando apenas uma página muda.

Na abertura pelo aplicativo, estrutura, IDs, referências, CRC e dimensões dos PNGs são verificados no documento inteiro. Apenas as imagens da primeira página são decodificadas inicialmente; as demais são preparadas em worker quando a página é acessada, exibindo um indicador durante a preparação. Falhas de decodificação são informadas sem remover os dados incorporados. A API de carregamento completo continua disponível para exportação, validação e outros consumidores.

Miniaturas são geradas sob demanda para a página atual e para a região visível do painel de páginas, uma por vez. A capa da biblioteca é regenerada quando a primeira página muda ou quando o arquivo auxiliar está ausente.

## Arquivos auxiliares

- AppDataLocation/projects/<id>.board: projetos gerenciados.
- <projeto>.board.png: thumbnail secundário, regenerável, fora do ZIP no ciclo inicial.
- AppDataLocation/library.sqlite: recentes, preferências e marcador de sessão.
- AppDataLocation/session.board: snapshot de recuperação.

Se o aplicativo terminar sem shutdown normal, cleanShutdown=false e session.board disponível oferecem recuperação na próxima abertura. Dados posteriores ao último snapshot concluído podem ser perdidos; stroke ainda ativo só entra no documento no commit. SQLite não é o arquivo portátil do projeto. Copiar o `.board` basta para transferir seus traços e páginas; histórico de undo e preferências locais não viajam com ele.

## Objetos da versão 2

O writer produz v4; o reader aceita v1/v2/v3/v4. Arquivos v1 com strokes recebem zIndex na ordem original e defaults locked=false/visible=true. Abrir não regrava; após alteração/save, o arquivo migra para v4. Aplicativos antigos não leem versões futuras.

Shape: type=shape, kind=0 linha/1 círculo/2 elipse/3 triângulo/4 retângulo/5 quadrado/6 polígono genérico/7 arco circular/8 setor circular/9 ângulo reto, style igual ao stroke, vertices (2/3/4 pontos, 3–2048 para polígono genérico, arco ou setor circular, ou vazio para círculo/elipse), center, radiusX/radiusY em mm, rotation em radianos e fillOpacity 0–1. No setor, o primeiro vértice é o centro, seguido pelos pontos do arco; o contorno fecha os dois raios e permite preenchimento. No ângulo reto, quatro vértices fecham a marca; o ponto central é derivado desses vértices na renderização. O arco é uma curva aberta amostrada em vertices, sem segmento de fechamento ou preenchimento. Circle exige raios iguais. Propriedades comuns: zIndex, locked e visible. Revision é transient e não viaja no JSON.

Image: o booleano opcional inkFill identifica preenchimentos translúcidos que não protegem os traços da borracha. Preenchimentos aceitam erasedRegions com o mesmo formato de cápsulas e restaurações de Stroke/Shape; a imagem PNG original permanece intacta para restauração local com Shift. type=image, corners com quatro posições em mm, pixelWidth/pixelHeight, png em base64 e propriedades comuns. O backing é PNG incorporado e normalizado na importação, incluindo transparência. O limite por imagem é 32 MiB codificados, 8192 px por lado e 32 MP. Não há cota total de 128 MiB. Load confere as dimensões reais antes de decodificar. Não depende do arquivo de origem nem da área de transferência depois de salvar. O formato paginado guarda as imagens no JSON de cada página.

O estilo aceita `pattern`: 0 contínuo, 1 tracejado, 2 pontilhado. `dashLengthMm`, `gapLengthMm` e `dotSpacingMm` guardam espaçamentos físicos positivos (padrões 3, 2 e 2,5 mm). Campos são opcionais para leitura de projetos antigos, cujo contorno permanece contínuo. O padrão percorre o comprimento do caminho vetorial e acompanha zoom, transformação, thumbnails e undo/redo.

Formas aceitam `fillRgba` opcional (inteiro `0xRRGGBBAA` ou null). Ausente/null preserva a aparência de projetos antigos, seguindo a cor do contorno. Uma cor explícita de preenchimento permanece independente de `style.rgba`; `fillOpacity` controla sua transparência. Polígonos genéricos preservam os vértices em ordem e podem ser côncavos; preenchimento por triangulação e vértices editáveis.

## Versão 3

Page.background permanece RGBA. backgroundStyle armazena color (string #RRGGBB ou #AARRGGBB, consistente com background), gridType 0 nenhum/1 pautado/2 quadrado/3 pontos/4 milimetrado/5 isométrico, gridColor, opacity, thicknessMm, spacingX e spacingY. Espaçamento 1–100 mm; espessura 0,02–2 mm; opacidade 0–1. Ausência em versões anteriores resulta em fundo sem grade.

TextObject: type=text, id, source UTF-8 (até 32 KiB), fontFamily, fontSizePt (6–144), bold, italic, alignment 0 esquerda/1 centro/2 direita/3 justificado, paragraphs opcional com start em UTF-16 no início do parágrafo e alignment 0–3 (ausente: usa alignment do objeto), rgba, corners e propriedades comuns. math contém LaTeX e SVG autossuficiente por fragmento, display, start/length em bytes UTF-8 incluindo delimitadores e widthEm/heightEm. A fonte delimitada precisa corresponder aos offsets; XML é validado sem scripts, imagens externas, eventos ou DTD. Renderização vetorial recompõe glyphs a partir do SVG armazenado sem depender do npm ou do arquivo de origem. Geometria e texturas são caches transitórios. Os campos opcionais boxWidthMm e boxHeightMm guardam as dimensões da caixa desenhada em mm (0–10000). Campos ausentes ou zero preservam o tamanho automático de arquivos antigos; a largura limita a quebra de linhas e a altura é um mínimo.

A lixeira pertence à biblioteca local, não ao arquivo portátil. Sua tabela trash guarda id/name/originalPath/trashPath/deletedAt. Presets ficam em background_presets(name,settings). Undo de fundo/texto continua local à sessão.

## Versão 4

`pdfAssets` é um mapa obrigatório (vazio quando não há PDF) com `assetId: {data: "base64 do PDF original", pageCount: 3}`. Páginas importadas acrescentam `pdf: {asset: "assetId", pageIndex: 0, widthMm: 210, heightMm: 297}`; o índice começa em zero. As dimensões opcionais na referência PDF preservam seu tamanho físico, independentemente do tamanho do quadro; em arquivos antigos, o leitor usa as dimensões da página. Redimensionar o quadro não escala o PDF, que permanece ancorado no canto superior esquerdo e é recortado se o quadro diminuir. Várias páginas ou duplicatas referenciam o mesmo asset, gravado uma única vez. O leitor valida referências, índices, limites e cabeçalho PDF; o módulo Qt PDF valida o conteúdo ao renderizar. No perfil legado, cada fonte admite até 64 MiB e 1000 páginas. O perfil paginado guarda o PDF binário fora do JSON, sem cota total de 128 MiB. Os bytes originais ficam incorporados e não dependem do caminho externo.

Miniaturas por página, cache PDF, índice de página atual e históricos de undo são transitórios. Tamanho físico e fundo pertencem a cada página. A base PDF não pode ser apagada pela borracha de traços.

TextObject pode incluir `formats`: segmentos não sobrepostos com `start` e `length` em posições UTF-16 e flags `bold`/`italic`. Eles sobrescrevem o estilo base apenas no trecho indicado. Campos ausentes preservam a compatibilidade com documentos anteriores.

Stroke: o booleano opcional marker identifica traços de marcador, que não participam das barreiras do preenchimento. A opacidade é armazenada no canal alfa de style.rgba. O campo opcional `patternOffsetMm` guarda a distância percorrida antes do início de um fragmento, para preservar o alinhamento de traços tracejados ou pontilhados após o recorte. Quando ausente, vale zero.

Formas e traços de marcador podem incluir `erasedRegions`: uma lista ordenada de `[fromX, fromY, toX, toY, radiusMm]`. Esses recortes circulares percorridos removem apenas os trechos atingidos do contorno e do preenchimento; acompanham as transformações do objeto. Marcadores preservam as amostras originais e a máscara evita sobreposição de fragmentos transparentes. Uma sexta posição booleana `true` indica restauração da geometria original naquele trecho. As operações são aplicadas na ordem registrada, permitindo apagar novamente uma área restaurada.

Registros `erasedStroke` usam os mesmos campos de `stroke`, mas guardam somente os trechos de tinta apagados para restauração local com Shift. Eles não são renderizados, selecionados ou exportados; ao restaurar, o trecho correspondente volta a `stroke` e sai da reserva. Projetos antigos não têm essa reserva, portanto tinta removida antes desse recurso não pode ser recuperada por ele.

Páginas podem incluir o booleano opcional `infinite: true`. As dimensões armazenadas continuam válidas como referência para uma página vazia e para retornar ao modo físico; não delimitam o desenho no modo infinito. A exportação e as miniaturas incluem todos os objetos visíveis (exceto o arquivo de traços apagados), com 10 mm de margem além da espessura dos contornos. Conteúdo maior que os limites físicos do PDF é reduzido proporcionalmente para caber em uma única página, sem recorte.

TextObject pode incluir `latexEnabled` (booleano, padrão `true` quando ausente). Com `false`, a fonte é texto literal, incluindo cifrões; novos textos preparados nesse modo têm `math` vazio. A escolha acompanha o objeto ao salvar, copiar ou duplicar.
