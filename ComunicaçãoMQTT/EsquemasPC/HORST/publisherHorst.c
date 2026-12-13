#include "keys.h"
#include "../../../SHA256/sha256.h"
#include "../../Utils/IO.h"

#include <mosquitto.h>
#include <sodium.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BROKER_ADDRESS "localhost"
#define BROKER_PORT 1883
#define TOPIC_PC_TO_ESP "horst"
#define TOPIC_ESP_TO_PC "horst/esp_to_pc"
#define HORST_PKEY_SIZE ((size_t)sizeof(PublicKey))
#define HORST_SIGNATURE_SIZE ((size_t)sizeof(Assinatura))

static void publicarMetricas(struct mosquitto *mosq, uint32_t tempo_us,
                             unsigned long long hashes, int resultado) {
    char json[384];
    snprintf(json, sizeof(json),
             "{\"dispositivo\":\"PC\",\"algoritmo\":\"HORST\",\"operacao\":\"verificacao\","
             "\"tempo_verificacao_us\":%u,\"numero_hashes\":%llu,"
             "\"tamanho_pkey_bytes\":%u,\"tamanho_assinatura_bytes\":%u,"
             "\"resultado\":%d}",
             tempo_us, hashes, (unsigned int)HORST_PKEY_SIZE,
             (unsigned int)HORST_SIGNATURE_SIZE, resultado);
    int rc = mosquitto_publish(mosq, NULL, "estat/pc", (int)strlen(json), json, 1, false);
    if (rc != MOSQ_ERR_SUCCESS)
        fprintf(stderr, "[HORST] Erro ao publicar metricas: %s\n", mosquitto_strerror(rc));
}

static void on_message(struct mosquitto *mosq, void *userdata,
                       const struct mosquitto_message *message) {
    (void)userdata;

    if (strcmp(message->topic, TOPIC_ESP_TO_PC) != 0) return;

    printf("\n======================================================\n");
    printf("[MQTT] Pacote recebido em [%s] (%d bytes)\n",
           message->topic, message->payloadlen);
    printf("======================================================\n");

    char *mensagem = NULL;
    uint8_t *pkey = NULL, *sig_bytes = NULL;
    size_t tamanho_pkey = 0, tamanho_sig = 0;

    bool pacote_valido = desempacotarDados(
        (const uint8_t *)message->payload, (size_t)message->payloadlen,
        &mensagem, &pkey, &tamanho_pkey, &sig_bytes, &tamanho_sig);

    if (!pacote_valido || !mensagem || !pkey || !sig_bytes ||
        tamanho_pkey != HORST_PKEY_SIZE || tamanho_sig != HORST_SIGNATURE_SIZE) {
        fprintf(stderr, "[HORST] Pacote invalido: pkey=%zu (esperado=%zu), assinatura=%zu (esperado=%zu).\n",
                tamanho_pkey, HORST_PKEY_SIZE, tamanho_sig, HORST_SIGNATURE_SIZE);
        free(mensagem); free(pkey); free(sig_bytes);
        return;
    }

    PublicKey pk;
    Assinatura assinatura;
    memcpy(&pk, pkey, HORST_PKEY_SIZE);
    memcpy(&assinatura, sig_bytes, HORST_SIGNATURE_SIZE);

    printf("[HORST] Mensagem: \"%s\"\n", mensagem);

    sha256_reset_counter();
    clock_t inicio = clock();
    int valida = verificarAssinatura(mensagem, (int)strlen(mensagem),
                                     &assinatura, &pk);
    clock_t fim = clock();

    uint32_t tempo_us = (uint32_t)(((double)(fim - inicio) / CLOCKS_PER_SEC) * 1000000.0);
    unsigned long long hashes = sha256_get_counter();

    printf("[HORST] Resultado: %s | tempo: %u us | hashes: %llu\n",
           valida ? ">>> ASSINATURA VALIDA! <<<" : ">>> ASSINATURA INVALIDA! <<<",
           tempo_us, hashes);

    publicarMetricas(mosq, tempo_us, hashes, valida ? 1 : 0);

    free(mensagem); free(pkey); free(sig_bytes);
}


static int executarTransmissor(struct mosquitto *mosq) {
    Keys *keys = (Keys *)malloc(sizeof(Keys));
    Assinatura *assinatura = (Assinatura *)malloc(sizeof(Assinatura));
    if (!keys || !assinatura) {
        fprintf(stderr, "[HORST] Falha ao alocar chaves ou assinatura.\n");
        free(keys); free(assinatura);
        return 1;
    }

    sha256_reset_counter();
    clock_t inicio_keygen = clock();
    gerarKeys(keys);
    clock_t fim_keygen = clock();
    uint32_t tempo_keygen_us = (uint32_t)(((double)(fim_keygen - inicio_keygen) / CLOCKS_PER_SEC) * 1000000.0);
    unsigned long long hashes_keygen = sha256_get_counter();

    printf("[HORST] Chaves geradas. Digite as mensagens para assinar (Ctrl+D para sair):\n");
    for (;;) {
        char *mensagem = lerMensagemStream(stdin);
        if (!mensagem) break;
        if (strlen(mensagem) == 0) { free(mensagem); continue; }

        sha256_reset_counter();
        clock_t inicio_sign = clock();
        assinarMensagem(mensagem, (int)strlen(mensagem), assinatura, keys->SKeys);
        clock_t fim_sign = clock();
        uint32_t tempo_sign_us = (uint32_t)(((double)(fim_sign - inicio_sign) / CLOCKS_PER_SEC) * 1000000.0);
        unsigned long long hashes_sign = sha256_get_counter();

        size_t pacote_size = 0;
        uint8_t *pacote = empacotarDados(
            mensagem, (const uint8_t *)&keys->PKey, sizeof(PublicKey),
            (const uint8_t *)assinatura, sizeof(Assinatura), &pacote_size);
        if (!pacote) {
            fprintf(stderr, "[HORST] Falha ao empacotar assinatura.\n");
            free(mensagem);
            continue;
        }

        int rc = mosquitto_publish(mosq, NULL, TOPIC_PC_TO_ESP,
                                   (int)pacote_size, pacote, 1, false);
        if (rc != MOSQ_ERR_SUCCESS)
            fprintf(stderr, "[HORST] Falha ao publicar pacote: %s\n", mosquitto_strerror(rc));
        else
            printf("[HORST] Pacote publicado em %s (%zu bytes).\n", TOPIC_PC_TO_ESP, pacote_size);
        free(pacote);

        char metricas_json[384];
        snprintf(metricas_json, sizeof(metricas_json),
                 "{\"dispositivo\":\"PC\",\"algoritmo\":\"HORST\",\"operacao\":\"assinatura\","
                 "\"tempo_keygen_us\":%u,\"tempo_assinatura_us\":%u,"
                 "\"numero_hashes\":%llu,\"tamanho_pkey_bytes\":%u,"
                 "\"tamanho_assinatura_bytes\":%u}",
                 tempo_keygen_us, tempo_sign_us, hashes_keygen + hashes_sign,
                 (unsigned int)sizeof(PublicKey), (unsigned int)sizeof(Assinatura));
        if (mosquitto_publish(mosq, NULL, "estat/pc", (int)strlen(metricas_json),
                              metricas_json, 1, false) != MOSQ_ERR_SUCCESS)
            fprintf(stderr, "[HORST] Erro ao publicar metricas em estat/pc.\n");
        mosquitto_loop(mosq, 200, 1);  // Garante o envio antes de encerrar

        free(mensagem);
    }

    free(keys);
    free(assinatura);
    return 0;
}

static int executarReceptor(struct mosquitto *mosq) {
    int rc = mosquitto_subscribe(mosq, NULL, TOPIC_ESP_TO_PC, 1);
    if (rc != MOSQ_ERR_SUCCESS) {
        fprintf(stderr, "[HORST] Falha ao assinar %s: %s\n",
                TOPIC_ESP_TO_PC, mosquitto_strerror(rc));
        return rc;
    }
    printf("[HORST] Inscrito em '%s'. Aguardando pacotes da ESP32...\n", TOPIC_ESP_TO_PC);
    fflush(stdout);
    return mosquitto_loop_forever(mosq, -1, 1);
}

int main(int argc, char **argv) {
    bool receptor = !(argc > 1 && (!strcmp(argv[1], "--send") ||
                                   !strcmp(argv[1], "-s") || !strcmp(argv[1], "send")));

    if (sodium_init() < 0) {
        fprintf(stderr, "[HORST] Falha ao inicializar libsodium.\n");
        return 1;
    }

    mosquitto_lib_init();
    struct mosquitto *mosq = mosquitto_new(
        receptor ? "C_Receiver_HORST" : "C_Publisher_HORST", true, NULL);
    if (!mosq) {
        fprintf(stderr, "[HORST] Falha ao criar cliente MQTT.\n");
        mosquitto_lib_cleanup();
        return 1;
    }

    if (receptor) mosquitto_message_callback_set(mosq, on_message);

    int rc = mosquitto_connect(mosq, BROKER_ADDRESS, BROKER_PORT, 60);
    if (rc != MOSQ_ERR_SUCCESS) {
        fprintf(stderr, "[HORST] Falha ao conectar ao broker: %s\n",
                mosquitto_strerror(rc));
        mosquitto_destroy(mosq);
        mosquitto_lib_cleanup();
        return 1;
    }

    printf("[HORST] Conectado ao broker %s:%d (%s).\n", BROKER_ADDRESS, BROKER_PORT,
           receptor ? "receptor" : "transmissor");
    rc = receptor ? executarReceptor(mosq) : executarTransmissor(mosq);

    mosquitto_disconnect(mosq);
    mosquitto_destroy(mosq);
    mosquitto_lib_cleanup();
    return (rc == MOSQ_ERR_SUCCESS || rc == MOSQ_ERR_CONN_LOST) ? 0 : 1;
}
