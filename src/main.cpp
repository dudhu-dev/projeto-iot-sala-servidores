#include <Arduino.h>
#include <WiFi.h>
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
#define PIN_DHT          15
#define TIPO_DHT         DHT22

LiquidCrystal_I2C lcd(0x27, 20, 4);
Botao btnSilenciar(PIN_BOTAO);
DHT dht(PIN_DHT, TIPO_DHT);

const float TEMP_MIN       = 16.0;
const float TEMP_MAX       = 27.0;
const float TEMP_EXT_AMENA = 25.0;
const float UMID_MIN       = 30.0;
const float UMID_MAX       = 70.0;

float tempExterna = NAN;
bool apiOk = false;
bool emAlerta = false;
bool alertaSilenciado = false;
bool estadoLedVermelho = false;

unsigned long tempoSilencio = 0;
unsigned long ultimaLeituraDHT = 0;
unsigned long ultimaConsultaAPI = 0;
unsigned long ultimoPiscaLed = 0;
const unsigned long INTERVALO_API = 60000;
const unsigned long INTERVALO_PISCA = 150;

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

void setup() {
  Serial.begin(115200);

  pinMode(PIN_LED_VERDE, OUTPUT);
  pinMode(PIN_LED_VERMELHO, OUTPUT);

  btnSilenciar.iniciar();
  dht.begin();

  lcd.init();
  lcd.backlight();

  conectarWiFi();

  if (WiFi.status() == WL_CONNECTED) {
    consultarOpenMeteo();
    ultimaConsultaAPI = millis();
  }
}

void loop() {
  btnSilenciar.atualizar();
  if (btnSilenciar.pressionou()) {
    alertaSilenciado = !alertaSilenciado;
    tempoSilencio = millis();
    Serial.printf("Botao acionado! Silenciado: %s\r\n", alertaSilenciado ? "SIM" : "NAO");
  }

  if (alertaSilenciado && (millis() - tempoSilencio > 30000)) {
    alertaSilenciado = false;
  }

  if (emAlerta && !alertaSilenciado) {
    if (millis() - ultimoPiscaLed >= INTERVALO_PISCA) {
      ultimoPiscaLed = millis();
      estadoLedVermelho = !estadoLedVermelho;
      digitalWrite(PIN_LED_VERMELHO, estadoLedVermelho ? HIGH : LOW);
    }
  } else {
    estadoLedVermelho = false;
    digitalWrite(PIN_LED_VERMELHO, LOW);
  }

  if (millis() - ultimaConsultaAPI >= INTERVALO_API) {
    ultimaConsultaAPI = millis();
    consultarOpenMeteo();
  }

  if (millis() - ultimaLeituraDHT >= 2000) {
    ultimaLeituraDHT = millis();

    bool wifiConectado = (WiFi.status() == WL_CONNECTED);
    digitalWrite(PIN_LED_VERDE, wifiConectado ? HIGH : LOW);

    float umidade = dht.readHumidity();
    float tempInt = dht.readTemperature();

    if (isnan(umidade) || isnan(tempInt)) {
      emAlerta = false;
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

    lcd.setCursor(0, 0);
    lcd.print(wifiConectado ? "SERVIDORES [WIFI:OK]" : "SERVIDORES [OFFLINE]");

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
  }
}