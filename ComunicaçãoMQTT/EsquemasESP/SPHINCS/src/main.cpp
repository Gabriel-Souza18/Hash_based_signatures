#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include <sodium.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

// sphincs_sign() aloca ~32 KB de pilha (horst_skeys[HORST_T][HORST_N]).
// A tarefa padrão do Arduino tem apenas 8 KB, então a assinatura roda em
// uma tarefa dedicada com pilha maior para evitar stack overflow.
#define SPHINCS_STACK_ASSINATURA 49152

extern "C" {
#include "sphincs.h"
#include "sha256.h"
}

// A chave pública é transportada em conjunto com a semente secreta global
// (SK_seed), pois a verificação do SPHINCS exige ambos os valores.
#define SPHINCS_PKEY_SIZE       ((size_t)sizeof(SphincsPublicKey))
#define SPHINCS_SIGNATURE_SIZE  ((size_t)sizeof(SphincsSignature))
#define SPHINCS_BUNDLE_SIZE     (SPHINCS_PKEY_SIZE + SPHINCS_N)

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
const char *TOPICO_ENVIAR = "sphincs/esp_to_pc";
const char *MENSAGEM_PADRAO = "Mensagem assinada pelo ESP32 (SPHINCS)";

WiFiClient espClient;
PubSubClient client(espClient);
static SemaphoreHandle_t semAssinaturaConcluida = NULL;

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
    Serial.println("========== SPHINCS: INICIO ==========");
    Serial.printf("[SPHINCS] N=%d, D=%d, H=%d, chave publica=%u bytes, assinatura=%u bytes.\n",
                  SPHINCS_N, SPHINCS_D, SPHINCS_H,
                  (unsigned int)SPHINCS_PKEY_SIZE, (unsigned int)SPHINCS_SIGNATURE_SIZE);
    uint32_t heap_antes = ESP.getFreeHeap();
    Serial.printf("[SPHINCS] Heap inicial: %u bytes.\n", heap_antes);

    SphincsPublicKey pk;
    SphincsSecretKey sk;
    SphincsSignature *sig = (SphincsSignature *)malloc(sizeof(SphincsSignature));
    uint8_t *bundle = (uint8_t *)malloc(SPHINCS_BUNDLE_SIZE);
    uint8_t *pacote = NULL;
    size_t pacote_size = 0;
    uint32_t inicio_keygen = 0, tempo_keygen = 0;
    uint32_t inicio_sign = 0, tempo_sign = 0;
    unsigned long long hashes_keygen = 0, hashes_sign = 0;
    char metricas[384];
    uint32_t uso_ram = 0;
    bool enviado = false;
    if (!sig || !bundle) {
        Serial.println("[SPHINCS][ERRO] Falha ao alocar assinatura ou bundle.");
        free(bundle);
        free(sig);
        digitalWrite(LED_VERMELHO, HIGH); delay(500); digitalWrite(LED_VERMELHO, LOW);
        return false;
    }

    sha256_reset_counter();
    // SPHINCS gera sementes e raiz numa única chamada: etapa única.
    pulsarFase(FASE_GERACAO);  // pulso fora da medição
    inicio_keygen = micros();
    sphincs_keygen(&pk, &sk);
    tempo_keygen = micros() - inicio_keygen;
    hashes_keygen = sha256_get_counter();
    Serial.printf("[SPHINCS] Chaves geradas em %u us; hashes=%llu.\n",
                  tempo_keygen, hashes_keygen);

    // Bundle transportado como "chave pública": [pk (64B)] || [SK_seed (32B)]
    memcpy(bundle, &pk, SPHINCS_PKEY_SIZE);
    memcpy(bundle + SPHINCS_PKEY_SIZE, sk.SK_seed, SPHINCS_N);

    sha256_reset_counter();
    pulsarFase(FASE_ASSINATURA);  // pulso fora da medição
    inicio_sign = micros();
    sphincs_sign(sig, (const unsigned char *)MENSAGEM_PADRAO,
                 strlen(MENSAGEM_PADRAO), &sk);
    tempo_sign = micros() - inicio_sign;
    hashes_sign = sha256_get_counter();
    Serial.printf("[SPHINCS] Assinatura gerada em %u us; hashes=%llu.\n",
                  tempo_sign, hashes_sign);

    pacote = empacotar(MENSAGEM_PADRAO, bundle, SPHINCS_BUNDLE_SIZE,
                       (const uint8_t *)sig, SPHINCS_SIGNATURE_SIZE, &pacote_size);
    if (!pacote) {
        Serial.println("[SPHINCS][ERRO] Falha ao alocar pacote MQTT.");
        free(bundle);
        free(sig);
        digitalWrite(LED_VERMELHO, HIGH); delay(500); digitalWrite(LED_VERMELHO, LOW);
        return false;
    }
    Serial.printf("[SPHINCS] Pacote pronto: %u bytes.\n", (unsigned int)pacote_size);
    uso_ram = heap_antes > ESP.getFreeHeap() ? heap_antes - ESP.getFreeHeap() : 0;

    snprintf(metricas, sizeof(metricas),
             "{\"dispositivo\":\"ESP32\",\"algoritmo\":\"SPHINCS\",\"operacao\":\"assinatura\","
             "\"tempo_keygen_us\":%u,\"tempo_assinatura_us\":%u,"
             "\"numero_hashes\":%llu,\"tamanho_pkey_bytes\":%u,"
             "\"tamanho_assinatura_bytes\":%u,\"uso_ram_bytes\":%u}",
             tempo_keygen, tempo_sign, hashes_keygen + hashes_sign,
             (unsigned int)SPHINCS_BUNDLE_SIZE, (unsigned int)SPHINCS_SIGNATURE_SIZE,
             (unsigned int)uso_ram);
    if (!client.publish("estat/esp", metricas)) {
        Serial.println("[SPHINCS][ERRO] Falha ao publicar metricas.");
        free(pacote);
        free(bundle);
        free(sig);
        digitalWrite(LED_VERMELHO, HIGH); delay(500); digitalWrite(LED_VERMELHO, LOW);
        return false;
    }
    Serial.println("[SPHINCS] Metricas publicadas em estat/esp.");
    pulsarFase(FASE_TRANSMISSAO);
    enviado = client.publish(TOPICO_ENVIAR, pacote, (unsigned int)pacote_size);
    Serial.printf("[SPHINCS] Publicacao do pacote: %s.\n", enviado ? "SUCESSO" : "FALHA");

    if (enviado) {
        digitalWrite(LED_VERDE, HIGH); delay(500); digitalWrite(LED_VERDE, LOW);
    } else {
        digitalWrite(LED_VERMELHO, HIGH); delay(500); digitalWrite(LED_VERMELHO, LOW);
    }
    free(pacote);
    free(bundle);
    free(sig);
    Serial.printf("[SPHINCS] Heap final: %u bytes.\n", ESP.getFreeHeap());
    Serial.println("=========== SPHINCS: FIM ===========");
    return enviado;
}

static void tarefaAssinatura(void *parametro) {
    (void)parametro;
    gerarEEnviar();
    xSemaphoreGive(semAssinaturaConcluida);
    vTaskDelete(NULL);
}

// Executa a assinatura em tarefa própria (pilha grande) e bloqueia a tarefa
// principal até o término, evitando uso concorrente do cliente MQTT.
static void executarAssinaturaComPilhaGrande() {
    if (semAssinaturaConcluida == NULL) return;
    BaseType_t ok = xTaskCreatePinnedToCore(tarefaAssinatura, "sphincs_sign",
                                            SPHINCS_STACK_ASSINATURA, NULL, 1,
                                            NULL, ARDUINO_RUNNING_CORE);
    if (ok != pdPASS) {
        Serial.println("[SPHINCS][ERRO] Falha ao criar tarefa de assinatura.");
        return;
    }
    xSemaphoreTake(semAssinaturaConcluida, portMAX_DELAY);
}

static void reconectar() {
    while (!client.connected()) {
        Serial.printf("[MQTT] Conectando ao broker %s:%d...\n", broker, porta);
        if (client.connect("ESP32_SPHINCS_Transmitter")) {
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
    Serial.println("===== Inicializando publisher SPHINCS =====");
    pinMode(BOTAO_PIN, INPUT);
    pinMode(LED_VERDE, OUTPUT);
    pinMode(LED_VERMELHO, OUTPUT);
    pinMode(SINAL_INA, OUTPUT);
    digitalWrite(SINAL_INA, LOW);
    pinMode(SINAL_FASE_INA, OUTPUT);
    digitalWrite(SINAL_FASE_INA, LOW);

    if (sodium_init() < 0) {
        Serial.println("[SPHINCS][ERRO] Falha ao inicializar libsodium.");
    }

    WiFi.begin(ssid, password);
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("\nWiFi conectado!");

    client.setServer(broker, porta);
    client.setBufferSize(41000); // Suporta o pacote SPHINCS (~37KB)

    semAssinaturaConcluida = xSemaphoreCreateBinary();
    if (semAssinaturaConcluida == NULL) {
        Serial.println("[SPHINCS][ERRO] Falha ao criar semaforo de assinatura.");
    }
}

void loop() {
    if (!client.connected()) {
        reconectar();
    }
    client.loop();

    if (botaoPressionado()) {
        Serial.println("[SPHINCS] Botao pressionado; iniciando gravacao INA.");
        digitalWrite(SINAL_INA, HIGH);
        Serial.println("LEITOR_CORRENTE=INICIANDO");
        aguardarComMqtt(INA_SETTLE_MS);

        executarAssinaturaComPilhaGrande();

        aguardarComMqtt(INA_SETTLE_MS);
        digitalWrite(SINAL_INA, LOW);
        Serial.println("LEITOR_CORRENTE=FINALIZADO");

        while (botaoPressionado()) { client.loop(); delay(10); }
    }
}
