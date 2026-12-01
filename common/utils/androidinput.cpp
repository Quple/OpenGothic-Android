#include "androidinput.h"

#ifdef OPENGOTHIC_TOUCH_UI

#ifdef __ANDROID__
#include <Tempest/AndroidApi>
#endif
#include <Tempest/Application>
#include <Tempest/Event>
#include <Tempest/Painter>
#include <Tempest/SystemApi>
#include <Tempest/Window>
#ifdef __ANDROID__
#include <android/input.h>
#endif

#include <algorithm>
#include <cmath>

#include "gothic.h"
#include "world/worldobjects.h"
#include "game/gamescript.h"
#include "game/playercontrol.h"
#include "utils/nblog.h"
#include "utils/tts.h"
#include "resources.h"
#include "winpad.h"
#include "scripting/modhost.h"

#include "touchassets.h"

using namespace Tempest;
using Mobile::Key;

namespace {

constexpr int      GlyphAlpha = 48; // pixels below this are considered a halo, not a part of the glyph
constexpr char     Section[]  = "MOBILE";
// places of the buttons of the HUD: <id>_x, <id>_y (permille+1, 0: not set), <id>_h (hidden), <id>_s (size step+1)
constexpr char     HudSection[] = "MOBILE_HUD";

// Files of android/assets/touch-icons, in the order of AndroidInput::Icon
const char* const IconFiles[AndroidInput::IconCount] = {
  "pause.png", "documents.png", "journal.png", "map.png", "inventory.png", "sneak.png", "jump.png",
  "attack.png", "attack_left.png", "attack_right.png", "block.png", "weapon.png",
  "target.png", "interact.png", "context.png", "shoot.png", "cast.png", "spells.png",
  "up.png", "down.png", "confirm.png", "back.png", "transfer.png", "use.png",
  "joystick_base.png", "joystick_thumb.png", "button.png", "button_pressed.png", "slot.png", "slot_selected.png",
  "bar_empty.png", "health.png", "mana.png", "oxygen.png", "lungs.png",
  "settings.png", "walk.png", "left.png", "right.png", "keyboard.png",
  "all.png", "weapons.png", "armor.png", "jewelry.png", "magic.png",
  "food.png", "potion.png", "documents.png", "misc.png",
  "use_new.png", "drop.png", "transfer_new.png", "up_new.png", "down_new.png", "inv_slot.png", "inv_slot_selected.png",
  "skip.png", "talk.png", "target_lock.png", "fast_forward.png", "save.png", "human.png", "transfer_all.png",
  "sprint.png", "quick_attack.png"
  };

const char* const SettingNames[Mobile::SettingCount] = {
  "buttons", "resolution", "shadows", "effects", "fps", "deadzone", "sensitivity", "vibration", "gui",
  "speed", "hudnumbers", "hudxp", "strafe", "autolock", "peacefulfocus", "acrobatic", "reflections", "padstyle", "rain", "partialfocus", "loglevel", "tts", "ttsgender", "ttsspeed", "freeaim"
  };

// Gives access to the dispatch functions of SystemApi
struct Dispatch : SystemApi {
  using SystemApi::dispatchKeyDown;
  using SystemApi::dispatchKeyUp;
  };

Event::KeyType keyType(Key key) {
  switch(key) {
    case Key::Up:         return Event::K_Up;
    case Key::Down:       return Event::K_Down;
    case Key::Left:       return Event::K_Left;
    case Key::Right:      return Event::K_Right;
    case Key::Action:     return Event::K_LControl;
    case Key::Jump:       return Event::K_LAlt;
    case Key::Weapon:     return Event::K_Space;
    case Key::Inventory:  return Event::K_Tab;
    case Key::Enter:      return Event::K_Return;
    case Key::Escape:     return Event::K_ESCAPE;
    case Key::Log:        return Event::K_L;
    case Key::Map:        return Event::K_M;
    case Key::One:        return Event::K_1;
    case Key::Two:        return Event::K_2;
    case Key::Three:      return Event::K_3;
    case Key::Four:       return Event::K_4;
    case Key::Five:       return Event::K_5;
    case Key::Six:        return Event::K_6;
    case Key::Seven:      return Event::K_7;
    case Key::Eight:      return Event::K_8;
    case Key::Nine:       return Event::K_9;
    case Key::Zero:       return Event::K_0;
    case Key::Walk:       return Event::K_LShift;
    case Key::StrafeLeft: return Event::K_A;
    case Key::StrafeRight:return Event::K_D;
    case Key::Status:     return Event::K_B;
    case Key::Backspace:  return Event::K_Back;
    case Key::Block:      return Event::K_Q;
    case Key::AttackLeft: return Event::K_Z;
    case Key::AttackRight:return Event::K_X;
    case Key::Sneak:      return Event::K_C;
    case Key::Count:      break;
    }
  return Event::K_NoKey;
  }

#ifdef __ANDROID__
Key translate(int32_t keyCode) {
  switch(keyCode) {
    case AKEYCODE_DPAD_UP:
    case AKEYCODE_W:
      return Key::Up;
    case AKEYCODE_DPAD_DOWN:
    case AKEYCODE_S:
      return Key::Down;
    case AKEYCODE_DPAD_LEFT:
      return Key::Left;
    case AKEYCODE_DPAD_RIGHT:
      return Key::Right;
    case AKEYCODE_A:
      return Key::StrafeLeft;
    case AKEYCODE_D:
      return Key::StrafeRight;
    case AKEYCODE_CTRL_LEFT:
    case AKEYCODE_BUTTON_A:
      return Key::Action;
    case AKEYCODE_ALT_LEFT:
    case AKEYCODE_BUTTON_X:
      return Key::Jump;
    case AKEYCODE_SPACE:
    case AKEYCODE_BUTTON_Y:
      return Key::Weapon;
    case AKEYCODE_TAB:
      return Key::Inventory;
    case AKEYCODE_ENTER:
    case AKEYCODE_BUTTON_START:
      return Key::Enter;
    case AKEYCODE_BACK:
    case AKEYCODE_ESCAPE:
    case AKEYCODE_BUTTON_B:
      return Key::Escape;
    case AKEYCODE_L:
      return Key::Log;
    case AKEYCODE_M:
      return Key::Map;
    case AKEYCODE_SHIFT_LEFT:
      return Key::Walk;
    case AKEYCODE_B:
      return Key::Status;
    case AKEYCODE_DEL:
      return Key::Backspace;
    case AKEYCODE_Q:
      return Key::Block;
    case AKEYCODE_C:
      return Key::Sneak;
    case AKEYCODE_0:
      return Key::Zero;
    default:
      break;
    }
  if(AKEYCODE_1<=keyCode && keyCode<=AKEYCODE_9)
    return Key(int(Key::One)+keyCode-AKEYCODE_1);
  return Key::Count;
  }
#endif

int nextValue(int setting, int value) {
  switch(setting) {
    case Mobile::SettingButtons:
      return value<60 ? 60 : value<80 ? 80 : value<100 ? 100 : value<120 ? 120 : value<140 ? 140 : 60;
    case Mobile::SettingResolution:
      return value==25 ? 50 : value==50 ? 75 : value==75 ? 100 : 25;
    case Mobile::SettingShadows:
      return value==0 ? 128 : value==128 ? 256 : value==256 ? 512 :
             value==512 ? 1024 : value==1024 ? 2048 : 0;
    case Mobile::SettingEffects:
      return value ? 0 : 1;
    case Mobile::SettingFps:
      return value==30 ? 45 : value==45 ? 60 : 30;
    case Mobile::SettingDeadzone:
      return value>=40 ? 15 : (value/5+1)*5;
    case Mobile::SettingSensitivity:
      return value>=180 ? 60 : value+20;
    case Mobile::SettingVibration:
      return value ? 0 : 1;
    case Mobile::SettingGui:
      return value>=160 ? 60 : value+10;
    case Mobile::SettingSpeed:
      return value>=300 ? 100 : value+50;
    case Mobile::SettingHudNumbers:
    case Mobile::SettingHudXp:
    case Mobile::SettingStrafe:
    case Mobile::SettingAutoLock:
    case Mobile::SettingPeaceful:
    case Mobile::SettingAcrobatic:
    case Mobile::SettingReflections:
    case Mobile::SettingPadStyle:
    case Mobile::SettingPartialFocus:
      return value ? 0 : 1;
    case Mobile::SettingRain:
      return value>=3 ? 0 : value+1;
    case Mobile::SettingLogLevel:
      return value>=2 ? 0 : value+1;
    case Mobile::SettingTts:
      return value>=2 ? 0 : value+1;
    case Mobile::SettingTtsGender:
    case Mobile::SettingFreeAim:
      return value ? 0 : 1;
    case Mobile::SettingTtsSpeed:
      return value<85 ? 85 : value<100 ? 100 : value<115 ? 115 : value<130 ? 130 : value<150 ? 150 : 70;
    }
  return value;
  }

std::string settingText(int setting, const std::string& label) {
  int value = Gothic::settingsGetI(Section,SettingNames[setting]);
  if(setting==Mobile::SettingTtsSpeed && value<50)
    value = 100;   // NB fix 321: the speed that was never saved is the normal one
  if(setting==Mobile::SettingEffects)
    return value ? "SSAO effects: ON" : "SSAO effects: OFF";
  if(setting==Mobile::SettingVibration)
    return value ? "Vibration: ON" : "Vibration: OFF";
  if(setting==Mobile::SettingHudNumbers)
    return value ? "HP/Mana numbers: ON" : "HP/Mana numbers: OFF";
  if(setting==Mobile::SettingHudXp)
    return value ? "XP counter: ON" : "XP counter: OFF";
  if(setting==Mobile::SettingStrafe)
    return value ? "Step buttons: ON" : "Step buttons: OFF";
  if(setting==Mobile::SettingPadStyle)
    return value ? "Gamepad movement: Touch style" : "Gamepad movement: Diagonal";
  if(setting==Mobile::SettingReflections)
    return value ? "Water reflections: ON" : "Water reflections: sky only";
  if(setting==Mobile::SettingRain)
    return value<=0 ? "Rain: OFF" : value==1 ? "Rain: light" : value==2 ? "Rain: normal" : "Rain: heavy";
  if(setting==Mobile::SettingAutoLock)
    return value ? "Auto lock on weapon draw: ON" : "Auto lock on weapon draw: OFF";
  if(setting==Mobile::SettingLogLevel)
    return value<=0 ? "Log: quiet (problems only)" : value==1 ? "Log: normal" : "Log: full (everything)";
  if(setting==Mobile::SettingTts)
    return value<=0 ? "Dialogue reading: OFF" : value==1 ? "Dialogue reading: lines without voice" : "Dialogue reading: ALL lines";
  if(setting==Mobile::SettingTtsGender)
    return value ? "Dialogue voice: woman" : "Dialogue voice: man";
  if(setting==Mobile::SettingTtsSpeed)
    return "Reading speed: "+std::to_string(value)+"%";
  if(setting==Mobile::SettingFreeAim)
    return value ? "Free aiming: ON" : "Free aiming: OFF";
  if(setting==Mobile::SettingPartialFocus)
    return value ? "Partial focus (free side steps): ON" : "Partial focus (free side steps): OFF";
  if(setting==Mobile::SettingPeaceful)
    return value ? "Target peaceful creatures: ON" : "Target peaceful creatures: OFF";
  if(setting==Mobile::SettingAcrobatic)
    return value ? "Acrobatics (rolls): ON" : "Acrobatics (rolls): OFF";
  if(setting==Mobile::SettingSpeed)
    return label+"   "+std::to_string(value/100)+"."+std::to_string(value%100/10)+"x";

  std::string ret = label+"   "+std::to_string(value);
  const bool percent = setting==Mobile::SettingButtons || setting==Mobile::SettingResolution ||
                       setting==Mobile::SettingDeadzone || setting==Mobile::SettingSensitivity ||
                       setting==Mobile::SettingGui;
  if(percent)
    ret += "%";
  return ret;
  }

void fill(Painter& p, const Mobile::Rect& r, const Color& color) {
  p.setBrush(Brush(color));
  p.drawRect(int(r.x),int(r.y),int(r.w),int(r.h));
  }

void stroke(Painter& p, float x0, float y0, float x1, float y1, float thickness, const Color& color) {
  const float dx  = x1-x0;
  const float dy  = y1-y0;
  const float len = std::max(0.001f,std::sqrt(dx*dx+dy*dy));
  const float nx  = -dy/len*thickness/2;
  const float ny  =  dx/len*thickness/2;
  p.setBrush(Brush(color));
  p.drawTriangle(x0+nx,y0+ny,0.f,0.f, x0-nx,y0-ny,0.f,0.f, x1+nx,y1+ny,0.f,0.f);
  p.drawTriangle(x1+nx,y1+ny,0.f,0.f, x0-nx,y0-ny,0.f,0.f, x1-nx,y1-ny,0.f,0.f);
  }

/// Dark button with a light border
void frame(Painter& p, const Mobile::Rect& r, float border, bool active, bool enabled=true) {
  const float a = enabled ? 1.f : 0.45f;
  fill(p,r,active ? Color(0.80f,0.72f,0.55f,0.95f*a) : Color(0.52f,0.52f,0.52f,0.9f*a));
  fill(p,{r.x+border,r.y+border,r.w-2*border,r.h-2*border},
       active ? Color(0.22f,0.18f,0.10f,0.96f*a) : Color(0.03f,0.04f,0.05f,0.92f*a));
  }

void setFontSize(Painter& p, Font& font, float size) {
  font.setPixelSize(size);
  p.setFont(font);
  }

/// Centers the visible part of the text, not the line box. The text is drawn from its baseline.
void drawCentered(Painter& p, Font& font, const Mobile::Rect& r, const std::string& label,
                  const Color& color = Color(1.f,1.f,1.f)) {
  int pen = 0, left = 0, right = 0, top = 0, bottom = 0;
  bool any = false;
  for(unsigned char ch:label) {
    const auto g = font.letterGeometry(char32_t(ch));
    if(!g.size.isEmpty()) {
      const int l = pen+g.dpos.x;
      const int t = -g.dpos.y;
      if(!any) {
        left = l; right = l+g.size.w; top = t; bottom = t-g.size.h;
        any  = true;
        } else {
        left   = std::min(left,l);
        right  = std::max(right,l+g.size.w);
        top    = std::max(top,t);
        bottom = std::min(bottom,t-g.size.h);
        }
      }
    pen += g.advance.x;
    }
  if(!any)
    return;

  p.setBrush(Brush(color));
  p.drawText(int(r.x+(r.w-float(right-left))/2)-left,int(r.y+(r.h-float(top-bottom))/2)+top,label);
  }

// NB fix 321: the page of the settings - a row has the name on the left and the value on the right (a switch for ON/OFF)
int textWidth(Font& font, const std::string& label) {
  int pen = 0;
  for(unsigned char ch:label)
    pen += font.letterGeometry(char32_t(ch)).advance.x;
  return pen;
  }

/// align: -1 on the left edge of the rectangle, 1 on the right edge, 0 in the middle
void drawAligned(Painter& p, Font& font, const Mobile::Rect& r, const std::string& label, const Color& color, int align, float pad) {
  const float w = float(textWidth(font,label));
  Mobile::Rect t = r;
  t.w = w;
  t.x = align<0 ? r.x+pad : align>0 ? r.x+r.w-pad-w : r.x+(r.w-w)/2;
  drawCentered(p,font,t,label,color);
  }

void disc(Painter& p, float cx, float cy, float radius, const Color& color) {
  p.setBrush(Brush(color));
  for(int i=0; i<24; ++i) {
    const float t0 = float(i)*float(M_PI)/12.f, t1 = float(i+1)*float(M_PI)/12.f+0.02f;
    p.drawTriangle(cx,cy,0.f,0.f, cx+std::cos(t0)*radius,cy+std::sin(t0)*radius,0.f,0.f, cx+std::cos(t1)*radius,cy+std::sin(t1)*radius,0.f,0.f);
    }
  }

/// A switch: a rounded bar and a knob that sits on the right when it is on
void toggleSwitch(Painter& p, float x, float y, float w, float h, bool on, float alpha) {
  const Color bar = on ? Color(0.80f,0.58f,0.20f,0.95f*alpha) : Color(0.20f,0.18f,0.16f,0.95f*alpha);
  const float rad = h/2;
  disc(p,x+rad,y+rad,rad,bar);
  disc(p,x+w-rad,y+rad,rad,bar);
  fill(p,{x+rad,y,w-2*rad,h},bar);
  const float kr = rad-std::max(2.f,h*0.14f);
  disc(p,on ? x+w-rad : x+rad,y+rad,kr,on ? Color(1.f,0.93f,0.72f,alpha) : Color(0.55f,0.52f,0.47f,alpha));
  }

struct SettingView {
  std::string name, value;
  int         toggle = -1;   // -1 no switch, 0 off, 1 on
  };

SettingView splitSetting(int setting, const std::string& text) {
  SettingView v;
  auto ends = [&](const char* tail) {
    const std::string t(tail);
    return text.size()>t.size() && text.compare(text.size()-t.size(),t.size(),t)==0;
    };
  if(setting!=Mobile::SettingTts && ends(": ON")) {
    v.name = text.substr(0,text.size()-4);
    v.toggle = 1;
    return v;
    }
  if(setting!=Mobile::SettingTts && ends(": OFF")) {
    v.name = text.substr(0,text.size()-5);
    v.toggle = 0;
    return v;
    }
  size_t at = text.find(": ");
  size_t len = 2;
  if(at==std::string::npos) {
    at  = text.rfind("   ");
    len = 3;
    }
  if(at==std::string::npos) {
    v.name = text;
    return v;
    }
  v.name  = text.substr(0,at);
  v.value = text.substr(at+len);
  return v;
  }

}

AndroidInput::Preferences AndroidInput::preferences() {
  Preferences ret;
  if(Gothic::settingsGetI(Section,"version")==0)
    return ret;
  ret.buttons     = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingButtons]);
  ret.resolution  = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingResolution]);
  ret.shadows     = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingShadows]);
  ret.effects     = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingEffects]);
  ret.fps         = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingFps]);
  ret.deadzone    = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingDeadzone]);
  ret.sensitivity = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingSensitivity]);
  if(Gothic::settingsGetI(Section,"version")>=2)
    ret.vibration = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingVibration]);
  if(Gothic::settingsGetI(Section,"version")>=3)
    ret.gui = std::clamp(Gothic::settingsGetI(Section,SettingNames[Mobile::SettingGui]),50,200);
  if(Gothic::settingsGetI(Section,"version")>=4)
    ret.speed = std::clamp(Gothic::settingsGetI(Section,SettingNames[Mobile::SettingSpeed]),100,300);
  if(Gothic::settingsGetI(Section,"version")>=5) {
    ret.hudNumbers = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingHudNumbers])!=0 ? 1 : 0;
    ret.hudXp      = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingHudXp])!=0 ? 1 : 0;
    }
  if(Gothic::settingsGetI(Section,"version")>=6)
    ret.strafe = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingStrafe])!=0 ? 1 : 0;
  if(Gothic::settingsGetI(Section,"version")>=7)
    ret.autoLock = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingAutoLock])!=0 ? 1 : 0;
  if(Gothic::settingsGetI(Section,"version")>=8)
    ret.peaceful = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingPeaceful])!=0 ? 1 : 0;
  if(Gothic::settingsGetI(Section,"version")>=9)
    ret.acrobatic = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingAcrobatic])!=0 ? 1 : 0;
  // the version 10 of this fork: the water reflections, the gamepad and the rain of borsuczyna (his versions 8-10)
  if(Gothic::settingsGetI(Section,"version")>=10) {
    ret.reflections = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingReflections])!=0 ? 1 : 0;
    ret.padStyle    = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingPadStyle])!=0 ? 1 : 0;
    ret.rain        = std::clamp(Gothic::settingsGetI(Section,SettingNames[Mobile::SettingRain]),0,3);
    }
  // NB fix 194 (the version 12; 11 was the withdrawn fix 191): the partial focus of the fight
  if(Gothic::settingsGetI(Section,"version")>=12)
    ret.partialFocus = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingPartialFocus])!=0 ? 1 : 0;
  // NB fix 203 (the version 13): the level of the log
  if(Gothic::settingsGetI(Section,"version")>=13)
    ret.logLevel = std::clamp(Gothic::settingsGetI(Section,SettingNames[Mobile::SettingLogLevel]),0,2);
  // NB fix 320 (the version 14): the reading of the dialogues
  if(Gothic::settingsGetI(Section,"version")>=14) {
    ret.tts       = std::clamp(Gothic::settingsGetI(Section,SettingNames[Mobile::SettingTts]),0,2);
    ret.ttsFemale = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingTtsGender])!=0 ? 1 : 0;
    ret.ttsSpeed  = std::clamp(Gothic::settingsGetI(Section,SettingNames[Mobile::SettingTtsSpeed]),50,200);
    }
  // NB fix 322 (the version 15): the free aiming
  if(Gothic::settingsGetI(Section,"version")>=15)
    ret.freeAim = Gothic::settingsGetI(Section,SettingNames[Mobile::SettingFreeAim])!=0 ? 1 : 0;
  return ret;
  }

void AndroidInput::Controller::bind() {
  if(Gothic::settingsGetI(Section,"version")==0) {
    const Preferences def;
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingButtons],    def.buttons);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingResolution], def.resolution);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingShadows],    def.shadows);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingEffects],    def.effects);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingFps],        def.fps);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingDeadzone],   def.deadzone);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingSensitivity],def.sensitivity);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingVibration],  def.vibration);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingGui],        def.gui);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingSpeed],      def.speed);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingHudNumbers], def.hudNumbers);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingHudXp],      def.hudXp);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingStrafe],     def.strafe);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingAutoLock],   def.autoLock);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingPeaceful],   def.peaceful);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingAcrobatic],  def.acrobatic);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingReflections],def.reflections);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingPadStyle],   def.padStyle);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingRain],       def.rain);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingPartialFocus],def.partialFocus);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingLogLevel],   def.logLevel);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingTts],        def.tts);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingTtsGender],  def.ttsFemale);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingTtsSpeed],   def.ttsSpeed);
    Gothic::settingsSetI(Section,SettingNames[Mobile::SettingFreeAim],    def.freeAim);
    Gothic::settingsSetI(Section,"version",15);
    Gothic::flushSettings();
    } else
  if(Gothic::settingsGetI(Section,"version")<15) {
    // settings saved before the vibration, the scale of the interface, the fast forward, the side steps and the auto lock were added
    const Preferences def;
    const int version = Gothic::settingsGetI(Section,"version");
    if(version<2)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingVibration],def.vibration);
    if(version<3)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingGui],def.gui);
    if(version<4)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingSpeed],def.speed);
    if(version<5) {
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingHudNumbers],def.hudNumbers);
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingHudXp],def.hudXp);
      }
    // the side step buttons were always there: they stay until the player switches them off
    if(version<6)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingStrafe],def.strafe);
    // the lock of the target by itself is off until the player switches it on
    if(version<7)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingAutoLock],def.autoLock);
    // NB fix 78: the peaceful creatures stay in the focus until the player switches them off
    if(version<8)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingPeaceful],def.peaceful);
    // NB fix 86: the acrobatics is off until the player switches it on (as the key of the PC)
    if(version<9)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingAcrobatic],def.acrobatic);
    // the version 10: the reflections of the water stay on, the left stick of a gamepad walks where it points, the normal rain
    if(version<10) {
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingReflections],def.reflections);
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingPadStyle],   def.padStyle);
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingRain],       def.rain);
      }
    // NB fix 194 (the version 12): the partial focus is off until the player switches it on
    if(version<12)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingPartialFocus],def.partialFocus);
    // NB fix 203 (the version 13): the normal log
    if(version<13)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingLogLevel],def.logLevel);
    // NB fix 320 (the version 14): the reading of the dialogues is off until the player switches it on
    if(version<14) {
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingTts],      def.tts);
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingTtsGender],def.ttsFemale);
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingTtsSpeed], def.ttsSpeed);
      }
    // NB fix 322 (the version 15): the free aiming is on
    if(version<15)
      Gothic::settingsSetI(Section,SettingNames[Mobile::SettingFreeAim],def.freeAim);
    Gothic::settingsSetI(Section,"version",15);
    Gothic::flushSettings();
    }
  loadHudPlaces();

#ifdef __ANDROID__
  AndroidApi::setInputHandler([](AInputEvent* event, void* user) {
    return static_cast<Controller*>(user)->onInput(event);
    },this);
#endif
  }

void AndroidInput::Controller::unbind() {
#ifdef __ANDROID__
  AndroidApi::setInputHandler(nullptr,nullptr);
#endif
  if(paused) {
    Gothic::inst().popPause();
    paused = false;
    }
  }

void AndroidInput::Controller::cancel() {
  controls.resetPointers();
  padState = PadState();
  pad.reset();
  }

#ifdef __ANDROID__
namespace {

/// the flags of the source are unsigned in the NDK
bool hasSource(int32_t source, uint32_t mask) {
  return (uint32_t(source) & mask)==mask;
  }

bool isPadSource(int32_t source) {
  return hasSource(source,uint32_t(AINPUT_SOURCE_GAMEPAD)) || hasSource(source,uint32_t(AINPUT_SOURCE_DPAD));
  }

/// The buttons that only a gamepad has; the D-pad is a gamepad's only when the source says so (a keyboard has the arrows too)
bool padButton(int32_t keyCode, int32_t source, Mobile::Pad& out, int& trigger) {
  trigger = 0;
  switch(keyCode) {
    case AKEYCODE_BUTTON_A:      out = Mobile::Pad::A;           return true;
    case AKEYCODE_BUTTON_B:      out = Mobile::Pad::B;           return true;
    case AKEYCODE_BUTTON_X:      out = Mobile::Pad::X;           return true;
    case AKEYCODE_BUTTON_Y:      out = Mobile::Pad::Y;           return true;
    case AKEYCODE_BUTTON_L1:     out = Mobile::Pad::LeftBumper;  return true;
    case AKEYCODE_BUTTON_R1:     out = Mobile::Pad::RightBumper; return true;
    case AKEYCODE_BUTTON_THUMBL: out = Mobile::Pad::LeftStick;   return true;
    case AKEYCODE_BUTTON_THUMBR: out = Mobile::Pad::RightStick;  return true;
    case AKEYCODE_BUTTON_START: out = Mobile::Pad::Start;       return true;
    case AKEYCODE_BUTTON_SELECT:
    case AKEYCODE_BUTTON_MODE:   out = Mobile::Pad::Select;      return true;
    case AKEYCODE_BUTTON_L2:     out = Mobile::Pad::A; trigger = -1; return true;
    case AKEYCODE_BUTTON_R2:     out = Mobile::Pad::A; trigger = +1; return true;
    case AKEYCODE_DPAD_UP:       out = Mobile::Pad::DpadUp;      return isPadSource(source);
    case AKEYCODE_DPAD_DOWN:     out = Mobile::Pad::DpadDown;    return isPadSource(source);
    case AKEYCODE_DPAD_LEFT:     out = Mobile::Pad::DpadLeft;    return isPadSource(source);
    case AKEYCODE_DPAD_RIGHT:    out = Mobile::Pad::DpadRight;   return isPadSource(source);
    default:
      break;
    }
  return false;
  }

}

void AndroidInput::Controller::pushPadAxes() {
  const auto& s = padState;
  pad.axes(s.lx,s.ly,s.rx,s.ry,std::max(s.lt,s.keyLt ? 1.f : 0.f),std::max(s.rt,s.keyRt ? 1.f : 0.f));
  static const Mobile::Pad dpad[4] = {Mobile::Pad::DpadUp,Mobile::Pad::DpadDown,Mobile::Pad::DpadLeft,Mobile::Pad::DpadRight};
  for(size_t i=0; i<4; ++i)
    pad.button(dpad[i],s.dpadKey[i] || s.dpadHat[i]);
  }

int32_t AndroidInput::Controller::onPadKey(AInputEvent* e) {
  Mobile::Pad button = Mobile::Pad::A;
  int         trigger = 0;
  const int32_t code = AKeyEvent_getKeyCode(e);
  if(!padButton(code,AInputEvent_getSource(e),button,trigger))
    return 0;

  const bool down = AKeyEvent_getAction(e)==AKEY_EVENT_ACTION_DOWN;
  if(AKeyEvent_getRepeatCount(e)!=0)
    return 1;
  if(trigger!=0) {
    (trigger<0 ? padState.keyLt : padState.keyRt) = down;
    } else
  if(code==AKEYCODE_DPAD_UP || code==AKEYCODE_DPAD_DOWN || code==AKEYCODE_DPAD_LEFT || code==AKEYCODE_DPAD_RIGHT) {
    const size_t i = code==AKEYCODE_DPAD_UP ? 0 : code==AKEYCODE_DPAD_DOWN ? 1 : code==AKEYCODE_DPAD_LEFT ? 2 : 3;
    padState.dpadKey[i] = down;
    } else {
    pad.button(button,down);
    }
  pushPadAxes();
  return 1;
  }

int32_t AndroidInput::Controller::onPadMotion(AInputEvent* e) {
  if((AMotionEvent_getAction(e) & AMOTION_EVENT_ACTION_MASK)!=AMOTION_EVENT_ACTION_MOVE)
    return 1;
  auto axis = [&](int32_t id) { return AMotionEvent_getAxisValue(e,id,0); };
  auto& s = padState;
  s.lx = axis(AMOTION_EVENT_AXIS_X);
  s.ly = axis(AMOTION_EVENT_AXIS_Y);
  // the right stick of the common pads (Xbox, DualShock/DualSense, Switch) is Z/RZ; RX/RY are the triggers of some of them
  s.rx = axis(AMOTION_EVENT_AXIS_Z);
  s.ry = axis(AMOTION_EVENT_AXIS_RZ);
  s.lt = std::max(axis(AMOTION_EVENT_AXIS_LTRIGGER),axis(AMOTION_EVENT_AXIS_BRAKE));
  s.rt = std::max(axis(AMOTION_EVENT_AXIS_RTRIGGER),axis(AMOTION_EVENT_AXIS_GAS));
  const float hx = axis(AMOTION_EVENT_AXIS_HAT_X);
  const float hy = axis(AMOTION_EVENT_AXIS_HAT_Y);
  s.dpadHat = {hy<-0.5f, hy>0.5f, hx<-0.5f, hx>0.5f};
  pushPadAxes();
  return 1;
  }

int32_t AndroidInput::Controller::onInput(AInputEvent* e) {
  if(AInputEvent_getType(e)==AINPUT_EVENT_TYPE_KEY) {
    if(onPadKey(e))
      return 1;
    const auto key = translate(AKeyEvent_getKeyCode(e));
    if(key==Key::Count)
      return 0;
    if(AKeyEvent_getRepeatCount(e)==0)
      controls.physical(key,AKeyEvent_getAction(e)==AKEY_EVENT_ACTION_DOWN);
    return 1;
    }
  if(AInputEvent_getType(e)!=AINPUT_EVENT_TYPE_MOTION)
    return 0;

  // The sticks and the triggers of a gamepad are motion with axes, not touches: they must never move a pointer
  const int32_t source = AInputEvent_getSource(e);
  if(hasSource(source,uint32_t(AINPUT_SOURCE_JOYSTICK)) && !hasSource(source,uint32_t(AINPUT_SOURCE_TOUCHSCREEN)))
    return onPadMotion(e);

  const int32_t action = AMotionEvent_getAction(e);
  const int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
  const size_t  index  = size_t((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
                                >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
  const size_t  count  = AMotionEvent_getPointerCount(e);

  if(masked==AMOTION_EVENT_ACTION_CANCEL || masked==AMOTION_EVENT_ACTION_OUTSIDE) {
    controls.resetPointers();
    wheel.pointer = -1;   // NB fix 113
    return 1;
    }

  // NB fix 113: through pointerDown/Move/Up - the wheel of the quick choice takes the touches while it is open (the
  // touches of Android went straight to the controls, the wheel saw none)
  if(masked==AMOTION_EVENT_ACTION_MOVE) {
    for(size_t i=0; i<count; ++i)
      pointerMove(AMotionEvent_getPointerId(e,i),AMotionEvent_getX(e,i),AMotionEvent_getY(e,i));
    } else
  if(index<count) {
    const int32_t id = AMotionEvent_getPointerId(e,index);
    const float   x  = AMotionEvent_getX(e,index);
    const float   y  = AMotionEvent_getY(e,index);
    if(masked==AMOTION_EVENT_ACTION_DOWN || masked==AMOTION_EVENT_ACTION_POINTER_DOWN)
      pointerDown(id,x,y); else
    if(masked==AMOTION_EVENT_ACTION_UP || masked==AMOTION_EVENT_ACTION_POINTER_UP)
      pointerUp(id,x,y);
    }

  // All motion is owned here. It must never become a mouse click in MenuRoot.
  return 1;
  }
#endif

void AndroidInput::Controller::pointerDown(int id, float x, float y) {
  if(wheel.open) {
    // NB fix 111: the wheel takes the touches; the finger may slide over the slots, the choice is where it goes up
    if(wheel.pointer<0) {
      wheel.pointer = id;
      wheel.slot    = wheelSlotAt(x,y);
      wheel.downAt  = Application::tickCount();
      }
    return;
    }
  controls.down(id,x,y,Application::tickCount());
  }

void AndroidInput::Controller::pointerMove(int id, float x, float y) {
  if(wheel.open) {
    if(id==wheel.pointer)
      wheel.slot = wheelSlotAt(x,y);
    return;
    }
  controls.move(id,x,y);
  }

void AndroidInput::Controller::pointerUp(int id, float x, float y) {
  if(wheel.open) {
    if(id!=wheel.pointer)
      return;
    const int  k    = wheelSlotAt(x,y);
    const bool held = Application::tickCount()-wheel.downAt>=600;
    wheelToggle(false);
    if(k>=0 && wheelPick)
      wheelPick(k,held);
    return;
    }
  controls.up(id,x,y);
  }

void AndroidInput::Controller::wheelToggle(bool open) {
  if(wheel.open==open)
    return;
  wheel = Wheel();
  wheel.open = open;
  if(open) {
    controls.cancel();   // the fingers on the buttons go up
    Gothic::inst().pushPause();
    } else {
    Gothic::inst().popPause();
    }
  }

/// the slot under a point: 0 on the top, then clockwise; -1 in the middle (closes the wheel) or far out
int AndroidInput::Controller::wheelSlotAt(float x, float y) const {
  const float cx = screenW*0.5f, cy = screenH*0.5f;
  const float R  = screenH*0.42f, r = screenH*0.15f;
  const float dx = x-cx, dy = y-cy;
  const float d  = std::sqrt(dx*dx+dy*dy);
  if(d<r || d>R*1.3f)
    return -1;
  float ang = std::atan2(dy,dx)*180.f/float(M_PI)+90.f;   // 0 on the top
  if(ang<0)
    ang += 360.f;
  return int(std::floor((ang+20.f)/40.f))%9;   // NB fix 112: 9 slots of 40 degrees
  }

Mobile::Rect AndroidInput::Controller::wheelSlot(int k) const {
  const float cx = screenW*0.5f, cy = screenH*0.5f;
  const float R  = screenH*0.42f, r = screenH*0.15f;
  const float m  = (R+r)*0.5f;
  const float a  = (float(k)*40.f-90.f)*float(M_PI)/180.f;
  const float s  = screenH*0.14f;
  const float x  = cx+std::cos(a)*m, y = cy+std::sin(a)*m-s*0.12f;
  return {x-s/2,y-s/2,s,s};
  }

void AndroidInput::Controller::paintWheel(Painter& p, Font& font) {
  const float cx = screenW*0.5f, cy = screenH*0.5f;
  const float R  = screenH*0.42f, r = screenH*0.15f;
  fill(p,{0,0,screenW,screenH},Color(0.f,0.f,0.f,0.45f));

  // NB fix 112: the sectors - a ring cut in 9, the chosen one is blue. The painter puts the corners on whole
  // pixels: the small triangles of a sector overlap a little and the colors are not transparent, else lines show
  // between them; the gaps between the sectors are drawn as dark lines over them
  constexpr int   steps = 12;
  constexpr float sect  = 40.f*float(M_PI)/180.f;
  for(int k=0; k<9; ++k) {
    const float a0 = (float(k)*40.f-90.f-20.f)*float(M_PI)/180.f;
    const Color c  = k==wheel.slot ? Color(0.17f,0.38f,0.72f,1.f) : Color(0.07f,0.08f,0.09f,1.f);
    p.setBrush(Brush(c));
    for(int i=0; i<steps; ++i) {
      const float t0 = a0+float(i)*sect/float(steps);
      const float t1 = std::min(a0+sect,t0+sect/float(steps)+0.01f);
      const float ri = r-1.f, ro = R+1.f;
      const float ix0 = cx+std::cos(t0)*ri, iy0 = cy+std::sin(t0)*ri;
      const float ix1 = cx+std::cos(t1)*ri, iy1 = cy+std::sin(t1)*ri;
      const float ox0 = cx+std::cos(t0)*ro, oy0 = cy+std::sin(t0)*ro;
      const float ox1 = cx+std::cos(t1)*ro, oy1 = cy+std::sin(t1)*ro;
      p.drawTriangle(ix0,iy0,0.f,0.f, ox0,oy0,0.f,0.f, ox1,oy1,0.f,0.f);
      p.drawTriangle(ix0,iy0,0.f,0.f, ox1,oy1,0.f,0.f, ix1,iy1,0.f,0.f);
      }
    }
  for(int k=0; k<9; ++k) {
    const float a = (float(k)*40.f-90.f-20.f)*float(M_PI)/180.f;
    stroke(p,cx+std::cos(a)*(r-2.f),cy+std::sin(a)*(r-2.f),cx+std::cos(a)*(R+2.f),cy+std::sin(a)*(R+2.f),
           std::max(2.f,screenH*0.006f),Color(0.f,0.f,0.f,1.f));
    }

  // the numbers under the models, the name of the chosen one in the middle
  setFontSize(p,font,15.f*controls.unit());
  for(int k=0; k<9; ++k) {
    if(hud.wheelName[size_t(k)].empty())
      continue;
    const auto  s = wheelSlot(k);
    const Mobile::Rect t = {s.x,s.y+s.h*0.92f,s.w,s.h*0.3f};
    if(hud.wheelCount[size_t(k)]>1)
      drawCentered(p,font,t,std::to_string(hud.wheelCount[size_t(k)]));
    }
  setFontSize(p,font,17.f*controls.unit());
  std::string mid = "Ko\xC5\x82o szybkiego wyboru";
  if(0<=wheel.slot && wheel.slot<9)
    mid = hud.wheelName[size_t(wheel.slot)].empty() ? std::string("(puste - dodaj w ekwipunku)") : hud.wheelName[size_t(wheel.slot)];
  const auto sz = font.textSize(mid);
  p.setBrush(Brush(Color(1.f,1.f,1.f)));
  p.drawText(int(cx-float(sz.w)/2),int(cy+float(sz.h)/3),mid);
  }

void AndroidInput::Controller::physical(Mobile::Key key, bool down) {
  controls.physical(key,down);
  }

void AndroidInput::Controller::applyPreferences() {
  const auto pref = preferences();
  controls.preferences(float(pref.buttons)/100.f,float(pref.deadzone)/100.f,float(pref.sensitivity)/100.f);
  padSensitivity = float(pref.sensitivity)/100.f;
  pad.style(pref.padStyle!=0 ? Mobile::Gamepad::Style::Touch : Mobile::Gamepad::Style::Diagonal);
  // the game is vanilla: the fast forward is on the HUD and in the settings only when a mod has asked for it
  controls.features(Scripting::ModHost::inst().fastForwardWanted(),pref.strafe!=0);
  WorldObjects::peacefulFocus.store(pref.peaceful!=0);
  PlayerControl::partialFocus.store(pref.partialFocus!=0);   // NB fix 194
  PlayerControl::freeAim.store(pref.freeAim!=0);             // NB fix 322
  NbLog::setLevel(pref.logLevel);                             // NB fix 203
  Tts::mode  .store(pref.tts);                                // NB fix 320
  Tts::female.store(pref.ttsFemale);
  Tts::speed .store(pref.ttsSpeed);
  if(pref.tts==Tts::Off)
    Tts::stop();
  GameScript::nbAcrobaticPref.store(pref.acrobatic);
  }

void AndroidInput::Controller::loadHudPlaces() {
  std::map<std::string,Mobile::HudPlace> places;
  for(const char* id:Mobile::HudIds) {
    const std::string key = id;
    const int x = Gothic::settingsGetI(HudSection,(key+"_x").c_str());
    const int y = Gothic::settingsGetI(HudSection,(key+"_y").c_str());
    const int h = Gothic::settingsGetI(HudSection,(key+"_h").c_str());
    const int sz = Gothic::settingsGetI(HudSection,(key+"_s").c_str());   // 0: the normal size, else step+1
    Mobile::HudPlace place;
    if(x>0 && y>0) {
      place.placed = true;
      place.x      = std::clamp(float(x-1)/1000.f,0.f,1.f);
      place.y      = std::clamp(float(y-1)/1000.f,0.f,1.f);
      }
    place.hidden = h!=0;
    if(sz>=1 && sz<=Mobile::HudSizeSteps)
      place.size = sz-1;
    if(place.placed || place.hidden || place.size!=Mobile::HudPlace().size)
      places[key] = place;
    }
  controls.hudPlaces(places);
  }

void AndroidInput::Controller::saveHudPlaces() {
  const auto& places = controls.hudPlaces();
  for(const char* id:Mobile::HudIds) {
    const std::string key = id;
    const auto        it  = places.find(key);
    const bool        has = it!=places.end();
    const auto        p   = has ? it->second : Mobile::HudPlace();
    Gothic::settingsSetI(HudSection,(key+"_x").c_str(),has && p.placed ? int(std::lround(p.x*1000.f))+1 : 0);
    Gothic::settingsSetI(HudSection,(key+"_y").c_str(),has && p.placed ? int(std::lround(p.y*1000.f))+1 : 0);
    Gothic::settingsSetI(HudSection,(key+"_h").c_str(),has && p.hidden ? 1 : 0);
    Gothic::settingsSetI(HudSection,(key+"_s").c_str(),has && p.size!=Mobile::HudPlace().size ? p.size+1 : 0);
    }
  Gothic::flushSettings();
  }

bool AndroidInput::Controller::update(Window& window, Mobile::Mode mode) {
  const bool changed = controls.mode()!=mode;
  screenW = float(window.w());
  screenH = float(window.h());
  controls.configure(screenW,screenH,mode);
  applyPreferences();
  if(paused && !controls.settingsVisible()) {
    Gothic::inst().popPause();
    paused = false;
    }

  if(wheel.open && mode!=Mobile::Mode::Game)
    wheelToggle(false);   // NB fix 111: a dialog, the inventory, the death close the wheel
  controls.tick(Application::tickCount());
#if defined(_WIN32)
  WinPad::poll(pad);
#endif
  pad.update(controls,mode,Application::tickCount(),padSensitivity);
  if(const int step = pad.takeCategoryStep(); step!=0 && action) {
    const int count = Mobile::CategoryCount;
    action(Mobile::Special::FirstCategory+(hud.inventoryCategory+step+count)%count);
    }
  for(const auto& input:controls.drain())
    dispatch(window,mode,input);
  // NB fix 159: the action button held for 500 ms on a corpse or a chest - the quick loot, without the normal action
  if(lootPress.state==LootPress::Waiting) {
    if(mode!=Mobile::Mode::Game) {
      lootPress.state = LootPress::Idle;
      } else
    if(Application::tickCount()>=lootPress.downAt+500) {
      lootPress.state = LootPress::Fired;   // its release is not sent
      if(quickLoot && quickLoot()) {
        // NB fix 167: a chest - the action of the game opens it (the inventory takes all), its release a little later
        const auto key  = keyType(Mobile::Key::Action);
        const auto code = Mobile::KeyCodeBase+uint32_t(Mobile::Key::Action);
        KeyEvent down(key,code,Event::M_NoModifier,Event::KeyDown);
        Dispatch::dispatchKeyDown(window,down,code);
        ComboKey rel;
        rel.at   = Application::tickCount()+100;
        rel.key  = Mobile::Key::Action;
        rel.down = false;
        combo.push_back(rel);
        lootPress.state = LootPress::Idle;   // the release of the finger is sent too (the combo sends one more: harmless)
        }
      }
    }
  // NB fix 85, 97: the keys of the quick attack that are due now
  if(!combo.empty()) {
    const uint64_t now = Application::tickCount();
    while(!combo.empty() && (combo.front().at<=now || mode!=Mobile::Mode::Game)) {
      Mobile::Event e;
      e.kind = combo.front().down ? Mobile::Event::Down : Mobile::Event::Up;
      e.key  = combo.front().key;
      combo.erase(combo.begin());
      // out of the game only the releases are sent
      if(mode==Mobile::Mode::Game || e.kind==Mobile::Event::Up)
        dispatch(window,Mobile::Mode::Game,e);
      }
    }
  if(controls.takeHudChanged())
    saveHudPlaces();
  return changed;
  }

void AndroidInput::Controller::dispatch(Window& window, Mobile::Mode mode, const Mobile::Event& input) {
  switch(input.kind) {
    case Mobile::Event::MenuTouch:
      if(menuTouch)
        menuTouch(input.x,input.y,int(input.code));
      break;
    case Mobile::Event::Tap:
      if(menuTap)
        menuTap(input.x,input.y);
      break;
    case Mobile::Event::Scroll:
      if(menuScroll)
        menuScroll(input.y);
      break;
    case Mobile::Event::Special:
      onSpecial(int(input.code));
      break;
    case Mobile::Event::Look:
      if(mode==Mobile::Mode::Game && look)
        look(input.x,input.y);
      break;
    case Mobile::Event::WorldTap:
      if(mode==Mobile::Mode::Game && worldTap)
        worldTap(input.x,input.y);
      break;
    case Mobile::Event::Text: {
      // Text input has no key: the character is the key code
      KeyEvent down(input.code,Event::M_NoModifier,Event::KeyDown);
      KeyEvent up  (input.code,Event::M_NoModifier,Event::KeyUp);
      Dispatch::dispatchKeyDown(window,down,256+input.code);
      Dispatch::dispatchKeyUp  (window,up,  256+input.code);
      break;
      }
    case Mobile::Event::Down:
    case Mobile::Event::Up: {
      const auto key  = keyType(input.key);
      const auto code = Mobile::KeyCodeBase+uint32_t(input.key);
      // NB fix 159: the action on a corpse or a chest waits for the release (a tap) or for the long press (update)
      if(input.key==Mobile::Key::Action) {
        if(input.kind==Mobile::Event::Down && mode==Mobile::Mode::Game && lootFocus && lootFocus()) {
          lootPress.state  = LootPress::Waiting;
          lootPress.downAt = Application::tickCount();
          break;
          }
        if(input.kind==Mobile::Event::Up && lootPress.state!=LootPress::Idle) {
          const bool tap = lootPress.state==LootPress::Waiting;
          lootPress.state = LootPress::Idle;
          if(tap) {
            // a tap: the normal action now; its release a little later (the game reads the press in its next tick)
            KeyEvent down(key,code,Event::M_NoModifier,Event::KeyDown);
            Dispatch::dispatchKeyDown(window,down,code);
            ComboKey rel;
            rel.at   = Application::tickCount()+100;
            rel.key  = Mobile::Key::Action;
            rel.down = false;
            combo.push_back(rel);
            }
          break;
          }
        }
      if(input.kind==Mobile::Event::Down) {
        KeyEvent event(key,code,Event::M_NoModifier,Event::KeyDown);
        Dispatch::dispatchKeyDown(window,event,code);
        } else {
        KeyEvent event(key,code,Event::M_NoModifier,Event::KeyUp);
        Dispatch::dispatchKeyUp(window,event,code);
        }
      break;
      }
    }
  }

void AndroidInput::Controller::onSpecial(int id) {
  if(id==Mobile::Special::Settings || id==Mobile::Special::EditHud || id==Mobile::Special::HudDone) {
    // The game stays paused while the settings are open
    if(controls.settingsVisible() && !paused) {
      Gothic::inst().pushPause();
      paused = true;
      } else
    if(paused) {
      Gothic::inst().popPause();
      paused = false;
      }
    return;
    }
  if(id==Mobile::Special::HudReset)
    return;
  if(id==Mobile::Special::Wheel) {
    wheelToggle(!wheel.open);   // NB fix 111
    return;
    }
  // NB fix 98: QUICK (Special::QuickAttack) goes to PlayerControl::quickAttack (MainWindow::onMobileAction)

  const int setting = id-Mobile::Special::FirstSetting;
  if(0<=setting && setting<Mobile::SettingCount) {
    const char* name = SettingNames[setting];
    int         cur  = Gothic::settingsGetI(Section,name);
    if(setting==Mobile::SettingTtsSpeed && cur<50)
      cur = 100;   // NB fix 321: never saved
    const int   next = nextValue(setting,cur);
    Resources::device().waitIdle();
    Gothic::settingsSetI(Section,name,next);
    Gothic::flushSettings();
    applyPreferences();
    return;
    }

  if(action)
    action(id);
  }

void AndroidInput::Controller::releaseIcons() {
  for(auto& i:icons)
    i = Sprite();
  }

void AndroidInput::Controller::loadIcons(TextureAtlas& atlas) {
  for(size_t i=0; i<icons.size(); ++i) {
    const Pixmap pm = TouchAsset::pixmap(IconFiles[i]);
    if(pm.w()!=pm.h() || pm.format()!=TextureFormat::RGBA8)
      throw std::runtime_error(std::string("unexpected format of the touch icon: ")+IconFiles[i]);
    const int iconSize = int(pm.w());
    iconPx[i] = float(iconSize);
    icons[i] = atlas.load(pm);
    // The last reference to a page of the atlas crashes in Tempest (RectAllocator::Node::decref climbs to the root of the
    // page and calls remove() of its null owner). One reference of every icon is kept until the process ends.
    static auto* keepAlive = new std::vector<Sprite>();
    keepAlive->push_back(icons[i]);

    // Glyphs are centered by their visible pixels, not by the bounds of the cell
    const auto* data = reinterpret_cast<const uint8_t*>(pm.data());
    int x0 = iconSize, y0 = iconSize, x1 = -1, y1 = -1;
    for(int y=0; y<iconSize; ++y) {
      for(int x=0; x<iconSize; ++x) {
        if(data[(size_t(y)*size_t(iconSize)+size_t(x))*4+3]<GlyphAlpha)
          continue;
        x0 = std::min(x0,x);
        x1 = std::max(x1,x);
        y0 = std::min(y0,y);
        y1 = std::max(y1,y);
        }
      }
    if(x1>=x0)
      ink[i] = {float(x0),float(y0),float(x1-x0+1),float(y1-y0+1)}; else
      ink[i] = {0,0,iconPx[i],iconPx[i]};
    }
  }

int AndroidInput::Controller::iconFor(const Mobile::Button& b) const {
  const bool game      = controls.gameLayout();
  const bool inventory = controls.mode()==Mobile::Mode::Inventory;

  if(b.character!=0)
    return NoIcon;

  switch(b.special) {
    case Mobile::Special::None:
      break;
    case Mobile::Special::Keyboard:
      return IconKeyboard;
    case Mobile::Special::Settings:
      return controls.settingsVisible() ? IconBack : IconSettings;
    case Mobile::Special::Target:
      // the lock of the aim is on: the icon of the lock
      return hud.targetLocked ? IconTargetLock : IconTarget;
    case Mobile::Special::Spell:
      return IconSpells;
    case Mobile::Special::Speed:
      return IconFastForward;
    case Mobile::Special::QuickSave:
      return IconSave;
    case Mobile::Special::Sprint:
      return IconSprint;
    case Mobile::Special::QuickAttack:
      return IconQuickAttack;
    default:
      if(inventory && b.special>=Mobile::Special::FirstCategory &&
         b.special<Mobile::Special::FirstCategory+Mobile::CategoryCount)
        return IconCategoryAll+b.special-Mobile::Special::FirstCategory;
      return NoIcon;
    }

  if(game && b.key==Key::Action)
    return hud.actionIcon;

  if(inventory) {
    switch(b.key) {
      case Key::Enter:  return IconInvUse;
      case Key::Weapon: return hud.inventoryTransfer ? IconInvTransfer : IconInvDrop;
      case Key::Jump:   return IconInvStack;   // the whole stack: its own icon, else it looks like the button of one item
      case Key::Up:     return IconInvUp;
      case Key::Down:   return IconInvDown;
      default:          break;
      }
    }

  if(controls.mode()==Mobile::Mode::Video && b.key==Key::Escape)
    return IconSkip;
  if(controls.mode()==Mobile::Mode::Dialog && b.label=="MENU")
    return IconPause;
  if(controls.mode()==Mobile::Mode::Lockpick && b.key==Key::Down)
    return IconBack;

  switch(b.key) {
    case Key::Escape:     return game ? IconPause : IconBack;
    case Key::Status:     return IconStatus;
    case Key::Log:        return IconJournal;
    case Key::Map:        return IconMap;
    case Key::Jump:       return game ? IconJump : IconTransfer;
    case Key::AttackLeft: return IconAttackLeft;
    case Key::AttackRight:return IconAttackRight;
    case Key::Walk:       return IconWalk;
    case Key::Left:       return IconLeft;
    case Key::Right:      return IconRight;
    case Key::StrafeLeft: return IconLeft;
    case Key::StrafeRight:return IconRight;
    case Key::Block:      return IconBlock;
    case Key::Sneak:      return IconSneak;
    case Key::Inventory:  return IconInventory;
    case Key::Weapon:     return game ? IconWeapon : IconTransfer;
    case Key::Up:         return game && b.id!="stepforward" ? NoIcon : IconUp;
    case Key::Down:       return game && b.id!="stepback"    ? NoIcon : IconDown;
    case Key::Enter:      return game ? (b.id=="human" ? IconHuman : IconBack) : IconConfirm;
    default:              break;
    }
  return NoIcon;
  }

void AndroidInput::Controller::paintSprite(Painter& p, Icon id, const Mobile::Rect& r, float alpha) const {
  p.setBrush(Brush(icons[size_t(id)],Color(1.f,1.f,1.f,alpha)));
  p.drawRect(r.x,r.y,r.w,r.h,0.f,0.f,iconPx[size_t(id)],iconPx[size_t(id)]);
  }

void AndroidInput::Controller::paintHotbarSlot(Painter& p, Font&, size_t index) {
  const auto& b = controls.buttons()[index];
  const auto& r = b.rect;

  fill(p,r,Color(0.008f,0.012f,0.018f,0.88f));
  const bool selected = hud.active==int(b.key)-int(Key::One);
  paintSprite(p,controls.pressed(index) || selected ? IconInvSlotSelected : IconInvSlot,r,b.enabled ? 0.95f : 0.65f);
  }

void AndroidInput::Controller::paintButton(Painter& p, Font& font, size_t index) {
  const auto& b      = controls.buttons()[index];
  const bool  active = controls.pressed(index) || (b.special==Mobile::Special::Speed && hud.fastForward) ||
                       (b.special==Mobile::Special::Sprint && hud.sprint) ||
                       (b.special==Mobile::Special::Target && hud.targetLocked);
  const bool  game      = controls.gameLayout();
  const bool  inventory = controls.mode()==Mobile::Mode::Inventory;
  const float s         = controls.unit();
  auto        r         = b.rect;

  if(inventory) {
    paintInventoryButton(p,font,index);
    return;
    }

  if(b.bar) {
    // NB fix 42: a status bar in the editor of the HUD - the window draws the bar, here only a light frame over it
    fill(p,r,Color(1.f,1.f,1.f,b.dimmed ? 0.05f : (active ? 0.3f : 0.14f)));
    return;
    }

  const int icon = iconFor(b);
  // NB fix 318: the choice of the arrows/bolts - the button is an arrow on a black circle, the kinds are words (the current one with ">")
  if(b.special>=Mobile::Special::AmmoPick && b.special<Mobile::Special::AmmoPick+Mobile::Special::AmmoPickCount) {
    const bool  now = b.label.rfind("> ",0)==0;
    const float al  = (!b.enabled ? 0.35f : 1.f)*(b.dimmed ? 0.3f : 1.f);
    fill(p,r,active ? Color(0.85f,0.7f,0.42f,0.95f*al) : (now ? Color(0.25f,0.18f,0.05f,0.92f*al) : Color(0.08f,0.06f,0.12f,0.88f*al)));
    const float bd = std::max(1.f,1.5f*s);
    fill(p,{r.x,r.y,r.w,bd},Color(0.95f,0.75f,0.35f,0.9f*al));
    fill(p,{r.x,r.y+r.h-bd,r.w,bd},Color(0.95f,0.75f,0.35f,0.9f*al));
    drawCentered(p,font,r,b.label);
    return;
    }
  if(b.special==Mobile::Special::Ammo) {
    const float cx = r.x+r.w/2, cy = r.y+r.h/2;
    const float ro = std::min(r.w,r.h)*0.46f;
    const float al = (!b.enabled ? 0.3f : active ? 1.f : 0.92f)*(b.dimmed ? 0.3f : 1.f);
    p.setBrush(Brush(Color(0.02f,0.02f,0.02f,0.9f*al)));
    for(int i=0; i<32; ++i) {
      const float t0 = float(i)*float(M_PI)/16.f, t1 = float(i+1)*float(M_PI)/16.f+0.02f;
      p.drawTriangle(cx,cy,0.f,0.f, cx+std::cos(t0)*ro,cy+std::sin(t0)*ro,0.f,0.f, cx+std::cos(t1)*ro,cy+std::sin(t1)*ro,0.f,0.f);
      }
    const Color w(0.95f,0.75f,0.35f,al);
    const float th = std::max(2.f,ro*0.12f);
    // an arrow from the lower left to the upper right: the shaft, the head and two feathers
    const float ax = cx-ro*0.55f, ay = cy+ro*0.55f, bx = cx+ro*0.45f, by = cy-ro*0.45f;
    stroke(p,ax,ay,bx,by,th,w);
    p.setBrush(Brush(w));
    const float hx = cx+ro*0.62f, hy = cy-ro*0.62f;
    p.drawTriangle(hx,hy,0.f,0.f, bx-ro*0.28f,by-ro*0.02f,0.f,0.f, bx+ro*0.02f,by+ro*0.28f,0.f,0.f);
    stroke(p,ax,ay,ax-ro*0.02f,ay-ro*0.34f,th,w);
    stroke(p,ax,ay,ax+ro*0.34f,ay+ro*0.02f,th,w);
    stroke(p,ax+ro*0.17f,ay-ro*0.17f,ax+ro*0.12f,ay-ro*0.46f,th*0.8f,w);
    stroke(p,ax+ro*0.17f,ay-ro*0.17f,ax+ro*0.46f,ay-ro*0.12f,th*0.8f,w);
    return;
    }
  // NB fix 322: the mark of the crosshair in the editor of the HUD - a V on a dark circle, it is dragged to the place of the crosshair
  if(b.special==Mobile::Special::AimMark) {
    const float cx = r.x+r.w/2, cy = r.y+r.h/2;
    const float ro = std::min(r.w,r.h)*0.46f;
    disc(p,cx,cy,ro,Color(0.f,0.f,0.f,0.5f));
    const float th = std::max(2.5f,ro*0.14f), w = ro*0.55f;
    stroke(p,cx-w,cy-w*0.62f+ro*0.2f,cx,cy+ro*0.2f,th,Color(1.f,1.f,1.f,0.95f));
    stroke(p,cx,cy+ro*0.2f,cx+w,cy-w*0.62f+ro*0.2f,th,Color(1.f,1.f,1.f,0.95f));
    return;
    }
  // NB fix 131: the button of the summoned creatures - three small figures on a black circle; its choices are words
  if(b.special==Mobile::Special::Summons) {
    const float cx = r.x+r.w/2, cy = r.y+r.h/2;
    const float ro = std::min(r.w,r.h)*0.46f;
    const float al = (!b.enabled ? 0.3f : active ? 1.f : 0.92f)*(b.dimmed ? 0.3f : 1.f);
    const auto  disc = [&](float x, float y, float rad, const Color& c) {
      p.setBrush(Brush(c));
      for(int i=0; i<24; ++i) {
        const float t0 = float(i)*float(M_PI)/12.f, t1 = float(i+1)*float(M_PI)/12.f+0.03f;
        p.drawTriangle(x,y,0.f,0.f, x+std::cos(t0)*rad,y+std::sin(t0)*rad,0.f,0.f, x+std::cos(t1)*rad,y+std::sin(t1)*rad,0.f,0.f);
        }
      };
    disc(cx,cy,ro,Color(0.02f,0.02f,0.02f,0.9f*al));
    const Color w(0.75f,0.55f,1.f,al);   // violet - the magic of the summoning
    const float hr = ro*0.13f, br = ro*0.20f;
    const float px[3] = {cx-ro*0.42f, cx, cx+ro*0.42f};
    const float py[3] = {cy+ro*0.05f, cy-ro*0.12f, cy+ro*0.05f};
    for(int i=0; i<3; ++i) {
      disc(px[i],py[i]-br*1.25f,hr,w);   // the head
      disc(px[i],py[i]+br*0.55f,br,w);   // the body
      }
    return;
    }
  if(b.special==Mobile::Special::SummonAttack || b.special==Mobile::Special::SummonMode ||
     b.special==Mobile::Special::SummonReset || b.special==Mobile::Special::SkipScene ||
     b.special==Mobile::Special::SummonCall) {
    const bool  wait = b.special==Mobile::Special::SummonCall && hud.summonCallCd>0;   // NB fix 176
    const float al = (!b.enabled || wait ? 0.35f : 1.f)*(b.dimmed ? 0.3f : 1.f);
    fill(p,r,active ? Color(0.85f,0.7f,0.42f,0.95f*al) : Color(0.08f,0.06f,0.12f,0.85f*al));
    const float bd = std::max(1.f,1.5f*s);
    fill(p,{r.x,r.y,r.w,bd},Color(0.75f,0.55f,1.f,0.9f*al));
    fill(p,{r.x,r.y+r.h-bd,r.w,bd},Color(0.75f,0.55f,1.f,0.9f*al));
    std::string label = b.label;
    if(b.special==Mobile::Special::SummonMode)
      label = hud.summonPassive ? "PASYWNE" : "AKTYWNE";
    if(wait)
      label = std::to_string(hud.summonCallCd)+" s";
    drawCentered(p,font,r,label);
    return;
    }
  if(b.special==Mobile::Special::Wheel) {
    // NB fix 112: the button of the wheel - two arrows in opposite directions (⇄) on a black circle
    const float cx = r.x+r.w/2, cy = r.y+r.h/2;
    const float ro = std::min(r.w,r.h)*0.46f;
    const float al = (!b.enabled ? 0.3f : active ? 1.f : 0.92f)*(b.dimmed ? 0.3f : 1.f);
    p.setBrush(Brush(Color(0.02f,0.02f,0.02f,0.9f*al)));
    for(int i=0; i<32; ++i) {
      const float t0 = float(i)*float(M_PI)/16.f, t1 = float(i+1)*float(M_PI)/16.f+0.02f;
      p.drawTriangle(cx,cy,0.f,0.f, cx+std::cos(t0)*ro,cy+std::sin(t0)*ro,0.f,0.f, cx+std::cos(t1)*ro,cy+std::sin(t1)*ro,0.f,0.f);
      }
    const Color w(1.f,1.f,1.f,al);
    const float L  = ro*0.95f, th = std::max(2.f,ro*0.13f), hd = ro*0.30f, dy = ro*0.24f;
    // the upper arrow to the right
    stroke(p,cx-L/2,cy-dy,cx+L/2-hd*0.6f,cy-dy,th,w);
    p.setBrush(Brush(w));
    p.drawTriangle(cx+L/2,cy-dy,0.f,0.f, cx+L/2-hd,cy-dy-hd*0.7f,0.f,0.f, cx+L/2-hd,cy-dy+hd*0.7f,0.f,0.f);
    // the lower arrow to the left
    stroke(p,cx+L/2,cy+dy,cx-L/2+hd*0.6f,cy+dy,th,w);
    p.setBrush(Brush(w));
    p.drawTriangle(cx-L/2,cy+dy,0.f,0.f, cx-L/2+hd,cy+dy-hd*0.7f,0.f,0.f, cx-L/2+hd,cy+dy+hd*0.7f,0.f,0.f);
    return;
    }
  if(icon==NoIcon) {
    if(game && Key::One<=b.key && b.key<=Key::Zero) {
      paintHotbarSlot(p,font,index);
      return;
      }

    // NB fix 321: the page of the settings - titled groups, rows with the name on the left and the value on the right
    if(controls.settingsVisible()) {
      const int  st    = b.special-Mobile::Special::FirstSetting;
      const bool isSet = 0<=st && st<Mobile::SettingCount;
      if(isSet || b.special==Mobile::Special::EditHud || b.special==Mobile::Special::Heading) {
        const Color gold(1.0f,0.82f,0.45f);
        // the panel behind all of it is drawn with the first title
        if(b.special==Mobile::Special::Heading) {
          const auto& all = controls.buttons();
          size_t first = all.size();
          float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
          for(size_t i=0; i<all.size(); ++i) {
            const auto& o = all[i];
            const int   k = o.special-Mobile::Special::FirstSetting;
            if(o.special==Mobile::Special::Heading || o.special==Mobile::Special::EditHud || (0<=k && k<Mobile::SettingCount)) {
              if(first==all.size())
                first = i;
              x0 = std::min(x0,o.rect.x);          y0 = std::min(y0,o.rect.y);
              x1 = std::max(x1,o.rect.x+o.rect.w); y1 = std::max(y1,o.rect.y+o.rect.h);
              }
            }
          if(first==index) {
            // the whole screen: a dark backdrop (the menu of the game is behind it) with a thin golden frame
            (void)x0; (void)y0; (void)x1; (void)y1;
            const Mobile::Rect panel = {0.f,0.f,controls.screenWidth(),controls.screenHeight()};
            fill(p,panel,Color(0.012f,0.010f,0.009f,0.94f));
            const float fr = 10.f*s, fw = std::max(1.f,1.5f*s);
            fill(p,{fr,fr,panel.w-2*fr,fw},Color(0.70f,0.52f,0.22f,0.6f));
            fill(p,{fr,panel.h-fr-fw,panel.w-2*fr,fw},Color(0.70f,0.52f,0.22f,0.6f));
            fill(p,{fr,fr,fw,panel.h-2*fr},Color(0.70f,0.52f,0.22f,0.6f));
            fill(p,{panel.w-fr-fw,fr,fw,panel.h-2*fr},Color(0.70f,0.52f,0.22f,0.6f));
            }
          setFontSize(p,font,std::min(16.f*s,r.h*0.62f));
          drawAligned(p,font,r,b.label,Color(0.96f,0.76f,0.34f),-1,4.f*s);
          const float th = std::max(1.f,1.5f*s);
          fill(p,{r.x,r.y+r.h-th,r.w,th},Color(0.75f,0.55f,0.24f,0.45f));
          fill(p,{r.x,r.y+r.h-th,std::min(r.w,56.f*s),th},Color(1.0f,0.80f,0.36f,0.95f));
          return;
          }
        const std::string text = isSet ? settingText(st,b.label) : b.label;
        const SettingView view = isSet ? splitSetting(st,text) : SettingView{b.label,"",-1};
        const float       pad  = 14.f*s;
        fill(p,r,active ? Color(0.32f,0.21f,0.07f,0.93f) : Color(0.05f,0.044f,0.037f,0.82f));
        const float th = std::max(1.f,s);
        fill(p,{r.x,r.y+r.h-th,r.w,th},Color(0.55f,0.42f,0.20f,0.30f));
        fill(p,{r.x,r.y,std::max(2.f,3.f*s),r.h},view.toggle==1 || !isSet ? Color(0.90f,0.66f,0.24f,0.95f) : Color(0.45f,0.34f,0.17f,0.75f));
        setFontSize(p,font,std::min(18.f*s,r.h*0.6f));
        if(!isSet) {
          drawCentered(p,font,r,view.name,gold);
          return;
          }
        drawAligned(p,font,r,view.name,Color(0.93f,0.89f,0.79f),-1,pad);
        if(view.toggle>=0) {
          const float sh = std::min(26.f*s,r.h*0.56f);
          toggleSwitch(p,r.x+r.w-pad-sh*2,r.y+(r.h-sh)/2,sh*2,sh,view.toggle==1,1.f);
          } else {
          const bool off = view.value=="OFF";
          drawAligned(p,font,r,view.value,off ? Color(0.62f,0.58f,0.50f) : gold,1,pad);
          }
        return;
        }
      }

    // Plain text button with a border
    fill(p,r,active ? Color(0.85f,0.7f,0.42f,0.95f) : Color(0.5f,0.48f,0.42f,0.7f));
    const float border = 1.5f*s;
    r.x += border;
    r.y += border;
    r.w -= 2*border;
    r.h -= 2*border;
    fill(p,r,active ? Color(0.35f,0.22f,0.07f,0.9f) : Color(0.035f,0.03f,0.025f,0.65f));

    setFontSize(p,font,(controls.settingsVisible() ? 18.f : game ? 11.f : 16.f)*s);
    const int setting = b.special-Mobile::Special::FirstSetting;
    if(0<=setting && setting<Mobile::SettingCount)
      drawCentered(p,font,r,settingText(setting,b.label)); else
      drawCentered(p,font,r,b.label);
    return;
    }

  const float cx  = r.x+r.w/2;
  const float cy  = r.y+r.h/2;
  const float rad = std::min(r.w,r.h)/2;

  // Top bar buttons are drawn as bare glyphs
  const bool utility = game && (b.key==Key::Escape || b.key==Key::Status || b.key==Key::Log ||
                                b.key==Key::Map || b.key==Key::Inventory);
  // a button that is switched off is only a ghost in the editor of the HUD
  const float ghost = b.dimmed ? 0.3f : 1.f;
  paintSprite(p,active ? IconButtonPressed : IconButton,{cx-rad,cy-rad,rad*2,rad*2},ghost);

  const float alpha = (!b.enabled ? 0.28f : active ? 1.f : 0.9f)*ghost;
  p.setBrush(Brush(icons[size_t(icon)],Color(0.88f,0.92f,0.95f,alpha)));
  const auto& uv     = ink[size_t(icon)];
  const float size   = rad*(utility ? 1.35f : 1.32f);
  const float factor = size/std::max(uv.w,uv.h);
  const float iw     = uv.w*factor;
  const float ih     = uv.h*factor;
  p.drawRect(cx-iw/2,cy-ih/2,iw,ih,uv.x,uv.y,uv.x+uv.w,uv.y+uv.h);
  }

void AndroidInput::Controller::paintInventoryButton(Painter& p, Font& font, size_t index) {
  const auto& b      = controls.buttons()[index];
  const bool  active = controls.pressed(index);
  const float s      = controls.unit();
  const float border = std::max(1.5f,1.5f*s);
  auto        r      = b.rect;
  const float alpha  = b.enabled ? 1.f : 0.4f;

  auto glyph = [&](Icon id, const Mobile::Rect& area, float fitted) {
    const auto& uv   = ink[size_t(id)];
    const float f    = std::min(area.w,area.h)*fitted/std::max(uv.w,uv.h);
    const float iw   = uv.w*f;
    const float ih   = uv.h*f;
    p.setBrush(Brush(icons[size_t(id)],Color(0.88f,0.92f,0.95f,alpha)));
    p.drawRect(area.x+(area.w-iw)/2,area.y+(area.h-ih)/2,iw,ih,uv.x,uv.y,uv.x+uv.w,uv.y+uv.h);
    };

  if(b.special>=Mobile::Special::FirstCategory && b.special<Mobile::Special::FirstCategory+Mobile::CategoryCount) {
    // The selected tab is lit
    const bool selected = b.special-Mobile::Special::FirstCategory==hud.inventoryCategory;
    // NB fix 104: the icons of Hedin's Advanced Inventory (Hedin_Union_Adv_Inventory.vdf in Data), when it is there
    static const char* hedinTab[Mobile::CategoryCount] = {
      "INV_ALL", "INV_WEAPON", "INV_ARMOR", "INV_MAGIC", "INV_MAGIC_RUNE", "INV_FOOD", "INV_POTIONS", "INV_DOC", "INV_OTHER"
      };
    const int cat = b.special-Mobile::Special::FirstCategory;
    // NB fix 121: a tab with a new item - a gold mark in its corner
    const auto newMark = [&]() {
      if(cat<0 || cat>=32 || ((hud.inventoryNew>>cat)&1u)==0)
        return;
      const float s = std::max(6.f,r.w*0.20f);
      fill(p,{r.x+r.w-s-r.w*0.06f-1.f,r.y+r.h*0.06f-1.f,s+2.f,s+2.f},Color(0.f,0.f,0.f,0.80f*alpha));
      fill(p,{r.x+r.w-s-r.w*0.06f,r.y+r.h*0.06f,s,s},Color(0.95f,0.78f,0.25f,alpha));
      };
    if(0<=cat && cat<Mobile::CategoryCount) {
      const std::string name = std::string(hedinTab[cat])+(selected || active ? "_SELECT.TGA" : "_NOT_SELECT.TGA");
      if(auto* t = Resources::loadTexture(name)) {
        p.setBrush(Brush(*t,Color(1.f,1.f,1.f,alpha)));
        p.drawRect(r.x,r.y,r.w,r.h,0.f,0.f,float(t->w()),float(t->h()));
        newMark();
        return;
        }
      }
    frame(p,r,border,active || selected,true);
    if(selected)
      fill(p,{r.x+border,r.y+border,r.w-2*border,r.h-2*border},Color(0.16f,0.20f,0.25f,0.97f));
    glyph(Icon(IconCategoryAll+b.special-Mobile::Special::FirstCategory),r,0.82f);
    newMark();
    return;
    }

  if(b.key==Key::Escape) {
    frame(p,r,border,active);
    const float m = r.w*0.28f;
    const Color c(0.88f,0.92f,0.95f,0.95f);
    stroke(p,r.x+m,r.y+m,r.x+r.w-m,r.y+r.h-m,std::max(2.f,r.w*0.09f),c);
    stroke(p,r.x+r.w-m,r.y+m,r.x+m,r.y+r.h-m,std::max(2.f,r.w*0.09f),c);
    return;
    }

  if(b.key==Key::Enter || b.key==Key::Weapon || b.key==Key::Sneak || b.key==Key::Walk) {
    // NB fix 99: the inventory draws these buttons with their words on the card of the item; only the press is lit here
    if(active)
      fill(p,r,Color(0.85f,0.70f,0.42f,0.35f));
    return;
    }
  frame(p,r,border,active,b.enabled);
  glyph(IconInvStack,r,0.68f);
  }

void AndroidInput::Controller::paintStick(Painter& p) {
  const auto  r      = controls.stickArea();
  const float cx     = controls.stickCenterX();
  const float cy     = controls.stickCenterY();
  const bool  active = controls.stickActive();
  const float alpha  = active ? 0.9f : 0.12f;   // only a hint of the place until the finger is down

  paintSprite(p,IconJoystickBase,{cx-r.w/2,cy-r.h/2,r.w,r.h},alpha);

  if(active) {
    // Arrows of the directions
    const float reach = r.w*0.40f;
    const float a     = r.w*0.028f;
    p.setBrush(Brush(Color(1.f,1.f,1.f,0.5f)));
    p.drawTriangle(cx,cy-reach-a,0.f,0.f, cx-a*1.3f,cy-reach+a,0.f,0.f, cx+a*1.3f,cy-reach+a,0.f,0.f);
    p.drawTriangle(cx,cy+reach+a,0.f,0.f, cx+a*1.3f,cy+reach-a,0.f,0.f, cx-a*1.3f,cy+reach-a,0.f,0.f);
    p.drawTriangle(cx-reach-a,cy,0.f,0.f, cx-reach+a,cy+a*1.3f,0.f,0.f, cx-reach+a,cy-a*1.3f,0.f,0.f);
    p.drawTriangle(cx+reach+a,cy,0.f,0.f, cx+reach-a,cy-a*1.3f,0.f,0.f, cx+reach-a,cy+a*1.3f,0.f,0.f);
    }

  const float thumb = r.w*0.455f;
  const float tx    = cx+controls.stickX()*r.w*0.3f;
  const float ty    = cy+controls.stickY()*r.h*0.3f;
  paintSprite(p,IconJoystickThumb,{tx-thumb/2,ty-thumb/2,thumb,thumb},alpha);
  }

void AndroidInput::Controller::paint(PaintEvent& event) {
  Painter p(event);
  Font    font = Application::defaultFont();
  font.setBold(true);
  setFontSize(p,font,16*controls.unit());

  const size_t count = controls.buttons().size();
  for(size_t i=0; i<count; ++i) {
    if(controls.buttons()[i].visible)
      paintButton(p,font,i);
    }

  if(controls.editingHud()) {
    setFontSize(p,font,15*controls.unit());
    const float s = controls.unit();
    const Mobile::Rect r = {screenW*0.25f,screenH*0.5f-92*s,screenW*0.5f,60*s};
    drawCentered(p,font,r,"Drag a button to move it, tap it to hide or show it");
    }
  // NB fix 322: the crosshair of the free aiming, a bit above the middle of the screen: a V of the bow and the crossbow, three small
  // ticks of a spell; green when a creature in range is under it, white otherwise
  if(hud.aimCross && controls.gameLayout() && !controls.settingsVisible()) {
    const float s  = controls.unit();
    float fx = 0.f, fy = 0.f;
    controls.aimFraction(fx,fy);   // where the player has put it in the editor of the HUD
    const float cx = screenW*fx, cy = screenH*fy;
    const Color edge(0.f,0.f,0.f,0.7f);
    const Color col = hud.aimInRange ? Color(0.30f,0.95f,0.30f,0.95f) : Color(1.f,1.f,1.f,0.95f);
    // a V of the half width w pointing along the angle ang (the tip at (x, y)): both arms of the same length
    auto tick = [&](float x, float y, float w, float th, float ang) {
      const float ca = std::cos(ang), sa = std::sin(ang);
      auto arm = [&](float dx, float dy, float& ox, float& oy) {   // the end of an arm: (dx, dy) of the V pointing down, rotated
        ox = x+dx*ca-dy*sa;
        oy = y+dx*sa+dy*ca;
        };
      float lx,ly,rx,ry;
      arm(-w,-w*0.62f,lx,ly);
      arm( w,-w*0.62f,rx,ry);
      const float te = th+2*s;
      stroke(p,lx,ly,x,y,te,edge);
      stroke(p,x,y,rx,ry,te,edge);
      disc(p,x,y,te*0.5f,edge);
      disc(p,lx,ly,te*0.5f,edge);
      disc(p,rx,ry,te*0.5f,edge);
      stroke(p,lx,ly,x,y,th,col);
      stroke(p,x,y,rx,ry,th,col);
      disc(p,x,y,th*0.5f,col);
      disc(p,lx,ly,th*0.5f,col);
      disc(p,rx,ry,th*0.5f,col);
      };
    if(hud.aimMagic) {
      // three small V's in a triangle, each tip pointing at the middle: the top one down, the lower ones up and inward
      const float k  = 11.f*s;
      const float th = std::max(2.f,2.f*s);
      const float w  = 0.55f*k;
      const float r  = 1.0f*k;                       // the distance of the tips from the middle
      const float pi = 3.14159265f;
      for(int i=0;i<3;++i) {
        const float a  = -pi*0.5f+float(i)*2.f*pi/3.f;   // the top, the lower right, the lower left
        const float tx = cx+r*std::cos(a), ty = cy+r*std::sin(a);
        tick(tx,ty,w,th,a+pi*0.5f);                  // the tip towards the middle (the V open away from it)
        }
      } else {
      tick(cx,cy,13.f*s,std::max(2.5f,2.6f*s),0.f);   // the bottom of the V is the aimed point
      }
    }

  if(controls.settingsVisible())
    return;
  if(controls.mode()==Mobile::Mode::Menu && !controls.typing() && !controls.editingHud())
    return;

  const bool game = controls.gameLayout();
  if(game || controls.mode()==Mobile::Mode::Inventory) {
    if(game && (controls.movementAvailable() || controls.editingHud())) {
      paintStick(p);
      }
    if(game && wheel.open)
      paintWheel(p,font);   // NB fix 111
    return;
    }
  }

#endif
