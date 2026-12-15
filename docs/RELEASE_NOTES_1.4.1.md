# Scalar 1.4.1 — Ícones mais nítidos no Windows e novidades da série 1.4

A versão 1.4.1 melhora os ícones da instalação pela Microsoft Store e corrige a exibição de títulos e a ordenação dos quadros na biblioteca. Estas notas também reúnem as novidades da 1.4.0, desde a versão 1.3.0.

## Correções da 1.4.1

- O ícone do Scalar instalado pela Microsoft Store tem variantes para diferentes tamanhos e escalas e aparece sem o fundo adicional do Windows na barra de tarefas e no menu Iniciar.
- Títulos longos aparecem com reticências nos cartões da biblioteca e no editor. Passe o cursor sobre eles para ver o nome completo.
- Abrir um quadro ou migrá-lo para o novo formato preserva a data da última edição e sua posição na lista de recentes. Confirmar o mesmo nome também preserva essa data.

## Biblioteca, backups e abertura de quadros na 1.4.0

- A seção **Backup** na tela inicial exporta quadros, pastas, lixeira e preferências em um ZIP que pode ser levado a outro computador. Ao confirmar a importação, os dados do backup substituem a biblioteca e as preferências atuais.
- **Restaurar padrões de fábrica** limpa a biblioteca e as preferências locais após confirmação.
- Quadros grandes carregam por página, com prioridade para a primeira página. O novo formato paginado usa ZIP64 e elimina o limite total de 128 MiB por quadro. Arquivos antigos continuam abrindo e são convertidos ao salvar. [Detalhes do formato](../FILE_FORMAT.md).
- A abertura, o salvamento e a exportação exibem indicadores de progresso. Diálogos de exportação sugerem nomes de arquivo, e a biblioteca recria miniaturas ausentes.
- O instalador do Windows e o pacote da Microsoft Store registram a extensão `.scalar` para abrir quadros a partir do Explorador de Arquivos.

## Editor, escrita e geometria na 1.4.0

- A barra contextual reúne as ações mais usadas da ferramenta ou seleção atual. **Mais opções** abre um painel lateral redimensionável. Os campos numéricos podem ser ajustados arrastando, e os controles no canto inferior direito permitem navegar entre páginas e adicionar uma nova.
- Seleções copiadas continuam editáveis ao serem coladas em outro quadro, mesmo depois de fechar o quadro de origem, enquanto o Scalar permanece aberto.
- Dois toques com a caneta selecionam uma palavra. Uma mesma caixa de texto aceita tamanhos de fonte diferentes por trecho e espaçamento entre linhas por parágrafo, preservados ao salvar e reabrir.
- Segure **S** ao desenhar e mantenha a ponta parada no fim do traço para suavizar curvas à mão livre sem acionar o reconhecimento de formas. O atalho pode ser alterado na paleta de comandos.
- A borracha preserva a sequência de traços e pontos nos trechos restantes de linhas tracejadas ou pontilhadas. Após recortar um trecho de imagem, a caixa de seleção se ajusta à área que permanece visível.
- O painel do navegador mostra uma prévia da página durante o redimensionamento e volta ao conteúdo interativo ao soltar a divisória, sem recarregar o site. O navegador também oculta o aviso do Google para instalar o Chrome.
- A caneta funciona no botão de trava do compasso, e a barra superior do Windows recebeu uma correção de borda.

## Reprodução e exportação de construções na 1.4.0

- A reprodução anima a passagem entre os passos da construção. Arraste a agulha da linha do tempo para explorar a animação diretamente no quadro.
- A exportação em GIF e MP4 acompanha a reprodução animada. Quando o FFmpeg está ausente, o Scalar oferece a instalação pelo próprio aplicativo e retoma a exportação após concluí-la.

[Versões e downloads no GitHub](https://github.com/jefersonapps/scalar/releases) · [Alterações completas desde a v1.3.0](https://github.com/jefersonapps/scalar/compare/v1.3.0...ac06b28)
