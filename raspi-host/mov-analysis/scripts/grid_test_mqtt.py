import cv2
import numpy as np
import json
import os
import time
import paho.mqtt.client as mqtt

# ===========================================================
# ??
# ===========================================================
GRID_W = 20
GRID_H = 20
VIDEO = "/home/pi/Desktop/ab-fire-0.mp4"

H_LO, H_HI = 10, 25
S_MIN = 50
V_MIN = 50

FILTER_COLOR = (255, 0, 255)
SAVE_FILE = "grid_selection.json"

MQTT_HOST = "192.168.***.***"
MQTT_PORT = 1883

# ===========================================================
# MQTT
# ===========================================================
client = mqtt.Client()
try:
    client.connect(MQTT_HOST, MQTT_PORT, 60)
    print("MQTT connected")
except:
    print("MQTT connection failed")


# ===========================================================
# JSON ????????????
# ===========================================================
selected_cells = []
if os.path.exists(SAVE_FILE):
    try:
        with open(SAVE_FILE, "r") as f:
            selected_cells = [int(v) for v in json.load(f)]
    except:
        selected_cells = []

# ??? ? 1?36 ?????
cell_order = {c: i + 1 for i, c in enumerate(selected_cells)}

active_cells = set()

# ===========================================================
# ??????
# ===========================================================
def mouse_callback(event, x, y, flags, param):
    global selected_cells, cell_order, out, cell_w, cell_h

    if event == cv2.EVENT_LBUTTONDOWN:
        gx = x // cell_w
        gy = y // cell_h
        idx = gy * GRID_W + gx

        if idx in selected_cells:
            selected_cells.remove(idx)
        else:
            selected_cells.append(idx)

        cell_order = {c: i + 1 for i, c in enumerate(selected_cells)}
        print("Selected:", selected_cells)

cv2.namedWindow("grid")
cv2.setMouseCallback("grid", mouse_callback)



# ===========================================================
# ??????
# ===========================================================
def expand_fire_cells(active):
    expanded = set()

    for idx in active:
        gx = idx % GRID_W
        gy = idx // GRID_W

        for dy in [-1,0,1]:
            for dx in [-1,0,1]:
                nx = gx + dx
                ny = gy + dy

                if 0 <= nx < GRID_W and 0 <= ny < GRID_H:
                    expanded.add(ny * GRID_W + nx)

    return expanded

# ===========================================================
# MQTT publish
# ===========================================================
def send_all_messages():
    for esp_id in range(1, 37):
        target_idx = None
        for c, order in cell_order.items():
            if order == esp_id:
                target_idx = c
                break

        if target_idx is None:
            continue

        topic = f"motor/esp{esp_id}/cmd"
        msg = "hold_fast" if target_idx in active_cells else "hold_slow"

        client.publish(topic, msg)
        print(f"{topic} : {msg}")

# ===========================================================
# ??????GUI?????? = ???????
# ===========================================================
cap = cv2.VideoCapture(VIDEO)

last_send = time.time()

while True:
    ret, frame = cap.read()
    if not ret:
        cap.set(cv2.CAP_PROP_POS_FRAMES, 0)
        continue

    h, w, _ = frame.shape
    cell_w = w // GRID_W
    cell_h = h // GRID_H

    hsv = cv2.cvtColor(frame, cv2.COLOR_BGR2HSV)

    active_cells = set()
    out = frame.copy()



    # ========= ?????? =========
    for gy in range(GRID_H):
        for gx in range(GRID_W):
            idx = gy * GRID_W + gx

            x1 = gx * cell_w
            y1 = gy * cell_h
            x2 = x1 + cell_w
            y2 = y1 + cell_h

            cx = x1 + cell_w // 2
            cy = y1 + cell_h // 2

            h_val, s_val, v_val = hsv[cy, cx]

            # ???
            is_fire = (H_LO <= h_val <= H_HI) and (s_val >= S_MIN) and (v_val >= V_MIN)
            if is_fire:
                active_cells.add(idx)
                cv2.rectangle(out, (x1, y1), (x2, y2), FILTER_COLOR, -1)

            # ?????
            cv2.rectangle(out, (x1, y1), (x2, y2), (0,255,0), 1)

            # ????
            if idx in selected_cells:
                cv2.rectangle(out, (x1,y1),(x2,y2),(0,255,255), 3)
                cv2.putText(out, str(cell_order[idx]),
                            (x1+5, y1+20),
                            cv2.FONT_HERSHEY_SIMPLEX,
                            0.5, (0,255,255), 2)

    # ????
    active_cells = expand_fire_cells(active_cells)

    # MQTT???1????
    if time.time() - last_send > 1:
        send_all_messages()
        last_send = time.time()

    cv2.imshow("grid", out)
    key = cv2.waitKey(1) & 0xFF

    if key == ord('s'):
        with open(SAVE_FILE, "w") as f:
            json.dump(selected_cells, f)
        print("Saved:", selected_cells)

    if key == ord('r'):
        selected_cells = []
        cell_order = {}
        print("Reset")

    if key == ord('q'):
        break

cap.release()
cv2.destroyAllWindows()