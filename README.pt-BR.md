# Bloodify

[English](README.md) · **Português**

Um player de Spotify com **foco no Windows**, que também roda no Mac e no Linux. Ele toca a sua biblioteca do Spotify e as músicas do seu computador, e vira um visualizer em tela cheia. A compilação local para Windows ocupa cerca de 5,1 MiB com as fontes e licenças.

[O que ainda falta em relação ao Spotify](docs/spotify-vs-bloodify.pt-BR.md) · [Primeira música e consumo da 0.3.5](docs/primeira-faixa-windows.pt-BR.md) · [Medições da 0.3.4](docs/desempenho-windows.pt-BR.md)

## Por que este fork

O [awesamarth/bloodify](https://github.com/awesamarth/bloodify) é o original: um app de Mac [pequeno e minimalista de propósito](https://github.com/awesamarth/bloodify/pull/11), que deixa de fora muita coisa que o Spotify tem. Se é isso que você quer, use aquele.

Este fork vai pelo outro caminho:

- **O Windows vem primeiro.** As novidades são feitas e testadas nele. As versões de Mac e Linux saem do mesmo código e também recebem tudo.
- **Ele coloca o que o original deixa de fora**, para chegar mais perto do app do Spotify. Até agora: Jam, a página inicial do próprio Spotify, música que continua quando a lista acaba, músicas recomendadas embaixo das suas playlists, aleatório inteligente e links do Spotify que abrem o app.

Correções que também servem para o original são oferecidas a ele.

![Início](docs/home.jpg)

> **Não oficial.** O Bloodify não é feito pelo Spotify, nem para ele, nem com ele. Ele conversa com o Spotify do jeito que os apps do próprio Spotify conversam, e não por uma interface pública para players. Isso pode violar os termos do Spotify, pode parar de funcionar a qualquer dia, e o que o Spotify faz com uma conta que usa o app é decisão dele. Use por sua conta e risco.

## Baixar

A página da [última versão](https://github.com/iIlusion/bloodify/releases/latest) reúne os pacotes disponíveis e seus checksums. Para tocar músicas do Spotify, você precisa do Spotify Premium. Os arquivos do computador tocam sem conta.

| | Arquivo | Precisa de |
| --- | --- | --- |
| **Windows** | `…-windows-x86_64-setup.exe`, ou o `.zip` | Windows 11, processador com AVX2 |
| **Mac** | `…-arm64.dmg`, ou o `.zip` | Apple silicon (M1 ou mais novo), macOS 15 |
| **Linux** | `…-linux-x86_64.tar.xz` | x86-64, uma distribuição tão nova quanto o Ubuntu 24.04, Wayland ou X11, Vulkan, PipeWire |

Nenhum deles é assinado com um certificado pago, então o Windows e o macOS avisam na primeira vez:

- **Windows:** clique em **Mais informações** e depois em **Executar assim mesmo**. O instalador não precisa de administrador, e tem uma opção para abrir os links do Spotify com o Bloodify.
- **Mac:** abra uma vez e clique em **OK**. Depois vá em **Ajustes do Sistema › Privacidade e Segurança**, desça até Segurança e clique em **Abrir Mesmo Assim**. Depois de uma atualização o macOS pergunta de novo, e uma vez se o Bloodify pode usar a entrada dele nas suas Chaves: escolha **Sempre Permitir**.
- **Linux:** descompacte e rode `bloodify-linux/bloodify`. No Ubuntu 24.04 ele precisa de `sudo apt install libpipewire-0.3-0t64 libsecret-1-0 libcurl4t64 libxcb-randr0 libxkbcommon0 libharfbuzz0b libfontconfig1 mesa-vulkan-drivers`. [Mais sobre o Linux](app/bloodify/linux/README.md) (em inglês), inclusive como pôr no menu.

Ao lado de cada arquivo está o checksum dele, para `shasum -a 256 -c` ou `sha256sum -c`.

Depois clique em **Sign in with Spotify**. O login acontece no seu navegador, na página do próprio Spotify. O app está em inglês.

## Se as músicas do Spotify não tocarem

O Spotify está fechando, conta por conta, o caminho pelo qual o Bloodify pega as músicas. Todo player feito com o librespot tem [o mesmo problema](https://github.com/librespot-org/librespot/issues/1649). Numa conta já atingida, você entra e vê a sua biblioteca, mas as músicas do Spotify não tocam, nem com Premium. Não é banimento, e os apps do Spotify continuam funcionando.

O Bloodify descobre isso no login, avisa e oferece outro caminho: **Settings › Soloist**. As músicas passam a tocar pelo [Spotify Soloist](https://developer.spotify.com/documentation/soloist), um pequeno ajudante do próprio Spotify que roda em segundo plano, e você continua no Bloodify. A configuração é feita uma vez só:

1. Crie uma chave gratuita na [página do Spotify](https://developer.spotify.com/dashboard/soloist) e copie. O Bloodify pega da área de transferência quando você volta, ou você cola.
2. O Bloodify baixa o Soloist do Spotify.
3. Escolha "Bloodify" uma vez na lista de dispositivos do Spotify, no app ou no player web. Depois disso ele pode ficar fechado.
4. No Mac, permita a Gravação de Áudio do Sistema, se quiser os visualizers e o equalizador. Só o Soloist é ouvido, e nada é gravado.

Ele precisa de Premium, usa um pouco mais de memória, e o Spotify também pode recusar algumas contas ali.

## O que ele faz

![Uma playlist](docs/playlist.jpg)

- **Sua biblioteca:** playlists e pastas, Músicas Curtidas, álbuns, artistas e podcasts. Crie, renomeie, reordene e apague playlists; adicione e remova músicas; arraste e solte; desfaça
- **Página inicial como a do Spotify:** as mesmas prateleiras, na mesma ordem, com Feito para você e Mais como
- **Busca** em todas as páginas, com resultados enquanto você digita e filtro por músicas, artistas, álbuns, playlists ou podcasts; busca dentro de uma lista; ordene uma lista pelos títulos das colunas
- **A música continua:** quando a lista acaba, tocam músicas parecidas, escolhidas pelo Spotify. Aparecem músicas recomendadas embaixo das suas playlists, e o aleatório inteligente mistura músicas assim: aperte duas vezes o Shuffle do player. Uma playlist ou álbum também pode ficar sempre no aleatório
- **Jam:** o botão com as duas pessoas começa uma e copia o link, ou entra na de outra pessoa pelo link dela. A fila mostra quem adicionou o quê. Precisa do Soloist
- **Fila e histórico**. Abra a fila com `Q` e escolha **Recently played** para ver as últimas 50 reproduções neste aparelho. Clique numa música para ouvi-la de novo. O histórico fica salvo entre aberturas e é apagado ao sair da conta.
- **Reprodução automática**. Ao escolher uma música pela busca ou pelo histórico, as músicas que você pôs na fila tocam primeiro depois dela. O Bloodify pede ao Spotify sugestões com base na música escolhida. O botão da fila mostra as próximas faixas. Você também pode reordenar a fila, usar o aleatório, repetir ou abrir a rádio da música.
- **Letra** que acompanha a música, quando o Spotify tem; clique numa linha para ir até ela
- **Equalizador de dez bandas** com predefinições
- **Cinco visualizers** que seguem a música, e os seus próprios: cada um é um pequeno arquivo de texto. Eles têm luzes rápidas e piscantes
- **Teclas de mídia**, e o painel do sistema que mostra o que está tocando; no Windows, também botões na prévia da barra de tarefas

Ele não controla outros dispositivos nem toca neles, e não tem download para ouvir offline. As músicas que você ouviu ficam no disco do jeito que o Spotify mandou, no máximo 500 MB, mas tocá-las ainda precisa de conexão.

![O visualizer](docs/visualizer.jpg)

![Letra](docs/lyrics.jpg)

A biblioteca destas imagens é inventada.

## O que muda entre os sistemas

| | Windows | Mac | Linux |
| --- | --- | --- | --- |
| Músicas de pastas | MP3, AAC e ALAC (`.m4a`), FLAC, WAV | MP3, AAC, ALAC, FLAC, WAV, AIFF | MP3, FLAC, WAV |
| Fechar a janela | encerra o Bloodify | a música continua, pela barra de menus | a música continua, onde houver bandeja |
| Links do Spotify no navegador | abrem o Bloodify, se você escolher | não | não |
| Seu login fica | num arquivo cifrado para a sua conta do Windows | nas suas Chaves | no chaveiro do sistema, ou num arquivo que só você pode ler |
| Configurações e biblioteca | `%LOCALAPPDATA%\Bloodify` | `~/Library/Application Support/Bloodify` | `~/.local/share/bloodify` |
| Capas e músicas ouvidas | `%LOCALAPPDATA%\Bloodify\cache` | `~/Library/Caches/Bloodify` | `~/.cache/bloodify` |

A sua senha nunca chega ao app. Não há estatísticas nem rastreadores: o app só fala com os servidores do Spotify. Para remover tudo, saia da conta em Settings e apague o app e essas pastas.

Com o Soloist, o mixer de volume do Windows deixa o ajudante do Bloodify quase no zero: é assim mesmo.

**Quanto cada um foi testado.** O Windows é testado com uma conta real, no Windows 11. As versões de Mac e Linux passam nos testes e abrem nos computadores do GitHub; o que este fork acrescenta ainda não foi usado nelas com uma conta real. Se algo estiver errado, [abra uma issue](https://github.com/iIlusion/bloodify/issues).

## Atalhos

No Mac, ⌘ fica no lugar de Ctrl, e a tela cheia é ⌃ ⌘ F.

| | |
| --- | --- |
| Espaço | tocar e pausar |
| Ctrl ← Ctrl → | música anterior, próxima música |
| ↑ ↓ | de música em música; numa página sem músicas, sobe e desce |
| ← → | volta 5 segundos, avança 5 |
| Ctrl ↑ Ctrl ↓ | aumenta, diminui o volume |
| Ctrl K | todos os comandos e playlists |
| Ctrl L ou / | busca |
| Ctrl F | procurar nesta lista |
| V | visualizer, e voltar |
| L Q E P | letra, fila, equalizador, tocando agora |
| S R M | aleatório (de novo: aleatório inteligente), repetir, mudo |
| A | adicionar a música a uma playlist |
| Ctrl N | nova playlist |
| Ctrl [ Ctrl ] | voltar, avançar; os botões laterais do mouse também |
| Ctrl Z Ctrl Shift Z | desfazer, refazer |
| Ctrl 1 Ctrl 3 Ctrl 4 | Início, Músicas Curtidas, Neste PC |
| Ctrl + Ctrl − Ctrl 0 | maior, menor, tamanho normal |
| F11 | tela cheia |
| ? | todos os atalhos |

## Compilar

Todos precisam do [Blood](https://blood-lang.org) 0.0.26. O GitHub compila e testa cada mudança; [os workflows](.github/workflows) mostram cada passo.

**Windows:** `clang` e `lld-link` do LLVM, e as ferramentas de C++ do Visual Studio.

    powershell -ExecutionPolicy Bypass -File app\bloodify\build.ps1      # cria out\Bloodify\Bloodify.exe
    powershell -ExecutionPolicy Bypass -File app\bloodify\release.ps1    # empacota um zip e um instalador; precisa do NSIS 3

**Mac:** Xcode.

    app/bloodify/build.sh          # cria out/Bloodify.app
    app/bloodify/release.sh        # empacota uma imagem de disco e um zip

**Linux:** as bibliotecas que [a página dele](app/bloodify/linux/README.md) cita.

    app/bloodify/build-linux.sh    # cria out/bloodify-linux

[app/bloodify](app/bloodify/README.md) conta como o app é montado. As partes são pacotes próprios: [librespot](librespot/README.md) (Spotify), [vorbis](vorbis/README.md) (o decodificador), [sound](sound/README.md) (alto-falante, equalizador, arquivos) e [visuals](visuals/README.md). Esses textos estão em inglês.

## Números

No Windows, com um i7-12700H e uma RTX 3060: cerca de 1 % de um núcleo tocando, 5 % com o visualizer em 1904 × 1041, e 92 e 194 MB de memória logo ao abrir. Nove décimos disso sobram do arranque, e metade é do driver de vídeo. Dez segundos depois de abrir, de a música começar e de você ir para outra janela, o Windows recebe de volta o que o Bloodify e o Soloist não usam. O app ocupa 5,6 MB no disco. As medidas do Mac estão no [README em inglês](README.md#numbers).

## Quem fez

- [awesamarth](https://github.com/awesamarth/bloodify): o Bloodify em si, para o Mac
- [tgorganchian](https://github.com/tgorganchian/bloodify): a versão para Windows
- [abran-labs](https://github.com/abran-labs/bloodify) e [Artyomza312](https://github.com/Artyomza312/Linux-bloodify): a versão para Linux
- [iIlusion](https://github.com/iIlusion): este fork

MIT, veja [LICENSE](LICENSE). A parte do Spotify é uma reescrita do [librespot](https://github.com/librespot-org/librespot) e aprendeu com [Spotifast](https://github.com/crmne/spotifast), [Psst](https://github.com/jpochyla/psst) e [SpotifyScraper](https://github.com/AliAkhtari78/SpotifyScraper). O [NOTICE](NOTICE) cita tudo de que ele é feito.

Spotify é uma marca da Spotify AB.
