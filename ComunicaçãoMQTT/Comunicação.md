# Comunicação MQTT

A comunicação MQTT é realizada utilizando o broker [Mosquitto](https://mosquitto.org/).

---

## Scripts de Teste Básico

- `publisher.py`: Publica mensagens do computador para a ESP32 (`teste/esp`).
- `subscriber.py`: Fica no aguardo de mensagens enviadas pela ESP32 para o computador (`teste/pc`).

## Código da Placa de Teste (`Teste placa/`)

O código presente no diretório `Teste placa/`:
- Recebe a mensagem enviada pelo computador e pisca o LED ao recebê-la corretamente.
- Envia uma mensagem de retorno para o computador.
- **Serve como base para a criação de novos projetos em `Esquemas/`.**

---

## Esquemas (`EsquemasESP/`)

Contém as implementações da comunicação MQTT integradas com cada algoritmo de assinatura. Cada subpasta é um projeto PlatformIO independente para a ESP32. Cada esquema possui dois papéis:

- **Remetente** (`<esquema>/src/main.cpp`): assina uma mensagem ao pressionar o botão e publica o pacote no tópico `<esquema>/esp_to_pc`.
- **Destinatário** (`<esquema>/destinatario/`): projeto PlatformIO separado que se inscreve no tópico `<esquema>`, verifica a assinatura recebida e publica as métricas em `estat/esp`.

```
EsquemasESP/
├── LOTS/          ← Lamport OTS (implementado)
│   └── destinatario/   ← verificador LOTS
├── WOTS/          ← Winternitz OTS (implementado)
│   └── destinatario/   ← verificador WOTS
├── HORS/          ← Hash to Obtain Random Subset (implementado)
│   └── destinatario/   ← verificador HORS
├── HORST/         ← HORS with Trees (implementado)
│   └── destinatario/   ← verificador HORST
├── MSS/           ← Merkle Signature Scheme (implementado)
│   └── destinatario/   ← verificador MSS
└── SPHINCS/       ← SPHINCS (implementado)
    └── destinatario/   ← verificador SPHINCS
```

Todos os algoritmos estão implementados tanto no papel de **remetente** (assinatura) quanto de **destinatário** (verificação).

### Destinatários (verificadores)

Cada pasta `destinatario/` é um projeto PlatformIO independente que roda na ESP32 o papel de **verificador**:

- Inscreve-se no tópico `<esquema>` (ex.: `lots`, `wots`, `hors`, `horst`, `mss`, `sphincs`).
- Desempacota o pacote binário `[tam_msg][msg][tam_pk][pk][tam_sig][sig]`.
- Verifica a assinatura, mede tempo de verificação, número de hashes SHA-256 e uso de RAM.
- Pisca o LED verde (assinatura válida) ou vermelho (inválida).
- Publica o JSON de métricas no tópico `estat/esp`.

> Os `destinatario/` ficam um nível mais fundo que os remetentes (`<esquema>/destinatario/src/`), portanto seus `platformio.ini` usam um `../` a mais nos caminhos de `build_src_filter` e `-I` (5 e 4 níveis, respectivamente).

### MSS com métricas

O MSS usa o mesmo formato binário de transporte de LOTS/WOTS:
`[tamanho da mensagem][mensagem][tamanho da chave pública][raiz MSS][tamanho da assinatura][assinatura MSS serializada]`.
O publisher da ESP32 assina uma mensagem ao pressionar o botão e publica em `mss/esp_to_pc`.
O programa do PC funciona como receptor/verificador por padrão e como publisher para a ESP32 com `--send`.

```bash
# PC: compilar e executar o receptor/verificador
cd ComunicaçãoMQTT/EsquemasPC/MSS
make
./publisherMss

# PC: publicar uma assinatura MSS para a ESP32
./publisherMss --send

# ESP32: compilar/uploadar o publisher MSS
cd ComunicaçãoMQTT/EsquemasESP/MSS
pio run --target upload
pio device monitor
```

As métricas MSS são publicadas em `estat/pc` e `estat/esp` e consolidadas pelo
[`logger.py`](logs/logger.py), como nos esquemas LOTS e WOTS.

### HORS com métricas

O HORS utiliza `HORS_T=1024` e `HORS_K=26`. A chave pública tem 32.768 bytes,
portanto o projeto usa `MQTT_MAX_PACKET_SIZE=40000`.

O formato do pacote é:
`[tamanho da mensagem][mensagem][tamanho da chave pública][PKeys HORS][tamanho da assinatura][assinatura HORS]`.

```bash
# PC: compilar e executar o receptor/verificador
cd ComunicaçãoMQTT/EsquemasPC/HORS
make
./publisherHors

# PC: publicar uma assinatura HORS para a ESP32
./publisherHors --send

# ESP32: compilar/uploadar o publisher HORS
cd ComunicaçãoMQTT/EsquemasESP/HORS
pio run --target upload
pio device monitor
```

O publisher da ESP32 assina a mensagem ao pressionar o botão e publica em
`hors/esp_to_pc`. As métricas são enviadas para `estat/esp`; o receptor PC
publica os dados de verificação em `estat/pc`.

### HORST com métricas

O HORST usa `HORST_T=1024`, `HORST_K=26` e `HORST_H=10`. A chave pública tem 32
bytes (raiz da árvore) e a assinatura tem `26 × (32 + 10×32) = 9.152` bytes,
portanto o projeto usa `MQTT_MAX_PACKET_SIZE=20000`.

```bash
# ESP32 remetente: assina e publica em horst/esp_to_pc
cd ComunicaçãoMQTT/EsquemasESP/HORST
pio run --target upload
pio device monitor

# ESP32 destinatário: verifica e publica métricas em estat/esp
cd ComunicaçãoMQTT/EsquemasESP/HORST/destinatario
pio run --target upload
pio device monitor
```

Também há o verificador no PC, que fecha o fluxo ESP32 → PC:

```bash
# PC: recebe horst/esp_to_pc, verifica e publica estat/pc
cd ComunicaçãoMQTT/EsquemasPC/HORST
make
./publisherHorst
```

E o modo transmissor, para o fluxo PC → ESP32:

```bash
# PC: assina e publica em horst (a ESP destinatária verifica)
./publisherHorst --send
```

### Acionamento do leitor INA226 nos remetentes

Os remetentes LOTS, WOTS, HORS, HORST, MSS e SPHINCS usam o mesmo esquema do
`BENCH_ESP` para delimitar a gravação do leitor INA226:

1. ao confirmar o botão, o GPIO27 vai para **HIGH**;
2. aguarda **5 s** para o leitor estabilizar;
3. executa geração de chaves, assinatura e publicação;
4. aguarda mais **5 s**;
5. coloca o GPIO27 em **LOW**, encerrando a gravação.

A fiação é a mesma do benchmark: GPIO27 do remetente → GPIO27 do leitor INA226,
com GND comum.

No fluxo inverso (PC assina, ESP32 verifica), os seis firmwares
`<ALGO>/destinatario` também acionam o GPIO27: ao receber e validar o pacote,
colocam o pino em **HIGH**, aguardam **5 s**, verificam a assinatura, aguardam
mais **5 s** e voltam para **LOW**. O keepalive MQTT é elevado para 60 s porque
o callback fica bloqueado durante essas esperas. A janela do INA começa depois
da chegada do pacote; portanto o consumo de recepção de rádio/MQTT não entra
nessa medição, apenas a verificação e o entorno imediato.

### Marcação das etapas no GPIO26

Além do GPIO27, os seis remetentes ligam o **GPIO26 → GPIO26 do leitor INA226**
para marcar, dentro da janela de gravação, o início de cada etapa. A etapa é
codificada na **largura** do pulso (`ID × 50 ms`), então o leitor identifica a
etapa sem depender da ordem em que os pulsos chegam. O pulso é enviado antes do
bloco medido, logo o `delay()` do pulso não entra nos tempos reportados.

| ID | Largura | Etapa | Onde aparece |
|---:|---:|---|---|
| 1 | 50 ms | `GERACAO` | SPHINCS (keygen único) |
| 2 | 100 ms | `ASSINATURA` | todos os seis |
| 4 | 200 ms | `GERACAO_SK` | WOTS, LOTS, HORS, HORST |
| 5 | 250 ms | `GERACAO_PK` | WOTS, LOTS, HORS, HORST |
| 6 | 300 ms | `GERACAO_FOLHAS` | MSS |
| 7 | 350 ms | `GERACAO_ARVORE` | MSS |
| 8 | 400 ms | `TRANSMISSAO` | todos os seis |

Como o MSS constrói uma árvore de Merkle sobre as folhas, a divisão possível é
`GERACAO_FOLHAS` × `GERACAO_ARVORE`. O SPHINCS gera sementes e raiz em uma
única chamada (`sphincs_keygen`), por isso tem apenas `GERACAO`.

Os tempos de geração também ficaram separados no JSON de `estat/esp`:
`tempo_geracao_sk_us`/`tempo_geracao_pk_us` (WOTS, LOTS, HORS, HORST) e
`tempo_geracao_folhas_us`/`tempo_geracao_arvore_us` (MSS).

O firmware da ESP32 leitora precisa estar atualizado (`ComunicaçãoMQTT/logs/INA226`),
pois o protocolo de pulsos mudou. Cada marca é gravada como
`#ETAPA;<ms>;<NOME>;<us>` no arquivo do INA226 e o script
`REsultados Bench TCC/7_12/graficos_ina.py` desenha uma linha vertical para cada
uma delas.

### SPHINCS com métricas

O SPHINCS usa `SPHINCS_N=32`, `SPHINCS_D=12`, `SPHINCS_H=60` e `HORST_T=1024`.
A assinatura tem 36.840 bytes, portanto o projeto usa `MQTT_MAX_PACKET_SIZE=41000`.

Como a verificação do SPHINCS exige a `SK_seed` global além da chave pública, o
remetente transporta um *bundle* de 96 bytes como "chave pública":
`[SphincsPublicKey (root + PK_seed) 64B][SK_seed 32B]`.

```bash
# ESP32 remetente: assina e publica em sphincs/esp_to_pc
cd ComunicaçãoMQTT/EsquemasESP/SPHINCS
pio run --target upload
pio device monitor

# ESP32 destinatário: verifica e publica métricas em estat/esp
cd ComunicaçãoMQTT/EsquemasESP/SPHINCS/destinatario
pio run --target upload
pio device monitor
```

> O `sphincs.c` inclui `<openssl/evp.h>`, indisponível no Arduino para ESP32. Os
> projetos SPHINCS (remetente e destinatário) contêm um shim local em
> `src/openssl/evp.h` (baseado em mbedtls) que fornece `EVP_Digest`,
> `EVP_sha256` e `EVP_sha512`.

> **Pilha na assinatura:** `sphincs_sign()` aloca ~32 KB de pilha
> (`horst_skeys[HORST_T][HORST_N]`), muito acima dos 8 KB da tarefa padrão do
> Arduino. Por isso o remetente executa `sphincs_keygen`/`sphincs_sign` em uma
> tarefa FreeRTOS dedicada com 48 KB de pilha (`SPHINCS_STACK_ASSINATURA` em
> `SPHINCS/src/main.cpp`) e aguarda a conclusão por semáforo antes de publicar.

O PC também tem publisher e verificador SPHINCS:

```bash
# PC: verificador (recebe sphincs/esp_to_pc e publica estat/pc)
cd ComunicaçãoMQTT/EsquemasPC/SPHINCS
make
./publisherSphincs

# PC: transmissor (assina e publica em sphincs; a ESP destinatária verifica)
./publisherSphincs --send
```

### Testes com a ESP como receptora (PC → ESP)

Para cada algoritmo, grave o firmware `<ALGO>/destinatario` na ESP32, mantenha
um único `logger.py` rodando e execute o publisher PC correspondente com
`--send`. O publisher publica o pacote em `<algoritmo>` e as métricas de
assinatura em `estat/pc`; a ESP publica a verificação em `estat/esp`.

| Algoritmo | Firmware ESP32 | Comando no PC |
| :--- | :--- | :--- |
| LOTS | `EsquemasESP/LOTS/destinatario` | `./publisherLots --send` |
| WOTS+ | `EsquemasESP/WOTS/destinatario` | `./publisherWots --send` |
| HORS | `EsquemasESP/HORS/destinatario` | `./publisherHors --send` |
| HORST | `EsquemasESP/HORST/destinatario` | `./publisherHorst --send` |
| MSS | `EsquemasESP/MSS/destinatario` | `./publisherMss --send` |
| SPHINCS | `EsquemasESP/SPHINCS/destinatario` | `./publisherSphincs --send` |

Cada comando fica no diretório `EsquemasPC/<ALGO>`. Digite a mensagem, pressione
Enter e aguarde a verificação na serial da ESP (`ASSINATURA VALIDA`). O JSON
consolidado fica em `logs/<algoritmo>_<data>.json` com `pc.operacao=assinatura`
e `esp.operacao=verificacao`.

---

## Comunicação LOTS com Coleta de Métricas (`Esquemas/LOTS/`)

Este diretório contém a implementação da comunicação MQTT integrada com a assinatura **LOTS (Lamport OTS)** e um sistema automático de coleta de métricas de desempenho.

### Arquitetura

```
PC (publisherLots.c)                    ESP32 (main.cpp)
  |                                        |
  |-- Gera chaves (SK, PK)                |
  |-- Assina mensagem                     |
  |-- Empacota [Msg + PKey + Assinatura]  |
  |-- Publica no tópico "lots" ---------> |-- Recebe e desempacota
  |-- Publica métricas em "estat/pc" ---> |-- Verifica assinatura
  |                                        |-- Publica métricas em "estat/esp"
  |                                        |
  
  logger.py (escuta "estat/#")
  |-- Recebe métricas do PC e da ESP32
  |-- Consolida e salva em algoritmo_timestamp.json
```

### Métricas Coletadas

| Métrica | PC | ESP32 |
| :--- | :---: | :---: |
| Tempo de geração de chaves (SK e PK) | ✅ | — |
| Tempo de assinatura | ✅ | — |
| Tempo de verificação | — | ✅ |
| Número de hashes SHA-256 | ✅ | ✅ |
| Tamanho das chaves e assinatura (bytes) | ✅ | ✅ |
| Uso de memória RAM (Heap dinâmico) | — | ✅ |

> **Nota:** O uso de RAM no PC é medido separadamente com Valgrind (ver `TestesGerais/`), pois não é possível obter essa métrica em tempo real de forma precisa no Linux.

### Tópicos MQTT Utilizados

| Tópico | Direção | Conteúdo |
| :--- | :--- | :--- |
| `lots` | PC → ESP32 | Pacote binário: `[Msg + PKey + Assinatura]` |
| `estat/pc` | PC → Broker | JSON com métricas de geração de chaves e assinatura |
| `estat/esp` | ESP32 → Broker | JSON com métricas de verificação e uso de RAM |

### Como Executar

**1. Iniciar o Logger de Métricas (terminal 1):**
```bash
cd ComunicaçãoMQTT/
python3 logger.py
```

**2. Iniciar o Publisher no PC (terminal 2):**
```bash
cd ComunicaçãoMQTT/Esquemas/LOTS/PC/
make
./publisherLots
```

**3. Compilar e enviar firmware para a ESP32:**
```bash
cd ComunicaçãoMQTT/Esquemas/LOTS/
pio run --target upload
pio device monitor
```

> Lembre-se de configurar o `ssid`, `password` e o IP do `broker` no arquivo `src/main.cpp`.

### Saída

As métricas são salvas automaticamente na pasta `ComunicaçãoMQTT/` como arquivos JSON nomeados no formato:
```
{algoritmo}_{YYYYMMDD_HHMMSS}.json
```
Exemplo: `lots_20260803_201500.json`





## BENCH 
pio run -e esp32dev_bench_lots -t upload -p /dev/ttyUSB1
pio device monitor -b 115200 -p /dev/ttyUSB1

pio run -e esp32dev_bench_wots -t upload -p /dev/ttyUSB1
pio device monitor -b 115200 -p /dev/ttyUSB1

pio run -e esp32dev_bench_hors -t upload -p /dev/ttyUSB1
pio device monitor -b 115200 -p /dev/ttyUSB1

pio run -e esp32dev_bench_horst -t upload -p /dev/ttyUSB1
pio device monitor -b 115200 -p /dev/ttyUSB1

pio run -e esp32dev_bench_mss -t upload -p /dev/ttyUSB1
pio device monitor -b 115200 -p /dev/ttyUSB1

pio run -e esp32dev_bench_sphincs -t upload -p /dev/ttyUSB1
pio device monitor -b 115200 -p /dev/ttyUSB1

pio run -t upload -p /dev/ttyUSB0
pio device monitor -b 115200 -p /dev/ttyUSB0

pio run -t upload -t monitor -p /dev/ttyUSB1