#include "core/desktop.h"

#include <windows.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <stdexcept>

#include "core/text.h"

namespace cloneface {
namespace {

// จอที่หน้าต่างอยู่มากที่สุด
GLFWmonitor* monitor_under(const cv::Rect& window) {
  int count = 0;
  GLFWmonitor** monitors = glfwGetMonitors(&count);
  GLFWmonitor* best = glfwGetPrimaryMonitor();
  int shared = 0;
  for (int i = 0; i < count; ++i) {
    int x = 0, y = 0;
    glfwGetMonitorPos(monitors[i], &x, &y);
    const GLFWvidmode* mode = glfwGetVideoMode(monitors[i]);
    const int area = (window & cv::Rect(x, y, mode->width, mode->height)).area();
    if (area > shared) {
      shared = area;
      best = monitors[i];
    }
  }
  return best;
}

}  // namespace

double now_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

cv::Rect window_place(cv::Size wanted) {
  if (!glfwInit()) throw std::runtime_error("เริ่ม GLFW ไม่ได้");
  GLFWmonitor* monitor = glfwGetPrimaryMonitor();
  if (monitor == nullptr) throw std::runtime_error("ไม่พบจอภาพ");
  int x = 0, y = 0, width = 0, height = 0;
  glfwGetMonitorWorkarea(monitor, &x, &y, &width, &height);
  float scale = 1;
  glfwGetMonitorContentScale(monitor, &scale, nullptr);
  const int title = cvRound(32 * scale);
  const cv::Size size(std::min(cvRound(wanted.width * scale), width), std::min(cvRound(wanted.height * scale), height - title));
  return {x + (width - size.width) / 2, y + title + (height - title - size.height) / 2, size.width, size.height};
}

cv::Rect tall_window_place() {
  constexpr float kUse = 0.95f, kShape = 9.0f / 16;
  const cv::Rect room = window_place({100000, 100000});
  const float height = kUse * static_cast<float>(room.height);
  const cv::Size size(cvRound(height * kShape), cvRound(height));
  return {room.x + (room.width - size.width) / 2, room.y + (room.height - size.height) / 2, size.width, size.height};
}

void toggle_fullscreen(GLFWwindow* window, cv::Rect& windowed) {
  if (glfwGetWindowMonitor(window) != nullptr) {
    glfwSetWindowMonitor(window, nullptr, windowed.x, windowed.y, windowed.width, windowed.height, 0);
  } else {
    glfwGetWindowPos(window, &windowed.x, &windowed.y);
    glfwGetWindowSize(window, &windowed.width, &windowed.height);
    GLFWmonitor* monitor = monitor_under(windowed);
    const GLFWvidmode* mode = glfwGetVideoMode(monitor);
    glfwSetWindowMonitor(window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
  }
  glfwSwapInterval(1);
}

void attach_console() {
  if (GetStdHandle(STD_OUTPUT_HANDLE) == nullptr && AttachConsole(ATTACH_PARENT_PROCESS)) {
    FILE* stream = nullptr;
    freopen_s(&stream, "CONOUT$", "w", stdout);
    freopen_s(&stream, "CONOUT$", "w", stderr);
  }
  SetConsoleOutputCP(CP_UTF8);
}

void show_error(const std::string& title, const std::string& message, bool checking) {
  if (checking) {
    std::cerr << "ผิดพลาด: " << message << std::endl;
    return;
  }
  MessageBoxW(nullptr, wide(message).c_str(), wide(title).c_str(), MB_ICONERROR | MB_SETFOREGROUND);
}

}  // namespace cloneface
