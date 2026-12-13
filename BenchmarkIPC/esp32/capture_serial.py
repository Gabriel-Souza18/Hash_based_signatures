#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Le a serial da ESP32 e imprime as linhas no stdout.

Feito para funcionar com pipe, diferente de `pio device monitor`:

    python3 capture_serial.py /dev/ttyUSB0 | tee esp_ipc.txt

Depois de iniciar o script, pressione o botao EN/RST da ESP32 para capturar
o boot e a medicao de IPC. O script encerra ao ver a linha FIM ou apos o
timeout.

Requer pyserial. No ambiente do PlatformIO:
    ~/.platformio/penv/bin/python capture_serial.py /dev/ttyUSB0
"""

from __future__ import annotations

import argparse
import sys
import time

try:
    import serial
except ImportError:
    print(
        "erro: pyserial nao encontrado. Use o Python do PlatformIO:\n"
        "  ~/.platformio/penv/bin/python capture_serial.py /dev/ttyUSB0",
        file=sys.stderr,
    )
    raise SystemExit(1)


def main() -> int:
    parser = argparse.ArgumentParser(description="Captura a serial da ESP32.")
    parser.add_argument("port", nargs="?", default="/dev/ttyUSB0")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--timeout", type=float, default=30.0,
                        help="tempo total de captura em segundos")
    args = parser.parse_args()

    print(f"# aguardando {args.port} a {args.baud} baud...", file=sys.stderr)
    print("# pressione EN/RST na ESP32 para reiniciar e capturar o boot",
          file=sys.stderr)

    try:
        with serial.Serial(args.port, args.baud, timeout=1) as ser:
            ser.reset_input_buffer()
            fim = time.monotonic() + args.timeout
            while time.monotonic() < fim:
                linha = ser.readline()
                if not linha:
                    continue
                texto = linha.decode("utf-8", errors="replace").rstrip()
                print(texto, flush=True)
                if texto.strip() == "FIM":
                    break
    except serial.SerialException as exc:
        print(f"erro de serial: {exc}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
