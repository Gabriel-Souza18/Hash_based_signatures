#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Gera gráficos dos logs do sensor INA226 da pasta de resultados do TCC.

Formato dos logs:
    tempo_ms;tensao_V;shunt_mV;corrente_mA;potencia_mW
    #ETAPA;<millis>;<GERACAO|ASSINATURA|VERIFICACAO>   <-- opcional
    ...
    <NOME_DO_ALGORITMO>        <-- última linha, sem ';'

Cada linha "#ETAPA;" registra a mudança de etapa do benchmark (sinal enviado
pela ESP32 que executa as assinaturas). Elas são lidas e usadas para desenhar
uma linha vertical no instante da troca; não entram nas séries de amostras.

Os arquivos são abertos SOMENTE PARA LEITURA: este programa grava apenas
imagens na pasta de saída. O nome do algoritmo no fim de cada log nunca é
removido nem reescrito; ele é lido e usado no título e na legenda dos gráficos.

Uso:
    python3 graficos_ina.py
    python3 graficos_ina.py --pasta "REsultados Bench TCC" --saida graficos
"""

from __future__ import annotations

import argparse
import hashlib
import re
from dataclasses import dataclass
from pathlib import Path

import matplotlib

matplotlib.use("Agg")  # salva arquivos sem precisar de tela
import matplotlib.pyplot as plt
from matplotlib.lines import Line2D

PADRAO_ARQUIVOS = "INA226_*.txt"
NOME_AUSENTE = "SEM_NOME"
LIMITE_ROTULO = 40

# Nome de algoritmo aceito no fim do arquivo (ex.: LOTS, wots, WOTS+, HORST).
PADRAO_ROTULO = re.compile(r"[A-Za-zÀ-ÿ0-9][A-Za-zÀ-ÿ0-9+_.\- ]{0,%d}" % (LIMITE_ROTULO - 1))

# Marca de mudança de etapa gravada pelo leitor INA226 (ex.: "#ETAPA;264229;GERACAO").
PREFIXO_ETAPA = "#ETAPA"
CORES_ETAPAS = {
    "GERACAO": "#6a3d9a",
    "ASSINATURA": "#ff7f0e",
    "VERIFICACAO": "#17becf",
}
COR_ETAPA_PADRAO = "#555555"


@dataclass
class EtapaLog:
    tempo_s: float
    nome: str


@dataclass
class LogINA:
    caminho: Path
    algoritmo: str
    nome_no_arquivo: bool
    tempo_s: list[float]
    tensao_v: list[float]
    corrente_ma: list[float]
    potencia_mw: list[float]
    etapas: list[EtapaLog]


def numero(texto: str) -> float:
    """Converte '4.889' ou '4,889' em float."""
    texto = texto.strip()
    if "," in texto and "." not in texto:
        texto = texto.replace(",", ".")
    return float(texto)


def extrair_algoritmo(linhas: list[str]) -> str | None:
    """Lê o nome do algoritmo na última linha útil, sem alterar o arquivo.

    O nome fica depois dos dados, em uma linha sem ';'. Se a última linha
    não vazia for um dado (contém ';'), considera-se que não há nome.
    """
    for linha in reversed(linhas):
        texto = linha.strip()
        if not texto:
            continue
        if ";" in texto:
            return None
        if any(c.isalpha() for c in texto) and PADRAO_ROTULO.fullmatch(texto):
            return texto
        return None
    return None


def ler_log(caminho: Path) -> LogINA | None:
    """Lê um log INA226. Atenção: o arquivo é aberto apenas para leitura."""
    linhas = caminho.read_text(encoding="utf-8", errors="replace").splitlines()
    rotulo = extrair_algoritmo(linhas)

    tempo_ms: list[float] = []
    tensao: list[float] = []
    corrente: list[float] = []
    potencia: list[float] = []
    etapas_ms: list[tuple[float, str]] = []  # (instante em us, nome da etapa)

    for linha in linhas:
        if linha.lstrip().startswith(PREFIXO_ETAPA):
            campos = [campo.strip() for campo in linha.split(";")]
            try:
                # Campo 1: ms desde o boot. Campo 3 (opcional): us desde o boot,
                # carimbado na ISR com resolucao de 1 us.
                instante_us = numero(campos[3]) if len(campos) > 3 else numero(campos[1]) * 1000.0
                etapas_ms.append((instante_us, campos[2].upper()))
            except (ValueError, IndexError):
                continue  # marca de etapa malformada
            continue
        if linha.count(";") < 3:
            continue
        campos = [campo.strip() for campo in linha.split(";")]
        try:
            t = numero(campos[0])
            v = numero(campos[1])
            i = numero(campos[3])
            p = numero(campos[4]) if len(campos) > 4 else v * i
        except (ValueError, IndexError):
            continue  # cabeçalho ou linha inválida

        tempo_ms.append(t)
        tensao.append(v)
        corrente.append(i)
        potencia.append(p)

    if not tempo_ms:
        return None

    t0 = tempo_ms[0]
    return LogINA(
        caminho=caminho,
        algoritmo=rotulo if rotulo else NOME_AUSENTE,
        nome_no_arquivo=rotulo is not None,
        tempo_s=[(t - t0) / 1000.0 for t in tempo_ms],
        tensao_v=tensao,
        corrente_ma=corrente,
        potencia_mw=potencia,
        etapas=[EtapaLog((us / 1000.0 - t0) / 1000.0, nome) for us, nome in etapas_ms],
    )


def nome_seguro(texto: str) -> str:
    """Deixa o nome do algoritmo seguro para usar em nome de arquivo."""
    return re.sub(r"[^A-Za-z0-9+_.-]+", "_", texto).strip("_") or "sem_nome"


def rotulo_curto(log: LogINA) -> str:
    """Nome do algoritmo + horário do log, para a legenda do comparativo."""
    achado = re.search(r"INA226_\d{4}-\d{2}-\d{2}_(\d{2})-(\d{2})-(\d{2})", log.caminho.name)
    hora = f"{achado.group(1)}:{achado.group(2)}:{achado.group(3)}" if achado else log.caminho.stem
    return f"{log.algoritmo} ({hora})"


def desenhar_etapas(eixos: tuple, log: LogINA) -> None:
    """Desenha uma linha vertical em cada mudança de etapa registrada no log."""
    if not log.etapas:
        return

    ax_v = eixos[0]
    nomes: list[str] = []
    for etapa in log.etapas:
        cor = CORES_ETAPAS.get(etapa.nome, COR_ETAPA_PADRAO)
        for eixo in eixos:
            eixo.axvline(
                etapa.tempo_s,
                color=cor,
                linestyle="--",
                linewidth=1.2,
                alpha=0.85,
                zorder=1,
            )
        ax_v.text(
            etapa.tempo_s,
            0.98,
            etapa.nome,
            transform=ax_v.get_xaxis_transform(),
            rotation=90,
            ha="right",
            va="top",
            fontsize=8,
            color=cor,
        )
        if etapa.nome not in nomes:
            nomes.append(etapa.nome)

    handles = [
        Line2D(
            [0],
            [0],
            color=CORES_ETAPAS.get(nome, COR_ETAPA_PADRAO),
            linestyle="--",
            linewidth=1.2,
            label=f"etapa: {nome}",
        )
        for nome in nomes
    ]
    ax_v.legend(handles=handles, loc="best", fontsize=8, framealpha=0.9)


def gerar_grafico_individual(log: LogINA, destino: Path) -> None:
    fig, (ax_v, ax_i, ax_p) = plt.subplots(3, 1, figsize=(10, 8), sharex=True)

    estilo: dict = {"linewidth": 1.2}
    if len(log.tempo_s) <= 60:  # logs curtos: marcar cada amostra
        estilo.update(marker="o", markersize=3)

    ax_v.plot(log.tempo_s, log.tensao_v, color="#1f77b4", **estilo)
    ax_i.plot(log.tempo_s, log.corrente_ma, color="#d62728", **estilo)
    ax_p.plot(log.tempo_s, log.potencia_mw, color="#2ca02c", **estilo)

    ax_v.set_ylabel("Tensão (V)")
    ax_i.set_ylabel("Corrente (mA)")
    ax_p.set_ylabel("Potência (mW)")
    ax_p.set_xlabel("Tempo desde o início do log (s)")

    for eixo in (ax_v, ax_i, ax_p):
        eixo.grid(True, alpha=0.3)

    desenhar_etapas((ax_v, ax_i, ax_p), log)
    # axvline altera os limites automaticamente; fixa a janela nas amostras.
    ax_p.set_xlim(log.tempo_s[0], log.tempo_s[-1])

    nota = "" if log.nome_no_arquivo else "  (sem nome no fim do arquivo)"
    fig.suptitle(f"INA226 — {log.algoritmo}{nota}", fontsize=14, fontweight="bold")
    fig.text(0.5, 0.935, log.caminho.name, ha="center", va="top", fontsize=9, color="0.4")
    fig.tight_layout(rect=(0, 0, 1, 0.90))
    fig.savefig(destino, dpi=150)
    plt.close(fig)


def gerar_comparativo(logs: list[LogINA], destino: Path) -> None:
    fig, (ax_i, ax_p) = plt.subplots(2, 1, figsize=(11, 7.5), sharex=True)

    for log in logs:
        estilo: dict = {"linewidth": 1.1}
        if len(log.tempo_s) <= 60:
            estilo.update(marker="o", markersize=2.5)
        rotulo = rotulo_curto(log)
        ax_i.plot(log.tempo_s, log.corrente_ma, label=rotulo, **estilo)
        ax_p.plot(log.tempo_s, log.potencia_mw, label=rotulo, **estilo)

    ax_i.set_ylabel("Corrente (mA)")
    ax_p.set_ylabel("Potência (mW)")
    ax_p.set_xlabel("Tempo desde o início de cada log (s)")
    ax_i.grid(True, alpha=0.3)
    ax_p.grid(True, alpha=0.3)

    handles, labels = ax_p.get_legend_handles_labels()
    fig.legend(handles, labels, loc="lower center", ncol=3, fontsize=8.5, frameon=False)

    fig.suptitle(
        "Comparativo dos logs INA226 — corrente e potência",
        fontsize=14,
        fontweight="bold",
    )
    fig.text(
        0.5,
        0.935,
        "Nomes dos algoritmos lidos do fim de cada arquivo; tempo relativo ao início do log. "
        "Linhas de etapa aparecem apenas nos gráficos individuais.",
        ha="center",
        va="top",
        fontsize=8.5,
        color="0.4",
    )
    fig.tight_layout(rect=(0, 0.10, 1, 0.90))
    fig.savefig(destino, dpi=150, bbox_inches="tight")
    plt.close(fig)


def hash_arquivo(caminho: Path) -> str:
    return hashlib.sha256(caminho.read_bytes()).hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Gera gráficos dos logs INA226 (os logs não são modificados)."
    )
    parser.add_argument(
        "--pasta",
        type=Path,
        default=Path(__file__).resolve().parent,
        help="pasta com os arquivos INA226_*.txt (padrão: pasta deste script)",
    )
    parser.add_argument(
        "--saida",
        type=Path,
        default=None,
        help="pasta onde salvar os PNGs (padrão: <pasta>/graficos)",
    )
    args = parser.parse_args()

    pasta = args.pasta.expanduser().resolve()
    if not pasta.is_dir():
        parser.error(f"pasta não encontrada: {pasta}")

    arquivos = sorted(pasta.glob(PADRAO_ARQUIVOS))
    if not arquivos:
        parser.error(f"nenhum arquivo '{PADRAO_ARQUIVOS}' encontrado em {pasta}")

    saida = (args.saida or pasta / "graficos").expanduser()
    saida.mkdir(parents=True, exist_ok=True)

    # Guarda os hashes para confirmar, no final, que os logs não foram tocados.
    hashes_antes = {arquivo: hash_arquivo(arquivo) for arquivo in arquivos}

    print(f"{len(arquivos)} log(s) INA226 encontrado(s) em: {pasta}\n")

    logs: list[LogINA] = []
    for indice, arquivo in enumerate(arquivos, start=1):
        log = ler_log(arquivo)
        if log is None:
            print(f"[{indice}/{len(arquivos)}] {arquivo.name}: sem dados, ignorado.")
            continue

        logs.append(log)
        duracao = log.tempo_s[-1] - log.tempo_s[0]
        situacao = log.algoritmo if log.nome_no_arquivo else f"{NOME_AUSENTE} (nome ausente no fim)"
        print(
            f"[{indice}/{len(arquivos)}] {arquivo.name}: "
            f"{len(log.tempo_s)} amostras, {duracao:.1f} s, algoritmo={situacao}, "
            f"mudanças de etapa={len(log.etapas)}"
        )

        destino = saida / f"{arquivo.stem}_{nome_seguro(log.algoritmo)}.png"
        gerar_grafico_individual(log, destino)

    if not logs:
        parser.error("nenhum log com dados válidos.")

    gerar_comparativo(logs, saida / "comparativo_ina.png")

    print(f"\nGráficos salvos em: {saida}")
    print(f"  {len(logs)} gráfico(s) individual(is) + comparativo_ina.png\n")

    print("Resumo por log:")
    for log in logs:
        i_media = sum(log.corrente_ma) / len(log.corrente_ma)
        p_media = sum(log.potencia_mw) / len(log.potencia_mw)
        print(
            f"  {log.algoritmo:<10} corrente média {i_media:5.2f} mA (pico {max(log.corrente_ma):5.2f}) | "
            f"potência média {p_media:5.2f} mW (pico {max(log.potencia_mw):5.2f})"
        )
        if log.etapas:
            marcas = ", ".join(f"{etapa.nome}@{etapa.tempo_s:.1f}s" for etapa in log.etapas)
            print(f"  {'':<10} etapas: {marcas}")

    sem_nome = [log.caminho.name for log in logs if not log.nome_no_arquivo]
    if sem_nome:
        print("\nAviso: estes arquivos não têm nome de algoritmo na última linha:")
        for nome in sem_nome:
            print(f"  - {nome}")
        print("Eles foram rotulados como SEM_NOME (os arquivos não foram alterados).")

    alterados = [arquivo.name for arquivo in arquivos if hash_arquivo(arquivo) != hashes_antes[arquivo]]
    if alterados:
        raise SystemExit(f"ERRO: log(s) alterado(s) durante a execução: {', '.join(alterados)}")

    print("\nOK: logs originais intactos; nomes dos algoritmos preservados.")


if __name__ == "__main__":
    main()
