/*
 * ipc_pc.c
 *
 * Mede IPC (instruções por ciclo) de um kernel dependente de inteiros.
 *
 * Kernel: 8 ADD dependentes + DEC + JNZ = 10 instruções por iteração.
 *
 * Contagem:
 *   - preferencialmente usa perf_event_open (instruções e ciclos de núcleo);
 *   - se o perf estiver bloqueado, cai para rdtsc e usa a contagem estática
 *     de 10 instruções por iteração.
 *
 * Compilar:
 *   gcc -O2 -std=c11 -Wall -Wextra -o ipc_pc ipc_pc.c
 *
 * Executar:
 *   ./ipc_pc --iterations 100000000
 */

#define _GNU_SOURCE

#include <errno.h>
#include <inttypes.h>
#include <linux/perf_event.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#if defined(__x86_64__) || defined(__i386__)
#include <x86intrin.h>
#endif

#ifndef __NR_perf_event_open
#define __NR_perf_event_open 298
#endif

#define RUNS 5
#define INSTRUCOES_POR_ITERACAO 10ULL

static uint64_t agora_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int comparar_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a;
    uint64_t y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static uint64_t mediana_u64(uint64_t *valores, size_t n)
{
    qsort(valores, n, sizeof(uint64_t), comparar_u64);
    return valores[n / 2];
}

static int comparar_double(const void *a, const void *b)
{
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

static double mediana_double(double *valores, size_t n)
{
    qsort(valores, n, sizeof(double), comparar_double);
    return valores[n / 2];
}

/*
 * Kernel x86-64.
 * 8 ADD dependentes + DEC + JNZ = 10 instruções por iteração.
 * O resultado é retornado para o compilador não remover o bloco.
 */
__attribute__((noinline))
static uint64_t kernel_x86(uint64_t iteracoes)
{
    uint64_t acc = 1;
    uint64_t n = iteracoes;
    uint64_t seed = 1;

    __asm__ __volatile__(
        "1:\n\t"
        "addq %[seed], %[acc]\n\t"
        "addq %[seed], %[acc]\n\t"
        "addq %[seed], %[acc]\n\t"
        "addq %[seed], %[acc]\n\t"
        "addq %[seed], %[acc]\n\t"
        "addq %[seed], %[acc]\n\t"
        "addq %[seed], %[acc]\n\t"
        "addq %[seed], %[acc]\n\t"
        "decq %[n]\n\t"
        "jnz 1b\n\t"
        : [acc] "+r"(acc), [n] "+r"(n)
        : [seed] "r"(seed)
        : "cc");

    return acc;
}

static int abrir_contador(uint64_t config)
{
    struct perf_event_attr attr;
    memset(&attr, 0, sizeof(attr));
    attr.type = PERF_TYPE_HARDWARE;
    attr.size = sizeof(attr);
    attr.config = config;
    attr.disabled = 1;
    attr.exclude_kernel = 1;
    attr.exclude_hv = 1;
    attr.inherit = 0;

    return (int)syscall(__NR_perf_event_open, &attr, 0, -1, -1, 0);
}

static uint64_t ler_contador(int fd)
{
    uint64_t valor = 0;
    if (read(fd, &valor, sizeof(valor)) != (ssize_t)sizeof(valor)) {
        return 0;
    }
    return valor;
}

static void fixar_cpu0(void)
{
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(0, &set);
    if (sched_setaffinity(0, sizeof(set), &set) != 0) {
        fprintf(stderr, "aviso: nao foi possivel fixar na CPU 0 (%s)\n", strerror(errno));
    }
}

static uint64_t ler_tsc(void)
{
#if defined(__x86_64__) || defined(__i386__)
    return __rdtsc();
#else
    return agora_ns();
#endif
}

int main(int argc, char **argv)
{
    uint64_t iteracoes = 100000000ULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--iterations") == 0 && i + 1 < argc) {
            iteracoes = strtoull(argv[++i], NULL, 10);
        } else {
            fprintf(stderr, "uso: %s [--iterations N]\n", argv[0]);
            return 1;
        }
    }

    if (iteracoes == 0) {
        fprintf(stderr, "iteracoes deve ser > 0\n");
        return 1;
    }

    fixar_cpu0();

    int fd_instr = abrir_contador(PERF_COUNT_HW_INSTRUCTIONS);
    int fd_ciclos = abrir_contador(PERF_COUNT_HW_CPU_CYCLES);
    int usar_perf = (fd_instr >= 0 && fd_ciclos >= 0);

    if (!usar_perf) {
        fprintf(stderr,
                "aviso: perf_event_open indisponivel (instr=%d, ciclos=%d, errno=%s).\n"
                "        Usando rdtsc e contagem estatica de 10 instrucoes/iteracao.\n"
                "        Para IPC com ciclos de nucleo, rode com sudo ou ajuste perf_event_paranoid.\n",
                fd_instr, fd_ciclos, strerror(errno));
        if (fd_instr >= 0) close(fd_instr);
        if (fd_ciclos >= 0) close(fd_ciclos);
        fd_instr = fd_ciclos = -1;
    }

    /* Aquecimento */
    volatile uint64_t aquecimento = kernel_x86(iteracoes / 10);
    (void)aquecimento;

    uint64_t instrucoes[RUNS];
    uint64_t ciclos[RUNS];
    uint64_t tempos_ns[RUNS];
    double ipcs[RUNS];

    for (int r = 0; r < RUNS; r++) {
        if (usar_perf) {
            ioctl(fd_instr, PERF_EVENT_IOC_RESET, 0);
            ioctl(fd_ciclos, PERF_EVENT_IOC_RESET, 0);
            ioctl(fd_instr, PERF_EVENT_IOC_ENABLE, 0);
            ioctl(fd_ciclos, PERF_EVENT_IOC_ENABLE, 0);
        }

        uint64_t t0 = agora_ns();
        uint64_t tsc0 = ler_tsc();
        volatile uint64_t resultado = kernel_x86(iteracoes);
        uint64_t tsc1 = ler_tsc();
        uint64_t t1 = agora_ns();
        (void)resultado;

        if (usar_perf) {
            ioctl(fd_instr, PERF_EVENT_IOC_DISABLE, 0);
            ioctl(fd_ciclos, PERF_EVENT_IOC_DISABLE, 0);
            instrucoes[r] = ler_contador(fd_instr);
            ciclos[r] = ler_contador(fd_ciclos);
        } else {
            instrucoes[r] = INSTRUCOES_POR_ITERACAO * iteracoes;
            ciclos[r] = tsc1 - tsc0;
        }

        tempos_ns[r] = t1 - t0;
        ipcs[r] = (ciclos[r] > 0) ? (double)instrucoes[r] / (double)ciclos[r] : 0.0;
    }

    uint64_t instr_med = mediana_u64(instrucoes, RUNS);
    uint64_t ciclos_med = mediana_u64(ciclos, RUNS);
    uint64_t tempo_med = mediana_u64(tempos_ns, RUNS);
    double ipc_med = mediana_double(ipcs, RUNS);

    printf("PC\n");
    printf("iteracoes=%" PRIu64 "\n", iteracoes);
    printf("instrucoes_por_iteracao=%" PRIu64 "\n", (uint64_t)INSTRUCOES_POR_ITERACAO);
    printf("fonte=%s\n", usar_perf ? "perf_event_open" : "rdtsc+contagem_estatica");
    printf("instrucoes=%" PRIu64 "\n", instr_med);
    printf("ciclos=%" PRIu64 "\n", ciclos_med);
    printf("ipc=%.6f\n", ipc_med);
    printf("tempo_ms=%.3f\n", (double)tempo_med / 1e6);

    for (int r = 0; r < RUNS; r++) {
        printf("run%d_instrucoes=%" PRIu64 " run%d_ciclos=%" PRIu64
               " run%d_ipc=%.6f run%d_tempo_ms=%.3f\n",
               r + 1, instrucoes[r], r + 1, ciclos[r],
               r + 1, ipcs[r], r + 1, (double)tempos_ns[r] / 1e6);
    }

    if (usar_perf) {
        close(fd_instr);
        close(fd_ciclos);
    }

    return 0;
}
