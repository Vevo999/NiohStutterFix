# KatanaEngine: tutorial de correção de engasgos e fps alto

[Voltar ao NiohStutterFix](../../README.pt-BR.md) · 19 de dezembro de 2026

Este tutorial mostra como reduzir engasgos e passar de 60 fps em jogos da Katana Engine no PC, com o que foi aprendido no NiohStutterFix v1.5. O caminho é: conferir o jogo, medir, corrigir o envio de memória, acertar o ritmo dos quadros e só então liberar o fps.

## O que vale para outros jogos

O método, o proxy DLL, a medição e o limitador servem para qualquer jogo DirectX 11 desta engine. Os endereços de memória valem só para a versão do Nioh em que foram achados.

O Nioh usa a Katana Engine com o nome antigo dela, KTGL (Koei Tecmo Game Library). Verifiquei isso no executável: ele contém o texto `KTGL For DX11(x64)` e 921 nomes de classes `ktgl`. O executável do Nioh 2 traz o mesmo texto e 248 nomes, 135 deles iguais aos do Nioh.

| Parte | Em outro jogo da engine |
| --- | --- |
| Proxy DLL, log e medição de quadros | Serve como está; troque o nome do executável |
| Reaproveitamento de buffers e texturas | A ideia serve em DirectX 11; meça antes e confira os dados na placa |
| Limitador de fps e detecção dos Hz | Serve; confirme em qual thread o jogo chama o Present |
| Roupa, câmera, armas e vento | Procure de novo; a causa pode ser parecida, mas o endereço muda |
| Endereços `nioh+0x...` | Não servem, nem depois de uma atualização do próprio Nioh |

A [Wikipedia](https://en.wikipedia.org/wiki/Katana_Engine) lista como jogos confirmados, entre outros, Wo Long: Fallen Dynasty, Rise of the Rōnin, Nioh 3, Wild Hearts, Dynasty Warriors: Origins, Samurai Warriors 5, Fate/Samurai Remnant e Dead or Alive 6. O Nioh e o Nioh 2 não estão nessa lista. Nenhum desses outros jogos foi testado com este método.

### Confira o jogo antes de começar

1. **DirectX:** o reaproveitamento de memória deste tutorial é para DirectX 11. Em DirectX 12 o próprio jogo administra a memória, e essa parte precisa ser refeita.
2. **Anti-cheat e modo online:** se o jogo tem anti-cheat, não injete DLL. Você pode perder a conta.
3. **Proteção do executável:** o Nioh usa SteamStub, que só decifra o código depois de abrir. Outras proteções podem impedir o trabalho.
4. **DLL que o jogo carrega:** veja se ele importa `dinput8.dll`, `version.dll`, `winmm.dll` ou outra que dê para substituir.

Estes comandos rodam no “x64 Native Tools Command Prompt” do Visual Studio. O primeiro lista as DLLs, e o segundo procura o nome da engine:

```
dumpbin /dependents jogo.exe
findstr /m /c:"KTGL" jogo.exe
```

Se o executável estiver cifrado, o `findstr` pode não achar nada. Nesse caso, procure na cópia da memória explicada mais abaixo.

## Preparar um projeto novo

Comece com uma DLL que só mede e não muda nada. Um modelo pronto está na pasta [modelo](modelo). Ele foi compilado e testado em um programa pequeno de DirectX 11, mas ainda não em outro jogo da engine.

1. Instale o Visual Studio Build Tools com a opção de C++.
2. Faça uma cópia do executável, dos saves e das DLLs originais do jogo.
3. Em `katana_base.cpp`, troque `jogo.exe` pelo nome do executável.
4. Rode `build.bat`, que gera a `dinput8.dll`.
5. Com o jogo fechado, copie a DLL para o lado do executável.
6. Jogue alguns minutos e abra o `katana_log.txt`.

Cada engasgo vira uma linha com o tempo do quadro e o que foi criado nele. Esta saiu do programa de teste:

```
quadro 151: 45.38 ms (media 5.41) | criar 39.42 ms: 300 buffers (300.0 MB), 1 texturas
```

### Regras que evitaram problemas

- **Filtre pelo nome do executável.** O launcher do Nioh também carrega a `dinput8.dll`.
- **Não use DirectX dentro do `DllMain`.** Crie uma thread para isso.
- **Aplique as mudanças de código cedo.** Alterar uma função enquanto o jogo a executa fechou o jogo.
- **Confira os bytes originais antes de escrever.** Se forem diferentes, a versão do jogo mudou: não altere nada e registre no log.
- **Ponha cada correção em uma chave do `.ini`.** Assim dá para ligar e desligar uma por vez.
- **Mude uma coisa por vez** e guarde uma cópia da DLL e do `.ini` de cada versão aprovada.
- **Grave o log no disco a cada poucos segundos.** Se o PC travar, ele mostra até onde o jogo foi.

### Ler o código do jogo

Com proteção como o SteamStub, o arquivo no disco não serve para estudo. Deixe o jogo abrir, copie a imagem do executável da memória para um arquivo e use esse arquivo no Ghidra ou no IDA. No Nioh, a chave `DumpExe=1` faz isso.

Procure as funções por uma sequência de bytes com partes livres, e não só por endereço. Uma sequência única tem mais chance de sobreviver a uma atualização.

## Medir e achar a causa dos engasgos

Meça antes de corrigir. No Nioh, disco, shaders, afinidade e prioridade de threads pareciam suspeitos, e os testes descartaram todos.

Para cada quadro longo, registre:

- o tempo entre um Present e o seguinte;
- quantos buffers e texturas foram criados, e quantos MB;
- o tempo gasto em `Map`, `CopyResource`, `UpdateSubresource` e na criação de recursos;
- os `Map` mais lentos, com tamanho e tipo do buffer;
- o tempo dentro do Present;
- o início e a duração do passo de lógica do jogo.

### Como ler o resultado

| O que aparece no quadro longo | Causa provável | Próximo passo |
| --- | --- | --- |
| Muitos recursos criados e tempo alto na criação ou no primeiro `Map` | O driver está reservando memória na hora | Reaproveitar e preparar memória antes |
| `Map` lento em poucos buffers grandes | Espera do driver na geometria | Deixar esses buffers prontos e já mapeados |
| Muitos MB de textura enviados | Cópia pela memória RAM | Preparar a memória de envio e não reenviar textura igual |
| Tempo alto dentro do Present | Espera da placa ou do driver | Reduzir o envio no mesmo quadro |
| Render parada e quase nada de DirectX | Trabalho do próprio jogo: carregamento, gravação de save | Medir arquivos e lógica; pode ser o limite |
| Quadro curto logo depois de um longo | O limitador tentou recuperar o atraso | Contar o prazo a partir da entrega real |

### A causa no Nioh

Ao cruzar uma área, a thread de render chamava `Map` em centenas de buffers STAGING recém-criados. O driver fazia uma reserva de memória para cada um, e o quadro passava de 35 ms.

### Comparar versões

- Use o mesmo save e a mesma troca de área, na ida e na volta. A primeira visita e o retorno têm custos diferentes.
- Compare o pior quadro e o **atraso somado** da troca, isto é, quanto os quadros passaram do tempo certo. A média de fps esconde engasgo.
- Não tire conclusão da tela de abertura. A preparação de memória (`WarmMemory`) melhorou a abertura e não melhorou o jogo.
- Confirme o que o overlay mostra. No gráfico de fps, o engasgo aparece para baixo; no de tempo de quadro, para cima.

## Corrigir os engasgos

A ideia central é não deixar o driver reservar memória no meio do jogo. No Nioh, o atraso somado nas trocas de área pesadas caiu de cerca de 33 ms para 3 a 6 ms quando as texturas ainda estavam guardadas.

Siga esta ordem e teste cada passo em jogo antes do próximo.

1. **Guardar buffers soltos.** Quando o jogo libera um buffer, guarde-o e devolva-o no próximo pedido com tamanho, tipo e uso iguais. Espere alguns quadros antes de devolver, porque a placa ainda pode estar lendo.
2. **Trocar STAGING por DYNAMIC nos envios pequenos.** O primeiro `Map(WRITE)` vira `WRITE_DISCARD`, e os seguintes viram `WRITE_NO_OVERWRITE`. O jogo lê a descrição do buffer, então `GetDesc` precisa continuar respondendo STAGING.
3. **Guardar texturas.** Use como chave largura, altura, mips, formato e uso. Envie os dados por texturas de envio que ficam sempre prontas.
4. **Criar tudo na abertura.** Grave em um arquivo quais tamanhos o jogo usou e quantos. Na próxima abertura, crie essas texturas e buffers vazios antes do primeiro quadro. Limite pela memória da placa.
5. **Deixar a geometria já mapeada.** Para buffers de 64 KB ou mais, faça o `Map` com antecedência e entregue o ponteiro pronto quando o jogo pedir.
6. **Não reenviar textura igual.** Calcule um hash de 128 bits do conteúdo. Se uma textura guardada tem o mesmo hash, devolva-a sem copiar nada. Qualquer escrita do jogo na textura apaga essa identificação.
7. **Dividir as cópias grandes.** Reparta o maior `memcpy` do jogo entre 4 threads.

### Resultado de cada etapa no Nioh

| Etapa | Pior quadro na troca de área | Atraso somado |
| --- | --- | --- |
| Buffers e texturas guardados, com preparo na abertura | 18 a 19 ms | cerca de 33 ms |
| Geometria grande reaproveitada | 14 a 16 ms | cerca de 27 ms |
| Geometria já mapeada e texturas iguais sem reenvio | 10 a 13 ms | 5 a 6 ms na volta; 17 a 18 ms com reenvio parcial |
| Cópias divididas em 4 threads | 8,6 a 9,7 ms | 3,1 a 4,5 ms na volta |

São medidas a 165 fps, em que um quadro normal leva 6,1 ms, em um PC com Ryzen 9800X3D e RTX 5090. Em outro PC os números mudam.

### A armadilha da geometria já mapeada

Este erro fez o mapa do Nioh sumir. O jogo copia o buffer final para o buffer de envio e só depois chama `Map`. Com o envio já mapeado, a placa executava essa cópia depois da escrita do jogo e apagava os dados.

- Se o buffer final é novo e nunca foi escrito, a cópia não leva nada: dispense-a.
- Se ele já tem conteúdo, desfaça o mapeamento e siga o caminho original do jogo.

### Conferir na própria placa

Leia de volta algumas amostras de cada buffer e compare com o que o jogo escreveu. Se uma for diferente, desligue a correção sozinho e registre no log. No fim do Nioh foram 1.946 geometrias e 1.584 texturas conferidas, com 0 diferentes.

Teste também a conferência: ligue o erro de propósito e veja se ela acusa. Na versão final, desligue-a, porque ela custa tempo.

## Limitador de fps e G-Sync/FreeSync

Segure o quadro pronto e entregue-o na hora exata, com a espera logo antes do Present. No Nioh, o erro médio na abertura caiu de 262 para 18 µs. Mais tarde, em jogo a 165 fps, 99% dos quadros ficaram a até cerca de 1,6 µs do tempo certo, sem contar os que o próprio jogo atrasou.

1. **Desligue o limitador do jogo.** O do Nioh arredondava os atrasos para a grade de 16,67 ms.
2. **Espere em duas partes.** Use um timer de alta resolução até faltar cerca de 1,5 ms, e depois um laço curto até a hora certa.
3. **Conte o próximo prazo a partir da entrega real.** Se contar a partir do prazo antigo, um quadro atrasado deixa o seguinte curto, e isso também se sente.
4. **Com ReShade, espere depois dele.** A espera precisa ficar no Present do Windows, que o ReShade chama no fim. Antes disso, o tempo dos efeitos entra no intervalo.

O núcleo do limitador:

```
int64_t periodo = freq / fps;
int64_t agora = Agora();
if (agora < proximo) {
    if (proximo - agora > margem) EsperarTimer(proximo - agora - margem);  // margem = 1,5 ms
    while (Agora() < proximo) YieldProcessor();
}
proximo = Agora() + periodo;   // a partir da entrega real
PresentOriginal(...);
```

### Limite automático

Ficar 5% abaixo dos Hz do monitor mantém o jogo dentro da faixa do G-Sync/FreeSync: 240 Hz vira 228 fps, 165 vira 156, 144 vira 136 e 120 vira 114. Leia os Hz do monitor em que a janela está e faça essa consulta fora da thread do jogo.

### Apresentação

- O G-Sync em janela precisa do modo de apresentação “flip” com tearing permitido.
- Com monitor de taxa variável, desligue o v-sync. Sem ele, deixe ligado para a imagem não rasgar.
- Use um só limitador. Deixe em 0 o limite do RivaTuner e o do painel da placa.
- Nos testes em jogo, a trava fixa agradou mais que o modo de baixa latência, e o traversal cap (baixar o fps durante o carregamento) não foi necessário.

## Passar de 60 fps sem quebrar o jogo

Procure todo lugar que supõe 1/60 de segundo por quadro. Quase todos os defeitos acima de 60 fps no Nioh vieram disso.

Comece pela lógica principal: ela deve rodar exatamente 1 passo por quadro mostrado. Sem o limitador original, o Nioh rodava 2,5 passos por quadro, e o personagem tremia e o jogo acelerava. Meça os passos por Present antes de mexer em velocidade.

| Sintoma | Causa no Nioh | Correção |
| --- | --- | --- |
| Jogo acelerado e personagem tremendo | 2 ou 3 passos de lógica por quadro | Travar em 1 passo por Present |
| Roupa esticada ou atravessando o corpo | Passo fixo de 1/60 e tempo aplicado duas vezes | Usar o tempo real do quadro uma única vez |
| Vento da roupa parado | `int((dt + 0.001) * 60)` dá 0 acima de 60 fps | Somar o tempo e rodar 60 amostras por segundo |
| Peso da kusarigama preso no ar, sem acertar | A física só roda se o passo for 1,0 ou mais | Rodar a 60 Hz e interpolar a posição entre os passos |
| Corrente ou rastro do golpe fora do lugar | Rotação lida no meio de uma troca de sinal entre dois quadros | Usar o quadro inteiro mais próximo nesses trechos |
| Câmera girando 2 vezes mais rápido | Valor fixo somado a cada passo | Multiplicar pelo tempo do quadro |
| Câmera de execução fora de ângulo | Leitura no meio de um corte entre duas poses | Ficar na primeira pose quando há corte |
| Grama, água, nuvens e menus acelerados | Função que sempre devolve 1/120 | Devolver o tempo real do quadro |

### Três jeitos de corrigir

- **Movimento contínuo** (câmera, vento, água): multiplique pelo tempo real do quadro.
- **Física feita por passo** (corrente, alguns tecidos): rode a 60 Hz com um acumulador e interpole o que aparece na tela.
- **Animação gravada a 60 quadros**: interpole, mas detecte cortes e trocas de sinal e, nesses casos, não misture as duas poses.

O acumulador para a física por passo:

```
acumulado += dt * 60;
if (acumulado >= 0.999) { acumulado = max(0, acumulado - 1); PassoDaFisica(1.0); }
Mostrar(Interpolar(anterior, atual, acumulado));
```

### Como achar o lugar certo

1. Compare o mesmo movimento a 60 fps e com fps alto. Se o defeito some a 60, é tempo.
2. Procure no código as constantes 1/60 (0,0166667), 1/120, 60,0 e 30,0.
3. Faça uma versão de teste com uma tecla que alterna entre 2 ou 3 hipóteses, com um bip diferente para cada uma.
4. Teste todas as posturas e armas. Na kusarigama, o rastro errado aparecia só na postura baixa.

Confira a roupa no fps máximo que você pretende liberar. No Nioh ela quebrou a 221 fps; acima de 165 fps, passou a ser calculada em menos quadros (`ClothMaxHz=165`).

## O que deu errado

Estas tentativas falharam no Nioh. Só repita uma delas com um motivo novo.

| Tentativa | O que aconteceu |
| --- | --- |
| Reaproveitar STAGING sem saber se a placa terminou | `Map` de 60 ms a 2 s |
| `NO_OVERWRITE` em buffer reaproveitado | Gráfico deformado ou sumido |
| Geometria já mapeada sem tratar a cópia anterior | Mapa rosa ou faltando |
| Interceptar só uma versão do `Map` | Fechamento do jogo: o d3d11 alterna entre duas e reescreve a tabela |
| Fps solto no primeiro protótipo, com controle a 1000 Hz | Engasgos de volta e roupa atravessando o corpo |
| DXVK | Erro de dispositivo perdido neste PC |
| SCSKiller e 3DMigoto na pasta do jogo | Engasgos de volta |
| Esperar na thread do jogo para reduzir latência | O jogo fechava sozinho em cerca de 60 s |
| Aumentar a cópia de texturas para 12 threads | Nenhum ganho na abertura |

### Quando o PC inteiro trava

O PC congelou uma vez durante os testes. O Windows registrou erro de hardware (0x124), que já aparecia antes do mod. A suspeita, não provada, é a memória RAM acima da velocidade nominal. Antes de culpar a DLL, veja o Visualizador de Eventos e teste com a RAM na velocidade do kit.

### Saber parar

Carregamento de fase, gravação de save e a criação de centenas de objetos pela lógica são trabalho do próprio jogo. No Nioh sobraram picos de 12 a 15 ms desse tipo. Para reduzi-los seria preciso mudar o carregamento do jogo, com risco bem maior.

## Testar e publicar

Uma versão só está aprovada depois de jogada. Abrir o jogo e ver o menu não prova nada sobre gráfico, roupa ou combate.

### Em cada versão de teste

- [ ] Trocar de área na ida e na volta, olhando chão, paredes e texturas
- [ ] Correr, virar e passar por desníveis, olhando a roupa
- [ ] Lutar com cada arma e postura
- [ ] Fazer uma execução e olhar a câmera
- [ ] Girar a câmera e comparar a velocidade com 60 fps
- [ ] Carregar um save e jogar pelo menos 10 minutos
- [ ] Ler o log: piores quadros, atraso somado e conferência da placa

### Antes de publicar

- [ ] Desligar log, conferências e teclas de teste
- [ ] Abrir o jogo com o pacote exato que vai ao público
- [ ] Testar em outro PC, de preferência com outra placa de vídeo
- [ ] Procurar nome, e-mail e pastas pessoais nos arquivos
- [ ] Não incluir nenhum arquivo do jogo
- [ ] Explicar como instalar, remover e voltar ao original
- [ ] Dizer em quais PCs foi testado

### Licença do código reaproveitado

A pasta `src\nioh1fix` do projeto tem código de terceiros com licença MIT. Se um projeto novo usar algo dela, mantenha o arquivo `LICENSE` dessa pasta e o `THIRD_PARTY_LICENSES.txt`.

## Referência do Nioh

Use estes pontos para entender o que procurar em outro jogo. Os endereços são relativos ao início do `nioh.exe` na versão usada em dezembro de 2026.

| Endereço | O que é |
| --- | --- |
| `0xA9F550` | Laço principal da lógica, chamado em `0xA9D70B` |
| `0xA9C2F0` | Limitador de fps original |
| `0x17AA8D8` | Tabela de perfis de fps |
| `0xE7D170` | Fps de referência usado pela lógica |
| `0xE7D1C0` e `0xE7D190` | Tempo do mundo, 1/120 fixo com o fps alto ligado |
| `0x95D4C0` | Chamada do tecido com passo fixo de 1/60 |
| `0x1D8340` | Tecido que balança, 5 tipos |
| `0x1D5170` e `0x1E5960` | Vento do tecido |
| `0x7916D0` e `0x792510` | Corrente e peso da kusarigama |
| `0x350520` e `0x34E7C0` | Leitura da rotação nas animações |
| `0x85344B` | Soma fixa do giro da câmera |
| `0x84BED0` | Câmera das animações, como a das execuções |
| `0x2BDF42` | `Map` da geometria, depois da cópia |
| `0x10FAF90` | Cópia grande de memória |

### Onde está cada parte no código

| Arquivo em `src` | Conteúdo |
| --- | --- |
| `NiohStutterFix.cpp` | Proxy, log, memória, limitador, roupa, câmera e corrente |
| `pose_fix.hpp` | Correção das rotações entre dois quadros |
| `content_hash.hpp` | Hash de 128 bits das texturas |
| `nioh1fix\` | Tempo da lógica e controle acima de 60 fps |

O código completo e o `.ini` comentado estão neste repositório, nas pastas [src](../../src) e [config](../../config).
