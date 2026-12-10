#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Botao.h>
#include <DHT.h>
#include "secrets.h"

#define PIN_LED_VERDE    4
#define PIN_LED_VERMELHO 5
#define PIN_BOTAO        12
#define PIN_BUZZER       13
#define PIN_DHT          15
#define TIPO_DHT         DHT22

#define TOPICO_TELEMETRIA "senai134/serverMario/telemetria"
#define TOPICO_COMANDO    "senai134/serverMario/comando"
#define TOPICO_RESPOSTA   "senai134/serverMario/resposta"
#define CLIENT_ID_MQTT    "ESP32_SalaServidores"

LiquidCrystal_I2C lcd(0x27, 20, 4);
Botao btnSilenciar(PIN_BOTAO);
DHT dht(PIN_DHT, TIPO_DHT);

WiFiClientSecure net;
PubSubClient client(net);

const float TEMP_MIN       = 16.0;
const float TEMP_MAX       = 27.0;
const float TEMP_EXT_AMENA = 25.0;
const float UMID_MIN       = 30.0;
const float UMID_MAX       = 70.0;

const bool BUZZER_PASSIVO          = true; // mude para false se usar buzzer ativo
const unsigned long INTERVALO_API  = 60000;
const unsigned long INTERVALO_AWS  = 10000;
const unsigned long INTERVALO_PISCA = 700;
const unsigned long DURACAO_BIPE   = 150;
const unsigned int FREQUENCIA_BIPE = 2000;

float tempExterna = NAN;
bool apiOk = false;
bool emAlerta = false;
bool alertaSilenciado = false;
bool estadoLedVermelho = false;
bool buzzerAtivoSom = false;
bool tomAtivo = false;

unsigned long tempoSilencio = 0;
unsigned long ultimaLeituraDHT = 0;
unsigned long ultimaConsultaAPI = 0;
unsigned long ultimoEnvioAWS = 0;
unsigned long ultimoPiscaLed = 0;
unsigned long tempoFimBipe = 0;
unsigned long ultimaTentativaAWS = 0;

void configurarBuzzer() {
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  tomAtivo = false;
}

void pararAlertaSonoroVisual() {
  estadoLedVermelho = false;
  buzzerAtivoSom = false;
  digitalWrite(PIN_LED_VERMELHO, LOW);

  if (BUZZER_PASSIVO) {
    if (tomAtivo) {
      noTone(PIN_BUZZER);
      tomAtivo = false;
    }
  } else {
    digitalWrite(PIN_BUZZER, LOW);
  }
}

void atualizarAlertaBuzzer(unsigned long agora) {
  if (!emAlerta || alertaSilenciado) {
    pararAlertaSonoroVisual();
    return;
  }

  if (agora - ultimoPiscaLed >= INTERVALO_PISCA) {
    ultimoPiscaLed = agora;
    estadoLedVermelho = !estadoLedVermelho;
    digitalWrite(PIN_LED_VERMELHO, estadoLedVermelho ? HIGH : LOW);

    if (BUZZER_PASSIVO) {
      tone(PIN_BUZZER, FREQUENCIA_BIPE, DURACAO_BIPE);
      tomAtivo = true;
    } else {
      digitalWrite(PIN_BUZZER, HIGH);
    }

    buzzerAtivoSom = true;
    tempoFimBipe = agora + DURACAO_BIPE;
  }

  if (buzzerAtivoSom && agora >= tempoFimBipe) {
    if (!BUZZER_PASSIVO) {
      digitalWrite(PIN_BUZZER, LOW);
    }
    buzzerAtivoSom = false;
    tomAtivo = false;
  }
}

void callbackMQTT(char* topic, byte* payload, unsigned int length) {
  String mensagem;
  for (unsigned int i = 0; i < length; i++) {
    mensagem += (char)payload[i];
  }

  Serial.printf("[AWS Comando] Topico: %s | Payload: %s\r\n", topic, mensagem.c_str());

  JsonDocument doc;
  DeserializationError erro = deserializeJson(doc, mensagem);

  if (!erro && doc["silenciar"].is<bool>()) {
    alertaSilenciado = doc["silenciar"].as<bool>();
    if (alertaSilenciado) {
      tempoSilencio = millis();
      pararAlertaSonoroVisual();
    } else {
      ultimoPiscaLed = millis();
    }
    Serial.printf("Alarme silenciado via MQTT: %s\r\n", alertaSilenciado ? "SIM" : "NAO");

    // Envia confirmacao no topico de resposta
    JsonDocument resp;
    resp["dispositivo"] = THING_NAME;
    resp["silenciado"] = alertaSilenciado;
    resp["status"] = "COMANDO_EXECUTADO";

    char bufferResp[192];
    serializeJson(resp, bufferResp);
    client.publish(TOPICO_RESPOSTA, bufferResp);
    Serial.printf("[AWS Resposta] Enviado para %s: %s\r\n", TOPICO_RESPOSTA, bufferResp);
  }
}

void conectarWiFi() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("SALA DE SERVIDORES");
  lcd.setCursor(0, 1);
  lcd.print("Conectando Wi-Fi...");
  lcd.setCursor(0, 2);
  lcd.print(WIFI_SSID);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_SENHA);

  int tentativas = 0;
  while (WiFi.status() != WL_CONNECTED && tentativas < 20) {
    delay(500);
    Serial.print(".");
    tentativas++;
  }

  lcd.setCursor(0, 3);
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\r\nWi-Fi conectado! IP: %s\r\n", WiFi.localIP().toString().c_str());
    lcd.print("Wi-Fi: CONECTADO!  ");
  } else {
    Serial.println("\r\nFalha no Wi-Fi. Operando em modo local.\r\n");
    lcd.print("Wi-Fi: FALHA (Local)");
  }
  delay(1500);
  lcd.clear();
}

void conectarAWS() {
  if (WiFi.status() != WL_CONNECTED) return;

  net.setCACert(AWS_CERT_CA);
  net.setCertificate(AWS_CERT_CRT);
  net.setPrivateKey(AWS_CERT_PRIVATE);

  client.setServer(AWS_IOT_ENDPOINT, 8883);
  client.setCallback(callbackMQTT);
  client.setBufferSize(512);

  Serial.print("Conectando AWS IoT Core...");
  if (client.connect(CLIENT_ID_MQTT)) {
    Serial.println(" CONECTADO!");
    if (client.subscribe(TOPICO_COMANDO)) {
      Serial.printf("Assinado no topico: %s\r\n", TOPICO_COMANDO);
    } else {
      Serial.println("Falha ao assinar topico de comando!");
    }
  } else {
    Serial.printf(" Falha (rc=%d)\r\n", client.state());
  }
}

void consultarOpenMeteo() {
  if (WiFi.status() != WL_CONNECTED) {
    apiOk = false;
    return;
  }

  HTTPClient http;
  String url = "http://api.open-meteo.com/v1/forecast?latitude=" + String(LATITUDE) +
               "&longitude=" + String(LONGITUDE) + "&current=temperature_2m";

  http.begin(url);
  http.setTimeout(5000);
  int httpCode = http.GET();

  if (httpCode == 200) {
    String payload = http.getString();
    JsonDocument doc;
    DeserializationError erro = deserializeJson(doc, payload);

    if (!erro) {
      tempExterna = doc["current"]["temperature_2m"].as<float>();
      apiOk = true;
      Serial.printf("[API Open-Meteo] Temp Externa: %.1f C\r\n", tempExterna);
    } else {
      apiOk = false;
      Serial.printf("[API] Erro ao ler JSON: %s\r\n", erro.c_str());
    }
  } else {
    apiOk = false;
    Serial.printf("[API] Erro HTTP: %d\r\n", httpCode);
  }

  http.end();
}

void publicarTelemetriaAWS(float tempInt, float umidade, bool falhaAC, String statusTexto) {
  if (!client.connected()) return;

  JsonDocument doc;
  doc["dispositivo"] = THING_NAME;
  doc["temp_interna"] = serialized(String(tempInt, 1));
  doc["umidade"] = serialized(String(umidade, 1));
  if (apiOk) {
    doc["temp_externa"] = serialized(String(tempExterna, 1));
  } else {
    doc["temp_externa"] = nullptr;
  }
  doc["alerta_ativo"] = emAlerta;
  doc["falha_ac"] = falhaAC;
  doc["silenciado"] = alertaSilenciado;
  doc["status"] = statusTexto;

  char buffer[384];
  serializeJson(doc, buffer);

  if (client.publish(TOPICO_TELEMETRIA, buffer)) {
    Serial.printf("[AWS MQTT] Enviado para %s: %s\r\n", TOPICO_TELEMETRIA, buffer);
  } else {
    Serial.println("[AWS MQTT] Falha ao publicar mensagem.");
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_VERMELHO, OUTPUT);
  digitalWrite(PIN_LED_VERMELHO, LOW);

  configurarBuzzer();

  btnSilenciar.iniciar();
  dht.begin();

  lcd.init();
  lcd.backlight();

  conectarWiFi();

  if (WiFi.status() == WL_CONNECTED) {
    consultarOpenMeteo();
    ultimaConsultaAPI = millis();
    conectarAWS();
  }
}

void loop() {
  unsigned long agora = millis();

  if (WiFi.status() == WL_CONNECTED) {
    if (!client.connected()) {
      if (agora - ultimaTentativaAWS >= 5000) {
        ultimaTentativaAWS = agora;
        conectarAWS();
      }
    } else {
      client.loop();
    }
  }

  btnSilenciar.atualizar();
  if (btnSilenciar.pressionou()) {
    alertaSilenciado = !alertaSilenciado;
    tempoSilencio = agora;
    if (alertaSilenciado) {
      pararAlertaSonoroVisual();
    }
    Serial.printf("Botao acionado! Silenciado: %s\r\n", alertaSilenciado ? "SIM" : "NAO");
  }

  if (alertaSilenciado && (agora - tempoSilencio > 30000)) {
    alertaSilenciado = false;
    ultimoPiscaLed = agora;
  }

  atualizarAlertaBuzzer(agora);

  if (agora - ultimaConsultaAPI >= INTERVALO_API) {
    ultimaConsultaAPI = agora;
    consultarOpenMeteo();
  }

  if (agora - ultimaLeituraDHT >= 2000) {
    ultimaLeituraDHT = agora;

    bool wifiConectado = (WiFi.status() == WL_CONNECTED);
    digitalWrite(PIN_LED_VERDE, wifiConectado ? HIGH : LOW);

    float umidade = dht.readHumidity();
    float tempInt = dht.readTemperature();

    if (isnan(umidade) || isnan(tempInt)) {
      emAlerta = false;
      pararAlertaSonoroVisual();
      Serial.println("ERRO: Falha na leitura do sensor DHT22!\r\n");
      lcd.setCursor(0, 0);
      lcd.print("ERRO NO SENSOR DHT!");
      lcd.setCursor(0, 1);
      lcd.print("Verifique conexao  ");
      lcd.setCursor(0, 2);
      lcd.print("Pino DATA: GPIO 15 ");
      lcd.setCursor(0, 3);
      lcd.print("Status: FALHA HW   ");
      return;
    }

    bool alertaQuente = (tempInt > TEMP_MAX);
    bool alertaFrio   = (tempInt < TEMP_MIN);
    bool alertaTemp   = (alertaQuente || alertaFrio);
    bool alertaUmid   = (umidade < UMID_MIN || umidade > UMID_MAX);
    bool falhaAC      = (alertaQuente && apiOk && tempExterna < TEMP_EXT_AMENA);
    emAlerta          = (alertaTemp || alertaUmid);

    String statusTexto = "NORMAL";
    if (emAlerta) {
      if (alertaSilenciado) statusTexto = "SILENCIADO";
      else if (falhaAC) statusTexto = "FALHA_AC";
      else if (alertaTemp && alertaUmid) statusTexto = "TEMP_E_UMID";
      else if (alertaQuente) statusTexto = "TEMP_ALTA";
      else if (alertaFrio) statusTexto = "FRIO_EXCESSIVO";
      else statusTexto = "UMIDADE_FORA";
    }

    lcd.setCursor(0, 0);
    if (wifiConectado && client.connected()) {
      lcd.print("SERVIDORES [AWS:OK] ");
    } else if (wifiConectado) {
      lcd.print("SERVIDORES [WIFI:OK]");
    } else {
      lcd.print("SERVIDORES [OFFLINE]");
    }

    lcd.setCursor(0, 1);
    if (apiOk) {
      lcd.printf("In:%.1fC  Ext:%.1fC ", tempInt, tempExterna);
    } else {
      lcd.printf("In:%.1fC  Ext:--.-C ", tempInt);
    }

    lcd.setCursor(0, 2);
    lcd.printf("Umidade: %.0f %%      ", umidade);

    lcd.setCursor(0, 3);
    if (emAlerta) {
      if (alertaSilenciado) {
        lcd.print("ALERTA SILENCIADO  ");
      } else if (falhaAC) {
        lcd.print("ALERTA: FALHA NO AC");
      } else if (alertaTemp && alertaUmid) {
        lcd.print("ALERTA: TEMP E UMID");
      } else if (alertaQuente) {
        lcd.print("ALERTA: TEMP ALTA! ");
      } else if (alertaFrio) {
        lcd.print("ALERTA: FRIO DEMAIS");
      } else {
        lcd.print("ALERTA: UMIDADE!   ");
      }
    } else {
      lcd.print("Clima: Normal      ");
    }

    Serial.printf("In: %.1f C | Ext: %.1f C | Umid: %.0f %% | Falha: %s\r\n",
                  tempInt, apiOk ? tempExterna : -99.0, umidade, falhaAC ? "SIM" : "NAO");

    if (wifiConectado && (agora - ultimoEnvioAWS >= INTERVALO_AWS)) {
      ultimoEnvioAWS = agora;
      publicarTelemetriaAWS(tempInt, umidade, falhaAC, statusTexto);
    }
  }
}