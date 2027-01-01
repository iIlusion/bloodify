# Primeira faixa e consumo de recursos no Windows

A comparação usa a [versão 0.3.4](https://github.com/iIlusion/bloodify/releases/tag/v0.3.4) como referência. O [relatório dessa versão](desempenho-windows.pt-BR.md) descreve as mudanças anteriores, inclusive o salto direto para a posição salva. O [comparativo de recursos](spotify-vs-bloodify.pt-BR.md) trata das diferenças em relação ao aplicativo oficial.

**Trocar de música durante a abertura ficou mais rápido no teste local.** Com o pedido anterior atrasado em cinco segundos, a mediana entre Avançar e o áudio da nova faixa caiu de **5,250 s para 188 ms**. Apenas a 0.3.4 ultrapassou o limite de três segundos do aviso nas 12 trocas. Quando a demora vinha da própria faixa escolhida, as duas versões ainda dependiam da resposta. Nesse caso, a 0.3.5 gastou cerca de 80% menos ciclos de CPU até o primeiro sinal.

| O que foi medido | 0.3.4 | 0.3.5 |
| --- | ---: | ---: |
| Trocar de faixa com o pedido anterior atrasado em 1,22 s | 1.470,4 ms | 194,5 ms |
| Retomar a mesma faixa em 2:26, com servidor local | 216,6 ms | 213,3 ms |
| Retomar em 2:26 com a faixa inteira em cache | 22,5 ms | 28,7 ms |
| Abrir o programa e tocar MP3 ou FLAC local | 814,1 ms | 834,4 ms |
| RAM privada tocando com a fila local de 2.048 entradas aberta | 11,59 MiB | 11,28 MiB |

Os valores são medianas dos cenários indicados. Os três primeiros tempos partem do comando do player, e o quarto inclui a abertura do programa. A rede foi simulada. Veja também o [teste com o Spotify Soloist](#teste-com-o-spotify-soloist) e [como medir a abertura no próprio PC](#medir-a-abertura-normal-no-próprio-pc).

## Teste com o Spotify Soloist

**A espera variou bastante na sessão real.** A 0.3.5 instalada chegou à faixa solicitada nas oito aberturas válidas. Nas seis aberturas com os sinais já reproduzidos, o áudio começou entre 1,21 e 2,86 s após o último comando. Os 188 ms da simulação acima medem o player interno. [Com Soloist ativo, o Bloodify deixa a preparação da faixa do Spotify para o auxiliar](../app/bloodify/on.blood#L990-L997).

Usei Windows, Ethernet e os sinais de calibração [Pink Noise Testsignal](https://open.spotify.com/track/2QVzXwRHpTpbF5U48WLnak) e [Pink Noise Testing Signal](https://open.spotify.com/track/2eAXZ8235NZsZVLNqdwzrJ). Cada teste abriu um processo novo. O primeiro comando veio cerca de 50 ms depois de os controles da janela ficarem disponíveis. No teste de troca rápida, Avançar veio entre 80 e 85 ms depois de Play. Medi a saída do Bloodify por processo, sem gravar áudio.

### Primeiras aberturas da 0.3.5 instalada

Os três tempos abaixo estão em segundos. A última coluna indica o início da primeira sequência de pelo menos 700 ms de leituras positivas, sem intervalos de coleta acima de 150 ms.

| Ação | Abertura até o comando | Comando até o primeiro sinal | Comando até o sinal contínuo |
| --- | ---: | ---: | ---: |
| Retomar em 2:26, primeira tentativa | 0,71 | 2,15 | 3,65 |
| Retomar em 2:26, repetição | 0,79 | 1,26 | 1,26 |
| Avançar para o segundo sinal, primeira tentativa | 0,77 | 2,21 | 2,21 |
| Avançar, repetição | 0,77 | 1,47 | 1,47 |
| Play e Avançar, ambos já reproduzidos | 1,02 | 1,32 | 1,32 |

Na primeira retomada houve 14 leituras consecutivas de silêncio entre dois trechos com sinal. A pausa no som não se repetiu nas demais aberturas válidas dos executáveis publicados. O cache normal do Soloist cresceu nas primeiras tentativas e manteve o tamanho nas repetições. Uma tentativa extra de retomada foi descartada porque o medidor acompanhou um processo temporário do auxiliar. Repeti a tentativa verificando os processos que o substituem.

### Comparação com o cache preenchido

Usei a 0.3.4 portátil e a 0.3.5 instalada, conferidas contra os respectivos ZIPs publicados. Alternei a ordem das versões entre os cenários. Cada célula contém uma medição do último comando até o áudio contínuo.

| Ação | 0.3.4 | 0.3.5 |
| --- | ---: | ---: |
| Retomar em 2:26 | 1,30 s | 1,39 s |
| Avançar diretamente | 1,72 s | 1,21 s |
| Play e Avançar logo depois | 1,23 s | 2,86 s |

As duas versões acertaram a faixa e a pausa nos três pares. Uma amostra por versão em cada cenário e a variação entre repetições impedem concluir que o Soloist ficou mais rápido.

### Como a retomada chega à posição salva

Fiz outras quatro aberturas com uma cópia de diagnóstico da 0.3.5, a mesma sessão e um cache separado, inicialmente vazio. Ao retomar em 2:26, o primeiro sinal apareceu em 1,55 s com o cache vazio e em 1,18 s com o cache preenchido. Nas duas, o Soloist informou que estava tocando perto de 0:00. [O Bloodify pediu o salto ao receber essa informação](../app/bloodify/solo.blood#L214-L223). O auxiliar confirmou 2:26 depois de mais 206 e 225 ms. Uma leitura positiva por si só não confirma que a posição pedida já chegou.

Na troca rápida, a segunda faixa começou em 1,54 s na primeira vez e 1,82 s na repetição. Nesta última, o medidor passou até 259 ms sem coletar dados. Todas as 46 leituras após o primeiro sinal foram positivas, mas só a partir de 3,28 s houve amostras suficientemente próximas para confirmar a sequência de 700 ms. As quatro aberturas terminaram na faixa certa e com pausa confirmada.

### Posição salva depois de dez saltos locais

Com um FLAC de três minutos e fila de 2.048 entradas, o teste envia oito setas para a direita e duas para a esquerda. Cada comando move a posição em cinco segundos. O saldo esperado é de 30 s, além do tempo tocando. Uma cópia de teste registrou as ordens que chegaram ao player.

| Entrada controlada no teste | Saltos recebidos | Posição final na fila | Diferença frente à previsão de dez saltos |
| --- | ---: | ---: | ---: |
| Setas sem modificador | 10 | 1ª | −0,34 s |
| Shift e setas | 0 | 1ª | −29,88 s |
| Ctrl e setas | 0 | 7ª | −40,14 s |

Os dois últimos casos reproduziram, com menos de 30 ms de diferença, os desvios de −29,85 e −40,11 s da série anterior. O teste antigo não registrava as ordens recebidas nem a faixa final nessas duas execuções. A causa histórica permanece incerta. Com as teclas normais, o teste longo na cópia de diagnóstico registrou os dez saltos e um desvio de −345 ms. Na cópia instalada, o desvio foi de +523 ms.

Outro ensaio terminou 6,13 s adiante da previsão enquanto o processo levava 6,56 s para sair. Para isolar a causa, esperei 6,5 s antes de enviar Fechar. Com o procedimento anterior o áudio continuou em 65 de 65 leituras e o desvio chegou a +6,53 s. Depois que o teste passou a confirmar a pausa antes de fechar, as 61 leituras no mesmo intervalo ficaram silenciosas e o desvio foi de −406 ms. Na repetição com a versão instalada, ficou em −395 ms. A tolerância continua em 2 s.

Em um ensaio de cada versão, a verificação feita 540 ms após o primeiro salto falhou. A mensagem antiga reunia em um único erro uma janela sem resposta, a ausência de sessão de áudio e uma leitura com nível zero. Os dois ensaios registraram o comando e zero quadros perdidos. Em uma nova execução da 0.3.5 com o diagnóstico separado, o medidor registrou um zero seguido de três leituras positivas. O arquivo tinha sinal no trecho e a fila do dispositivo manteve pelo menos 20 ms de áudio nas 295 verificações durante a reprodução estável. A causa desse zero permanece incerta.

Em um teste da 0.3.5 com coleta mais frequente, as 1.029 leituras de reprodução tiveram sinal. Em outros quatro testes com e sem o primeiro salto, as duas versões mantiveram sinal nas 3.582 leituras.

Comparei mais dois pares com rolagem e dez saltos por abertura, invertendo a ordem das versões. A posição ficou 443 e 416 ms atrás da previsão na 0.3.4 e 424 e 401 ms na 0.3.5. Houve sinal nas 239 leituras de reprodução, com a janela aberta, durante a rolagem e com a janela minimizada. No segundo par, o medidor já separava nível zero de sessão ausente durante a pausa. As 21 leituras de pausa foram de nível zero com sessão presente. Nenhum dos quatro testes perdeu quadros.

## Por que a espera aparecia

Ao abrir, o player tenta deixar a última faixa pronta e pausada. A pessoa pode escolher outra música enquanto a primeira ainda aguarda uma resposta de catálogo, de endereço ou de áudio. Uma resposta lenta atrasava a nova escolha. Com a mudança, cada uma dessas etapas pode ceder a vez. O app mantém até dois pedidos adiados, aceita o retorno a uma faixa já pedida e dá prioridade ao encerramento.

No Windows, a escolha também acorda a espera da rede. A interface ajusta a frequência da animação quando o ponteiro está parado e o player respeita o prazo de uma nova tentativa depois de uma falha. Um comando novo pode interromper a espera.

O aviso “Waiting for Spotify…” continua aparecendo a partir de três segundos de carregamento com Play ativo. Esse tempo é contado pela interface. A comparação usa o primeiro bloco com sinal como referência, sem encurtar o aviso nem declarar que a faixa começou quando o áudio ainda não chegou. A abertura de sessão, o serviço da conta e a resposta da própria faixa ainda podem causar espera.

## Como ler as medições

O teste de reprodução usa uma faixa instrumental local de 8 min e 6 s. O servidor local simula catálogo, endereços, fragmentos e limites de transmissão. O app abre a janela, lê, decodifica e entrega amostras à saída WASAPI do Windows. A medição de início vai do comando à entrega do primeiro bloco com sinal. Nas séries longas, o próprio executável de laboratório marca os buffers como silenciosos depois de verificar as amostras. O áudio do sistema permanece como estava.

Uma execução separada com som habilitado em uma versão intermediária registrou o primeiro bloco em 205 ms e sinal no medidor do Windows em 216 ms, partindo de 2:26. **Os ensaios não medem a autenticação, a rede ou os servidores reais do Spotify.** O tempo de quem usa o serviço pode mudar. Se o pedido escolhido está lento, o player continua dependendo da chegada dos dados.

Os tempos e taxas são medianas por cenário, salvo indicação em contrário. Os ciclos de CPU vêm de `QueryProcessCycleTime` e incluem todas as threads do processo. A porcentagem de CPU de um núcleo usa o tempo de processamento. Nesta máquina, com 16 processadores lógicos, dividir essa porcentagem por 16 dá a fração da capacidade total. A frequência e a carga do PC variam. Para memória, separei a parte privada residente (`PrivateWorkingSetSize`) do total comprometido (`PrivateUsage`). O Bloodify já pedia ao Windows para reduzir o conjunto residente após inatividade. Algumas páginas podem voltar à RAM quando a janela é usada. Bytes alocados durante um teste de interface podem incluir espaço que já foi liberado.

A comparação principal e os testes de espera longa somam **252 aberturas e 5.737 leituras de reprodução com sinal**. Os ensaios de falha, de componentes e de distribuição são contados separadamente.

## Comparação integrada

Ao escolher outra faixa enquanto a anterior ainda carregava, as medianas até o primeiro bloco com sinal passaram de **1.421–1.551 ms para 189–204 ms**. O tempo diminuiu em 20/20 pares. A espera pela própria faixa tem resultados separados abaixo.

O teste alternou a ordem das versões dentro de cada cenário. O comando foi enviado 45 ms depois de o controle da janela estar pronto e, quando havia um pedido pendente, de o servidor recebê-lo. O servidor liberou a resposta a partir do comando. Para a troca de música, o pedido anterior ainda levaria 1,22 s. Os blocos da música escolhida tiveram atraso de 70 ms por pedido e limite compartilhado de 1.024 KiB/s. A rede limitada usa 110 ms e 320 KiB/s. Com a leitura antecipada, o servidor pôde responder antes do clique. A coluna de abertura inclui a criação do processo e o tempo até o comando. Todos os tempos da tabela estão em milissegundos.

| Condição | Execuções por versão | Comando até o som, 0.3.4 → 0.3.5 | Variação | Abertura até o som, 0.3.4 → 0.3.5 |
| --- | ---: | ---: | ---: | ---: |
| Avançar durante a consulta ao catálogo | 5 | 1550,7 → 193,8 | −87,5% | 2418 → 1085 |
| Avançar durante a busca do endereço | 5 | 1507,2 → 203,5 | −86,5% | 2502 → 1052 |
| Avançar antes do primeiro bloco de dados | 5 | 1428,3 → 200,0 | −86,0% | 2227 → 1042 |
| Avançar depois de sete bytes | 5 | 1421,3 → 188,7 | −86,7% | 2111 → 913 |
| Começar em 0:00 | 12 | 108,6 → 108,6 | −0,1% | 915 → 924 |
| Retomar em 2:26 | 12 | 216,6 → 213,3 | −1,5% | 1054 → 1027 |
| Retomar em 2:26 com cache completo | 12 | 22,5 → 28,7 | +27,7% | 807 → 828 |
| Retomar em 2:26 com leitura antecipada | 12 | 24,7 → 27,6 | +12,0% | 822 → 834 |
| Rede limitada · Começar em 0:00 | 12 | 219,5 → 222,1 | +1,2% | 1045 → 1044 |
| Rede limitada · Retomar em 2:26 | 12 | 414,0 → 414,4 | +0,1% | 1199 → 1199 |

Também dei Play e avancei 80 ms depois. Foram duas execuções por versão em cada uma das quatro etapas de abertura. As medianas a partir de Avançar passaram de 1.420–1.546 ms para 188–193 ms. O tempo diminuiu em 8/8 pares.

### Quando a música continua a mesma

Para cada caso de início e retomada, fiz três séries e mantive as 12 observações por versão, inclusive os valores extremos. Cada célula mostra a mediana de Play até o primeiro bloco em ms, da 0.3.4 para a 0.3.5.

| Fonte e posição | Primeiros 3 pares | 5 pares seguintes | Últimos 4 pares |
| --- | ---: | ---: | ---: |
| Servidor, 0:00 | 107,2 → 108,1 | 110,7 → 112,6 | 108,6 → 108,6 |
| Servidor, 2:26 | 205,1 → 204,1 | 281,0 → 224,7 | 213,2 → 213,3 |
| Cache, 2:26 | 24,6 → 24,0 | 22,3 → 26,0 | 22,3 → 32,8 |
| Leitura antecipada, 2:26 | 43,7 → 31,0 | 25,4 → 25,8 | 22,2 → 26,7 |
| Rede limitada, 0:00 | 221,3 → 216,1 | 219,6 → 224,9 | 218,6 → 268,6 |
| Rede limitada, 2:26 | 409,5 → 406,9 | 425,7 → 421,7 | 412,2 → 409,6 |

Na série padrão, a retomada em 2:26 usou 45,3% menos ciclos até o áudio. O tempo diminuiu em nove dos 12 pares. A tentativa mais lenta observada passou de 458 para 247 ms. Em 0:00, as duas medianas ficaram perto de 109 ms. Com a transferência limitada a 320 KiB/s, as medianas de tempo aumentaram cerca de 2,5 ms no início e menos de 1 ms na retomada. Os ciclos caíram 51,6% e 56,2%, respectivamente. A 0.3.5 usou menos ciclos nos 24 pares com a rede limitada.

Com o arquivo completo em cache, a mediana até o som aumentou 6,2 ms. O maior tempo foi de 45 ms na 0.3.4 e de 71 ms na 0.3.5. Com leitura antecipada, a mediana subiu cerca de 3 ms, embora sete dos 12 pares tenham terminado antes. Há variação entre as repetições. Os ganhos grandes ao trocar de música durante um pedido lento não se repetiram nesses cenários.

As duas primeiras colunas numéricas abaixo resumem o tempo de resposta e o trabalho feito pelo processo até detectar áudio. As duas últimas mostram em quantas repetições a 0.3.5 usou menos tempo ou menos ciclos que a 0.3.4 no mesmo par.

| Caso | Tempo de Play ao áudio, ms | Ciclos de CPU no mesmo intervalo, milhões | Menos tempo | Menos ciclos |
| --- | ---: | ---: | ---: | ---: |
| Início | 108,6 → 108,6 | 98,2 → 58,6 | 5/12 | 11/12 |
| Retomada | 216,6 → 213,3 | 211,6 → 115,8 | 9/12 | 12/12 |
| Cache | 22,5 → 28,7 | 27,1 → 27,3 | 4/12 | 2/12 |
| Leitura antecipada | 24,7 → 27,6 | 46,4 → 28,8 | 7/12 | 10/12 |
| Rede limitada, início | 219,5 → 222,1 | 173,8 → 84,1 | 5/12 | 12/12 |
| Rede limitada, retomada | 414,0 → 414,4 | 313,3 → 137,2 | 7/12 | 12/12 |

### Validação do áudio

As séries da comparação e da reprodução estável somam 216 aberturas entre as duas versões. A faixa correta tocou em todas. Houve sinal em 5.260 de 5.260 leituras de reprodução, sem pedidos repetidos do início do arquivo nem falta de amostras na fila de saída. O maior desvio em relação à posição esperada foi de 156,3 ms.

Em quatro aberturas adicionais da 0.3.5, simulei uma conexão encerrada, uma resposta vazia e erro HTTP 503 uma ou duas vezes. Todas retomaram a reprodução, com sinal em 60 de 60 leituras.

O uso mediano de CPU do computador durante a reprodução foi de 99,8%. Em 20 das 216 execuções, o processo de monitoramento passou mais de 250 ms sem coletar uma leitura. No intervalo entre o comando e o áudio, isso aconteceu em três execuções da 0.3.4 e em nenhuma da 0.3.5. O instante do primeiro bloco vem de dentro do aplicativo. A carga variável e o número de repetições reduzem a confiança em diferenças pequenas.

### Consumo na reprodução estável

Fiz quatro execuções por versão e por fonte. Após 11,7 s de aquecimento, medi 11 s tocando, 9 s minimizado e 7 s pausado. Esperei mais 10,75 s antes de cada medição minimizada ou pausada. As setas comparam 0.3.4 e 0.3.5. Uma leitura de 0,000% reflete a resolução do contador nesse intervalo.

| Fonte e estado | Ciclos por segundo, milhões | CPU total do PC usada pelo app | RAM privada, MiB | Comprometida, MiB |
| --- | ---: | ---: | ---: | ---: |
| Cache, tocando | 32,39 → 34,02 | 0,031% → 0,044% | 6,91 → 6,95 | 162,20 → 162,45 |
| Cache, minimizado | 28,13 → 28,10 | 0,049% → 0,071% | 2,30 → 2,28 | 162,05 → 162,31 |
| Cache, pausado | 8,27 → 8,65 | 0,021% → 0,028% | 7,19 → 7,22 | 162,07 → 162,32 |
| Servidor local, tocando | 58,03 → 47,27 | 0,089% → 0,084% | 8,26 → 8,14 | 162,64 → 163,37 |
| Servidor local, minimizado | 29,44 → 28,03 | 0,049% → 0,049% | 2,35 → 2,30 | 162,01 → 162,98 |
| Servidor local, pausado | 7,44 → 7,80 | 0,014% → 0,014% | 7,23 → 7,27 | 161,97 → 162,96 |

Com a janela aberta e dados vindos do servidor local, os ciclos por segundo caíram 18,5%. O consumo foi menor nos quatro pares. A mediana da RAM privada caiu 0,12 MiB e a memória comprometida subiu cerca de 0,7 MiB. Com o arquivo completo no cache, os ciclos por segundo subiram 5,0%. A RAM privada subiu 0,04 MiB e a memória comprometida, 0,25 MiB. Com o player pausado, os ciclos subiram 4,6% no cache e 4,9% no servidor local. As diferenças de tempo de CPU nessa janela curta ficaram próximas da resolução do contador.

Os primeiros instantes depois da troca também têm um custo. Nos 20 pares com a faixa anterior atrasada em 1,22 s, os ciclos até o áudio caíram 90,0% na comparação entre medianas. Já nos intervalos de 1,8 s com a nova faixa tocando, os ciclos por segundo subiram de 74,31 para 83,38 milhões. Foram 19 pares com aumento. A fila de gravação ainda pode estar trabalhando nessa fase.

### Quando a espera ultrapassa três segundos

Nesta série, o pedido da música anterior ficou retido por cinco segundos depois da troca. A nova música usou os mesmos 70 ms por resposta e 1.024 KiB/s da série padrão. Nas duas últimas linhas, mantive a faixa original e atrasei cada resposta de áudio dela. Usei 3,6 s em 0:00 e 1,85 s em 2:26, com limite de 512 KiB/s. A tabela mostra medianas em milissegundos.

| Condição | Execuções por versão | Comando até o som, 0.3.4 → 0.3.5 | Variação | Abertura até o som, 0.3.4 → 0.3.5 |
| --- | ---: | ---: | ---: | ---: |
| Avançar durante a consulta ao catálogo | 3 | 5324,1 → 187,6 | −96,5% | 6048 → 829 |
| Avançar durante a busca do endereço | 3 | 5285,2 → 199,3 | −96,2% | 6008 → 939 |
| Avançar antes do primeiro bloco de dados | 3 | 5212,4 → 186,3 | −96,4% | 5797 → 779 |
| Avançar depois de sete bytes | 3 | 5211,6 → 189,4 | −96,4% | 5818 → 887 |
| Faixa lenta · Começar em 0:00 | 3 | 3681,1 → 3682,1 | +0,03% | 4284 → 4315 |
| Faixa lenta · Retomar em 2:26 | 3 | 3834,5 → 3834,2 | −0,01% | 4613 → 4464 |

Quando o atraso de cinco segundos estava na faixa anterior, as 12 trocas da 0.3.4 passaram de três segundos até o áudio. Na 0.3.5, levaram de 185 a 210 ms. A mediana das 12 trocas passou de 5,250 s para 188 ms.

Com o atraso na própria faixa escolhida, as seis aberturas de cada versão passaram de três segundos. O tempo ainda depende da chegada dos dados. A mediana de ciclos de CPU até a primeira saída caiu de 1.601 para 314 milhões em 0:00 (−80,4%) e de 1.768 para 358 milhões em 2:26 (−79,7%).

Houve sinal nas 477 leituras dessas 36 aberturas adicionais. A comparação usa o horário do primeiro bloco de áudio e o limite de três segundos do aviso. A interface e o player têm contadores próprios, por isso o teste não identifica exatamente quantos quadros exibiram a mensagem.

### Repetição com intervalos de 35 segundos

Para verificar se o consumo observado na janela aberta se mantém por mais tempo, fiz mais quatro pares por fonte. Cada execução começou em 2:26. Esperei 12 segundos e então medi 35 segundos de reprodução. A ordem das fontes e das versões variou entre os blocos. São 16 aberturas adicionais, separadas da série principal. As setas ligam as medianas da 0.3.4 e da 0.3.5.

| Fonte | Milhões de ciclos/s | CPU de um núcleo | Privada, MiB | Comprometida, MiB | Carga do PC |
| --- | ---: | ---: | ---: | ---: | ---: |
| Cache completo | 31,92 → 31,62 | 0,960% → 0,915% | 7,78 → 7,75 | 162,91 → 162,87 | 92,7% → 90,5% |
| Servidor local | 38,35 → 36,32 | 1,406% → 0,737% | 9,14 → 9,09 | 163,58 → 164,97 | 89,1% → 96,0% |

Houve sinal nas 4.280 leituras de reprodução, sem perda de quadros. Em três aberturas, o supervisor passou mais de 250 ms sem medir.

Com dados do servidor local, o consumo em ciclos por segundo caiu nos quatro pares. A diferença entre as medianas foi de 5,3%. A memória comprometida aumentou cerca de 1,4 MiB, enquanto a RAM privada diminuiu cerca de 0,05 MiB. Com cache completo, a mediana de ciclos foi 0,9% menor, mas cada versão usou menos ciclos em dois dos quatro pares. Como o sentido da variação mudou em relação ao intervalo de 11 segundos, não há evidência de economia consistente de CPU no cache completo.

## Primeira reprodução no executável de distribuição

O ZIP do Windows inclui o mesmo executável usado nestes ensaios. Para as verificações, cada abertura usou um perfil de convidado descartável. Não havia dados de conta nem acesso ao catálogo. A fila continha 2.048 entradas locais. As colunas de tempo vêm de dois observadores independentes e incluem o intervalo entre as leituras. O teste reduziu o volume no perfil do convidado e mediu o nível da sessão do próprio app, sem mudar o volume do Windows.

| Faixa local | Janela visível desde a abertura | Primeiro sinal desde a abertura | Primeiro sinal desde Play |
| --- | ---: | ---: | ---: |
| MP3 | 759 ms | 1.238 ms | 33 ms |
| FLAC | 751 ms | 1.244 ms | 44 ms |
| FLAC atenuado | 1.067 ms | 1.226 ms | 39 ms |

Cada linha corresponde a uma abertura, dez saltos de posição e uma sequência de reprodução, minimização, pausa e retomada. O script esperou os controles da barra de tarefas e incluiu uma medição com a janela aberta de 260 ms para os arquivos originais e 65 ms com o FLAC atenuado antes de enviar Play. O medidor de áudio identificou sinal nas 323 leituras tocando e em nenhuma das 66 leituras durante a pausa. Os números de uma única execução não servem para classificar os formatos.

### Play assim que os controles ficam prontos

Em outra série, comparei os dois executáveis de distribuição, sem instrumentação, com oito pares por condição. Cada abertura começou em outro processo, com um perfil descartável e uma fila de 2.048 entradas do mesmo arquivo local de três minutos. O teste alternou a ordem das versões e enviou Play uma só vez, assim que a janela terminou de instalar os controles. O Windows pode manter os arquivos em cache entre aberturas. As setas ligam as medianas da 0.3.4 e da 0.3.5.

| Arquivo e início | Processo até sinal, ms | Play até sinal, ms | Milhões de ciclos desde a abertura | Privada no primeiro sinal, MiB |
| --- | ---: | ---: | ---: | ---: |
| MP3 em 0:00 | 826,9 → 846,1 | 61,3 → 54,3 | 3590,8 → 3574,5 | 75,77 → 75,49 |
| MP3 em 2:26 | 863,1 → 809,0 | 56,0 → 59,8 | 3669,9 → 3545,8 | 75,61 → 75,63 |
| FLAC em 0:00 | 812,7 → 822,5 | 62,7 → 64,8 | 3452,0 → 3513,3 | 75,77 → 75,77 |
| FLAC em 2:26 | 778,9 → 866,9 | 59,0 → 51,3 | 3481,4 → 3422,8 | 75,81 → 75,54 |

O primeiro comando produziu sinal nas 64 aberturas. As 640 leituras seguintes também tiveram sinal. O medidor consulta apenas a sessão do processo testado. Em 41 aberturas já havia áudio quando o medidor localizou a sessão. Esses tempos incluem o custo de detectar a sessão e o sinal.

Juntando as quatro condições, a mediana entre abertura e sinal passou de **814,1 para 834,4 ms**. Desde Play, passou de **59,0 para 57,1 ms**. A 0.3.5 demorou menos desde a abertura em 12 dos 32 pares e desde Play em 14. Não apareceu uma melhora consistente na abertura com arquivos locais. A maior diferença na retomada do FLAC já estava presente antes de enviar Play. A RAM privada mediana no primeiro sinal foi de 75,70 para 75,54 MiB e a memória comprometida ficou perto de 165,2 MiB nas duas versões. Esse primeiro instante inclui o trabalho de inicialização e usa mais RAM do que a reprodução estável.

### Quando o botão da barra de tarefas fica pronto

Numa versão intermediária da 0.3.5, na primeira tentativa com uma cópia FLAC de nível muito baixo, a janela abriu, mas não observei sinal em dez segundos. Uma nova abertura com uma espera maior passou. A causa dessa tentativa isolada não ficou registrada. Em outra série curta, um comando enviado 30 ms após a janela aparecer exigiu repetição.

O script de teste usa o comando do botão Play da barra de tarefas. A janela fica visível antes de o aplicativo registrar esse comando. Comparei 16 aberturas por versão, enviando o comando entre 0 e 380 ms após a janela aparecer. A seguir repeti os mesmos intervalos a partir da instalação do ícone da janela, que ocorre depois de o app registrar o comando.

| Quando começa a contagem | 0.3.4 com sinal na primeira tentativa | 0.3.5 em desenvolvimento com sinal na primeira tentativa |
| --- | ---: | ---: |
| Janela visível | 8/16 | 7/16 |
| Controles prontos | 16/16 | 16/16 |

Nas tentativas sem sinal, um segundo comando iniciou a reprodução. A mediana até detectar o ícone, a partir da janela visível, foi de 106 ms na 0.3.4 e 96 ms na 0.3.5. A checagem do ícone passou a fazer parte do teste local. O simulador de rede já fazia essa checagem. Essa diferença mostra o efeito de antecipar um comando sintético. Não mede cliques de pessoas em um botão que ainda não foi criado.

## Quando o próprio Windows demora a criar o arquivo

Na primeira comparação de 216 aberturas, uma troca em uma versão anterior de desenvolvimento da 0.3.5 levou 2.016 ms e outra na 0.3.4 levou 2.877 ms. O maior intervalo sem novo pedido ficou entre o catálogo e o endereço do áudio. Essas medições motivaram uma investigação independente.

Em 72 trocas adicionais com marcadores internos, o tempo mediano da entrada na rotina de abertura do cache até a volta da operação de arquivo foi de 1 ms. Houve um caso de **1.394 ms** nessa etapa. O catálogo já tinha respondido em 41 ms. O pedido do endereço saiu em 1.437 ms e o primeiro bloco com sinal em 1.599 ms. O teste identifica o trecho em que ocorreu a espera. Os marcadores não separam o tempo do sistema de arquivos do tempo que o Windows pode ter deixado a thread sem executar. Não é possível atribuir as outras ocorrências à mesma causa.

A mudança de `7572c5d` coloca a criação de um arquivo que ainda não existe na mesma fila que grava os blocos. A solicitação do áudio pode seguir antes da criação. O leitor ainda consegue usar os blocos que estão na fila. Se outro pedido criar o arquivo primeiro, o gravador preserva o conteúdo encontrado. A abertura de arquivos existentes e a substituição de arquivos danificados continuam síncronas.

Para isolar esse efeito, usei uma compilação de laboratório com a criação imediata ou em segundo plano. Introduzi o atraso somente na abertura de um arquivo do teste. Em 0:00 e 2:26, o comando foi enviado assim que os controles estavam prontos. Na troca, avancei enquanto a música anterior ainda estava carregando e atrasei a criação do arquivo da nova faixa. As setas vão da criação no caminho da reprodução para a criação em segundo plano. Tempos em ms e ciclos de CPU em milhões, por mediana.

| Comando | Atraso no disco | Pares | Comando até o som | Abertura até o som | Ciclos do comando ao som |
| --- | ---: | ---: | ---: | ---: | ---: |
| Início em 0:00 | Nenhum | 3 | 107,2 → 107,1 | 808,7 → 845,6 | 192,8 → 146,7 |
| Retomar em 2:26 | Nenhum | 3 | 212,8 → 213,0 | 920,7 → 900,2 | 213,6 → 210,5 |
| Início em 0:00 | 1,4 s | 3 | 1.377,0 → 106,7 | 1.995,8 → 749,2 | 294,4 → 172,8 |
| Retomar em 2:26 | 1,4 s | 3 | 1.457,9 → 204,6 | 2.100,3 → 859,6 | 328,4 → 210,1 |
| Início em 0:00 | 4,1 s | 2 | 4.010,5 → 112,9 | 4.753,8 → 880,4 | 517,6 → 182,2 |
| Retomar em 2:26 | 4,1 s | 2 | 4.102,0 → 216,0 | 4.837,9 → 940,0 | 535,9 → 174,6 |
| Avançar antes dos dados | 1,4 s | 3 | 1.604,8 → 190,2 | 2.255,9 → 852,2 | 224,7 → 78,6 |
| Avançar após sete bytes | 1,4 s | 3 | 1.612,8 → 200,5 | 2.454,7 → 1.014,2 | 240,5 → 113,6 |

O mesmo atraso de 1,4 s aplicado à **abertura de uma faixa já salva** continuou no caminho da reprodução. A mediana desde Play foi de 1.150 para 1.186 ms em três pares. O leitor procura aproveitar o cache mesmo que a abertura do arquivo existente esteja lenta.

O conjunto do protótipo somou 114 aberturas e 2.097 leituras com sinal, sem perda de quadros. Inclui 48 aberturas sem atraso artificial em seis condições, com quatro pares por condição. Ao retomar em 2:26 com o pedido já feito, a mediana depois de Play foi de 204,8 para 206,5 ms. Com leitura antecipada, foi de 30,2 para 48,4 ms, ou de 706 para 712 ms a partir da abertura. Em 2:26 com 4,1 s de atraso na criação, a primeira saída custou menos ciclos, mas a mediana dos ciclos por segundo nos 5,15 s seguintes subiu de 59,7 para 72,3 milhões. Parte do trabalho ocorre enquanto a música já toca.

O [teste nativo de criação](../librespot/win/tests/opening.c) bloqueia o gravador com um evento e verifica leitura antes da gravação, substituição do bloco pendente, reabertura, criação concorrente, erro, limpeza e fechamento. Os marcadores, a opção de mudar o modo de criação e a injeção de atraso ficam fora do executável de distribuição.

## Cortes ao reler o cache no Windows

Nos testes de desenvolvimento, duas execuções tiveram um corte depois que o áudio já estava tocando. Uma compilação preliminar da 0.3.5 perdeu 337.215 quadros por volta de 5,06 s. A 0.3.4 perdeu 93.944 por volta de 13,15 s. As duas posições coincidiam com a passagem para uma parte do arquivo que podia vir do disco. Essa coincidência motivou um teste específico. Não foi possível medir a duração da leitura nas duas falhas originais.

O app agora pode usar os blocos completos de 64 KiB que acabaram de chegar em segundo plano enquanto o Windows ainda grava no cache. A reserva acompanha o ponto de leitura. Ela cobre até 320 KiB à frente, três blocos além da distância usual de 128 KiB. Um bloco que começa antes desse limite pode terminar depois dele. O app libera os blocos gravados à medida que avança. A mudança evita interferir em pedidos de reprodução em andamento e em faixas que ainda não começaram a ser lidas.

Testei um atraso artificial apenas na releitura de dois blocos específicos, em execuções separadas. O restante do Windows e os arquivos reais ficaram fora do teste. Na versão nova, o app aproveitou os dados já em memória e dispensou as duas leituras que sofreriam atraso.

| Posição inicial do bloco | Atraso programado | Quadros ausentes antes → depois | Leituras com sinal antes → depois |
| --- | ---: | ---: | ---: |
| 128 KiB | 8,5 s | 233.139 → 0 | 43/82 → 81/81 |
| 320 KiB | 9,8 s | 201.989 → 0 | 111/145 → 144/144 |

A proteção depende de o bloco completo já ter chegado. Um atraso de rede ou a leitura lenta de outros blocos ainda podem interromper a reprodução.

Também alternei três pares de execuções por posição, cada uma com 15,6 s de reprodução e sem atraso artificial no disco. A referência foi `3dd369f`, antes dessa mudança no cache. Os dois executáveis registraram as operações de disco. Os valores são medianas.

| Início | Releituras de 64 KiB | Milhões de ciclos/s | RAM privada, MiB | Comprometida, MiB |
| --- | ---: | ---: | ---: | ---: |
| 0:00 | 7 → 2 | 55,27 → 56,49 | 76,10 → 76,37 | 163,56 → 162,39 |
| 2:26 | 5 → 1 | 55,80 → 57,32 | 76,61 → 76,63 | 163,89 → 164,38 |

Houve sinal nas 1.444 leituras. A mediana de uso da CPU do computador ficou em 97,4%. Os ciclos por segundo do app subiram 2,2% em 0:00 e 2,7% em 2:26. Mantive a mudança porque eliminou os cortes reproduzidos e reduziu as releituras, com até 0,28 MiB a mais de RAM privada nas duas medianas. A alternativa com 64 KiB a mais de reserva evitou outra releitura em 0:00, mas não foi necessária para passar nos dois testes de atraso.

## O que cada mudança trouxe

As medições abaixo isolam etapas do desenvolvimento. Os ganhos se sobrepõem e não devem ser somados.

| Etapa | Experimento | Resultado |
| --- | --- | --- |
| Troca rápida (`b9d15d5`) | Avançar 80 ms após Play, 16 vezes por versão | 550 → 195 ms desde Avançar. Os ciclos até o áudio caíram de 265 para 122 milhões. O intervalo de 350 ms foi preservado para pedidos novos. |
| Aviso de novo clique (`4714a5d`) | Selecionar outra música 80 ou 178 ms depois | A mediana até o novo pedido de catálogo caiu de 18–19 para 3–4 ms. Foram 28 aberturas e 352 leituras com sinal. |
| Animação e reconexão | Janela marcada como ativa, espera de cerca de 3,45 s, três execuções por versão | A mediana caiu de 418 para 102 milhões de ciclos por segundo da 0.3.4 até `4714a5d`. A RAM privada ficou perto de 75 MiB. |
| Falha prolongada | Onze erros seguidos, uma execução por versão com janela ativa | O custo passou de 428 para 73 milhões de ciclos por segundo. A reconexão levou cerca de 15,8 s nos dois casos. |
| Leitura em segundo plano (`8dd81b0`) | Pedidos HTTP de 256 KiB entregues em partes de 8 ou 16 KiB | 5,56 → 2,14 ou 5,43 → 1,80 milhões de ciclos por pedido. Passaram 360 cenários de resposta e cancelamento. |
| Decodificação Vorbis (`11baf15`) | Arquivos locais, abertura e leitura em blocos | O custo de montar as tabelas caiu 7,7%. A decodificação em blocos usou 2,4% menos ciclos na série curta e 1,4% menos na longa. |
| Leitores MP3 e FLAC (`841dea3`) | Onze arquivos em duas séries | O executável perdeu 18 KiB nesse passo. A média das variações de ciclos por quadro foi de −1,93% e −1,98%. Algumas entradas ficaram mais lentas. |

No Vorbis, 49.283.400 quadros de áudio de 12 arquivos coincidiram com a referência. Também conferi 784 reaberturas e 1.344 saltos. Permanecem as limitações que já existiam na última página de alguns arquivos. Na comparação dos leitores locais, as amostras de 55.789.798 quadros de 33 arquivos de um a oito canais, com saltos, também coincidiram.

## Listas e capas

A interface reserva espaço para um conjunto de elementos. Quando o conteúdo passa do limite, a biblioteca duplica a capacidade. Uma capa provisória agora desenha o fundo no próprio contêiner. Os espaços dos botões ocultos ocupam juntos a mesma largura, e o nome do artista dispensa uma linha intermediária quando não há indicador de conteúdo explícito.

Na abertura de uma fila local de 2.048 faixas em 1.920 × 1.010, a cena simulada passou de 562 para 485 elementos. A reserva de 512 passou a bastar. A primeira montagem alocou 10,2 MiB a menos nesse caso. Depois de rolar a lista, outros tamanhos de janela e conteúdos ainda podem exigir o crescimento automático.

A comparação incluiu 168 quadros em quatro tamanhos de janela, em repouso, com o ponteiro sobre uma música, em reprodução e após rolagem. O total de elementos caiu 9,1%. A posição e o conteúdo de 31.366 blocos de texto, as 16.797 áreas de clique e as funções, nomes e limites de 19.719 elementos de acessibilidade coincidiram. O teste automático da janela verifica que o nome e a duração não se deslocam quando os botões aparecem ou desaparecem.

No teste de desenho sem GPU, cada rodada montou 36 cenários com 30 quadros cada. Descartei duas rodadas de aquecimento e alternei a ordem por dez rodadas medidas de cada versão. A mediana do tempo total por rodada passou de 731 para 665 ms, com melhora em nove dos dez pares. O total de alocações em bytes por rodada caiu 18,2%. A medição inclui a montagem e o redesenho. O consumo do processo com a janela real aparece na comparação integrada.

### Rolagem e reprodução local

Uma comparação intermediária entre a versão publicada e `c6ba5c5` isolou o desenho de uma lista local e do painel da fila com 2.048 faixas, sem capas. Foram duas aberturas por versão com área de cliente de 1.920 × 1.009. O ensaio passou por 40 movimentos de roda em cada abertura.

| Estado | Milhões de ciclos/s, antes → depois | RAM privada, MiB | Comprometida, MiB |
| --- | ---: | ---: | ---: |
| Tocando | 24,68 → 25,83 | 9,11 → 8,73 | 173,91 → 169,15 |
| Rolando a lista | 415,18 → 364,32 | 18,38 → 14,00 | 185,78 → 175,68 |
| Minimizado | 16,93 → 15,30 | 1,49 → 1,43 | 185,77 → 175,67 |

Na rolagem, os ciclos por segundo caíram 12,3%. Com a lista parada, subiram 4,6%. As 492 leituras de áudio tinham sinal e nenhuma das 12.652 verificações encontrou a fila do dispositivo vazia. O PC estava sob carga. O teste com capas a seguir usa a revisão final.

### Reserva da janela no Windows

Com a janela alta, aparecem mais linhas. O aplicativo agora lê a última posição antes de criar a cena e usa a altura e o zoom para estimar quanto espaço reservar. Para janelas maximizadas, a estimativa usa a área útil da tela. A posição da janela continua sendo aplicada pelo Windows. Se faltarem dados de posição, o aplicativo usa a reserva normal. A janela pode continuar crescendo.

Num teste em janela normal com 2.048 músicas locais e o painel da fila, o pico observado foi de 507 elementos. A reserva de 512 bastou. Na janela maximizada de 1.920 × 1.009, o pico chegou a 607. Com uma capa embutida e dez saltos de posição, chegou a 608. Reservar 576 ainda exigiu duplicar os buffers durante a rolagem. Aumentar a reserva em todas as janelas também ocupou espaço sem necessidade.

Para isolar o efeito dessa escolha, usei o mesmo executável de teste com a janela maximizada, alternando 608, 512, 512 e 608 posições. Cada abertura incluiu dez saltos, uma fase de reprodução, 40 movimentos de rolagem, minimização, pausa e retomada.

| Medida na janela com capas | 512 posições | 608 posições |
| --- | ---: | ---: |
| Total alocado pela interface até o fim do ensaio, MB | 27,45 | 17,84 |
| RAM privada durante a reprodução, MiB | 11,69 | 10,88 |
| Memória comprometida durante a reprodução, MiB | 179,33 | 175,22 |
| RAM privada durante a rolagem, MiB | 14,45 | 14,11 |
| Memória comprometida durante a rolagem, MiB | 180,43 | 177,00 |
| Milhões de ciclos/s durante a reprodução | 21,31 | 22,21 |
| Milhões de ciclos/s durante a rolagem | 435,52 | 434,98 |

A alocação acumulada nesse ensaio caiu 35,0%. A CPU do computador ficou entre 92% e 100% de uso durante a maior parte do teste. Não dá para concluir que essa mudança poupou CPU. Houve sinal em 492 de 492 leituras e a fila do dispositivo não esvaziou nas 17.571 verificações. O menor nível durante a reprodução estável foi de 20 ms. Capas, controles ativos, DPI, zoom e quantidade de linhas podem alterar os resultados.

### Fila local com capas na versão integrada

Com a janela maximizada em 1.920 × 1.009 e a fila aberta, alternei duas execuções de cada versão. Cada abertura carregou uma lista local de 2.048 entradas do mesmo MP3 com capa, fez dez saltos de posição e 40 movimentos de rolagem e incluiu minimização, pausa e retomada. As setas comparam 0.3.4 e 0.3.5.

| Estado | Milhões de ciclos/s | CPU total do PC usada pelo app | RAM privada, MiB | Comprometida, MiB |
| --- | ---: | ---: | ---: | ---: |
| Tocando | 26,11 → 25,74 | 0,064% → 0,058% | 11,59 → 11,28 | 178,13 → 176,24 |
| Rolando a lista | 515,98 → 507,43 | 0,976% → 1,070% | 14,70 → 14,22 | 179,55 → 177,49 |
| Minimizado | 20,94 → 20,12 | 0,017% → 0,046% | 1,53 → 1,69 | 179,32 → 176,66 |
| Pausado | 11,85 → 11,67 | 0,016% → 0,049% | 8,96 → 8,92 | 179,40 → 176,74 |

Houve sinal nas 492 leituras durante a reprodução e nenhuma das 17.615 verificações encontrou a fila do dispositivo vazia. O menor nível observado foi de 20,0 ms.

Durante a reprodução com a janela aberta, a mediana dos ciclos por segundo caiu 1,4%, e a RAM privada diminuiu 0,31 MiB. Rolando a lista, o processo usou 0,48 MiB a menos de RAM privada e mais tempo de CPU. Minimizado, usou 0,16 MiB a mais de RAM privada. Nos quatro estados, a memória comprometida ficou de 1,89 a 2,66 MiB abaixo da referência. A utilização do computador durante essas medições variou de 91% a 98% nas medianas de cada estado e versão. Com só duas execuções por versão, pequenas diferenças podem vir da variação da carga ou da frequência da CPU.

## Restauração da fila

Antes, o aplicativo lia os dados da fila e copiava cada faixa para uma segunda lista. Quando a biblioteca ainda está vazia, aproveita agora a lista que o leitor de JSON acabou de montar. O índice aponta para a primeira ocorrência de cada faixa. As repetições na fila continuam na mesma ordem. Quando a biblioteca já tem faixas, o app preserva os dados conhecidos.

O ensaio isolou a restauração, depois repetiu a medição incluindo a leitura de JSON. Por versão, foram sete rodadas com cinco medições de cada combinação, depois de aquecer o processo. Os números de memória são o total alocado durante a restauração, sem a leitura do JSON.

| Faixas na fila | Já conhecidas | Alocação em bytes, antes → depois | Restauração em µs | Leitura e restauração em µs |
| ---: | :--- | ---: | ---: | ---: |
| 24 | Nenhuma | 15.840 → 2.008 | 6 → 3 | 36 → 33 |
| 2.048 | Nenhuma | 1.098.712 → 131.140 | 577 → 184 | 3.140 → 2.761 |
| 2.048 | Todas | 57.368 → 57.368 | 370 → 332 | 2.891 → 2.840 |
| 6.000 | Nenhuma | 3.765.288 → 305.028 | 1.982 → 642 | 9.487 → 8.008 |
| 6.000 | Metade | 2.920.600 → 2.920.600 | 1.853 → 1.782 | 9.132 → 9.253 |

Com 2.048 faixas e a biblioteca vazia, a restauração fez oito alocações em vez de 43. A economia nessa etapa foi de 88,1% dos bytes. Incluindo o JSON, o tempo caiu 12,1%. Com parte dos dados já em memória, o ganho foi menor e o tempo total chegou a subir 1,3% no último caso.

## Teste de prioridade da thread de áudio

O Windows já dá prioridade de áudio à thread que abastece o player durante a reprodução. Experimentei antecipar essa prioridade para o primeiro carregamento. Na primeira tentativa, o tempo mediano de retomada em 2:26 caiu de 208,7 para 206,3 ms e de 423,4 para 410,2 ms na rede limitada. O primeiro grupo teve 12 pares e o segundo teve dez. Ao começar em 0:00 ou usar a leitura antecipada o resultado foi irregular.

Em outra cópia, limitei o ajuste à busca de uma posição no meio de uma música ainda incompleta. Fiz dez pares em cada velocidade. A 1.024 KiB/s, a mediana foi de 204,3 para 203,5 ms. A 320 KiB/s, foi de 403,0 para 402,6 ms. Os ciclos até o áudio subiram de 67,2 para 67,8 milhões e de 88,8 para 89,4 milhões, respectivamente. Em seis pares com leitura antecipada a mediana caiu de 39,6 para 31,9 ms, mas o resultado mudou de direção entre as duas experiências. Mantive o comportamento anterior porque a economia na retomada com pedido pendente foi inferior a 1 ms nos dois casos e não houve redução consistente de CPU. Os números dessa experiência ficam separados dos resultados da versão publicada.

## Pacotes

A compilação do Windows usa o código de `7572c5d`, com os números de versão já no repositório. Os pacotes de teste instrumentados ficaram separados. O instalador NSIS e o ZIP da versão foram extraídos e comparados com a pasta compilada. Os seis arquivos coincidiram byte a byte.

| Componente do Windows | 0.3.4 em bytes | 0.3.5 em bytes | Diferença em bytes |
| --- | ---: | ---: | ---: |
| Bloodify.exe | 5.116.928 | 5.115.904 | −1.024 |
| Pasta do aplicativo | 5.386.652 | 5.385.628 | −1.024 |
| ZIP | 2.620.259 | 2.617.354 | −2.905 |
| Instalador | 2.293.278 | 2.292.156 | −1.122 |

Os tamanhos são de arquivos, sem arredondamento por setor de disco, desinstalador ou dados da conta. O instalador encolheu 0,049%. A pasta do programa encolheu 0,019%.

Na compilação para Windows, duas mensagens de diagnóstico dos leitores locais podiam conter a pasta de compilação. Agora só incluem o nome do arquivo de origem, a linha e a expressão. Mantive as verificações dos decodificadores. As 69 seções de código comparadas antes da vinculação coincidiram byte a byte. A nova conferência de 33 arquivos, incluindo saltos de posição, manteve os 55.789.798 quadros de áudio. O executável distribuído foi conferido quanto a caminhos pessoais e marcas das versões de laboratório.

## Como repetir o teste local

Na raiz do fork, use o [ambiente de compilação do Windows e as dependências de medição](desempenho-windows.pt-BR.md#como-repetir). Escolha um arquivo local longo, com som contínuo, e use o mesmo arquivo em todas as rodadas. Para comparar as versões, mantenha iguais a janela, o dispositivo de áudio e os programas abertos. Alterne a ordem das versões.

```powershell
$faixa = 'C:\Musica\instrumental.mp3'
$py = '.\out\medicao\Scripts\python.exe'
$medir = 'scripts\benchmark-windows.py'
$base = 'f894d198d3e60a429e4a1f45608ccbad35828c55'
$config = @('--panel', 'queue', '--tracks', '2048', '--scroll', '--probe-padding',
    '--warm', '11.3', '--seconds', '8.4', '--idle', '2', '--interval', '0.21',
    '--pause-seconds', '3')
& $py $medir $faixa --build-at $base @config
& $py $medir $faixa --build-copy @config
```

Adicione `--covers` nas duas chamadas para usar uma capa embutida ou `--seek` para incluir dez saltos. O [script](../scripts/benchmark-windows.py) abre o app com dados temporários, toca áudio e grava arquivos JSON em `out/bench`. Ele mede a sessão real do Windows. A simulação da rede, o medidor de blocos silenciosos e a automação em outra área de trabalho foram usados separadamente nos ensaios de desenvolvimento.

Com `--seek`, deixe as teclas modificadoras soltas. O teste confirma uma segunda pausa após a retomada, registra o tempo até a saída e verifica a faixa salva. Com `--build-copy` ou `--build-at`, a cópia de teste também conta as ordens de salto e de reprodução. Se a faixa tiver mudado ou a contagem estiver incorreta, a medição falha antes de interpretar a diferença como desvio de tempo.

Cada fase com áudio registra em `missing_session` as leituras em que o Windows não encontrou a sessão. Uma sessão ausente não confirma silêncio durante a pausa. Quando falta sinal na verificação após um salto, `seek_failure` guarda o número do salto, a leitura original e três leituras adicionais. O teste continua marcado como falha mesmo que o sinal volte. Para verificar os medidores no Windows sem abrir o player, execute `& $py -m unittest discover -s scripts -p 'test_windows*.py'`.

Os testes de regressão do player, da fila, da janela, das respostas de rede e dos decodificadores fazem parte do código.

```powershell
blood test app/bloodify app/wire librespot soloist sound vorbis visuals/ear_tests.blood visuals/flash_tests.blood visuals/visual_tests.blood --timeout 480
```

### Medir a abertura normal no próprio PC

O [medidor de primeiro som](../scripts/first-sound-windows.py) observa o aplicativo instalado. Ele usa as mesmas dependências Python do teste local, incluindo `psutil`. Feche o Bloodify, rode o comando e espere a mensagem `Ready`. Abra o app normalmente e inicie a reprodução que deseja testar.

```powershell
& $py scripts\first-sound-windows.py
```

Para medir também o começo de uma sequência de 700 ms de sinal, use `& $py scripts\first-sound-windows.py --steady-ms 700`. Em `process_to_steady_signal_ms`, o medidor informa quando essa sequência começou. Um zero, uma sessão ausente ou um intervalo acima de 150 ms entre leituras reinicia a contagem. Se só houver um pico curto antes de fechar ou esgotar o prazo, o primeiro sinal fica registrado e o campo adicional fica nulo.

O Windows permite escolher uma saída diferente para cada aplicativo. Os dois scripts usam [windows_audio.py](../scripts/windows_audio.py) para localizar o processo do Bloodify. Mantenha os três arquivos na mesma pasta. O medidor verifica primeiro a saída padrão. Se não encontrar sinal do processo ali, procura nas outras saídas ativas. Ele preserva as leituras de silêncio e volta a procurar a sessão se ela mudar durante o teste.

A versão dos scripts na tag `v0.3.5` observa apenas a saída padrão. Para testar uma saída específica do aplicativo, use os scripts atualizados da `main` do fork. A correção do medidor não exige reinstalação.

O campo `process_to_first_observed_signal_ms` mede da criação do processo ao primeiro sinal positivo observado nas sessões do Bloodify em uma saída de reprodução do Windows. **Inclui o tempo que você levou para escolher a música.** O campo `last_observed_silence_ms` indica quando houve uma leitura anterior com nível zero. Pode ficar vazio se já havia áudio quando o medidor encontrou a sessão. A frequência das leituras, a carga do PC e o silêncio no começo da faixa influem no resultado.

O script também mostra o tempo de CPU acumulado do processo e o total de memória residente nessa leitura. Não aciona o player, não registra comandos nem grava áudio. Sai sozinho depois da primeira medição ou ao fim de 90 segundos. Para a versão portátil, acrescente `--exe` e o caminho do executável. Para comparar ensaios, use a mesma posição, faixa e saída de áudio. Registre em separado se a música já estava em cache e se foi a primeira seleção após abrir.
