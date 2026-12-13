#include "sphincs.h"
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
#define TOPIC_PC_TO_ESP "sphincs"
#define TOPIC_ESP_TO_PC "sphincs/esp_to_pc"
#define SPHINCS_PKEY_SIZE ((size_t)sizeof(SphincsPublicKey))
#define SPHINCS_BUNDLE_SIZE (SPHINCS_PKEY_SIZE + SPHINCS_N)
#define SPHINCS_SIGNATURE_SIZE ((size_t)sizeof(SphincsSignature))

static void publicarMetricas(struct mosquitto *mosq, const char *operacao,
                             uint32_t tempo_keygen, uint32_t tempo_assinatura,
                             uint32_t tempo_verificacao,
                             unsigned long long hashes, int resultado) {
    char json[420];
    if (strcmp(operacao, "verificacao") == 0) {
        snprintf(json, sizeof(json),
                 "{\"dispositivo\":\"PC\",\"algoritmo\":\"SPHINCS\",\"operacao\":\"verificacao\","
                 "\"tempo_verificacao_us\":%u,\"numero_hashes\":%llu,"
                 "\"tamanho_pkey_bytes\":%u,\"tamanho_assinatura_bytes\":%u,"
                 "\"resultado\":%d}",
                 tempo_verificacao, hashes, (unsigned int)SPHINCS_BUNDLE_SIZE,
                 (unsigned int)SPHINCS_SIGNATURE_SIZE, resultado);
    } else {
        snprintf(json, sizeof(json),
                 "{\"dispositivo\":\"PC\",\"algoritmo\":\"SPHINCS\",\"operacao\":\"assinatura\","
                 "\"tempo_keygen_us\":%u,\"tempo_assinatura_us\":%u,"
                 "\"numero_hashes\":%llu,\"tamanho_pkey_bytes\":%u,"
                 "\"tamanho_assinatura_bytes\":%u}",
                 tempo_keygen, tempo_assinatura, hashes,
                 (unsigned int)SPHINCS_BUNDLE_SIZE,
                 (unsigned int)SPHINCS_SIGNATURE_SIZE);
    }
    int rc = mosquitto_publish(mosq, NULL, "estat/pc", (int)strlen(json), json, 1, false);
    if (rc != MOSQ_ERR_SUCCESS)
        fprintf(stderr, "[SPHINCS] Erro ao publicar metricas: %s\n", mosquitto_strerror(rc));
    mosquitto_loop(mosq, 500, 1);  // Garante o envio antes de encerrar
}

static void on_message(struct mosquitto *mosq, void *userdata,
                       const struct mosquitto_message *message) {
    (void)userdata;
    if (strcmp(message->topic, TOPIC_ESP_TO_PC) != 0) return;

    char *mensagem = NULL;
    uint8_t *pkey = NULL, *sig_bytes = NULL;
    size_t tamanho_pkey = 0, tamanho_sig = 0;

    bool ok = desempacotarDados((const uint8_t *)message->payload,
                                (size_t)message->payloadlen,
                                &mensagem, &pkey, &tamanho_pkey,
                                &sig_bytes, &tamanho_sig);
    if (!ok || !mensagem || !pkey || !sig_bytes ||
        tamanho_pkey != SPHINCS_BUNDLE_SIZE ||
        tamanho_sig != SPHINCS_SIGNATURE_SIZE) {
        fprintf(stderr, "[SPHINCS] Pacote invalido: pkey=%zu (esperado=%zu), sig=%zu (esperado=%zu).\n",
                tamanho_pkey, SPHINCS_BUNDLE_SIZE, tamanho_sig, SPHINCS_SIGNATURE_SIZE);
        free(mensagem); free(pkey); free(sig_bytes);
        return;
    }

    SphincsPublicKey pk;
    memcpy(&pk, pkey, SPHINCS_PKEY_SIZE);
    const unsigned char *sk_seed = pkey + SPHINCS_PKEY_SIZE;
    const SphincsSignature *sig = (const SphincsSignature *)sig_bytes;

    sha256_reset_counter();
    clock_t inicio = clock();
    int valida = sphincs_verify(sig, (const unsigned char *)mensagem,
                                strlen(mensagem), &pk, sk_seed);
    clock_t fim = clock();
    uint32_t tempo_us = (uint32_t)(((double)(fim - inicio) / CLOCKS_PER_SEC) * 1000000.0);
    unsigned long long hashes = sha256_get_counter();

    printf("[SPHINCS] Mensagem: \"%s\" | verificacao: %s | %u us | %llu hashes\n",
           mensagem, valida ? "valida" : "invalida", tempo_us, hashes);
    publicarMetricas(mosq, "verificacao", 0, 0, tempo_us, hashes, valida ? 1 : 0);

    free(mensagem); free(pkey); free(sig_bytes);
}

static int executarReceptor(struct mosquitto *mosq) {
    int rc = mosquitto_subscribe(mosq, NULL, TOPIC_ESP_TO_PC, 1);
    if (rc != MOSQ_ERR_SUCCESS) {
        fprintf(stderr, "[SPHINCS] Falha ao assinar %s: %s\n",
                TOPIC_ESP_TO_PC, mosquitto_strerror(rc));
        return rc;
    }
    printf("[SPHINCS] Inscrito em '%s'. Aguardando pacotes...\n", TOPIC_ESP_TO_PC);
    fflush(stdout);
    return mosquitto_loop_forever(mosq, -1, 1);
}

static int executarTransmissor(struct mosquitto *mosq) {
    SphincsPublicKey pk;
    SphincsSecretKey sk;
    SphincsSignature *sig = (SphincsSignature *)malloc(sizeof(SphincsSignature));
    uint8_t *bundle = (uint8_t *)malloc(SPHINCS_BUNDLE_SIZE);
    if (!sig || !bundle) {
        fprintf(stderr, "[SPHINCS] Falha ao alocar assinatura ou bundle.\n");
        free(sig); free(bundle);
        return 1;
    }

    sha256_reset_counter();
    clock_t inicio_keygen = clock();
    sphincs_keygen(&pk, &sk);
    clock_t fim_keygen = clock();
    uint32_t tempo_keygen_us = (uint32_t)(((double)(fim_keygen - inicio_keygen) / CLOCKS_PER_SEC) * 1000000.0);
    unsigned long long hashes_keygen = sha256_get_counter();

    memcpy(bundle, &pk, SPHINCS_PKEY_SIZE);
    memcpy(bundle + SPHINCS_PKEY_SIZE, sk.SK_seed, SPHINCS_N);

    printf("[SPHINCS] Chaves geradas. Digite as mensagens (Ctrl+D para sair):\n");
    for (;;) {
        char *mensagem = lerMensagemStream(stdin);
        if (!mensagem) break;
        if (strlen(mensagem) == 0) { free(mensagem); continue; }

        sha256_reset_counter();
        clock_t inicio_sign = clock();
        sphincs_sign(sig, (const unsigned char *)mensagem, strlen(mensagem), &sk);
        clock_t fim_sign = clock();
        uint32_t tempo_sign_us = (uint32_t)(((double)(fim_sign - inicio_sign) / CLOCKS_PER_SEC) * 1000000.0);
        unsigned long long hashes_sign = sha256_get_counter();

        size_t pacote_size = 0;
        uint8_t *pacote = empacotarDados(mensagem, bundle, SPHINCS_BUNDLE_SIZE,
                                         (const uint8_t *)sig, SPHINCS_SIGNATURE_SIZE,
                                         &pacote_size);
        if (!pacote) {
            fprintf(stderr, "[SPHINCS] Falha ao empacotar assinatura.\n");
            free(mensagem);
            continue;
        }

        int rc = mosquitto_publish(mosq, NULL, TOPIC_PC_TO_ESP,
                                   (int)pacote_size, pacote, 1, false);
        if (rc != MOSQ_ERR_SUCCESS)
            fprintf(stderr, "[SPHINCS] Falha ao publicar pacote: %s\n", mosquitto_strerror(rc));
        else
            printf("[SPHINCS] Pacote publicado em %s (%zu bytes).\n",
                   TOPIC_PC_TO_ESP, pacote_size);
        free(pacote);

        publicarMetricas(mosq, "assinatura", tempo_keygen_us, tempo_sign_us, 0,
                         hashes_keygen + hashes_sign, 0);
        free(mensagem);
    }

    free(bundle);
    free(sig);
    return 0;
}

int main(int argc, char **argv) {
    bool receptor = !(argc > 1 && (!strcmp(argv[1], "--send") ||
                                   !strcmp(argv[1], "-s") || !strcmp(argv[1], "send")));
    if (sodium_init() < 0) return 1;

    mosquitto_lib_init();
    struct mosquitto *mosq = mosquitto_new(
        receptor ? "C_Receiver_SPHINCS" : "C_Publisher_SPHINCS", true, NULL);
    if (!mosq) {
        mosquitto_lib_cleanup();
        return 1;
    }
    if (receptor) mosquitto_message_callback_set(mosq, on_message);

    int rc = mosquitto_connect(mosq, BROKER_ADDRESS, BROKER_PORT, 60);
    if (rc != MOSQ_ERR_SUCCESS) {
        fprintf(stderr, "[SPHINCS] Falha ao conectar: %s\n", mosquitto_strerror(rc));
        mosquitto_destroy(mosq);
        mosquitto_lib_cleanup();
        return 1;
    }

    printf("[SPHINCS] Conectado ao broker %s:%d (%s).\n", BROKER_ADDRESS, BROKER_PORT,
           receptor ? "receptor" : "transmissor");
    rc = receptor ? executarReceptor(mosq) : executarTransmissor(mosq);

    mosquitto_disconnect(mosq);
    mosquitto_destroy(mosq);
    mosquitto_lib_cleanup();
    return (rc == MOSQ_ERR_SUCCESS || rc == MOSQ_ERR_CONN_LOST) ? 0 : 1;
}
