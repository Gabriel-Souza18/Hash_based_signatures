# Análise dos testes de comunicação PC ↔ ESP32

Esta pasta é uma **camada de análise** sobre os logs brutos. O script
[`../analise_comunicacao.py`](../analise_comunicacao.py) lê os JSONs e os logs
do INA226, pareia cada execução pelo horário do nome do arquivo e gera os CSVs
e figuras abaixo. Nenhum log original é alterado.

## 1. Inventário e validação

| Cenário | Algoritmos | Execuções | JSONs | INA | Resultado |
|---|---|---:|---:|---:|---|
| `ESP_PC` (ESP assina, PC verifica) | LOTS, WOTS+, HORS, HORST, MSS | 3 cada | 15 | 15 | todos válidos |
| `PC_ESP` (PC assina, ESP verifica) | LOTS, WOTS+, HORS, HORST, MSS, SPHINCS | 3 cada | 18 | 18 | todos válidos |

- **33 JSONs / 33 execuções válidas**, todas com `resultado = 1`.
- **33 logs do INA226 pareados** com os JSONs (diferença de 5–9 s entre o
  início do INA e a gravação do JSON; todos dentro da janela de 120 s).
- **Não existe SPHINCS no cenário ESP→PC**; o SPHINCS foi medido apenas no
  cenário PC→ESP. Para uma comparação simétrica, ainda falta esse teste.
- A pasta `INA226/` contém logs antigos (benchmark e testes de novembro); a
  análise usa apenas `TESTES_ESP_PC/` e `TESTES_PC_ESP/`.

## 2. Organização recomendada

Manter os logs brutos intactos e usar esta camada derivada:

```text
logs/
├── TESTES_ESP_PC/          # logs brutos (não mover sem necessidade)
├── TESTES_PC_ESP/          # logs brutos
├── analise_comunicacao.py  # script reprodutível
└── analise/
    ├── dados_consolidados.csv      # 1 linha por execução (33 linhas)
    ├── resumo_tempos.csv           # mediana/desvio/min/max
    ├── resumo_energia.csv          # energia e potência da janela do INA
    ├── comparacao_plataformas.csv  # PC × ESP32
    ├── etapas_ina.csv              # energia por etapa marcada no GPIO26
    ├── figuras/
    │   ├── tempos_processamento.png
    │   └── energia_janela.png
    └── README.md
```

Se quiser deixar os brutos mais uniformes, a melhor estrutura é:

```text
TESTES_ESP_PC/<ALGORITMO>/  # JSON + INA juntos
TESTES_PC_ESP/<ALGORITMO>/  # JSON + INA juntos
```

Hoje os JSONs do `ESP_PC` estão na raiz e os INA em subpastas por algoritmo; os
do `PC_ESP` estão todos misturados na raiz. O script já resolve isso por
timestamp, mas a estrutura por algoritmo facilita auditoria manual.

## 3. Tempos de processamento

Medianas de 3 execuções, em milissegundos. Os valores completos estão em
`resumo_tempos.csv`.

### ESP32 assina → PC verifica

| Algoritmo | Assinatura ESP32 | Verificação PC |
|---|---:|---:|
| LOTS | 0,074 | 0,349 |
| WOTS+ | 92,648 | 2,236 |
| HORS | 0,089 | 0,083 |
| HORST | 99,586 | 0,426 |
| MSS | 90,731 | 3,309 |

### PC assina → ESP32 verifica

| Algoritmo | Assinatura PC | Verificação ESP32 |
|---|---:|---:|
| LOTS | 0,007 | 10,248 |
| WOTS+ | 2,628 | 108,528 |
| HORS | 0,025 | 1,961 |
| HORST | 2,347 | 19,847 |
| MSS | 1,267 | 87,397 |
| SPHINCS | 523,533 | 1185,419 |

> A verificação do HORS no PC tem uma execução atípica de 3,045 ms; a mediana
> (0,083 ms) é mais representativa que a média. O mesmo vale para LOTS no PC
> (0,184–0,550 ms). Com n=3, reporte **mediana e faixa**, não apenas média/desvio.

## 4. Comparação PC × ESP32

Medianas; os fatores são apenas indicativos porque as execuções do PC e da
ESP32 vêm de cenários e mensagens diferentes.

| Algoritmo | Assin. PC | Assin. ESP32 | Verif. PC | Verif. ESP32 | Fator assin. | Fator verif. |
|---|---:|---:|---:|---:|---:|---:|
| LOTS | 0,007 | 0,074 | 0,349 | 10,248 | 10,6× | 29,4× |
| WOTS+ | 2,628 | 92,648 | 2,236 | 108,528 | 35,3× | 48,5× |
| HORS | 0,025 | 0,089 | 0,083 | 1,961 | 3,6× | 23,6× |
| HORST | 2,347 | 99,586 | 0,426 | 19,847 | 42,4× | 46,6× |
| MSS | 1,267 | 90,731 | 3,309 | 87,397 | 71,6× | 26,4× |
| SPHINCS | 523,533 | — | — | 1185,419 | — | — |

Leituras principais:

- O **HORST** e o **MSS** têm assinatura dominada pela geração/reconstrução da
  árvore; na ESP32 ficam próximos de 90–100 ms.
- O **WOTS+** tem custo de assinatura e verificação semelhantes (~90–108 ms na
  ESP32), coerente com o mesmo número de cadeias nos dois lados.
- A verificação na ESP32 é o gargalo do cenário PC→ESP: **SPHINCS ~1,19 s**,
  WOTS+ ~108 ms, MSS ~87 ms. LOTS/HORS/HORST ficam abaixo de 20 ms.

## 5. Energia medida pelo INA226

| Cenário | Algoritmo | Duração (s) | E total (mJ) | E acima do baseline (mJ) | P média (mW) |
|---|---|---:|---:|---:|---:|
| ESP_PC | LOTS | 11,32 | 313,27 | 30,36 | 27,69 |
| ESP_PC | WOTS+ | 11,54 | 348,60 | 31,57 | 30,21 |
| ESP_PC | HORS | 11,41 | 314,89 | 23,37 | 27,61 |
| ESP_PC | HORST | 11,45 | 659,09 | 0,85 | 57,58 |
| ESP_PC | MSS | 13,12 | 398,79 | 44,11 | 30,42 |
| PC_ESP | LOTS | 10,17 | 275,74 | 21,59 | 27,12 |
| PC_ESP | WOTS+ | 9,99 | 304,22 | 31,12 | 30,43 |
| PC_ESP | HORS | 10,17 | 307,04 | 25,39 | 30,21 |
| PC_ESP | HORST | 9,99 | 295,97 | 24,12 | 29,61 |
| PC_ESP | MSS | 10,16 | 294,76 | 40,66 | 29,00 |
| PC_ESP | SPHINCS | 11,19 | 330,05 | 9,74 | 29,51 |

**Esses valores não são a energia isolada do algoritmo.** Eles são a energia
da janela do INA, que inclui 5 s de estabilização antes e depois da operação.
Limitações importantes:

- o INA amostra a cada **500 ms**; operações de 0,08–100 ms podem não aparecer
  em nenhuma amostra;
- o baseline varia entre as execuções (HORST ficou em ~57,5 mW, os demais em
  ~25–32 mW), então a energia total bruta não é comparável;
- `energia_extra_mJ` é uma tentativa de descontar o baseline, mas fica ruidosa
  quando a operação é mais curta que o período de amostragem;
- no cenário PC→ESP o receptor não envia marcadores de etapa; no ESP→PC os
  marcadores existem, mas uma execução do LOTS foi classificada como
  `GERACAO_FOLHAS` em vez de `TRANSMISSAO` (erro de decodificação da largura do
  pulso). Veja `etapas_ina.csv` com cautela.

**Recomendação:** para o TCC, não use a Tabela de energia como “energia do
algoritmo”. Ou apresente-a como “energia da janela de medição / potência média”
com a ressalva, ou refaça a medição com:

1. INA amostrando a 10–20 ms (em vez de 500 ms);
2. marcador GPIO26 no início e no fim da verificação no receptor;
3. repetição da operação várias vezes dentro da janela (ex.: 100 verificações)
   para ampliar o sinal acima do baseline;
4. janelas de duração idênticas e baseline medido antes de cada operação.

## 6. O que ainda falta para as tabelas do TCC

- **Tempo total e tempo de rede:** não foram medidos. O JSON tem apenas o tempo
  de processamento de cada lado. Para preencher essas colunas, instrumente o
  publisher com `clock_gettime(CLOCK_MONOTONIC)` antes/depois do `publish` e o
  receptor com `esp_timer_get_time()` no início/fim do callback; para PC→ESP,
  faça o receptor publicar um ACK com timestamp.
- **Vazão e overhead MQTT:** precisam do tempo de rede e do tamanho do pacote.
  O JSON atual guarda `tamanho_pkey_bytes` e `tamanho_assinatura_bytes`, mas
  **não guarda o tamanho da mensagem nem o pacote MQTT completo**. Adicione
  `tamanho_mensagem_bytes` e `tamanho_pacote_bytes` às métricas.
- **SPHINCS no cenário ESP→PC:** não foi executado. Se quiser a comparação
  simétrica, falta esse conjunto.
- **Mais repetições:** 3 execuções permitem média/mediana descritivas, mas não
  uma estimativa de incerteza robusta. Para tempos no PC, faça pelo menos 10
  execuções independentes e descarte a primeira (aquecimento).

## 7. Melhor forma de apresentar no TCC

1. **Tabela de tempos por cenário:** mediana [mín–máx] de assinatura e
   verificação, com a plataforma de cada lado. Esta é a tabela mais confiável.
2. **Tabela PC × ESP32:** usar `comparacao_plataformas.csv`, deixando claro que
   os lados vêm de cenários diferentes e com mensagens diferentes; os fatores
   são indicativos.
3. **Tabela de energia:** apresentar como energia da janela e potência média,
   com a ressalva do item 5; ou refazer a medição antes de publicar.
4. **Tabela de rede/vazão:** só depois de instrumentar os tempos de publicação,
   recepção e o tamanho do pacote.

## 8. Como reproduzir

```bash
cd "/home/gabriel/Documentos/Hash_based_signatures/ComunicaçãoMQTT/logs"
../../.venv/bin/python analise_comunicacao.py
```

O script pareia os arquivos por timestamp, calcula energia por trapézio,
estima o baseline com as amostras anteriores à operação e grava os arquivos em
`analise/`.
