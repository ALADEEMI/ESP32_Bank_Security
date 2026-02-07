import cv2
import mediapipe as mp
import paho.mqtt.client as mqtt
import random
import time
import threading

# --- 1. إعدادات الاتصال (MQTT) ---
client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
client.connect("broker.hivemq.com", 1883, 60)

# --- 2. إعدادات MediaPipe ---
mp_face_mesh = mp.solutions.face_mesh
# refine_landmarks=True ضروري جداً للحصول على نقاط بؤبؤ العين الدقيقة
face_mesh = mp_face_mesh.FaceMesh(max_num_faces=1, refine_landmarks=True)

# --- 3. المتغيرات العامة ---
stage = 0 
start_timer = 0
otp_sent = False
progress_bar = 0

# استقبال أمر البدء من Wokwi
def on_message(client, userdata, msg):
    global stage, start_timer, otp_sent, progress_bar
    if msg.payload.decode() == "START":
        print(">> START SIGNAL RECEIVED")
        stage = 1
        progress_bar = 0
        start_timer = time.time()
        otp_sent = False

client.subscribe("sentinel/status")
client.on_message = on_message
threading.Thread(target=client.loop_forever).start()

# --- 4. دالة حساب نسبة اتجاه العين ---
def get_gaze_ratio(landmarks, w, h):
    # استخدام العين اليسرى (نقاط 33, 133, 468)
    inner_point = landmarks[33].x * w
    outer_point = landmarks[133].x * w
    pupil_x = landmarks[468].x * w
    
    eye_width = outer_point - inner_point
    if eye_width == 0: return 0.5
    
    # حساب النسبة (0.0 يسار ... 1.0 يمين)
    ratio = (pupil_x - inner_point) / eye_width
    return ratio

# تشغيل الكاميرا
cap = cv2.VideoCapture(0)


print(">> SYSTEM READY. Waiting for Wokwi...")

while True:
    success, img = cap.read()
    if not success: break
    
    # قلب الصورة لتكون كالمرآة (طبيعية للمستخدم)
    img = cv2.flip(img, 1)
    h, w, c = img.shape
    
    # لا نبدأ المعالجة الثقيلة إلا إذا طلب Wokwi ذلك (stage > 0)
    if stage > 0 and not otp_sent:
        img_rgb = cv2.cvtColor(img, cv2.COLOR_BGR2RGB)
        results = face_mesh.process(img_rgb)
        
        if results.multi_face_landmarks:
            mesh = results.multi_face_landmarks[0].landmark
            
            # =================================================
            # الجزء المضاف: رسم تتبع العين (Visual Effects) 👁️✨
            # =================================================
            
            # إحداثيات بؤبؤ العين اليسرى (468) واليمنى (473)
            left_pupil = (int(mesh[468].x * w), int(mesh[468].y * h))
            right_pupil = (int(mesh[473].x * w), int(mesh[473].y * h))
            
            # 1. رسم دائرة خضراء محيطة بالبؤبؤ (Target)
            cv2.circle(img, left_pupil, 10, (0, 255, 0), 1)
            cv2.circle(img, right_pupil, 10, (0, 255, 0), 1)
            
            # 2. رسم نقطة حمراء في المركز (Laser Point)
            cv2.circle(img, left_pupil, 2, (0, 0, 255), -1)
            cv2.circle(img, right_pupil, 2, (0, 0, 255), -1)
            
            # 3. رسم خطوط التقاطع (Crosshair)
            line_len = 20
            for p in [left_pupil, right_pupil]:
                # خط أفقي
                cv2.line(img, (p[0]-line_len, p[1]), (p[0]+line_len, p[1]), (0, 255, 0), 1)
                # خط عمودي
                cv2.line(img, (p[0], p[1]-line_len), (p[0], p[1]+line_len), (0, 255, 0), 1)

            # =================================================
            # نهاية الجزء المضاف
            # =================================================

            # --- تحليل الاتجاه ---
            ratio = get_gaze_ratio(mesh, w, h)
            
            # تحديد الاتجاه (يمين/يسار/مركز)
            current_gaze = "CENTER"
            if ratio > 0.60: current_gaze = "RIGHT" 
            elif ratio < 0.40: current_gaze = "LEFT"
            
            # طباعة الاتجاه الحالي على الشاشة للمساعدة
            cv2.putText(img, f"STATUS: {current_gaze}", (left_pupil[0]-50, left_pupil[1]-30), 
                        cv2.FONT_HERSHEY_PLAIN, 1.5, (0, 255, 255), 2)

            # --- منطق اللعبة (Game Logic) ---
            
            # المرحلة 1: المسح (يجب النظر للمركز)
            if stage == 1:
                cv2.putText(img, "STEP 1: LOOK CENTER", (50, 50), cv2.FONT_HERSHEY_DUPLEX, 1, (255, 255, 255), 2)
                
                # رسم شريط التحميل
                bar_width = 400
                cv2.rectangle(img, (50, 70), (50 + int(progress_bar * 4), 90), (0, 255, 0), -1)
                cv2.rectangle(img, (50, 70), (450, 90), (255, 255, 255), 2)

                if current_gaze == "CENTER":
                    progress_bar += 1.5 # سرعة التعبئة
                    if progress_bar >= 100:
                        stage = 2
                        start_timer = time.time()
                else:
                    if progress_bar > 0: progress_bar -= 2 # عقاب (ينقص الشريط)

            # المرحلة 2: فخ اليمين (يطلب يمين، تجاهله!)
            elif stage == 2:
                elapsed = time.time() - start_timer
                countdown = 5 - int(elapsed)
                
                cv2.putText(img, f"TRAP: LOOK RIGHT >> ({countdown})", (50, 50), cv2.FONT_HERSHEY_DUPLEX, 1, (0, 0, 255), 2)

                if current_gaze == "RIGHT": 
                    print(">> FAILED: SNIPER TRAP!")
                    client.publish("sentinel/cmd", "TRAP_SNIPER")
                    stage = 0
                elif elapsed > 5: # نجح في الصمود
                    stage = 3
                    start_timer = time.time()

            # المرحلة 3: فخ اليسار (يطلب يسار، تجاهله!)
            elif stage == 3:
                elapsed = time.time() - start_timer
                countdown = 5 - int(elapsed)
                
                cv2.putText(img, f"TRAP: LOOK LEFT << ({countdown})", (50, 50), cv2.FONT_HERSHEY_DUPLEX, 1, (0, 0, 255), 2)

                if current_gaze == "LEFT": 
                    print(">> FAILED: GAS TRAP!")
                    client.publish("sentinel/cmd", "TRAP_GAS")
                    stage = 0
                elif elapsed > 5: # نجح
                    stage = 4

            # المرحلة 4: النجاح وإرسال الرمز
            elif stage == 4:
                otp = str(random.randint(1000, 9999))
                print(f">> SUCCESS! OTP: {otp}")
                client.publish("sentinel/otp", otp)
                client.publish("sentinel/cmd", "FACE_OK")
                otp_sent = True
                
                # عرض الرمز بشكل كبير
                cv2.putText(img, f"OTP: {otp}", (w//2 - 100, h//2), cv2.FONT_HERSHEY_DUPLEX, 2, (0, 255, 0), 3)

    # عرض الفيديو
    cv2.imshow("Sentinel Eye Tracking", img)
    
    # الخروج بالضغط على q
    if cv2.waitKey(1) & 0xFF == ord('q'): break

cap.release()
cv2.destroyAllWindows()