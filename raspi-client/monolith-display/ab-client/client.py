import os
import paho.mqtt.client as mqtt

BROKER = "192.168.***.***"  # ??????IP
TOPIC = "cmd/video"
VIDEO_PATH = "/home/pi/Desktop/ab-fire-0.mp4"


def play_video_loop():
    os.system("pkill mpv")
    cmd = f'mpv --loop=inf --fullscreen --no-osd-bar "{VIDEO_PATH}" &'
    os.system(cmd)
    print("MPV LOOP STARTED")


def stop_video():
    os.system("pkill mpv")
    print("STOP")


def on_message(client, userdata, msg):
    cmd = msg.payload.decode()
    print("CMD:", cmd)

    if cmd == "play":
        play_video_loop()

    elif cmd == "stop":
        stop_video()


client = mqtt.Client()
client.on_message = on_message

client.connect(BROKER, 1883, 60)
client.subscribe(TOPIC)

print("Listening for commands...")
client.loop_forever()
