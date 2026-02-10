/*
ESP32 based weather station
By: Kur0n3k0

For use with Waveshare 2.13 inch e-ink display

============================================================================
Wiring
============================================================================
VCC -> 3.3V
GND -> GND
DIN -> 23
CLK -> 18
CS -> 5
DC -> 17
RST -> 16
BUSY -> 4
*/

// Core libs
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>

#include "config.h"

// E-paper display libs
#include <GxEPD2_BW.h>
#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>

#include "GxEPD2_display_selection_new_style.h"

// ============================================================================
// GLOBAL VARIABLES
// ============================================================================

// Time variables
long gmtOffset_sec = 0;
struct tm timeinfo;
char timeStr[6];
char dateStr[11];

// Weather data structure
struct WeatherData {
  char cityName[32];
  float tempCelsius;
  float feelsLike;
  uint16_t pressure;
  uint8_t humidity;
  float windSpeed;
  char description[64];
} weather;

// ============================================================================
// FUNCTION PROTOTYPES
// ============================================================================

void connectToWiFi();
void getNTP();
void getWeatherData();
void parseWeatherData(const String& json);
void displayInfo();
void goToDeepSleep(unsigned long sleepTimeMs);
bool initWiFi();
void disconnectWiFi();

// ============================================================================
// SETUP
// ============================================================================

void setup()
{
  Serial.begin(115200);
  
  setCpuFrequencyMhz(80); // Default is 240MHz
  
  display.init(115200, true, 2, false);

  if (initWiFi()) {
    getWeatherData();
    getNTP();
    displayInfo();
    
    // Disconnect WiFi to save power
    disconnectWiFi();
    
    display.hibernate();
    
    goToDeepSleep(UPDATE_INTERVAL_MS);
  } else {
    Serial.println(F("WiFi initialization failed. Entering deep sleep..."));
    // Sleep and retry later if WiFi fails
    goToDeepSleep(60000); // Retry in 1 minute
  }
}

// ============================================================================
// LOOP
// ============================================================================

void loop() {
  delay(UPDATE_INTERVAL_MS);
  
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println(F("WiFi disconnected. Reconnecting..."));
    if (!initWiFi()) {
      Serial.println(F("Reconnection failed. Waiting..."));
      return;
    }
  }
  
  getWeatherData();
  getNTP();
  displayInfo();
  
  // Disconnect WiFi between updates
  disconnectWiFi();
  display.hibernate();
}

// ============================================================================
// WIFI FUNCTIONS
// ============================================================================

bool initWiFi() {
  connectToWiFi();
  return (WiFi.status() == WL_CONNECTED);
}

void connectToWiFi() {
  Serial.println();
  Serial.print(F("Connecting to "));
  Serial.println(ssid);
  
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  
  // Disable WiFi sleep to ensure stable connection during data fetch
  WiFi.setSleep(false);
  WiFi.begin(ssid, password);
  
  uint8_t attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < MAX_WIFI_ATTEMPTS) {
    delay(WIFI_TIMEOUT_MS);
    Serial.print(F("."));
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println();
    Serial.println(F("WiFi connected!"));
    Serial.print(F("IP: "));
    Serial.println(WiFi.localIP());
    Serial.print(F("RSSI: "));
    Serial.print(WiFi.RSSI());
    Serial.println(F(" dBm"));
  } else {
    Serial.println();
    Serial.println(F("WiFi connection failed"));
  }
}

void disconnectWiFi() {
  WiFi.disconnect(true);  // true = turn off WiFi radio
  WiFi.mode(WIFI_OFF);
  Serial.println(F("WiFi disconnected to save power"));
}

// ============================================================================
// NTP FUNCTION
// ============================================================================

void getNTP() {
  configTime(gmtOffset_sec, DAYLIGHT_OFFSET_SEC, NTP_SERVER);

  Serial.println(F("Syncing NTP..."));
  uint8_t attempts = 0;
  
  while (!getLocalTime(&timeinfo) && attempts < MAX_NTP_ATTEMPTS) {
    delay(500);
    Serial.print(F("."));
    attempts++;
  }

  if (attempts >= MAX_NTP_ATTEMPTS) {
    Serial.println(F("\nNTP sync failed"));
    // FALLBACK: Use last known time or set default
    strncpy(timeStr, "--:--", sizeof(timeStr));
    strncpy(dateStr, "--/--/----", sizeof(dateStr));
    return;
  }
  
  Serial.println(F("\nTime synchronized"));

  strftime(timeStr, sizeof(timeStr), "%H:%M", &timeinfo);
  strftime(dateStr, sizeof(dateStr), "%d/%m/%Y", &timeinfo);
}

// ============================================================================
// WEATHER API FUNCTIONS
// ============================================================================

void getWeatherData() {
  // Validate WiFi connection before proceeding
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println(F("No WiFi - skipping weather update"));
    return;
  }

  HTTPClient http;
  
  String url;
  url.reserve(150); // Pre-allocate memory to avoid fragmentation
  url = FPSTR(API_ENDPOINT);
  url += F("?lat=");
  url += String(latitude, 4);
  url += F("&lon=");
  url += String(longitude, 4);
  url += F("&appid=");
  url += apiKey;
  
  Serial.println(F("\nAPI request..."));
  
  // Set timeout to prevent hanging
  http.setTimeout(10000); // 10 seconds
  
  // TODO: Use secure connection
  // http.begin(url, root_ca); // Add root CA certificate for HTTPS validation
  http.begin(url);
  
  int httpResponseCode = http.GET();
  
  if (httpResponseCode == HTTP_CODE_OK) {
    Serial.println(F("HTTP 200 OK"));
    
    int payloadSize = http.getSize();
    String payload;
    
    if (payloadSize > 0) {
      payload.reserve(payloadSize + 1);
    }
    
    payload = http.getString();
    
    // Limit payload size to prevent memory issues
    if (payload.length() > 0 && payload.length() < 4096) {
      parseWeatherData(payload);
    } else {
      Serial.println(F("Invalid payload size"));
    }
  } else if (httpResponseCode > 0) {
    Serial.print(F("HTTP Error: "));
    Serial.println(httpResponseCode);
  } else {
    Serial.print(F("Connection error: "));
    Serial.println(http.errorToString(httpResponseCode));
  }
  
  http.end();
}

void parseWeatherData(const String& json) {
  StaticJsonDocument<1024> doc; // Adjust size based on actual API response
  
  DeserializationError error = deserializeJson(doc, json);
  
  if (error) {
    Serial.print(F("JSON parse error: "));
    Serial.println(error.c_str());
    return;
  }
  
  const char* name = doc["name"] | "Unknown";
  strncpy(weather.cityName, name, sizeof(weather.cityName) - 1);
  weather.cityName[sizeof(weather.cityName) - 1] = '\0';
  
  // Extract and convert temperature
  float tempKelvin = doc["main"]["temp"] | 0.0f;
  weather.tempCelsius = tempKelvin - 273.15f;
  
  float feelsLikeKelvin = doc["main"]["feels_like"] | 0.0f;
  weather.feelsLike = feelsLikeKelvin - 273.15f;
  
  weather.pressure = doc["main"]["pressure"] | 0;
  weather.humidity = doc["main"]["humidity"] | 0;
  weather.windSpeed = doc["wind"]["speed"] | 0.0f;
  
  const char* desc = doc["weather"][0]["description"] | "N/A";
  strncpy(weather.description, desc, sizeof(weather.description) - 1);
  weather.description[sizeof(weather.description) - 1] = '\0';
  
  gmtOffset_sec = doc["timezone"] | 0;
  
  Serial.println(F("Weather data parsed successfully"));
}

// ============================================================================
// DISPLAY FUNCTION
// ============================================================================

void displayInfo() {
  int currentY = 18;
  const int LINE_HEIGHT = 20;

  display.setRotation(1);
  display.setFont(&FreeSans9pt7b);
  display.setTextColor(GxEPD_BLACK);
  display.setFullWindow();
  display.firstPage();
  
  do {
    display.fillScreen(GxEPD_WHITE);
    
    // Date and time
    display.setCursor(8, currentY);
    display.print(dateStr);
    
    display.setCursor(197, currentY);
    display.print(timeStr);

    display.drawLine(0, 23, 250, 23, GxEPD_BLACK);
    
    // City and temperature
    currentY += 16;
    display.setFont(&FreeSansBold18pt7b);
    display.setCursor(8, currentY + LINE_HEIGHT);
    display.print(weather.cityName);
    display.print(F("    "));
    display.print((int)weather.tempCelsius);
    display.print(F(" C"));
    
    // Weather details
    currentY += LINE_HEIGHT + 32;
    display.setFont(&FreeSans9pt7b);
    display.setCursor(8, currentY);
    display.print(F("Feel: "));
    display.print((int)weather.feelsLike);
    display.print(F(" C"));

    currentY += LINE_HEIGHT;
    display.setCursor(8, currentY);
    display.print(F("Pressure: "));
    display.print(weather.pressure);
    
    // Divider lines
    display.drawLine(0, 60, 250, 60, GxEPD_BLACK);
    display.drawLine(135, 60, 135, 122, GxEPD_BLACK);
    
    // Humidity and wind
    currentY -= LINE_HEIGHT;
    display.setCursor(145, currentY);
    display.print(F("H: "));
    display.print(weather.humidity);
    display.print(F("%"));
    
    currentY += LINE_HEIGHT;
    display.setCursor(145, currentY);
    display.print(F("W: "));
    display.print(weather.windSpeed, 1);
    display.print(F(" m/s"));
    
  } while (display.nextPage());
  
  Serial.println(F("Display updated"));
}

// ============================================================================
// POWER MANAGEMENT
// ============================================================================

void goToDeepSleep(unsigned long sleepTimeMs) {
  Serial.print(F("Entering deep sleep for "));
  Serial.print(sleepTimeMs / 1000);
  Serial.println(F(" seconds"));
  Serial.flush();
  
  // Convert milliseconds to microseconds
  esp_sleep_enable_timer_wakeup(sleepTimeMs * 1000ULL);
  
  // Optional: Wake on button press (configure GPIO)
  // esp_sleep_enable_ext0_wakeup(GPIO_NUM_XX, 0);
  
  esp_deep_sleep_start();
}