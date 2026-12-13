#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include <sodium.h>

extern "C" {
#include "keys.h"
#include "horst_tree.h"
#include "sha256.h"
}

#define HORST_PKEY_SIZE      ((size_t)sizeof(PublicKey))
#define HORST_SIGNATURE_SIZE ((size_t)sizeof(Assinatura))

const char *ssid = "Gabriel";
const char *password = "@tamara12";
const char *broker = "192.168.3.105";
const int porta = 1883;
const int BOTAO_PIN = 34;
const int LED_VERDE = 14;
const int LED_VERMELHO = 12;
// Mesmo esquema do BENCH_ESP: GPIO27 em HIGH inicia a gravação no leitor
// INA226 e LOW finaliza. A fiação entre as ESPs permanece a mesma.
const int SINAL_INA = 27;
const unsigned long INA_SETTLE_MS = 5000;

// Sinalização de etapas para o leitor INA226 (GPIO26).
// A largura do pulso codifica a etapa (ID x 50 ms), então o leitor identifica
// a etapa sem depender da ordem dos pulsos.
const int SINAL_FASE_INA = 26;
const unsigned long PULSO_FASE_UNIT_MS = 50;
const uint8_t FASE_GERACAO = 1;
const uint8_t FASE_ASSINATURA = 2;
const uint8_t FASE_VERIFICACAO = 3;
const uint8_t FASE_GERACAO_SK = 4;
const uint8_t FASE_GERACAO_PK = 5;
const uint8_t FASE_GERACAO_FOLHAS = 6;
const uint8_t FASE_GERACAO_ARVORE = 7;
const uint8_t FASE_TRANSMISSAO = 8;

void pulsarFase(uint8_t id) {
    digitalWrite(SINAL_FASE_INA, HIGH);
    delay(PULSO_FASE_UNIT_MS * id);
    digitalWrite(SINAL_FASE_INA, LOW);
    delay(20);  // garante nível baixo entre pulsos consecutivos
}
const char *TOPICO_ENVIAR = "horst/esp_to_pc";
const char *MENSAGEM_PADRAO = "Mensagem assinada pelo ESP32 (HORST)";

WiFiClient espClient;
PubSubClient client(espClient);

static bool botaoPressionado() {
    return digitalRead(BOTAO_PIN) == HIGH;
}

static uint8_t *empacotar(const char *mensagem, const uint8_t *pkey,
                          size_t tamanho_pkey, const uint8_t *assinatura,
                          size_t tamanho_assinatura, size_t *tamanho_pacote) {
    size_t tamanho_msg = strlen(mensagem);
    *tamanho_pacote = 12 + tamanho_msg + tamanho_pkey + tamanho_assinatura;
    uint8_t *pacote = (uint8_t *)malloc(*tamanho_pacote);
    if (!pacote) return NULL;

    uint8_t *p = pacote;
    uint32_t tamanho = (uint32_t)tamanho_msg;
    memcpy(p, &tamanho, 4); p += 4;
    memcpy(p, mensagem, tamanho_msg); p += tamanho_msg;
    tamanho = (uint32_t)tamanho_pkey;
    memcpy(p, &tamanho, 4); p += 4;
    memcpy(p, pkey, tamanho_pkey); p += tamanho_pkey;
    tamanho = (uint32_t)tamanho_assinatura;
    memcpy(p, &tamanho, 4); p += 4;
    memcpy(p, assinatura, tamanho_assinatura);
    return pacote;
}

static bool gerarEEnviar() {
    Serial.println();
    Serial.println("========== HORST: INICIO ==========");
    Serial.printf("[HORST] T=%d, K=%d, H=%d, chave publica=%u bytes, assinatura=%u bytes.\n",
                  HORST_T, HORST_K, HORST_H,
                  (unsigned int)HORST_PKEY_SIZE, (unsigned int)HORST_SIGNATURE_SIZE);
    uint32_t heap_antes = ESP.getFreeHeap();
    Serial.printf("[HORST] Heap inicial: %u bytes.\n", heap_antes);

    Keys *keys = (Keys *)malloc(sizeof(Keys));
    Assinatura *assinatura = (Assinatura *)malloc(sizeof(Assinatura));
    uint8_t *pacote = NULL;
    size_t pacote_size = 0;
    uint32_t inicio_keygen = 0, tempo_keygen = 0;
    uint32_t tempo_keygen_sk = 0, tempo_keygen_pk = 0;
    ArvoreHorst *arvore = NULL;
    uint32_t inicio_sign = 0, tempo_sign = 0;
    unsigned long long hashes_keygen = 0, hashes_sign = 0;
    char metricas[360];
    uint32_t uso_ram = 0;
    bool enviado = false;
    if (!keys || !assinatura) {
        Serial.println("[HORST][ERRO] Falha ao alocar chaves ou assinatura.");
        goto cleanup;
    }

    sha256_reset_counter();
    // SK e PK separados para marcar as duas etapas no log do INA226.
    pulsarFase(FASE_GERACAO_SK);  // pulso fora da medição
    inicio_keygen = micros();
    for (int i = 0; i < HORST_T; i++) {
        randombytes_buf(keys->SKeys[i], KEY_SIZE);
    }
    tempo_keygen_sk = micros() - inicio_keygen;

    pulsarFase(FASE_GERACAO_PK);  // pulso fora da medição
    inicio_keygen = micros();
    arvore = criarArvoreHorst(keys->SKeys);
    if (!arvore) {
        Serial.println("[HORST][ERRO] Falha ao construir a arvore de chaves.");
        goto cleanup;
    }
    obterRaizArvoreHorst(arvore, keys->PKey.root);
    liberarArvoreHorst(arvore);
    tempo_keygen_pk = micros() - inicio_keygen;

    tempo_keygen = tempo_keygen_sk + tempo_keygen_pk;
    hashes_keygen = sha256_get_counter();
    Serial.printf("[HORST] Chaves geradas em %u us; hashes=%llu.\n",
                  tempo_keygen, hashes_keygen);

    sha256_reset_counter();
    pulsarFase(FASE_ASSINATURA);  // pulso fora da medição
    inicio_sign = micros();
    assinarMensagem(MENSAGEM_PADRAO, (int)strlen(MENSAGEM_PADRAO),
                    assinatura, keys->SKeys);
    tempo_sign = micros() - inicio_sign;
    hashes_sign = sha256_get_counter();
    Serial.printf("[HORST] Assinatura gerada em %u us; hashes=%llu.\n",
                  tempo_sign, hashes_sign);

    pacote = empacotar(MENSAGEM_PADRAO, (const uint8_t *)&keys->PKey,
                       HORST_PKEY_SIZE, (const uint8_t *)assinatura,
                       HORST_SIGNATURE_SIZE, &pacote_size);
    if (!pacote) {
        Serial.println("[HORST][ERRO] Falha ao alocar pacote MQTT.");
        goto cleanup;
    }
    Serial.printf("[HORST] Pacote pronto: %u bytes.\n", (unsigned int)pacote_size);
    uso_ram = heap_antes > ESP.getFreeHeap() ? heap_antes - ESP.getFreeHeap() : 0;

    snprintf(metricas, sizeof(metricas),
             "{\"dispositivo\":\"ESP32\",\"algoritmo\":\"HORST\",\"operacao\":\"assinatura\","
             "\"tempo_keygen_us\":%u,\"tempo_geracao_sk_us\":%u,\"tempo_geracao_pk_us\":%u,"
             "\"tempo_assinatura_us\":%u,"
             "\"numero_hashes\":%llu,\"tamanho_pkey_bytes\":%u,"
             "\"tamanho_assinatura_bytes\":%u,\"uso_ram_bytes\":%u}",
             tempo_keygen, tempo_keygen_sk, tempo_keygen_pk, tempo_sign,
             hashes_keygen + hashes_sign,
             (unsigned int)HORST_PKEY_SIZE, (unsigned int)HORST_SIGNATURE_SIZE,
             (unsigned int)uso_ram);
    if (!client.publish("estat/esp", metricas)) {
        Serial.println("[HORST][ERRO] Falha ao publicar metricas.");
        goto cleanup;
    }
    Serial.println("[HORST] Metricas publicadas em estat/esp.");
    pulsarFase(FASE_TRANSMISSAO);
    enviado = client.publish(TOPICO_ENVIAR, pacote, (unsigned int)pacote_size);
    Serial.printf("[HORST] Publicacao do pacote: %s.\n", enviado ? "SUCESSO" : "FALHA");

cleanup:
    if (enviado) {
        digitalWrite(LED_VERDE, HIGH); delay(500); digitalWrite(LED_VERDE, LOW);
    } else {
        digitalWrite(LED_VERMELHO, HIGH); delay(500); digitalWrite(LED_VERMELHO, LOW);
    }
    free(pacote);
    free(assinatura);
    free(keys);
    Serial.printf("[HORST] Heap final: %u bytes.\n", ESP.getFreeHeap());
    Serial.println("=========== HORST: FIM ===========");
    return enviado;
}

static String idClienteMqtt(const char *prefixo) {
    char id[48];
    snprintf(id, sizeof(id), "%s_%012llX", prefixo,
             (unsigned long long)ESP.getEfuseMac());
    return String(id);
}

static void reconectar() {
    while (!client.connected()) {
        // Fecha qualquer socket antigo antes de abrir uma nova conexão.
        client.disconnect();
        espClient.stop();
        delay(50);

        String id = idClienteMqtt("ESP32_HORST_TX");
        Serial.printf("[MQTT] Conectando ao broker %s:%d como %s...\n",
                      broker, porta, id.c_str());
        if (client.connect(id.c_str())) {
            Serial.println("[MQTT] Conectado ao broker.");
        } else {
            Serial.printf("[MQTT] Falha na conexao, rc=%d. Tentando em 5s...\n",
                          client.state());
            delay(5000);
        }
    }
}

// Espera mantendo o MQTT ativo (as esperas do INA são de 5 s cada).
static void aguardarComMqtt(unsigned long duracao_ms) {
    unsigned long inicio = millis();
    while (millis() - inicio < duracao_ms) {
        if (!client.connected()) reconectar();
        client.loop();
        delay(10);
    }
}

void setup() {
    WRITE_PERI_REG(RTC_CNTL_BROWN_OUT_REG, 0); // Desabilita o detector de Brownout
    Serial.begin(115200);
    delay(1000);
    Serial.println("===== Inicializando publisher HORST =====");
    pinMode(BOTAO_PIN, INPUT);
    pinMode(LED_VERDE, OUTPUT);
    pinMode(LED_VERMELHO, OUTPUT);
    pinMode(SINAL_INA, OUTPUT);
    digitalWrite(SINAL_INA, LOW);
    pinMode(SINAL_FASE_INA, OUTPUT);
    digitalWrite(SINAL_FASE_INA, LOW);

    if (sodium_init() < 0) {
        Serial.println("[HORST][ERRO] Falha ao inicializar libsodium.");
    }

    WiFi.begin(ssid, password);
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("\nWiFi conectado!");
    WiFi.setSleep(false); // evita queda do socket durante as esperas do INA

    client.setServer(broker, porta);
    client.setKeepAlive(60);
    if (!client.setBufferSize(20000)) {
        Serial.println("[MQTT][AVISO] Falha ao alocar buffer MQTT de 20 KB.");
    }
}

void loop() {
    if (!client.connected()) {
        reconectar();
    }
    client.loop();

    if (botaoPressionado()) {
        Serial.println("[HORST] Botao pressionado; iniciando gravacao INA.");
        digitalWrite(SINAL_INA, HIGH);
        Serial.println("LEITOR_CORRENTE=INICIANDO");
        aguardarComMqtt(INA_SETTLE_MS);

        gerarEEnviar();

        aguardarComMqtt(INA_SETTLE_MS);
        digitalWrite(SINAL_INA, LOW);
        Serial.println("LEITOR_CORRENTE=FINALIZADO");

        // Evita checar um socket que o broker possa ter fechado: encerra de
        // forma limpa e reconecta no próximo ciclo.
        client.disconnect();
        espClient.stop();
        delay(100);

        while (botaoPressionado()) { delay(10); }
    }
}
