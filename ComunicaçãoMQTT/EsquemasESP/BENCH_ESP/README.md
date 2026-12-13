# BENCH_ESP

Benchmark dos algoritmos de assinaturas baseadas em hash executado na ESP32.
O projeto não utiliza MQTT: os resultados são exibidos diretamente no monitor
Serial.

## Requisitos

- ESP32 Dev Module (`esp32dev`);
- PlatformIO instalado;
- Cabo USB para alimentar a ESP32, gravar a firmware e monitorar a Serial;
- Botão ligado ao GPIO34;
- Resistor externo de aproximadamente 10 kΩ entre GPIO34 e GND.
- ESP32 do leitor INA226 conectada aos GPIOs 27 e 26 do benchmark e ao GND comum.

## Como ligar a ESP32

1. Com a placa desligada, conecte um resistor de aproximadamente 10 kΩ entre
   **GPIO34** e **GND**. Esse resistor mantém o botão desligado em nível LOW.
2. Conecte um terminal do botão ao pino **3V3** da ESP32 e o outro terminal ao
   **GPIO34**. Ao pressionar o botão, o GPIO34 recebe 3,3 V.
3. Conecte a ESP32 ao computador por um cabo USB de dados. A USB alimenta a
   placa e também permite gravar a firmware e abrir o monitor Serial.
4. Se for usar o leitor INA226 em outra ESP32, conecte:
   - **GPIO27 do benchmark ao GPIO27 da leitora**: inicia e encerra a gravação;
   - **GPIO26 do benchmark ao GPIO26 da leitora**: registra as mudanças de fase;
   - **GND a GND** entre as duas placas.
5. Alimente a ESP32 leitora e o circuito INA226 conforme a montagem do leitor.
   As duas ESP32 podem ser alimentadas por USB; mantenha o GND comum entre
   elas.
6. Ligue primeiro a ESP32 leitora e aguarde ela terminar a inicialização;
   depois inicie o benchmark pelo botão.

O GPIO34 é somente entrada e não possui pull-up/pull-down interno, por isso o
resistor externo é necessário. Não conecte 5 V ao GPIO34, GPIO26, GPIO27 ou ao
pino 3V3. O GPIO27 é um sinal lógico: HIGH inicia a coleta do leitor e LOW a
encerra. O GPIO26 envia um pulso a cada início de fase.

## Fluxo pelo botão e acionamento do leitor INA226

O botão do ESP32 de benchmark continua ativo em todos os ambientes. O GPIO27
controla a gravação no leitor INA226:

1. Ao ligar a placa, o LED vermelho indica que o benchmark está aguardando;
2. Ao pressionar o botão, o LED vermelho apaga e o LED verde acende;
3. O GPIO27 do benchmark vai para HIGH, iniciando a gravação no leitor;
4. O benchmark aguarda 5 segundos para o leitor estabilizar;
5. O benchmark selecionado é executado `BENCH_RUNS` vezes (atualmente 100);
6. Primeiro são feitas todas as medições de geração de chaves; em seguida, todas
   as assinaturas; por último, todas as verificações;
7. Ao passar da geração para assinatura e da assinatura para verificação, o
   GPIO26 envia um pulso ao leitor, que registra a fase no arquivo INA226; o
   monitor Serial também informa a próxima etapa com
   `AVISO=PASSANDO_PARA_PROXIMA_ETAPA ETAPA=...`;
8. Os resultados de cada operação são enviados ao Serial;
9. Após o benchmark, o ESP aguarda mais 5 segundos, então coloca o GPIO27 em
   LOW para salvar e encerrar a gravação do INA226;
10. Ao terminar, o LED verde apaga, o vermelho acende novamente e a placa
   aguarda o botão ser liberado;
11. Um novo benchmark pode ser iniciado pressionando o botão novamente.

No LOTS e no WOTS+, a geração de chaves secretas e públicas aparece como
medições separadas, mas ambas terminam antes da fase de assinatura. HORS,
HORST, MSS e SPHINCS medem sua geração de chaves/árvore na etapa de geração.
O GPIO26 também marca o início da geração. Assim, o arquivo do INA226 registra
`GERACAO`, `ASSINATURA` e `VERIFICACAO` como linhas `#ETAPA` no formato
`#ETAPA;<ms>;<NOME>;<us>`. O instante é carimbado na interrupção
(`esp_timer_get_time()`), com resolução de 1 µs, antes do `delay(500)` do laço
de leitura; por isso a marca não sofre o atraso de até ~0,5 s que teria se
fosse lida depois. O campo em milissegundos usa a mesma base de `millis()` das
amostras, então a marca é comparável com as linhas de dados. Essas anotações
não são usadas como amostras nos gráficos.
O GPIO27 fica em LOW enquanto o benchmark não está sendo executado.

### Protocolo do pulso no GPIO26

A etapa é codificada na **largura** do pulso, não na ordem em que ele chega:
cada etapa tem um ID e o pulso fica em HIGH por `ID × 50 ms`. O leitor mede a
largura na interrupção (borda de subida e de descida), converte para o ID e
descobre o nome da etapa. Assim, se um pulso for perdido, as etapas seguintes
continuam corretas — isso não acontecia quando o leitor contava os pulsos em
sequência.

| ID | Largura | Etapa | Usado por |
|---:|---:|---|---|
| 1 | 50 ms | `GERACAO` | BENCH_ESP, SPHINCS |
| 2 | 100 ms | `ASSINATURA` | todos |
| 3 | 150 ms | `VERIFICACAO` | BENCH_ESP |
| 4 | 200 ms | `GERACAO_SK` | WOTS, LOTS, HORS, HORST |
| 5 | 250 ms | `GERACAO_PK` | WOTS, LOTS, HORS, HORST |
| 6 | 300 ms | `GERACAO_FOLHAS` | MSS |
| 7 | 350 ms | `GERACAO_ARVORE` | MSS |
| 8 | 400 ms | `TRANSMISSAO` | todos os esquemas de comunicação |

O pulso é sempre enviado **antes** do bloco medido e o `delay()` do próprio
pulso fica fora da medição de tempo, então a marcação não contamina os tempos
reportados em `estat/esp`.

**Importante:** o firmware da ESP32 que assina e o firmware da ESP32 leitora
precisam estar na mesma versão. Um firmware antigo (pulsos de 50 ms contados em
sequência) não é mais interpretado corretamente pelo leitor novo.

Para registrar as marcações, grave também a versão atualizada do firmware na
ESP32 leitora:

```bash
cd ComunicaçãoMQTT/logs/INA226
pio run -e esp32dev
pio run -e esp32dev -t upload
```

Pinos utilizados:

| Função | GPIO |
|---|---:|
| Botão | 34 |
| LED vermelho | 12 |
| LED verde | 14 |
| Controle de gravação do leitor INA226 | 27 |
| Marcação de fase para o leitor INA226 | 26 |

## Compilar e gravar

Execute os comandos a partir desta pasta:

```bash
cd ComunicaçãoMQTT/EsquemasESP/BENCH_ESP
```

Compile o algoritmo desejado:

```bash
pio run -e <ambiente>
```

Grave a firmware na ESP32:

```bash
pio run -e <ambiente> -t upload
```

Abra o monitor Serial:

```bash
pio device monitor -b 115200
```

Também é possível gravar e abrir o monitor em sequência:

```bash
pio run -e <ambiente> -t upload && pio device monitor -b 115200
```

Substitua `<ambiente>` por um dos ambientes abaixo.

## Ambientes disponíveis

### LOTS

```bash
pio run -e esp32dev_bench_lots -t upload
pio device monitor -b 115200
```

Executa:

- geração de chaves secretas;
- geração de chaves públicas;
- assinatura;
- verificação.

### WOTS+

```bash
pio run -e esp32dev_bench_wots -t upload
pio device monitor -b 115200
```

Executa as operações do WOTS+ usando as funções existentes em `WOTS/keys.c`
e `WOTS/prf.c`.

### HORS

```bash
pio run -e esp32dev_bench_hors -t upload
pio device monitor -b 115200
```

Executa geração de chaves, assinatura e verificação HORS.

### HORST

```bash
pio run -e esp32dev_bench_horst -t upload
pio device monitor -b 115200
```

Executa geração de chaves e árvore HORST, assinatura e verificação.

### MSS

```bash
pio run -e esp32dev_bench_mss -t upload
pio device monitor -b 115200
```

Executa geração das folhas e da árvore Merkle, assinatura MSS e verificação.
O MSS utiliza o WOTS+ original como componente interno.

### SPHINCS

```bash
pio run -e esp32dev_bench_sphincs -t upload
pio device monitor -b 115200
```

Executa geração de chaves, assinatura SPHINCS e verificação. O ambiente inclui
os módulos originais XMSS, HORST, WOTS+ e SHA-256.

## Saída no Serial

Configure o monitor em **115200 baud**. Cada execução informa somente:

- algoritmo;
- operação;
- número da execução;
- tempo em microssegundos;
- número de hashes contados;
- RAM consumida;
- resultado da verificação (`VALIDA` ou `INVALIDA`).

Exemplo de início de execução:

```text
ALGORITMO=SPHINCS
OPERACAO=KEYGEN EXECUCAO=1 TEMPO_US=... HASHES=... RAM_BYTES=...
```

As operações usam `EXECUCAO=<n>` para identificar a repetição correspondente
entre etapas. A geração é concluída antes do início das assinaturas, e a
assinatura final é usada nas verificações. Para repetir o teste do mesmo
algoritmo, não é necessário fazer novo upload: libere o botão e pressione-o
novamente.

## Leitor dos resultados LOTS

Salve a saída do monitor Serial em `ResultadosLOTS.txt` e execute:

```bash
python3 reader.py
```

Também é possível informar outro arquivo:

```bash
python3 reader.py caminho/para/resultados.txt
```

O leitor considera somente as operações `GEN_SK`, `GEN_PK`, `ASSINATURA` e
`VERIFICACAO` do LOTS e exibe as médias de tempo, hashes e RAM, além da
quantidade de validações válidas e inválidas.
