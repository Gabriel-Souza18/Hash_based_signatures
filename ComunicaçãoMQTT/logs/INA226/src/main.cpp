#include <Arduino.h>
#include <LittleFS.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_timer.h>
#include <time.h>

#define INA_ADDR 0x40
#define SHUNT_OHMS 0.1f
#define CURRENT_LSB 0.0001f  // 100 µA por bit
#define SINAL_BENCH_PIN 27
#define SINAL_FASE_BENCH_PIN 26
#define WIFI_TIMEOUT_MS 15000
#define MAX_MARCAS_FASE 16  // 4 pulsos por execucao; folga para reinicios
// A largura do pulso no GPIO26 codifica o ID da etapa: ID x 50 ms.
#define PULSO_FASE_BASE_US 50000
#define MAX_ID_FASE 8

const char *ssid = "Gabriel";
const char *password = "@tamara12";
const char *mqttBroker = "192.168.3.105";
const int mqttPort = 1883;
const char *mqttTopic = "ina226/log";
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
static File arquivoLog;
static bool gravando = false;
static bool sinalAnterior = false;
// Instante de cada pulso, em microssegundos desde o boot, carimbado na ISR.
// Carimbar aqui evita o atraso de ate ~500 ms do delay(500) do loop.
// A largura do pulso codifica a etapa (ID x 50 ms); assim um pulso perdido
// nao desloca as etapas seguintes como acontecia na contagem sequencial.
static volatile int64_t marcasFaseUs[MAX_MARCAS_FASE];
static volatile uint8_t idsFase[MAX_MARCAS_FASE];
static volatile uint8_t qtdMarcasFase = 0;
static volatile int64_t inicioPulsoUs = 0;
static unsigned long ultimoDebounce = 0;
static char caminhoArquivo[64] = "";
static unsigned long ultimaTentativaMqtt = 0;

void writeReg(uint8_t reg, uint16_t val) {
  Wire.beginTransmission(INA_ADDR);
  Wire.write(reg);
  Wire.write(val >> 8);
  Wire.write(val & 0xFF);
  Wire.endTransmission();
}

int16_t readReg(uint8_t reg) {
  Wire.beginTransmission(INA_ADDR);
  Wire.write(reg);
  Wire.endTransmission(false);
  Wire.requestFrom((uint8_t)INA_ADDR, (uint8_t)2);
  return (Wire.read() << 8) | Wire.read();
}

bool obterDataHora(char *nome, size_t tamanho) {
  struct tm dataHora;
  if (!getLocalTime(&dataHora, 1000)) {
    return false;
  }

  strftime(nome, tamanho, "/INA226_%Y-%m-%d_%H-%M-%S.txt", &dataHora);
  return true;
}

void listarArquivos() {
  File raiz = LittleFS.open("/");
  File arquivo = raiz.openNextFile();

  Serial.println("[DEBUG] Arquivos no LittleFS:");
  if (!arquivo) {
    Serial.println("[DEBUG]   (nenhum arquivo)");
  }

  while (arquivo) {
    Serial.printf("[DEBUG]   %s (%u bytes)\n", arquivo.name(),
                  (unsigned int)arquivo.size());
    arquivo = raiz.openNextFile();
  }
}

void conectarMqtt() {
  if (WiFi.status() != WL_CONNECTED || mqttClient.connected() ||
      millis() - ultimaTentativaMqtt < 5000) {
    return;
  }

  ultimaTentativaMqtt = millis();
  String clientId = "INA226-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  Serial.printf("[DEBUG] Conectando ao MQTT %s:%d...\n", mqttBroker, mqttPort);
  if (mqttClient.connect(clientId.c_str())) {
    Serial.println("[DEBUG] MQTT conectado.");
  } else {
    Serial.printf("[DEBUG] MQTT indisponivel; codigo=%d\n",
                  mqttClient.state());
  }
}

bool publicarMqtt(const char *mensagem) {
  conectarMqtt();
  if (!mqttClient.connected()) {
    Serial.println("[DEBUG] Mensagem MQTT nao enviada.");
    return false;
  }

  bool enviado = mqttClient.publish(mqttTopic, mensagem);
  Serial.printf("[DEBUG] MQTT %s: %s\n", enviado ? "enviado" : "falhou",
                mensagem);
  return enviado;
}

void IRAM_ATTR receberSinalFase() {
  int64_t agora = esp_timer_get_time();

  if (digitalRead(SINAL_FASE_BENCH_PIN) == HIGH) {
    inicioPulsoUs = agora;  // borda de subida: guarda o inicio da etapa
    return;
  }

  // Borda de descida: a largura do pulso diz qual etapa comecou.
  int64_t larguraUs = agora - inicioPulsoUs;
  uint8_t id = (uint8_t)((larguraUs + PULSO_FASE_BASE_US / 2) / PULSO_FASE_BASE_US);
  if (id < 1) id = 1;
  if (id > MAX_ID_FASE) id = MAX_ID_FASE;

  uint8_t proxima = qtdMarcasFase;
  if (proxima < MAX_MARCAS_FASE) {
    marcasFaseUs[proxima] = inicioPulsoUs;
    idsFase[proxima] = id;
    qtdMarcasFase = proxima + 1;
  }
}

static const char *nomeEtapa(uint8_t id) {
  switch (id) {
    case 1: return "GERACAO";
    case 2: return "ASSINATURA";
    case 3: return "VERIFICACAO";
    case 4: return "GERACAO_SK";
    case 5: return "GERACAO_PK";
    case 6: return "GERACAO_FOLHAS";
    case 7: return "GERACAO_ARVORE";
    case 8: return "TRANSMISSAO";
    default: return "ETAPA";
  }
}

void registrarMudancaEtapa(const char *etapa, int64_t instanteUs) {
  if (!gravando || !arquivoLog) {
    return;
  }

  // O tempo_ms das amostras vem de millis(); usar a mesma base deixa a marca
  // comparavel com as amostras. O campo extra guarda a resolucao de 1 us.
  uint32_t instanteMs = (uint32_t)(instanteUs / 1000);
  char linha[96];
  snprintf(linha, sizeof(linha), "#ETAPA;%lu;%s;%lld", (unsigned long)instanteMs,
           etapa, (long long)instanteUs);
  arquivoLog.println(linha);
  arquivoLog.flush();

  char mensagem[120];
  snprintf(mensagem, sizeof(mensagem), "DATA|%s", linha);
  publicarMqtt(mensagem);
  Serial.printf("[DEBUG] Mudanca de etapa registrada: %s em %lu ms (%lld us)\n",
                etapa, (unsigned long)instanteMs, (long long)instanteUs);
}

void processarSinaisFase() {
  int64_t instantes[MAX_MARCAS_FASE];
  uint8_t ids[MAX_MARCAS_FASE];
  uint8_t pendentes = 0;

  noInterrupts();
  pendentes = qtdMarcasFase;
  for (uint8_t i = 0; i < pendentes; i++) {
    instantes[i] = marcasFaseUs[i];
    ids[i] = idsFase[i];
  }
  qtdMarcasFase = 0;
  interrupts();

  for (uint8_t i = 0; i < pendentes; i++) {
    registrarMudancaEtapa(nomeEtapa(ids[i]), instantes[i]);
  }
}

void iniciarGravacao() {
  if (!obterDataHora(caminhoArquivo, sizeof(caminhoArquivo))) {
    snprintf(caminhoArquivo, sizeof(caminhoArquivo),
             "/INA226_sem_data_%lu.txt", millis());
    Serial.println("[DEBUG] NTP indisponivel; usando tempo desde a inicializacao.");
  }

  Serial.printf("[DEBUG] Abrindo arquivo: %s\n", caminhoArquivo);
  arquivoLog = LittleFS.open(caminhoArquivo, FILE_WRITE);

  if (!arquivoLog) {
    Serial.printf("[DEBUG] Falha ao abrir %s para escrita.\n", caminhoArquivo);
    Serial.println("Botao aberto - erro ao criar arquivo");
    return;
  }

  gravando = true;
  noInterrupts();
  qtdMarcasFase = 0;
  interrupts();
  inicioPulsoUs = 0;
  arquivoLog.println("tempo_ms;tensao_V;shunt_mV;corrente_mA;potencia_mW");
  arquivoLog.flush();
  char mensagem[100];
  snprintf(mensagem, sizeof(mensagem), "START|%s", caminhoArquivo + 1);
  publicarMqtt(mensagem);
  publicarMqtt("DATA|tempo_ms;tensao_V;shunt_mV;corrente_mA;potencia_mW");
  Serial.printf("[DEBUG] Arquivo aberto com sucesso: %s\n", caminhoArquivo);
  Serial.println("Botao aberto - gravacao iniciada");
}

void finalizarGravacao() {
  if (arquivoLog) {
    Serial.printf("[DEBUG] Salvando e fechando %s (%u bytes)...\n",
                  caminhoArquivo, (unsigned int)arquivoLog.size());
    arquivoLog.flush();
    arquivoLog.close();
  }

  char mensagem[100];
  snprintf(mensagem, sizeof(mensagem), "END|%s", caminhoArquivo + 1);
  publicarMqtt(mensagem);
  gravando = false;
  noInterrupts();
  qtdMarcasFase = 0;
  interrupts();
  inicioPulsoUs = 0;
  Serial.println("Botao fechado - gravacao encerrada");
  listarArquivos();
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n[DEBUG] Iniciando teste INA226...");
  Serial.printf("[DEBUG] Sinal do benchmark: GPIO%d (HIGH inicia, LOW finaliza)\n",
                SINAL_BENCH_PIN);
  pinMode(SINAL_BENCH_PIN, INPUT_PULLDOWN);
  pinMode(SINAL_FASE_BENCH_PIN, INPUT_PULLDOWN);
  attachInterrupt(digitalPinToInterrupt(SINAL_FASE_BENCH_PIN),
                  receberSinalFase, CHANGE);
  Wire.begin(21, 22);

  if (!LittleFS.begin(true)) {
    Serial.println("[DEBUG] ERRO: nao foi possivel montar o LittleFS.");
  } else {
    Serial.println("[DEBUG] LittleFS montado; arquivos ficam na memoria flash do ESP32.");
    listarArquivos();
  }

  Serial.printf("[DEBUG] Conectando ao Wi-Fi: %s\n", ssid);
  WiFi.begin(ssid, password);
  unsigned long inicioWiFi = millis();
  while (WiFi.status() != WL_CONNECTED &&
         millis() - inicioWiFi < WIFI_TIMEOUT_MS) {
    delay(500);
    Serial.printf("[DEBUG] Wi-Fi aguardando... status=%d\n", WiFi.status());
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[DEBUG] Wi-Fi conectado. IP: %s\n",
                  WiFi.localIP().toString().c_str());
    configTime(-3 * 3600, 0, "pool.ntp.org", "time.nist.gov");

    struct tm dataHora;
    if (getLocalTime(&dataHora, 10000)) {
      char textoDataHora[32];
      strftime(textoDataHora, sizeof(textoDataHora),
               "%Y-%m-%d %H:%M:%S", &dataHora);
      Serial.printf("[DEBUG] Horario NTP sincronizado: %s (UTC-3)\n",
                    textoDataHora);
    } else {
      Serial.println("[DEBUG] Nao foi possivel sincronizar o horario NTP.");
    }
    mqttClient.setServer(mqttBroker, mqttPort);
    conectarMqtt();
  } else {
    Serial.println("[DEBUG] Wi-Fi nao conectado; o arquivo usara millis().");
  }

  writeReg(0x00, 0x4527);  // média de 16 amostras, 1.1 ms, modo contínuo
  uint16_t cal = (uint16_t)(0.00512f / (CURRENT_LSB * SHUNT_OHMS));  // 512
  writeReg(0x05, cal);
  Serial.println("[DEBUG] INA226 configurado. Aguardando sinal do benchmark.");
}

void loop() {
  mqttClient.loop();
  conectarMqtt();

  bool sinalAtual = digitalRead(SINAL_BENCH_PIN) == HIGH;
  if (sinalAtual != sinalAnterior && millis() - ultimoDebounce >= 50) {
    ultimoDebounce = millis();
    sinalAnterior = sinalAtual;
    Serial.printf("[DEBUG] Sinal do benchmark: %s\n",
                  sinalAtual ? "HIGH/iniciar gravacao" : "LOW/finalizar gravacao");

    if (sinalAtual && !gravando) {
      iniciarGravacao();
    } else if (!sinalAtual && gravando) {
      finalizarGravacao();
    }
  }

  processarSinaisFase();

  if (!gravando) {
    delay(20);
    return;
  }

  float busV   = (uint16_t)readReg(0x02) * 0.00125f;   // V
  float shuntMv = readReg(0x01) * 0.0025f;             // mV
  float current = readReg(0x04) * CURRENT_LSB * 1000;  // mA
  float power   = readReg(0x03) * CURRENT_LSB * 25 * 1000; // mW

  if (arquivoLog) {
    char linha[100];
    snprintf(linha, sizeof(linha), "%lu;%.3f;%.3f;%.1f;%.1f",
             millis(), busV, shuntMv, current, power);
    arquivoLog.println(linha);
    publicarMqtt(("DATA|" + String(linha)).c_str());
  } else {
    Serial.println("[DEBUG] ERRO: arquivo deixou de estar disponivel.");
    gravando = false;
  }

  delay(500);
}