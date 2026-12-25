# ดาวน์โหลดโมเดลและตัวรันโมเดลแบบล็อกรุ่น พร้อมตรวจ checksum
# ใช้: cmake -P cmake/fetch_deps.cmake   (ไฟล์ที่ถูกต้องอยู่แล้วจะไม่โหลดซ้ำ)
cmake_minimum_required(VERSION 3.23)
get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

function(fetch url dest hash)
  message(STATUS "${dest}")
  file(DOWNLOAD "${url}" "${ROOT}/${dest}" EXPECTED_HASH ${hash} TLS_VERIFY ON STATUS status)
  list(GET status 0 code)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "ดาวน์โหลดไม่สำเร็จ: ${url} (${status})")
  endif()
endfunction()

set(LITERT "https://storage.googleapis.com/litert/binaries/2.5.0")
fetch(${LITERT}/litert_cc_sdk.zip third_party/litert/litert_cc_sdk.zip
      MD5=a63f613ebc1d43f11e942db313e4bf34)
fetch(${LITERT}/windows_x86_64/libLiteRt.dll third_party/litert/windows_x86_64/libLiteRt.dll
      MD5=d0ee30914026f8007193d6c5daa2aa6a)

set(GNM "https://huggingface.co/google/gnm-v4/resolve/8d61589a34a9d2edbaf29a36bf280421f3aab632/v4_0")
fetch(${GNM}/gnm_head.npz models/gnm/gnm_head.npz
      SHA256=89bfb586614cf9baf7afbbe552877d6e96ea9d1877117fb8d01ebca0b0a2fc44)
fetch(${GNM}/gnm_openxr_head.npz models/gnm/gnm_openxr_head.npz
      SHA256=92b12b276fa9612c529ff58ff68847691ba31ec3551f498f8f7e32a5dc544229)

set(GLR "https://huggingface.co/google/glr-v4/resolve/e7139c988ea7c1c6f0fc481fc0a5d7198f0f217a/v4_0/tflite")
fetch(${GLR}/glr_head_small/model.tflite models/glr_head_small/model.tflite
      SHA256=3bc19356b095dd4973e9781c771eb0838787f7dc5c3e1544b56c7670d01cb174)
fetch(${GLR}/glr_head_large/model.tflite models/glr_head_large/model.tflite
      SHA256=78a9d416fa61f290d0c1a22be8a60626e0b6ce4befab048b8f8ba0e5039459cc)
# metadata บอกเลข vertex ของ 729 จุด (รุ่นเล็กและใหญ่ใช้ไฟล์เดียวกัน)
fetch(${GLR}/glr_head_large/metadata.json models/glr_metadata.json
      SHA256=6e3426d4e9d84eeef0fc6fd29b00ed01ce7ea57d7da85e729a00c16bf41102b2)

fetch(https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/1/face_landmarker.task
      models/mediapipe/face_landmarker.task
      SHA256=64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff)
fetch(https://storage.googleapis.com/mediapipe-models/hand_landmarker/hand_landmarker/float16/1/hand_landmarker.task
      models/mediapipe/hand_landmarker.task
      SHA256=fbc2a30080c3c557093b5ddfc334698132eb341044ccee322ccf8bcf3607cde1)
fetch(https://storage.googleapis.com/mediapipe-models/pose_landmarker/pose_landmarker_full/float16/1/pose_landmarker_full.task
      models/mediapipe/pose_landmarker_full.task
      SHA256=5134a3aad27a58b93da0088d431f366da362b44e3ccfbe3462b3827a839011b1)

# LivePortrait แปลงเป็น ONNX (MIT)
set(LIVEPORTRAIT "https://huggingface.co/irhamtri/liveportrait-onnx/resolve/4f87a3fe97fb373993ba769cacefd7ec37e29b5a")
fetch(${LIVEPORTRAIT}/appearance-feature-extractor.onnx models/liveportrait/appearance-feature-extractor.onnx
      SHA256=d070afccca7f528ffb0ef5052b21588b42225a996661833f7bdede562d1ab921)
fetch(${LIVEPORTRAIT}/motion-extractor-fp16.onnx models/liveportrait/motion-extractor-fp16.onnx
      SHA256=d7bbf8e35a5f783c92d0dedf2ba230e7b49b057c6ec0fdcf14f808b370527588)
fetch(${LIVEPORTRAIT}/warping-spade-4d-mixed.onnx models/liveportrait/warping-spade-4d-mixed.onnx
      SHA256=a957bc30be939063e0cb65560a6f7e2a24e61696918e9c5100eb778440c0ccfb)
fetch(${LIVEPORTRAIT}/stitching.onnx models/liveportrait/stitching.onnx
      SHA256=8e33658425e3f1014dc35b28f60ca7459189e8f78f20540262a2fe5ac1dc6ec7)
fetch(${LIVEPORTRAIT}/stitching-eye.onnx models/liveportrait/stitching-eye.onnx
      SHA256=b9a2086c4d757c9be71b9b290d020678406da6a33c6247252c4bb0aeeff48afc)

# Ditto แปลงเสียงพูดเป็นท่าหัวและปาก (Apache-2.0)
set(DITTO "https://huggingface.co/digital-avatar/ditto-talkinghead/resolve/e4a2f60328ee7c32af585ac4b3cce299e4c8e254")
fetch(${DITTO}/ditto_onnx/lmdm_v0.4_hubert.onnx models/ditto/lmdm.onnx
      SHA256=ea6664518746a1c2e13db496ffe97216da715742be83e069a02cc86873c6dcfc)
fetch(${DITTO}/ditto_pytorch/aux_models/hubert_streaming_fix_kv.onnx models/ditto/hubert_stream.onnx
      SHA256=04cd6c7c388aaf99cdea8d4599cefede9930e60d6051abd5a33c791aeb931697)

# ตัวรันโมเดล ONNX: ONNX Runtime กับ DirectML ของ Microsoft และปลั๊กอิน TensorRT สำหรับการ์ด RTX ของ NVIDIA
fetch(https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime.directml/1.24.4/microsoft.ml.onnxruntime.directml.1.24.4.nupkg
      third_party/onnxruntime/ort.zip
      SHA256=57e9f11b73437bef7a309496135d4c1f96b1a8e9ddba60013fa27bfc1d788681)
fetch(https://api.nuget.org/v3-flatcontainer/microsoft.ai.directml/1.15.4/microsoft.ai.directml.1.15.4.nupkg
      third_party/directml/dml.zip
      SHA256=4e7cb7ddce8cf837a7a75dc029209b520ca0101470fcdf275c1f49736a3615b9)
fetch(https://github.com/NVIDIA/TensorRT-RTX-EP-ABI/releases/download/v0.5.1/TensorRT-RTX-EP-ABI-v0.5.1-cu13.zip
      third_party/tensorrt_rtx/trt.zip
      SHA256=49f54ecaf29b97b2af942cb3e75c7cc72eb565b558fb608a999b0a607a52b25d)

# รูปทดสอบ: ใบหน้าสังเคราะห์ของ Google (ไม่ใช่คนจริง)
set(SAMPLES "https://raw.githubusercontent.com/google/GNM/69a73d4e70c0daacdb2af9e71cc8e52260868781/gnm/prediction/fitter/sample_data")
fetch(${SAMPLES}/same_person_images/set_01/image_01.jpg tests/data/face_01.jpg
      SHA256=8f0b20aa4375b3ebc80ac21c9cd50f116be9ea6af012cdb3159d2c9d11db8f95)
fetch(${SAMPLES}/same_person_images/set_01/image_02.jpg tests/data/face_02.jpg
      SHA256=774920a691beac7fbeb4ff953db34d774fa1d360e9e4c3f5aa48be963c4e3d77)
fetch(${SAMPLES}/single_image/image_03.jpg tests/data/face_03.jpg
      SHA256=2ff85db9db340f921715f89bc45e1e4daad1961940c901b437f9fb4bfc59504b)

file(ARCHIVE_EXTRACT INPUT "${ROOT}/third_party/litert/litert_cc_sdk.zip"
     DESTINATION "${ROOT}/third_party/litert")
file(ARCHIVE_EXTRACT INPUT "${ROOT}/third_party/onnxruntime/ort.zip" DESTINATION "${ROOT}/third_party/onnxruntime")
file(ARCHIVE_EXTRACT INPUT "${ROOT}/third_party/directml/dml.zip" DESTINATION "${ROOT}/third_party/directml")
file(ARCHIVE_EXTRACT INPUT "${ROOT}/third_party/tensorrt_rtx/trt.zip" DESTINATION "${ROOT}/third_party/tensorrt_rtx")
file(COPY "${ROOT}/third_party/litert/windows_x86_64/libLiteRt.dll"
     DESTINATION "${ROOT}/third_party/litert/litert_cc_sdk")
