#pragma once

#include <atomic>
#include <string_view>

#ifdef __ANDROID__
#include <jni.h>
#endif

/// NB fix 320: the reading of the dialogues with the speech synthesizer of the phone (android/java/org/opengothic/app/Tts.java).
/// Does nothing on platforms without it.
namespace Tts {
  enum Mode : int { Off=0, Unvoiced=1, All=2 };   // Unvoiced: the lines without a recording; All: every line, the recordings are silent

  extern std::atomic<int> mode;     // the setting "Dialogue reading"
  extern std::atomic<int> female;   // the setting "Dialogue voice": 0 man, 1 woman
  extern std::atomic<int> speed;    // the setting "Reading speed", percent

#ifdef __ANDROID__
  void onLoad(JavaVM* vm, JNIEnv* env);   // from JNI_OnLoad: finds the class of the application
#endif

  /// Reads the text of the game (cp1250). Returns true when the line is being read.
  /// `character` is a number of the speaker (the voice of the NPC): the same speaker has the same pitch every time.
  bool speak(std::string_view text, int character);
  void stop();
  bool speaking();
  }
