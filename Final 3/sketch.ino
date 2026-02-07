#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ESP32Servo.h>
#include <Keypad.h>

const char* ssid = "Wokwi-GUEST";
const char* password = "";
const char* mqtt_server = "broker.hivemq.com";

#define PIN_BUZZER 15
#define PIN_SERVO 13
#define LED_GREEN 12    
#define LED_RED 14      
#define LED_BLUE 27     
#define LED_ORANGE 26   
#define LED_PURPLE 25   

Adafruit_SSD1306 display(128, 64, &Wire, -1);
Servo myServo;

const byte ROWS = 4; const byte COLS = 4;
char keys[ROWS][COLS] = { {'1','2','3','A'}, {'4','5','6','B'}, {'7','8','9','C'}, {'*','0','#','D'} };
byte rowPins[ROWS] = {19, 18, 5, 17};
byte colPins[COLS] = {16, 4, 0, 2};
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

WiFiClient espClient;
PubSubClient client(espClient);

String serverOTP = "";
String enteredPass = "";
bool waitingForFace = false;
bool waitingForPIN = false;

// --- متغيرات الأمان الجديدة ---
unsigned long otpStartTime = 0;      // وقت بدء إدخال الرمز
const unsigned long OTP_TIMEOUT = 30000; // مهلة 30 ثانية
int wrongAttempts = 0;               // عداد الأخطاء
const int MAX_ATTEMPTS = 3;          // أقصى عدد للمحاولات

// --- المؤثرات الصوتية ---
void sfx_sniper() {
  for(int i=0; i<3; i++) { 
    for(int f=3000; f>100; f-=300) { tone(PIN_BUZZER, f, 10); delay(5); }
    delay(100); 
  }
  noTone(PIN_BUZZER);
}

void sfx_gas() {
  for(int i=0; i<50; i++) { tone(PIN_BUZZER, random(500, 1500), 20); delay(20); }
  noTone(PIN_BUZZER);
}

void sfx_alarm() {
  for(int i=0; i<3; i++) { 
    for(int f=500; f<1500; f+=50) { tone(PIN_BUZZER, f); delay(20); }
    for(int f=1500; f>500; f-=50) { tone(PIN_BUZZER, f); delay(20); }
  }
  noTone(PIN_BUZZER);
}

void sfx_access_granted() {
  tone(PIN_BUZZER, 600, 100); delay(120);
  tone(PIN_BUZZER, 800, 100); delay(120);
  tone(PIN_BUZZER, 1200, 400); delay(400);
  noTone(PIN_BUZZER);
}

void sfx_error() {
  tone(PIN_BUZZER, 200, 300); delay(300); noTone(PIN_BUZZER);
}

void updateScreen(String title, String status) {
  display.clearDisplay();
  display.setTextColor(WHITE);
  display.setCursor(0, 0); display.setTextSize(1); display.println("SENTINEL OS v3.0");
  display.drawLine(0, 10, 128, 10, WHITE);
  display.setCursor(0, 25); display.setTextSize(2); display.println(title);
  display.setCursor(0, 50); display.setTextSize(1); display.println(status);
  display.display();
}

void resetSys() {
  waitingForFace = false; waitingForPIN = false; enteredPass = ""; serverOTP = "";
  wrongAttempts = 0; // تصفير المحاولات عند إعادة الضبط
  
  digitalWrite(LED_RED, HIGH); 
  digitalWrite(LED_GREEN, LOW); digitalWrite(LED_BLUE, LOW);
  digitalWrite(LED_ORANGE, LOW); digitalWrite(LED_PURPLE, LOW);
  
  myServo.attach(PIN_SERVO); myServo.write(0); delay(500); myServo.detach();
  
  updateScreen("LOCKED", "Press * to Scan");
}

String reverseStr(String str) {
  String rev = "";
  for(int i=str.length()-1; i>=0; i--) rev += str[i];
  return rev;
}

// دالة نفاذ الوقت
void timeoutSequence() {
  updateScreen("TIMEOUT", "SESSION EXPIRED");
  // صوت نغمة هبوط (فشل)
  tone(PIN_BUZZER, 1000, 200); delay(200);
  tone(PIN_BUZZER, 500, 200); delay(200);
  tone(PIN_BUZZER, 200, 500); delay(500);
  noTone(PIN_BUZZER);
  delay(1000);
  resetSys();
}

// دالة تجاوز عدد المحاولات (قفل النظام)
void lockoutSequence() {
  updateScreen("SYSTEM LOCKED", "TOO MANY TRIES");
  digitalWrite(LED_RED, HIGH);
  digitalWrite(LED_ORANGE, HIGH); // تشغيل أضواء الخطر
  
  sfx_alarm(); // تشغيل الإنذار
  
  delay(3000);
  resetSys();
}

void fakeUnlockSequence() {
  updateScreen("UNLOCKING...", "SYSTEM JAMMED");
  digitalWrite(LED_BLUE, HIGH); 
  
  myServo.attach(PIN_SERVO);
  for(int i=0; i<3; i++) { 
    for(int pos=0; pos<=20; pos+=5) {
      myServo.write(pos);
      tone(PIN_BUZZER, random(50, 120), 100); 
      delay(150); 
    }
    for(int pos=20; pos>=5; pos-=5) {
      myServo.write(pos);
      tone(PIN_BUZZER, random(100, 200), 50); 
      delay(100);
    }
  }
  noTone(PIN_BUZZER);
  myServo.detach(); 
  sfx_alarm(); 
  resetSys();
}

void realUnlockSequence() {
  updateScreen("ACCESS", "GRANTED");
  digitalWrite(LED_GREEN, HIGH); digitalWrite(LED_RED, LOW);
  sfx_access_granted();

  updateScreen("OPENING...", "HYDRAULIC ON");
  myServo.attach(PIN_SERVO);
  for(int pos=0; pos<=90; pos+=2) { myServo.write(pos); delay(40); }
  tone(PIN_BUZZER, 500, 50); delay(50); noTone(PIN_BUZZER);
  myServo.detach(); 

  for(int i=10; i>0; i--) {
    updateScreen("GATE OPEN", String(i) + " s");
    delay(1000);
  }

  updateScreen("CLOSING...", "");
  myServo.attach(PIN_SERVO);
  for(int pos=90; pos>=0; pos-=2) { myServo.write(pos); delay(40); }
  tone(PIN_BUZZER, 100, 200); delay(200); noTone(PIN_BUZZER); 
  myServo.detach();
  resetSys();
}

void callback(char* topic, byte* payload, unsigned int length) {
  String msg = "";
  for (int i=0; i<length; i++) msg += (char)payload[i];
  
  if (String(topic) == "sentinel/cmd") {
    if (msg == "FACE_OK") {
      waitingForFace = false; waitingForPIN = true;
      
      // *** بدء عداد الوقت هنا ***
      otpStartTime = millis(); 
      wrongAttempts = 0; // تصفير المحاولات لبداية جديدة
      
      updateScreen("VERIFIED", "ENTER PIN (30s)");
      tone(PIN_BUZZER, 2000, 200);
    }
    else if (msg == "TRAP_SNIPER") {
      updateScreen("DANGER", "SNIPER ACTIVE");
      digitalWrite(LED_ORANGE, HIGH);
      sfx_sniper(); delay(1000); resetSys();
    }
    else if (msg == "TRAP_GAS") {
      updateScreen("WARNING", "GAS RELEASED");
      digitalWrite(LED_PURPLE, HIGH);
      sfx_gas(); delay(1000); resetSys();
    }
  }
  else if (String(topic) == "sentinel/otp") serverOTP = msg;
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUZZER, OUTPUT); 
  pinMode(LED_GREEN, OUTPUT); pinMode(LED_RED, OUTPUT);
  pinMode(LED_BLUE, OUTPUT); pinMode(LED_ORANGE, OUTPUT); pinMode(LED_PURPLE, OUTPUT);
  
  myServo.setPeriodHertz(50);
  myServo.attach(PIN_SERVO); myServo.write(0); delay(500); myServo.detach();
  
  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) for(;;);
  display.clearDisplay(); display.display();

  WiFi.begin(ssid, password);
  while(WiFi.status() != WL_CONNECTED) delay(500);
  
  client.setServer(mqtt_server, 1883);
  client.setCallback(callback);
  
  resetSys();
}

void loop() {
  if(!client.connected()) {
    if(client.connect("ESP32_SecureUnit")) {
      client.subscribe("sentinel/cmd");
      client.subscribe("sentinel/otp");
      updateScreen("ONLINE", "Press *");
    } else delay(1000);
  }
  client.loop();

  // === فحص الوقت (Timeout Check) ===
  if (waitingForPIN) {
    unsigned long currentTime = millis();
    // حساب الوقت المتبقي للعرض
    int remainingTime = (OTP_TIMEOUT - (currentTime - otpStartTime)) / 1000;
    
    // إذا انتهى الوقت (أقل من 0)
    if (currentTime - otpStartTime > OTP_TIMEOUT) {
      timeoutSequence();
    }
  }

  char key = keypad.getKey();
  if(key) {
    tone(PIN_BUZZER, 1200, 20); delay(30); noTone(PIN_BUZZER);
    
    if(key == '*' && !waitingForPIN) {
      waitingForFace = true;
      updateScreen("SCANNING...", "Look at Cam");
      client.publish("sentinel/status", "START");
    }
    else if(waitingForPIN) {
      if(key == '#') {
        if(enteredPass == serverOTP) {
          realUnlockSequence();
        } 
        else if (enteredPass == reverseStr(serverOTP)) {
          fakeUnlockSequence();
        } 
        else { 
          // --- منطق الخطأ ---
          wrongAttempts++;
          sfx_error(); // صوت خطأ
          
          if(wrongAttempts >= MAX_ATTEMPTS) {
             lockoutSequence(); // قفل النظام بعد 3 محاولات
          } else {
             // عرض عدد المحاولات المتبقية
             String statusMsg = "WRONG! (" + String(wrongAttempts) + "/3)";
             updateScreen("ERROR", statusMsg);
             enteredPass = "";
             delay(1000);
             updateScreen("ENTER PIN", "");
          }
        }
      } 
      else if (key == 'C') { enteredPass = ""; updateScreen("ENTER PIN", ""); } 
      else { enteredPass += key; updateScreen("ENTER PIN", enteredPass); }
    }
  }
}