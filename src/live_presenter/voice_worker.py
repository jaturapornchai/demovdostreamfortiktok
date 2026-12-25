# ข้อความ -> เสียงผู้หญิงไทย ด้วย OmniVoice เปิดค้างไว้ตลอดโปรแกรม
# ใช้: python voice_worker.py <ไฟล์เสียงต้นแบบ.wav>   (voice.cpp เป็นผู้เรียก)
# รับ: หนึ่งบรรทัด JSON ต่อหนึ่งประโยค {"text": "..."}
# ส่ง: int32 สองตัว [จำนวนเสียง 24 kHz, จำนวนเสียง 16 kHz] ตามด้วย int16 24 kHz และ float32 16 kHz
#      เมื่อพร้อมส่ง [0, 0] หนึ่งครั้ง และ [-1, 0] เมื่อประโยคนั้นทำไม่ได้
import ctypes
import json
import os
import struct
import sys

out = os.fdopen(os.dup(1), 'wb')
os.dup2(2, 1)  # ไลบรารีพิมพ์ลง stdout ได้ ย้ายไป stderr ไม่ให้ปนกับเสียง
os.environ['HF_HUB_OFFLINE'] = '1'

import numpy as np  # noqa: E402
import torch  # noqa: E402
from omnivoice import OmniVoice  # noqa: E402
from omnivoice.models.omnivoice import OmniVoiceGenerationConfig  # noqa: E402
from scipy.signal import resample_poly  # noqa: E402

REFERENCE_TEXT = 'สวัสดีค่ะ ยินดีต้อนรับเข้าสู่ไลฟ์ของร้านเรา มีอะไรสอบถามได้เลยนะคะ'
RATE = 24000
LOUDNESS = 0.11  # RMS ของช่วงที่มีเสียง ทุกประโยคจึงดังเท่ากัน


def tidy(wave):
    """ตัดความเงียบหัวท้าย แล้วปรับให้ดังเท่ากันทุกประโยค"""
    frame = RATE // 100
    levels = np.sqrt((wave[:len(wave) // frame * frame].reshape(-1, frame) ** 2).mean(1))
    heard = np.flatnonzero(levels > 0.03 * levels.max())
    start, end = max(heard[0] - 4, 0) * frame, (heard[-1] + 13) * frame
    wave = wave[start:end] * LOUDNESS / np.sqrt((levels[heard] ** 2).mean())
    wave = np.tanh(wave * 0.9) / 0.9 if np.abs(wave).max() > 0.95 else wave
    fade = np.linspace(0, 1, 2 * frame, dtype=np.float32)
    wave[:len(fade)] *= fade
    wave[-len(fade):] *= fade[::-1]
    return np.clip(wave, -1, 1).astype(np.float32)


def hurry():
    """ขอให้ Windows จัดคิวการ์ดจอให้เสียงก่อนตัววาดหน้า ซึ่งใช้การ์ดเต็มตลอดเวลา"""
    kernel, gdi = ctypes.WinDLL('kernel32'), ctypes.WinDLL('gdi32')
    kernel.GetCurrentProcess.restype = ctypes.c_void_p
    above_normal = 3
    result = gdi.D3DKMTSetProcessSchedulingPriorityClass(ctypes.c_void_p(kernel.GetCurrentProcess()), above_normal)
    print('ลำดับการ์ดจอ:', hex(result & 0xffffffff), file=sys.stderr, flush=True)


def main():
    hurry()
    model = OmniVoice.from_pretrained('hotdogs/omnivoice-thai', device_map='cuda:0', dtype=torch.float16)
    prompt = model.create_voice_clone_prompt(ref_audio=sys.argv[1], ref_text=REFERENCE_TEXT)
    settings = OmniVoiceGenerationConfig(num_step=8, guidance_scale=2.2)  # 12 รอบช้ากว่า 1.6 เท่า แต่ฟังชัดเท่ากัน

    def say(text):
        torch.manual_seed(7007)
        return tidy(np.asarray(model.generate(text=text, language='th', generation_config=settings, voice_clone_prompt=prompt)[0], dtype=np.float32).squeeze())

    say('ทดสอบเสียงค่ะ')  # ครั้งแรกช้ากว่าปกติ
    out.write(struct.pack('<ii', 0, 0))
    out.flush()
    for line in sys.stdin.buffer:
        try:
            wave = say(json.loads(line)['text'])
            ear = resample_poly(wave, 2, 3).astype('<f4')
            out.write(struct.pack('<ii', len(wave), len(ear)) + (wave * 32767).astype('<i2').tobytes() + ear.tobytes())
        except Exception as error:  # ประโยคเดียวพังไม่ควรทำให้ไลฟ์หยุด
            print('ทำเสียงไม่ได้:', error, file=sys.stderr, flush=True)
            out.write(struct.pack('<ii', -1, 0))
        out.flush()


main()
