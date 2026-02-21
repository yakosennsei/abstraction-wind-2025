import paho.mqtt.client as mqtt

BROKER = "localhost"
TOPIC_IN = "video/play"
TOPIC_OUT = "cmd/video"

def on_message(client, userdata, msg):
    payload = msg.payload.decode()
    print("received:", payload)

    # ??????2????????
    client.publish(TOPIC_OUT, payload)

client = mqtt.Client()
client.on_message = on_message

client.connect(BROKER, 1883, 60)
client.subscribe(TOPIC_IN)

client.loop_forever()
