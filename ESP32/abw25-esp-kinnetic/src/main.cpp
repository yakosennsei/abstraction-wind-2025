#include <WiFi.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include <math.h>
#include "secrets.h" // ssids[], passwords[], wifiCount など

//==================================================
// ビルド時に platformio.ini から注入されるマクロ
//==================================================
#ifndef DEVICE_IP
#define DEVICE_IP "192.168.***.***"
#endif

#ifndef HOSTNAME
#define HOSTNAME "esp32_default"
#endif

#ifndef TOPIC_CMD
#define TOPIC_CMD "motor/default/cmd"
#endif

#ifndef TOPIC_STATE
#define TOPIC_STATE "motor/default/state"
#endif

//==================================================
// ピン設定
//==================================================
#define IN1 23
#define IN2 22
#define IN3 21
#define IN4 19

#define BUZZER_PIN 15

// Buzzer PWM
#define BUZZER_CHANNEL 0
#define BUZZER_RES 10
#define BUZZER_BASEFREQ 4000

//==================================================
// 定速保持（加速／減速）機能
//==================================================

// 最速・最遅の制限（interval は短いほど速い）
const float intervalMinLimit = 4500.0f;  // 上限速度（これより速くならない）
const float intervalMaxLimit = 45000.0f; // 下限速度（これより遅くならない）

// HOLD の増減幅（1回のコマンドでどれだけ変えるか）
const float holdFastStep = -800.0f; // 速くする → interval を小さく
const float holdSlowStep = +200.0f; // 遅くする → interval を大きく

// 状態管理（モードフラグとして残しておく）
volatile bool holdFastRequested = false;
volatile bool holdSlowRequested = false;

volatile bool safeRebootRequested = false;
const float safeStopInterval = 45000.0f; // ゆっくり減速して止める目標値

volatile bool otaInProgress = false;

//==================================================
// AUTO BOOST（ランダム自動ブースト）
//==================================================
volatile unsigned long nextAutoBoost = 0;

//==================================================
// MQTT / ネットワーク設定
//==================================================
WiFiClient espClient;
PubSubClient client(espClient);

const char *mqtt_server = "192.168.***.***";
const char *topic_cmd = TOPIC_CMD;
const char *topic_state = TOPIC_STATE;

// 固定IP
IPAddress ip_local;
IPAddress gateway(192, 168, 31, 1);
IPAddress subnet(255, 255, 255, 0);
IPAddress dns(192, 168, 31, 1);

//==================================================
// ステッピングモーター制御
//==================================================

// ハーフステップ 8 シーケンス
int stepSeq[8][4] = {
    {1, 0, 0, 0},
    {1, 1, 0, 0},
    {0, 1, 0, 0},
    {0, 1, 1, 0},
    {0, 0, 1, 0},
    {0, 0, 1, 1},
    {0, 0, 0, 1},
    {1, 0, 0, 1}};

volatile int stepIndex = 0;
volatile int direction = 1;

const float baseInterval = 30000.0f; // 通常速度
volatile float currentInterval = baseInterval;
volatile float targetInterval = baseInterval;

// ---- BOOST 関連 ----
const float boostTarget = 4000.0f;
const unsigned long accelTime = 9000;
const unsigned long keepTime = 3000;
const unsigned long decelTime = 6000;

volatile bool boostRequested = false;
volatile int boostPhase = 0;
volatile unsigned long phaseStart = 0;
volatile float startIntervalForAccel = baseInterval;
volatile float startIntervalForDecel = baseInterval;

//==================================================
// SWEEP（高速回転＋スイープ音）
//==================================================
volatile bool sweepRequested = false;
volatile bool sweepRunning = false;
const unsigned long sweepDuration = 6000;

//==================================================
// イージング関数
//==================================================
float softerEase(float x)
{
  return x * x * (3.0f - 2.0f * x);
}

float ease(float x)
{
  return (1.0f - cosf(x * 3.1415926f)) * 0.5f;
}

//==================================================
// WiFi
//==================================================
void connectToWiFi()
{
  Serial.println("WiFi: configuring static IP...");

  ip_local.fromString(DEVICE_IP);
  WiFi.config(ip_local, gateway, subnet, dns);

  Serial.printf("WiFi STATIC IP → %s\n", DEVICE_IP);

  for (int i = 0; i < wifiCount; i++)
  {
    Serial.printf("Trying SSID: %s\n", ssids[i]);
    WiFi.begin(ssids[i], passwords[i]);

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 15000)
    {
      delay(300);
      Serial.print(".");
    }

    if (WiFi.status() == WL_CONNECTED)
    {
      Serial.printf("\nCONNECTED → %s\n", ssids[i]);
      Serial.print("IP: ");
      Serial.println(WiFi.localIP());
      return;
    }
  }

  Serial.println("\nWiFi connection failed → restart");
  ESP.restart();
}

//==================================================
// 状態を MQTT に JSON で publish
//==================================================
void publishState(const char *reason)
{
  if (!client.connected())
  {
    Serial.println("[STATE] MQTT not connected, skip publish");
    return;
  }

  char buf[192];
  snprintf(
      buf,
      sizeof(buf),
      "{\"reason\":\"%s\",\"current\":%.2f,\"target\":%.2f}",
      reason,
      currentInterval,
      targetInterval);

  client.publish(topic_state, buf);
  Serial.printf("[STATE] PUBLISH → %s\n", buf);
}

//==================================================
// MQTT コールバック
//==================================================
void mqttCallback(char *topic, byte *payload, unsigned int length)
{
  String msg;
  for (unsigned int i = 0; i < length; i++)
    msg += (char)payload[i];

  Serial.printf("[MQTT] %s : %s\n", topic, msg.c_str());

  if (msg == "trigger")
  {
    if (otaInProgress)
    {
      Serial.println("BOOST REQUEST IGNORED (OTA in progress)");
      publishState("trigger_ignored_ota");
      return;
    }
    boostRequested = true;
    Serial.println("BOOST REQUEST");
    publishState("trigger");
  }

  else if (msg == "sweep")
  {
    if (otaInProgress)
    {
      Serial.println("SWEEP REQUEST IGNORED (OTA in progress)");
      publishState("sweep_ignored_ota");
      return;
    }
    sweepRequested = true;
    Serial.println("SWEEP REQUEST");
    publishState("sweep");
  }

  else if (msg == "hold_fast")
  {
    // BOOST / SWEEP / 安全停止 / OTA中 は無視
    if (boostPhase != 0 || sweepRunning || safeRebootRequested || otaInProgress)
    {
      Serial.println("HOLD FAST REQUEST IGNORED (boost/sweep/safeReboot/OTA active)");
      publishState("hold_fast_ignored");
      return;
    }

    holdFastRequested = true;
    holdSlowRequested = false;

    float newTarget = currentInterval + holdFastStep;
    if (newTarget < intervalMinLimit)
      newTarget = intervalMinLimit;

    targetInterval = newTarget;
    Serial.printf("HOLD FAST → new target: %.2f\n", targetInterval);
    publishState("hold_fast");
  }

  else if (msg == "hold_slow")
  {
    if (boostPhase != 0 || sweepRunning || safeRebootRequested || otaInProgress)
    {
      Serial.println("HOLD SLOW REQUEST IGNORED (boost/sweep/safeReboot/OTA active)");
      publishState("hold_slow_ignored");
      return;
    }

    holdSlowRequested = true;
    holdFastRequested = false;

    float newTarget = currentInterval + holdSlowStep;
    if (newTarget > intervalMaxLimit)
      newTarget = intervalMaxLimit;

    targetInterval = newTarget;
    Serial.printf("HOLD SLOW → new target: %.2f\n", targetInterval);
    publishState("hold_slow");
  }

  else if (msg == "reboot")
  {
    if (otaInProgress)
    {
      Serial.println("MQTT: REBOOT REQUEST IGNORED (OTA in progress)");
      publishState("reboot_ignored_ota");
      return;
    }
    Serial.println("MQTT: REBOOT REQUEST");
    publishState("reboot");
    delay(100);
    ESP.restart();
  }

  else if (msg == "reboot_safe")
  {
    if (otaInProgress)
    {
      Serial.println("MQTT: SAFE REBOOT IGNORED (OTA in progress)");
      publishState("reboot_safe_ignored_ota");
      return;
    }

    Serial.println("MQTT: SAFE REBOOT REQUEST");
    safeRebootRequested = true;
    publishState("reboot_safe");

    // BOOST / SWEEP 停止方向へ
    boostRequested = false;
    boostPhase = 0;
    sweepRequested = false;
    sweepRunning = false;
    targetInterval = safeStopInterval;
  }
}

//==================================================
// MQTT 再接続
//==================================================
void reconnectMQTT()
{
  while (!client.connected())
  {
    Serial.print("MQTT reconnect...");
    if (client.connect(HOSTNAME))
    {
      Serial.println("OK");
      client.subscribe(topic_cmd);
    }
    else
    {
      Serial.println("fail");
      delay(2000);
    }
  }
}

//==================================================
// MQTT タスク
//==================================================
void MQTTTask(void *pv)
{
  for (;;)
  {
    if (!client.connected())
      reconnectMQTT();
    client.loop();
    vTaskDelay(1);
  }
}

//==================================================
// Auto Boost Task（5〜10秒ごとにランダムでBOOST）
//==================================================
void AutoBoostTask(void *pv)
{
  nextAutoBoost = millis() + random(5000, 10000); // 初回 5〜10秒

  for (;;)
  {
    if (!otaInProgress &&
        !safeRebootRequested &&
        !sweepRunning &&
        boostPhase == 0 &&
        !holdFastRequested &&
        !holdSlowRequested)
    {
      unsigned long now = millis();

      if (now >= nextAutoBoost)
      {
        Serial.println("AUTO BOOST TRIGGER");
        boostRequested = true;
        nextAutoBoost = now + random(5000, 10000); // 次回までの待機時間
      }
    }

    vTaskDelay(200 / portTICK_PERIOD_MS);
  }
}

//==================================================
// モーター制御タスク
//==================================================
void MotorTask(void *pv)
{
  unsigned long nextStep = micros();

  for (;;)
  {
    unsigned long now_us = micros();
    unsigned long now_ms = millis();

    // ---- sweep 開始 ----
    if (sweepRequested && !sweepRunning && !otaInProgress)
    {
      sweepRunning = true;
      sweepRequested = false;

      phaseStart = now_ms;
      startIntervalForAccel = currentInterval;
      targetInterval = boostTarget;

      Serial.println("SWEEP: MOTOR HIGH SPEED");
    }

    // ---- sweep 終了 ----
    if (sweepRunning)
    {
      if (now_ms - phaseStart >= sweepDuration)
      {
        sweepRunning = false;
        targetInterval = baseInterval;
        Serial.println("SWEEP: END, BACK TO NORMAL");
      }
    }

    // ---- BOOST 開始 ----
    if (boostRequested && boostPhase == 0 && !sweepRunning && !otaInProgress)
    {
      boostPhase = 1;
      phaseStart = now_ms;
      startIntervalForAccel = currentInterval;

      Serial.println("BOOST: ACCEL");
    }

    // ---- BOOST 加速 ----
    if (boostPhase == 1)
    {
      float t = (now_ms - phaseStart) / (float)accelTime;
      if (t > 1.0f)
        t = 1.0f;

      float e = softerEase(t);
      targetInterval = startIntervalForAccel * (1 - e) + boostTarget * e;

      if (t >= 1.0f)
      {
        boostPhase = 2;
        phaseStart = now_ms;
        Serial.println("BOOST: KEEP");
      }
    }

    // ---- BOOST KEEP ----
    else if (boostPhase == 2)
    {
      targetInterval = boostTarget + 1000.0f;

      if (now_ms - phaseStart >= keepTime)
      {
        boostPhase = 3;
        phaseStart = now_ms;
        startIntervalForDecel = currentInterval;
        Serial.println("BOOST: DECEL");
      }
    }

    // ---- BOOST 減速 ----
    else if (boostPhase == 3)
    {
      float t = (now_ms - phaseStart) / (float)decelTime;
      if (t > 1.0f)
        t = 1.0f;

      float e = ease(t);
      targetInterval = startIntervalForDecel * (1 - e) + baseInterval * e;

      if (t >= 1.0f)
      {
        boostPhase = 0;
        boostRequested = false;
        Serial.println("BOOST: END");
      }
    }

    // ---- ステップ実行 ----
    if (now_us >= nextStep)
    {
      nextStep += (unsigned long)currentInterval;

      stepIndex = (stepIndex + direction + 8) % 8;

      digitalWrite(IN1, stepSeq[stepIndex][0]);
      digitalWrite(IN2, stepSeq[stepIndex][1]);
      digitalWrite(IN3, stepSeq[stepIndex][2]);
      digitalWrite(IN4, stepSeq[stepIndex][3]);
    }

    // ---- 安全停止（自動再起動 / MQTT safe reboot 用） ----
    if (safeRebootRequested && !otaInProgress)
    {
      boostRequested = false;
      boostPhase = 0;
      sweepRequested = false;
      sweepRunning = false;

      targetInterval = safeStopInterval;

      if (fabsf(currentInterval - safeStopInterval) < 50.0f)
      {
        Serial.println("SAFE STOP COMPLETE → REBOOT");
        publishState("safe_reboot_done");
        vTaskDelay(300 / portTICK_PERIOD_MS);
        ESP.restart();
      }
    }

    // ---- 速度補間 ----
    float alpha = (boostPhase == 1 ? 0.015f : 0.03f);
    currentInterval = currentInterval * (1 - alpha) + targetInterval * alpha;

    vTaskDelay(1);
  }
}

//==================================================
// Buzzer Task （SWEEP 対応）
//==================================================
void BuzzerTask(void *pv)
{
  unsigned long nextBeep = millis();

  for (;;)
  {
    unsigned long now = millis();

    if (otaInProgress)
    {
      ledcWrite(BUZZER_CHANNEL, 0);
      vTaskDelay(10 / portTICK_PERIOD_MS);
      continue;
    }

    // ---- sweep 時は専用スイープ音 ----
    if (sweepRunning)
    {
      unsigned long elapsed = now - phaseStart;
      float t = (float)elapsed / (float)sweepDuration;
      if (t > 1.0f)
        t = 1.0f;

      int freq = 8000 + (int)(10000 * t); // 8k → 18k
      int volume = 500;

      ledcSetup(BUZZER_CHANNEL, freq, BUZZER_RES);
      ledcWrite(BUZZER_CHANNEL, volume);

      vTaskDelay(5 / portTICK_PERIOD_MS);
      continue;
    }

    // ---- 通常ランダム音 ----
    if (now >= nextBeep)
    {
      int freq = random(14000, 18000);
      int volume = random(200, 800);

      ledcSetup(BUZZER_CHANNEL, freq, BUZZER_RES);
      ledcWrite(BUZZER_CHANNEL, volume);

      vTaskDelay(random(1, 50) / portTICK_PERIOD_MS);
      ledcWrite(BUZZER_CHANNEL, 0);

      nextBeep = now + random(1, 2400);
    }

    vTaskDelay(2);
  }
}

//==================================================
// Reboot Task（3〜5分のランダム周期で自動再起動）
//==================================================
void RebootTask(void *pv)
{
  unsigned long nextReboot = millis() + random(180000, 300000); // 3〜5分

  for (;;)
  {
    if (otaInProgress)
    {
      vTaskDelay(1000 / portTICK_PERIOD_MS);
      continue;
    }

    unsigned long now = millis();

    if (now >= nextReboot && !safeRebootRequested)
    {
      Serial.println("\n=== AUTO SAFE REBOOT ===");
      safeRebootRequested = true;
      publishState("auto_safe_reboot");

      nextReboot = now + random(180000, 300000);
    }

    vTaskDelay(1000 / portTICK_PERIOD_MS);
  }
}

//==================================================
// SETUP
//==================================================
void setup()
{
  Serial.begin(115200);
  randomSeed(esp_random());

  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT);
  pinMode(IN4, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  ledcSetup(BUZZER_CHANNEL, BUZZER_BASEFREQ, BUZZER_RES);
  ledcAttachPin(BUZZER_PIN, BUZZER_CHANNEL);
  ledcWrite(BUZZER_CHANNEL, 0);

  connectToWiFi();

  client.setServer(mqtt_server, 1883);
  client.setCallback(mqttCallback);

  ArduinoOTA.setHostname(HOSTNAME);

  ArduinoOTA.onStart([]()
                     {
    otaInProgress        = true;
    safeRebootRequested  = false;
    holdFastRequested    = false;
    holdSlowRequested    = false;
    boostRequested       = false;
    sweepRequested       = false;
    sweepRunning         = false;
    Serial.println("OTA START — auto reboot disabled"); });

  ArduinoOTA.onEnd([]()
                   {
    Serial.println("OTA END — auto reboot enabled");
    otaInProgress = false; });

  ArduinoOTA.begin();
  Serial.println("OTA Ready.");

  xTaskCreatePinnedToCore(MotorTask, "motor", 4096, NULL, 2, NULL, 1);
  xTaskCreatePinnedToCore(BuzzerTask, "buzzer", 2048, NULL, 1, NULL, 0);
  xTaskCreatePinnedToCore(MQTTTask, "mqtt", 4096, NULL, 1, NULL, 0);
  xTaskCreatePinnedToCore(RebootTask, "reboot", 2048, NULL, 1, NULL, 0);
  xTaskCreatePinnedToCore(AutoBoostTask, "auto_boost", 2048, NULL, 1, NULL, 0);
}

//==================================================
// LOOP
//==================================================
void loop()
{
  ArduinoOTA.handle();
  delay(10);
}
