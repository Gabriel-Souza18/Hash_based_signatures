import paho.mqtt.client as mqtt
import json
import os
from datetime import datetime

# Configurações do Broker MQTT
BROKER = "localhost"
PORT = 1883
TOPICS = [("estat/#", 0), ("ina226/log", 0)]
INA226_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "INA226")
ina226_file = None
ina226_path = None

pc_metrics = None   # Armazenamento temporário para as métricas do PC
esp_metrics = None  # Armazenamento temporário para as métricas da ESP32

def save_json(algo="algoritmo"):
    global pc_metrics, esp_metrics
    
    timestamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    filename = f"{algo}_{timestamp}.json"
    
    # Consolida os dados do PC e da ESP32 em um único JSON
    consolidated = {
        "pc": pc_metrics if pc_metrics else {},
        "esp": esp_metrics if esp_metrics else {}
    }
    
    # Salva o arquivo na mesma pasta do script
    script_dir = os.path.dirname(os.path.abspath(__file__))
    file_path = os.path.join(script_dir, filename)
    
    with open(file_path, "w", encoding="utf-8") as f:
        json.dump(consolidated, f, indent=4)
        
    print(f"\n[LOGGER] JSON salvo com sucesso em: {file_path}")
    print(json.dumps(consolidated, indent=2))
    
    # Reseta os buffers temporários
    pc_metrics = None
    esp_metrics = None

def on_connect(client, userdata, flags, rc):
    if rc == 0:
        print(f"[LOGGER] Conectado ao broker MQTT em '{BROKER}'!")
        client.subscribe(TOPICS)
        print(f"[LOGGER] Escutando tópicos de métricas: {TOPICS}")
    else:
        print(f"[LOGGER] Erro ao conectar ao broker. Código: {rc}")

def on_message(client, userdata, msg):
    global pc_metrics, esp_metrics, ina226_file, ina226_path

    if msg.topic == "ina226/log":
        payload = msg.payload.decode("utf-8", errors="replace")

        if payload.startswith("START|"):
            nome = os.path.basename(payload[6:].strip())
            if not nome or nome in (".", "..") or not nome.endswith(".txt"):
                print(f"[LOGGER] Nome de arquivo INA226 invalido: {nome!r}")
                return

            if ina226_file:
                ina226_file.close()
            os.makedirs(INA226_DIR, exist_ok=True)
            ina226_path = os.path.join(INA226_DIR, nome)
            ina226_file = open(ina226_path, "w", encoding="utf-8")
            print(f"[LOGGER] Recebido START. Salvando INA226 em: {ina226_path}")
            return

        if payload.startswith("DATA|"):
            if ina226_file:
                ina226_file.write(payload[5:] + "\n")
                ina226_file.flush()
            else:
                print("[LOGGER] DATA INA226 recebido sem arquivo aberto.")
            return

        if payload.startswith("END|"):
            if ina226_file:
                ina226_file.flush()
                ina226_file.close()
                print(f"[LOGGER] Arquivo INA226 salvo em: {ina226_path}")
                ina226_file = None
                ina226_path = None
            else:
                print("[LOGGER] END INA226 recebido sem arquivo aberto.")
            return

        print(f"[LOGGER] Mensagem INA226 desconhecida: {payload!r}")
        return
    
    try:
        data = json.loads(msg.payload.decode())
    except json.JSONDecodeError:
        print(f"[LOGGER] Erro ao decodificar JSON no tópico {msg.topic}")
        return
        
    if msg.topic == "estat/pc":
        pc_metrics = data
        print("[LOGGER] Recebidas métricas do PC.")
        # Se as métricas da ESP já chegaram (ESP assina -> PC verifica), consolida e salva
        if esp_metrics:
            algo = esp_metrics.get("algoritmo", data.get("algoritmo", "algoritmo")).lower()
            print("[LOGGER] Ambas as metricas recebidas. Gravando JSON...")
            save_json(algo)
        
    elif msg.topic == "estat/esp":
        esp_metrics = data
        print("[LOGGER] Recebidas métricas da ESP32.")
        # Se as métricas do PC já estavam aguardando (caso clássico PC assina -> ESP verifica)
        if pc_metrics and pc_metrics.get("operacao") in ("assinatura", "verificacao"):
            algo = esp_metrics.get("algoritmo", "algoritmo").lower()
            print("[LOGGER] Gravando JSON...")
            save_json(algo)

def main():
    client = mqtt.Client()
    client.on_connect = on_connect
    client.on_message = on_message
    
    # Permite passar o broker como argumento de linha de comando
    import sys
    broker_address = BROKER
    if len(sys.argv) > 1:
        broker_address = sys.argv[1]
        
    client.connect(broker_address, PORT, 60)
    
    try:
        client.loop_forever()
    except KeyboardInterrupt:
        print("\n[LOGGER] Encerrando...")

if __name__ == "__main__":
    main()
