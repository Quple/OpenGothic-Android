#pragma once


/// -background (an unattended run next to the person who works on the same computer, Windows only):
///  - the process is not slowed down by the power throttling of Windows (EcoQoS) when its window is not in front,
///  - the window opens in the bottom right corner without taking the focus (the focus goes back to the window that had it),
///  - "minimize" sends the window behind the others instead: a minimized window does not draw frames, and the game is ticked
///    with the frames, so it would stand still.
/// The game itself runs on when the window has no focus; the keys and the mouse only go to it when it has one.
namespace BackgroundWindow {
  /// before the window is created
  void prepare();
  /// once the window is there
  void setup(void* nativeWindow);
}
