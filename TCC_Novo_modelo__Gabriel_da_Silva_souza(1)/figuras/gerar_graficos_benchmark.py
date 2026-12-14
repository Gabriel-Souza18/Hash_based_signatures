#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Gera os graficos de comparacao usados no TCC.

Os valores numericos vem das tabelas 1, 2, 3, 4 e 5 do TCC.
Os graficos de comunicacao (tempos) e do INA sao copiados dos arquivos
gerados nas analises correspondentes.
"""

from __future__ import annotations

import shutil
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

BASE = Path(__file__).resolve().parent
TCC = BASE.parent
RAIZ = TCC.parent

ALGORITMOS = ["LOTS", "WOTS+", "HORS", "HORST", "MSS", "SPHINCS"]

# Tabela 1 (PC) e Tabela 2 (ESP32): milissegundos.
PC_ASSINATURA = [0.003, 1.361, 0.003, 2.598, 0.962, 505.337]
PC_VERIFICACAO = [0.237, 1.592, 1.902, 2.602, 5.298, 21.919]
ESP_ASSINATURA = [0.074, 89.463, 0.104, 97.286, 89.673, np.nan]
ESP_VERIFICACAO = [10.082, 90.336, 1.127, 15.675, 90.872, np.nan]

# Tabelas 4 e 5: corrente media e de pico (mA).
CENARIO_1_MEDIA = [5.72, 6.37, 6.37, 6.20, 6.06, 6.11]
CENARIO_1_PICO = [10.6, 12.7, 13.4, 14.6, 12.6, 9.4]
CENARIO_2_MEDIA = [5.88, 6.36, 5.79, 12.34, 6.31, np.nan]
CENARIO_2_PICO = [15.8, 12.3, 16.5, 13.1, 8.9, np.nan]


def configurar():
    plt.rcParams.update({
        "font.size": 10,
        "axes.titlesize": 12,
        "axes.labelsize": 11,
        "legend.fontsize": 9,
        "figure.dpi": 150,
    })


def grafico_tempos():
    fig, eixos = plt.subplots(1, 2, figsize=(13, 5.5))
    x = np.arange(len(ALGORITMOS))
    largura = 0.36

    for ax, dados_pc, dados_esp, titulo in [
        (eixos[0], PC_ASSINATURA, ESP_ASSINATURA, "Assinatura"),
        (eixos[1], PC_VERIFICACAO, ESP_VERIFICACAO, "Verificação"),
    ]:
        ax.bar(x - largura / 2, dados_pc, largura, label="PC", color="#1f77b4")
        ax.bar(x + largura / 2, dados_esp, largura, label="ESP32", color="#d62728")
        ax.set_yscale("log")
        ax.set_xticks(x)
        ax.set_xticklabels(ALGORITMOS, rotation=20, ha="right")
        ax.set_ylabel("Tempo (ms, escala log)")
        ax.set_title(titulo)
        ax.grid(True, axis="y", alpha=0.3)
        ax.legend()
        valores = [v for v in list(dados_pc) + list(dados_esp) if not np.isnan(v)]
        ax.set_ylim(top=max(valores) * 2.5)

    fig.suptitle("Benchmark isolado: PC vs. ESP32", fontsize=14)
    fig.tight_layout(rect=(0, 0, 1, 0.95))
    fig.savefig(BASE / "fig_benchmark_tempos.png", dpi=150)
    plt.close(fig)


def grafico_corrente():
    fig, eixos = plt.subplots(1, 2, figsize=(13, 5.5))
    x = np.arange(len(ALGORITMOS))
    largura = 0.36
    cenarios = [
        (eixos[0], CENARIO_1_MEDIA, CENARIO_1_PICO,
         "Cenário I: PC assina, ESP32 verifica"),
        (eixos[1], CENARIO_2_MEDIA, CENARIO_2_PICO,
         "Cenário II: ESP32 assina, PC verifica"),
    ]
    for ax, media, pico, titulo in cenarios:
        ax.bar(x - largura / 2, media, largura, label="Média", color="#1f77b4")
        ax.bar(x + largura / 2, pico, largura, label="Pico", color="#d62728")
        ax.set_xticks(x)
        ax.set_xticklabels(ALGORITMOS, rotation=20, ha="right")
        ax.set_ylabel("Corrente (mA)")
        ax.set_title(titulo)
        ax.grid(True, axis="y", alpha=0.3)
        ax.legend()

    fig.suptitle("Corrente média e de pico nos cenários de comunicação", fontsize=14)
    fig.tight_layout(rect=(0, 0, 1, 0.95))
    fig.savefig(BASE / "fig_comunicacao_corrente.png", dpi=150)
    plt.close(fig)


def copiar_existentes():
    shutil.copy2(
        RAIZ / "ComunicaçãoMQTT" / "logs" / "analise" / "figuras" / "tempos_processamento.png",
        BASE / "fig_comunicacao_tempos.png",
    )

    origem = RAIZ / "REsultados Bench TCC" / "7_12" / "graficos"
    individuais = {
        "INA226_2026-12-07_10-38-30_LOTS.png": "fig_ina_lots.png",
        "INA226_2026-12-08_09-50-02_WOTS.png": "fig_ina_wots.png",
        "INA226_2026-12-08_09-53-14_HORS.png": "fig_ina_hors.png",
        "INA226_2026-12-08_09-57-31_HORST.png": "fig_ina_horst.png",
        "INA226_2026-12-08_10-01-09_MSS.png": "fig_ina_mss.png",
    }
    for arquivo, destino in individuais.items():
        shutil.copy2(origem / arquivo, BASE / destino)


def main():
    configurar()
    grafico_tempos()
    grafico_corrente()
    copiar_existentes()
    print("Graficos gerados em", BASE)


if __name__ == "__main__":
    main()
