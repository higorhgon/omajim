# Omajim

[![CI](https://github.com/higorhgon/omajim/actions/workflows/ci.yml/badge.svg)](https://github.com/higorhgon/omajim/actions/workflows/ci.yml)

![Omajim mostrando uma conversa com mensagens e arquivos](docs/screenshot.png)

Cliente XMPP para o [Omarchy](https://omarchy.org), feito em C++ e Qt Quick
sobre a biblioteca [QXmpp](https://github.com/qxmpp-project/qxmpp). Uma
janela: seus contatos à esquerda e a conversa à direita.

- Conversas 1:1 com histórico local (SQLite), notificações na área de
  trabalho e cópia das mensagens enviadas de outros dispositivos (carbons).
- A barra lateral mostra só as conversas abertas, a mais recente no topo,
  com o trecho da última mensagem, como no Gajim. A busca (Ctrl+K ou
  Ctrl+T) passa por todos os contatos e salas, de forma aproximada ("jcp"
  acha "Jean Carlos Pereira", sem ligar para acentos), e Enter com um endereço completo começa
  uma conversa nova. O que tem o texto digitado do jeito que está vem antes
  do que só tem as letras espalhadas; no WhatsApp, em cada um, os contatos
  salvos na agenda vêm antes dos nomes com "~" (de quem não está salvo),
  também na aba Contatos. Ctrl+W fecha a conversa; o histórico fica, e uma
  mensagem nova a abre de novo.
- No WhatsApp, as conversas fixadas no celular ficam no topo, com um alfinete,
  a fixada por último primeiro; as arquivadas saem da lista, mesmo com
  mensagem nova, e ficam em "Arquivadas", no alto da barra lateral, que
  mostra quantas têm algo não lido. Como no WhatsApp, as arquivadas não
  notificam nem contam no total de não lidas. Fixar, desafixar, arquivar e
  desarquivar no celular aparece aqui, e daqui (clique direito na conversa,
  ou nos botões das informações dela) vai para o celular e os outros
  aparelhos. Como no WhatsApp, são no máximo 3 fixadas, e arquivar desafixa.
- Apelido local (clique direito → "Definir apelido…"): um nome só neste
  computador, que aparece em todo lugar no lugar do nome do servidor, sem
  alterá-lo. Vazio volta ao nome do servidor.
- Abaixo da busca, "Conversas | Contatos" escolhe o que a barra lateral
  mostra (Ctrl+Shift+K alterna, e a escolha fica salva): só as conversas
  abertas, para andar entre elas com Alt+↑/↓, ou todos os contatos por
  grupo, como no Gajim (salas, os grupos e "Sem grupo"). A busca procura em
  tudo e também acha pelo nome do grupo; o clique direito move um contato
  de grupo, no servidor.
- A lista de contatos fica guardada e aparece na hora ao abrir, antes de
  conectar; o servidor só manda o que mudou (roster versioning).
- Importa o histórico do Gajim (e do Omajim em Python) pelo menu ⋮: lê uma
  cópia do `logs.db`, sem alterar o original, traz só a conta conectada e
  não repete mensagens que já estão aqui.
- Arrastar sobre o texto seleciona de uma mensagem a outra, como no
  ZapFast, e a conversa rola junto perto das bordas. Ctrl+C copia o trecho;
  se ele atravessa várias mensagens, cada uma vem com horário e nome:
  `[27/10/2026 14:33] Ana: texto`.
- A conversa é separada por dias: Hoje, Ontem, o dia da semana e, antes
  disso, a data. Você escolhe o formato da data nas preferências (ele vale
  também na lista de conversas e ao copiar mensagens); o padrão segue o
  idioma e a região do computador. Ao rolar, o dia da mensagem do topo fica
  flutuando até chegar ao separador dele, como no ZapFast.
- O que fica escrito numa conversa espera nela como rascunho, com a
  formatação, mesmo depois de fechar o Omajim, como no Gajim e no ZapFast.
  A lista de conversas mostra "Rascunho:" e o texto.
- Ctrl+F busca no histórico inteiro da conversa, sem ligar para acentos;
  Enter e Shift+Enter passam pelos resultados, trazendo as mensagens
  antigas quando preciso. Ctrl+G busca em todas as conversas. As duas aceitam
  os filtros do Gajim, digitados ou pelo botão de filtros: `de:ana` (ou
  `eu`), `em:2026-12-25` (ou um mês, `em:2026-12`, ou `25/12`), `antes:` e
  `depois:` um dia, `tem:arquivo` e `tem:link`; em inglês também (`from:`,
  `during:`, `before:`, `after:`, `has:file`, `has:link`). Um nome com
  espaços vai entre aspas: `de:"Ana Maria"`. O calendário da barra do
  Ctrl+F marca os dias com mensagens e leva até o dia escolhido.
- Ctrl+V com uma imagem (um print, por exemplo) ou com arquivos copiados no
  gerenciador de arquivos (vídeos, documentos) pergunta antes e envia;
  texto continua sendo colado como texto. O clique direito nos campos de
  texto usa o menu no estilo do app.
- Shift+clique seleciona mensagens inteiras, da última clicada até a atual
  (Shift+clique numa selecionada a tira), e Ctrl+C copia todas como
  "[data hora] Nome: texto". Esc limpa a seleção.
- Formatação de texto como no Gajim (XEP-0393): `*negrito*`, `_itálico_`,
  `~riscado~`, `` `código` ``, blocos entre ```` ``` ```` e citações com `>`.
- Respostas (XEP-0461) e reações (XEP-0444): a mensagem respondida aparece
  citada (um clique leva até ela) e as reações aparecem embaixo. Clique
  direito numa mensagem para responder, reagir ou copiar o texto; em cima
  de um link, o menu também oferece copiar a URL (no celular, segure o
  link e use o botão de URL na barra). Um duplo clique na linha da
  mensagem, ao lado do balão, também começa a resposta, como no ZapFast e
  no WhatsApp Web; no XMPP e no WhatsApp. Quando alguém reage a uma
  mensagem sua, chega uma notificação, como no Gajim ("Reagiu com 👍 a
  “…”"), menos com a conversa aberta na tela, silenciada ou arquivada, ou
  em Ocupado; desliga nas preferências. Os emoji de reagir com um clique, no menu da
  mensagem, você escolhe nas preferências, como no Gajim: até 8, trocando,
  tirando ou acrescentando.
- Apagar mensagens (clique direito → "Apagar…", ou "Apagar" com mensagens
  selecionadas), como no WhatsApp: só deste computador, ou, nas suas, para
  todos (XEP-0424 no XMPP; no WhatsApp, até cerca de dois dias e meio
  depois). Quem modera uma sala também remove a mensagem de qualquer
  pessoa para todos (XEP-0425), com um motivo se quiser. Quando alguém
  apaga, a mensagem vira "Esta mensagem foi apagada", ou "Removida por um
  moderador".
- Links `xmpp:` abrem no próprio Omajim, numa mensagem ou vindos do
  navegador (o Omajim se registra para eles): o de uma pessoa abre a
  conversa; o de uma sala (`?join`, com a senha quando o link traz
  `;password=`) abre "Entrar numa sala" já preenchido, e `?roster` abre
  "Adicionar contato". Nada entra nem é adicionado sem você confirmar.
  Ao digitar `xmpp:`, o campo sugere os endereços dos contatos e salas.
- Links clicáveis nas mensagens, e prévia das imagens: as que você envia ou
  baixa, e as que chegam pelo servidor de contatos e salas conhecidos, até
  10 MB. Imagens de quem não está nos contatos não são baixadas sozinhas,
  para não revelar o seu endereço. Uma imagem com dimensões absurdas
  (mais de 50 megapixels) fica só como arquivo, sem prévia.
- Prévia dos links, como no Gajim e no WhatsApp: embaixo da mensagem, um
  cartão com o site, o título, a descrição e a imagem da página (as tags
  Open Graph); um clique abre o link. No XMPP, o Omajim lê a página só para
  links de contatos e salas conhecidos, e nunca de endereços deste
  computador ou da rede local; no WhatsApp, o cartão é o que o celular de
  quem mandou montou, sem abrir nada. Desliga nas preferências.
- Histórico do servidor (MAM, XEP-0313): ao conectar, busca o que chegou
  enquanto o Omajim estava fechado ou passou por outro dispositivo, e avisa
  numa só notificação. Na primeira conexão de uma conta, traz só as 100
  mensagens mais recentes.
- Avatares dos contatos (vCard, XEP-0054/0153), guardados em cache e
  baixados de novo só quando o contato troca de foto.
- "Visto por último" no cabeçalho da conversa: quando o contato saiu
  (visto aqui ou perguntado ao servidor, XEP-0012) e, se estiver online
  mas longe do computador, desde quando (XEP-0319). No ausente automático,
  o Omajim também avisa aos contatos desde quando você está fora.
- Lido sincronizado entre os seus aparelhos (XEP-0490), como no Gajim e no
  Conversations: o que você lê no celular deixa de contar como não lido
  aqui, e o que lê aqui, lá. Mensagens lidas em outro aparelho enquanto o
  Omajim estava fechado também não entram no aviso de "mensagens novas".
- Recibos de entrega (XEP-0184): um ✓ ao lado do horário quando o outro
  lado confirma que recebeu. E "digitando…" (XEP-0085) no cabeçalho da
  conversa; o Omajim só avisa que você está digitando para quem também
  manda esse aviso.
- Salas de grupo (MUC, XEP-0045): Ctrl+J entra numa sala, que fica salva
  nos favoritos do servidor (XEP-0402) e volta nos outros dispositivos. As
  salas ficam no topo da lista, cada mensagem mostra o apelido de quem
  escreveu, e só notificam quando alguém escreve o seu apelido ou manda uma
  mensagem privada. Convites aparecem na lista de contatos.
  - Quem leu até onde, como no Gajim: embaixo da última mensagem que cada
    participante leu, o avatar dele (o nome ao passar o mouse), pelos
    marcadores de leitura (XEP-0333) das salas e pelas confirmações de
    leitura dos grupos do WhatsApp. O Omajim também avisa na sala até
    onde você leu, se "Avisar quando eu ler as mensagens" estiver
    ligado.
  - `@` e o começo de um apelido (ou Tab depois do começo) completam o
    apelido, quem escreveu por último primeiro; ↑/↓ escolhem, Tab ou Enter
    confirmam. Na lista de participantes, um clique ou "Mencionar" põe
    `Apelido: ` na mensagem.
  - Se a sala cair (o servidor reiniciou, ou ela parou de responder), o
    Omajim entra de novo sozinho, esperando um pouco mais a cada tentativa.
    Se o seu apelido estiver em uso, entra como `apelido_`.
- Arquivos de dois jeitos, escolhidos no botão "+":
  - **pelo servidor** (HTTP Upload, XEP-0363), como o Gajim e o
    Conversations: funciona em salas e com quem está offline. Ctrl+O, ou
    arraste o arquivo para a conversa. Os arquivos que chegam assim aparecem
    com um botão "Baixar";
  - **direto** (SI, XEP-0096), compatível com o Pidgin, por conexão direta
    (SOCKS5) ou pelo servidor (IBB). Ctrl+Shift+O.

  Os arquivos recebidos vão para a pasta de Downloads e só ganham o nome
  final quando estão completos. Um arquivo que já existe nunca é
  substituído. Como no Gajim, cada arquivo mostra o ícone do tipo, o nome e
  o tamanho, com botões para abrir a pasta, salvar como (pelo diálogo do
  sistema) ou baixar; imagens aparecem inteiras, com essas ações sobre a
  imagem. Aberta em tela cheia, o clique direito sobre a imagem oferece
  copiar, salvar como e "Abrir com…", que pergunta o aplicativo (o seletor
  do sistema no Linux e no Windows). Esc ou um clique no fundo, fora da
  imagem, fecha a tela cheia.
- Para os contatos, o cliente se apresenta como Omajim (versão e
  capabilities, XEP-0092/0115).
- A senha fica no chaveiro da sessão (Secret Service, via `secret-tool`),
  nunca num arquivo de configuração.
- Visual dos apps do Omarchy, no estilo do [Hype](https://github.com/omacom/hype):
  usa a paleta inteira do tema atual (fundo, texto, destaque, seleção), a
  fonte do sistema, o arredondamento das janelas do Hyprland e o idioma
  escolhido em Setup > Language, tudo ao vivo.
- Janelas de vidro do Omarchy: com `omarchy hyprland window transparency
  glassy`, o fundo da janela, a barra lateral e a conversa ficam
  translúcidos e o Hyprland borra o que está atrás; texto, mensagens,
  campos, menus e diálogos continuam sólidos. Liga e desliga ao vivo.
  Com `transparent` (o padrão do Omarchy) o efeito é o mesmo, bem mais
  leve (0,96); com `opaque` tudo fica sólido.
- Certificados autoassinados: o Omajim mostra a impressão digital SHA-256 e
  só se autentica depois que você confia no certificado.
- Status personalizado: no menu do avatar, "Status personalizado…" junta
  um dos status (Disponível, Ocupado…) a uma mensagem sua, que os contatos
  veem ao lado dele, como "Em reunião até as 15h". Ele fica salvo no menu
  do avatar e no da bandeja para escolher de novo com um clique; o diálogo
  lista os salvos, para retomar ou remover. Escolher um status comum tira a
  mensagem.
- Ausente automático, como no Gajim: depois de 5 minutos sem usar o
  computador, "Disponível" vira "Ausente", e depois de 15, "Indisponível";
  ao voltar, o status anterior volta sozinho, com a mensagem personalizada,
  que fica de fora enquanto ausente. Um status escolhido à mão não
  é mexido. A inatividade vem do compositor (ext-idle-notify), que respeita
  vídeos tocando; os tempos ficam em `~/.config/omajim/omajim.conf`
  (`idle/awayMinutes`, `idle/xaMinutes`; 0 desliga).
- Fica na bandeja: fechar a janela só a esconde e o Omajim continua
  recebendo mensagens (Ctrl+Q sai de vez). O item de bandeja usa o mesmo id
  do Omajim em Python, então o widget `omajim.status` da barra do Omarchy
  mostra o status e as mensagens novas, abre a janela com um clique e traz o
  menu de status com o botão direito. Sem bandeja, fechar a janela fecha o
  app.
- Abrir o `omajim` de novo traz a janela que já está aberta, em vez de
  iniciar uma segunda cópia.

Esta é a reescrita do Omajim. O cliente anterior, em Python e GTK e baseado
no Gajim, continua na branch `python`.

## Atalhos

| Tecla | Ação |
| --- | --- |
| Ctrl+K ou Ctrl+T | Buscar contatos (Enter abre a conversa) |
| Ctrl+Shift+K | Alternar entre conversas e todos os contatos |
| Alt+↑ / Alt+↓ (ou Ctrl+Tab) | Conversa anterior ou seguinte |
| Enter | Enviar a mensagem |
| Shift+Enter | Nova linha na mensagem |
| @ ou Tab (numa sala) | Completar um apelido |
| Ctrl+O | Enviar um arquivo pelo servidor |
| Ctrl+Shift+O | Enviar um arquivo direto (SI) |
| Ctrl+N | Adicionar um contato |
| Ctrl+J | Entrar numa sala |
| Ctrl+W | Fechar a conversa (tira da barra lateral) |
| Ctrl+F | Buscar na conversa |
| Ctrl+V | Colar texto, imagem ou arquivos |
| ? (fora do campo de texto), F1 ou Ctrl+/ | Mostrar os atalhos |
| ↑ (campo vazio) | Corrigir a última mensagem |
| Shift+clique | Selecionar mensagens inteiras |
| Ctrl+C (com seleção) | Copiar as mensagens selecionadas |
| Ctrl+Q | Sair |

Num app de chat você quase sempre está digitando, então os atalhos usam um
modificador. A exceção é o `?`, que mostra os atalhos como nos outros apps
do Omarchy, mas só quando o foco não está num campo de texto.

### Teclas do vi

Esc sai do campo de mensagem (e da busca de contatos, já vazia); fora de
um campo de texto, valem as teclas do vi:

| Tecla | Ação |
| --- | --- |
| j / k | Rolar a conversa, ou andar pela lista quando ela tem o foco |
| d / u | Meia tela para baixo ou para cima |
| g g / G | Ir ao começo ou ao fim |
| J / K | Conversa seguinte ou anterior |
| h / l | Ir para a lista ou para a conversa (na lista, l abre a escolhida) |
| i (ou a) | Voltar ao campo de mensagem |
| / | Buscar na conversa |
| o | Buscar contatos (Enter abre a conversa ou começa uma nova) |
| f | Clicar pelo teclado, como no Vimium |
| ? | Mostrar os atalhos |

Com o `f`, cada coisa clicável na tela (botões, campos, contatos, arquivos,
reações) ganha uma etiqueta de letras; digitar a etiqueta clica ali, ou põe
o cursor no campo. Backspace apaga uma letra e Esc desiste. Com uma janela
por cima (a imagem em tela cheia, um diálogo, um menu), só o que está nela
ganha etiqueta.

## Firewall para o envio direto

No envio direto, quem recebe se conecta no computador de quem envia, na
porta TCP 28011 (a mesma do Omajim em Python). Com o `ufw` ativo, como no
Omarchy, essa porta vem bloqueada e a transferência falha com uma mensagem na
janela. Libere a porta na máquina que envia, de preferência só para a rede
local (troque a faixa pela da sua rede):

```sh
sudo ufw allow from 192.168.0.0/24 to any port 28011 proto tcp
```

Se outro programa estiver usando a 28011, o Omajim escuta numa porta livre
qualquer, e aí a regra acima não vale.

Antes de cada envio direto, o Omajim lê as regras do `ufw` (sem precisar de
root) e, se a porta estiver bloqueada para a sua rede, não a oferece: manda
pelo proxy de bytestreams do servidor, que ele descobre ao conectar, ou,
sem proxy, pelo próprio XMPP (IBB), mais lento mas que sempre passa. O
cartão do arquivo mostra o caminho usado (conexão direta, proxy ou IBB), e
uma notificação avisa quando um arquivo direto termina de chegar.

## Instalação

O pacote `omajim-git` sai do [arch-repo](https://github.com/higorhgon/arch-repo),
a cada commit na `main`. Ele substitui o Omajim em Python, que tinha o mesmo
nome, e o antigo `omajim-qt`: quem tem um deles instalado recebe este no
`pacman -Syu`.

```sh
sudo pacman -S omajim-git
```

### Outras distribuições, Windows e macOS

As [releases](https://github.com/higorhgon/omajim/releases) trazem:

- `omajim-<versão>-x86_64.AppImage`: um arquivo só, com o Qt e a QXmpp
  dentro, que roda no Ubuntu 24.04, no Linux Mint 22 e em distribuições mais
  novas. Para guardar a senha no chaveiro, instale o `secret-tool`
  (`sudo apt install libsecret-tools`).
- `omajim-<versão>-windows-x64-setup.exe`: o instalador do Windows; ou o
  `.zip`, que roda sem instalar. A senha fica no Gerenciador de Credenciais.
  Pede o Windows 10 versão 1809 ou mais novo (ou o Windows 11), o mínimo do
  Qt 6: em versões anteriores, como o LTSB 2016 (1607), o Omajim não abre e
  o instalador recusa a instalação.
- `omajim-<versão>-macos-x64.dmg`: imagem para Macs Intel com macOS 13
  ou posterior, com Qt e QXmpp incluídos. Abra a imagem e arraste o Omajim
  para Aplicativos. O pacote tem assinatura ad hoc e pode exigir confirmação
  em Privacidade e Segurança. [Orientações da Apple](https://support.apple.com/pt-br/102445).

O AppImage e o Windows procuram versões novas nas releases uma vez por dia e
avisam na janela. **Atualizar e reiniciar** baixa o arquivo, confere com o
`SHA256SUMS` da release e o instala: o AppImage troca o próprio arquivo, o
Windows instalado roda o instalador novo em silêncio. O `.zip` só abre a
página da release. Dá para desligar em Preferências → Atualizações; o pacote
do Arch não procura, porque quem o atualiza é o pacman.

A release é gerada à mão, pelo workflow **Release** (Actions → Release → Run
workflow). Para gerar o AppImage na própria máquina, com docker ou podman:

```sh
bin/appimage            # em dist/, compilado num container Ubuntu 24.04
```

### macOS Intel

No Mac Intel, instale as ferramentas de linha de comando da Apple
(`xcode-select --install`), o Qt 6 (com Qt Declarative e Qt SVG) e a QXmpp
1.17 compilada com o mesmo Qt, tudo em `x86_64`. Pelo Homebrew, os pacotes
são `qtbase qtdeclarative qtsvg qxmpp` (no Intel ele pode compilar parte
disso do código-fonte).

Se preferir baixar os binários Intel do Qt e compilar a QXmpp à parte,
aponte `CMAKE_PREFIX_PATH` para o prefixo do Qt, passe
`CMAKE_OSX_ARCHITECTURES=x86_64` e ajuste `CMAKE_OSX_DEPLOYMENT_TARGET`
para a versão do Qt usado. Depois, exporte `QMAKE` (caminho do `qmake` do
Qt 6) e `QXMPP_PREFIX` (a pasta que tem `include/` e `lib/`). Deixe os
dois em pastas fixas, porque o app instalado carrega as bibliotecas de lá.

```sh
bin/build     # gera build/macos/Omajim.app
bin/test      # roda os testes offscreen
bin/install   # instala Omajim.app em /Applications
```

Para instalar só para o seu usuário, rode
`OMAJIM_APPLICATIONS_DIR="$HOME/Applications" bin/install`. Abra o Omajim
pelo Finder; a senha da conta fica no app Chaves do macOS.

Para gerar o `.dmg` igual ao das releases, rode `bin/dmg` com o Qt Intel e
as opções da QXmpp do workflow `macos.yml`. O arquivo sai em `dist/`.

## Desenvolvimento

Precisa de `qt6-base`, `qt6-declarative`, `qt6-wayland`, `qxmpp` e
`libsecret`.

```sh
bin/build          # compila em build/omajim
bin/test           # roda os testes offscreen
bin/install        # gera e instala o omajim-qt (substitui o omajim-git)
```

Para compilar sem instalar o `qxmpp`, aponte `QXMPP_ROOT` para o pacote
extraído (o diretório que contém `usr/`) e rode com `LD_LIBRARY_PATH`
apontando para `$QXMPP_ROOT/usr/lib`.

Os dados ficam em `~/.config/omajim/omajim.conf` e
`~/.local/share/omajim/accounts/<conta>/history.sqlite`, separados dos
arquivos do Omajim em Python.
