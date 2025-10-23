// ESP32 WROOM-32 + WiFi + GPS on UART
// Bus 2 variant (WiFi): send EVERYTHING combined in ThingSpeak field2 as "lat,lng,Message".

#include <WiFi.h>
#include <TinyGPSPlus.h>

// ---------- WiFi Credentials ----------
const char* WIFI_SSID = "TP-Link_F800";
const char* WIFI_PASS = "12345678abc";

// WiFi client for HTTP
WiFiClient netClient;

// ESP32 UART1 pins for GPS
static const int GPS_RX = 16; // ESP32 RX <- GPS TX (requested)
static const int GPS_TX = 17; // ESP32 TX -> GPS RX (requested)
static const uint32_t GPS_BAUD = 9600;
HardwareSerial SerialGPS(1);
TinyGPSPlus gps;

// ThingSpeak configuration
const char* TS_HOST = "api.thingspeak.com";
const uint16_t TS_PORT = 80; // HTTP
const char* WRITE_KEY = "YZPUK5HNQXQ0ATX4"; // Channel write key
const char* MESSAGE = "Hello Mahin";        // Optional message (field3)

// Latest GPS coordinates
double currentLat = NAN;
double currentLng = NAN;
bool gpsHasFix = false;

// Connect to WiFi
void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.printf("Connecting to WiFi SSID '%s'...\n", WIFI_SSID);
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) { // 20s timeout
    delay(500);
    Serial.print('.');
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi connected. IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi connection failed (timeout)");
  }
}

// Send location to ThingSpeak (combined in field2)
void sendToThingSpeak(double latitude, double longitude) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi not connected; attempting reconnect...");
    connectWiFi();
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("WiFi still not connected; skipping update");
      return;
    }
  }

  String path = "/update?api_key=" + String(WRITE_KEY);
  // Build combined payload: lat,lng,Message
  String combined = String(latitude, 6) + "," + String(longitude, 6) + "," + String(MESSAGE);
  // Basic URL-encode spaces
  String combinedEnc = combined; combinedEnc.replace(" ", "%20");
  // Send only in field2 (per requirement)
  path += "&field2=" + combinedEnc;

  Serial.println("Full URL: " + String(TS_HOST) + path);
  Serial.printf("-> Connecting to %s:%u ... ", TS_HOST, TS_PORT);
  if (!netClient.connect(TS_HOST, TS_PORT)) {
    Serial.println("FAILED");
    return;
  }
  Serial.println("OK");

  // Build HTTP GET request
  netClient.print(String("GET ") + path + " HTTP/1.1\r\n");
  netClient.print(String("Host: ") + TS_HOST + "\r\n");
  netClient.print("Connection: close\r\n");
  netClient.print("User-Agent: ESP32-WiFi-Bus2/1.0\r\n");
  netClient.print("\r\n");

  // Read response (optional)
  uint32_t start = millis();
  const uint32_t timeout = 5000;
  while (millis() - start < timeout && netClient.connected()) {
    while (netClient.available()) {
      char c = netClient.read();
      Serial.write(c);
    }
  }
  netClient.stop();
  Serial.printf("\nSent to ThingSpeak field2 (combined): %s\n", combined.c_str());
}

// Read and parse GPS for a short duration
void pollGPS(unsigned long ms) {
  unsigned long start = millis();
  while (millis() - start < ms) {
    while (SerialGPS.available()) {
      char c = SerialGPS.read();
      gps.encode(c);
    }
    delay(1);
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println("\n[ESP32 WiFi] ThingSpeak GPS Sender (Bus 2: field1=lat, field2=lng)");

  // Connect WiFi
  connectWiFi();

  // Start GPS UART
  SerialGPS.begin(GPS_BAUD, SERIAL_8N1, GPS_RX, GPS_TX);
  Serial.printf("GPS UART started on RX=%d (from GPS TX), TX=%d (to GPS RX)\n", GPS_RX, GPS_TX);

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Proceeding without WiFi; updates will retry until connected.");
  }
}

void loop() {
  // Continuously parse incoming GPS data
  pollGPS(50);

  if (gps.location.isUpdated()) {
    currentLat = gps.location.lat();
    currentLng = gps.location.lng();
    gpsHasFix = gps.location.isValid();
    double hdop = gps.hdop.isValid() ? (gps.hdop.value() / 100.0) : NAN;
    Serial.printf("GPS fix: %s | Lat: %.6f, Lng: %.6f | Sats: %d | HDOP: %s | Age: %lu ms\n",
                  gpsHasFix ? "YES" : "NO",
                  currentLat, currentLng,
                  (int)gps.satellites.value(),
                  isnan(hdop) ? "N/A" : String(hdop, 2).c_str(),
                  (unsigned long)gps.location.age());
  }

  static uint32_t lastSend = 0;
  if (millis() - lastSend > 15000) { // ThingSpeak interval >= 15s
    lastSend = millis();
    if (gpsHasFix && gps.location.isValid() && gps.location.age() < 10000) {
      sendToThingSpeak(currentLat, currentLng);
    } else {
      Serial.println("No recent/valid GPS fix; sending message only to ThingSpeak (empty lat/lng)");
      sendToThingSpeak(NAN, NAN);
    }
  }

  delay(100);
}
