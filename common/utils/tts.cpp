#include "tts.h"

#include <algorithm>
#include <cstdint>
#include <string>

namespace Tts {
std::atomic<int> mode  {Off};
std::atomic<int> female{0};
std::atomic<int> speed {100};
}

#ifdef __ANDROID__
namespace {
// the texts of the game are in cp1250 (the fonts of Gothic), the synthesizer wants UTF-8
std::string toUtf8(std::string_view s) {
  static const uint16_t hi[128] = {
    0x20AC,0,0x201A,0,0x201E,0x2026,0x2020,0x2021,0,0x2030,0x0160,0x2039,0x015A,0x0164,0x017D,0x0179,
    0,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0,0x2122,0x0161,0x203A,0x015B,0x0165,0x017E,0x017A,
    0x00A0,0x02C7,0x02D8,0x0141,0x00A4,0x0104,0x00A6,0x00A7,0x00A8,0x00A9,0x015E,0x00AB,0x00AC,0x00AD,0x00AE,0x017B,
    0x00B0,0x00B1,0x02DB,0x0142,0x00B4,0x00B5,0x00B6,0x00B7,0x00B8,0x0105,0x015F,0x00BB,0x013D,0x02DD,0x013E,0x017C,
    0x0154,0x00C1,0x00C2,0x0102,0x00C4,0x0139,0x0106,0x00C7,0x010C,0x00C9,0x0118,0x00CB,0x011A,0x00CD,0x00CE,0x010E,
    0x0110,0x0143,0x0147,0x00D3,0x00D4,0x0150,0x00D6,0x00D7,0x0158,0x016E,0x00DA,0x0170,0x00DC,0x00DD,0x0162,0x00DF,
    0x0155,0x00E1,0x00E2,0x0103,0x00E4,0x013A,0x0107,0x00E7,0x010D,0x00E9,0x0119,0x00EB,0x011B,0x00ED,0x00EE,0x010F,
    0x0111,0x0144,0x0148,0x00F3,0x00F4,0x0151,0x00F6,0x00F7,0x0159,0x016F,0x00FA,0x0171,0x00FC,0x00FD,0x0163,0x02D9};
  std::string out;
  out.reserve(s.size()+8);
  for(char sc:s) {
    const auto     ch = uint8_t(sc);
    const uint32_t c  = ch<0x80 ? ch : hi[ch-0x80];
    if(c==0)
      continue;
    if(c<0x80) {
      out.push_back(char(c));
      } else
    if(c<0x800) {
      out.push_back(char(0xC0|(c>>6)));
      out.push_back(char(0x80|(c&0x3F)));
      } else {
      out.push_back(char(0xE0|(c>>12)));
      out.push_back(char(0x80|((c>>6)&0x3F)));
      out.push_back(char(0x80|(c&0x3F)));
      }
    }
  return out;
  }

// the line is read as the player sees it: no stage directions or double spaces
std::string clean(std::string_view s) {
  std::string out;
  bool space = true;
  for(char c:s) {
    if(c=='\r' || c=='\n' || c=='\t')
      c = ' ';
    if(c==' ') {
      if(space)
        continue;
      space = true;
      } else {
      space = false;
      }
    out.push_back(c);
    }
  while(!out.empty() && out.back()==' ')
    out.pop_back();
  return out;
  }
}

namespace {
JavaVM*   vm     = nullptr;
jclass    cls    = nullptr;
jmethodID speakM = nullptr;
jmethodID stopM  = nullptr;
jmethodID isSpkM = nullptr;

struct Env {
  JNIEnv* env      = nullptr;
  bool    attached = false;
  Env() {
    if(vm==nullptr || cls==nullptr)
      return;
    if(vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)!=JNI_OK) {
      if(vm->AttachCurrentThread(&env,nullptr)!=JNI_OK) {
        env = nullptr;
        return;
        }
      attached = true;
      }
    }
  ~Env() {
    if(env!=nullptr && env->ExceptionCheck())
      env->ExceptionClear();
    if(attached)
      vm->DetachCurrentThread();
    }
  };
}

void Tts::onLoad(JavaVM* jvm, JNIEnv* env) {
  vm = jvm;
  jclass c = env->FindClass("org/opengothic/app/Tts");
  if(c!=nullptr) {
    cls    = static_cast<jclass>(env->NewGlobalRef(c));
    speakM = env->GetStaticMethodID(cls,"speak","(Ljava/lang/String;IFF)Z");
    stopM  = env->GetStaticMethodID(cls,"stop","()V");
    isSpkM = env->GetStaticMethodID(cls,"isSpeaking","()Z");
    env->DeleteLocalRef(c);
    }
  if(env->ExceptionCheck())
    env->ExceptionClear();
  if(speakM==nullptr || stopM==nullptr || isSpkM==nullptr)
    cls = nullptr;
  }

bool Tts::speak(std::string_view text, int character) {
  const std::string line = clean(text);
  if(line.empty())
    return false;
  Env e;
  if(e.env==nullptr)
    return false;
  // every speaker has his own pitch (0.88 .. 1.12): the characters can be told apart
  const float pitch = 0.88f+float(unsigned(character)%9u)*0.03f;
  const float rate  = float(std::clamp(speed.load(),50,200))/100.f;
  jstring     str   = e.env->NewStringUTF(toUtf8(line).c_str());
  if(str==nullptr)
    return false;
  const jboolean ok = e.env->CallStaticBooleanMethod(cls,speakM,str,jint(female.load()!=0 ? 1 : 0),jfloat(pitch),jfloat(rate));
  e.env->DeleteLocalRef(str);
  return ok==JNI_TRUE;
  }

void Tts::stop() {
  Env e;
  if(e.env!=nullptr)
    e.env->CallStaticVoidMethod(cls,stopM);
  }

bool Tts::speaking() {
  Env e;
  if(e.env==nullptr)
    return false;
  return e.env->CallStaticBooleanMethod(cls,isSpkM)==JNI_TRUE;
  }
#else
bool Tts::speak(std::string_view, int) { return false; }
void Tts::stop() {}
bool Tts::speaking() { return false; }
#endif
