#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Consolida e resume os testes de comunicacao PC <-> ESP32.

Le apenas os logs brutos em TESTES_ESP_PC/ e TESTES_PC_ESP/, pareia cada
JSON com o log do INA226 mais proximo pelo horario do nome do arquivo e
grava uma camada de analise em logs/analise/.

Saidas:
  dados_consolidados.csv  - uma linha por execucao (JSON + INA)
  resumo_tempos.csv       - media/mediana/desvio/min/max por cenario/algoritmo
  resumo_energia.csv      - energia e potencia medias da janela do INA
  etapas_ina.csv          - energia por etapa marcada no GPIO26 (quando existe)
  figuras/tempos_processamento.png
  figuras/energia_janela.png
  README.md

Nao altera nenhum log original.
"""

from __future__ import annotations

import csv
import json
import math
import re
import statistics
from collections import defaultdict
from datetime import datetime
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np

BASE = Path(__file__).resolve().parent
OUT = BASE / "analise"
FIG = OUT / "figuras"
CENARIOS = [
    ("ESP_PC", BASE / "TESTES_ESP_PC"),
    ("PC_ESP", BASE / "TESTES_PC_ESP"),
]
JANELA_PAREAMENTO_S = 120
DISPLAY = {"WOTS": "WOTS+"}

CAMPOS = [
    "cenario", "algoritmo", "execucao", "arquivo_json", "arquivo_ina",
    "dt_json_ina_s", "pc_operacao", "esp_operacao", "resultado",
    "pc_keygen_ms", "pc_geracao_sk_ms", "pc_geracao_pk_ms",
    "pc_assinatura_ms", "pc_verificacao_ms",
    "esp_keygen_ms", "esp_geracao_sk_ms", "esp_geracao_pk_ms",
    "esp_assinatura_ms", "esp_verificacao_ms",
    "pc_hashes", "esp_hashes", "pk_bytes", "sig_bytes", "esp_ram_bytes",
    "ina_amostras", "ina_duracao_s", "ina_energia_total_mJ",
    "ina_energia_extra_mJ", "ina_baseline_mW", "ina_potencia_media_mW",
    "ina_potencia_pico_mW", "ina_corrente_pico_mA", "ina_tensao_min_V",
    "ina_etapas",
]


def ts_json(caminho: Path) -> datetime:
    m = re.search(r"_(\d{8})_(\d{6})\.json$", caminho.name)
    if not m:
        raise ValueError(f"nome de JSON sem timestamp: {caminho}")
    return datetime.strptime(m.group(1) + m.group(2), "%Y%m%d%H%M%S")


def ts_ina(caminho: Path) -> datetime:
    m = re.search(
        r"INA226_(\d{4})-(\d{2})-(\d{2})_(\d{2})-(\d{2})-(\d{2})\.txt$",
        caminho.name,
    )
    if not m:
        raise ValueError(f"nome de INA sem timestamp: {caminho}")
    return datetime(*map(int, m.groups()))


def ms(dados: dict, chave: str):
    valor = dados.get(chave)
    return None if valor is None else float(valor) / 1000.0


def parse_ina(caminho: Path):
    """Le amostras e marcadores #ETAPA. Retorna None se nao houver amostras."""
    amostras = []
    etapas = []
    with caminho.open(encoding="utf-8", errors="replace") as arq:
        for linha in arq:
            linha = linha.strip()
            if not linha or linha.startswith("tempo_ms"):
                continue
            if linha.startswith("#ETAPA"):
                campos = linha.split(";")
                if len(campos) >= 3:
                    etapas.append((float(campos[1]), campos[2]))
                continue
            campos = linha.split(";")
            if len(campos) < 5:
                continue
            try:
                amostras.append([float(x) for x in campos[:5]])
            except ValueError:
                continue

    if not amostras:
        return None

    tempos = [a[0] for a in amostras]
    potencias = [a[4] for a in amostras]
    correntes = [a[3] for a in amostras]
    tensoes = [a[1] for a in amostras]

    duracao = (tempos[-1] - tempos[0]) / 1000.0
    energia = sum(
        (potencias[i] + potencias[i + 1]) / 2.0 * ((tempos[i + 1] - tempos[i]) / 1000.0)
        for i in range(len(tempos) - 1)
    )

    # Primeiros 5 s antes da operacao (ou antes do primeiro marcador de etapa).
    corte = etapas[0][0] if etapas else tempos[0] + 5000
    pre = [potencias[i] for i in range(len(tempos)) if tempos[i] < corte]
    baseline = statistics.median(pre) if len(pre) >= 3 else min(potencias)

    energia_extra = 0.0
    for i in range(len(tempos) - 1):
        dt = (tempos[i + 1] - tempos[i]) / 1000.0
        media = (potencias[i] + potencias[i + 1]) / 2.0
        energia_extra += max(0.0, media - baseline) * dt

    # Energia bruta por etapa (marcadores GPIO26), quando existirem.
    etapas_mJ = []
    for i, (inicio, nome) in enumerate(etapas):
        fim = etapas[i + 1][0] if i + 1 < len(etapas) else tempos[-1]
        energia_etapa = 0.0
        for a, b in zip(amostras, amostras[1:]):
            lo, hi = max(a[0], inicio), min(b[0], fim)
            if hi <= lo:
                continue
            if b[0] == a[0]:
                p_lo = p_hi = a[4]
            else:
                p_lo = a[4] + (b[4] - a[4]) * (lo - a[0]) / (b[0] - a[0])
                p_hi = a[4] + (b[4] - a[4]) * (hi - a[0]) / (b[0] - a[0])
            energia_etapa += (p_lo + p_hi) / 2.0 * ((hi - lo) / 1000.0)
        etapas_mJ.append((nome, energia_etapa))

    return {
        "ina_amostras": len(amostras),
        "ina_duracao_s": duracao,
        "ina_energia_total_mJ": energia,
        "ina_energia_extra_mJ": energia_extra,
        "ina_baseline_mW": baseline,
        "ina_potencia_media_mW": energia / duracao if duracao else 0.0,
        "ina_potencia_pico_mW": max(potencias),
        "ina_corrente_pico_mA": max(correntes),
        "ina_tensao_min_V": min(tensoes),
        "ina_etapas": "; ".join(f"{n}: {v:.2f} mJ" for n, v in etapas_mJ),
        "etapas_detalhe": etapas_mJ,
    }


def parear(scenario_dir: Path):
    jsons = sorted(scenario_dir.glob("*.json"))
    inas = sorted(scenario_dir.rglob("INA226_*.txt"))
    usados = set()
    pares = []
    for caminho_json in jsons:
        t_json = ts_json(caminho_json)
        melhor = None
        for caminho_ina in inas:
            if caminho_ina in usados:
                continue
            delta = (t_json - ts_ina(caminho_ina)).total_seconds()
            if melhor is None or abs(delta) < abs(melhor[1]):
                melhor = (caminho_ina, delta)
        if melhor is not None and abs(melhor[1]) <= JANELA_PAREAMENTO_S:
            usados.add(melhor[0])
            pares.append((caminho_json, melhor[0], melhor[1]))
        else:
            pares.append((caminho_json, None, None))
    return pares


def montar_linhas():
    linhas = []
    for cenario, pasta in CENARIOS:
        pares = parear(pasta)
        contador = defaultdict(int)
        for caminho_json, caminho_ina, delta in pares:
            with caminho_json.open(encoding="utf-8") as arq:
                dados = json.load(arq)
            pc = dados.get("pc", {})
            esp = dados.get("esp", {})
            algoritmo = esp.get("algoritmo") or pc.get("algoritmo") or "?"
            algoritmo = DISPLAY.get(algoritmo, algoritmo)
            contador[algoritmo] += 1

            info_ina = parse_ina(caminho_ina) if caminho_ina else None
            etapa_detalhe = info_ina.pop("etapas_detalhe", []) if info_ina else []

            linha = {
                "cenario": cenario,
                "algoritmo": algoritmo,
                "execucao": contador[algoritmo],
                "arquivo_json": caminho_json.name,
                "arquivo_ina": caminho_ina.name if caminho_ina else "",
                "dt_json_ina_s": f"{delta:.1f}" if delta is not None else "",
                "pc_operacao": pc.get("operacao", ""),
                "esp_operacao": esp.get("operacao", ""),
                "resultado": pc.get("resultado", esp.get("resultado", "")),
                "pc_keygen_ms": ms(pc, "tempo_keygen_us"),
                "pc_geracao_sk_ms": ms(pc, "tempo_geracao_sk_us"),
                "pc_geracao_pk_ms": ms(pc, "tempo_geracao_pk_us"),
                "pc_assinatura_ms": ms(pc, "tempo_assinatura_us"),
                "pc_verificacao_ms": ms(pc, "tempo_verificacao_us"),
                "esp_keygen_ms": ms(esp, "tempo_keygen_us"),
                "esp_geracao_sk_ms": ms(esp, "tempo_geracao_sk_us"),
                "esp_geracao_pk_ms": ms(esp, "tempo_geracao_pk_us"),
                "esp_assinatura_ms": ms(esp, "tempo_assinatura_us"),
                "esp_verificacao_ms": ms(esp, "tempo_verificacao_us"),
                "pc_hashes": pc.get("numero_hashes", ""),
                "esp_hashes": esp.get("numero_hashes", ""),
                "pk_bytes": esp.get("tamanho_pkey_bytes", pc.get("tamanho_pkey_bytes", "")),
                "sig_bytes": esp.get("tamanho_assinatura_bytes", pc.get("tamanho_assinatura_bytes", "")),
                "esp_ram_bytes": esp.get("uso_ram_bytes", ""),
            }
            if info_ina:
                linha.update({k: v for k, v in info_ina.items() if k != "etapas_detalhe"})
            linhas.append((linha, cenario, algoritmo, etapa_detalhe, caminho_ina))
    return linhas


def resumir_tempos(linhas):
    grupos = defaultdict(list)
    for linha, cenario, algoritmo, _, _ in linhas:
        if cenario == "ESP_PC":
            pares = [
                ("ESP32", "assinatura", linha["esp_assinatura_ms"]),
                ("PC", "verificacao", linha["pc_verificacao_ms"]),
                ("ESP32", "keygen", linha["esp_keygen_ms"]),
            ]
        else:
            pares = [
                ("PC", "assinatura", linha["pc_assinatura_ms"]),
                ("ESP32", "verificacao", linha["esp_verificacao_ms"]),
                ("PC", "keygen", linha["pc_keygen_ms"]),
            ]
        for lado, operacao, valor in pares:
            if valor is not None:
                grupos[(cenario, algoritmo, lado, operacao)].append(valor)

    resultado = []
    for (cenario, algoritmo, lado, operacao), valores in sorted(grupos.items()):
        resultado.append({
            "cenario": cenario,
            "algoritmo": algoritmo,
            "lado": lado,
            "operacao": operacao,
            "n": len(valores),
            "media_ms": statistics.mean(valores),
            "mediana_ms": statistics.median(valores),
            "desvio_padrao_ms": statistics.stdev(valores) if len(valores) > 1 else 0.0,
            "min_ms": min(valores),
            "max_ms": max(valores),
        })
    return resultado


def comparar_plataformas(resumo):
    def mediana(cenario, algoritmo, lado, operacao):
        for r in resumo:
            if (r["cenario"] == cenario and r["algoritmo"] == algoritmo
                    and r["lado"] == lado and r["operacao"] == operacao):
                return r["mediana_ms"]
        return None

    algoritmos = sorted({r["algoritmo"] for r in resumo})
    resultado = []
    for algoritmo in algoritmos:
        pc_sign = mediana("PC_ESP", algoritmo, "PC", "assinatura")
        esp_sign = mediana("ESP_PC", algoritmo, "ESP32", "assinatura")
        pc_ver = mediana("ESP_PC", algoritmo, "PC", "verificacao")
        esp_ver = mediana("PC_ESP", algoritmo, "ESP32", "verificacao")
        fator_sign = (esp_sign / pc_sign) if pc_sign and esp_sign else None
        fator_ver = (esp_ver / pc_ver) if pc_ver and esp_ver else None
        resultado.append({
            "algoritmo": algoritmo,
            "pc_assinatura_ms": pc_sign,
            "esp_assinatura_ms": esp_sign,
            "pc_verificacao_ms": pc_ver,
            "esp_verificacao_ms": esp_ver,
            "fator_assinatura_esp_pc": fator_sign,
            "fator_verificacao_esp_pc": fator_ver,
        })
    return resultado


def resumir_energia(linhas):
    grupos = defaultdict(list)
    for linha, cenario, algoritmo, _, _ in linhas:
        if linha.get("ina_energia_total_mJ") is not None:
            grupos[(cenario, algoritmo)].append(linha)
    resultado = []
    for (cenario, algoritmo), itens in sorted(grupos.items()):
        resultado.append({
            "cenario": cenario,
            "algoritmo": algoritmo,
            "n": len(itens),
            "duracao_media_s": statistics.mean(x["ina_duracao_s"] for x in itens),
            "energia_total_media_mJ": statistics.mean(x["ina_energia_total_mJ"] for x in itens),
            "energia_extra_media_mJ": statistics.mean(x["ina_energia_extra_mJ"] for x in itens),
            "baseline_media_mW": statistics.mean(x["ina_baseline_mW"] for x in itens),
            "potencia_media_mW": statistics.mean(x["ina_potencia_media_mW"] for x in itens),
            "potencia_pico_media_mW": statistics.mean(x["ina_potencia_pico_mW"] for x in itens),
            "tensao_min_V": min(x["ina_tensao_min_V"] for x in itens),
        })
    return resultado


def figura_tempos(resumo):
    cenarios = ["ESP_PC", "PC_ESP"]
    titulos = {
        "ESP_PC": "ESP32 assina -> PC verifica",
        "PC_ESP": "PC assina -> ESP32 verifica",
    }
    fig, eixos = plt.subplots(1, 2, figsize=(14, 6))
    for ax, cenario in zip(eixos, cenarios):
        algos = sorted({r["algoritmo"] for r in resumo if r["cenario"] == cenario})
        assinatura = [
            next(r["mediana_ms"] for r in resumo
                 if r["cenario"] == cenario and r["algoritmo"] == a and r["operacao"] == "assinatura")
            for a in algos
        ]
        verificacao = [
            next(r["mediana_ms"] for r in resumo
                 if r["cenario"] == cenario and r["algoritmo"] == a and r["operacao"] == "verificacao")
            for a in algos
        ]
        x = np.arange(len(algos))
        largura = 0.36
        b1 = ax.bar(x - largura / 2, assinatura, largura, label="Assinatura", color="#1f77b4")
        b2 = ax.bar(x + largura / 2, verificacao, largura, label="Verificação", color="#d62728")
        ax.set_yscale("log")
        ax.set_ylim(top=max(assinatura + verificacao) * 3.0)
        ax.set_xticks(x)
        ax.set_xticklabels(algos, rotation=20, ha="right")
        ax.set_ylabel("Tempo (ms, escala log)")
        ax.set_title(titulos[cenario])
        ax.grid(True, axis="y", alpha=0.3)
        ax.legend()
        for barras in (b1, b2):
            for barra in barras:
                altura = barra.get_height()
                ax.annotate(f"{altura:.3g}", (barra.get_x() + barra.get_width() / 2, altura),
                            xytext=(0, 3), textcoords="offset points",
                            ha="center", va="bottom", fontsize=7, rotation=90)
    fig.suptitle("Tempos de processamento (mediana de 3 execuções)", fontsize=14)
    fig.tight_layout(rect=(0, 0, 1, 0.95))
    fig.savefig(FIG / "tempos_processamento.png", dpi=150)
    plt.close(fig)


def figura_energia(energia):
    cenarios = ["ESP_PC", "PC_ESP"]
    titulos = {
        "ESP_PC": "ESP32 assina -> PC verifica",
        "PC_ESP": "PC assina -> ESP32 verifica",
    }
    fig, eixos = plt.subplots(1, 2, figsize=(14, 6))
    for ax, cenario in zip(eixos, cenarios):
        itens = [r for r in energia if r["cenario"] == cenario]
        algos = [r["algoritmo"] for r in itens]
        total = [r["energia_total_media_mJ"] for r in itens]
        extra = [r["energia_extra_media_mJ"] for r in itens]
        x = np.arange(len(algos))
        largura = 0.36
        ax.bar(x - largura / 2, total, largura, label="Janela total", color="#9ecae1")
        ax.bar(x + largura / 2, extra, largura, label="Acima do baseline", color="#e6550d")
        ax.set_xticks(x)
        ax.set_xticklabels(algos, rotation=20, ha="right")
        ax.set_ylabel("Energia (mJ)")
        ax.set_title(titulos[cenario])
        ax.grid(True, axis="y", alpha=0.3)
        ax.legend()
    fig.suptitle("Energia da janela do INA226 (média de 3 execuções)", fontsize=14)
    fig.tight_layout(rect=(0, 0, 1, 0.95))
    fig.savefig(FIG / "energia_janela.png", dpi=150)
    plt.close(fig)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    FIG.mkdir(parents=True, exist_ok=True)

    linhas = montar_linhas()

    with (OUT / "dados_consolidados.csv").open("w", newline="", encoding="utf-8") as arq:
        escritor = csv.DictWriter(arq, fieldnames=CAMPOS, extrasaction="ignore")
        escritor.writeheader()
        for linha, _, _, _, _ in linhas:
            escritor.writerow(linha)

    resumo_tempos = resumir_tempos(linhas)
    with (OUT / "resumo_tempos.csv").open("w", newline="", encoding="utf-8") as arq:
        escritor = csv.DictWriter(arq, fieldnames=list(resumo_tempos[0]))
        escritor.writeheader()
        escritor.writerows(resumo_tempos)

    resumo_energia = resumir_energia(linhas)
    with (OUT / "resumo_energia.csv").open("w", newline="", encoding="utf-8") as arq:
        escritor = csv.DictWriter(arq, fieldnames=list(resumo_energia[0]))
        escritor.writeheader()
        escritor.writerows(resumo_energia)

    comparacao = comparar_plataformas(resumo_tempos)
    with (OUT / "comparacao_plataformas.csv").open("w", newline="", encoding="utf-8") as arq:
        escritor = csv.DictWriter(arq, fieldnames=list(comparacao[0]))
        escritor.writeheader()
        escritor.writerows(comparacao)

    with (OUT / "etapas_ina.csv").open("w", newline="", encoding="utf-8") as arq:
        escritor = csv.writer(arq)
        escritor.writerow(["cenario", "algoritmo", "arquivo_ina", "etapa", "energia_mJ"])
        for linha, cenario, algoritmo, etapas, caminho_ina in linhas:
            for nome, valor in etapas:
                escritor.writerow([cenario, algoritmo, caminho_ina.name if caminho_ina else "", nome, f"{valor:.3f}"])

    figura_tempos(resumo_tempos)
    figura_energia(resumo_energia)

    # Resumo no terminal
    print(f"Execuções consolidadas: {len(linhas)}")
    print(f"Saída: {OUT}")
    print("\nResumo de tempos (mediana):")
    for r in resumo_tempos:
        if r["operacao"] in ("assinatura", "verificacao"):
            print(f"  {r['cenario']:6} {r['algoritmo']:7} {r['lado']:5} {r['operacao']:11} "
                  f"mediana={r['mediana_ms']:9.3f} ms  min={r['min_ms']:9.3f}  max={r['max_ms']:9.3f}")
    print("\nResumo de energia (janela):")
    for r in resumo_energia:
        print(f"  {r['cenario']:6} {r['algoritmo']:7} E_total={r['energia_total_media_mJ']:7.2f} mJ "
              f"E_extra={r['energia_extra_media_mJ']:7.2f} mJ  Pmed={r['potencia_media_mW']:5.2f} mW")

    print("\nComparação PC x ESP32 (medianas):")
    for r in comparacao:
        print(f"  {r['algoritmo']:7} assinatura PC/ESP = {r['pc_assinatura_ms']} / {r['esp_assinatura_ms']} ms; "
              f"verificação PC/ESP = {r['pc_verificacao_ms']} / {r['esp_verificacao_ms']} ms")


if __name__ == "__main__":
    main()
