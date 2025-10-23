// ESP32 WROOM-32 + SIMCom A7670C R2 + Grameenphone (BD)
// LTE attach + IP + manual HTTP GET via TinyGsmClient + GPS on UART (pins 19/18)

#define TINY_GSM_MODEM_SIM7600
#define TINY_GSM_DEBUG Serial

#include <TinyGsmClient.h>
#include <TinyGPSPlus.h>

// ---------- Grameenphone APN ----------
const char APN[]   = "gpinternet";
const char USER[]  = "";
const char PASS[]  = "";

// ESP32 UART2 pins for GSM
static const int MODEM_TX = 17; // ESP32 TX -> modem RX
static const int MODEM_RX = 16; // ESP32 RX <- modem TX

#define MODEM_BAUD 115200
HardwareSerial SerialAT(2);
TinyGsm modem(SerialAT);
TinyGsmClient netClient(modem);

// ESP32 UART1 pins for GPS
static const int GPS_RX = 19; // ESP32 RX <- GPS TX
static const int GPS_TX = 18; // ESP32 TX -> GPS RX (often optional)
static const uint32_t GPS_BAUD = 9600;
HardwareSerial SerialGPS(1);
TinyGPSPlus gps;

// ThingSpeak configuration
const char* TS_HOST = "api.thingspeak.com";
const uint16_t TS_PORT = 80; // HTTP
const char* WRITE_KEY = "YZPUK5HNQXQ0ATX4";
const char* MESSAGE = "Hello World"; // Will be appended in field1 after lat,lng

// Latest GPS coordinates
double currentLat = NAN;
double currentLng = NAN;
bool gpsHasFix = false;

void modemPowerOn() {
  delay(2000); // A76xx boards usually auto-power on
}

// Send location to ThingSpeak
void sendToThingSpeak(double latitude, double longitude) {
  if (!modem.isGprsConnected()) {
    Serial.println("GPRS not connected!");
    return;
  }

  String path = "/update?api_key=" + String(WRITE_KEY);
  // Build field1 as: lat,lng,Hello World
  String field1 = String(latitude, 6) + "," + String(longitude, 6) + "," + String(MESSAGE);
  // Basic URL-encode spaces
  String field1Enc = field1;
  field1Enc.replace(" ", "%20");
  path += "&field1=" + field1Enc;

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
  netClient.print("User-Agent: ESP32-A7670C/1.0\r\n");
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
  Serial.printf("\nSent to ThingSpeak field1: %s\n", field1.c_str());
}

// Read and parse GPS for a short duration
void pollGPS(unsigned long ms) {
  unsigned long start = millis();
  while (millis() - start < ms) {
    while (SerialGPS.available()) {
      char c = SerialGPS.read();
      gps.encode(c);
    }
    // Yield briefly
    delay(1);
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println("\n[ESP32 + A7670C] ThingSpeak GPS Sender");

  SerialAT.begin(MODEM_BAUD, SERIAL_8N1, MODEM_RX, MODEM_TX);
  modemPowerOn();
  delay(600);

  // Start GPS UART
  SerialGPS.begin(GPS_BAUD, SERIAL_8N1, GPS_RX, GPS_TX);
  Serial.println("GPS UART started on RX=19 (from GPS TX), TX=18 (to GPS RX)");

  if (!modem.init()) {
    Serial.println("Modem init failed, trying restart...");
    delay(2000);
    modem.restart();
  }

  modem.simUnlock(""); // if SIM has PIN

  Serial.print("Waiting for LTE network... ");
  if (!modem.waitForNetwork(60000)) { Serial.println("FAILED"); return; }
  Serial.println("OK");

  if (!modem.isGprsConnected()) {
    Serial.print("Attaching GPRS... ");
    if (!modem.gprsConnect(APN, USER, PASS)) { Serial.println("FAILED"); return; }
  }
  Serial.println("GPRS connected");
}

void loop() {
  // Continuously parse incoming GPS data
  pollGPS(50); // parse for ~50ms each loop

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
    if (gpsHasFix && gps.location.isValid() && gps.location.age() < 10000) { // recent fix
      sendToThingSpeak(currentLat, currentLng);
    } else {
      Serial.println("No recent/valid GPS fix; sending message only to ThingSpeak");
      // Send message with placeholder coordinates; UI will show -- for lat/lng
      sendToThingSpeak(NAN, NAN);
    }
  }

  delay(100);
}
