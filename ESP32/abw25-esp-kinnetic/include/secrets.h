// secrets.h （このファイルは.gitignoreに追加！）
#ifndef SECRETS_H
#define SECRETS_H

// ======== Wi-Fi設定（複数登録） ========
const char *ssids[] = {"YOUR_SSID", "YOUR_SSID", "YOUR_SSID"};
const char *passwords[] = {"PASSWORD", "PASSWORD", "PASSWORD"};
const int wifiCount = sizeof(ssids) / sizeof(ssids[0]);

// ======== OTA設定 ========
// const char *hostname = "esp32_stepper_buzzer_ota";
const char *hostname = HOSTNAME;

// ======== IP設定（任意） ========
// const char *upload_ip = "192.168.0.134";

#endif
