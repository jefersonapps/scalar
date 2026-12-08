# Scalar 1.3.0 — Atalhos personalizáveis e edição aprimorada

O Scalar 1.3.0 renova a biblioteca e amplia as ferramentas para organizar e editar suas ideias. Personalize os atalhos, recorte áreas do quadro, ajuste imagens e formate textos com mais controle, em uma interface mais consistente nos temas claro e escuro.

## Paleta de comandos e atalhos

- Nova **Paleta de comandos**, disponível no menu **Sobre** e pelo atalho padrão **Ctrl+Shift+P**, para consultar os comandos e gestos do aplicativo.
- Clique em um atalho e pressione a nova combinação para personalizá-lo. As preferências ficam salvas no dispositivo.
- Verificação de conflitos entre comandos e de combinações reservadas, com opção de restaurar os padrões de fábrica.

## Biblioteca renovada

- Menu de contexto nos quadros com exportação em PDF ou Scalar, duplicação e exclusão. As cópias recebem o prefixo **(Cópia)** e permanecem na mesma pasta.
- **Lixeira** integrada à navegação lateral, com restauração e exclusão definitiva dos quadros.
- Mais cores para personalizar pastas e correção ao salvar uma nova cor sem mudar o nome.
- Ícones de lápis para edição, menus de contexto para exclusão e animação do indicador da aba ativa.
- Espaçamentos, cabeçalhos, painéis e rolagem padronizados, além de uma nova ilustração animada na área vazia da biblioteca.
- Fundos das miniaturas adaptados ao tema, incluindo as prévias antigas, e melhorias no carregamento das miniaturas de páginas.

## Recortes, imagens e organização do quadro

- Recorte retangular de áreas do quadro, com movimentação, transparência na região removida e suporte a desfazer.
- Ações para copiar, recortar e colar seleções na posição do cursor, também disponíveis no menu de contexto.
- Recorte de imagens com prévia e alças de ajuste. A área original continua disponível para reajustes, inclusive depois de salvar e reabrir o quadro.
- Imagens importadas passam a ser selecionadas automaticamente. O redimensionamento pelos cantos preserva as proporções.
- Alinhamento de objetos em relação à seleção, à página ou à área visível, além de distribuição horizontal e vertical com espaços iguais.

## Texto, código e geometria

- Alinhamento de parágrafos à esquerda, ao centro, à direita e justificado, preservado ao salvar e exportar.
- Blocos de código com realce de sintaxe para Python, JavaScript, Java e TypeScript. Os delimitadores aparecem durante a edição e ficam ocultos no quadro e na exportação.
- Correções no recorte visual dos textos e preparação do conteúdo antes de exibir um quadro aberto.
- Reconhecimento aprimorado de quadriláteros e encaixe de retângulos e quadrados nos eixos próximos.
- A criação de formas geométricas exige arrastar, evitando objetos criados por cliques acidentais.

## Navegação e integração com o sistema

- Menus **Ver** e **Sobre**, com acesso à tela cheia, à paleta de comandos e ao perfil do desenvolvedor.
- Barra superior integrada aos controles de janela no Windows e identificação **Scalar** nas miniaturas da barra de tarefas.
- Correções de áreas sem pintura e flashes durante o redimensionamento e a troca de abas, respeitando o tema atual.
- Melhorias na navegação e na visibilidade do navegador integrado ao abrir painéis ao lado do conteúdo web.
- Adaptação das cores predefinidas de caneta e marcador ao importar PDFs ou trocar de página, preservando cores personalizadas.
- Caminho de instalação estável no Windows para preservar os atalhos nas próximas atualizações. Para instalações antigas em pastas com número de versão, consulte as [orientações de atualização](../BUILDING.md).

## Downloads

- **Windows:** `Scalar-1.3.0-win64.exe` (instalador) ou `Scalar-1.3.0-win64.zip` (portátil).
- **Debian, Ubuntu e Linux Mint:** pacote `.deb` da versão 1.3.0.
- **Linux portátil:** `Scalar-1.3.0-x86_64.AppImage`.

O AppImage é destinado a Linux x86_64 com **glibc 2.36 ou superior**, como Debian 12+, Ubuntu 24.04+ e Mint 22+.

**Alterações completas:** https://github.com/jefersonapps/scalar/compare/v1.2.1...v1.3.0
