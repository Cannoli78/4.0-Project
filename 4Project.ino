#include <WiFiS3.h>
#include <ArduinoMqttClient.h>
#include <EEPROM.h>
#include "ArduinoGraphics.h"
#include "Arduino_LED_Matrix.h"

ArduinoLEDMatrix matrix;
/*The relay board uses logic LOW to activate the relay so pin is pulled LOW to switch the relay  
  Digital PIN 5 is used for enabling relay to provide power to water pump filling the water tank
  Digital PIN 4 is used for enabling relay to provide power to water pump flushing the water tank
  Digital pind 9 and 10 are used for the Ultrasonic distance measuring sensor
  Power to the water pumps is 12V DC provided directly from the supply
  Relay breakout board is powered through UNO +5v and GND pins
*/
 
const int trigPin = 9;
const int echoPin = 10;
String  command = "";  // The new level to which water in the tank will be maintained
int     currLevel = 0;
long    duration;
float   distanceCm;
float   distanceMm;
int     Fill = 3; // the level to which water in the tank is maintained initially at the startup
String  cleanCmd;

// 1. Hotspot (Access Point) Settings when Wi-Fi fails
const char* apSSID = "UNO_R4_Setup";
const char* apPass = "12345678"; // Must be at least 8 characters

// 2. MQTT Broker Settings
//const char broker[] = "test.mosquitto.org"; 
const char broker[] = "broker.hivemq.com";
int        port     = 1883;                 
const char topic[]  = "uno_r4/sensor/data/adesai"; 

// 3. Sensor & Timing Settings
const int sensorPin = A0;             
const long interval = 15000;           
unsigned long previousMillis = 0;

// EEPROM Memory Layout
struct WiFiConfig {
  char magic[5]; // Used to check if valid data exists ("WCFG")
  char ssid[33]; // Max Wi-Fi SSID length is 32 + null terminator
  char pass[65]; // Max WPA2 password length is 64 + null terminator
};

WiFiClient wifiClient;
MqttClient mqttClient(wifiClient);
WiFiServer configServer(80);

// --- EEPROM Helper Functions ---
void saveCredentials(String s, String p) {
  WiFiConfig cfg;
  strcpy(cfg.magic, "WCFG");
  s.toCharArray(cfg.ssid, sizeof(cfg.ssid));
  p.toCharArray(cfg.pass, sizeof(cfg.pass));
  EEPROM.put(0, cfg);
}

bool loadCredentials(String &s, String &p) {
  WiFiConfig cfg;
  EEPROM.get(0, cfg);
  if (strcmp(cfg.magic, "WCFG") == 0) {
    s = String(cfg.ssid);
    p = String(cfg.pass);
    return true;
  }
  return false;
}

// URL Decoder (handles spaces '%20' or '+' and special characters in passwords)
String urlDecode(String str) {
  String decoded = "";
  char temp[] = "0x00";
  unsigned int len = str.length();
  for (unsigned int i = 0; i < len; i++) {
    char c = str.charAt(i);
    if (c == '+') {
      decoded += ' ';
    } else if (c == '%') {
      if (i + 2 < len) {
        temp[2] = str.charAt(i + 1);
        temp[3] = str.charAt(i + 2);
        decoded += (char)strtol(temp, NULL, 16);
        i += 2;
      }
    } else {
      decoded += c;
    }
  }
  return decoded;
}

// --- Hotspot & Web Portal Mode ---
void startConfigPortal() {
  Serial.println("\nStarting Wi-Fi Setup Hotspot...");
  
  WiFi.end();
  delay(500);

  if (WiFi.beginAP(apSSID, apPass) != WL_AP_LISTENING) {
    Serial.println("Failed to start Access Point!");
    while (1);
  }

  configServer.begin();
  Serial.print("1. Connect your phone/PC to Wi-Fi: ");
  Serial.println(apSSID);
  Serial.print("   Password: ");
  Serial.println(apPass);
  Serial.print("2. Open your browser and go to: http://");
  Serial.println(WiFi.localIP()); // Default is 192.168.4.1

  // Loop forever until user submits new credentials
  while (true) {
    WiFiClient client = configServer.available();
    if (client) {
      String request = "";
      unsigned long timeout = millis();
      while (client.connected() && millis() - timeout < 2000) {
        if (client.available()) {
          char c = client.read();
          request += c;
          if (request.endsWith("\r\n\r\n")) break;
        }
      }

      // Check if the user submitted the form (GET /save?ssid=...&pass=...)
      if (request.indexOf("GET /save?") >= 0) {
        int ssidStart = request.indexOf("ssid=") + 5;
        int ssidEnd = request.indexOf("&pass=");
        int passStart = ssidEnd + 6;
        int passEnd = request.indexOf(" HTTP/");

        if (ssidStart > 4 && ssidEnd > ssidStart && passEnd > passStart) {
          String newSSID = urlDecode(request.substring(ssidStart, ssidEnd));
          String newPass = urlDecode(request.substring(passStart, passEnd));

          saveCredentials(newSSID, newPass);

          // Send confirmation page
          client.println("HTTP/1.1 200 OK");
          client.println("Content-Type: text/html");
          client.println("Connection: close\r\n");
          client.println("<html><body style='font-family:sans-serif;text-align:center;margin-top:50px;'>");
          client.println("<h2>Credentials Saved!</h2><p>Rebooting Arduino and connecting to <b>" + newSSID + "</b>...</p>");
          client.println("</body></html>");
          delay(1000);
          client.stop();

          Serial.println("New credentials saved! Rebooting...");
          delay(1000);
          NVIC_SystemReset(); // Hardware reset the UNO R4
        }
      } else {
        // Serve the HTML Wi-Fi Configuration Form
        client.println("HTTP/1.1 200 OK");
        client.println("Content-Type: text/html");
        client.println("Connection: close\r\n");
        client.println("<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width, initial-scale=1'>");
        client.println("<style>body{font-family:sans-serif;max-width:350px;margin:40px auto;padding:20px;}");
        client.println("input{width:100%;padding:10px;margin:8px 0;box-sizing:border-box;}");
        client.println("button{width:100%;padding:12px;background:#00878F;color:white;border:none;font-size:16px;cursor:pointer;}</style></head>");
        client.println("<body><h2>Arduino Wi-Fi Setup</h2>");
        client.println("<form action='/save' method='GET'>");
        client.println("<label>Wi-Fi Name (SSID):</label><input type='text' name='ssid' required>");
        client.println("<label>Password:</label><input type='password' name='pass'>");
        client.println("<button type='submit'>Save & Connect</button>");
        client.println("</form></body></html>");
      }
      delay(10);
      client.stop();
    }
  }
}

void setup() {
  matrix.begin();
  pinMode(trigPin, OUTPUT);
  pinMode(echoPin, INPUT);
  pinMode(5, OUTPUT);
  pinMode(4, OUTPUT);
  digitalWrite(5, HIGH); // disengage the relay
  digitalWrite(4, HIGH); // disengage the relay
  
  Serial.begin(115200);
  delay(1500); // Brief pause for Serial Monitor (does not block if unplugged)

  String savedSSID = "";
  String savedPass = "";
  bool connected = false;

  // Step 1: Try loading saved credentials from EEPROM
  if (loadCredentials(savedSSID, savedPass) && savedSSID.length() > 0) {
    Serial.print("Found saved Wi-Fi: ");
    Serial.println(savedSSID);
    Serial.print("Connecting");

    IPAddress ip(192, 168, 0, 222);
    IPAddress gateway(192, 168, 0, 1);
    IPAddress subnet(255, 255, 255, 0);
    IPAddress dns(8, 8, 8, 8);

    WiFi.config(ip, dns, gateway, subnet); 
    
    WiFi.begin(savedSSID.c_str(), savedPass.c_str());

    // Try connecting for 15 seconds (30 attempts * 500ms)
    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 30) {
      delay(500);
      Serial.print(".");
      attempts++;
    }

    if (WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0)) {
      connected = true;
      Serial.println("\nConnected to Wi-Fi!");
      Serial.print("IP Address: ");
      Serial.println(WiFi.localIP());
    } else {
      Serial.println("\nFailed to obtain IP address. Launching hotspot...");
    }
  } else {
    Serial.println("No saved Wi-Fi credentials found.");
  }

  // Step 2: If connection failed or no credentials exist, launch Hotspot
  if (!connected) {
    startConfigPortal(); // This waits for user setup, then reboots
  }

  // Step 3: Connect to MQTT Broker
  Serial.print("Connecting to MQTT broker: ");
  Serial.println(broker);
  if (!mqttClient.connect(broker, port)) {
    Serial.print("MQTT connection failed! Error code = ");
    Serial.println(mqttClient.connectError());
    while (1);
  }
  Serial.println("Connected to MQTT broker!");
  PrintMessage( "Connected to MQTT broker hivemq", 1);
  mqttClient.onMessage(onMqttMessage); // Links the function to incoming messages
  mqttClient.subscribe(topic);         // Subscribes to your topic
  
}

void loop() {
  
  delay(300);
  GetWaterLevel(); // Read once and ignore. This reading might be wrong due to possible waves in the water
  delay(1000);     // wait for 1 second
  GetWaterLevel(); // consider this reading as final
 
  if (currLevel == Fill ){
    StopWater();
  } 
  else if (currLevel < Fill ) {
    PourWater();
  } 
  else if (currLevel > Fill) {
    FlushWater();
        delay(13000); // This delay takes care of stopping the water as close to the required level
                      // while descending from high level to low level
  } 
  

  mqttClient.poll();
  unsigned long currentMillis = millis();
  
  if (currentMillis - previousMillis >= interval) {
    previousMillis = currentMillis;
   // GetWaterLevel();
    String  sensorText = "Water Level is " ;
    sensorText += currLevel;
    Serial.print("Publishing to '");
    Serial.print(topic);
    Serial.print("': ");
    Serial.println(sensorText);
    mqttClient.beginMessage(topic);
    mqttClient.print(sensorText);
    mqttClient.endMessage(); 
 } 
}


void onMqttMessage(int messageSize) {

  // Read the incoming message character by character
  while (mqttClient.available()) {
    command += (char)mqttClient.read();
  }
  command.trim(); // Remove any accidental spaces or newlines

    if (command.startsWith("Set the water level to")) {
     cleanCmd= command.substring(22);
     Fill = cleanCmd.toInt();
     if (Fill >15){
       Fill = 15;   // set MAX value if over the higher threshold
       PrintMessage("Maximum value allowed is 15 cms. Setting it to 15 now", 1);
     } else if (Fill <3) {
       Fill = 3;   // set MIN value if below the lower threshold
       PrintMessage("Can not go lower than 3 cms. Setting it to 3 now", 1);       
     } 
    }
    command = "";
}

  // This function check the level of the water in the tank and display it on the LED matrix  
void GetWaterLevel() {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);

  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  duration = pulseIn(echoPin, HIGH, 30000);
  distanceCm = ((duration * 0.0343) / 1.81);
  distanceMm = duration * 0.1915;
  currLevel = 17.9 - distanceCm; // total height of the tank - empty tank height = water level
  PrintMessage(String(currLevel), 0);
}

 void PrintMessage( String msg,  int scroll_dir ) {
  matrix.beginDraw();
  matrix.stroke(0xFFFFFFFF);
  matrix.textScrollSpeed(70);
  matrix.textFont(Font_5x7); // Fits up to 3 characters (4px wide × 3 = 12px)
  matrix.beginText(0, 1, 0xFFFFFF); // X = 0 (left edge), Y = 1 (vertical padding)
  matrix.clear();
  if (scroll_dir == 0) {
    matrix.print(msg);       // Use print() instead of println() for static text  
  } else {
    matrix.println(msg);
  }
  matrix.endText(scroll_dir);          // Leaving parentheses empty disables scrolling
  matrix.endDraw();
}
 
 void PourWater() {
  // Start pumping in the water in the tank
  digitalWrite(5, LOW);
  digitalWrite(4, HIGH);
 }

 void FlushWater() {
  // Start flushin water out from the tank
  digitalWrite(5, HIGH);
  digitalWrite(4, LOW);
}
 
 void StopWater() {
  digitalWrite(5, HIGH);
  digitalWrite(4, HIGH);
}
