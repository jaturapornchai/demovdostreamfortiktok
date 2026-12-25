@echo off
chcp 65001 >nul
rem เปิด ComfyUI เฉพาะในเครื่องนี้ (พอร์ต 8199) สำหรับ make_story.py ปิดหน้าต่างนี้เมื่อใช้เสร็จเพื่อคืนการ์ดจอ
set "WORK=%~dp0..\..\build\h3"
if not exist "%WORK%\input" mkdir "%WORK%\input"
if not exist "%WORK%\output" mkdir "%WORK%\output"
cd /d "%~dp0..\..\third_party\comfyui\ComfyUI_windows_portable"
python_embeded\python.exe -s ComfyUI\main.py --windows-standalone-build --disable-auto-launch --listen 127.0.0.1 --port 8199 --disable-all-custom-nodes --disable-api-nodes --extra-model-paths-config "%~dp0model_paths.yaml" --input-directory "%WORK%\input" --output-directory "%WORK%\output"
