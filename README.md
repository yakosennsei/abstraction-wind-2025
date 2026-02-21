Kinetic Module Control System

【1. ディレクトリ構成】

ESP32/
PlatformIOで開発したキネティックモジュール制御用のソースコードを格納。
MQTTで受信した信号に応じてモーターやアクチュエータを駆動する。

raspi-client/
展示用の映像再生クライアント。
MQTTの子機として動作し、親機からのメッセージを受信して動画を再生／停止する。

主なファイル：
client.py

raspi-host/
システムの中核となるホスト側プログラム。

機能：
・蝋燭映像の解析（炎の揺らぎ検出）
・解析結果をMQTTで送信
・MQTTブローカーの起動

主なファイル：
grid_test_mqtt.py （映像解析＋ESP32制御）
broker.py （MQTTブローカー起動）
mov-analysis/ （映像解析関連コード）
mqtt-broker/ （MQTT関連コード）

【2. システム起動手順】

■ 0. 事前準備

・raspi-host（親機）と raspi-client（子機）を同一Wi-Fiネットワークに接続
・MQTT（mosquitto 等）をインストールしておく

■ 1. 各デバイスへコードを配置

・ESP32
・raspi-host
・raspi-client

■ 2. raspi-client 起動

python3 client.py

MQTTメッセージ待機状態になる。

■ 3. raspi-host 映像解析プログラム起動

python3 grid_test_mqtt.py

蝋燭映像を解析し、炎の揺らぎに応じた制御信号を送信する。

■ 4. raspi-host MQTTブローカー起動

python3 broker.py

MQTT通信を開始する。

■ 5. 動画再生トリガー送信

再生開始：
mosquitto_pub -t video/play -m play

再生停止：
mosquitto_pub -t video/play -m stop

raspi-host と raspi-client の動画再生が同期される。