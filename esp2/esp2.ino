/*
  Laboratorio IoT - ESP32-WROOM-32
  Arduino IDE / ESP32 Dev Module

  Bibliotecas externas: DHT sensor library (Adafruit),
  Adafruit Unified Sensor y PubSubClient (Nick O'Leary).

  DIP: cada GPIO con resistencia externa de 10 kOhm a 3.3 V;
       el interruptor conecta el GPIO a GND al cerrarse.
  Potenciometro: extremos a 3.3 V/GND, cursor a GPIO32.
  DHT11: DATA a GPIO33, VCC 3.3 V, GND comun.
       Pull-up de 4.7-10 kOhm entre DATA y 3.3 V si no lo trae.

  MQTT sin TLS y HTTP sin autenticacion: SOLO red de laboratorio
  aislada y confiable. No exponer a Internet ni a una red productiva.
*/

#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <PubSubClient.h>
#include <DHT.h>

// ---------- Configuracion ----------
#include "variables.h"

// URL completa de la API HTTP de laboratorio. Vacia deshabilita los envios.
const char* POST_URL = "";

const uint16_t MQTT_PORT = 1883;

const char* DEVICE_ID = "esp32-01";
const char* MQTT_TOPIC = "lab/esp32-01/telemetry";
const char* MQTT_STATUS = "lab/esp32-01/status";

const uint8_t DIP_PINS[] = {36, 39, 34, 35};
const uint8_t POT_PIN = 32;
const uint8_t DHT_PIN = 33;

// true para DIP conectado a GND con pull-up externo.
// false para DIP conectado a 3.3 V con pull-down externo.
const bool DIP_ACTIVE_LOW = true;

const unsigned long INPUT_PERIOD = 100;
const unsigned long DHT_PERIOD = 2500;
const unsigned long PUBLISH_PERIOD = 5000;
const unsigned long WIFI_RETRY = 15000;
const unsigned long MQTT_RETRY = 5000;

DHT dht(DHT_PIN, DHT11);
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
WebServer server(80);

// DIP1/DIP2 al arrancar: OFF/OFF, OFF/ON, ON/OFF, ON/ON.
enum OperatingMode { MODE_MQTT, MODE_GET, MODE_POST, MODE_DEBUG };
OperatingMode mode = MODE_DEBUG;
bool dip[4] = {false, false, false, false};
uint16_t adcRaw = 0;
float temperature = NAN;
float humidity = NAN;
bool dhtValid = false;
bool webStarted = false;
bool wasWifiConnected = false;
unsigned long lastInput = 0;
unsigned long lastDht = 0;
unsigned long lastPublish = 0;
unsigned long lastWifiAttempt = 0;
unsigned long lastMqttAttempt = 0;

// ---------- Interfaz HTTP ----------
const char DASHBOARD[] PROGMEM = R"HTML(
<!doctype html>
<html lang="es">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 | Laboratorio IoT</title>
<style>
  *{box-sizing:border-box}
  body{font:16px system-ui,sans-serif;background:#101820;color:#eff4f8;
       max-width:720px;margin:0 auto;padding:24px}
  h1{font-size:1.7rem;margin:0 0 8px}
  .grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(140px,1fr));gap:12px}
  .box{background:#1c2934;border:1px solid #344553;border-radius:12px;padding:18px}
  .value{font-size:1.8rem;font-weight:bold;margin-top:8px}
  .label,#status{color:#b5c4d2}
  .on{color:#5de2a0}.off{color:#a6b2be}
  progress{width:100%;accent-color:#58cbbd}
</style>
</head>
<body>
<h1>Laboratorio IoT</h1>
<p id="status" role="status">Conectando...</p>
<div class="grid">
  <div class="box"><div class="label">Temperatura</div><div class="value" id="temp">--</div></div>
  <div class="box"><div class="label">Humedad</div><div class="value" id="hum">--</div></div>
  <div class="box"><div class="label">ADC (GPIO32)</div><div class="value" id="adc">--</div>
    <progress id="bar" max="4095" value="0"></progress><span id="pct">--</span></div>
  <div class="box"><div class="label">MQTT</div><div class="value" id="mqtt">--</div></div>
</div>
<h2>Entradas digitales</h2>
<div class="grid">
  <div class="box">DIP 1 <span class="label">GPIO36</span><div class="value" id="d0">--</div></div>
  <div class="box">DIP 2 <span class="label">GPIO39</span><div class="value" id="d1">--</div></div>
  <div class="box">DIP 3 <span class="label">GPIO34</span><div class="value" id="d2">--</div></div>
  <div class="box">DIP 4 <span class="label">GPIO35</span><div class="value" id="d3">--</div></div>
</div>
<p><a href="/api/data" style="color:#58cbbd">Ver datos JSON</a></p>
<script>
const el = id => document.getElementById(id);
async function refresh(){
  try{
    const r = await fetch('/api/data',{cache:'no-store'});
    if(!r.ok) throw new Error('HTTP '+r.status);
    const d = await r.json();
    el('temp').textContent = d.temperature_c === null ? '--' : d.temperature_c.toFixed(1)+' °C';
    el('hum').textContent = d.humidity_pct === null ? '--' : d.humidity_pct.toFixed(1)+' %';
    el('adc').textContent = d.adc_raw;
    el('bar').value = d.adc_raw;
    el('pct').textContent = d.adc_pct.toFixed(1)+' % de escala ADC';
    el('mqtt').textContent = !d.mqtt_enabled ? 'Inactivo' : d.mqtt_connected ? 'Conectado' : 'Desconectado';
    d.dip.forEach((on,i)=>{
      el('d'+i).textContent = on ? 'ON' : 'OFF';
      el('d'+i).className = 'value '+(on?'on':'off');
    });
    el('status').textContent = d.device+' | '+d.ip+' | Wi-Fi '+d.rssi_dbm+' dBm'
      +(d.dht_valid?'':' | DHT11 sin lectura valida');
  }catch(e){
    el('status').textContent = 'Sin conexion; valores no actualizados';
  }finally{
    setTimeout(refresh,1000);
  }
}
refresh();
</script>
</body>
</html>
)HTML";

// ---------- Adquisicion ----------
void readInputs() {
  for (uint8_t i = 0; i < 4; i++) {
    bool pinHigh = digitalRead(DIP_PINS[i]) == HIGH;
    dip[i] = DIP_ACTIVE_LOW ? !pinHigh : pinHigh;
  }
  adcRaw = analogRead(POT_PIN);
}

void readDht() {
  float h = dht.readHumidity();
  float t = dht.readTemperature();
  dhtValid = !isnan(h) && !isnan(t);
  humidity = dhtValid ? h : NAN;
  temperature = dhtValid ? t : NAN;
  if (!dhtValid) Serial.println("DHT11: lectura invalida");
}

// ---------- Formato JSON comun a HTTP, MQTT y Serial ----------
String makeJson() {
  String data;
  data.reserve(400);
  data += "{\"device\":\"";
  data += DEVICE_ID;
  data += "\",\"dip\":[";
  for (uint8_t i = 0; i < 4; i++) {
    if (i) data += ",";
    data += dip[i] ? "true" : "false";
  }
  data += "],\"adc_raw\":";
  data += String(adcRaw);
  data += ",\"adc_pct\":";
  data += String(adcRaw * 100.0f / 4095.0f, 1);
  data += ",\"temperature_c\":";
  data += dhtValid ? String(temperature, 1) : String("null");
  data += ",\"humidity_pct\":";
  data += dhtValid ? String(humidity, 1) : String("null");
  data += ",\"dht_valid\":";
  data += dhtValid ? "true" : "false";
  data += ",\"wifi_connected\":";
  data += WiFi.status() == WL_CONNECTED ? "true" : "false";
  data += ",\"ip\":\"";
  data += WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "0.0.0.0";
  data += "\",\"rssi_dbm\":";
  data += WiFi.status() == WL_CONNECTED ? String(WiFi.RSSI()) : String("null");
  data += ",\"mqtt_enabled\":";
  data += mode == MODE_MQTT && MQTT_HOST[0] != '\0' ? "true" : "false";
  data += ",\"mqtt_connected\":";
  data += mqtt.connected() ? "true" : "false";
  data += ",\"uptime_ms\":";
  data += String(millis());
  data += "}";
  return data;
}

// ---------- Wi-Fi ----------
// Laboratorio local: los equipos se comunican por IP dentro de la misma /24.
const IPAddress ESP_LOCAL_IP(192, 168, 10, 101);
const IPAddress LAB_MASK(255, 255, 255, 0);
const IPAddress LAB_GATEWAY(192, 168, 10, 1);
const IPAddress LAB_DNS(192, 168, 10, 1);

bool applyStaticIP() {
  return WiFi.config(ESP_LOCAL_IP, LAB_GATEWAY, LAB_MASK, LAB_DNS);
}

void startWifi() {
  lastWifiAttempt = millis();
  Serial.println("IP fija solicitada: " + ESP_LOCAL_IP.toString());
  if (!applyStaticIP()) {
    Serial.println("Error al configurar IP fija. Se reintentara en 15 s.");
    return;
  }
  Serial.printf("Conectando a Wi-Fi %s...\n", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void serviceWifi(unsigned long now) {
  bool connected = WiFi.status() == WL_CONNECTED;

  if (connected && (WiFi.localIP() != ESP_LOCAL_IP || WiFi.subnetMask() != LAB_MASK)) {
    Serial.println("IP o mascara inesperada. IP recibida: " + WiFi.localIP().toString());
    if (!applyStaticIP() || WiFi.localIP() != ESP_LOCAL_IP || WiFi.subnetMask() != LAB_MASK) {
      Serial.println("No se pudo aplicar la IP fija. Reconectando en 15 s.");
      WiFi.disconnect();
      lastWifiAttempt = now;
      connected = false;
    } else {
      Serial.println("IP fija reaplicada: " + WiFi.localIP().toString());
    }
  }

  if (connected && !wasWifiConnected) {
    Serial.print("Wi-Fi conectado. IP: ");
    Serial.println(WiFi.localIP());

    if (mode == MODE_GET && !webStarted) {
      server.begin();
      webStarted = true;
    }
    lastMqttAttempt = now - MQTT_RETRY;
  }

  if (!connected) {
    if (wasWifiConnected) {
      Serial.println("Wi-Fi desconectado.");
      // Cerrar transporte sin enviar MQTT DISCONNECT: el broker
      // puede publicar el Last Will si la conexion se pierde.
      wifiClient.stop();
      if (webStarted) {
        server.stop();
        webStarted = false;
      }
    }
    if (now - lastWifiAttempt >= WIFI_RETRY) startWifi();
  }

  wasWifiConnected = connected;
}

// ---------- MQTT ----------
void serviceMqtt(unsigned long now) {
  if (MQTT_HOST[0] == '\0' || WiFi.status() != WL_CONNECTED) return;
  if (mqtt.connected()) {
    mqtt.loop();
    return;
  }
  if (now - lastMqttAttempt < MQTT_RETRY) return;
  lastMqttAttempt = now;

  // Identificador unico por placa para evitar colisiones en el broker.
  uint64_t mac = ESP.getEfuseMac();
  char clientId[40];
  snprintf(clientId, sizeof(clientId), "esp32-%04X%08lX",
           (unsigned int)(mac >> 32), (unsigned long)(mac & 0xFFFFFFFFULL));

  Serial.println("Conectando a MQTT...");
  const char* user = MQTT_USER[0] ? MQTT_USER : nullptr;
  const char* password = MQTT_USER[0] ? MQTT_PASSWORD : nullptr;
  // Last Will retenido: el broker anuncia offline si se pierde la conexion.
  if (mqtt.connect(clientId, user, password, MQTT_STATUS, 1, true, "offline")) {
    Serial.println("MQTT conectado.");
    mqtt.publish(MQTT_STATUS, "online", true);
  } else {
    Serial.printf("MQTT: error %d\n", mqtt.state());
  }
}

void postData() {
  if (!POST_URL[0] || WiFi.status() != WL_CONNECTED) return;
  WiFiClient client;
  HTTPClient http;
  if (!http.begin(client, POST_URL)) {
    Serial.println("POST: no se pudo abrir la URL");
    return;
  }
  http.setConnectTimeout(2000);
  http.setTimeout(2000);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(makeJson());
  Serial.printf("POST: resultado %d\n", code);
  http.end();
}

void printDebug() {
  Serial.println("\n--- Depuracion ---");
  Serial.println("IP objetivo: " + ESP_LOCAL_IP.toString());
  if (dhtValid) Serial.printf("Temperatura: %.1f C | Humedad: %.1f %%\n", temperature, humidity);
  else Serial.println("DHT11: sin lectura valida");
  Serial.printf("Potenciometro: %u (%.1f %%)\n", (unsigned)adcRaw, adcRaw * 100.0f / 4095);
  for (int i = 0; i < 4; ++i)
    Serial.printf("DIP%d: %s  ", i + 1, dip[i] ? "ON" : "OFF");
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wi-Fi desconectado. Reintentando conexion.");
    return;
  }
  Serial.print("SSID: "); Serial.println(WiFi.SSID());
  Serial.print("IP: "); Serial.println(WiFi.localIP());
  Serial.print("Mascara: "); Serial.println(WiFi.subnetMask());
  Serial.print("Puerta de enlace: "); Serial.println(WiFi.gatewayIP());
  Serial.print("DNS: "); Serial.println(WiFi.dnsIP());
  Serial.print("MAC: "); Serial.println(WiFi.macAddress());
  Serial.printf("Canal: %d | RSSI: %d dBm\n", (int)WiFi.channel(), (int)WiFi.RSSI());
}

void setup() {
  Serial.begin(115200);

  for (uint8_t i = 0; i < 4; i++) {
    // GPIO34-39 no tienen pull-up/pull-down interno.
    pinMode(DIP_PINS[i], INPUT);
  }
  pinMode(POT_PIN, INPUT);
  analogReadResolution(12);
  dht.begin();
  readInputs();

  mode = dip[0] ? (dip[1] ? MODE_DEBUG : MODE_POST)
                : (dip[1] ? MODE_GET : MODE_MQTT);
  const char* names[] = {"MQTT", "HTTP GET", "HTTP POST", "Depuracion serial"};
  Serial.printf("Modo: %s\n", names[mode]);
  if (mode == MODE_POST && !POST_URL[0]) Serial.println("Falta configurar POST_URL");
  if (mode == MODE_MQTT && !MQTT_HOST[0]) Serial.println("Falta configurar MQTT_HOST");

  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);  // reintentos gestionados por el sketch

  if (mode == MODE_MQTT) {
    if (MQTT_HOST[0] != '\0') mqtt.setServer(MQTT_HOST, MQTT_PORT);
    mqtt.setBufferSize(512);
    mqtt.setKeepAlive(15);
    mqtt.setSocketTimeout(2);
  } else if (mode == MODE_GET) {
    server.on("/", HTTP_GET, []() {
      server.send_P(200, "text/html; charset=utf-8", DASHBOARD);
    });
    server.on("/api/data", HTTP_GET, []() {
      server.sendHeader("Cache-Control", "no-store");
      server.send(200, "application/json", makeJson());
    });
    server.onNotFound([]() {
      server.send(404, "text/plain", "Not found");
    });
  }

  startWifi();
  lastDht = millis(); // esperar un ciclo antes de la primera lectura DHT11
}

void loop() {
  unsigned long now = millis();
  if (now - lastInput >= INPUT_PERIOD) {
    lastInput = now;
    readInputs();
  }
  if (now - lastDht >= DHT_PERIOD) {
    lastDht = now;
    readDht();
  }
  serviceWifi(now);

  if (webStarted && WiFi.status() == WL_CONNECTED) server.handleClient();

  if (mode == MODE_MQTT) serviceMqtt(now);

  if (millis() - lastPublish >= PUBLISH_PERIOD) {
    lastPublish = millis();
    switch (mode) {
      case MODE_MQTT:
        if (mqtt.connected() && !mqtt.publish(MQTT_TOPIC, makeJson().c_str(), false))
          Serial.println("MQTT: no se pudo publicar");
        break;
      case MODE_POST: postData(); break;
      case MODE_DEBUG: printDebug(); break;
      case MODE_GET: break; // El servidor responde a demanda.
    }
  }
  delay(2); // ceder CPU al stack de red
}
