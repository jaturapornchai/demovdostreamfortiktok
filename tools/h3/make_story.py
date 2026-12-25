# ให้ MiniMax H3 ใน ComfyUI บนเครื่องนี้ถ่ายเรื่องของพิธีกรสมมติตามบทใน stories.json
# ทุกตอนเริ่มและจบที่ท่าเดียวกับ shop/host.jpg จึงสลับลำดับแล้ววนได้ ในตอนเดียวกันแต่ละช่วงเริ่มจากภาพท้ายของช่วงก่อน ท่าทางจึงไม่สะดุด
# เปิด start_comfy.cmd ทิ้งไว้ก่อน ผลอยู่ที่ shop/film/<ตอน>.mp4 ถ่ายค้างแล้วสั่งใหม่จะทำต่อจากช่วงที่เสร็จ
# ใช้: python make_story.py <โฟลเดอร์งาน> <จำนวนขั้น: 4 = เร็ว, 20 = ละเอียด> <seed> [ชื่อตอน...]
import json
import shutil
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

import numpy as np

HOST = "http://127.0.0.1:8199"
HERE = Path(__file__).resolve().parent
SHOP = HERE.parents[1] / "shop"
W, H = 512, 896  # สัดส่วน 4:7 เท่า host.jpg จึงไม่ถูกตัดขอบ
FRAMES = 243     # ต่อช่วง ต้องเป็น 17k + 5 และโมเดลสอนมาที่ 124-362
SHARED = 22      # เฟรมที่ช่วงถัดไปเริ่มซ้ำกับท้ายช่วงก่อน ต้องเป็น 17k + 5


def call(path, body=None):
    data = json.dumps(body).encode() if body is not None else None
    request = urllib.request.Request(HOST + path, data, {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(request, timeout=30))


def wait_for(job):
    """รอจนถ่ายเสร็จ การ์ดจอไม่ว่างทำให้ ComfyUI ตอบช้าเกินเวลาได้ จึงถามใหม่ แต่ถ้า ComfyUI ปิดไปแล้วให้ล้ม"""
    while True:
        try:
            done = call(f"/history/{job}")
            if job in done:
                return done[job]["status"]
        except TimeoutError:
            pass
        time.sleep(3)


def read(path, *options):
    raw = subprocess.run(["ffmpeg", "-v", "error", *options, "-i", str(path), "-vf", f"scale={W}:{H}:flags=area", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
    return np.frombuffer(raw, np.uint8).reshape(-1, H, W, 3)


def write(path, frames, crf, layout):
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}", "-r", "24", "-i", "-",
                    "-vf", f"scale=out_color_matrix=bt709:out_range=tv,format={layout}", "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709",
                    "-c:v", "libx264", "-crf", str(crf), "-movflags", "+faststart", str(path)], input=frames.tobytes(), check=True)


def graph(prompt, folder, steps, seed, tail, last):
    def node(kind, **inputs):
        return {"class_type": kind, "inputs": inputs}

    model = ["lora", 0] if steps <= 8 else ["unet", 0]
    nodes = {
        "host": node("LoadImage", image="host.jpg"),
        "product": node("LoadImage", image="tumbler.jpg"),
        "unet": node("UNETLoader", unet_name="minimax_h3_ref2va_pruned_int8_convrot.safetensors", weight_dtype="default"),
        "clip": node("CLIPLoader", clip_name="qwen3vl_32b_minimax_h3_nvfp4_awq.safetensors", type="minimax", device="default"),
        "vae": node("VAELoader", vae_name="minimax_h3_video_vae_int8_convrot.safetensors"),
        "avae": node("VAELoader", vae_name="minimax_h3_audio_vae_fp32.safetensors"),
        "ref": node("MiniMaxH3ReferenceToVideo", clip=["clip", 0], vae=["vae", 0], audio_vae=["avae", 0], prompt=prompt, width=W, height=H, length=FRAMES, ref_image_size="match",
                    **{"ref_images.ref_image_0": ["host", 0], "ref_images.ref_image_1": ["product", 0]}),
        "noise": node("RandomNoise", noise_seed=seed),
        "pick": node("KSamplerSelect", sampler_name="res_multistep"),
        "sigmas": node("BasicScheduler", model=model, scheduler="simple", steps=steps, denoise=1.0),
        "frames": node("VAEDecode", samples=["sample", 0], vae=["vae", 0]),
        "save": node("SaveImage", images=["frames", 0], filename_prefix=f"{folder}/f"),
    }
    if steps <= 8:
        nodes["lora"] = node("LoraLoaderModelOnly", model=["unet", 0], lora_name="minimax_h3_ref2v_turbo_4step_v0.1_comfyui_bf16.safetensors", strength_model=1.0)
    start = ["host", 0]
    if tail:
        nodes["tail"] = node("LoadVideo", file=tail)
        nodes["tail_frames"] = node("GetVideoComponents", video=["tail", 0])
        start = ["tail_frames", 0]
    # โมเดลสร้างเสียงคู่กับภาพแล้วขยับปากตามเสียงนั้น ล็อกให้เงียบทั้งช่วงปากจึงปิดอยู่
    nodes["silence"] = node("EmptyAudio", duration=FRAMES / 24, sample_rate=32000, channels=2)
    nodes["quiet"] = node("MiniMaxH3AddGuide", positive=["ref", 0], audio_vae=["avae", 0], latent=["ref", 1], audio=["silence", 0], frame_idx=0)
    guided = "quiet"
    for name, image, at in [("begin", start, 0)] + ([("end", ["host", 0], -1)] if last else []):
        nodes[name] = node("MiniMaxH3AddGuide", positive=[guided, 0], vae=["vae", 0], latent=["ref", 1], image=image, frame_idx=at)
        guided = name
    nodes["guide"] = node("BasicGuider", model=model, conditioning=[guided, 0])
    nodes["sample"] = node("SamplerCustomAdvanced", noise=["noise", 0], guider=["guide", 0], sampler=["pick", 0], sigmas=["sigmas", 0], latent_image=["ref", 1])
    return nodes


def matched(frames, still):
    """ปรับสีทุกเฟรมให้ฉากหลังที่ไม่มีใครบังเท่าภาพนิ่ง ช่วงที่ต่อกันหลายช่วงจึงไม่ค่อยๆ มืดลง"""
    corner = np.zeros((H, W), bool)
    corner[: H // 4, : W // 4] = corner[: H // 4, W * 4 // 5 :] = True
    shift = np.stack([np.median(still[corner].astype(np.float32) - frame[corner], axis=0) for frame in frames])
    kernel = np.ones(9) / 9
    smooth = np.stack([np.convolve(np.pad(shift[:, c], 4, mode="edge"), kernel, "valid") for c in range(3)], axis=1)
    return np.stack([np.clip(frame + s + 0.5, 0, 255).astype(np.uint8) for frame, s in zip(frames, smooth.astype(np.float32))])


def shoot(work, name, prompt, steps, seed, tail, last):
    folder = work / "output" / name
    if len(list(folder.glob("*.png"))) != FRAMES:
        shutil.rmtree(folder, ignore_errors=True)
        begun = time.time()
        job = call("/prompt", {"prompt": graph(prompt, name, steps, seed, tail, last)})["prompt_id"]
        status = wait_for(job)
        if status["status_str"] != "success":
            raise SystemExit(name + " ไม่สำเร็จ: " + json.dumps(status["messages"][-1], ensure_ascii=False)[:1500])
        print(name, f"{time.time() - begun:.0f} วินาที", flush=True)
    return read(folder / "f_%05d_.png", "-start_number", "1")


def film(book, work, chapter, steps, seed, still):
    """ถ่ายหนึ่งตอนแล้วต่อทุกช่วงเป็นไฟล์เดียว"""
    actions, film = book["chapters"][chapter], None
    for i, action in enumerate(actions):
        name, last = f"{chapter}_{i + 1}_{steps}_{seed}", i + 1 == len(actions)
        words = [book["keep"], book["shot"], "CUT 1: " + action]
        words += [book["ending"]] if last else []
        words += [book["manner"]] + ([] if any("tumbler" in each for each in actions) else [book["without"]])
        tail = None
        if film is not None:
            tail = f"{name}_tail.mp4"
            write(work / "input" / tail, film[-SHARED:], 1, "yuv444p")
        frames = matched(shoot(work, name, "\n".join(words), steps, seed + i, tail, last), still)
        if film is None:
            film = frames
            continue
        mix = np.linspace(0, 1, SHARED)[:, None, None, None]
        joint = (film[-SHARED:] * (1 - mix) + frames[:SHARED] * mix + 0.5).astype(np.uint8)
        print("  รอยต่อ", round(float(np.abs(film[-SHARED:].astype(float) - frames[:SHARED]).mean()), 2), flush=True)
        film = np.concatenate([film[:-SHARED], joint, frames[SHARED:]])
    target = SHOP / "film" / f"{chapter}.mp4"
    target.parent.mkdir(exist_ok=True)
    write(target, film, 14, "yuv420p")
    ends = [round(float(np.abs(film[i].astype(float) - still).mean()), 2) for i in (0, -1)]
    print(f"{chapter}: {len(film)} เฟรม ต่างจากภาพนิ่งที่หัว/ท้าย {ends}", flush=True)


def main():
    work, steps, seed = Path(sys.argv[1]).resolve(), int(sys.argv[2]), int(sys.argv[3])
    book = json.loads((HERE / "stories.json").read_text(encoding="utf-8"))
    for picture in ("host.jpg", "tumbler.jpg"):
        shutil.copy(SHOP / picture, work / "input" / picture)
    still = read(SHOP / "host.jpg")[0]
    for chapter in sys.argv[4:] or book["chapters"]:
        film(book, work, chapter, steps, seed, still)


main()
