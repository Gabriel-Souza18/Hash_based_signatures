import os
from collections import defaultdict

def processar_log(nome_algoritmo, nome_arquivo):
    if not os.path.exists(nome_arquivo):
        print(f"[!] Arquivo {nome_arquivo} não encontrado.\n")
        return

    # defaultdict inicializa automaticamente listas vazias para novas operações
    resultados = defaultdict(lambda: {"tempo": [], "ram": [], "hashes": []})
    validas = 0
    invalidas = 0

    with open(nome_arquivo, "r", encoding="utf-8") as arquivo:
        for linha in arquivo:
            campos = {}
            
            # Parser dos campos CHAVE=VALOR
            for item in linha.split():
                if "=" in item:
                    chave, valor = item.split("=", 1)
                    campos[chave] = valor

            operacao = campos.get("OPERACAO")
            if operacao:
                try:
                    resultados[operacao]["tempo"].append(int(campos.get("TEMPO_US", 0)))
                    resultados[operacao]["ram"].append(int(campos.get("RAM_BYTES", 0)))
                    resultados[operacao]["hashes"].append(int(campos.get("HASHES", 0)))
                except ValueError:
                    continue

            if campos.get("RESULTADO") == "VALIDA":
                validas += 1
            elif campos.get("RESULTADO") == "INVALIDA":
                invalidas += 1

    print(f"========== ALGORITMO={nome_algoritmo} ==========")

    for operacao, valores in resultados.items():
        if not valores["tempo"]:
            continue

        quantidade = len(valores["tempo"])
        tempo_medio = sum(valores["tempo"]) / quantidade
        ram_media = sum(valores["ram"]) / quantidade
        hashes_media = sum(valores["hashes"]) / quantidade

        print(
            f"OPERACAO={operacao:<16} "
            f"EXECUCOES={quantidade:<3} "
            f"TEMPO_US_MEDIO={tempo_medio:>10.2f} "
            f"HASHES_MEDIO={hashes_media:>8.2f} "
            f"RAM_BYTES_MEDIO={ram_media:>8.2f}"
        )

    print(f"RESULTADOS: VALIDAS={validas} INVALIDAS={invalidas}\n")

if __name__ == "__main__":
    arquivos_logs = {
        "LOTS": "LOTS.txt",
        "WOTS+": "WOTS.txt",
        "MSS": "MSS.txt",
        "HORST": "HORST.txt",
        "HORS": "HORS.txt",
    }

    for algoritmo, arquivo in arquivos_logs.items():
        processar_log(algoritmo, arquivo)