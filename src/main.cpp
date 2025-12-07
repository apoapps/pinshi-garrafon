#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>
#include "time.h"
#include <vector>
#include <Preferences.h> // LIBRERÍA PARA GUARDAR DATOS

// ==========================================
// CONFIGURACIÓN DE RED Y BOT
// ==========================================
const char* ssid = ""; //your ssid
const char* password = ""; //your pw here

#define BOT_TOKEN "" //your token here

// ==========================================
// CONFIGURACIÓN DE PINES Y TIEMPO
// ==========================================
#define SENSOR_PIN 4

// Zona horaria (UTC -8)
const char* ntpServer = "pool.ntp.org";
const long  gmtOffset_sec = -28800; 
const int   daylightOffset_sec = 3600; 

// ==========================================
// VARIABLES GLOBALES
// ==========================================
WiFiClientSecure client;
UniversalTelegramBot bot(BOT_TOKEN, client);
Preferences preferences; // Objeto para guardar datos

std::vector<String> subscribers;

unsigned long lastTimeBotRan;
const int botRequestDelay = 1000; 

unsigned long waterLossStartTime = 0; 
bool alertSent = false;               
int lastSensorState = -1;             

// ==========================================
// FUNCIONES DE GUARDADO (PERSISTENCIA)
// ==========================================

// Guarda la lista actual de suscriptores en la memoria permanente
void saveSubscribers() {
  String allSubs = "";
  for (int i = 0; i < subscribers.size(); i++) {
    allSubs += subscribers[i];
    if (i < subscribers.size() - 1) allSubs += ","; // Separar por comas
  }

  preferences.begin("bot_data", false); // Abrir espacio de memoria "bot_data"
  preferences.putString("subs", allSubs);
  preferences.end();

  Serial.println("\n💾 GUARDANDO EN MEMORIA...");
  Serial.print("   Total usuarios: ");
  Serial.println(subscribers.size());
  Serial.print("   Datos: ");
  Serial.println(allSubs);
  Serial.println("✅ Guardado completado\n");
}

// Carga los suscriptores al iniciar el ESP32
void loadSubscribers() {
  preferences.begin("bot_data", true); // Modo lectura
  String allSubs = preferences.getString("subs", "");
  preferences.end();

  if (allSubs.length() > 0) {
    Serial.println("📂 Cargando usuarios guardados...");
    Serial.print("   IDs: ");
    Serial.println(allSubs);

    int start = 0;
    int end = allSubs.indexOf(',');
    int count = 0;

    while (end != -1) {
      String id = allSubs.substring(start, end);
      if (id.length() > 0) {
        subscribers.push_back(id);
        Serial.print("   ✓ Usuario ");
        Serial.print(++count);
        Serial.print(": ");
        Serial.println(id);
      }
      start = end + 1;
      end = allSubs.indexOf(',', start);
    }

    // El último (o único) ID
    String lastId = allSubs.substring(start);
    if (lastId.length() > 0) {
      subscribers.push_back(lastId);
      Serial.print("   ✓ Usuario ");
      Serial.print(++count);
      Serial.print(": ");
      Serial.println(lastId);
    }

    Serial.print("✅ Total de usuarios cargados: ");
    Serial.println(subscribers.size());
  } else {
    Serial.println("📂 No hay usuarios guardados previamente.");
  }
}

// ==========================================
// FUNCIONES AUXILIARES
// ==========================================

String getLocalTime() {
  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)){
    return "Hora no disponible";
  }
  char timeStringBuff[50];
  strftime(timeStringBuff, sizeof(timeStringBuff), "%H:%M:%S %d/%m/%Y", &timeinfo);
  return String(timeStringBuff);
}

void handleNewMessages(int numNewMessages) {
  for (int i = 0; i < numNewMessages; i++) {
    String chat_id = String(bot.messages[i].chat_id);
    String text = bot.messages[i].text;

    // --- COMANDO /START ---
    if (text == "/start") {
      bool exists = false;
      for(String id : subscribers) {
        if(id == chat_id) exists = true;
      }

      if (!exists) {
        subscribers.push_back(chat_id);
        saveSubscribers(); // <--- GUARDAR CAMBIOS
        
        String welcomeMsg = "Bienvenido al sistema de alerta de ausencia de agua en el garrafon del refri porque nos choca que se quede sin agua y haga un ruidajo.\n\n";
        welcomeMsg += "Lista de comandos:\n/start - Suscribirse\n/leave - Cancelar alertas";
        
        bot.sendMessage(chat_id, welcomeMsg, "");
        Serial.println("Nuevo usuario registrado: " + chat_id);
      } else {
        bot.sendMessage(chat_id, "Ya estás registrado. Si quieres salir usa /leave", "");
      }
    }

    // --- COMANDO /LEAVE ---
    if (text == "/leave") {
      bool exists = false;
      int indexToDelete = -1;

      // Buscar si el usuario existe
      for(int k = 0; k < subscribers.size(); k++) {
        if(subscribers[k] == chat_id) {
          exists = true;
          indexToDelete = k;
          break;
        }
      }

      if (exists) {
        // Borrar del vector
        subscribers.erase(subscribers.begin() + indexToDelete);
        saveSubscribers(); // <--- GUARDAR CAMBIOS (Sobreescribe la lista sin este ID)
        
        bot.sendMessage(chat_id, "Te has dado de baja. Ya no recibirás notificaciones. Usa /start para volver.", "");
        Serial.println("Usuario eliminado: " + chat_id);
      } else {
        bot.sendMessage(chat_id, "No estabas registrado.", "");
      }
    }
  }
}

// ==========================================
// SETUP
// ==========================================
void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n╔════════════════════════════════════════╗");
  Serial.println("║  🚀 INICIALIZANDO SISTEMA...           ║");
  Serial.println("╚════════════════════════════════════════╝\n");

  // Configurar sensor
  pinMode(SENSOR_PIN, INPUT);
  Serial.println("✅ Sensor configurado en PIN " + String(SENSOR_PIN));

  // Cargar usuarios guardados ANTES de conectar WiFi
  Serial.println("\n📂 Cargando base de datos de usuarios...");
  loadSubscribers();

  // Conectar WiFi
  Serial.println("\n📡 Conectando a WiFi...");
  Serial.print("   Red: ");
  Serial.println(ssid);

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  client.setInsecure();

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ WiFi conectado exitosamente");
    Serial.print("   IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\n❌ Error conectando a WiFi");
  }

  // Sincronizar hora
  Serial.println("\n⏰ Sincronizando hora...");
  configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
  delay(2000);
  Serial.print("   Hora: ");
  Serial.println(getLocalTime());

  Serial.println("\n╔════════════════════════════════════════╗");
  Serial.println("║  ✅ SISTEMA LISTO                      ║");
  Serial.println("╚════════════════════════════════════════╝\n");
}

// ==========================================
// LOOP
// ==========================================
void loop() {
  // --- PARTE A: Revisar Telegram ---
  if (millis() > lastTimeBotRan + botRequestDelay) {
    int numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    while(numNewMessages) {
      handleNewMessages(numNewMessages);
      numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    }
    lastTimeBotRan = millis();
  }

  // --- PARTE B: Lógica del Sensor ---
  int rawSensorState = digitalRead(SENSOR_PIN);
  // INVERTIDO: LOW = AGUA PRESENTE, HIGH = SIN AGUA
  int sensorState = !rawSensorState;  // Invertir: 0 → 1, 1 → 0

  // Monitorización de estado (debug)
  if (sensorState != lastSensorState) {
    lastSensorState = sensorState;
    if (sensorState == 1) {
      Serial.println("\n╔════════════════════════════════════════╗");
      Serial.println("║ 💧 AGUA DETECTADA - SENSOR ACTIVO      ║");
      Serial.println("╚════════════════════════════════════════╝");
      Serial.print("Hora: ");
      Serial.println(getLocalTime());
    }
    else {
      Serial.println("\n╔════════════════════════════════════════╗");
      Serial.println("║ ⚠️  SIN AGUA DETECTADA - SENSOR INACTIVO║");
      Serial.println("╚════════════════════════════════════════╝");
      Serial.print("Hora: ");
      Serial.println(getLocalTime());
      Serial.println("Iniciando conteo de 3 segundos...");
    }
  }

  // --- DECISIÓN ---
  if (sensorState == 1) { // HAY AGUA
    if (waterLossStartTime != 0) {
      waterLossStartTime = 0;
      Serial.println("✅ Contador resetado - agua detectada nuevamente");
    }
    alertSent = false;
  }
  else { // NO HAY AGUA (sensorState == 0)
    if (waterLossStartTime == 0) {
      waterLossStartTime = millis();
      Serial.println("⏱️  Contador iniciado...");
    }

    unsigned long elapsed = millis() - waterLossStartTime;

    // Mostrar progreso cada 500ms
    if (elapsed > 0 && elapsed % 500 == 0 && elapsed < 3000) {
      int progress = (elapsed * 100) / 3000;
      Serial.print("  Progreso: ");
      Serial.print(progress);
      Serial.print("% (");
      Serial.print(3000 - elapsed);
      Serial.println("ms restantes)");
    }

    // ALERTA después de 3 segundos
    if (elapsed >= 3000 && !alertSent) {
      String currentTime = getLocalTime();
      String message = "🚨 ¡EL REFRI ESTÁ HACIENDO RUIDAJO!\n\nSe acabó el agua del garrafón.\n\n⏰ " + currentTime;

      Serial.println("\n╔════════════════════════════════════════╗");
      Serial.println("║ 🚨 ALERTA ENVIADA                      ║");
      Serial.println("╚════════════════════════════════════════╝");
      Serial.print("Destinatarios: ");
      Serial.println(subscribers.size());

      if (subscribers.size() > 0) {
        Serial.println("Enviando mensaje a:");
        for (String chat_id : subscribers) {
          Serial.print("  ✉️  Chat ID: ");
          Serial.println(chat_id);
          bot.sendMessage(chat_id, message, "");
        }
      } else {
        Serial.println("⚠️  No hay usuarios suscritos para recibir la alerta.");
      }

      alertSent = true;
    }
  }
}