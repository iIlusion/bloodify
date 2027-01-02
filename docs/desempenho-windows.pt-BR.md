# Desempenho do Bloodify no Windows

Comparei o [commit de partida do fork](https://github.com/iIlusion/bloodify/commit/70190ec73f760d698406dbf3dc74762f3e99da4f) com a árvore local do mesmo repositório. O objetivo foi consumir menos CPU, RAM e espaço em disco mantendo o áudio, a fila, as letras e os recursos visuais.

## Volume e busca na versão 0.3.6

**Antes de voltar a tocar, reduza o volume no Bloodify se usava o controle no máximo.** No Windows, o Soloist pode sair por um dispositivo 7.1 mesmo que o Bloodify esteja em uma saída estéreo. Nesse caso, ao solicitar a captura em estéreo, o Windows combinava os oito canais. A música só ocupava os dois canais frontais e chegava cerca de 13,5 dB mais baixa.

A captura destinada à reprodução agora solicita oito canais e copia apenas o par frontal para o mesmo buffer estéreo. Se o Windows recusar o formato, o app abre uma nova sessão estéreo. O ajuste não aumenta o ganho geral nem altera o mixer do sistema.

Medi a amplitude RMS de um sinal de teste conhecido, com o controle do player no máximo. Os valores são frações da amplitude original, antes de qualquer processamento pelo dispositivo de saída.

| Saída de origem | Captura anterior, esquerdo / direito | Nova captura, esquerdo / direito |
|---|---:|---:|
| Estéreo | 99,98% / 99,85% | 99,93% / 99,84% |
| 7.1 | 21,18% / 21,16% | 99,93% / 99,84% |

Também conferi os níveis a 50%, 10% e em silêncio. O [teste de captura](../sound/win/tests/tap.c) verifica a separação dos canais, a passagem pelo fim do buffer e a proteção contra um salto de nível. A medição isola a perda na captura. Normalização, equalização e saídas diferentes ainda podem afetar a comparação com o Spotify.

Na busca, selecionar uma música avulsa deixa de colocar todos os resultados na fila. Em oito execuções alternadas de 25 segundos com 60 resultados locais, o arquivo de estado passou de 19.108 para 1.156 bytes após o clique, antes de chegar qualquer sugestão. A mediana de ciclos por segundo durante a reprodução foi de 24,87 para 23,25 milhões. A memória privada passou de 7,28 para 7,39 MiB. Nenhuma execução ficou sem áudio por falta de dados. Esses números descrevem a busca com arquivos locais e não medem o processamento do Spotify.

### CPU durante a captura do Soloist

O Bloodify consultava todas as saídas de áudio e procurava os processos do Soloist a cada dois segundos. Em uma máquina com 14 saídas, essa consulta levava 23,1 ms na mediana. Conferir o volume de uma única sessão já conhecida levou 0,08 ms na mesma máquina.

Quando só há uma sessão ativa, o app confere seu estado e volume a cada dois segundos e repete a busca completa a cada 30 segundos. Ele volta à busca completa se a sessão parar, se o volume mudar, se o Windows indicar erro ou se o sinal recebido vier mais alto que o esperado. Com várias sessões, preserva a verificação de todas as saídas. Ao fechar, restaura as sessões do auxiliar antes de liberar os recursos.

Para medir só essa mudança, comparei duas compilações com a mesma correção de volume. Um processo de teste enviou um sinal sintético estéreo à saída 7.1 em uma sessão temporária. Outro processo, com a rotina de captura do Bloodify, leu o sinal e conferiu os níveis dos dois canais. Medi os ciclos da thread de captura do Windows por 32 segundos após o aquecimento, em quatro rodadas na ordem anterior, nova, nova, anterior.

| Rotina | Milhões de ciclos/s na primeira rodada | Na segunda rodada | Média |
|---|---:|---:|---:|
| Busca completa a cada 2 s | 31,66 | 30,06 | 30,86 |
| Conferência da sessão ativa | 7,80 | 7,82 | 7,81 |

**A captura usou 74,7% menos ciclos** e manteve a amplitude RMS em 99,9% da referência nas quatro rodadas. O resultado mede apenas a thread de captura. O ganho no processo inteiro depende da máquina e do número de saídas de áudio. Em um teste separado com duas sessões temporárias, conferi a troca de nível, a parada e a retomada, a detecção da segunda saída e a restauração dos volumes.

## O que muda na versão 0.3.4

O ganho mais perceptível foi voltar ao meio de uma faixa. O player passou a buscar a posição salva sem baixar e decodificar todos os minutos anteriores. Comparei a versão 0.3.3 com cópias instrumentadas do fork durante o desenvolvimento da 0.3.4. O instalador distribuído não contém a instrumentação de teste.

### Primeira música

Usei uma faixa instrumental de teste de 8:06 em Ogg Vorbis e uma sessão simulada com 360 ms de espera. A cada abertura, o próprio Bloodify recebeu os dados de um servidor HTTP local, fez a busca, decodificou e enviou o som à saída de áudio do Windows. A tabela mostra a mediana de quatro aberturas por versão em cada cenário, com ordem alternada. Os tempos terminam no primeiro sinal detectado na sessão de áudio do processo. **A autenticação e os servidores do Spotify ficam fora do teste.** O tempo na conta de cada pessoa pode variar.

Por padrão, o servidor liberou o áudio a partir do Play, com 70 ms por resposta e 1.024 KiB/s compartilhados entre as leituras. A conexão lenta usou 110 ms e 320 KiB/s. Na segunda codificação, usei 85 ms e 768 KiB/s. A rápida usou 10 ms e vazão livre. Nos dois últimos cenários, permiti que o app preparasse a faixa antes do clique. O cenário de cache usou só o disco para o áudio.

| Cenário | Do Play ao áudio, antes → depois | Diferença | Da abertura ao áudio, antes → depois | Dados enviados até o áudio, antes → depois |
|---|---:|---:|---:|---:|
| Retomada em 2:26 | 4195,4 → 213,2 ms | 94,9% menos | 5238,5 → 1024,9 ms | 3624,0 → 76,0 KiB |
| Do início da faixa | 141,7 → 117,0 ms | 17,4% menos | 957,1 → 843,2 ms | 64,0 → 40,0 KiB |
| Retomada em conexão lenta | 11410,7 → 416,5 ms | 96,4% menos | 12247,7 → 1149,0 ms | 3596,0 → 72,0 KiB |
| Retomada com outra codificação | 2756,4 → 253,8 ms | 90,8% menos | 3555,0 → 1037,5 ms | 1880,0 → 64,0 KiB |
| Do início em conexão rápida | 73,5 → 70,9 ms | 3,6% menos | 977,4 → 965,8 ms | 576,0 → 576,0 KiB |
| Faixa no cache local | 56,5 → 36,5 ms | 35,5% menos | 1011,4 → 945,8 ms | 0,0 → 0,0 KiB |
| Com preparação ao abrir | 3375,8 → 37,7 ms | 98,9% menos | 4283,1 → 877,9 ms | 3588,0 → 149,6 KiB |
| Do início com preparação | 39,7 → 39,1 ms | 1,7% menos | 955,9 → 982,3 ms | 292,0 → 64,0 KiB |

Nas 64 aberturas, 64 passaram em todos os critérios. O monitor registrou 1.186 amostras com sinal entre 1.186 verificações em reprodução. O contador de falta de áudio registrou 0 quadros ausentes. A mediana de uso de CPU do computador ficou em 100,0% durante a fase de reprodução, incluindo os outros processos.

Em 2:26, na conexão padrão, o tempo mediano desde o Play até a entrega do primeiro bloco com sinal ao Windows, com a saída já iniciada, passou de 4,17 s para 207 ms. A diferença até a detecção pelo medidor inclui a frequência de amostragem do teste e a saída de áudio. Os resultados a partir de 0:00 com preparação variaram pouco e o tempo total desde a abertura chegou a subir. Diferenças pequenas precisam de mais repetições.

### Tamanho dos pacotes do Windows

| Arquivo ou pasta | 0.3.3 em bytes | 0.3.4 em bytes | Variação |
|---|---:|---:|---:|
| Programa, fontes e licenças | 5.532.831 | 5.386.652 | −2,64% |
| Executável | 5.080.064 | 5.116.928 | +0,73% |
| ZIP portátil | 2.797.042 | 2.620.259 | −6,32% |
| Instalador | 2.308.561 | 2.293.278 | −0,66% |

Os pacotes foram gerados localmente a partir de cada versão. A pasta não inclui o desinstalador. O executável cresceu 36.864 bytes. A redução de arquivos de fonte compensou esse aumento.

### Consumo durante a reprodução

A série a seguir é uma medição intermediária com arquivos locais, útil para comparar o impacto de cada cenário. O conjunto residente varia bastante com a pressão de memória do Windows. Em repouso o custo em ciclos subiu. Nenhuma das porcentagens representa o uso do PC inteiro.

Valores de antes → depois. As variações com sinal positivo indicam aumento. A CPU está em milhões de ciclos por segundo e a memória em MiB. Em cada fase calculei a mediana entre execuções da mesma versão. Cada medição de RAM já é a mediana das amostras da fase.

| Cenário | CPU | Variação | RAM privada | Variação | RAM total | Commit |
|---|---:|---:|---:|---:|---:|---:|
| MP3 estéreo | 35,05 → 20,74 | −40,8% | 10,38 → 7,47 | −28,0% | 18,76 → 15,96 | 165,34 → 157,34 |
| Fila com 2.048 músicas | 38,94 → 23,43 | −39,8% | 12,92 → 9,21 | −28,7% | 21,34 → 17,36 | 182,70 → 165,70 |
| MP3 em repouso | 4,04 → 5,03 | +24,5% | 0,54 → 0,53 | −1,5% | 1,58 → 1,51 | 164,31 → 156,30 |
| MP3 minimizado | 18,12 → 17,33 | −4,4% | 4,74 → 1,93 | −59,3% | 8,72 → 5,85 | 165,38 → 157,39 |
| Início já minimizado | 329,04 → 18,25 | −94,5% | 12,13 → 3,50 | −71,1% | 19,11 → 7,12 | 183,50 → 164,68 |
| Fila minimizada | 18,98 → 17,39 | −8,4% | 5,07 → 2,25 | −55,6% | 10,45 → 7,58 | 182,64 → 165,89 |

## Como medi

Usei o Windows 11 x64, compilação 26200, com Ryzen 7 5700X, 32 GB de RAM e GeForce RTX 2060. Usei Blood 0.0.26 e LLVM 19.1.7 com otimização de lançamento. As duas versões medidas com o app aberto têm um identificador de instância para testes e imprimem os contadores de áudio após a saída da thread do dispositivo. Isso permite manter o Bloodify instalado e a conta da pessoa intactos. Cada execução começa com um perfil temporário de convidado. Nos testes de reprodução usei uma área de trabalho separada do Windows, sem trocar a tela da pessoa. Registrei o foco da janela e o estado minimizado em cada amostra.

A música usada é um instrumental original de teste. O caso principal usa MP3 estéreo de 44,1 kHz a 320 kbit/s. O app é aberto em janela de 1.280 × 820, com volume interno em 14%. A medição de reprodução só começa depois de detectar sinal na sessão WASAPI do processo e aguardar o aquecimento. O script verifica a resposta da janela, o áudio enquanto toca, o silêncio em pausa, a retomada, a posição gravada e a saída do processo.

- **CPU** indica milhões de ciclos por segundo de tempo decorrido, medidos com [QueryProcessCycleTime](https://learn.microsoft.com/en-us/windows/win32/api/realtimeapiset/nf-realtimeapiset-queryprocesscycletime) em todas as threads do processo. Quanto menor, melhor. O número varia com o processador, a frequência, o driver e outras cargas. O relatório bruto também contém tempo de CPU em porcentagem de um núcleo. A resolução de `GetProcessTimes` torna essa porcentagem instável em fases curtas.
- **RAM privada** é a mediana de `PrivateWorkingSetSize`, a parte da memória física residente exclusiva do processo. **RAM total** usa `WorkingSetSize` e inclui páginas compartilhadas. O Windows pode retirar páginas do conjunto residente e trazê-las de volta quando necessário.
- **Commit** usa `PrivateUsage`, a memória virtual privada comprometida. **Pico** usa `PeakWorkingSetSize` desde que o processo começou, inclusive a criação da janela e a inicialização do driver. Uma janela minimizada com pouca RAM residente pode ter commit alto. A limpeza do conjunto residente após inatividade já existia na versão de partida.
- **Condições do PC** aparecem no JSON. `min_free_ram_mib` é o mínimo de RAM física disponível, `min_commit_headroom_mib` é a menor margem de memória comprometida disponível ao processo e `max_interval_s` é o maior intervalo de coleta. Essas medidas ajudam a identificar falta de memória e atrasos na coleta. O campo `system_busy_pct` indica a fração de tempo em que a CPU do PC esteve ocupada durante a fase. Uso a diferença dos contadores de [GetSystemTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getsystemtimes), descontando o tempo ocioso. Isso inclui os outros processos. Em um computador com mais de 64 processadores lógicos essa API cobre apenas o grupo principal da thread que faz a consulta.
- **Tamanho** soma os bytes de todos os arquivos entregues, com fontes e licenças. A pasta de desenvolvimento, os arquivos pessoais, o cache de músicas e o espaço temporário da compilação ficam fora da soma. Um MiB equivale a 1.048.576 bytes.
- **Sinal** conta amostras de áudio acima de zero. Isso detecta uma reprodução silenciosa ou interrompida por tempo suficiente para ser observada. O teste exige também que o contador de faltas de áudio e o total de quadros faltantes no buffer do aplicativo fiquem em zero. Isso não mede problemas posteriores, como falhas de um fone Bluetooth. Comparei à parte os valores das amostras PCM.

Os valores de CPU se referem ao processo do Bloodify. O servidor de áudio, a carga da GPU, a VRAM e o restante do sistema ficam fora da conta. O teste cobre arquivos locais e a reprodução do cliente em modo convidado. A conta Premium, a transmissão do catálogo, o Jam pela rede, a troca física de dispositivo e a execução em macOS e Linux precisam de validação nos ambientes correspondentes.

## O que melhorou em cada operação

Estes ensaios comparam versões consecutivas de uma rotina, em séries alternadas na mesma máquina. São medições isoladas para decidir o que manter. Elas têm unidades e cargas de trabalho diferentes e não devem ser somadas nem aplicadas como porcentagens ao processo inteiro. As entradas de música e os perfis de biblioteca são de teste.

| Operação isolada | Antes | Depois | Redução |
|---|---:|---:|---:|
| MP3 de 180 s, abrir e ler os primeiros 2.048 quadros | 25,20 milhões de ciclos | 3,55 milhões | 85,9% |
| MP3 de 540 s, abrir e ler os primeiros 2.048 quadros | 74,25 milhões de ciclos | 3,35 milhões | 95,5% |
| MP3 de 540 s, primeiro salto | 48,63 milhões de ciclos | 25,83 milhões | 46,9% |
| MP3 de 540 s, saltos seguintes | 75,25 milhões de ciclos | 4,55 milhões | 94,0% |
| FLAC estéreo a 48 kHz, decodificar e converter para 44,1 kHz | 410,76 ciclos por quadro | 121,45 ciclos | 70,4% |
| WAV PCM estéreo 16 bits, 48 kHz, decodificar e converter | 80,93 ciclos por quadro | 43,64 ciclos | 46,1% |
| WAV PCM estéreo 16 bits, 44,1 kHz, decodificar | 22,38 ciclos por quadro | 3,85 ciclos | 82,8% |
| WAV PCM estéreo 24 bits, 44,1 kHz, decodificar | 35,29 ciclos por quadro | 6,71 ciclos | 81,0% |
| MP3 mono a 44,1 kHz, conversão para dois canais | 54,83 ciclos por quadro | 44,68 ciclos | 18,5% |
| FLAC mono a 44,1 kHz, conversão para dois canais | 56,17 ciclos por quadro | 43,57 ciclos | 22,4% |
| FLAC 5.1 a 44,1 kHz, mixagem para estéreo | 133,97 ciclos por quadro | 91,29 ciclos | 31,9% |
| FLAC 5.1 a 48 kHz, mixagem e conversão de frequência | 198,72 ciclos por quadro | 152,88 ciclos | 23,1% |
| M4A ALAC estéreo a 48 kHz com saída de 32 bits | 643,47 ciclos por quadro | 618,85 ciclos | 3,8% |
| M4A AAC estéreo a 44,1 kHz, amostra curta | 445,09 ciclos por quadro | 450,94 ciclos | Aumento de 1,3% |
| Vorbis, soma das medianas de 10 arquivos, de mono até 6 canais | 1.139,94 milhões de ciclos | 942,37 milhões | 17,3% |
| Equalizador, quatro configurações | 2.074,81 milhões de ciclos | 1.775,07 milhões | 14,4% |
| Capas em memória, 600 mil leituras, 300 mil marcas de uso e 150 mil consultas de cor | 374,01 milhões de ciclos | 184,86 milhões | 50,6% |

O leitor de MP3 monta o índice de saltos conforme a necessidade. O conversor usa AVX2 para processar vários quadros de uma vez e preserva a ordem das operações por canal. Comparei mais de 72 milhões de quadros PCM de 35 arquivos com o commit de partida. A bateria inclui canais de 1 a 8, arquivos de 22,05 a 192 kHz, o início e o fim de faixas e saltos em posições variadas. Uma segunda bateria de 10 MP3 incluiu taxa variável, arquivo sem cabeçalho Xing e metadados longos. Os blocos comparados coincidiram nas duas baterias. Uma comparação de 14 M4A, antes e depois da conversão de PCM compartilhada, também deu amostras idênticas. O custo de AAC estéreo variou pouco e em alguns casos aumentou. Para AAC a 48 kHz, a medição curta foi de 525,55 para 526,16 ciclos por quadro e a de três minutos foi de 592,40 para 575,09. Nos dez arquivos Vorbis, houve 80 tentativas de salto por arquivo. As verificações de posição e saída coincidiram com a referência, inclusive perto do fim dos arquivos. As assinaturas das amostras do equalizador também coincidiram.

Na primeira mudança no Vorbis, o decodificador passou a usar a saída do bloco como um dos dois espaços de cálculo da transformada. A última etapa combina as rotações com a distribuição das amostras. Com uma rodada de aquecimento e cinco rodadas medidas por arquivo, cada uma com cinco decodificações, a soma das medianas caiu de 1.196,83 para 989,52 milhões de ciclos. A versão intermediária usava 1.079,49 milhões. Descartei outra alteração no cálculo da curva espectral, que usou 1.016,36 milhões.

Na rodada seguinte, reaproveitei também o espaço que recebe os resíduos entrelaçados e, depois, a saída PCM. A transformada dispensa a área temporária que restava. Para janelas de 2.048 e 8.192 amostras, as duas mudanças juntas poupam respectivamente 8 e 32 KiB por decodificador. A soma das medianas ficou em 1.139,94 milhões de ciclos na referência, 946,55 após a primeira mudança e 942,37 após a segunda. Outra versão, com uma cópia extra em alguns blocos, usou 951,20 milhões. As saídas PCM dos dez arquivos coincidiram byte a byte. O teste de 80 saltos por arquivo registrou as mesmas limitações da referência na última página de alguns arquivos.

Nas rodadas seguintes, os leitores de MP3 e FLAC passaram a reaproveitar o arquivo aberto para identificar o formato. Com o MP3 de 180 s, abrir e entregar os primeiros 2.048 quadros caiu de 2,22 para 1,89 milhão de ciclos. No MP3 de taxa variável, passou de 2,12 para 1,78 milhão. Os dois lados desta comparação já tinham o índice sob demanda. No FLAC estéreo de 48 kHz, a leitura contínua variou pouco, de 102,62 para 102,80 ciclos por quadro, e o primeiro salto passou de 0,96 para 1,21 milhão de ciclos. Mantive o bloco padrão de leitura para evitar reservar mais memória por decodificador.

Na verificação dessa mudança, 72.268.126 quadros de 35 arquivos, incluindo leituras após saltos, coincidiram bit a bit com os da versão de partida. Além disso, abri e fechei arquivos válidos e inválidos em três séries de 1.800 operações. No início e no fim de cada série o Windows registrou 200 identificadores de recursos abertos no processo de teste. Também verifiquei nomes Unicode, FLAC precedido de duas etiquetas ID3 e renomeação durante a reprodução.

Em outra rodada, reaproveitei os coeficientes do filtro em posições espelhadas, desde que as distâncias fossem exatamente opostas. A soma de normalização segue a ordem original. A leitura dos coeficientes passou a usar um vetor de oito valores por vez. Para um WAV estéreo de 48 kHz, a mediana de leitura caiu de 57,98 para 50,64 ciclos por quadro nessa rodada. No MP3 estéreo de 48 kHz, caiu de 108,59 para 101,80. São comparações entre versões intermediárias, com a mesma entrada. Elas não se somam às reduções da tabela.

Conferi os 10.991.962 coeficientes em 34 frequências, de 8 kHz a 1 MHz, contra o cálculo direto. A rodada ampliada de reprodução e saltos comparou 96.877.808 quadros de 73 arquivos com o commit de partida, sem diferença de amostras. O teste permanente em [wave.c](../sound/win/tests/wave.c) verifica todas as fases e o preenchimento das leituras vetoriais em dez frequências.

A versão seguinte passa a ler pares de posições do filtro e a converter o MP3 de 16 bits diretamente no destino estéreo. Medi a thread de leitura em dez passagens por arquivo após aquecimento. O WAV estéreo de 96 kHz passou de 150,55 para 102,09 ciclos por quadro e o MP3 de 22,05 kHz, de 91,50 para 72,72. Para MP3 de 48 kHz houve uma pequena alta, de 99,16 para 100,51. A comparação com os 73 arquivos foi repetida depois desta mudança, incluindo os saltos, com os mesmos valores PCM.

Em outra rodada, para frequências próximas de 44,1 kHz, passei a calcular apenas os dois pontos de partida dos oito quadros de saída e onde há um salto na leitura. O compilador agrupa também duas iterações do filtro. Comparei quatro alternativas em ordem alternada, com 16 leituras medidas após o aquecimento e até cerca de 900 mil quadros por leitura. A tabela mostra os ciclos por quadro da thread de leitura, antes e depois dessa rodada.

| Entrada | Antes | Depois |
|---|---:|---:|
| WAV estéreo de 48 kHz | 46,62 | 42,04 |
| MP3 estéreo de 48 kHz | 101,62 | 95,54 |
| FLAC estéreo de 48 kHz | 110,48 | 98,36 |
| FLAC 5.1 de 48 kHz | 481,78 | 465,75 |
| WAV de 22,05 kHz | 48,61 | 49,22 |
| WAV de 32 kHz | 54,35 | 54,66 |
| WAV de 96 kHz | 108,64 | 109,79 |
| FLAC estéreo de 192 kHz | 444,12 | 412,99 |

O ganho foi mais consistente nos 48 kHz. Algumas taxas mostraram pequenas altas. A biblioteca de teste cresceu 1.024 bytes. Voltei a conferir os 96.877.808 quadros dos 73 arquivos após escolher a variante. As saídas coincidiram bit a bit com o código de partida.

O leitor direto de WAV usa os tamanhos dos blocos RIFF e limita a leitura ao trecho de áudio. Aceita PCM de 8, 16, 24 e 32 bits e ponto flutuante de 32 bits, mono e estéreo. Layouts de canais especiais e outros formatos passam pelo Media Foundation. O leitor reserva os blocos de leitura antecipada à medida que precisa deles, com limite de 576 KiB. A tabela compara o leitor via Media Foundation com o leitor direto, contando todas as threads. Em ambos já havia conversão vetorizada. A versão nova também evita combinar duas leituras quando quatro quadros consecutivos podem ser lidos de uma vez. A mediana para abrir e ler os primeiros 2.048 quadros do WAV de 48 kHz caiu de 4,97 para 1,23 ms. Comparei ainda 22 WAVs, incluindo blocos de tamanho ímpar e metadados depois dos dados. As amostras e os metadados coincidiram nos 22. Os testes nativos cobrem limites de blocos, truncamento durante a leitura, último quadro e formatos que precisam do leitor do Windows.

No ajuste final dos leitores locais de MP3, FLAC e WAV, o leitor passa a conservar apenas a janela necessária para o próximo cálculo do filtro. Uma faixa que precisa de conversão de frequência e usa o decodificador direto fica com 32 KiB a menos de área de leitura. A preparação do filtro reutiliza essa janela antes da primeira amostra. Os tamanhos estáticos da pilha informados pelo Clang com `-O2 -fstack-usage` passaram de 12.072 para 520 bytes em `sm_file_open` e de 9.016 para 3.896 em `stereo`. São funções executadas em momentos diferentes. Esses valores não se somam à economia de RAM do processo.

Após a mudança conferi de novo os 96.877.808 quadros dos 73 arquivos e a saída permaneceu idêntica. O [teste de leitura](../sound/win/tests/wave.c) também comparou leituras de 1 a 2.048 quadros e 49 saltos por taxa com a mesma faixa inteira em memória, em seis frequências entre 8 e 192 kHz.

### Por que aparecia “Waiting for Spotify…”

O aviso na [barra do player](../app/bloodify/draw/bar.blood) aparecia enquanto faltava uma confirmação de início. O mesmo aviso podia cobrir a conexão, a abertura da faixa, a busca da posição salva e a entrega do áudio. Mantive a indicação de espera. As mudanças reduzem o trabalho antes do primeiro som.

1. **Abrir o app.** O Bloodify lê a última seleção antes da biblioteca inteira. A thread de conexão pode começar enquanto o app restaura a biblioteca. O player só recebe a seleção confirmada e a prepara em pausa. Uma leitura do catálogo serve para a dica inicial e para uma consulta da mesma faixa no mesmo dia. O app reavalia região, disponibilidade, conteúdo explícito e qualidade com os dados da sessão.
2. **Receber o Play.** A biblioteca trata o pedido do player enquanto aguarda a resposta do perfil, da página inicial, de músicas curtidas e de páginas de playlists. As demais operações conservam a ordem. A consulta em andamento aproveita os bytes que já chegaram. Um pedido de espera do servidor continua valendo para a próxima consulta sujeita a esse limite.
3. **Retomar a posição.** Uma retomada longe do início podia ler o trecho inteiro até o ponto salvo. O [decodificador](../vorbis/vorbis.blood) lê os cabeçalhos, estima uma faixa de bytes próxima ao destino e usa as posições das páginas Ogg para confirmar a amostra exata. Se necessário, recua e lê outra página. [O player](../app/bloodify/player.blood) pode preparar a saída do Windows durante a espera pelos dados após um Play explícito.
4. **Aproveitar o cache.** A abertura em streaming reutiliza o primeiro bloco conferido e valida os demais à medida que entram no player. Uma gravação na fila pode fornecer seus próprios bytes. A leitura antecipada no Windows usa até dois blocos de 64 KiB à frente. Se um bloco estiver atrasado, o player desconta da espera uma estimativa conservadora do tempo de áudio disponível. Uma falha de integridade segue o caminho normal de recuperação.
5. **Controlar o consumo em pausa.** Restaurar a faixa sem dar Play limita a antecipação de dados. A leitura que preenche o restante do arquivo volta a funcionar com a reprodução. O Windows pode reaproveitar uma thread com [TrySubmitThreadpoolCallback](https://learn.microsoft.com/en-us/windows/win32/api/threadpoolapiset/nf-threadpoolapiset-trysubmitthreadpoolcallback). [CallbackMayRunLong](https://learn.microsoft.com/en-us/windows/win32/api/threadpoolapiset/nf-threadpoolapiset-callbackmayrunlong) sinaliza que uma resposta pode demorar.

#### O que conferi em cada parte

Os números abaixo comparam etapas intermediárias da otimização. Os dois lados de cada ensaio usam a mesma carga. Os testes de rede usam o servidor local.

- **Tempo de conexão.** Num perfil grande, a mediana até iniciar a conexão de teste caiu de 48 para 2,8 ms. O controle com uma fila grande passou de 77,5 para 39,6 ms. Esses intervalos terminam no início da conexão. O tempo para o servidor aceitar a sessão vem depois.
- **Biblioteca.** Quando uma consulta de página levou 1,6 s, atender o player durante a leitura reduziu a mediana da retomada em 2:26 de 1.145,9 para 223,8 ms em duas execuções por versão. A espera de um segundo solicitada por uma resposta HTTP 429 ainda bloqueava o primeiro Play. Com o prazo controlado pela thread da biblioteca, o tempo caiu de 1.307,7 para 224,6 ms em quatro execuções por versão. Ao começar a música do zero, caiu de 1.208,7 para 120,2 ms. A biblioteca sempre aguardou pelo menos o segundo solicitado e entregou as três páginas, em ordem.
- **Playlists extensas.** Em quatro execuções por versão e condição, a mediana do Play até a detecção de sinal passou de 1.561 para 242 ms com uma playlist de 250 músicas. Com 8.321 músicas, caiu de 2.286 para 219 ms ao retomar em 2:26 e de 2.200 para 123 ms ao iniciar do zero. Atrasos injetados de 1.580 ms na lista curta e 1.180 ms nas páginas seguintes da longa. No ensaio com mudança de revisão durante a leitura de 8.440 músicas, a biblioteca refez a consulta e entregou 8.440 entradas em cada ensaio. A mediana passou de 2.349 para 245 ms. A versão intermediária obteve 18 respostas, duas além das 16 previstas pela verificação da nova versão. O lote menor detectou a mudança antes e poupou duas respostas por execução. Houve sinal nas 1.096 verificações das 32 partidas. No teste com retomada da lista de 8.321 músicas, o consumo mediano na janela curta da reprodução simultânea com o carregamento subiu de 61,7 para 70,7 milhões de ciclos por segundo.
- **Busca Vorbis.** Comparei 12 codificações de teste com uma decodificação contínua, incluindo o fim da música e trechos de bitrate variável. A posição e os valores binários das amostras coincidiram nas 6.912 buscas por versão. Reduzir a margem de leitura em relação à primeira implementação da busca direta baixou a média de 118,9 para 92,3 KiB nas 3.072 buscas com blocos de 16 KiB. No percentil 95, a leitura passou de 208 para 176 KiB. O número médio de saltos subiu de 1,28 para 1,36. Com leituras variáveis, a média caiu de 101,8 para 74,8 KiB nos 2.304 testes com limite de 8 KiB e de 96,4 para 69,3 KiB nos 1.536 com limite de 1 KiB.
- **Faixa restaurada em pausa.** Em duas aberturas por ajuste, após cinco segundos sem Play na posição 2:26, o servidor havia enviado em mediana 543,6 KiB com a antecipação maior, 159,6 KiB com pedidos de até 128 KiB e 96 KiB com pedidos menores. O tempo após o Play foi de 32,2, 40,4 e 59,3 ms, respectivamente. Escolhi o limite intermediário. Esses volumes incluem o cabeçalho e as leituras que precedem a posição solicitada.
- **Disco lento.** Na faixa de maior bitrate, atrasei em 1,7 s uma das leituras de 64 KiB. Na retomada em 2:26, sem a proteção, os dois ensaios com a terceira leitura atrasada perderam ao todo 80.668 quadros de áudio. Com a reserva ajustada, a mediana até o som ficou em 1.349 ms quando o terceiro bloco atrasou e 88 ms quando o quarto atrasou, com quatro partidas por caso. Não houve perda de quadros nessas oito partidas. Uma demora superior à reserva ainda pode interromper a música.
- **Transporte.** O ensaio WinHTTP verificou 1.728 respostas completas com GET e POST, além do cancelamento de pedidos em andamento. Os dados chegaram byte a byte como esperado, inclusive respostas maiores que 256 KiB. A alteração que libera os parâmetros do pedido antes de consumir toda a resposta não apresentou uma redução consistente de CPU.

#### Capas na abertura da biblioteca

A interface usa uma ou quatro imagens para representar playlists sem capa própria. Para escolher as imagens, agora basta ler os campos de capa do registro de cada música ou episódio. A busca para assim que encontra a quarta imagem distinta. Uma playlist longa que só tem um álbum mantém a imagem escolhida até a revisão mudar.

No ensaio isolado, cada lote traz seis playlists com metadados sintéticos, episódios e registros ausentes. Alternei a rotina anterior e a nova no mesmo processo e comparei a ordem e o conteúdo de todas as URLs. Os resultados coincidiram em 137.088 avaliações de playlists. A tabela mostra a mediana de oito medições por rotina e cenário, em microssegundos por lote. Excluí rede, download, decodificação das imagens e desenho.

| Faixas por playlist | Ciclo de capas | Antes (µs) | Depois (µs) | Redução |
|---:|---:|---:|---:|---:|
| 12 | 1 | 311,0 | 134,0 | 56,9% |
| 12 | 4 | 308,4 | 48,7 | 84,2% |
| 12 | 17 | 334,3 | 46,0 | 86,2% |
| 100 | 1 | 3.422,4 | 1.066,1 | 68,8% |
| 100 | 4 | 3.426,6 | 46,1 | 98,7% |
| 100 | 17 | 3.153,4 | 43,5 | 98,6% |

### Fila de saída do Windows

Comparei três formas de alimentar o dispositivo com o mesmo MP3 local e o restante do código em uma versão intermediária. Fiz três execuções por opção, alternando a ordem. Cada execução incluiu uma fase com a janela aberta e outra minimizada, de 26 ou 30 segundos cada. Usei os ciclos de cada thread para distinguir a saída de áudio do restante do processo. Os valores da tabela são medianas em milhões de ciclos por segundo.

| Funcionamento | Saída de áudio | App tocando | Saída minimizada | App minimizado |
|---|---:|---:|---:|---:|
| Atender cada evento | 5,52 | 21,00 | 5,55 | 16,79 |
| Agrupar dois períodos e continuar acordando a cada evento | 5,02 | 21,57 | 5,01 | 16,62 |
| Espera interrompível de 15 ms em reprodução estável | 3,65 | 17,73 | 3,74 | 15,20 |

Na última opção observei pelo menos 20 ms restantes em 15.433 consultas durante a reprodução estável. O buffer do dispositivo continuou com os mesmos 1.764 quadros (40 ms a 44,1 kHz). Pausa, limpeza e fechamento sinalizam um evento próprio que interrompe a espera. O uso de RAM privada com a janela aberta passou de 7,18 para 7,15 MiB. Minimizado, variou de 2,16 para 2,18 MiB. São diferenças pequenas. O principal efeito foi no processamento da saída.

Na etapa que aplica o volume, o compilador agora sabe que a origem e o destino não se sobrepõem. Pode trabalhar em vários valores por vez com AVX2. Quando a escrita termina antes do fim do buffer circular, a segunda cópia vazia também foi eliminada. Mantive as rampas de pausa e de volume.

Comparei o processamento de 58.653.000 quadros por execução, intercalando 441 e 882 quadros por entrega e alimentando a fila em blocos de 2.048. A mediana de 13 medições caiu de 200,54 para 61,63 milhões de ciclos com multiplicador fixo de 0,23. Com multiplicador 1, o valor passou de 60,34 para 60,17 milhões, uma diferença pequena. O ensaio inclui a escrita e a leitura da fila em memória. O trabalho do dispositivo e o decodificador ficam fora desse total. O teste nativo compara cada amostra em 8.192 combinações de volume e comprimento, incluindo saídas desalinhadas e blocos que cruzam o fim da fila.

O código verifica o [período do mecanismo de áudio](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-getdeviceperiod) e o tamanho real da fila. Só agrupa o trabalho quando o período é de até 10 ms e o dispositivo comporta pelo menos 40 ms. Uma reserva inferior a 16 ms faz o player voltar a atender todos os eventos pelo resto da conexão com aquela saída. A tentativa de esperar 18 ms atingiu 10 ms de reserva e acionou essa proteção. Descartei essa variante. O [teste nativo](../sound/win/tests/history.c) simula o início, os controles e o atraso de uma entrega. Confere a continuidade das amostras e o retorno ao atendimento de cada evento.

Uma simulação de atraso no encerramento revelou que a saída do dispositivo continuava consumindo a fila enquanto a thread de leitura deixava o MMCSS. Introduzi uma espera artificial de 350 ms na cópia de teste. Com a ordem antiga houve uma falta de 9.261 quadros, equivalente a 210 ms, depois do comando de fechar. Ao fechar a saída antes de sair do MMCSS, a mesma simulação terminou sem falta de quadros. O atraso artificial ficou restrito ao ensaio.

### Biblioteca e interface

| Ensaio | Antes | Depois |
|---|---:|---:|
| 56 mil músicas cadastradas ao longo de uma sessão, 1.200 mantidas, RAM privada do processo de teste | 12,74 MiB | 1,95 MiB |
| Mesmo ensaio, pico de memória residente | 21,11 MiB | 10,44 MiB |
| Mesmo ensaio, memória virtual privada comprometida | 16,63 MiB | 4,56 MiB |
| 12 montagens de uma pasta aberta com 1.600 playlists, bytes alocados | 278,69 MiB | 2,02 MiB |
| 12 consultas sem resultado entre 5.000 músicas e 1.600 playlists | 5,60 ms | 2,55 ms |
| 4 aberturas do seletor com 512 músicas selecionadas e 64 playlists locais de 2.048 entradas | 74,61 ms | 1,79 ms |
| 96 lotes com dados de 1.536 playlists, bytes alocados | 189,19 MiB | 7,02 MiB |
| 40 edições do filtro de playlists, bytes alocados | 136,57 MiB | 0 no trecho medido |
| 512 movimentos do cursor nos resultados, bytes alocados | 3,69 MiB | 0 no trecho medido |
| Primeiro desenho do seletor com 1.600 playlists, bytes alocados | 164,81 MiB | 0,12 MiB |
| 8 redesenhos desse painel | 126,73 ms | 1,59 ms |
| 8 ordenações de 10 mil faixas por data, bytes alocados | 5,61 MiB | 1,53 MiB |
| 8 ordenações dessas faixas por álbum | 47,18 ms | 30,41 ms |
| 8 ordenações por título | 33,45 ms | 27,29 ms |
| 8 ordenações por artista | 18,63 ms | 19,41 ms |
| 8 ordenações de playlists por criador, número de alocações | 20.384 | 280 |
| 30 mil consultas de mosaicos de capa já exibidos | 8,73 ms | 2,04 ms |
| Rolagem por 30 mil mosaicos, bytes alocados | 19,54 MiB | 11,33 MiB |

Na rolagem, as linhas que ficam totalmente atrás do cabeçalho opaco deixam de ser desenhadas. As posições e os identificadores das faixas continuam os mesmos. Em 220 quadros simulados, rolando a lista de 5 mil músicas, as alocações caíram de 923.984 para 831.336 bytes. Na janela mais larga foram de 981.312 para 880.440 bytes. Comparei 12 posições por nível de zoom (85%, 100% e 125%). Os 36 pares de capturas coincidiram byte por byte. Um teste de clique cobre a linha parcialmente visível sob os títulos.

Na barra, o relógio, o volume e os botões de reprodução podem mudar com frequências diferentes. Separei o desenho do relógio e reaproveitei os botões se o estado visível deles continuou o mesmo. Em cinco ensaios de 320 atualizações da barra com texto de largura fixa, a mediana do conjunto passou de 629,77 para 534,41 milhões de ciclos. O ensaio de 1.280 pontos com música local passou de 34,81 para 27,31 ms. Naquele que invalidava o estado a cada desenho, o tempo passou de 39,44 para 35,40 ms.

O painel de letras sincronizadas agora recalcula as quebras quando há nova resposta, troca de faixa ou alteração da geometria ou das métricas da fonte. Alterar o volume preserva as quebras calculadas. Com 180 versos longos e 80 atualizações de estado, as alocações acumuladas passaram de 10.514.552 para 139.008 bytes e o tempo de 63,00 para 6,02 ms. O teste de interface cobre a substituição da letra por outra com a mesma quantidade de versos, mudança de largura e uma resposta vazia. São comparações entre versões intermediárias em janela simulada.

**Bytes alocados** são a soma dos pedidos ao alocador durante o trecho, inclusive de memória liberada antes do fim. Para a RAM do app aberto, use a medição do processo. O teste do seletor usou uma janela simulada, com geometria de texto fixa e sem renderização na GPU. O primeiro desenho com apenas 8 playlists variou de 0,28 para 0,40 ms nesse ensaio.

O app passa a guardar as músicas ativas em sequência, preservando os identificadores de quem ainda aparece na fila ou em uma página. Até a primeira remoção, os identificadores apontam diretamente para a sequência. Depois disso, cada grupo de 64 identificadores emitidos usa 16 bytes para indicar quais continuam ativos e em que posição o grupo começa. Um identificador antigo nunca aponta para uma nova música. A busca copia apenas os resultados selecionados e mantém a ordem dos empates. Os testes incluem acentos, outros alfabetos, pastas aninhadas, faixas repetidas, respostas atrasadas e o clique na última playlist depois de rolar.

Também comparei duas versões do índice já compactado. Em 240 lotes de mil faixas, chegando a 272 mil identificadores emitidos e quatro mil ativos, a versão de quatro bytes por identificador usou 5,54 MiB de RAM privada. Com grupos de 64, usei 3,49 MiB e o trabalho dos lotes caiu de 792,26 para 427,21 milhões de ciclos. Consultar as faixas por número variou de 4,66 para 4,76 milhões de ciclos. Essa comparação mede o efeito da segunda compactação, depois da primeira redução.

O cache de mosaicos libera entradas antigas durante a rolagem. A biblioteca continua guardando as referências das músicas. Na simulação de 30 mil mosaicos, o cache terminou com 336 entradas contra 30.032 na implementação anterior.

O leitor de pastas grava as informações de cada arquivo diretamente na lista final. Os leitores reaproveitam a janela de 4 KiB entre arquivos e descartam blocos grandes. Limitei a três os lotes simultâneos por pasta no Windows. Em 11 repetições, com dois percursos de 2.048 caminhos de MP3 com capa e uma pasta de uma faixa por processo, obtive as seguintes medianas. O teste usa arquivos locais com links físicos e cache aquecido.

| Leitura da pasta | Milhões de ciclos do processo | Pico residente | Pico de commit | Primeiro percurso de 2.048 caminhos |
|---|---:|---:|---:|---:|
| Versão de partida | 2.345,07 | 6,67 MiB | 23,69 MiB | 83,43 ms |
| Um leitor | 1.220,02 | 4,82 MiB | 4,02 MiB | 188,06 ms |
| Dois leitores | 1.356,99 | 5,05 MiB | 6,45 MiB | 105,69 ms |
| **Três leitores** | **1.370,32** | **5,09 MiB** | **7,59 MiB** | **70,76 ms** |
| Quatro leitores | 1.511,05 | 5,11 MiB | 8,73 MiB | 63,30 ms |
| Seis leitores | 1.858,36 | 5,20 MiB | 11,00 MiB | 59,25 ms |

Com três, o custo em ciclos fica perto do ensaio com dois e o tempo de espera fica abaixo do original. O número de caminhos, as assinaturas dos nomes e títulos, as durações e a contagem de capas coincidiram. O tempo real também depende do disco, do tamanho dos campos e de outros programas. As medições da tabela são do leitor de pastas, sem a janela do app.

#### Entrada das músicas e rolagem

Ao receber o primeiro lote de músicas, a tabela agora aproveita o espaço do lote. Uma faixa repetida mantém o número da primeira ocorrência e recebe os metadados da última. Após a remoção de todas as faixas, os números antigos continuam reservados. A tabela só reaproveita o primeiro lote quando nenhum número foi emitido.

Medi a inserção em uma tabela nova a cada carga. Fiz sete medições por variante depois do aquecimento e alternei a ordem. Os valores são medianas da soma dos tempos e alocações das cargas indicadas, sem a construção dos dados de entrada. Conferi cada posição e a versão dos metadados das músicas repetidas.

| Cargas × faixas | Únicas por carga | Tempo anterior → atual | Alocação anterior → atual |
|---|---:|---:|---:|
| 60 × 2.048 | 2.048 | 10,00 → 3,05 ms | 30,48 → 4,92 MB |
| 3 × 50.000 | 50.000 | 18,99 → 6,54 ms | 36,17 → 4,97 MB |
| 6 × 20.000 | 5.000 | 12,22 → 11,04 ms | 28,34 → 3,38 MB |
| 60 × 2.048 | 1.933 | 9,23 → 5,07 ms | 30,48 → 4,92 MB |
| 500 × 16 | 10 | 0,42 → 0,39 ms | 2,33 → 0,28 MB |

A altura de uma grade regular passa a depender só da quantidade e da altura das linhas. A rolagem pode ir direto à primeira linha visível. Em 220 atualizações de uma coleção com 6.144 álbuns, a soma dos bytes alocados caiu de 29.040.328 para 70.728. Na busca com a mesma coleção caiu de 28.963.472 para 36.112. Na página inicial com 36 seções, de 511.120 para 11.280. A soma das posições percorridas coincidiu em cada par. A mediana dos ciclos do processo na bateria com cinco telas, incluindo duas larguras de playlist, passou de 1.966,63 para 1.939,28 milhões. A duração das etapas mais curtas variou nos dois sentidos. Os testes de leiaute conferem as bordas com alturas fracionárias, a última linha e o espaço no rodapé.

Na ordenação por título, artista ou álbum, o app reserva espaço com base nos bytes dos nomes. Usa uma tabela para os 128 caracteres ASCII, guarda o início de cada chave e ordena apenas os índices que formam o resultado. Nomes equivalentes conservam a posição relativa original, mesmo em ordem decrescente.

Usei duas listas de 10 mil faixas, com comprimentos e repetições diferentes, acentos, ideogramas e texto em devanágari. Para cada lista alternei os sentidos oito vezes em cada uma das três colunas. Nas 48 ordenações, a alocação acumulada caiu de 29.687.552 para 16.365.368 bytes, uma redução de 44,9%. A assinatura das posições coincidiu em cada um dos seis grupos. Em uma rodada sob carga externa alta, a mediana foi de 585,30 para 518,95 milhões de ciclos por processo. Repeti a bateria com cinco variantes e obtive 639,14 milhões no controle e 543,60 milhões no app otimizado. As durações em tempo de relógio variaram muito nessa condição.

Com a janela visível em segundo plano no Windows, o app pode esperar até 15 ms entre os movimentos da lista. Se chega outra mensagem, o app a atende e desconta o tempo decorrido da próxima espera. A janela ativa durante a interação, a transição entre telas e o visualizador mantêm sua cadência. A animação continua calculando a posição pelo tempo decorrido.

Testei esse ajuste na fila de 2.048 faixas, com música local, em uma sessão de área de trabalho separada. Na primeira série de 18 segundos de rolagem por passagem, passar de movimento contínuo para um temporizador reduziu o trabalho da CPU de 749,09 para 459,31 milhões de ciclos por segundo. Na segunda série, de 16 segundos, comparei o temporizador com a espera do próprio laço da janela, em duas ordens. A mediana caiu de 508,23 para 419,31 milhões de ciclos por segundo. A espera escolhida produziu cerca de 58 atualizações de posição por segundo. Cada passagem terminou em 13.400 pixels após 134 passos de rolagem. Houve sinal em todas as 270 leituras das duas passagens dessa variante. Esses números medem a posição lógica da lista. A taxa de apresentação do monitor pode ser diferente.

Repeti a comparação com um MP3 tocando, 150 passos da roda em 18 s e 15.000 pixels percorridos. Fiz oito sessões, incluindo duas opções de configuração do ambiente de execução. O processo teve sinal nas 3.603 leituras durante as fases com música. Cada linha abaixo mostra a mediana de duas sessões durante a rolagem.

| Versão intermediária | CPU em milhões de ciclos/s | RAM privada em MiB | Commit em MiB | Mudanças de posição por segundo |
|---|---:|---:|---:|---:|
| Movimento contínuo | 740,42 | 13,32 | 173,09 | 144,6 |
| Espera de 15 ms | 411,61 | 13,45 | 174,01 | 57,7 |
| Espera de 15 ms sem cache do ambiente de execução | 437,03 | 13,79 | 166,09 | 57,5 |
| Espera de 15 ms com oito threads no ambiente de execução | 433,80 | 13,30 | 169,80 | 57,6 |

A queda de 44,4% no primeiro par se refere à rolagem. Nas mesmas sessões, com a lista parada, o processo passou de 22,70 para 23,73 milhões de ciclos por segundo, e minimizado passou de 17,30 para 18,97 milhões. A carga de CPU do PC também subiu entre os dois grupos. A opção sem cache poupou memória comprometida, mas aumentou a RAM privada e os ciclos por segundo durante a rolagem. Limitar as threads também elevou os ciclos durante a rolagem. Mantive a configuração padrão do ambiente de execução.

#### Capas durante a rolagem

O app acompanha o uso das capas na última tela desenhada. Uma imagem que substitui outra ainda em carregamento também conta como visível. Assim que a tela termina de mostrar as novas imagens, o app pode liberar as mais antigas que excedem o limite de cada tamanho. Antes, a chegada contínua de novas capas impedia que a limpeza começasse.

| Imagens simuladas e intervalo de chegada | Pico ao final de um lote, antes | Pico ao final de um lote, depois |
|---|---:|---:|
| 500 lotes de 6 grandes, a cada quadro | 3.001 | 19 |
| 700 lotes de 8 pequenas, a cada 2 quadros | 5.601 | 98 |
| 600 lotes de 1 pequena, a cada 6 quadros | 91 | 91 |
| 500 lotes de 4 grandes, a cada 5 quadros | 1.010 | 20 |

Este teste simula o registro de imagens com identificadores vazios. Conta entradas em memória e verifica as cores das capas ainda em uso. Os números não estimam diretamente bytes de RAM ou memória de vídeo.

Ao liberar imagens, o app percorre a tabela de trás para a frente. Isso evita criar uma segunda lista de chaves e pular uma imagem quando a última entrada ocupa o espaço liberado. Nos quatro grupos da tabela, a soma dos bytes alocados caiu de 3.304.956 para 2.565.952. A mediana de sete execuções após o aquecimento passou de 109,22 para 94,88 milhões de ciclos.

Uma fila de pedidos de capas que falham também podia crescer durante toda a sessão. Quando há mais de 256 registros, o app verifica a cada 32 quadros quais falhas deixaram de ser consultadas há mais de 64 quadros. Preserva os pedidos pendentes e os registros consultados na tela atual.

| Sequência simulada | Pico de registros antes | Pico depois |
|---|---:|---:|
| 9.000 quadros com 6 falhas novas por quadro | 54.002 | 584 |
| 512 quadros com 32 falhas novas por quadro | 16.386 | 3.106 |
| 80 quadros com 2 falhas novas por quadro | 162 | 162 |

Nos três testes, um pedido pendente e uma imagem ausente ainda em uso ficaram guardados. A mediana passou de 245,89 para 215,45 milhões de ciclos no conjunto. A remoção periódica faz cópias temporárias de chaves. No segundo teste isso aumentou a alocação acumulada de 7,54 para 8,01 MB enquanto reduzia em 81% o pico de registros simultâneos.

Ao procurar a imagem embutida de um arquivo local, o trabalhador conserva a janela de leitura entre arquivos e dispensa o cálculo de duração e a extração de textos. Uma janela que cresceu além de 64 KiB é descartada ao abrir o arquivo seguinte. O carregamento normal da biblioteca continua lendo os metadados pedidos.

No teste com 1.056 leituras, usei 528 vezes um mesmo arquivo e depois 24 voltas por 22 MP3s com imagens diferentes. Comparei cinco alternativas. A versão escolhida reduziu a alocação acumulada de 62.886.152 para 24.133.168 bytes e a mediana de sete rodadas de 723,42 para 595,15 milhões de ciclos. As assinaturas das imagens, os tipos e os tamanhos coincidiram. Só reaproveitar a janela, mantendo o processamento dos textos, usou 581,43 milhões de ciclos nesse conjunto. A versão escolhida evita ler esses textos inclusive quando são muito grandes.

O recorte central usa a própria memória da imagem decodificada. Se a imagem já é quadrada e tem o tamanho pedido, o app entrega os pixels sem fazer outra cópia. Verifiquei oito combinações de proporção e tamanho, com transparência, incluindo saídas de 48, 96, 208 e 416 pixels. As assinaturas dos pixels e da cor principal coincidiram em todos os grupos. A alocação acumulada passou de 443.763.640 para 275.871.152 bytes no ensaio, uma redução de 37,8%. A mediana de sete execuções após o aquecimento passou de 1.687,21 para 1.551,13 milhões de ciclos.

Duas faixas locais podem ter caminhos diferentes e a mesma arte incorporada. Cada um dos dois trabalhadores guarda, durante a sequência de pedidos, uma miniatura quadrada de até 110 pixels de lado e a imagem original comprimida de até 128 KiB. Se os bytes e o tamanho pedido forem idênticos, reaproveita as cores e os pixels já calculados. O trabalhador solta esses dados após 700 ms sem tarefas.

Comparei com a decodificação independente usando 22 JPEGs e sete grupos de 132 pedidos. Na mediana de sete execuções após o aquecimento, o processo usou 4.702,10 milhões de ciclos em vez de 9.229,51 milhões, uma queda de 49,1% neste conjunto. As assinaturas dos pixels e da cor principal coincidiram em cada grupo.

| Lado em pixels | Faixas seguidas por capa | Bytes alocados antes | Bytes alocados depois |
|---:|---:|---:|---:|
| 48 | 1 | 125.876.882 | 125.912.506 |
| 48 | 6 | 125.877.202 | 24.675.546 |
| 48 | 132 | 125.552.988 | 5.023.548 |
| 96 | 1 | 129.070.226 | 129.133.498 |
| 96 | 12 | 130.316.040 | 19.435.512 |
| 96 | 132 | 128.746.332 | 8.697.276 |
| 208 | 12 | 150.327.240 | 150.327.240 |

Quando a capa muda em cada faixa, guardar a anterior custa até 0,05% a mais de alocação acumulada nesses testes. O app continua usando o filtro Lanczos. O teste começa com os arquivos já na memória e mede a produção das miniaturas. As medições da janela incluem também leitura dos arquivos, envio das imagens à GPU e desenho da lista.

Uma etapa posterior reduziu o custo das capas que mudam a cada música. O app guarda as quatro cores como números e cria os textos do shader só quando um efeito os solicita. Para miniaturas de até 110 pixels, o decodificador de JPEG pode reduzir uma imagem quadrada durante a leitura. Aceita apenas dimensões que não cortem amostras de cor nas bordas e deixa pelo menos dois pixels de origem para cada pixel do redimensionamento final com Lanczos. Se a cor principal quase empata com outra bem diferente, repete a leitura na resolução original.

Repeti os sete grupos de 132 pedidos com os 22 JPEGs do projeto, alternando as versões. A mediana de sete rodadas após aquecimento passou de 3.744,45 para 2.622,42 milhões de ciclos. Os pedidos de memória somados caíram de 463.205.126 para 356.733.382 bytes. São reduções de 30,0% e 23,0% sobre a etapa anterior.

| Lado da miniatura | Diferença média por canal de 0 a 255 | Maior diferença por canal da cor principal | Menor PSNR |
|---:|---:|---:|---:|
| 32 | 0,32 | 6 | 47,91 dB |
| 48 | 0,22 | 1 | 48,26 dB |
| 64 | 0,29 | 1 | 45,43 dB |
| 96 | 0,51 | 2 | 41,16 dB |
| 110 | 0 | 0 | Imagens iguais |

Os pixels das miniaturas podem mudar ligeiramente. A tabela usa a decodificação completa como referência. O PSNR mede a semelhança dos pixels em decibéis, com valores maiores indicando menor erro. Em outras 44 imagens de teste, com barras coloridas, lados ímpares e resoluções de até 4.096 pixels, a cor principal coincidiu em todos os tamanhos. Nas 66 imagens, as assinaturas dos pixels e as cores principais das capas de 208 e 416 pixels coincidiram com as originais.

Na janela, uma segunda comparação de bytes verifica se os pixels de miniaturas locais consecutivas são idênticos. Isso permite compartilhar uma imagem da GPU mesmo quando os arquivos de origem são diferentes. Cada faixa mantém a própria chave e suas cores. A imagem fica na GPU até sair a última referência. Só a miniatura local mais recente é usada para comparar pixels, e o app descarta sua cópia na RAM na primeira passagem pelo laço após 700 ms sem uso.

Na escolha das cores usadas pelo visualizador, o app reaproveita o histograma para os candidatos e calcula uma só vez a nota inicial de cada cor. Usa cerca de 9 KiB de espaço temporário na pilha. Em 2.800 análises de imagens com cores sólidas, ruído e gradientes, a alocação no heap caiu de 8.472 para 200 bytes por chamada. A mediana de sete execuções após o aquecimento passou de 278,32 para 200,80 milhões de ciclos. As quatro cores de saída coincidiram nos sete grupos.

#### Painel de mídia do Windows

A capa enviada ao sistema agora é montada diretamente na memória do fluxo de imagem. O código troca os canais vermelho e azul de oito pixels por vez e torna o fundo opaco, preservando o resultado da versão anterior. O tamanho é ajustado após [CreateStreamOnHGlobal](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-createstreamonhglobal), pois a alocação pode vir arredondada. O app também evita mandar a mesma capa de alta resolução duas vezes, substituí-la por uma cópia menor ou ocupar um espaço de imagem da janela com uma versão solicitada só pelo painel.

Comparei cinco formas de preparar o bitmap. A cada troca, a capa anterior continuou válida até a próxima ficar pronta. Em nove medições após aquecimento, com 200 imagens de 208 × 208 e 160 imagens de 416 × 416 por rodada, a mediana de ciclos da thread por imagem passou de 235.530 para 20.607 na menor e de 1.479.638 para 76.409 na maior. No fim da etapa de 416 pixels, o pico de memória privada comprometida do programa de teste passou de 5,59 para 3,68 MiB. Essa comparação é da rotina de conversão isolada, com o PC sob carga alta. O executável do teste cresceu 512 bytes.

O [teste nativo do painel](../app/bloodify/win/tests/artwork.c) verifica 12 tamanhos, incluindo bordas ímpares, os canais de todos os pixels, o fim dos dados e a criação do adaptador usado pelo Windows. O formato publicado continua sendo BMP de 32 bits.

### Efeitos visuais e memória de vídeo

| Ensaio | Antes | Depois |
|---|---:|---:|
| Análise de 84 segundos sintéticos, 5.040 quadros | 2.639,74 milhões de ciclos | 1.489,33 milhões |
| Alocações no mesmo trecho de análise | 167.360 bytes | 143.624 bytes |
| Dados de áudio transferidos por quadro para o efeito Melt | 8.832 valores | 640 valores |
| 48 verificações de uma pasta com 192 efeitos personalizados sem alterações | 400,44 ms | 13,19 ms |
| Bytes alocados durante essas verificações | 111.489.792 | 98.224 |
| Atualizar o menu após editar um de 192 efeitos | 317,46 ms | 3,06 ms |
| Bytes alocados nessa atualização | 577.901.166 | 4.768.187 |
| Traduzir 48 efeitos para uso nativo, tempo | 120,03 ms | 94,72 ms |
| Traduzir os mesmos 48 efeitos também para web, tempo | 123,62 ms | 102,53 ms |
| Converter 240 efeitos de Metal para Direct3D, bytes alocados | 201.863.320 | 72.716.120 |
| Memória de vídeo local no ensaio sem realimentação, 1.280 × 820 | 35,24 MiB | 23,12 MiB |
| Mesmo ensaio a 1.920 × 1.080 | 62,30 MiB | 38,68 MiB |

A análise usa operações vetoriais para a transformada de Fourier e para parte dos filtros de percussão. Ela combina a preparação da janela com a primeira rodada da transformada e inverte os bits dos índices sem manter uma tabela. As três primeiras etapas não precisam de tabelas. A transformada usa quatro pares de coeficientes fixos na etapa de oito pontos e trabalha com oito pares por vez nas demais. O leitor conserva o histórico e os envelopes de cada janela. Se uma chamada atravessa várias janelas, ele só calcula a forma de onda da última que ficou disponível para exibição. Na análise de áudio, usei a mediana de 21 execuções após aquecimento, alternando a ordem. A etapa anterior, medida na mesma rodada, usou 1.629,14 milhões de ciclos e alocou 147.768 bytes. A última alteração economizou mais 8,6% dos ciclos e 4.144 bytes nesse ensaio. As somas dos sinais e da amostra da textura do efeito coincidiram com as do commit de partida. O app envia ao shader só os dados utilizados pelo efeito. O monitor da pasta de efeitos no Windows usa notificações do diretório e uma verificação completa a cada 30 segundos. Na ausência de notificações do sistema ele mantém a verificação periódica original. O ensaio de pasta simulou intervalos de 700 ms.

Na preparação do código dos efeitos, a análise das funções agora resolve cada chamada uma vez. A geração do programa para Metal escreve o cabeçalho no mesmo espaço de texto usado para trocar os marcadores de áudio. O gerador de efeitos embutidos deixa a indentação nos originais editáveis e preserva as anotações e os números de linha. Comparei os cinco efeitos com os originais, incluindo os controles, os símbolos de WGSL e os programas em Metal e HLSL.

Em um teste com 60 leituras do menu e 60 traduções nativas, a mediana do processo caiu de 737,14 para 704,47 milhões de ciclos em relação à edição anterior. Os pedidos de memória durante as traduções passaram de 168.785.640 para 162.980.748 bytes. Retirar também os comentários reduzia o tamanho do programa de teste, mas aumentava o total alocado nas traduções.

O menu guarda os nomes, controles e diagnósticos dos efeitos personalizados. Quando alguém escolhe um deles, o app lê o código correspondente do disco. Ao editar um arquivo, apenas a entrada alterada precisa ser analisada de novo. No teste, a leitura inicial gerou 197 entradas e 753 controles em ambas as versões. As medianas da atualização correspondem à primeira edição após a carga inicial, em sete execuções por versão. Os testes de tradução usaram os cinco efeitos incluídos e o modelo para novos efeitos. Os 18 resultados gerados para Metal, WebGPU e Direct3D eram idênticos byte a byte.

O menu agora também aproveita a análise já feita para exibir o efeito ativo. Em 45 edições simuladas dos cinco efeitos, a mediana caiu de 914,50 para 496,07 milhões de ciclos e o total alocado passou de 261.766.764 para 135.177.534 bytes. As duas versões já guardavam os dados do menu entre edições.

As medições de vídeo vêm de um processo de teste separado com Direct3D e o contador local de `QueryVideoMemoryInfo`. Quatro dos cinco efeitos embutidos desenham com uma textura de trabalho. O Melt continua usando duas para aproveitar o quadro anterior. Ao alternar entre efeitos, o driver pode manter recursos em cache e o pico continua semelhante ao anterior. Com a atualização dos níveis reduzidos de textura nas trocas de efeito, comparei os valores dos pixels em quatro dimensões de tela. Os 112 quadros coincidiram com a referência que atualiza esses níveis.

Também experimentei deixar só o nível de resolução original nas [texturas](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_texture2d_desc) sem desfoque. Ao mudar o efeito, a [cópia do primeiro nível](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-copysubresourceregion) preservou os pixels. Porém, o driver reteve alocações dos dois formatos. A 1.920 × 1.080, a abertura do efeito simples passou de 38,68 para 31,93 MiB e o maior valor observado após trocas passou de 62,30 para 79,18 MiB. Separar ainda o caso que lê o quadro anterior sem desfoque levou esse máximo a 96,05 MiB, mesmo esperando a GPU terminar. Comparei 1.344 quadros no primeiro conjunto e 1.680 no segundo. Todos coincidiram. Mantive o formato único e reservei o [descarte do cache do driver](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_3/nf-dxgi1_3-idxgidevice3-trim) para períodos ociosos.

Quando o adaptador informa que consegue interromper o trabalho de um triângulo [entre pixels ou instruções](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/ne-dxgi1_2-dxgi_graphics_preemption_granularity), o Direct3D desenha o efeito com uma chamada em vez de 16. A divisão em faixas continua nos demais adaptadores e se a consulta falhar. As etapas de teste e os limites de tempo por efeito foram preservados. Em uma comparação fora da janela, com parâmetros sintéticos fixos, o custo de CPU do processo por quadro do Melt a 1.280 × 820 passou de 0,731 para 0,685 milhão de ciclos. A 1.920 × 1.080, ficou próximo de 0,75 milhão nas duas versões. Os 112 quadros de controle coincidiram entre os dois caminhos.

A espera da CPU pelo desenho do Direct3D usa um evento em [Flush1](https://learn.microsoft.com/en-us/windows/win32/api/d3d11_3/nf-d3d11_3-id3d11devicecontext3-flush1), com o mesmo limite de cinco segundos e a verificação de perda do dispositivo. Em uma comparação separada com o caminho anterior, a CPU do processo passou de 0,583 para 0,565 milhão de ciclos por quadro a 1.280 × 820 e de 0,782 para 0,721 milhão a 1.920 × 1.080 no Melt. Mais uma vez as saídas dos 112 quadros coincidiram. As medições da GPU neste teste variaram menos de 1%.

Ao minimizar ou pausar por 15 segundos, o app libera a textura auxiliar desocupada e chama [Trim](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_3/nf-dxgi1_3-idxgidevice3-trim). No teste nativo a queda foi de 12,17 MiB a 23,67 MiB de memória de vídeo local. Em cinco repetições a 1080p a chamada demorou de 1,2 a 24,7 ms. Houve também uma medição anterior de 489 ms com a máquina ocupada. A operação ocorre na thread do visualizador.

Com o visualizador minimizado por meia hora, outra etapa libera o dispositivo gráfico do efeito e preserva uma prévia de até 512 KiB quando necessária. Em uma versão instrumentada, a memória comprometida do app passou de 259,98 para 221,65 MiB após a suspensão. O encerramento do dispositivo acessou novamente páginas de memória e a RAM privada residente subiu de 4,75 para 11,95 MiB nesse intervalo. O sinal estava presente nas 2.705 verificações da etapa longa. A animação voltou a 1.280 × 820. Até o fim da sessão de quase 33 minutos o app registrou 197.961 preenchimentos em reprodução estável, nenhum esvaziamento do dispositivo e nenhuma falta de quadros no buffer do app.

### Fontes, ZIP e instalador

A distribuição do Windows usa uma fonte Geist variável no lugar de quatro arquivos de texto. A versão para título em Geist continua disponível para os testes de telas no código. A interface distribuída usa Instrument Serif nos títulos. O [gerador da fonte](../app/bloodify/fonts/make-variable.py) verifica caracteres, métricas e contornos nos quatro pesos. Comparei também os arquivos PNG de 12 posições da playlist com as fontes antigas e com a nova, em três níveis de zoom. Os 36 pares foram idênticos. Outras opções de compressão das tabelas dos arquivos de fonte economizavam até cerca de 5 KiB na pasta, mas aumentavam o ZIP e o instalador.

Testei os [tamanhos de dicionário do compactador LZMA do NSIS](https://nsis.sourceforge.io/Docs/Chapter4.html#SetCompressorDictSize) em um mesmo pacote de teste. Com 4 MiB, o instalador ficou 29 bytes menor do que com o padrão de 8 MiB. O principal ganho é reduzir em 4 MiB o dicionário necessário na descompactação. Com apenas 1 MiB, o arquivo cresceu 22.458 bytes. A configuração do instalador não altera a RAM durante a reprodução.

No teste do ZIP, o Deflate do 7-Zip gerou um resultado menor que o Zopfli com 4 ou 14 iterações. Os dois caminhos de empacotamento do script usam `Bloodify` como pasta na raiz do arquivo. Antes da instalação, conferi os arquivos do ZIP e do instalador byte a byte contra os da pasta de distribuição. Depois da atualização no Windows, conferi os seis arquivos no destino, o atalho do Menu Iniciar, a versão registrada e a resposta da janela.

### Limites e decisões

- A saída do Windows mantém espaço para recuperar o áudio ainda não ouvido ao mudar de dispositivo. Usa 125 ms de histórico quando a fila e a latência cabem com margem e mantém a possibilidade de ampliar para três segundos. O tamanho da fila de reprodução do aplicativo foi preservado.
- O Windows já priorizava a thread de saída. Agora o app registra também a thread que fornece áudio na categoria Audio do [MMCSS](https://learn.microsoft.com/en-us/windows/win32/api/avrt/nf-avrt-avsetmmthreadcharacteristicsw) enquanto há reprodução. Se o serviço estiver indisponível, continua funcionando com o escalonamento normal. A inscrição termina na própria thread ao parar ou fechar. Em três rodadas instrumentadas com a mudança, houve 35.027 preenchimentos e nenhuma falta no buffer. Em rodadas anteriores sob carga alta, a thread de decodificação chegou a ficar 235 ms sem repor a fila de 200 ms.
- A coleta de amostras para os efeitos é interrompida quando o visualizador está fechado ou a janela está escondida no Windows. Liberar o dispositivo inteiro a cada minimização aumentou o custo de reabrir o visualizador.
- Testei o Segment Heap do Windows em uma cópia separada. Na fila com 2.048 músicas minimizada, a mediana da RAM privada passou de 1,46 para 1,72 MiB e o trabalho do processo de 17,41 para 18,35 milhões de ciclos por segundo. Mantive o alocador original.
- Testei a compressão dos efeitos com gzip em um executável isolado de teste. O código extra levou o executável de 637.952 para 698.880 bytes e a etapa de leitura passou de 0,74 para 11,27 ms. Mantive as fontes dos efeitos em texto.
- Descartei a renderização por software no lugar da GPU e a compilação guiada por perfil. A primeira elevou muito o uso de CPU no teste e a segunda aumentou o executável sem um ganho claro de reprodução.
- Uma execução intermediária registrou uma falta de dados no buffer durante saltos enquanto o compilador rodava. A repetição em quatro execuções, com 40 saltos e 5.809 preenchimentos, não repetiu a falha. Duas outras execuções com trabalho simultâneo, 20 saltos e 2.908 preenchimentos também terminaram sem falta de dados. Isso não garante reprodução perfeita sob qualquer carga.

## Como repetir

Use o ambiente de compilação do projeto, o SDK do Windows e Python 3.10 ou mais recente de 64 bits. O contador de RAM privada requer Windows 11 22H2 ou mais recente. Abra o PowerShell na raiz do fork. Os comandos abaixo criam um ambiente em `out`, usam o [script de medição](../scripts/benchmark-windows.py) e geram um JSON por execução em `out/bench`.

Escolha um MP3, FLAC, M4A ou WAV local sem trechos silenciosos longos. Ajuste o caminho no primeiro comando. Use o mesmo arquivo em todas as rodadas de cada cenário e duração suficiente para evitar que ele recomece durante o teste. Um arquivo de pelo menos cinco minutos cobre os exemplos. Deixe o dispositivo de áudio e o tamanho da janela constantes. Feche outras compilações e evite mexer na janela do teste.

```powershell
$faixa = 'C:\Musica\instrumental.mp3'
python -m venv out\medicao
$py = '.\out\medicao\Scripts\python.exe'
& $py -m pip install pycaw
$medir = 'scripts\benchmark-windows.py'
$base = '70190ec73f760d698406dbf3dc74762f3e99da4f'
& $py $medir $faixa --build-at $base --probe-padding --seconds 30
& $py $medir $faixa --build-copy --probe-padding --seconds 30
```

`--build-at` lê o commit local com `git archive`. Escolha uma revisão de confiança, pois o script dela será executado. `--build-copy` lê os arquivos presentes em `git ls-files`, incluindo alterações locais de arquivos rastreados. As duas opções trocam o identificador da instância e adicionam a leitura dos contadores de falhas no encerramento, só na cópia para medição. O resultado traz `buffer_check`, `underruns` e `missing_frames`. Com o executável de distribuição sem instrumentação, `buffer_check` fica desativado. O script recusa uma segunda execução com o mesmo identificador. Os controles de reprodução são enviados à janela do processo aberto pelo teste.

As rodadas seguintes podem usar as cópias já compiladas. Alterne a ordem para reduzir o efeito de caches, frequência e atividade em segundo plano. Faça uma série por cenário.

```powershell
$antes = 'out\bench\baseline-padding\Bloodify.exe'
$depois = 'out\bench\Bloodify-padding\Bloodify.exe'
foreach ($app in @($antes, $depois, $depois, $antes, $antes, $depois)) {
    & $py $medir $faixa --exe $app --seconds 48 --interval 0.36
    if ($LASTEXITCODE) { throw "Falha em $app" }
}

& $py $medir $faixa --exe $depois --panel queue --tracks 2048 --seek --seconds 18
& $py $medir $faixa --exe $depois --panel queue --tracks 2048 --play-minimized --seconds 26
& $py $medir $faixa --exe $depois --panel lyrics --seconds 28
& $py $medir $faixa --exe $depois --acoustic --seconds 30
& $py $medir $faixa --exe $depois --hide-stage --hidden-warm 23 --seconds 18
& $py $medir $faixa --build-at $base --probe-padding --panel queue --tracks 2048 --scroll --pause-seconds 18 --seconds 18 --interval 0.12
& $py $medir $faixa --build-copy --probe-padding --panel queue --tracks 2048 --scroll --pause-seconds 18 --seconds 18 --interval 0.12
```

- `--scroll` envia um passo da roda do mouse por intervalo à janela medida durante uma fase adicional. Não move o ponteiro do sistema. Quando presente na compilação, o diagnóstico registra a posição final da página durante o encerramento e exige que ela tenha avançado. As cópias feitas com essa opção ficam em `out/bench/baseline-scroll-padding` e `out/bench/Bloodify-scroll-padding` quando há verificação da fila de saída. Sem `--probe-padding`, as pastas não têm o sufixo `-padding`. Compare `wheel_messages` e `scroll_offset` entre as execuções.
- Com uma faixa que contenha uma capa, adicione `--covers` aos dois comandos de rolagem. O perfil pede a capa de cada caminho local. Por padrão o conteúdo é igual em todos os arquivos. A cópia de diagnóstico conta as entradas locais registradas (`cover_entries`) e os envios de capas locais à GPU (`cover_uploads`). O pico e o total final (`cache_peak` e `cache_final`) incluem as outras entradas, como os ícones. Mais de uma entrada pode apontar para a mesma imagem, e o driver pode manter memória após a liberação.
- Para alternar as capas, acrescente `--cover-set 'C:\Musica\teste' --album-size 12` junto com `--covers`. A pasta deve conter arquivos de teste com capas e com a mesma extensão da música principal. O script toca a faixa principal e intercala os demais na lista, em ordem de nome. Com `--album-size 12`, cada capa fica em 12 caminhos seguidos. Com `--album-size 1`, muda em cada faixa. Os arquivos originais são apenas lidos. Para a rolagem rápida use `--seconds 13 --interval 0.025`.
- `--pause-seconds` mede o app pausado e verifica se o sinal continua em zero até o comando de retomar.
- Para duas fases de 3 min e 30 s, use uma faixa de pelo menos nove minutos e passe `--seconds 210 --interval 0.38 --track-seconds 540` se a gravação tiver nove minutos. O tempo de aquecimento fica fora da coleta.
- Para letras, use uma faixa com letras sincronizadas ou em texto simples incorporadas. A opção `--panel lyrics` abre o painel.
- `--tracks` cria nomes distintos com links físicos NTFS para cópias descartáveis da faixa. Os links ficam dentro do perfil de teste. O arquivo original é apenas lido. Para medir custos de capas distintas, é preciso usar uma biblioteca com capas diferentes.
- `--seek` envia oito avanços e dois retrocessos de cinco segundos. Confere o sinal após cada salto e a posição final com tolerância de dois segundos para a sequência inteira. A versão de partida pode falhar nessa verificação. Use uma rodada separada para comparar o consumo contínuo.
- Com `--build-copy --probe-padding` ou `--build-at 70190ec --probe-padding`, uma cópia separada também conta os preenchimentos da saída em reprodução estável. Registra a menor quantidade de áudio que o [GetCurrentPadding do WASAPI](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nf-audioclient-iaudioclient-getcurrentpadding) informou antes de cada envio. Ignora o começo da reprodução e as transições de volume de entrada e saída do áudio. Exige pelo menos uma observação e nenhuma leitura de fila vazia. Ver a fila vazia indica perda de margem, sem necessariamente comprovar uma falha audível. A verificação usa a consulta que o player já faz. Os contadores extras só existem nessa cópia. Se houver falta de dados no buffer do aplicativo, `first_gaps` mostra em que pedido de reprodução ela começou e quantos milissegundos o leitor havia consumido desde a última limpeza da fila. Depois de um salto, essa referência volta a zero.
- `--play-minimized` inicia o áudio com a janela já minimizada e mede essa fase antes de restaurar a janela e seguir as mesmas etapas do ensaio comum.
- As cópias feitas com `--probe-padding` também contam os quadros que o Direct3D envia à janela ou à superfície de saída. Com `--visual` ou `--hide-stage`, `stage_frames` conta as entregas durante a sessão e `stage_size` mostra as últimas dimensões do efeito. É uma verificação de funcionamento. O total inclui os aquecimentos e as trocas de tamanho e não mede a taxa de quadros do monitor.
- `--hide-stage` abre, minimiza e restaura o visualizador. Quando `stage_check` está ativo, exige quadros antes de minimizar (`stage_before_hide`) e depois de restaurar (`stage_after_restore`). `--hidden-warm` permite aguardar mais tempo antes da amostra minimizada. Para testar a suspensão de meia hora, use uma faixa com mais de 34 minutos e `--hide-stage --hidden-warm 1820 --seconds 18`. Passe a duração real em segundos com `--track-seconds`, que por padrão vale 180.
- `--foreground` solicita manter a janela em primeiro plano. O JSON informa quantas amostras ficaram com foco e quantas ocorreram com a janela minimizada.

Para compilar os arquivos de distribuição, execute os dois scripts do Windows. O segundo necessita do NSIS 3. O ZIP usa Deflate do 7-Zip quando disponível, com alternativa via `Compress-Archive`.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File app\bloodify\build.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File app\bloodify\release.ps1
```

## Verificações de código e áudio

As suítes de Blood cobrem o app, comunicação, áudio, reprodução, filas, metadados, decodificação e visuais. O teste nativo do Windows também exercita a preservação dos quadros em mudanças do tamanho do histórico.

```powershell
blood test app/bloodify app/wire --timeout 300
blood check app/engine app/panel
blood test sound --timeout 300
blood test vorbis --timeout 300
blood test librespot soloist --timeout 300
blood test visuals/ear_tests.blood visuals/flash_tests.blood visuals/visual_tests.blood visuals/hlsl.blood visuals/d3d --timeout 300
clang -std=c23 -O2 -DWIN32_LEAN_AND_MEAN -DCOBJMACROS -DUNICODE -I sound/win -Wall -Wextra -Werror sound/win/tests/history.c -o out/history.exe -lole32 -lavrt -lmmdevapi -luuid
.\out\history.exe
clang -std=c23 -O2 -DWIN32_LEAN_AND_MEAN -DCOBJMACROS -DUNICODE -I sound/win -Wall -Wextra -Werror sound/win/tests/tap.c -o out/tap.exe -lole32 -lavrt -lmmdevapi -luuid
.\out\tap.exe
clang -std=c23 -O2 -DWIN32_LEAN_AND_MEAN -DCOBJMACROS -DUNICODE -I sound/win -Wall -Wextra -Werror sound/win/tests/wave.c -o out/wave.exe -lole32 -lmfplat -lmfreadwrite -lmfuuid -lpropsys -luuid
.\out\wave.exe
clang -std=c23 -Oz -DWIN32_LEAN_AND_MEAN -DCOBJMACROS -DUNICODE -Wall -Wextra -Werror app/bloodify/win/tests/artwork.c -o out/artwork.exe -lole32 -lshcore
.\out\artwork.exe
```

Os testes de transporte usam respostas locais em endereço de loopback. Um testa a leitura prévia, outro confere os dados enquanto uma escrita está na fila e o terceiro testa a entrega progressiva e o cancelamento de respostas.

```powershell
foreach ($cenario in 'ahead', 'queued', 'response') {
    clang -std=c23 -O2 -Wall -Wextra -Werror -DWIN32_LEAN_AND_MEAN -DCOBJMACROS -DUNICODE "librespot/win/tests/$cenario.c" -o "out/$cenario.exe" -lwinhttp -lcrypt32
    if ($LASTEXITCODE) { throw "Falha ao compilar $cenario" }
    & ".\out\$cenario.exe"
    if ($LASTEXITCODE) { throw "Falha em $cenario" }
}
```

Para conferir as retomadas sem usar uma conta, escolha um arquivo local Ogg Vorbis com uma única faixa estéreo a 44,1 kHz. O teste compara as amostras com a decodificação contínua. A saída de cada chamada deve mostrar `wrong 0`. A primeira usa blocos de 16 KiB. As duas seguintes usam tamanhos variáveis.

```powershell
$ogg = 'C:\Musica\instrumental.ogg'
blood build --release --opt z --offline vorbis_check.main -o out/vorbis_check.exe
.\out\vorbis_check.exe resume $ogg 256
.\out\vorbis_check.exe resume $ogg 192 8192
.\out\vorbis_check.exe resume $ogg 128 1024
```
