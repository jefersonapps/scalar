# Scalar 1.5.0 — Interface em inglês e abertura de quadros sem duplicatas

O Scalar agora oferece interface em português do Brasil e inglês. Esta versão também melhora a abertura de arquivos `.scalar`, as mensagens de progresso e o redimensionamento do navegador lateral.

## Idioma da interface

- Instalações novas seguem o idioma de exibição do sistema. O Scalar usa português do Brasil quando o idioma do sistema é português e inglês para idiomas sem tradução.
- Quem atualiza de uma versão anterior continua com a interface em português do Brasil. Em **Configurações → Idioma**, é possível escolher **Idioma do sistema**, **Português (Brasil)** ou **English**.
- A mudança é aplicada na hora. Datas e números seguem o idioma escolhido, e a preferência é salva entre sessões e incluída no backup.

## Biblioteca e importação

- Ao abrir um arquivo `.scalar` idêntico a um quadro da biblioteca, o Scalar reutiliza o quadro existente, mesmo se o arquivo externo tiver outro nome. Isso preserva a pasta, a data da última edição e a posição na biblioteca.
- Se o arquivo externo tiver alterações e compartilhar o identificador de um quadro salvo, ambas as versões são preservadas.
- Ao importar por arrastar e soltar, o indicador informa que o quadro está sendo adicionado à biblioteca. A mensagem sobre a primeira página aparece durante a abertura de um quadro.
- Corrigida a importação de imagens WebP sem perdas muito pequenas.

## Windows e Linux

- No Windows, o navegador lateral responde mais rápido ao arrastar a divisória. A barra flutuante também permite percorrer ferramentas fora da área visível com a roda do mouse ou com a caneta.
- No Linux, a instalação registra a extensão `.scalar` e seu ícone no sistema. Foi corrigido um travamento ao fechar o aplicativo depois de carregar páginas em segundo plano no Qt 6.4.
- O instalador do Windows e o pacote da Microsoft Store incluem recursos em português do Brasil e inglês.

[Versões e downloads no GitHub](https://github.com/jefersonapps/scalar/releases)
