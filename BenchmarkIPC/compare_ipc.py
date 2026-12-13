#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Compara os IPCs medianos das saidas de ipc_pc e do firmware ESP32.

Uso:
    python3 compare_ipc.py pc_ipc.txt esp_ipc.txt

As saidas devem conter uma linha exatamente no formato:
    ipc=1.234567
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

PADRAO_IPC = re.compile(r"^ipc=([0-9]+(?:\.[0-9]+)?)$")


def extrair_ipc(caminho: Path) -> float:
    for linha in caminho.read_text(encoding="utf-8", errors="replace").splitlines():
        m = PADRAO_IPC.match(linha.strip())
        if m:
            return float(m.group(1))
    raise ValueError(f"nao encontrei linha 'ipc=...' em {caminho}")


def main() -> int:
    if len(sys.argv) != 3:
        print("uso: python3 compare_ipc.py <saida_pc.txt> <saida_esp32.txt>")
        return 1

    try:
        pc = extrair_ipc(Path(sys.argv[1]))
        esp = extrair_ipc(Path(sys.argv[2]))
    except (OSError, ValueError) as exc:
        print(f"erro: {exc}")
        return 1

    print("Plataforma   IPC")
    print(f"PC           {pc:.6f}")
    print(f"ESP32        {esp:.6f}")
    if esp > 0:
        print(f"PC/ESP32     {pc / esp:.2f}x")
    if pc > 0:
        print(f"ESP32/PC     {esp / pc:.2f}x")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
