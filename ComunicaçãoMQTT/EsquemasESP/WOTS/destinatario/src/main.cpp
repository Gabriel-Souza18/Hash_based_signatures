#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"

// Configuração da Rede e Broker (mesmos valores do remetente WOTS+)
const char* ssid = "Gabriel";
const char* password = "@tamara12";
const char* broker = "192.168.3.105"; // IP do PC rodando o broker Mosquitto
const int porta = 1883;

// Pinos de hardware
const int LED_VERDE    = 14;
const int LED_VERMELHO = 12;
const int SINAL_INA = 27;
const unsigned long INA_SETTLE_MS = 5000;

// Tópico pelo qual o PC (remetente) envia o pacote assinado para a ESP32 verificar
const char* TOPICO_RECEBER = "wots";

WiFiClient espClient;
PubSubClient client(espClient);

extern "C" {
#include "keys.h"
#include "sha256.h"
}

// Desempacota o pacote no formato padrão:
// [4B tam_msg][msg][4B tam_pk][pk][4B tam_sig][sig]
static bool desempacotar(const uint8_t* dados, size_t tamanho,
                         char** msg_out, uint8_t** pk_out, size_t* tam_pk,
                         uint8_t** sig_out, size_t* tam_sig) {
    if (dados == NULL || tamanho < 12) return false;

    const uint8_t* p = dados;
    uint32_t tam_msg;
    memcpy(&tam_msg, p, 4); p += 4;
    if (tamanho < 12ULL + tam_msg) return false;

    char* msg = (char*)malloc((size_t)tam_msg + 1);
    if (msg == NULL) return false;
    memcpy(msg, p, tam_msg);
    msg[tam_msg] = '\0';
    p += tam_msg;

    uint32_t tpk;
    memcpy(&tpk, p, 4); p += 4;
    if (tamanho < 12ULL + tam_msg + tpk) { free(msg); return false; }

    uint8_t* pk = (uint8_t*)malloc(tpk ? tpk : 1);
    if (pk == NULL) { free(msg); return false; }
    if (tpk > 0) memcpy(pk, p, tpk);
    p += tpk;

    uint32_t tsig;
    memcpy(&tsig, p, 4); p += 4;
    if (tamanho < 12ULL + tam_msg + tpk + tsig) { free(pk); free(msg); return false; }

    uint8_t* sig = (uint8_t*)malloc(tsig ? tsig : 1);
    if (sig == NULL) { free(pk); free(msg); return false; }
    if (tsig > 0) memcpy(sig, p, tsig);

    *msg_out = msg;
    *pk_out = pk;
    *tam_pk = tpk;
    *sig_out = sig;
    *tam_sig = tsig;
    return true;
}

// Callback do MQTT: recebe pacote assinado, desempacota, verifica e publica métricas
void callback(char* topico, byte* payload, unsigned int length) {
    Serial.println("\n========================================");
    Serial.print("[WOTS+] Pacote recebido no topico [");
    Serial.print(topico);
    Serial.print("] com ");
    Serial.print(length);
    Serial.println(" bytes.");
    Serial.println("========================================");

    char* msg = NULL;
    uint8_t* pk_bytes = NULL;
    size_t tam_pk = 0;
    uint8_t* sig_bytes = NULL;
    size_t tam_sig = 0;

    if (!desempacotar(payload, length, &msg, &pk_bytes, &tam_pk, &sig_bytes, &tam_sig)) {
        Serial.println("[WOTS+][ERRO] Falha ao desempacotar o pacote binario.");
        digitalWrite(LED_VERMELHO, HIGH); delay(500); digitalWrite(LED_VERMELHO, LOW);
        return;
    }

    const size_t TAM_PKEY_BUNDLE = 2 * WOTS_N + sizeof(PublicKeys);

    Serial.printf("[WOTS+] Mensagem recebida: \"%s\"\n", msg ? msg : "(vazia)");
    Serial.printf("[WOTS+] Tamanho pkey_bundle: %u bytes (esperado: %u)\n",
                  (unsigned)tam_pk, (unsigned)TAM_PKEY_BUNDLE);
    Serial.printf("[WOTS+] Tamanho assinatura: %u bytes (esperado: %u)\n",
                  (unsigned)tam_sig, (unsigned)sizeof(Assinatura));

    if (tam_pk != TAM_PKEY_BUNDLE || tam_sig != sizeof(Assinatura) || msg == NULL) {
        Serial.println("[WOTS+][ERRO] Tamanho de chave publica ou assinatura invalido.");
        free(sig_bytes); free(pk_bytes); free(msg);
        digitalWrite(LED_VERMELHO, HIGH); delay(500); digitalWrite(LED_VERMELHO, LOW);
        return;
    }

    // 1. Extrai as seeds (PK_seed + SK_seed) e a chave pública WOTS+ do bundle
    //    Formato do bundle: [PK_seed 32B][SK_seed 32B][PublicKeys]
    memcpy(PK_seed, pk_bytes, WOTS_N);
    memcpy(SK_seed, pk_bytes + WOTS_N, WOTS_N);
    PublicKeys* pKeys = (PublicKeys*)(pk_bytes + 2 * WOTS_N);
    Assinatura* assinatura = (Assinatura*)sig_bytes;

    // 2. Calcula o hash SHA-256 da mensagem
    unsigned char msgHash[WOTS_N];
    sha256_bytes((const uint8_t*)msg, strlen(msg), msgHash);

    // 3. Verifica a assinatura (medindo tempo e hashes)
    digitalWrite(SINAL_INA, HIGH);
    Serial.println("LEITOR_CORRENTE=INICIANDO");
    delay(INA_SETTLE_MS);

    uint32_t heap_antes = ESP.getFreeHeap();
    sha256_reset_counter();
    uint32_t t0 = micros();
    bool valida = verificarMensagem(msgHash, assinatura, pKeys);
    uint32_t t_verif = micros() - t0;
    unsigned long long hashes = sha256_get_counter();
    uint32_t heap_depois = ESP.getFreeHeap();
    uint32_t ram = (heap_antes > heap_depois) ? (heap_antes - heap_depois) : 0;

    Serial.printf("[WOTS+] Resultado da verificacao: %s\n",
                  valida ? ">>> ASSINATURA VALIDA! <<<" : ">>> ASSINATURA INVALIDA! <<<");
    Serial.printf("[WOTS+] Tempo de verificacao: %u us | hashes: %llu | RAM: %u bytes\n",
                  t_verif, hashes, ram);

    // 4. Publica as métricas do verificador ESP32 no tópico "estat/esp"
    char metricas_json[256];
    snprintf(metricas_json, sizeof(metricas_json),
             "{\"dispositivo\":\"ESP32\",\"algoritmo\":\"WOTS\",\"operacao\":\"verificacao\","
             "\"tempo_verificacao_us\":%u,\"numero_hashes\":%llu,"
             "\"tamanho_pkey_bytes\":%u,\"tamanho_assinatura_bytes\":%u,"
             "\"uso_ram_bytes\":%u,\"resultado\":%d}",
             t_verif, hashes, (unsigned)tam_pk, (unsigned)tam_sig, ram, (valida ? 1 : 0));

    if (client.publish("estat/esp", metricas_json)) {
        Serial.print("[WOTS+] Metricas enviadas para 'estat/esp': ");
        Serial.println(metricas_json);
    } else {
        Serial.println("[WOTS+] Falha ao enviar metricas para 'estat/esp'.");
    }

    if (valida) {
        digitalWrite(LED_VERDE, HIGH); delay(500); digitalWrite(LED_VERDE, LOW);
    } else {
        digitalWrite(LED_VERMELHO, HIGH); delay(500); digitalWrite(LED_VERMELHO, LOW);
    }

    delay(INA_SETTLE_MS);
    digitalWrite(SINAL_INA, LOW);
    Serial.println("LEITOR_CORRENTE=FINALIZADO");

    free(sig_bytes);
    free(pk_bytes);
    free(msg);
}

void reconectar() {
    while (!client.connected()) {
        Serial.print("Tentando conectar ao broker MQTT...");
        if (client.connect("ESP32_WOTS_Verifier")) {
            Serial.println(" conectado!");
            if (client.subscribe(TOPICO_RECEBER)) {
                Serial.printf("[WOTS+] Inscrito no topico [%s].\n", TOPICO_RECEBER);
            } else {
                Serial.println("[WOTS+][ERRO] Falha ao assinar o topico.");
            }
        } else {
            Serial.print(" falhou, rc=");
            Serial.print(client.state());
            Serial.println(". Tentando novamente em 5 segundos...");
            delay(5000);
        }
    }
}

void setup() {
    WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0); // Desabilita o detector de Brownout
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n========================================");
    Serial.println("Inicializando destinatario WOTS+ (ESP32)...");
    Serial.println("========================================");
    pinMode(LED_VERDE, OUTPUT);
    pinMode(LED_VERMELHO, OUTPUT);
    pinMode(SINAL_INA, OUTPUT);
    digitalWrite(SINAL_INA, LOW);

    WiFi.begin(ssid, password);
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("\nWiFi conectado!");
    Serial.print("IP da ESP32: ");
    Serial.println(WiFi.localIP());

    client.setServer(broker, porta);
    client.setBufferSize(30000); // Garante buffer suficiente para o pacote WOTS+ (~5KB)
    client.setKeepAlive(60);
    client.setCallback(callback);
}

void loop() {
    if (!client.connected()) {
        reconectar();
    }
    client.loop();
}
