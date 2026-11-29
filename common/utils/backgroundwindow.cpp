#include "backgroundwindow.h"

#include <Tempest/Log>

#include <algorithm>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#if defined(_WIN32)
namespace {
HWND    previous = nullptr;
WNDPROC original = nullptr;

LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wParam, LPARAM lParam) {
  if(msg==WM_SYSCOMMAND && (wParam & 0xFFF0)==SC_MINIMIZE) {
    // behind the other windows instead of minimized: the frames (and with them the game) go on
    SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    return 0;
    }
  return CallWindowProcW(original, h, msg, wParam, lParam);
  }

void noPowerThrottling() {
  // SetProcessInformation(ProcessPowerThrottling) is there since Windows 8 (the throttling itself since Windows 10 1709):
  // taken from kernel32 at run time, so that an older system just goes on
  struct State {
    ULONG Version;
    ULONG ControlMask;
    ULONG StateMask;
    };
  using Fn = BOOL (WINAPI*)(HANDLE, int, LPVOID, DWORD);
  auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation")));
  if(fn==nullptr) {
    Tempest::Log::i("background: the system has no SetProcessInformation, the power throttling stays as it is");
    return;
    }
  const int ProcessPowerThrottling = 4;   // PROCESS_INFORMATION_CLASS
  State st = {};
  st.Version     = 1;                     // PROCESS_POWER_THROTTLING_CURRENT_VERSION
  st.ControlMask = 0x1 | 0x4;             // EXECUTION_SPEED | IGNORE_TIMER_RESOLUTION: the process decides them ...
  st.StateMask   = 0;                     // ... and wants neither
  if(fn(GetCurrentProcess(), ProcessPowerThrottling, &st, sizeof(st)))
    Tempest::Log::i("background: the power throttling of Windows is off for the game"); else
    Tempest::Log::e("background: the power throttling could not be turned off (error ",int(GetLastError()),")");
  }
}
#endif

void BackgroundWindow::prepare() {
#if defined(_WIN32)
  previous = GetForegroundWindow();
  noPowerThrottling();
#endif
  }

void BackgroundWindow::setup(void* nativeWindow) {
#if defined(_WIN32)
  HWND h = reinterpret_cast<HWND>(nativeWindow);
  if(h==nullptr)
    return;
  RECT work = {};
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  const int ww = 960, wh = 540;           // the client area is a little smaller, the frame is in it
  const int x  = std::max<int>(work.left, work.right  - ww);
  const int y  = std::max<int>(work.top,  work.bottom - wh);
  SetWindowPos(h, HWND_BOTTOM, x, y, ww, wh, SWP_NOACTIVATE);
  SetWindowTextW(h, L"OpenGothic (autorun, in the background)");

  original = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(h, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&proc)));

  // the window took the focus when it was shown: back to the one that had it (allowed, the process is still in front)
  if(previous!=nullptr && previous!=h && IsWindow(previous))
    SetForegroundWindow(previous);
  Tempest::Log::i("background: the window is in the corner (",x,",",y,"), it does not take the focus, \"minimize\" sends it behind");
#else
  (void)nativeWindow;
#endif
  }
