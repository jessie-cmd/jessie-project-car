#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <WebServer.h>

// 引脚定义
#define IN1 9
#define IN2 10
#define IN3 11
#define IN4 12
#define ENA 48
#define ENB 14
#define TRIG 17
#define ECHO 18

// OLED设置
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_DC 38
#define OLED_RST 37
#define OLED_CS 39
#define OLED_SCL 35
#define OLED_SDA 36

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT,
  OLED_SDA, OLED_SCL, OLED_DC, OLED_RST, OLED_CS);
bool oledInitialized = false;

// WiFi设置 - 替换为你的网络信息
const char* ssid = "YourWiFiName";
const char* password = "YourWiFiPassword";
WebServer server(80);

// 模式和状态变量
enum Mode { AUTO, MANUAL } currentMode = MANUAL;
int distance = 0;
int motorState = 0;  // 0:停止, 1:前进, 2:后退, 3:左转, 4:右转

// 速度设置
const int forwardSpeed = 10;
const int turnSpeed = 8;

// 转向控制参数（调整转向角度）
const unsigned long TURN_90_DURATION = 310;  // 90度转向时间（原290ms）
const unsigned long TURN_45_DURATION = 160;  // 45度转向时间（原140ms）
unsigned long turnStartTime = 0;
bool isTurning = false;
int currentTurnType = 0;  // 0:无转向, 1:90左, 2:90右, 3:45左, 4:45右

// 超声波参数（优化响应速度）
const int SAMPLE_COUNT = 3;         // 大幅减少采样数量
const int MAX_JUMP = 40;            // 增大跳变阈值
const int MIN_VALID_DISTANCE = 2;
const int MAX_VALID_DISTANCE = 150;
int distanceSamples[SAMPLE_COUNT];
int sampleIndex = 0;

// 自动模式参数
const int SAFE_DISTANCE = 20;       // 安全距离
const int WARNING_DISTANCE = 50;    // 预警距离
const int FAR_DISTANCE = 100;       // 远距离阈值

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("System starting...");

  // 初始化电机引脚
  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT);
  pinMode(IN4, OUTPUT);
  pinMode(ENA, OUTPUT);
  pinMode(ENB, OUTPUT);
  stopCar();  // 初始状态为停止

  // 初始化超声波传感器
  pinMode(TRIG, OUTPUT);
  pinMode(ECHO, INPUT);
  for(int i = 0; i < SAMPLE_COUNT; i++){
    distanceSamples[i] = 0;
  }

  // 初始化OLED
  initializeOLED();

  // 初始化WiFi
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    if (oledInitialized) displayWiFiConnecting();
  }
  Serial.println("\nWiFi connected");
  Serial.print("Control address: http://");
  Serial.println(WiFi.localIP());
  if (oledInitialized) displayWiFiConnected();

  // 配置服务器路由
  server.on("/", handleRoot);
  server.on("/forward", { handleCommand(1); });
  server.on("/backward", { handleCommand(2); });
  server.on("/left90", { handleTurnCommand(1); });
  server.on("/right90", { handleTurnCommand(2); });
  server.on("/left45", { handleTurnCommand(3); });
  server.on("/right45", { handleTurnCommand(4); });
  server.on("/stop", { handleCommand(0); });
  server.on("/mode", {
    // 模式切换时确保车辆停止
    stopCar();
    currentMode = (currentMode == AUTO) ? MANUAL : AUTO;
    handleRoot();
  });
  server.begin();
}

void loop() {
  server.handleClient();
  // 处理转向定时停止
  if (isTurning) {
    unsigned long requiredDuration = (currentTurnType <= 2) ? TURN_90_DURATION : TURN_45_DURATION;
    if (millis() - turnStartTime >= requiredDuration) {
      stopCar();
      isTurning = false;
      currentTurnType = 0;
    }
  } else {
    // 极快更新距离（每10ms一次）
    int rawDistance = getRawDistance();
    distance = filterDistance(rawDistance);
    // 自动模式逻辑（优化响应速度）
    if (currentMode == AUTO) {
      // 立即响应近距离
      if (distance < SAFE_DISTANCE) {
        stopCar();
      }
      // 中距离减速
      else if (distance < WARNING_DISTANCE) {
        moveForwardSlow();
      }
      // 远距离内正常前进
      else if (distance < FAR_DISTANCE) {
        moveForward();
      }
      // 超远距离停止
      else {
        stopCar();
      }
    }
  }

  // 更新OLED显示
  if (oledInitialized) updateOLEDDisplay();
  delay(10);  // 最短延迟，提高响应速度
}

// OLED相关函数
void initializeOLED() {
  pinMode(OLED_RST, OUTPUT);
  digitalWrite(OLED_RST, LOW);
  delay(100);
  digitalWrite(OLED_RST, HIGH);
  delay(200);

  oledInitialized = display.begin(SSD1306_SWITCHCAPVCC);
  if (oledInitialized) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(2);
    display.setCursor(10, 20);
    display.print("CAR READY");
    display.display();
    delay(2000);
  }
}

void displayWiFiConnecting() {
  if (!oledInitialized) return;
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("Connecting WiFi");
  static int dotCount = 0;
  display.setCursor(80, 0);
  for (int i = 0; i < dotCount; i++) display.print(".");
  dotCount = (dotCount + 1) % 4;
  display.display();
}

void displayWiFiConnected() {
  if (!oledInitialized) return;
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("WiFi Connected");
  display.setCursor(0, 12);
  display.print("IP:");
  display.println(WiFi.localIP());
  display.display();
  delay(2000);
}

void updateOLEDDisplay() {
  if (!oledInitialized) return;
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("Mode: ");
  display.print(currentMode == AUTO ? "Auto" : "Manual");
  display.setTextSize(2);
  display.setCursor(0, 15);
  display.print(distance);
  display.setTextSize(1);
  display.print(" cm");
  display.display();
}

// 超声波函数（优化响应速度）
int getRawDistance() {
  digitalWrite(TRIG, LOW);
  delayMicroseconds(3);  // 缩短低电平时间
  digitalWrite(TRIG, HIGH);
  delayMicroseconds(8);  // 缩短高电平时间
  digitalWrite(TRIG, LOW);
  long duration = pulseIn(ECHO, HIGH, 15000);  // 缩短超时时间
  if(duration <= 0) return -1;
  int dist = duration / 58;
  return (dist >= MIN_VALID_DISTANCE && dist <= MAX_VALID_DISTANCE) ? dist : -1;
}

int filterDistance(int newDist) {
  static int lastValidDist = 0;
  if(newDist == -1) return lastValidDist;
  // 简化滤波，提高响应速度
  distanceSamples[sampleIndex] = newDist;
  sampleIndex = (sampleIndex + 1) % SAMPLE_COUNT;
  // 简单平均滤波
  int sum = 0;
  for(int i = 0; i < SAMPLE_COUNT; i++) {
    sum += distanceSamples[i];
  }
  int filtered = sum / SAMPLE_COUNT;
  // 跳变检测放宽
  if(lastValidDist != 0 && abs(filtered - lastValidDist) > MAX_JUMP) {
    return lastValidDist;
  }
  lastValidDist = filtered;
  return filtered;
}

// 电机控制函数
void handleCommand(int cmd) {
  isTurning = false;
  currentTurnType = 0;
  digitalWrite(IN1, LOW);
  digitalWrite(IN2, LOW);
  digitalWrite(IN3, LOW);
  digitalWrite(IN4, LOW);
  delay(10);  // 缩短延迟
  motorState = cmd;
  switch(cmd) {
    case 0:  // 停止
      analogWrite(ENA, 0);
      analogWrite(ENB, 0);
      break;
    case 1:  // 前进
      digitalWrite(IN1, HIGH);
      digitalWrite(IN3, HIGH);
      analogWrite(ENA, forwardSpeed);
      analogWrite(ENB, forwardSpeed);
      break;
    case 2:  // 后退
      digitalWrite(IN2, HIGH);
      digitalWrite(IN4, HIGH);
      analogWrite(ENA, forwardSpeed);
      analogWrite(ENB, forwardSpeed);
      break;
  }
  handleRoot();
}

// 转向控制函数
void handleTurnCommand(int turnType) {
  isTurning = true;
  currentTurnType = turnType;
  turnStartTime = millis();
  digitalWrite(IN1, LOW);
  digitalWrite(IN2, LOW);
  digitalWrite(IN3, LOW);
  digitalWrite(IN4, LOW);
  delay(10);
  motorState = (turnType == 1 || turnType == 3) ? 3 : 4;
  if(turnType == 1 || turnType == 3) {  // 左转
    digitalWrite(IN1, HIGH);
    digitalWrite(IN4, HIGH);
  } else {  // 右转
    digitalWrite(IN3, HIGH);
    digitalWrite(IN2, HIGH);
  }
  analogWrite(ENA, turnSpeed);
  analogWrite(ENB, turnSpeed);
  handleRoot();
}

// 慢速前进
void moveForwardSlow() {
  digitalWrite(IN1, HIGH);
  digitalWrite(IN3, HIGH);
  analogWrite(ENA, forwardSpeed / 2);
  analogWrite(ENB, forwardSpeed / 2);
  motorState = 1;
}

// 精简的网页控制界面（矩形按钮）
void handleRoot() {
  String html = R"rawliteral(
    <!DOCTYPE html>
    <html>
    <head>
      <title>Car Control</title>
      <meta name="viewport" content="width=device-width, initial-scale=1">
      <style>
        body {
          font-family: Arial, sans-serif;
          max-width: 500px;
          margin: 0 auto;
          padding: 15px;
          background: #f0f0f0;
        }
        .container {
          background: white;
          padding: 20px;
          box-shadow: 0 0 10px rgba(0,0,0,0.1);
        }
        h1 {
          color: #2c3e50;
          text-align: center;
          margin: 0 0 20px 0;
        }
        .status {
          text-align: center;
          margin: 0 0 15px 0;
          padding: 10px;
          background: #ecf0f1;
        }
        .controls {
          display: grid;
          grid-template-columns: 1fr 1fr 1fr;
          gap: 10px;
          margin-bottom: 15px;
        }
        button {
          padding: 15px 0;
          font-size: 16px;
          border: none;
          cursor: pointer;
          color: white;
          transition: all 0.2s;
        }
        button:hover {
          opacity: 0.9;
        }
        .forward {
          grid-column: 2;
          background: #3498db;
        }
        .left {
          grid-column: 1;
          grid-row: 2;
          background: #3498db;
        }
        .stop {
          grid-column: 2;
          grid-row: 2;
          background: #e74c3c;
        }
        .right {
          grid-column: 3;
          grid-row: 2;
          background: #3498db;
        }
        .backward {
          grid-column: 2;
          grid-row: 3;
          background: #3498db;
        }
        .turn-buttons {
          display: flex;
          gap: 10px;
          margin-bottom: 15px;
        }
        .turn-btn {
          flex: 1;
          background: #2ecc71;
        }
        .mode-switch {
          width: 100%;
          padding: 15px 0;
          background: #f39c12;
        }
      </style>
    </head>
    <body>
      <div class="container">
        <h1>Car Controller</h1>
        <div class="status">
          <p>Distance: )rawliteral" + String(distance) + R"rawliteral( cm</p>
          <p>Mode: )rawliteral" + String(currentMode == AUTO ? "Auto" : "Manual") + R"rawliteral(</p>
        </div>
        <div class="controls">
          <button class="forward" onclick="location.href='/forward'">Forward</button>
          <button class="left" onclick="location.href='/left45'">Left 45°</button>
          <button class="stop" onclick="location.href='/stop'">Stop</button>
          <button class="right" onclick="location.href='/right45'">Right 45°</button>
          <button class="backward" onclick="location.href='/backward'">Backward</button>
        </div>
        <div class="turn-buttons">
          <button class="turn-btn" onclick="location.href='/left90'">Left 90°</button>
          <button class="turn-btn" onclick="location.href='/right90'">Right 90°</button>
        </div>
        <button class="mode-switch" onclick="location.href='/mode'">Switch Mode</button>
      </div>
    </body>
    </html>
  )rawliteral";
  server.send(200, "text/html", html);
}

// 快捷控制函数
void stopCar() { handleCommand(0); }
void moveForward() { handleCommand(1); }
void moveBackward() { handleCommand(2); }
