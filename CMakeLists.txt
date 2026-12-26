cmake_minimum_required(VERSION 3.25)
project(cloneface LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)

set(LITERT_SDK ${CMAKE_SOURCE_DIR}/third_party/litert/litert_cc_sdk)
if(NOT EXISTS ${LITERT_SDK}/libLiteRt.dll)
  message(FATAL_ERROR "ยังไม่มี LiteRT ให้รัน: cmake -P cmake/fetch_deps.cmake")
endif()
add_subdirectory(${LITERT_SDK} ${CMAKE_BINARY_DIR}/litert EXCLUDE_FROM_ALL SYSTEM)

# Abseil 20260526.0 ที่ LiteRT ล็อกไว้ ระบุให้ absl_strings ลิงก์หาตัวเอง ซึ่ง CMake ไม่ยอมรับ
foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
  get_target_property(libraries absl_strings ${property})
  list(REMOVE_ITEM libraries absl::strings)
  set_target_properties(absl_strings PROPERTIES ${property} "${libraries}")
endforeach()

find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs calib3d video videoio)
find_package(Ceres CONFIG REQUIRED)
find_package(Eigen3 CONFIG REQUIRED)
find_package(miniz CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(glad CONFIG REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_path(TINYGLTF_INCLUDE_DIR tiny_gltf.h REQUIRED)

add_library(cloneface_core STATIC
  src/core/gnm_model.cpp
  src/core/landmark_model.cpp
  src/core/npz.cpp
  src/core/tflite_model.cpp
  src/core/zip.cpp)
target_include_directories(cloneface_core PUBLIC src)
target_link_libraries(cloneface_core
  PUBLIC Eigen3::Eigen opencv_core
  PRIVATE litert_cc_api miniz::miniz nlohmann_json::nlohmann_json opencv_imgproc)
target_compile_options(cloneface_core PRIVATE /W4 /utf-8)

add_library(cloneface_build STATIC
  src/build_head/glb.cpp
  src/build_head/gpu.cpp
  src/build_head/head_fitter.cpp
  src/build_head/head_mesh.cpp
  src/build_head/photo.cpp
  src/build_head/render.cpp
  src/build_head/reprojection_cost.cpp
  src/build_head/texture.cpp)
target_include_directories(cloneface_build SYSTEM PUBLIC ${TINYGLTF_INCLUDE_DIR})
target_link_libraries(cloneface_build
  PUBLIC cloneface_core Ceres::ceres glad::glad
  PRIVATE glfw opencv_calib3d opencv_imgcodecs opencv_imgproc)
target_compile_options(cloneface_build PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)

add_executable(build_head src/build_head/main.cpp)
target_link_libraries(build_head PRIVATE cloneface_build nlohmann_json::nlohmann_json opencv_imgproc)
target_compile_options(build_head PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_dependencies(build_head draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

add_library(cloneface_capture STATIC src/capture/shot_guide.cpp src/capture/framing.cpp)
target_include_directories(cloneface_capture PUBLIC src)
target_link_libraries(cloneface_capture PUBLIC cloneface_core PRIVATE opencv_imgproc)
target_compile_options(cloneface_capture PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)

# กล้องและหน้าต่างที่ทุกโปรแกรมใช้ร่วมกัน
add_library(cloneface_desktop STATIC src/capture/camera_source.cpp src/capture/cameras.cpp src/core/desktop.cpp)
target_include_directories(cloneface_desktop PUBLIC src)
target_link_libraries(cloneface_desktop PUBLIC opencv_core opencv_videoio PRIVATE opencv_imgcodecs glfw mf mfplat mfuuid ole32)
target_compile_options(cloneface_desktop PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)

add_executable(capture_photos src/capture/main.cpp src/capture/preview_window.cpp)
target_link_libraries(capture_photos PRIVATE cloneface_build cloneface_capture cloneface_desktop opencv_imgproc)
target_compile_options(capture_photos PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_dependencies(capture_photos draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

add_executable(draw_landmarks src/tools/draw_landmarks.cpp)
target_link_libraries(draw_landmarks PRIVATE cloneface_core opencv_imgcodecs opencv_imgproc)
target_compile_options(draw_landmarks PRIVATE /W4 /utf-8)
add_custom_command(TARGET draw_landmarks POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${LITERT_SDK}/libLiteRt.dll $<TARGET_FILE_DIR:draw_landmarks>)

add_library(cloneface_live STATIC
  src/live_face/body_tracker.cpp
  src/live_face/face_geometry.cpp
  src/live_face/face_tracker.cpp
  src/live_face/glasses_detector.cpp
  src/live_face/hand_tracker.cpp
  src/live_face/model_image.cpp)
target_link_libraries(cloneface_live PUBLIC cloneface_core PRIVATE opencv_imgproc)
target_compile_options(cloneface_live PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)

add_library(cloneface_performer STATIC
  src/live_face/arms.cpp
  src/live_face/gaze.cpp
  src/live_face/hand_shape.cpp
  src/live_face/limbs.cpp
  src/live_face/performer.cpp)
target_link_libraries(cloneface_performer PUBLIC cloneface_live)
target_compile_options(cloneface_performer PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)

add_library(cloneface_stage STATIC
  src/live_face/critter_model.cpp
  src/live_face/critters.cpp
  src/live_face/face_builder.cpp
  src/live_face/gpu_model.cpp
  src/live_face/glasses.cpp
  src/live_face/hair.cpp
  src/live_face/outfit.cpp
  src/live_face/photo_face.cpp
  src/live_face/scene.cpp
  src/live_face/scenes/castle.cpp
  src/live_face/scenes/crystal.cpp
  src/live_face/scenes/dinosaur.cpp
  src/live_face/scenes/egypt.cpp
  src/live_face/scenes/future.cpp
  src/live_face/scenes/japan.cpp
  src/live_face/scenes/roman.cpp
  src/live_face/scenes/thai.cpp
  src/live_face/scenes/underwater.cpp
  src/live_face/scenes/volcano.cpp
  src/live_face/sdf.cpp
  src/live_face/skin_detail.cpp
  src/live_face/stage.cpp
  src/live_face/virtual_camera.cpp
  src/live_face/weather.cpp)
target_link_libraries(cloneface_stage PUBLIC cloneface_build cloneface_performer PRIVATE opencv_imgcodecs opencv_imgproc)
target_compile_options(cloneface_stage PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)

add_executable(live_face src/live_face/main.cpp src/live_face/panel.cpp)
target_link_libraries(live_face PRIVATE cloneface_desktop cloneface_performer cloneface_stage opencv_imgcodecs opencv_imgproc glfw)
target_compile_options(live_face PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_dependencies(live_face draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

# ตัวรันโมเดล ONNX: DirectML มากับ ONNX Runtime ส่วน TensorRT เป็นปลั๊กอินที่โหลดตอนรัน
set(ORT ${CMAKE_SOURCE_DIR}/third_party/onnxruntime)
set(TENSORRT ${CMAKE_SOURCE_DIR}/third_party/tensorrt_rtx/TensorRT-RTX-EP-ABI-v0.5.1-cu13)
add_library(onnxruntime SHARED IMPORTED)
set_target_properties(onnxruntime PROPERTIES
  IMPORTED_IMPLIB ${ORT}/runtimes/win-x64/native/onnxruntime.lib
  IMPORTED_LOCATION ${ORT}/runtimes/win-x64/native/onnxruntime.dll)
target_include_directories(onnxruntime SYSTEM INTERFACE ${ORT}/build/native/include)
add_custom_target(neural_runtime COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${ORT}/runtimes/win-x64/native/onnxruntime.dll
  ${CMAKE_SOURCE_DIR}/third_party/directml/bin/x64-win/DirectML.dll
  ${TENSORRT}/onnxruntime_providers_nv_tensorrt_rtx.dll
  ${TENSORRT}/tensorrt_onnxparser_rtx_1_8.dll
  ${TENSORRT}/tensorrt_plugins.dll
  ${TENSORRT}/tensorrt_rtx_1_8.dll
  ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})

add_library(cloneface_presenter STATIC
  src/live_presenter/acting.cpp
  src/live_presenter/audience.cpp
  src/live_presenter/brain.cpp
  src/live_presenter/framing.cpp
  src/live_presenter/canvas.cpp
  src/live_presenter/face_crop.cpp
  src/live_presenter/fine_skin.cpp
  src/live_presenter/blend.cpp
  src/live_presenter/footage.cpp
  src/live_presenter/moves.cpp
  src/live_presenter/game.cpp
  src/live_presenter/gaze.cpp
  src/live_presenter/helper_process.cpp
  src/live_presenter/host.cpp
  src/live_presenter/live_feed.cpp
  src/live_presenter/live_show.cpp
  src/live_presenter/neural_net.cpp
  src/live_presenter/onnx_model.cpp
  src/live_presenter/page.cpp
  src/live_presenter/painter.cpp
  src/live_presenter/portrait.cpp
  src/live_presenter/reel.cpp
  src/live_presenter/screen.cpp
  src/live_presenter/script.cpp
  src/live_presenter/shop.cpp
  src/live_presenter/speaker.cpp
  src/live_presenter/speech_motion.cpp
  src/live_presenter/talker.cpp
  src/live_presenter/video_encoder.cpp
  src/live_presenter/viewers.cpp
  src/live_presenter/voice.cpp
  src/live_presenter/wording.cpp)
target_link_libraries(cloneface_presenter PUBLIC cloneface_build cloneface_live onnxruntime
  PRIVATE cloneface_desktop nlohmann_json::nlohmann_json opencv_imgcodecs opencv_imgproc opencv_video opencv_videoio d2d1 dwrite ole32 windowscodecs winhttp httpapi mf mfplat mfuuid ws2_32 winmm)
target_compile_options(cloneface_presenter PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_dependencies(cloneface_presenter neural_runtime)

add_executable(live_presenter src/live_presenter/main.cpp)
target_link_libraries(live_presenter PRIVATE cloneface_desktop cloneface_presenter opencv_imgcodecs opencv_imgproc glfw)
target_compile_options(live_presenter PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_dependencies(live_presenter draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

enable_testing()
add_executable(test_phase0 tests/test_phase0.cpp)
target_link_libraries(test_phase0 PRIVATE cloneface_core opencv_imgcodecs)
target_compile_options(test_phase0 PRIVATE /W4 /utf-8)
add_test(NAME phase0 COMMAND test_phase0 ${CMAKE_SOURCE_DIR})
add_dependencies(test_phase0 draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

add_executable(test_phase1 tests/test_phase1.cpp)
target_link_libraries(test_phase1 PRIVATE cloneface_core)
target_compile_options(test_phase1 PRIVATE /W4 /utf-8)
add_test(NAME phase1 COMMAND test_phase1 ${CMAKE_SOURCE_DIR})

add_executable(test_phase2 tests/test_phase2.cpp)
target_link_libraries(test_phase2 PRIVATE cloneface_build cloneface_capture nlohmann_json::nlohmann_json)
target_compile_options(test_phase2 PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_test(NAME phase2 COMMAND test_phase2 ${CMAKE_SOURCE_DIR})

add_executable(test_phase3 tests/test_phase3.cpp)
target_link_libraries(test_phase3 PRIVATE cloneface_build opencv_imgcodecs)
target_compile_options(test_phase3 PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_test(NAME phase3 COMMAND test_phase3 ${CMAKE_SOURCE_DIR})

add_executable(test_phase4 tests/test_phase4.cpp)
target_link_libraries(test_phase4 PRIVATE cloneface_live nlohmann_json::nlohmann_json opencv_imgcodecs)
target_compile_options(test_phase4 PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_test(NAME phase4 COMMAND test_phase4 ${CMAKE_SOURCE_DIR})
add_dependencies(test_phase4 draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

add_executable(test_phase5 tests/test_phase5.cpp)
target_link_libraries(test_phase5 PRIVATE cloneface_performer nlohmann_json::nlohmann_json opencv_imgcodecs opencv_imgproc)
target_compile_options(test_phase5 PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_test(NAME phase5 COMMAND test_phase5 ${CMAKE_SOURCE_DIR})
add_dependencies(test_phase5 draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

add_executable(test_phase6 tests/test_phase6.cpp)
target_link_libraries(test_phase6 PRIVATE cloneface_stage opencv_imgcodecs opencv_imgproc)
target_compile_options(test_phase6 PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_test(NAME phase6 COMMAND test_phase6 ${CMAKE_SOURCE_DIR})
add_dependencies(test_phase6 draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

add_executable(test_phase7 tests/test_phase7.cpp)
target_link_libraries(test_phase7 PRIVATE cloneface_stage opencv_imgproc)
target_compile_options(test_phase7 PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_test(NAME phase7 COMMAND test_phase7 ${CMAKE_SOURCE_DIR})
add_dependencies(test_phase7 draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

add_executable(test_phase8 tests/test_phase8.cpp)
target_link_libraries(test_phase8 PRIVATE cloneface_presenter cloneface_stage opencv_imgcodecs opencv_imgproc)
target_compile_options(test_phase8 PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_test(NAME phase8 COMMAND test_phase8 ${CMAKE_SOURCE_DIR})
add_dependencies(test_phase8 draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน

add_executable(test_phase9 tests/test_phase9.cpp)
target_link_libraries(test_phase9 PRIVATE cloneface_presenter cloneface_desktop opencv_imgcodecs opencv_imgproc opencv_videoio)
target_compile_options(test_phase9 PRIVATE /W4 /utf-8 /external:anglebrackets /external:W0)
add_test(NAME phase9 COMMAND test_phase9 ${CMAKE_SOURCE_DIR})
add_dependencies(test_phase9 draw_landmarks) # ใช้ libLiteRt.dll ที่คัดลอกไว้ร่วมกัน
