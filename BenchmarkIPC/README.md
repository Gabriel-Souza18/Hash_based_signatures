# BenchmarkIPC

Microbenchmark controlado para calcular **IPC (instruções por ciclo)** e comparar
o núcleo do PC com o núcleo da ESP32.

> Isto mede um **kernel sintético**, não os algoritmos LOTS/WOTS+/MSS/HORS/HORST/SPHINCS.
> O objetivo é comparar a eficiência do núcleo em um laço dependente de inteiros,
> com a mesma mistura de instruções nas duas arquiteturas.

## O que é medido

O kernel executa, por iteração:

- 8 instruções `add` dependentes (cada uma depende do resultado da anterior);
- 1 instrução de decremento do contador;
- 1 instrução de desvio condicional.

Total: **10 instruções por iteração**.

- **PC:** `perf_event_open` conta instruções aposentadas e ciclos de núcleo.
- **ESP32:** `xthal_get_ccount()` conta ciclos; a quantidade de instruções é
  conhecida (`10 × iterações`), pois o laço é escrito em assembly inline.

## Estrutura

```text
BenchmarkIPC/
├── pc/
│   ├── ipc_pc.c
│   └── Makefile
├── esp32/
│   ├── platformio.ini
│   └── src/main.cpp
├── compare_ipc.py
└── README.md
```

## Como rodar no PC

```bash
cd BenchmarkIPC/pc
make
./ipc_pc --iterations 100000000
```

O programa faz aquecimento e 5 medições, e mostra a mediana de IPC.

O `perf_event_open` pode exigir permissão:

```bash
cat /proc/sys/kernel/perf_event_paranoid
# se necessário:
sudo sysctl kernel.perf_event_paranoid=1
# ou execute o binário com sudo
sudo ./ipc_pc --iterations 100000000
```

Se o `perf` não estiver disponível, o programa usa `rdtsc` como fallback e avisa
que os ciclos são de referência (TSC), não ciclos de núcleo.

## Como rodar na ESP32

```bash
cd BenchmarkIPC/esp32
pio run -e esp32dev -t upload

# Captura sem terminal interativo (recomendado para gerar esp_ipc.txt)
~/.platformio/penv/bin/python capture_serial.py /dev/ttyUSB0 | tee esp_ipc.txt

# Alternativa interativa, sem gravar em arquivo
pio device monitor -b 115200 -p /dev/ttyUSB0
```

O `pio device monitor` não aceita `| tee` porque exige terminal interativo.
Depois de iniciar o `capture_serial.py`, pressione **EN/RST** na ESP32 para
capturar o boot e a medição. Outra opção para gravar mantendo o monitor é:

```bash
script -q -c "pio device monitor -b 115200 -p /dev/ttyUSB0" esp_ipc.txt
```

A saída traz iterações, instruções, ciclos, IPC e tempo de cada execução, além
da mediana. O firmware **não desabilita as interrupções** durante o laço: isso
evita o *interrupt watchdog* da ESP32. Cada medição leva cerca de 1,1 s; são
feitas cinco e usa-se a mediana.

## Como comparar

Compare o **IPC mediano** das duas saídas:

```text
PC     IPC = instruções / ciclos
ESP32  IPC = (10 × iterações) / ciclos
```

Para comparar automaticamente, salve as saídas e rode:

```bash
cd BenchmarkIPC
./pc/ipc_pc --iterations 100000000 > pc/pc_ipc.txt

# capture a saída da ESP32 em esp32/esp_ipc.txt
~/.platformio/penv/bin/python esp32/capture_serial.py /dev/ttyUSB0 \
    | tee esp32/esp_ipc.txt

python3 compare_ipc.py pc/pc_ipc.txt esp32/esp_ipc.txt
```

O IPC depende de arquitetura, pipeline, cache, frequência, turbo e compilador.
A comparação é válida apenas para este kernel; não extrapole diretamente para
os algoritmos de assinatura.

## Limitações importantes

- A ESP32 clássica **não possui contador de instruções aposentadas** acessível
  como o `perf` do PC. Por isso, no lado dela, a contagem é estática e conhecida.
- O PC é superescalar e fora de ordem; a ESP32 é um núcleo Xtensa em ordem.
  O IPC mede eficiência de execução, não “poder de processamento” absoluto.
- O `perf_event_open` pode ser bloqueado por `perf_event_paranoid`; nesse caso,
  o fallback com TSC não representa ciclos de núcleo.
- Para medir IPC dos algoritmos HBS reais, seria necessário instrumentação
  (ou emulação com contagem de instruções), o que não é o escopo deste código.

## Saídas de exemplo

Exemplo medido nesta máquina (PC usando fallback TSC porque o `perf` estava
bloqueado; com `perf` os valores de ciclo de núcleo podem mudar):

```text
PC:    IPC = 1.878877  (1.000.000.000 instruções, 532.232.904 ciclos TSC)
ESP32: IPC = 0.763502  (200.000.000 instruções, 261.950.732 ciclos)
Razão PC/ESP32 = 2.46x
```

Os arquivos usados nesse exemplo estão em `pc/pc_ipc.txt` e
`esp32/esp_ipc.txt`.
