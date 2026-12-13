/*
 * main.cpp - IPC microbenchmark para ESP32 (Xtensa LX6).
 *
 * Kernel: 8 ADD dependentes + ADDI + BNEZ = 10 instrucoes por iteracao.
 *
 * A ESP32 nao possui contador de instrucoes aposentadas como o perf do PC.
 * Portanto:
 *   - os ciclos sao medidos com xthal_get_ccount() (CCOUNT);
 *   - a quantidade de instrucoes e conhecida: 10 * iteracoes.
 *
 * O resultado e o IPC do kernel sintetico, nao dos algoritmos HBS.
 */

#include <Arduino.h>
#include <esp_timer.h>
#include <xtensa/core-macros.h>

static const uint32_t ITERACOES = 20000000;
static const int RUNS = 5;
static const uint64_t INSTRUCOES_POR_ITERACAO = 10ULL;

/*
 * 8 ADD dependentes + ADDI (decremento) + BNEZ = 10 instrucoes por iteracao.
 * O "memory" e o asm volatile impedem o compilador de remover o laco.
 */
static inline uint32_t kernel_xtensa(uint32_t n)
{
    uint32_t acc = 1;
    uint32_t seed = 1;

    __asm__ __volatile__(
        "1:\n\t"
        "add %0, %0, %2\n\t"
        "add %0, %0, %2\n\t"
        "add %0, %0, %2\n\t"
        "add %0, %0, %2\n\t"
        "add %0, %0, %2\n\t"
        "add %0, %0, %2\n\t"
        "add %0, %0, %2\n\t"
        "add %0, %0, %2\n\t"
        "addi %1, %1, -1\n\t"
        "bnez %1, 1b\n\t"
        : "+r"(acc), "+r"(n)
        : "r"(seed)
        : "memory");

    return acc;
}

static uint32_t medir_ciclos(uint32_t n)
{
    /*
     * Nao desabilitar interrupcoes aqui: o laco leva centenas de milissegundos
     * e o interrupt watchdog da ESP32 dispara se as interrupcoes ficarem
     * bloqueadas por muito tempo. O CCOUNT continua contando normalmente.
     * Interrupcoes eventuais entram nas 5 medicoes; a mediana reduz o ruido.
     */
    uint32_t c0 = xthal_get_ccount();
    uint32_t resultado = kernel_xtensa(n);
    uint32_t c1 = xthal_get_ccount();

    volatile uint32_t sink = resultado;
    (void)sink;
    return c1 - c0;
}

static uint32_t mediana(uint32_t *valores, int n)
{
    for (int i = 1; i < n; i++) {
        uint32_t chave = valores[i];
        int j = i - 1;
        while (j >= 0 && valores[j] > chave) {
            valores[j + 1] = valores[j];
            j--;
        }
        valores[j + 1] = chave;
    }
    return valores[n / 2];
}

static double mediana_double(double *valores, int n)
{
    for (int i = 1; i < n; i++) {
        double chave = valores[i];
        int j = i - 1;
        while (j >= 0 && valores[j] > chave) {
            valores[j + 1] = valores[j];
            j--;
        }
        valores[j + 1] = chave;
    }
    return valores[n / 2];
}

void setup()
{
    Serial.begin(115200);
    delay(1000);

    Serial.println();
    Serial.println("ESP32_IPC");
    Serial.printf("cpu_mhz=%u\n", getCpuFrequencyMhz());
    Serial.printf("iteracoes=%u\n", ITERACOES);
    Serial.printf("instrucoes_por_iteracao=%llu\n",
                  (unsigned long long)INSTRUCOES_POR_ITERACAO);

    /* Aquecimento */
    (void)medir_ciclos(ITERACOES / 10);

    uint32_t ciclos[RUNS];
    uint64_t tempos_us[RUNS];
    double ipcs[RUNS];

    for (int r = 0; r < RUNS; r++) {
        uint64_t t0 = esp_timer_get_time();
        ciclos[r] = medir_ciclos(ITERACOES);
        uint64_t t1 = esp_timer_get_time();
        tempos_us[r] = t1 - t0;

        uint64_t instrucoes = INSTRUCOES_POR_ITERACAO * ITERACOES;
        double ipc = ciclos[r] > 0 ? (double)instrucoes / (double)ciclos[r] : 0.0;
        ipcs[r] = ipc;

        Serial.printf("run%d_ciclos=%u run%d_instrucoes=%llu "
                      "run%d_ipc=%.6f run%d_tempo_ms=%.3f\n",
                      r + 1, ciclos[r], r + 1,
                      (unsigned long long)instrucoes, r + 1, ipc,
                      r + 1, (double)tempos_us[r] / 1000.0);
        delay(100);
    }

    uint32_t ciclos_med = mediana(ciclos, RUNS);
    uint64_t instrucoes = INSTRUCOES_POR_ITERACAO * ITERACOES;
    double ipc_med = mediana_double(ipcs, RUNS);

    Serial.printf("instrucoes=%llu\n", (unsigned long long)instrucoes);
    Serial.printf("ciclos=%u\n", ciclos_med);
    Serial.printf("ipc=%.6f\n", ipc_med);
    Serial.println("FIM");
}

void loop()
{
    delay(1000);
}
