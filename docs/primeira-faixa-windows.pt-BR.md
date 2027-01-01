# Primeira faixa e consumo de recursos no Windows

A comparação usa a [versão 0.3.4](https://github.com/iIlusion/bloodify/releases/tag/v0.3.4) como referência. O [relatório dessa versão](desempenho-windows.pt-BR.md) descreve as mudanças anteriores, inclusive o salto direto para a posição salva. O [comparativo de recursos](spotify-vs-bloodify.pt-BR.md) trata das diferenças em relação ao aplicativo oficial.

## Por que a espera aparecia

Ao abrir, o player tenta deixar a última faixa pronta e pausada. A pessoa pode escolher outra música enquanto a primeira ainda aguarda uma resposta de catálogo, de endereço ou de áudio. Uma resposta lenta atrasava a nova escolha. Com a mudança, cada uma dessas etapas pode ceder a vez. O app mantém até dois pedidos adiados, aceita o retorno a uma faixa já pedida e dá prioridade ao encerramento.

No Windows, a escolha também acorda a espera da rede. A interface ajusta a frequência da animação quando o ponteiro está parado e o player respeita o prazo de uma nova tentativa depois de uma falha. Um comando novo pode interromper a espera.

O aviso “Waiting for Spotify…” continua aparecendo a partir de três segundos de carregamento com Play ativo. Esse tempo é contado pela interface. A comparação usa o primeiro bloco com sinal como referência, sem encurtar o aviso nem declarar que a faixa começou quando o áudio ainda não chegou. A abertura de sessão, o serviço da conta e a resposta da própria faixa ainda podem causar espera.

## Como ler as medições

A comparação principal e os testes de espera longa somam **252 aberturas e 5.737 leituras de reprodução com sinal**. Os ensaios de falha, de componentes e de distribuição são contados separadamente.

O teste de reprodução usa uma faixa instrumental local de 8 min e 6 s. O servidor local simula catálogo, endereços, fragmentos e limites de transmissão. O app abre a janela, lê, decodifica e entrega amostras à saída WASAPI do Windows. A medição de início vai do comando à entrega do primeiro bloco com sinal. Nas séries longas, o próprio executável de laboratório marca os buffers como silenciosos depois de verificar as amostras. O áudio do sistema permanece como estava.

Uma execução separada com som habilitado em uma versão intermediária registrou o primeiro bloco em 205 ms e sinal no medidor do Windows em 216 ms, partindo de 2:26. **Os ensaios não medem a autenticação, a rede ou os servidores reais do Spotify.** O tempo de quem usa o serviço pode mudar. Se o pedido escolhido está lento, o player continua dependendo da chegada dos dados.

Os tempos e taxas são medianas por cenário, salvo indicação em contrário. Os ciclos de CPU vêm de `QueryProcessCycleTime` e incluem todas as threads do processo. A porcentagem de CPU de um núcleo usa o tempo de processamento. Nesta máquina, com 16 processadores lógicos, dividir essa porcentagem por 16 dá a fração da capacidade total. A frequência e a carga do PC variam. Para memória, separei a parte privada residente (`PrivateWorkingSetSize`) do total comprometido (`PrivateUsage`). O Bloodify já pedia ao Windows para reduzir o conjunto residente após inatividade. Algumas páginas podem voltar à RAM quando a janela é usada. Bytes alocados durante um teste de interface podem incluir espaço que já foi liberado.

## Comparação integrada

Ao escolher outra faixa enquanto a anterior ainda carregava, as medianas até o primeiro bloco com sinal passaram de **1.424–1.574 ms para 193–207 ms**. O tempo diminuiu em 19 de 20 pares. A espera pela própria faixa tem resultados separados abaixo.

O teste alternou a ordem das versões dentro de cada cenário. O comando foi enviado 45 ms depois de o controle da janela estar pronto e, quando havia um pedido pendente, de o servidor recebê-lo. O servidor liberou a resposta a partir do comando. Para a troca de música, o pedido anterior ainda levaria 1,22 s. Os blocos da música escolhida tiveram atraso de 70 ms por pedido e limite compartilhado de 1.024 KiB/s. A rede limitada usa 110 ms e 320 KiB/s. Com a leitura antecipada, o servidor pôde responder antes do clique. A coluna de abertura inclui a criação do processo e o tempo até o comando. Todos os tempos da tabela estão em milissegundos.

| Condição | Execuções por versão | Comando até o som, 0.3.4 → 0.3.5 | Variação | Abertura até o som, 0.3.4 → 0.3.5 |
| --- | ---: | ---: | ---: | ---: |
| Avançar durante a consulta ao catálogo | 5 | 1574,0 → 196,8 | −87,5% | 2365 → 1058 |
| Avançar durante a busca do endereço | 5 | 1503,2 → 192,6 | −87,2% | 2323 → 980 |
| Avançar antes do primeiro bloco de dados | 5 | 1427,6 → 206,6 | −85,5% | 2328 → 1017 |
| Avançar depois de sete bytes | 5 | 1423,8 → 195,5 | −86,3% | 2233 → 1016 |
| Começar em 0:00 | 12 | 114,3 → 107,2 | −6,2% | 901 → 844 |
| Retomar em 2:26 | 12 | 220,5 → 208,1 | −5,6% | 1072 → 993 |
| Retomar em 2:26 com cache completo | 12 | 21,3 → 21,7 | +1,8% | 814 → 821 |
| Retomar em 2:26 com leitura antecipada | 12 | 25,5 → 21,7 | −15,1% | 841 → 825 |
| Rede limitada · Começar em 0:00 | 12 | 221,6 → 217,6 | −1,8% | 1042 → 1082 |
| Rede limitada · Retomar em 2:26 | 12 | 411,3 → 420,2 | +2,2% | 1208 → 1227 |

Também dei Play e avancei 80 ms depois. Foram duas execuções por versão em cada uma das quatro etapas de abertura. As medianas a partir de Avançar passaram de 1.427–1.623 ms para 188–194 ms. O tempo diminuiu nos oito pares.

Em um dos testes de troca após sete bytes, a 0.3.5 levou 2.016 ms, mais do que a 0.3.4 no mesmo par. O servidor recebeu o novo pedido de catálogo 2,7 ms após o comando. O pedido do endereço chegou em 1.850 ms e o dos dados em 1.889 ms. Na 0.3.4, antes do primeiro bloco, também houve uma troca de 2.877 ms, com 1.464 ms entre o novo pedido de catálogo e o do endereço. Os registros localizam a maior parte da demora nesse intervalo, sem identificar a causa. Ambos os casos estão nas medianas.

### Quando a música continua a mesma

Para cada caso de início e retomada, fiz três séries e mantive as 12 observações por versão, inclusive os valores extremos. Cada célula mostra a mediana de Play até o primeiro bloco em ms, da 0.3.4 para a 0.3.5.

| Fonte e posição | Primeiros 3 pares | 5 pares seguintes | Últimos 4 pares |
| --- | ---: | ---: | ---: |
| Servidor, 0:00 | 105,5 → 107,0 | 109,2 → 115,1 | 123,9 → 107,2 |
| Servidor, 2:26 | 236,2 → 216,1 | 224,1 → 206,3 | 209,9 → 208,8 |
| Cache, 2:26 | 21,8 → 26,1 | 20,9 → 21,6 | 21,5 → 20,6 |
| Leitura antecipada, 2:26 | 27,3 → 24,9 | 23,6 → 20,6 | 22,0 → 21,6 |
| Rede limitada, 0:00 | 221,8 → 216,7 | 221,5 → 218,5 | 219,5 → 224,6 |
| Rede limitada, 2:26 | 423,2 → 417,7 | 409,2 → 409,7 | 413,4 → 426,8 |

Na rede padrão, começar em 0:00 levou 7,1 ms a menos e retomar em 2:26 levou 12,4 ms a menos. Na rede limitada, retomar levou 8,9 ms a mais, mesmo com 55,5% menos ciclos até o áudio. Com cache completo a diferença ficou abaixo de 1 ms. A partir da criação do processo, a mediana na rede limitada também subiu, cerca de 40 ms em 0:00 e 18 ms em 2:26. Uma economia de processamento não garante que os dados cheguem mais cedo.

As duas primeiras colunas numéricas abaixo resumem o tempo de resposta e o trabalho feito pelo processo até detectar áudio. As duas últimas mostram em quantas repetições a 0.3.5 usou menos tempo ou menos ciclos que a 0.3.4 no mesmo par.

| Caso | Tempo de Play ao áudio, ms | Ciclos de CPU no mesmo intervalo, milhões | Menos tempo | Menos ciclos |
| --- | ---: | ---: | ---: | ---: |
| Início | 114,3 → 107,2 | 98,5 → 51,3 | 8/12 | 12/12 |
| Retomada | 220,5 → 208,1 | 193,9 → 104,6 | 8/12 | 12/12 |
| Cache | 21,3 → 21,7 | 29,2 → 27,9 | 4/12 | 7/12 |
| Leitura antecipada | 25,5 → 21,7 | 33,3 → 27,8 | 7/12 | 9/12 |
| Rede limitada, início | 221,6 → 217,6 | 177,9 → 76,8 | 6/12 | 11/12 |
| Rede limitada, retomada | 411,3 → 420,2 | 301,0 → 134,0 | 4/12 | 12/12 |

### Validação do áudio

As séries da comparação e da reprodução estável somam 216 aberturas entre as duas versões. A faixa correta tocou em todas. Houve sinal em 5.263 de 5.263 leituras de reprodução, sem pedidos repetidos do início do arquivo nem falta de amostras na fila de saída. O maior desvio em relação à posição esperada foi de 63,1 ms.

Em quatro aberturas adicionais da 0.3.5, simulei uma conexão encerrada, uma resposta vazia e erro HTTP 503 uma ou duas vezes. Todas retomaram a reprodução, com sinal em 60 de 60 leituras.

O uso mediano de CPU do computador durante a reprodução foi de 98,1%. Em 12 das 216 execuções, o processo de monitoramento passou mais de 250 ms sem coletar uma leitura. No intervalo entre o comando e o áudio, isso aconteceu em uma execução da 0.3.4 e em nenhuma da 0.3.5. O instante do primeiro bloco vem de dentro do aplicativo. A carga variável e o número de repetições reduzem a confiança em diferenças pequenas.

### Consumo na reprodução estável

Fiz quatro execuções por versão e por fonte. Após 11,7 s de aquecimento, medi 11 s tocando, 9 s minimizado e 7 s pausado. Esperei mais 10,75 s antes de cada medição minimizada ou pausada. As setas comparam 0.3.4 e 0.3.5. Uma leitura de 0,000% reflete a resolução do contador nesse intervalo.

| Fonte e estado | Ciclos por segundo, milhões | CPU total do PC usada pelo app | RAM privada, MiB | Comprometida, MiB |
| --- | ---: | ---: | ---: | ---: |
| Cache, tocando | 34,79 → 34,93 | 0,058% → 0,058% | 6,93 → 6,92 | 163,01 → 163,04 |
| Cache, minimizado | 29,57 → 29,33 | 0,060% → 0,043% | 2,28 → 2,24 | 162,86 → 162,93 |
| Cache, pausado | 8,71 → 8,52 | 0,021% → 0,014% | 7,25 → 7,11 | 162,83 → 162,94 |
| Servidor local, tocando | 61,54 → 49,86 | 0,138% → 0,089% | 8,32 → 8,30 | 162,76 → 164,50 |
| Servidor local, minimizado | 30,02 → 28,92 | 0,049% → 0,076% | 2,31 → 2,37 | 162,61 → 164,35 |
| Servidor local, pausado | 8,51 → 8,68 | 0,028% → 0,000% | 7,24 → 7,30 | 162,63 → 164,37 |

Com o servidor local e a janela aberta, a mediana de ciclos por segundo caiu 19,0%. Houve redução nos quatro pares. A RAM privada residente mudou menos de 0,02 MiB entre as medianas e a memória comprometida subiu 1,74 MiB. Com a janela minimizada, os ciclos caíram 3,7%. Durante a pausa subiram 2,1%.

Com a faixa inteira em cache, a diferença de ciclos com a janela aberta foi de +0,4%. As medianas de RAM privada ficaram até 0,14 MiB menores e as de memória comprometida até 0,12 MiB maiores. Os resultados variam conforme a origem da música e o estado da janela.

### Quando a espera ultrapassa três segundos

Nesta série, o pedido da música anterior ficou retido por cinco segundos depois da troca. A nova música usou os mesmos 70 ms por resposta e 1.024 KiB/s da série padrão. Nas duas últimas linhas, mantive a faixa original e atrasei cada resposta de áudio dela. Usei 3,6 s em 0:00 e 1,85 s em 2:26, com limite de 512 KiB/s. A tabela mostra medianas em milissegundos.

| Condição | Execuções por versão | Comando até o som, 0.3.4 → 0.3.5 | Variação | Abertura até o som, 0.3.4 → 0.3.5 |
| --- | ---: | ---: | ---: | ---: |
| Avançar durante a consulta ao catálogo | 3 | 5334,5 → 196,9 | −96,3% | 6194 → 1118 |
| Avançar durante a busca do endereço | 3 | 5302,9 → 196,9 | −96,3% | 6175 → 1090 |
| Avançar antes do primeiro bloco de dados | 3 | 5226,3 → 206,7 | −96,0% | 6074 → 1024 |
| Avançar depois de sete bytes | 3 | 5220,1 → 195,5 | −96,3% | 6004 → 1066 |
| Faixa lenta · Começar em 0:00 | 3 | 3687,7 → 3687,2 | −0,01% | 4537 → 4541 |
| Faixa lenta · Retomar em 2:26 | 3 | 3845,2 → 3854,7 | +0,2% | 4743 → 4713 |

Quando o atraso de cinco segundos estava na faixa anterior, as 12 trocas da 0.3.4 passaram de três segundos até o áudio. Na 0.3.5, levaram de 190 a 226 ms. A mediana das 12 trocas passou de 5,275 s para 0,197 s.

Com o atraso na própria faixa escolhida, as seis aberturas de cada versão passaram de três segundos. Em 2:26, a mediana foi 9,4 ms maior na 0.3.5. O tempo ainda depende da chegada dos dados. A mediana de ciclos de CPU até a primeira saída caiu de 2.035 para 380 milhões em 0:00 (−81,3%) e de 2.198 para 440 milhões em 2:26 (−80,0%).

Houve sinal nas 474 leituras dessas 36 aberturas adicionais. A comparação usa o horário do primeiro bloco de áudio e o limite de três segundos do aviso. A interface e o player têm contadores próprios, por isso o teste não identifica exatamente quantos quadros exibiram a mensagem.

## Primeira reprodução no executável de distribuição

O ZIP do Windows inclui o mesmo executável usado nestes ensaios. Para as verificações, cada abertura usou um perfil de convidado descartável. Não havia dados de conta nem acesso ao catálogo. A fila continha 2.048 entradas locais. As colunas de tempo vêm de dois observadores independentes e incluem o intervalo entre as leituras.

| Faixa local | Janela visível desde a abertura | Primeiro sinal desde a abertura | Primeiro sinal desde Play |
| --- | ---: | ---: | ---: |
| MP3 | 530 ms | 1.044 ms | 154 ms |
| FLAC | 575 ms | 1.060 ms | 140 ms |

Cada linha corresponde a uma abertura, dez saltos de posição e uma sequência de reprodução, minimização, pausa e retomada. O teste enviou Play depois de esperar cerca de 380 ms a partir da janela visível. O medidor de áudio identificou sinal nas 216 leituras tocando e em nenhuma das 43 leituras durante a pausa. Os números de uma única execução não servem para classificar os formatos.

### A janela pode aparecer antes de aceitar o comando da barra de tarefas

Na primeira tentativa com uma cópia FLAC de nível muito baixo, a janela abriu, mas não observei sinal em dez segundos. Uma nova abertura com uma espera maior passou. A causa dessa tentativa isolada não ficou registrada. Em outra série curta, um comando enviado 30 ms após a janela aparecer exigiu repetição.

O script de teste usa o comando do botão Play da barra de tarefas. A janela fica visível antes de o aplicativo registrar esse comando. Comparei 16 aberturas por versão, enviando o comando entre 0 e 380 ms após a janela aparecer. A seguir repeti os mesmos intervalos a partir da instalação do ícone da janela, que ocorre depois de o app registrar o comando.

| Quando começa a contagem | 0.3.4 com sinal na primeira tentativa | 0.3.5 com sinal na primeira tentativa |
| --- | ---: | ---: |
| Janela visível | 8/16 | 7/16 |
| Controles prontos | 16/16 | 16/16 |

Nas tentativas sem sinal, um segundo comando iniciou a reprodução. A mediana até detectar o ícone, a partir da janela visível, foi de 106 ms na 0.3.4 e 96 ms na 0.3.5. A checagem do ícone passou a fazer parte do teste local. O simulador de rede já fazia essa checagem. Essa diferença mostra o efeito de antecipar um comando sintético. Não mede cliques de pessoas em um botão que ainda não foi criado.

Também passei o executável de distribuição pelo script atualizado com a mesma cópia FLAC de nível baixo. O medidor registrou o primeiro sinal em 853 ms desde a criação do processo. O script detectou sinal em 108 leituras durante a reprodução, nenhuma em 22 durante a pausa, e conferiu os dez saltos e a retomada.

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

Na rolagem, os ciclos por segundo caíram 12,3%. Com a lista parada, subiram 4,6%. As 492 leituras de áudio tinham sinal e nenhuma das 12.652 verificações encontrou a fila do dispositivo vazia. O PC estava sob carga. A comparação com capas abaixo usa a revisão final.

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

Com a janela maximizada em 1.920 × 1.009 e a fila aberta, alternei duas execuções de cada versão. A lista tem 2.048 entradas do mesmo MP3 com capa embutida. Cada abertura incluiu dez saltos de posição, 40 movimentos de rolagem, minimização, pausa e retomada. As setas comparam 0.3.4 e 0.3.5.

| Estado | Milhões de ciclos/s | CPU total do PC usada pelo app | RAM privada, MiB | Comprometida, MiB |
| --- | ---: | ---: | ---: | ---: |
| Tocando | 28,41 → 25,40 | 0,029% → 0,023% | 11,73 → 10,78 | 177,38 → 175,79 |
| Rolando a lista | 575,05 → 525,75 | 1,069% → 1,029% | 14,51 → 13,92 | 178,56 → 177,53 |
| Minimizado | 21,71 → 20,93 | 0,035% → 0,023% | 1,64 → 1,64 | 178,19 → 176,48 |
| Pausado | 11,68 → 11,66 | 0,000% → 0,016% | 8,88 → 8,85 | 178,28 → 176,58 |

Houve sinal nas 492 leituras durante a reprodução e nenhuma das 17.642 verificações encontrou a fila do dispositivo vazia. O menor nível observado foi de 20,0 ms.

Nas duas aberturas da 0.3.5, a janela pediu a reserva de 608 elementos. Com a lista parada e a música tocando, as medianas caíram 10,6% em ciclos por segundo, 0,95 MiB em RAM privada e 1,59 MiB em memória comprometida. Na rolagem, caíram 8,6%, 0,59 MiB e 1,03 MiB, respectivamente. As diferenças de pausa e minimização foram menores nos ciclos. As duas execuções por versão e a carga elevada e variável do PC limitam a precisão dessa comparação.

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

A compilação do Windows usa o código de `1e70b44`, com os números de versão já no repositório. Os pacotes de teste instrumentados ficaram separados. O instalador NSIS e o ZIP da versão foram extraídos e comparados com a pasta compilada. Os seis arquivos coincidiram byte a byte.

| Componente do Windows | 0.3.4 em bytes | 0.3.5 em bytes | Diferença em bytes |
| --- | ---: | ---: | ---: |
| Bloodify.exe | 5.116.928 | 5.115.904 | −1.024 |
| Pasta do aplicativo | 5.386.652 | 5.385.628 | −1.024 |
| ZIP | 2.620.259 | 2.617.220 | −3.039 |
| Instalador | 2.293.278 | 2.292.014 | −1.264 |

Os tamanhos são de arquivos, sem arredondamento por setor de disco, desinstalador ou dados da conta. O instalador encolheu 0,055%. A pasta do programa encolheu 0,019%.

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

Os testes de regressão do player, da fila, da janela, das respostas de rede e dos decodificadores fazem parte do código.

```powershell
blood test app/bloodify app/wire librespot soloist sound vorbis visuals/ear_tests.blood visuals/flash_tests.blood visuals/visual_tests.blood --timeout 480
```

### Medir a abertura normal no próprio PC

O [medidor de primeiro som](../scripts/first-sound-windows.py) observa o aplicativo instalado. Ele usa as mesmas dependências Python do teste local, incluindo `psutil`. Feche o Bloodify, rode o comando e espere a mensagem `Ready`. Abra o app normalmente e inicie a reprodução que deseja testar.

```powershell
& $py scripts\first-sound-windows.py
```

O campo `process_to_first_observed_signal_ms` mede da criação do processo ao primeiro sinal positivo observado nas sessões do Bloodify na saída padrão do Windows. **Inclui o tempo que você levou para escolher a música.** O campo `last_observed_silence_ms` indica quando houve uma leitura anterior com nível zero. Pode ficar vazio se já havia áudio quando o medidor encontrou a sessão. A frequência das leituras, a carga do PC e o silêncio no começo da faixa influem no resultado.

O script também mostra o tempo de CPU acumulado do processo e o total de memória residente nessa leitura. Não aciona o player, não registra comandos nem grava áudio. Sai sozinho depois da primeira medição ou ao fim de 90 segundos. Para a versão portátil, acrescente `--exe` e o caminho do executável. Para comparar ensaios, use a mesma posição, faixa e saída de áudio. Registre em separado se a música já estava em cache e se foi a primeira seleção após abrir.
