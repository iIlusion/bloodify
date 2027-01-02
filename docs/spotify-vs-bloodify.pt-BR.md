# O que falta no Bloodify em relação ao Spotify

Revisão de 31 de dezembro de 2026 do fork [iIlusion/bloodify](https://github.com/iIlusion/bloodify), a partir de [70190ec](https://github.com/iIlusion/bloodify/commit/70190ec73f760d698406dbf3dc74762f3e99da4f), com as alterações locais de desempenho. O foco é o cliente para Windows. As funções de celular, de outros aparelhos e de integrações externas estão identificadas separadamente.

**196 diferenças documentadas** em 10 grupos. Em 128 casos não encontrei a função na interface do fork. Nos outros 68, há suporte parcial ou uma função relacionada. Cada linha descreve uma ação que uma pessoa pode querer executar. Várias ações podem fazer parte do mesmo produto, como Jam ou Mix.

Na 0.3.6, a busca e o histórico passaram a usar a música escolhida como referência para o AutoPlay. A fila ganhou a aba **Recently played**. As linhas 10, 30 e 31 abaixo foram revistas em 2 de janeiro de 2027.

## O que mais muda no PC

Entre as **80 ações identificadas para PC ou Windows**, 43 estão ausentes e 37 têm suporte parcial. Das demais, 50 foram identificadas como móveis. As outras 66 incluem funções de outros aparelhos, integrações externas e casos em que a fonte não especifica o cliente.

Quem usa o Spotify para ouvir offline, trocar de aparelho, ouvir em qualidade sem perdas ou acompanhar amigos sentirá as maiores diferenças. Para organizar música em grupo, faltam controles de colaboração, privacidade e mixagem. Há também diferenças no acesso a vídeo, podcasts e livros.

Já existem a página inicial com recomendações, biblioteca, filas e playlists editáveis, pastas existentes, músicas curtidas, rádio, continuação automática, modo aleatório inteligente, equalizador, letras com sincronização, créditos, arquivos locais, efeitos visuais e atalhos de mídia. O Jam funciona com o Soloist. Consulte a [lista do próprio fork](../README.pt-BR.md).

## Como ler

- **Ausente** indica que a ação não foi encontrada no app. **Parcial** indica que o fork já dá parte do resultado, às vezes por meio da conta ou de uma playlist pronta.
- **PC** indica uma ação disponível no cliente oficial de computador. **Móvel** identifica ações específicas de celular ou tablet. As demais etiquetas indicam requisitos conhecidos. A oferta pode variar por versão, região, idade, assinatura, artista e liberação gradual.
- A avaliação considera os fluxos visíveis no código do fork. Uma operação acessível apenas no protocolo, um sinal interno do Soloist ou um campo de metadados não basta para considerar a ação disponível. Não foi feita uma sessão autenticada de Spotify para esta revisão.
- Cada linha aponta para a documentação do Spotify, um anúncio da empresa, uma discussão na Comunidade Spotify ou a documentação da Microsoft sobre a integração com o Windows. A documentação é pública e muda ao longo do tempo. Esta é uma lista de diferenças verificáveis, sem tentar enumerar testes privados, cada campanha temporária ou cada modelo de aparelho.
- As integrações externas no último grupo podem continuar funcionando na conta do Spotify independentemente do Bloodify. Não são todas tarefas que um cliente alternativo conseguiria implementar por conta própria.

## Índice

- [1. Reprodução, qualidade de som e dispositivos](#audio) · 16
- [2. Downloads, arquivos pessoais e consumo de dados](#offline) · 13
- [3. Playlists, fila e biblioteca](#playlists) · 28
- [4. Descoberta, personalização e busca](#discover) · 25
- [5. Letras, vídeo, informações da faixa e artistas](#show) · 23
- [6. Pessoas, mensagens, compartilhamento e Jam](#social) · 23
- [7. Podcasts, audiolivros e aulas](#spoken) · 25
- [8. Estatísticas, shows e produtos](#extra) · 9
- [9. Configurações, acessibilidade e controles de conta](#settings) · 16
- [10. Outros aplicativos e dispositivos](#other) · 18

<a id="audio"></a>

## 1. Reprodução, qualidade de som e dispositivos

Código consultado em [`bloodify/player.blood`](../app/bloodify/player.blood), [`librespot/song.blood`](../librespot/song.blood), [`bloodify/solo.blood`](../app/bloodify/solo.blood), [`win/speaker.c`](../sound/win/speaker.c), [`model/queue.blood`](../app/bloodify/model/queue.blood), [`draw/home.blood`](../app/bloodify/draw/home.blood).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 1 | Gratuito com anúncios | Serviço | Ausente | Para ouvir o catálogo por conta própria, o fluxo nativo pede Premium. O modo convidado toca arquivos do computador. | [Anúncio][s1] |
| 2 | Escolher a qualidade da transmissão | PC | Parcial | O cliente nativo negocia os formatos disponíveis. Não há seletor de taxa para o usuário. | [Ajuda][s2] |
| 3 | Ligar e desligar o ajuste automático de qualidade | PC | Ausente | Falta a preferência que permite fixar a qualidade mesmo se a conexão piorar. | [Ajuda][s2] |
| 4 | Escolher Lossless e conferir a qualidade em reprodução | PC · Premium · gradual | Parcial | O app toca FLAC local. O Soloist reconhece informações de qualidade, mas o player não oferece o seletor e o indicador oficiais de streaming sem perdas. | [Anúncio][s3] |
| 5 | Modo exclusivo para a saída de áudio | Windows · compatibilidade | Ausente | O dispositivo padrão é aberto em modo compartilhado. A opção de saída bruta preserva esse compartilhamento. | [Ajuda][s4] |
| 6 | Desligar a normalização do Spotify | PC | Parcial | O motor lê o ganho da faixa. Não há chave de normalização na interface. | [Ajuda][s5] |
| 7 | Definir a intensidade da normalização | PC · Premium | Ausente | O controle de volume e o pré-amplificador do equalizador não escolhem o nível de normalização. | [Ajuda][s5] |
| 8 | Transição gradual entre duas músicas | PC · Premium | Ausente | Não há ajuste de sobreposição em segundos. O fade curto ao pausar evita estalos. | [Ajuda][s6] |
| 9 | Automix | PC · playlists compatíveis | Ausente | Não há opção de sincronizar as passagens definidas pelo Spotify para certas playlists. | [Ajuda][s6] |
| 10 | Ativar ou desligar o AutoPlay | PC | Parcial | A busca toca a faixa escolhida e pede sugestões ao Spotify com base nela. Falta uma preferência geral para desligar a continuação automática. | [Ajuda][s7] |
| 11 | Escolher ordem aleatória com menos repetições | PC · Premium | Parcial | Há modos aleatório e inteligente. Falta escolher entre o sorteio padrão e o que reduz repetições segundo o histórico. | [Ajuda][s8] |
| 12 | Ocultar uma faixa só em determinada playlist e reexibi-la | PC | Ausente | O menu não guarda uma exclusão pessoal por lista de terceiros. | [Ajuda][s9] |
| 13 | Temporizador para parar de tocar | Móvel | Ausente | Não há contagem regressiva de sono na fila ou no player. | [Anúncio][s10] |
| 14 | Escolher e alternar o destino pelo Spotify Connect | PC | Parcial | O Soloist permite integração com a conta. Falta um seletor de aparelhos para enviar e transferir a reprodução. | [Ajuda][s11] |
| 15 | Controlar de longe a sessão de outro aparelho | PC | Parcial | Falta escolher um aparelho da conta e comandar sua sessão, a fila e o volume pelo Bloodify. | [Ajuda][s11] |
| 16 | Visibilidade de dispositivos locais | Móvel | Ausente | Sem opção de filtrar os aparelhos exibidos pelo Connect. | [Ajuda][s11] |

<a id="offline"></a>

## 2. Downloads, arquivos pessoais e consumo de dados

Código consultado em [`bloodify/workers.blood`](../app/bloodify/workers.blood), [`files/folder.blood`](../sound/files/folder.blood), [`draw/home.blood`](../app/bloodify/draw/home.blood), [`bloodify/spotify.blood`](../app/bloodify/spotify.blood).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 17 | Baixar música do catálogo por playlist ou álbum | PC · Premium | Ausente | O cache temporário do cliente nativo não garante acesso sem internet. | [Ajuda][s12] |
| 18 | Baixar episódios e gerenciar o que foi baixado | PC | Ausente | Não há botão de download, estado de cada item nem opção de remover um download do catálogo. | [Ajuda][s12] |
| 19 | Acompanhar downloads em segundo plano no iPhone | Móvel · iOS · Premium | Ausente | Não há cliente de iPhone que continue a baixar áudio com o app fechado ou mostre o progresso nas notificações. | [Anúncio][s19] |
| 20 | Manter playlists baixadas atualizadas | PC · Premium | Ausente | Não há sincronização de inclusões, remoções ou novas edições de playlists offline. | [Ajuda][s12] |
| 21 | Modo offline manual para o catálogo | PC | Ausente | O modo convidado continua reproduzindo arquivos locais. Não há chave para trabalhar só com o catálogo baixado. | [Ajuda][s12] |
| 22 | Escolher qualidade dos downloads | PC · Premium | Ausente | Não existe uma qualidade de áudio separada para downloads. | [Ajuda][s2] |
| 23 | Escolher a pasta dos downloads e do cache | PC | Ausente | A seleção de pastas locais serve para importar músicas. Falta escolher onde o app guarda a música em cache e o conteúdo offline. | [Ajuda][s13] [Comunidade][s144] |
| 24 | Definir o limite de cache | Móvel | Parcial | Há limpeza de cache e um limite interno. Falta escolher esse valor na interface. | [Ajuda][s13] |
| 25 | Backup offline automático | Móvel · Premium | Ausente | Não há lista automática com músicas recentes utilizável offline, inclusive em sistemas de carro compatíveis. | [Ajuda][s14] |
| 26 | Economia de dados e perfis por conexão | Móvel | Ausente | Faltam controle de downloads via rede móvel, economia de imagens e perfis de áudio para Wi-Fi e dados móveis. | [Ajuda][s15] |
| 27 | Importar áudio pessoal para ouvir em outros dispositivos | PC · beta · 18+ | Parcial | A varredura das pastas mantém os arquivos no próprio computador. Não há biblioteca pessoal na nuvem. | [Ajuda][s16] |
| 28 | Compartilhar arquivos pessoais elegíveis com pessoas escolhidas | PC · beta · 18+ | Ausente | Não há gerenciamento de acesso a essas importações entre contas. | [Ajuda][s16] |
| 29 | Adicionar conteúdo pessoal com Save to Spotify | PC · integração | Ausente | Falta o fluxo de recebimento na biblioteca de áudios privados gerados por agentes compatíveis. | [Ajuda][s17] |

<a id="playlists"></a>

## 3. Playlists, fila e biblioteca

Código consultado em [`bloodify/on.blood`](../app/bloodify/on.blood), [`model/library.blood`](../app/bloodify/model/library.blood), [`model/queue.blood`](../app/bloodify/model/queue.blood), [`model/shelf.blood`](../app/bloodify/model/shelf.blood), [`bloodify/state.blood`](../app/bloodify/state.blood), [`draw/sidebar.blood`](../app/bloodify/draw/sidebar.blood).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 30 | Ver as últimas 50 músicas da conta na fila | PC | Parcial | Em `Q` → **Recently played** ficam as últimas 50 reproduções confirmadas pelo Bloodify neste aparelho. Falta incorporar as reproduções dos outros aparelhos. | [Ajuda][s18] |
| 31 | Histórico filtrável do que foi ouvido ou salvo | Móvel | Ausente | O histórico local da fila ainda não tem filtros por data, tipo de conteúdo ou itens salvos. | [Ajuda][s18] |
| 32 | Seleção e gestão de várias faixas na fila | Premium · implantação | Parcial | Há seleção em listas e ações por entrada na fila. Falta o fluxo coletivo no painel da fila. | [Anúncio][s19] |
| 33 | Sortear de novo a ordem da fila com um toque | Móvel · Premium | Parcial | A alternância entre modos de reprodução não inclui o botão dedicado a um novo sorteio. | [Anúncio][s19] |
| 34 | Criar pastas de playlists e subpastas | PC | Parcial | O navegador mostra pastas existentes e permite reorganização, mas não oferece criação de pastas no menu. | [Ajuda][s20] |
| 35 | Renomear ou excluir pastas pelo menu | PC | Parcial | A biblioteca pode abrir pastas já existentes. Falta a ação de exclusão de pasta nessa interface. | [Comunidade][s21] |
| 36 | Mostrar apenas o conteúdo de uma pasta na biblioteca | PC · conforme versão | Parcial | O clique abre ou fecha a pasta na árvore. Falta uma visualização que isole a pasta escolhida. | [Comunidade][s139] |
| 37 | Pesquisar a pasta de destino ao mover uma playlist | PC · conforme versão | Parcial | O app permite arrastar itens da biblioteca. Falta o menu de pastas com busca por nome. | [Comunidade][s139] |
| 38 | Ver quando cada item foi salvo e ouvido pela última vez na biblioteca expandida | PC · conforme versão | Parcial | Há ordenação por recentes e por adição. Faltam as duas colunas de datas na lista expandida. | [Comunidade][s139] |
| 39 | Filtrar os downloads por tipo de conteúdo na biblioteca | PC · conforme versão | Ausente | Os filtros de tipo e autoria existem. Falta o filtro de itens baixados do catálogo. | [Comunidade][s139] |
| 40 | Ler notas da curadoria e ver o perfil de quem editou a lista | Regional · gradual | Ausente | As prateleiras exibem descrições. Não há comentários editoriais por item nem ficha do curador. | [Anúncio][s22] |
| 41 | Escrever notas por faixa, episódio ou livro de uma playlist | Móvel · gradual | Ausente | A descrição da playlist vale para a lista toda. Não há anotações individuais dos colaboradores. | [Anúncio][s22] |
| 42 | Filtrar Curtidas por gênero ou clima e criar uma playlist desse recorte | Móvel · regional | Parcial | Há pesquisa e ordenação de músicas curtidas. Faltam esses filtros personalizados e a criação a partir deles. | [Anúncio][s23] |
| 43 | Adicionar uma playlist inteira a outra pelo menu da lista | PC | Parcial | É possível selecionar faixas e adicioná-las. Falta a ação direta sobre a playlist de origem. | [Ajuda][s24] |
| 44 | Definir imagem personalizada da playlist | PC | Parcial | O editor muda nome e descrição. Faltam a seleção e o envio de uma imagem própria. | [Ajuda][s25] |
| 45 | Montar uma capa com texto, cores, efeitos e adesivos | Móvel | Ausente | O mosaico automático do Bloodify não tem editor gráfico. | [Anúncio][s26] |
| 46 | Alternar entre pública e particular | PC | Ausente | A interface não apresenta esse controle de acesso para uma playlist existente. | [Ajuda][s27] |
| 47 | Escolher quais playlists aparecem no perfil | PC | Ausente | Faltam comandos para publicar no perfil e remover dele. | [Ajuda][s28] |
| 48 | Definir a publicação padrão de novas playlists | PC | Ausente | A preferência global de perfil não está nas configurações. | [Ajuda][s27] |
| 49 | Convidar colaboradores por link temporário | PC | Ausente | O menu copia o link comum da playlist. Não há convite de edição. | [Ajuda][s29] |
| 50 | Ver, remover e gerenciar colaboradores | PC | Parcial | Pode editar uma lista onde a conta já tenha permissão. Falta administrar participantes e funções. | [Ajuda][s29] |
| 51 | Conceder e revogar acesso de leitura a playlists particulares | PC | Ausente | Faltam link de visualização com validade, lista de convidados e gestão de acesso. | [Ajuda][s27] |
| 52 | Consultar alterações e restaurar versões da playlist | Móvel | Parcial | Desfazer e refazer edições locais é possível. Não há histórico de versões dos últimos 30 dias no serviço. | [Ajuda][s24] |
| 53 | Importar playlists de outro serviço pela integração Tune My Music | Móvel | Ausente | Ler uma pasta local não transfere uma biblioteca de outro serviço. | [Ajuda][s30] |
| 54 | Mixar playlists e alternar entre versão mixada e comum | PC · Premium | Ausente | Falta o modo de reprodução de transições salvas em uma playlist, inclusive colaborativa. | [Ajuda][s31] |
| 55 | Ver BPM e tonalidade para organizar um mix | PC · Premium | Ausente | A lista de faixas não exibe essas informações musicais. | [Ajuda][s31] |
| 56 | Editar a passagem entre músicas | PC · Premium | Ausente | Não há editor de curvas de volume, equalização e efeitos por transição. O equalizador geral já existe. | [Ajuda][s31] |
| 57 | Reordenar automaticamente por BPM e tom com Smart Reorder | Premium | Ausente | A ordenação convencional não tenta combinar batidas e tonalidades consecutivas. | [Anúncio][s32] |

<a id="discover"></a>

## 4. Descoberta, personalização e busca

Código consultado em [`bloodify/spotify.blood`](../app/bloodify/spotify.blood), [`draw/home.blood`](../app/bloodify/draw/home.blood), [`bloodify/on.blood`](../app/bloodify/on.blood), [`bloodify/hear.blood`](../app/bloodify/hear.blood), [`model/songs.blood`](../app/bloodify/model/songs.blood), [`librespot/search.blood`](../librespot/search.blood).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 58 | Usar o DJ com músicas e comentários personalizados | Premium · mercados atendidos | Ausente | O rádio por faixa, artista ou playlist não tem apresentação por voz nem botão do DJ. | [Ajuda][s33] |
| 59 | Pedir ao DJ música por texto, voz ou sugestões | Premium · conforme dispositivo | Ausente | A busca é por conteúdo. Não há conversa com o DJ nem troca de clima por pedido. | [Ajuda][s33] |
| 60 | Escolher voz, idioma e comentários do DJ | Móvel · Premium | Ausente | Não há preferências do apresentador virtual. | [Ajuda][s33] |
| 61 | Conversar com o Talk to Spotify para escolher o que ouvir e consultar o histórico | Móvel · Premium · 18+ · beta regional | Ausente | Não há conversa integrada por texto ou voz no Início e em Tocando agora para refinar a escolha ou perguntar quando ouviu uma faixa pela primeira vez. | [Anúncio][s117] |
| 62 | Gerar uma playlist a partir de um pedido em linguagem natural | Premium · beta regional | Ausente | O editor comum permite selecionar músicas. Falta descrever a programação desejada em texto. | [Anúncio][s34] |
| 63 | Refinar o pedido e programar atualizações da playlist gerada | Premium · beta regional | Ausente | Sem controles de instruções, justificativas e renovação periódica da seleção. | [Anúncio][s34] |
| 64 | Consultar e editar o Taste Profile por escrito | Premium · beta regional | Ausente | Não há resumo interpretado dos gostos nem campo para orientar as recomendações da página inicial. | [Anúncio][s35] |
| 65 | Excluir ou reincluir faixa ou playlist no perfil musical | PC | Ausente | Salvar e retirar da biblioteca não controla o peso nos resumos e recomendações. | [Ajuda][s36] |
| 66 | Excluir música infantil e familiar do perfil musical | Conforme disponibilidade | Ausente | Não há chave para impedir que essa categoria influencie sugestões e a Retrospectiva. | [Ajuda][s37] |
| 67 | Remover itens do topo do Início e de Recentes | Móvel · gradual | Parcial | O app apresenta prateleiras recebidas do serviço, sem a remoção pessoal por seção. | [Anúncio][s38] |
| 68 | Marcar desinteresse em recomendações do Início | Móvel · gradual | Ausente | Não há ação de feedback negativo nos cartões. | [Anúncio][s38] |
| 69 | Suspender uma faixa das sugestões por 30 dias | Premium · gradual | Ausente | Falta a opção temporária de pausa nas recomendações. | [Anúncio][s23] |
| 70 | Bloquear a reprodução de um artista pelo perfil | Móvel | Ausente | Falta a preferência que impede a reprodução de faixas desse artista. | [Comunidade][s39] |
| 71 | Ajustar a sessão do Radar de Novidades | PC · gradual | Parcial | A playlist pode aparecer como lista comum. Não há botões próprios para explorar gêneros, novos artistas ou escolhas dos editores. | [Anúncio][s40] |
| 72 | Ajustar as Descobertas da Semana por gênero | Móvel · Premium | Parcial | A playlist pode chegar pela conta. Faltam as sugestões de gêneros que atualizam as recomendações na hora. | [Anúncio][s128] |
| 73 | Conferir a hora da próxima atualização da daylist e gerar cartões do dia | Conforme mercado | Parcial | O nome daylist é reconhecido pela busca. A lista pode aparecer com suas faixas, sem o horário da próxima renovação nem os cartões personalizados. | [Anúncio][s118] |
| 74 | Assistir às recomendações em vídeo da equipe da New Music Friday | Móvel · EUA | Ausente | A playlist pode ser aberta para ouvir as faixas. Não há os vídeos intercalados com comentários sobre os lançamentos. | [Anúncio][s119] |
| 75 | Explorar prévias de áudio nos feeds do Início | Conforme conteúdo | Parcial | O Início tem seções de recomendações. Não há uma sequência de trechos para experimentar músicas, programas ou livros antes de abrir o item. | [Anúncio][s129] |
| 76 | Busca de perfis de usuários | PC | Parcial | A busca tem resultados de música e catálogos. Falta uma página navegável de perfil de ouvinte. | [Ajuda][s41] |
| 77 | Identificar o resultado encontrado pela letra | PC | Parcial | Pode encaminhar texto ao serviço, mas não exibe o rótulo que indica uma correspondência na letra. | [Ajuda][s41] |
| 78 | Sugestões de termos de pesquisa do serviço | Conforme o dispositivo | Parcial | Há histórico próprio e resultados enquanto se digita. Falta uma lista de preenchimento de consultas com base nos termos populares do Spotify. | [Ajuda][s42] |
| 79 | Criar e convidar pessoas para um Match | PC | Parcial | Uma seleção pronta pode aparecer como playlist. Faltam criação, participantes e convite para combinar preferências. | [Ajuda][s43] |
| 80 | Ver a afinidade e compartilhar a história do Match | Móvel | Ausente | Não há cartões de compatibilidade ou histórico dessa combinação de gostos. | [Anúncio][s44] |
| 81 | Identificar quem inspirou cada faixa em listas sociais | Conforme o dispositivo | Parcial | O Jam pode identificar quem adicionou faixas. Faltam indicadores de afinidade em Match e Mix dos amigos. | [Ajuda][s43] |
| 82 | Abrir a área de paradas musicais pelo teclado | PC | Parcial | Dá para buscar e ouvir playlists de rankings. Falta o acesso direto à área de paradas pelo atalho Alt + Shift + C. | [Ajuda][s111] [Paradas][s112] |

<a id="show"></a>

## 5. Letras, vídeo, informações da faixa e artistas

Código consultado em [`bloodify/state.blood`](../app/bloodify/state.blood), [`model/songs.blood`](../app/bloodify/model/songs.blood), [`bloodify/screen.blood`](../app/bloodify/screen.blood), [`draw/bar.blood`](../app/bloodify/draw/bar.blood), [`bloodify/workers.blood`](../app/bloodify/workers.blood), [`bloodify/spotify.blood`](../app/bloodify/spotify.blood), [`draw/page.blood`](../app/bloodify/draw/page.blood), [`draw/right.blood`](../app/bloodify/draw/right.blood), [`draw/home.blood`](../app/bloodify/draw/home.blood).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 83 | Miniplayer flutuante e redimensionável | PC · Premium | Ausente | Não há janela compacta independente, sempre visível sobre outros programas, para áudio e vídeo. | [Comunidade][s45] |
| 84 | Escolher a abertura automática de Tocando agora ao dar play | PC · conforme versão | Parcial | O painel pode ser aberto manualmente e sua posição é salva. Falta a preferência que o abre no início da reprodução. | [Comunidade][s140] |
| 85 | Clicar na capa do álbum para ampliá-la no centro da janela | PC · conforme versão | Parcial | Há arte no cabeçalho e no painel lateral. A página do álbum não abre a imagem ampliada ao clicar nela. | [Comunidade][s140] |
| 86 | Escolher se a prévia da letra fica visível | Conforme dispositivo | Parcial | Já mostra a letra no painel, mas não há uma preferência global para a prévia em Tocando agora. | [Ajuda][s46] |
| 87 | Traduzir a letra sob o texto original | Faixas e dispositivos compatíveis | Parcial | O app já sincroniza, permite clicar no verso e lê LRC local. Falta o seletor de tradução. | [Anúncio][s47] |
| 88 | Guardar letras junto aos downloads de música | Premium | Parcial | Arquivos locais podem conter letra. Falta a disponibilidade offline associada às músicas baixadas da conta. | [Anúncio][s47] |
| 89 | Escolher versos e gerar um cartão para compartilhar | Móvel | Ausente | Não há editor de seleção de versos com exportação social. | [Ajuda][s46] |
| 90 | Alternar a faixa para o videoclipe oficial no mesmo trecho | PC · Premium · regional | Ausente | O visualizador desenha imagens reagindo ao som. Falta a reprodução do vídeo oficial com posição sincronizada. | [Ajuda][s48] |
| 91 | Explorar a aba Vídeo do artista, incluindo shows e Clips existentes | Gradual · conforme artista | Ausente | A página do artista mostra discografia e faixas populares. Faltam a galeria de vídeos, apresentações e Clips publicados anteriormente. | [Ajuda][s120] · [Ajuda][s121] |
| 92 | Ver Canvas do artista em loop | Dispositivos compatíveis | Ausente | Os efeitos do Bloodify são locais. Não há reprodução dos vídeos curtos associados à faixa pelo artista. | [Ajuda][s49] |
| 93 | Gerenciar vídeos e Canvas por categoria | Conforme dispositivo | Ausente | Não há preferências de conta para clipes, Canvas e outros vídeos. | [Ajuda][s49] |
| 94 | Ver conexões criativas com SongDNA | Móvel · Premium · beta | Parcial | O painel de créditos já mostra pessoas e funções. Faltam navegação por colaborações, samples, interpolações e versões. | [Anúncio][s50] |
| 95 | Ler cartões Sobre a música com contexto e bastidores | Móvel · Premium · beta regional | Ausente | Os créditos não incluem os cartões narrativos de About the Song para as faixas compatíveis. | [Anúncio][s122] |
| 96 | Ver indicação de uso de IA por função nos créditos | Beta | Parcial | Não há tratamento específico para os indicadores de letra, voz, instrumentação ou produção gerada por IA. | [Ajuda][s51] |
| 97 | Identificar artistas verificados na busca e no perfil | Conforme artista | Ausente | O perfil do artista não mostra o selo de verificação do Spotify. | [Ajuda][s52] |
| 98 | Ver indicação de persona criada por IA | Conforme artista | Ausente | Não há selo específico de identidade visual gerada por IA. | [Ajuda][s53] |
| 99 | Consultar a seção de detalhes da carreira do artista | Beta | Parcial | Há biografia e ouvintes mensais, sem o painel detalhado de atividade e trajetória da plataforma. | [Ajuda][s54] |
| 100 | Ver a Escolha do artista no topo do perfil | Conforme artista | Ausente | Não há o destaque fixado pelo próprio artista para divulgar uma música, playlist, episódio ou evento. | [Ajuda][s123] |
| 101 | Encontrar as playlists publicadas na seção do artista | Conforme artista | Parcial | É possível abrir playlists por busca ou link. A página do artista não reúne a seleção que ele publicou no perfil. | [Ajuda][s124] |
| 102 | Abrir a galeria de fotos na seção Sobre do artista | Conforme artista | Parcial | Há retrato e imagem de capa. Falta a galeria navegável de imagens adicionais. | [Ajuda][s125] |
| 103 | Visitar redes sociais pelos botões do perfil do artista | Conforme artista | Ausente | A biografia vem em texto. A interface não exibe a lista de links sociais da seção Sobre. | [Ajuda][s126] |
| 104 | Acompanhar a contagem regressiva de um lançamento | Conforme lançamento | Ausente | Não há página com contador, prévia da lista de faixas e vídeos curtos do lançamento. | [Anúncio][s55] |
| 105 | Fazer pré-save e receber a inclusão automática no lançamento | Conforme lançamento | Ausente | Salvar um álbum disponível é possível. Não há inscrição prévia com lembrete e inclusão no dia de estreia. | [Anúncio][s55] |

<a id="social"></a>

## 6. Pessoas, mensagens, compartilhamento e Jam

Código consultado em [`bloodify/state.blood`](../app/bloodify/state.blood), [`bloodify/solo.blood`](../app/bloodify/solo.blood), [`draw/solo.blood`](../app/bloodify/draw/solo.blood), [`bloodify/on.blood`](../app/bloodify/on.blood), [`model/songs.blood`](../app/bloodify/model/songs.blood).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 106 | Perfil público do ouvinte | PC | Ausente | Falta abrir o perfil próprio ou de outro usuário com foto, seguidores e playlists publicadas. | [Ajuda][s56] |
| 107 | Editar nome de exibição e foto do próprio perfil | PC | Ausente | A identificação da conta não tem editor de perfil. | [Ajuda][s57] · [Ajuda][s58] |
| 108 | Seguir ou deixar de seguir pessoas | PC | Ausente | Seguir artistas e listas já é possível. Falta o grafo de ouvintes. | [Ajuda][s56] |
| 109 | Ver e remover seguidores, bloquear e desbloquear contas | PC | Ausente | Não há controles de pessoas bloqueadas nem moderação de seguidores. | [Ajuda][s56] |
| 110 | Painel de atividade dos amigos | PC | Ausente | A lateral direita mostra a fila, letras e informações da música. Falta a atividade de outras pessoas. | [Anúncio][s59] |
| 111 | Compartilhar e controlar quem vê a atividade de escuta | PC | Ausente | Não há preferências de transmissão do que se ouve para amigos e contatos. | [Ajuda][s60] |
| 112 | Escolher a visibilidade de listas de pessoas e artistas recentes do perfil | PC | Ausente | Não há configurações sociais de perfil. | [Ajuda][s61] |
| 113 | Iniciar sessão particular | PC | Ausente | O modo convidado é para arquivos locais. Falta uma sessão temporária privada dentro da conta Spotify. | [Ajuda][s62] |
| 114 | Enviar conteúdo, texto e reações pelo Mensagens | Móvel · elegibilidade | Ausente | Copiar um link não abre uma conversa dentro da conta. | [Ajuda][s63] |
| 115 | Criar e administrar conversas em grupo | Móvel · elegibilidade | Ausente | Sem lista de membros, eventos ou gestão de grupos. | [Ajuda][s63] |
| 116 | Aceitar, apagar ou bloquear solicitações de mensagem | Móvel · elegibilidade | Ausente | Não há caixa de entrada nem controles de pedidos recebidos. | [Ajuda][s63] |
| 117 | Pedir para entrar na Jam de um contato por Mensagens | Móvel | Ausente | A entrada por link do Soloist não inclui o fluxo de pedidos pelo chat. | [Anúncio][s64] |
| 118 | Convidar para Jam por código QR ou proximidade | Conforme o dispositivo | Parcial | O Soloist pode iniciar, receber e copiar links de Jam. Faltam código na tela, leitura móvel e pareamento por proximidade. | [Ajuda][s65] · [Anúncio][s66] |
| 119 | Remover participantes de uma Jam | PC · anfitrião | Parcial | Há participantes e atribuição das faixas, sem controles equivalentes de remoção individual ou coletiva. | [Ajuda][s65] |
| 120 | Gerenciar as permissões da Jam | Conforme dispositivo · anfitrião | Parcial | Faltam ajustes de quem pode controlar o volume e a reprodução em equipamentos compatíveis. | [Ajuda][s65] |
| 121 | Mudar o alto-falante da Jam e escolher a forma de escuta | Conforme dispositivo | Parcial | A integração da sessão não traz a seleção completa de saídas e modos do Connect. | [Ajuda][s65] |
| 122 | Jam no carro com tela de convidados | Android Auto e CarPlay | Ausente | Não há interface de painel automotivo. | [Ajuda][s65] |
| 123 | Copiar código de incorporação para sites | PC | Parcial | O menu de compartilhamento copia links, sem gerar um player incorporável. | [Ajuda][s67] |
| 124 | Mostrar ou ler um código do Spotify | Móvel | Ausente | Não há cartão com o código nem leitor por câmera. | [Anúncio][s68] |
| 125 | Compartilhar direto com redes sociais e mensageiros | Móvel | Parcial | O link pode ser colado à mão. Faltam as integrações e os cartões do menu móvel. | [Ajuda][s67] |
| 126 | Copiar o URI do Spotify ao compartilhar com Alt | Windows | Parcial | O menu copia o endereço web da faixa ou da lista. Falta a alternativa no formato spotify:track:… ao segurar Alt. | [Ajuda][s67] |
| 127 | Ouvir em grupo pelo SharePlay | Apple · Premium | Ausente | Não há sessão vinculada ao FaceTime. | [Ajuda][s69] |
| 128 | Festas virtuais com artistas | Premium · elegibilidade regional | Ausente | Não há inscrição e experiência de evento virtual com o artista no player. | [Ajuda][s70] |

<a id="spoken"></a>

## 7. Podcasts, audiolivros e aulas

Código consultado em [`bloodify/spotify.blood`](../app/bloodify/spotify.blood), [`model/songs.blood`](../app/bloodify/model/songs.blood), [`bloodify/player.blood`](../app/bloodify/player.blood), [`draw/bar.blood`](../app/bloodify/draw/bar.blood), [`bloodify/on.blood`](../app/bloodify/on.blood), [`files/folder.blood`](../sound/files/folder.blood).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 129 | Página de programa com destaques e recomendações próprias | PC e móvel | Parcial | Há leitura de programas e episódios como listas. Faltam as seções e recomendações específicas do programa. | [Ajuda][s71] |
| 130 | Ver Clips de episódios nos destaques e na página do programa | Móvel · conforme programa | Ausente | Não há navegação pelos trechos em vídeo ou conteúdo extra que o criador associou a cada episódio. | [Ajuda][s127] |
| 131 | Feed consolidado de podcasts seguidos | Móvel | Ausente | Falta o fluxo dedicado com novos episódios das assinaturas em ordem de lançamento. | [Anúncio][s72] |
| 132 | Salvar episódios em Seus episódios | PC | Parcial | Seguir um programa ou abrir um episódio não oferece o botão e a coleção próprios de episódios salvos. | [Ajuda][s71] |
| 133 | Assistir a podcasts em vídeo | PC | Ausente | Não há reprodutor audiovisual de episódios nem troca entre vídeo e áudio. | [Ajuda][s71] |
| 134 | Escolher só o áudio de podcasts em vídeo ao tocar ou baixar | Móvel | Ausente | Não há opções independentes para economizar dados durante a transmissão e o download de podcasts em vídeo. | [Ajuda][s15] |
| 135 | Controlar velocidade de fala | PC | Ausente | Falta o seletor de velocidade para podcasts e programas. | [Ajuda][s71] |
| 136 | Voltar ou avançar 15 segundos pelo controle de episódios | PC e móvel | Parcial | As setas mudam a posição de cinco em cinco segundos. Faltam botões de 15 segundos para acompanhar uma conversa. | [Ajuda][s71] |
| 137 | Navegar pelos capítulos de um episódio | Programas compatíveis | Ausente | A barra permite buscar por tempo. Faltam índice, títulos e saltos de capítulo. | [Anúncio][s73] |
| 138 | Salvar capítulos de podcasts em playlists | Programas compatíveis | Ausente | Não há como escolher apenas um capítulo e guardá-lo como um item da playlist. | [Anúncio][s130] |
| 139 | Recortar um trecho de podcast e guardá-lo na biblioteca | Móvel · conforme programa | Ausente | Faltam seleção de início e fim, coleção de trechos do ouvinte e opção de enviar o recorte. | [Anúncio][s130] |
| 140 | Compartilhar um episódio a partir de um instante ou capítulo | Móvel | Parcial | O menu de compartilhamento copia links. Não há escolha de posição inicial ou capítulo para quem vai ouvir. | [Anúncio][s130] |
| 141 | Ler transcrições sincronizadas de podcasts | Programas compatíveis | Ausente | O leitor de letras não tem suporte específico a transcrições de episódios. | [Anúncio][s73] |
| 142 | Comentar, responder e reagir em episódios | Móvel · conforme programa | Ausente | Não há conversa pública do episódio nem moderação dessas interações. | [Anúncio][s74] |
| 143 | Votar em enquetes de podcasts | Móvel · conforme programa | Ausente | Não há perguntas interativas ou visualização dos resultados. | [Anúncio][s75] |
| 144 | Avaliar programas com estrelas | Móvel | Ausente | A ficha do programa não tem envio de classificação. | [Anúncio][s76] |
| 145 | Assinar programas pagos e acessar vantagens de membro | Conforme programa e região | Ausente | Não há fluxo de assinatura de podcast, desbloqueio ou selo de assinante. | [Ajuda][s77] |
| 146 | Explorar audiolivros por título, autor e categoria | Regional | Ausente | Não há catálogo dedicado com sinopse, narração, avaliação e duração do livro. | [Ajuda][s78] |
| 147 | Salvar, ouvir capítulos e avaliar audiolivros | Regional | Ausente | O suporte a arquivos M4B locais não inclui uma estante de audiolivros do Spotify. | [Ajuda][s78] |
| 148 | Desbloquear títulos e baixar livros inteiros | Regional · compra pela web | Ausente | Não há acesso pelo catálogo a livros adquiridos, nem download offline de um título. | [Ajuda][s78] |
| 149 | Controlar saldo de horas e acesso do plano | Premium · regional | Ausente | Não há indicador de horas de audiolivro, acompanhamento de limite ou acesso ao gerenciamento da franquia. | [Ajuda][s79] |
| 150 | Trocar de página impressa ou digital para o áudio e voltar com Page Match | Móvel · regional | Ausente | Sem escaneamento de páginas e correspondência com a posição na narração. | [Anúncio][s80] |
| 151 | Retomar um livro com um resumo da história até aquele ponto | Beta · títulos compatíveis | Ausente | Não há recapitulação ajustada ao progresso da leitura. | [Anúncio][s81] |
| 152 | Descobrir e acompanhar aulas de fitness | PC · Premium · regional | Ausente | Faltam catálogo, filtros, informações de equipamentos e reprodução de aulas em vídeo. | [Ajuda][s82] |
| 153 | Navegar pelas paradas de podcasts | Conforme região | Ausente | Sem a página que reúne os rankings de programas por categoria e mercado. | [Ajuda][s113] |

<a id="extra"></a>

## 8. Estatísticas, shows e produtos

Código consultado em [`bloodify/state.blood`](../app/bloodify/state.blood), [`draw/home.blood`](../app/bloodify/draw/home.blood), [`bloodify/spotify.blood`](../app/bloodify/spotify.blood), [`model/songs.blood`](../app/bloodify/model/songs.blood).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 154 | Estatísticas semanais de escuta com compartilhamento | Móvel · elegibilidade | Ausente | Falta o painel semanal de músicas, artistas e destaques pessoais. | [Anúncio][s83] |
| 155 | Sua Máquina do Tempo e estatísticas mensais | Móvel · Premium | Ausente | Sem painéis de tempo ouvido, comparações, favoritos e hábitos. | [Ajuda][s84] |
| 156 | Retrospectiva anual interativa | Sazonal · elegibilidade | Parcial | A playlist anual pode aparecer como lista comum. Faltam histórias, métricas, cartões e compartilhamento do Wrapped. | [Ajuda][s85] |
| 157 | Criar ou entrar em uma Festinha da Retrospectiva | Sazonal · elegibilidade | Ausente | A experiência social do Wrapped não está incluída no Jam. | [Ajuda][s85] |
| 158 | Suas atualizações | Móvel | Ausente | Faltam caixa de notificações de novos seguidores, respostas a comentários e eventos próximos e indicador de novidades. | [Ajuda][s86] |
| 159 | Feed de shows próximos | Conforme região | Ausente | Faltam descoberta de eventos por localização, datas ou gênero e detalhes do show. | [Ajuda][s87] |
| 160 | Salvar shows e procurar ingressos por artista ou playlist | Conforme região | Parcial | Listas como Concertos perto de você podem aparecer como áudio. Faltam os botões de evento, lembretes e links de bilheteria. | [Ajuda][s88] |
| 161 | Ofertas Reserved, cartões e repertório da turnê | Convite · região e artista | Ausente | Não há página para convites especiais de ingressos, cartões de presença e repertórios de shows integrados à oferta. | [Anúncio][s89] |
| 162 | Loja de produtos oficiais | Móvel · região e artista | Ausente | Falta navegar em produtos de artistas e prosseguir para a loja do vendedor. | [Anúncio][s90] |

<a id="settings"></a>

## 9. Configurações, acessibilidade e controles de conta

Código consultado em [`draw/home.blood`](../app/bloodify/draw/home.blood), [`bloodify/main.blood`](../app/bloodify/main.blood), [`win/bloodify.c`](../app/bloodify/win/bloodify.c), [`draw/window.blood`](../app/bloodify/draw/window.blood), [`bloodify/store.blood`](../app/bloodify/store.blood), [`bloodify/state.blood`](../app/bloodify/state.blood).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 163 | Escolher o idioma da interface | PC | Ausente | Há documentação em português. A interface do app não tem seletor de idioma. | [Ajuda][s91] |
| 164 | Ativar áudio mono | Móvel | Ausente | O motor já lê arquivos mono. Falta uma preferência de acessibilidade que some os canais da saída estéreo. | [Ajuda][s92] |
| 165 | Filtrar conteúdo explícito na própria conta | PC | Parcial | A faixa tem informação de conteúdo explícito. Falta a preferência para desabilitar e pular essas faixas. | [Ajuda][s93] |
| 166 | Gerenciar contas monitoradas e restrições de conteúdo | Conforme plano e região | Ausente | Sem painel para responsáveis, perfis supervisionados e regras por ouvinte para artistas, músicas e vídeos. | [Ajuda][s94] |
| 167 | Controlar as notificações da conta por categoria | Conta e móvel | Ausente | O app apresenta avisos próprios. Falta ajustar notificações push e e-mail sobre novidades, eventos e atividade. | [Ajuda][s95] |
| 168 | Denunciar conteúdo ou problemas de identificação | Conta e web | Ausente | O menu de conteúdo não oferece o fluxo de denúncia do Spotify. | [Ajuda][s96] |
| 169 | Instalar uma atualização de dentro do aplicativo | PC | Ausente | A distribuição do fork usa pacotes de versão. Não há aviso de atualização com reinício integrado. | [Ajuda][s97] |
| 170 | Escolher se abre com o Windows, inclusive minimizado | Windows · versão do cliente | Ausente | Não há opção de inicialização automática nas configurações do Bloodify. | [Comunidade][s98] |
| 171 | Fechar para a bandeja no Windows | Windows · versão do cliente | Parcial | O fork tem suporte à bandeja no Linux. No Windows, há controles na barra de tarefas e o X encerra o programa. | [Comunidade][s99] |
| 172 | Ocultar ou mostrar o botão Criar na navegação móvel | Móvel | Ausente | A edição para desktop não tem essa barra móvel configurável. | [Ajuda][s100] |
| 173 | Ir direto a uma categoria da biblioteca e a seções de descoberta pelo teclado | PC | Parcial | Os atalhos vão ao Início, Busca, Curtidas e arquivos locais. Faltam os atalhos para álbuns, podcasts, artistas, Feito para você e lançamentos. | [Ajuda][s111] |
| 174 | Abrir o menu de contexto pelo teclado | PC | Parcial | Há menus acessíveis com o mouse. No Windows, falta um atalho como Alt + J para abrir o menu do item em foco. | [Ajuda][s111] |
| 175 | Curtir ou deixar de curtir a faixa atual com um único atalho | Windows | Parcial | Dá para usar o coração ou a paleta de comandos. Falta uma combinação direta como Alt + Shift + B no cliente para Windows. | [Ajuda][s111] |
| 176 | Ligar ou desligar a aceleração de hardware | PC | Ausente | A interface usa a GPU sem expor o controle de aceleração ao usuário. | [Comunidade][s114] |
| 177 | Configurar o proxy do cliente | Windows · versão do cliente | Ausente | Não há seletor de tipo de proxy na tela de login ou nos ajustes do aplicativo. | [Comunidade][s115] |
| 178 | Controlar o painel de mídia das teclas multimídia | Windows · versão do cliente | Parcial | O app envia a faixa e os controles ao painel do Windows. Falta a opção interna de ocultar essa integração onde o Spotify a oferece. | [Comunidade][s116] |

<a id="other"></a>

## 10. Outros aplicativos e dispositivos

Código consultado em [`README.pt-BR.md`](../README.pt-BR.md), [`workspace.blood`](../workspace.blood), [`bloodify/state.blood`](../app/bloodify/state.blood), [`win/bloodify.c`](../app/bloodify/win/bloodify.c).

| Nº | Ação no Spotify | Disponibilidade | No Bloodify | Diferença observada | Fonte |
|---:|---|---|---|---|---|
| 179 | Aplicativos para celular e tablet | iOS e Android | Ausente | O fork é um cliente para computadores, sem versões móveis de reprodução ou controles de tela bloqueada. | [Ajuda][s101] |
| 180 | Ouvir e controlar por relógio | Wear OS e Apple Watch | Ausente | Não há cliente de relógio para controlar e ouvir músicas ou podcasts do fork. | [Ajuda][s102] · [Ajuda][s103] |
| 181 | Aplicativo de TV e navegação por controle remoto | TV | Ausente | Não há versão de televisão nem vinculação a uma tela pela interface de TV. | [Ajuda][s104] |
| 182 | Reprodução integrada ao console durante jogos | Console | Ausente | Não há aplicativo integrado ao console ou controle da música no menu de jogos. | [Ajuda][s105] |
| 183 | Controles de carro e reprodução offline no painel | CarPlay e Android Auto | Ausente | Não existe cliente veicular vinculado ao player do fork. | [Ajuda][s138] · [Backup][s14] |
| 184 | Pedidos por voz a assistentes do ecossistema | Apple e Alexa | Ausente | Os atalhos multimídia do Windows não incluem catálogo por voz na Siri ou skill de Alexa própria. | [Ajuda][s106] · [Ajuda][s107] |
| 185 | Escuta conjunta e atividade integrada ao Discord | Integração externa | Parcial | A conexão da conta pode existir fora do app. Não há uma interface própria para ouvir junto pelo Discord. | [Ajuda][s108] |
| 186 | Salvar descobertas do TikTok na conta | Móvel · integração | Parcial | Faixas já salvas podem chegar pela biblioteca. Não há o fluxo de vinculação e descoberta entre os aplicativos. | [Ajuda][s109] |
| 187 | Descoberta e criação por conversa com o Spotify no ChatGPT | Integração externa · região | Parcial | Uma playlist salva na conta pode reaparecer. Essa experiência é do serviço conectado e não uma tela do player. | [Anúncio][s110] |
| 188 | Controlar música e podcasts pelo widget da Xbox Game Bar | Windows · edição da Microsoft Store | Ausente | Os atalhos do sistema permitem trocar de música. O fork não instala um painel na Game Bar para usar durante uma partida. | [Comunidade][s131] |
| 189 | Iniciar música junto com uma sessão de foco do Relógio | Windows 11 · integração externa | Parcial | A vinculação da conta fica no Relógio do Windows. O Bloodify não oferece um destino integrado ao início da sessão de foco. | [Microsoft][s132] |
| 190 | Usar e redimensionar o widget da tela inicial do Android | Móvel · Android | Ausente | Não há um widget de tela inicial fornecido pelo fork. | [Ajuda][s133] |
| 191 | Abrir o player pelo widget da tela de bloqueio do iPhone | Móvel · iPhone | Ausente | Falta o atalho instalável na tela de bloqueio do iOS. | [Ajuda][s134] |
| 192 | Usar o Web player sem instalar o aplicativo | Navegadores compatíveis | Ausente | O cliente do fork precisa de um aplicativo de computador. Não há uma versão de reprodução para navegador. | [Ajuda][s135] |
| 193 | Retomar a música ou pedir recomendações com Spotify Tap | Fones e dispositivos compatíveis | Parcial | Os comandos de mídia podem retomar uma sessão aberta. Não encontrei a integração que inicia uma sessão ou pede outra sugestão com um toque. | [Anúncio][s136] |
| 194 | Enviar áudio para uma caixa por Chromecast Audio ou AirPlay | Aparelhos compatíveis | Parcial | O player usa a saída de áudio do sistema. Não há seletor próprio para iniciar uma transmissão por esses protocolos. | [Ajuda][s137] |
| 195 | Mixar o catálogo e as playlists em softwares e equipamentos de DJ | Integração externa · Premium | Ausente | A conexão com o Spotify ocorre em programas como rekordbox, Serato e djay, que também aceitam controladores compatíveis. O fork não fornece essa conexão. | [Programas][s141] e [equipamentos][s142] |
| 196 | Criar um resumo de notícias ou podcast pessoal por conversa no Studio | Aplicativo separado · prévia · 18+ | Ausente | A prévia do Studio by Spotify Labs gera áudio personalizado e pode salvá-lo na biblioteca. A criação por conversa não está no Bloodify. | [Anúncio][s143] |

---

[s1]: https://newsroom.spotify.com/2025-09-15/free-experience-updates-features-tips/
[s2]: https://support.spotify.com/br-pt/article/audio-quality/
[s3]: https://newsroom.spotify.com/2025-09-10/lossless-listening-arrives-on-spotify-premium-with-a-richer-more-detailed-listening-experience/
[s4]: https://support.spotify.com/uk/article/exclusive-mode/
[s5]: https://support.spotify.com/br-pt/article/volume-normalization/
[s6]: https://support.spotify.com/br-pt/article/tracks-transitions/
[s7]: https://support.spotify.com/br-pt/article/autoplay/
[s8]: https://support.spotify.com/br-pt/article/shuffle-play/
[s9]: https://support.spotify.com/br-pt/article/hide-unhide-songs/
[s10]: https://newsroom.spotify.com/2022-08-02/how-to-make-spotifys-sleep-timer-part-of-any-bedtime-routine/
[s11]: https://support.spotify.com/br-pt/article/spotify-connect/
[s12]: https://support.spotify.com/br-pt/article/listen-offline/
[s13]: https://support.spotify.com/br-pt/article/storage-information/
[s14]: https://support.spotify.com/br-pt/article/offline-backup/
[s15]: https://support.spotify.com/br-pt/article/internet-and-data-usage/
[s16]: https://support.spotify.com/br-pt/article/importing-local-files/
[s17]: https://support.spotify.com/br-pt/article/save-to-spotify/
[s18]: https://support.spotify.com/br-pt/article/recent-activity/
[s19]: https://newsroom.spotify.com/2026-05-28/playlist-folders-mobile-queue-controls-updates/
[s20]: https://support.spotify.com/br-pt/article/playlist-folders/
[s21]: https://community.spotify.com/forum/en/discussion/comment/6988380
[s22]: https://newsroom.spotify.com/2026-08-17/playlist-notes-editors-listeners/
[s23]: https://newsroom.spotify.com/2025-09-05/new-user-controls-personalize-listening/
[s24]: https://support.spotify.com/br-pt/article/save-recover-playlists/
[s25]: https://support.spotify.com/br-pt/article/add-playlist-cover/
[s26]: https://newsroom.spotify.com/2024-10-22/create-cover-art-playlists-custom-beta/
[s27]: https://support.spotify.com/br-pt/article/playlist-privacy-and-access/
[s28]: https://support.spotify.com/br-pt/article/playlist-publishing/
[s29]: https://support.spotify.com/br-pt/article/collaborative-playlists/
[s30]: https://support.spotify.com/br-pt/article/importing-your-playlists-to-spotify/
[s31]: https://support.spotify.com/br-pt/article/mixed-playlists/
[s32]: https://newsroom.spotify.com/2026-02-25/smart-reorder-playlist-mixing/
[s33]: https://support.spotify.com/br-pt/article/dj/
[s34]: https://newsroom.spotify.com/2026-01-28/music-discovery-features/
[s35]: https://newsroom.spotify.com/2026-09-23/taste-profile-shape-home-feed/
[s36]: https://support.spotify.com/br-pt/article/exclude-playlists-or-tracks-from-your-taste-profile/
[s37]: https://support.spotify.com/br-pt/article/kids-and-family-music/
[s38]: https://newsroom.spotify.com/2026-11-12/home-feed-updates/
[s39]: https://community.spotify.com/forum/en/discussion/5810059/would-like-to-be-able-to-block-artists
[s40]: https://newsroom.spotify.com/2026-07-10/discovery-playlists-release-radar-control-updates/
[s41]: https://support.spotify.com/br-pt/article/search/
[s42]: https://support.spotify.com/br-pt/article/search-autocomplete/
[s43]: https://support.spotify.com/br-pt/article/social-recommendations-in-playlists/
[s44]: https://newsroom.spotify.com/2022-03-30/discover-and-listen-to-music-with-even-more-friends-and-family-plus-some-of-your-favorite-artists-with-spotifys-newest-blend-update/
[s45]: https://community.spotify.com/t5/Community-Blog/Introducing-the-Spotify-Miniplayer-to-Spotify-Desktop/ba-p/5956132
[s46]: https://support.spotify.com/br-pt/article/lyrics/
[s47]: https://newsroom.spotify.com/2026-02-04/lyric-translations-offline-previews/
[s48]: https://support.spotify.com/br-pt/article/music-videos/
[s49]: https://support.spotify.com/br-pt/article/video-settings/
[s50]: https://newsroom.spotify.com/2026-03-24/songdna-announcement-beta/
[s51]: https://support.spotify.com/br-pt/article/ai-credits/
[s52]: https://support.spotify.com/br-pt/article/verified-by-spotify/
[s53]: https://support.spotify.com/br-pt/article/ai-persona-badge/
[s54]: https://support.spotify.com/br-pt/article/about-the-artist-details-section/
[s55]: https://newsroom.spotify.com/2024-07-24/countdown-pages-album-presaves/
[s56]: https://support.spotify.com/br-pt/article/follow-friends-manage-followers/
[s57]: https://support.spotify.com/br-pt/article/username-and-display-name/
[s58]: https://support.spotify.com/br-pt/article/profile-picture/
[s59]: https://newsroom.spotify.com/2023-06-20/spotify-desktop-experience-redesign-your-library-now-playing-views-customize/
[s60]: https://support.spotify.com/br-pt/article/listening-activity/
[s61]: https://support.spotify.com/br-pt/article/privacy-and-social-controls/
[s62]: https://support.spotify.com/br-pt/article/private-listening/
[s63]: https://support.spotify.com/br-pt/article/messages/
[s64]: https://newsroom.spotify.com/2026-01-07/listening-activity-request-to-jam-messages-updates/
[s65]: https://support.spotify.com/br-pt/article/jam/
[s66]: https://newsroom.spotify.com/2023-09-26/spotify-jam-personalized-collaborative-listening-session-free-premium-users/
[s67]: https://support.spotify.com/br-pt/article/share-from-spotify/
[s68]: https://newsroom.spotify.com/2025-08-11/how-to-use-create-and-share-spotify-codes/
[s69]: https://support.spotify.com/br-pt/article/spotify-on-shareplay/
[s70]: https://support.spotify.com/br-pt/article/listening-party/
[s71]: https://support.spotify.com/br-pt/article/podcasts-and-shows/
[s72]: https://newsroom.spotify.com/2025-05-28/its-even-easier-to-discover-your-next-favorite-podcast-on-spotify/
[s73]: https://newsroom.spotify.com/2023-09-28/international-podcast-day-transcripts-chapters-show-pages-global/
[s74]: https://newsroom.spotify.com/2024-07-09/podcast-app-comments-update/
[s75]: https://newsroom.spotify.com/2021-09-30/podcasts-get-interactive-with-new-qa-and-polls-features/
[s76]: https://newsroom.spotify.com/2021-12-16/show-your-favorite-podcasters-you-love-them-with-spotifys-new-star-ratings-for-podcasts/
[s77]: https://support.spotify.com/br-pt/article/podcast-memberships/
[s78]: https://support.spotify.com/br-pt/article/audiobooks-unlock/
[s79]: https://support.spotify.com/br-pt/article/audiobooks-premium-plans/
[s80]: https://newsroom.spotify.com/2026-02-05/page-match-how-to/
[s81]: https://newsroom.spotify.com/2025-11-13/audiobook-recaps-beta-test/
[s82]: https://support.spotify.com/br-pt/article/fitness-classes/
[s83]: https://newsroom.spotify.com/2025-11-06/spotify-new-feature-listening-stats/
[s84]: https://support.spotify.com/br-pt/article/your-sound-capsule/
[s85]: https://support.spotify.com/br-pt/article/spotify-wrapped/
[s86]: https://support.spotify.com/br-pt/article/your-updates/
[s87]: https://support.spotify.com/br-pt/article/live-events-feed/
[s88]: https://support.spotify.com/br-pt/article/concerts-near-you/
[s89]: https://newsroom.spotify.com/2026-09-24/reserved-by-spotify-share-cards-setlists/
[s90]: https://newsroom.spotify.com/2023-10-16/shop-find-all-artist-merch-hub-spotify-app-shopify/
[s91]: https://support.spotify.com/br-pt/article/change-language/
[s92]: https://support.spotify.com/br-pt/article/accessibility/
[s93]: https://support.spotify.com/br-pt/article/explicit-content/
[s94]: https://support.spotify.com/br-pt/article/managed-accounts/
[s95]: https://support.spotify.com/br-pt/article/notification-settings/
[s96]: https://support.spotify.com/br-pt/content-policy-reporting/
[s97]: https://support.spotify.com/br-pt/article/updating-spotify/
[s98]: https://community.spotify.com/t5/Desktop-Windows/Spotify-still-opening-on-startup-even-after-all-troubleshooting/m-p/5274239
[s99]: https://community.spotify.com/forum/en/discussion/comment/5391387
[s100]: https://support.spotify.com/br-pt/article/hide-display-create-button/
[s101]: https://support.spotify.com/br-pt/article/supported-devices-for-spotify/
[s102]: https://support.spotify.com/br-pt/article/spotify-on-wear-os/
[s103]: https://support.spotify.com/br-pt/article/spotify-on-apple-watch/
[s104]: https://support.spotify.com/br-pt/article/spotify-on-tv/
[s105]: https://support.spotify.com/br-pt/article/spotify-on-playstation/
[s106]: https://support.spotify.com/br-pt/article/siri-and-spotify/
[s107]: https://support.spotify.com/br-pt/article/spotify-on-alexa-devices/
[s108]: https://support.spotify.com/br-pt/article/discord-and-spotify/
[s109]: https://support.spotify.com/br-pt/article/tiktok-and-spotify/
[s110]: https://newsroom.spotify.com/2025-10-06/spotify-personalized-prompts-chatgpt/
[s111]: https://support.spotify.com/br-pt/article/keyboard-shortcuts/
[s112]: https://support.spotify.com/br-pt/artists/article/understanding-spotify-charts/
[s113]: https://support.spotify.com/br-pt/creators/article/podcast-charts-on-spotify/
[s114]: https://community.spotify.com/forum/en/kb/articles/838-lagging-when-it-is-the-active-window-spotify-on-desktop
[s115]: https://community.spotify.com/forum/en/discussion/comment/7482941
[s116]: https://community.spotify.com/forum/en/discussion/comment/7431989
[s117]: https://newsroom.spotify.com/2026-07-14/talk-to-spotify-announcement-beta/
[s118]: https://newsroom.spotify.com/2024-09-04/daylist-new-languages-expanding-worldwide/
[s119]: https://newsroom.spotify.com/2026-06-12/new-music-friday-playlist-editor-videos/
[s120]: https://support.spotify.com/br-pt/artists/article/uploading-videos/
[s121]: https://support.spotify.com/br-pt/artists/article/clips/
[s122]: https://newsroom.spotify.com/2026-04-20/deeper-music-features-about-the-song-dj-songdna/
[s123]: https://support.spotify.com/br-pt/artists/article/managing-your-artist-pick/
[s124]: https://support.spotify.com/br-pt/artists/article/posting-artist-playlists-to-your-profile/
[s125]: https://support.spotify.com/br-pt/artists/article/managing-your-artist-images-on-spotify/
[s126]: https://support.spotify.com/br-pt/artists/article/adding-social-media-links-to-your-spotify-artist-profile/
[s127]: https://support.spotify.com/br-pt/creators/article/clips/
[s128]: https://newsroom.spotify.com/2025-06-30/discover-weekly-turns-10-celebrating-100-billion-tracks-streamed-and-a-decade-of-personalized-discovery/
[s129]: https://newsroom.spotify.com/2023-03-08/spotify-previews-clips-music-podcasts-audiobooks-home-feed/
[s130]: https://newsroom.spotify.com/2026-05-27/podcast-clips-save-share-moments/
[s131]: https://community.spotify.com/forum/en/kb/articles/949-improvements-to-spotify-xbox-game-bar-for-windows
[s132]: https://support.microsoft.com/pt-br/windows/experience/focus-stay-on-task-without-distractions-in-windows
[s133]: https://support.spotify.com/br-pt/article/spotify-android-widget/
[s134]: https://support.spotify.com/br-pt/article/spotify-iphone-widget/
[s135]: https://support.spotify.com/br-pt/article/web-player-help/
[s136]: https://newsroom.spotify.com/2021-09-28/how-to-get-straight-to-the-music-with-spotify-tap/
[s137]: https://support.spotify.com/br-pt/article/spotify-on-speakers/
[s138]: https://support.spotify.com/br-pt/article/spotify-in-the-car/
[s139]: https://community.spotify.com/forum/en/discussion/5571384/desktop-new-your-library-sidebar
[s140]: https://community.spotify.com/forum/en/discussion/5600889/desktop-new-now-playing-view-sidebar
[s141]: https://newsroom.spotify.com/2025-09-24/dj-software-integration-premium/
[s142]: https://newsroom.spotify.com/2026-12-23/rekordbox-alphatheta-dj-mixing-tools/
[s143]: https://newsroom.spotify.com/2026-05-21/studio-by-spotify-labs-launch/
[s144]: https://community.spotify.com/forum/en/kb/articles/883-spotify-use-of-storage-overview
