#include "mobilecontrolsmodel.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace Mobile;

namespace {
constexpr size_t   MaxFingers     = 16;
constexpr uint64_t RepeatDelay    = 400;
constexpr uint64_t RepeatInterval = 120;

// Distances are in layout units, multiplied by Controls::unit()
constexpr float    TapSlop        = 22.f;
constexpr uint64_t HoldTime       = 600;   // ms: a button of the HUD held in the editor is hidden or shown
constexpr float    SwipeDistance  = 42.f;

constexpr float    CameraYawSpan   = 180.f;
constexpr float    CameraPitchSpan = 100.f;
constexpr float    StickTurnRate   = 100.f;
constexpr float    StickPressAt    = 0.30f;
constexpr float    StickReleaseAt  = 0.20f;

constexpr float    MenuGestureSplit = 0.42f;

// The buttons of the HUD in the editor are solid: they are round, so a button is free when the distance between the
// centers is not less than the sum of the radii (and a small gap).
constexpr float    HudGap = 3.f;   // layout units, multiplied by Controls::unit()

/// A button of the HUD (not the DONE and RESET, not the hotbar) that blocks the way of the others
bool isHudIcon(const Button& b) {
  return !b.id.empty() && b.visible && !b.bar;
  }

/// true when a round button of the HUD with the center (px,py) and the radius r touches another one
bool hudCollides(const std::vector<Button>& layout, size_t self, float px, float py, float r, float gap) {
  for(size_t i=0; i<layout.size(); ++i) {
    if(i==self || !isHudIcon(layout[i]))
      continue;
    const auto& o    = layout[i].rect;
    const float need = r+o.w/2+gap;
    if(std::hypot(px-(o.x+o.w/2),py-(o.y+o.h/2))<need-0.01f)
      return true;
    }
  return false;
  }

/// Moves the center (px,py) of a dragged button out of the other buttons of the HUD, along the line from their
/// center, so the button slides around an obstacle instead of sticking to it. It stays on the screen.
/// false: there is no free place that is near (a corner between the buttons), the caller keeps the old place.
bool hudResolve(const std::vector<Button>& layout, size_t self, float width, float height, float gap,
                float& px, float& py) {
  const float r = layout[self].rect.w/2;
  auto keep = [&]() {
    px = std::clamp(px,r,width -r);
    py = std::clamp(py,r,height-r);
    };
  keep();
  for(int pass=0; pass<16; ++pass) {
    bool moved = false;
    for(size_t i=0; i<layout.size(); ++i) {
      if(i==self || !isHudIcon(layout[i]))
        continue;
      const auto& o    = layout[i].rect;
      const float ox   = o.x+o.w/2;
      const float oy   = o.y+o.h/2;
      const float need = r+o.w/2+gap;
      float       dx   = px-ox;
      float       dy   = py-oy;
      float       d    = std::hypot(dx,dy);
      if(d>=need-0.01f)
        continue;
      if(d<0.001f) {
        dx = 1; dy = 0; d = 1;
        }
      px = ox+dx/d*need;
      py = oy+dy/d*need;
      keep();
      moved = true;
      }
    if(!moved)
      return !hudCollides(layout,self,px,py,r,gap);
    }
  return !hudCollides(layout,self,px,py,r,gap);
  }
}

void Controls::acquire(Key key) {
  if(refs[size_t(key)]++==0)
    events.push_back({Event::Down,key});
  }

void Controls::release(Key key) {
  auto& n = refs[size_t(key)];
  if(n>0 && --n==0)
    events.push_back({Event::Up,key});
  }

void Controls::pulse(Key key) {
  events.push_back({Event::Down,key});
  events.push_back({Event::Up,key});
  }

void Controls::physical(Key key, bool on) {
  if(physicalHeld[size_t(key)]==on)
    return;
  physicalHeld[size_t(key)] = on;
  if(on)
    acquire(key); else
    release(key);
  }

void Controls::padKey(Key key, bool on) {
  if(padHeld_[size_t(key)]==on)
    return;
  padHeld_[size_t(key)] = on;
  if(on)
    acquire(key); else
    release(key);
  }

void Controls::padLook(float yaw, float pitch) {
  events.push_back({Event::Look,Key::Enter,yaw,pitch});
  }

void Controls::padSpecial(int id) {
  events.push_back({Event::Special,Key::Enter,0,0,uint32_t(id)});
  }

void Controls::resetPointers() {
  cancel();
  fingers.clear();
  }

void Controls::preferences(float buttons, float zone, float sensitivity) {
  buttons     = std::clamp(buttons,0.6f,1.4f);
  zone        = std::clamp(zone,0.15f,0.4f);
  sensitivity = std::clamp(sensitivity,0.4f,2.f);
  if(buttonScale==buttons && deadzone==zone && lookSensitivity==sensitivity)
    return;

  cancel();
  buttonScale     = buttons;
  deadzone        = zone;
  lookSensitivity = sensitivity;
  rebuild();
  }

void Controls::inventoryLists(bool two) {
  if(twoLists==two)
    return;
  twoLists = two;
  if(current==Mode::Inventory) {
    cancel();
    rebuild();
    }
  }

void Controls::gui(float scale) {
  scale = std::clamp(scale,0.4f,2.5f);
  if(guiScale==scale)
    return;
  guiScale = scale;
  if(current==Mode::Inventory) {
    cancel();
    rebuild();
    }
  }

void Controls::features(bool speed, bool strafe) {
  if(featureSpeed==speed && featureStrafe==strafe)
    return;
  cancel();
  featureSpeed  = speed;
  featureStrafe = strafe;
  rebuild();
  }

void Controls::xpBar(bool available) {
  if(featureXp==available)
    return;
  featureXp = available;
  if(editing) {
    cancel();
    rebuild();
    }
  }

void Controls::stamina(bool available) {
  if(featureStamina==available)
    return;
  featureStamina = available;
  if(editing) {
    cancel();
    rebuild();
    }
  }

void Controls::sprint(bool available) {
  if(featureSprint==available)
    return;
  cancel();
  featureSprint = available;
  rebuild();
  }

void Controls::skipScene(bool available) {
  if(availableSkip==available)
    return;
  availableSkip = available;
  applyAvailability();
  }

void Controls::quickSave(bool available) {
  if(availableQuickSave==available)
    return;
  availableQuickSave = available;
  applyAvailability();
  }

void Controls::summons(bool have, bool open) {
  if(availableSummons==have && summonMenu==open)
    return;
  availableSummons = have;
  summonMenu       = open && have;
  applyAvailability();
  }

void Controls::ammo(bool have, bool open, const std::vector<std::string>& labels) {
  open = open && have;
  const std::vector<std::string> lab = open ? labels : std::vector<std::string>();
  if(availableAmmo==have && ammoMenu==open && ammoLabels==lab)
    return;
  availableAmmo = have;
  ammoMenu      = open;
  ammoLabels    = lab;
  for(auto& b:layout) {
    if(b.special>=Special::AmmoPick && b.special<Special::AmmoPick+Special::AmmoPickCount) {
      const size_t i = size_t(b.special-Special::AmmoPick);
      b.label = i<ammoLabels.size() ? ammoLabels[i] : std::string();
      }
    }
  applyAvailability();
  }

void Controls::playerDead(bool value) {
  if(dead==value)
    return;
  cancel();
  dead = value;
  rebuild();
  }

void Controls::hudPlaces(const std::map<std::string,HudPlace>& next) {
  places = next;
  cancel();
  rebuild();
  }

bool Controls::takeHudChanged() {
  const bool ret = hudChanged;
  hudChanged = false;
  return ret;
  }

void Controls::dialogPad(bool visible) {
  if(padVisible==visible)
    return;
  padVisible = visible;
  if(current==Mode::Dialog) {
    cancel();
    rebuild();
    }
  }

InventoryLayout Mobile::inventoryLayout(float W, float H, bool twoLists, float gui) {
  // NB fix 99: the new inventory - the panels of the lists on the left, the card of the item on the right
  InventoryLayout l;
  const float q      = std::clamp(0.766f*gui,0.6f,1.f);   // a smaller interface keeps more room around
  const float edge   = 0.025f*W;
  const float gap    = 0.018f*W;
  const float top    = 0.045f*H;
  const float bottom = H-0.045f*H;
  const float pad    = 0.022f*H;                            // inside the frames

  // one list: the list and the card take a half each (17.11: the description had too little room)
  const float cardW  = twoLists ? 0.27f*W : (W-2*edge-gap)/2;
  l.info = {W-edge-cardW,top,cardW,bottom-top};

  const int   lists  = twoLists ? 2 : 1;
  const float panelW = (l.info.x-gap-edge-float(lists-1)*gap)/float(lists);
  l.cols = twoLists ? 5 : 9;

  const float headH  = 0.075f*H*q;
  const float innerW = panelW-2*pad;
  const float pitch  = innerW/float(CategoryCount);
  const float tabS   = std::min(pitch*0.9f,0.105f*H*q);
  const float tabsY  = top+pad+headH+0.012f*H;
  const float gridY  = tabsY+tabS+0.018f*H;
  const float gridH  = bottom-pad-gridY;

  l.side = std::min(innerW/float(l.cols),gridH/2.f);
  l.rows = std::max(2,int(gridH/l.side));

  for(int i=0; i<2; ++i) {
    // the player's list is the last panel, the other one (if any) is before it
    const int   slotIndex = (i==1) ? lists-1 : 0;
    const float px        = edge+float(slotIndex)*(panelW+gap);
    const float gridW     = l.side*float(l.cols);
    l.panel[i]  = {px,top,panelW,gridY+l.side*float(l.rows)+pad-top};
    l.header[i] = {px+pad,top+pad,innerW,headH};
    l.list[i]   = {px+(panelW-gridW)/2,gridY,gridW,l.side*float(l.rows)};
    }
  if(!twoLists)
    l.panel[0] = l.panel[1];

  const float tabsX = l.panel[1].x+pad+(innerW-pitch*float(CategoryCount))/2;
  for(int i=0; i<CategoryCount; ++i)
    l.tab[i] = {tabsX+float(i)*pitch+(pitch-tabS)/2,tabsY,tabS,tabS};

  // the cross sits on the top right corner of the card
  const float closeW = 0.085f*H;
  l.close = {l.info.x+l.info.w-closeW*0.8f,l.info.y-closeW*0.2f,closeW,closeW};

  const float cpad = 0.03f*H;
  const float pic  = std::min(l.info.w*0.42f,l.info.h*0.32f);
  l.picture = {l.info.x+l.info.w-cpad-pic,l.info.y+0.14f*H,pic,pic};

  const float btnH = 0.11f*H*q;
  const float by   = l.info.y+l.info.h-cpad-btnH;
  const float bgap = 0.02f*H;
  const float bw   = (l.info.w-2*cpad-2*bgap-btnH)/2;
  l.use   = {l.info.x+cpad,by,bw,btnH};
  l.drop  = {l.use.x+bw+bgap,by,bw,btnH};
  l.stack = {l.drop.x+bw+bgap,by,btnH,btnH};
  l.hotbar = {l.use.x,by-bgap-btnH,bw,btnH};   // NB fix 110
  l.wheel  = {l.drop.x,by-bgap-btnH,bw,btnH};  // NB fix 111
  return l;
  }

void Controls::configure(float w, float h, Mode next) {
  if(w==width && h==height && next==current && !layout.empty())
    return;

  cancel();
  width        = w;
  height       = h;
  current      = next;
  keyboard     = false;
  shift        = false;
  settingsOpen = false;
  editing      = false;
  scale        = std::min(width/1000.f,height/440.f);
  rebuild();
  }

Button& Controls::add(float x, float y, float w, float h, const char* label, Key key) {
  Button b;
  b.rect  = {x,y,w*scale,h*scale};
  b.label = label;
  b.key   = key;
  layout.push_back(std::move(b));
  return layout.back();
  }

Button& Controls::round(float x, float y, float diameter, const char* label, Key key) {
  const float size = diameter*sizeFactor();
  return add(x-size*scale/2,y-size*scale/2,size,size,label,key);
  }

void Controls::rebuild() {
  layout.clear();
  stick = {};
  if(current==Mode::Loading)
    return;

  const float l = 16.f*scale;
  const Anchor a = {l, width-l, 12.f*scale, height-12.f*scale};

  if(editing)
    buildHudEditor(); else
  if(settingsOpen)
    buildSettings(a); else
  if(keyboard)
    buildKeyboard(a); else {
    switch(current) {
      case Mode::Video:
        round(fromRight(70),fromBottom(70),60,"SKIP",Key::Escape);
        break;
      case Mode::Lockpick:
        buildLockpick(a);
        break;
      case Mode::Game:
        buildGame(a);
        break;
      case Mode::Menu:
        buildMenu(a);
        break;
      case Mode::Inventory:
        buildInventory();
        break;
      case Mode::Dialog:
        buildDialog(a);
        break;
      case Mode::Loading:
        break;
      }
    }
  }

void Controls::buildSettings(const Anchor& a) {
  static const char* labels[SettingCount] = {
    "Button size", "3D resolution", "Shadow quality", "SSAO effects",
    "FPS limit", "Joystick deadzone", "Camera sensitivity", "Vibration", "GUI scale",
    "Fast forward", "HP/Mana numbers", "XP counter", "Step buttons", "Auto lock", "Peaceful targets", "Acrobatics",
    "Water reflections", "Gamepad movement", "Rain", "Partial focus", "Log", "Free aiming"
    };
  // NB fix 321: two columns with titled groups (it was one column of 24 bars that shrank until they touched)
  struct Group { const char* title; int column; std::vector<int> rows; bool hud; };
  std::vector<Group> groups = {
    {"GRAPHICS",  0, {SettingResolution,SettingShadows,SettingEffects,SettingReflections,SettingRain,SettingFps}, false},
    {"INTERFACE", 0, {SettingButtons,SettingGui,SettingHudNumbers,SettingHudXp}, false},
    {"CONTROLS",  1, {SettingDeadzone,SettingSensitivity,SettingVibration,SettingPadStyle,SettingStrafe,SettingAutoLock,
                      SettingPeaceful,SettingPartialFocus,SettingSpeed}, false},
    {"SYSTEM",    1, {SettingLogLevel}, true}   // the editor of the HUD is the last row
    };
  for(auto& g:groups) {
    std::vector<int> rows;
    for(int i:g.rows) {
      if(i==SettingSpeed && !featureSpeed)
        continue;   // The speed is not a part of the vanilla game: its row is there only when a mod has asked for it
      if(i==SettingAcrobatic)
        continue;   // NB fix 108: in the menu of the game, the page "Ustawienia gry i sterowanie"
      if(i==SettingHudXp && featureSprint)
        continue;   // NB fix 137: New Balance has the bar of the experience, switched in the menu of the game
      rows.push_back(i);
      }
    g.rows = std::move(rows);
    }

  // The rows shrink when there are too many of them for the height of the screen (every new setting adds a row)
  const float groupGap = 12.f*scale;
  const float headK    = 0.8f;
  float       pitch    = 46.f*scale;
  for(int c=0; c<2; ++c) {
    float units = 0, gaps = 0;
    for(auto& g:groups)
      if(g.column==c) {
        units += headK+float(g.rows.size()+(g.hud ? 1 : 0));
        gaps  += groupGap;
        }
    pitch = std::min(pitch,(a.b-a.t-36.f*scale-gaps)/std::max(units,1.f));
    }
  const float rowH   = (pitch-4.f*scale)/scale;
  const float headH  = (pitch*headK-4.f*scale)/scale;
  // the columns lie between the game menu (the left edge) and the arrow back (the right edge)
  const float left   = 48.f*scale;
  const float right  = width-112.f*scale;   // the arrow back has the top right corner
  const float gap    = 18.f*scale;
  const float colW   = (right-left-gap)/2.f;

  float y[2] = {a.t,a.t};
  for(auto& g:groups) {
    float& yy = y[g.column];
    const float x = left+float(g.column)*(colW+gap);
    add(x,yy,colW/scale,headH,g.title,Key::Enter).special = Special::Heading;
    yy += pitch*headK;
    for(int i:g.rows) {
      add(x,yy,colW/scale,rowH,labels[i],Key::Enter).special = Special::FirstSetting+i;
      yy += pitch;
      }
    if(g.hud) {
      add(x,yy,colW/scale,rowH,"Edit HUD layout",Key::Enter).special = Special::EditHud;
      yy += pitch;
      }
    yy += groupGap;
    }

  // The menu of the mods, bottom left: it is never covered by the rows, they start at 22% of the width
  add(a.l,a.b-36.f*scale,150,36,"Mods",Key::Enter).special = Special::Mods;

  // The way out: the same button that has opened the settings, it is drawn as the arrow back
  round(fromRight(62),fromTop(36),50,"SETTINGS",Key::Enter).special = Special::Settings;
  }

namespace {
/// UTF-8 of a code point of the Latin letters, the labels of the keys
std::string utf8(uint32_t c) {
  std::string s;
  if(c<0x80) {
    s.push_back(char(c));
    } else {
    s.push_back(char(0xC0|(c>>6)));
    s.push_back(char(0x80|(c&0x3F)));
    }
  return s;
  }
}

void Controls::buildKeyboard(const Anchor& a) {
  // the last row has the Polish letters, small and capital ones
  static const uint32_t polish[2][9] = {
    {0x105,0x107,0x119,0x142,0x144,0xF3,0x15B,0x17A,0x17C},
    {0x104,0x106,0x118,0x141,0x143,0xD3,0x15A,0x179,0x17B}
    };
  static const char* rows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm", "._-:/!?,'"};
  const float kw = std::min((width-2*a.l)/11.f,72.f*scale);
  const float kh = 52.f*scale;
  float       y  = a.b-6*kh-10*scale;
  for(const char* row:rows) {
    const size_t n = std::string(row).size();
    float        x = (width-float(n)*kw)/2;
    for(size_t i=0; i<n; ++i) {
      char c = row[i];
      if(shift && 'a'<=c && c<='z')
        c = char(c-'a'+'A');
      const char text[2] = {c,'\0'};
      add(x,y,kw/scale-4,48,text,Key::Enter).character = uint32_t(c);
      x += kw;
      }
    y += kh;
    }
  {
  float x = (width-9*kw)/2;
  for(size_t i=0; i<9; ++i) {
    const uint32_t c = polish[shift ? 1 : 0][i];
    add(x,y,kw/scale-4,48,utf8(c).c_str(),Key::Enter).character = c;
    x += kw;
    }
  }
  add(a.l,a.t,100,54,"HIDE",Key::Enter).special = Special::Keyboard;
  add(a.l+110*scale,a.t,110,54,"SPACE",Key::Enter).character = ' ';
  add(a.l+230*scale,a.t,110,54,shift ? "ABC" : "abc",Key::Enter).special = Special::Shift;
  add(a.r-220*scale,a.t,100,54,"DEL",Key::Backspace).repeat = true;
  add(a.r-110*scale,a.t,110,54,"OK",Key::Enter);
  }

void Controls::buildLockpick(const Anchor&) {
  round(fromLeft(70),  fromBottom(70),66,"LEFT",  Key::Left);
  round(fromLeft(150), fromBottom(70),66,"RIGHT", Key::Right);
  round(fromRight(70), fromBottom(70),66,"CANCEL",Key::Down);
  }

void Controls::buildGame(const Anchor&) {
  const float s = scale;
  const float k = sizeFactor();
  auto left   = [&](float v) { return fromLeft(v); };
  auto right  = [&](float v) { return fromRight(v); };
  auto top    = [&](float v) { return fromTop(v); };
  auto bottom = [&](float v) { return fromBottom(v); };

  // Diameter d is given for the default button size. A button that the player has moved stands where it was put (the
  // place is a part of the screen, so it is the same in another resolution), a hidden one is not there at all, but
  // in the editor, where it is dimmed. The menu cannot be hidden: it leads to the editor.
  auto icon = [&](const char* id, float x, float y, float d, const char* label, Key key,
                  bool hold=false, int special=0) {
    HudPlace place;
    const auto it = places.find(id);
    if(it!=places.end())
      place = it->second;
    const bool hidden = place.hidden && std::string(id)!="menu";
    if(hidden && !editing)
      return;
    if(place.placed) {
      x = place.x*width;
      y = place.y*height;
      }
    auto& b = round(x,y,d*hudSizeFactor(place.size),label,key);
    b.hold    = hold;
    b.special = special;
    b.id      = id;
    b.dimmed  = hidden;
    };

  icon("menu",      left(61),   top(36), 50, "MENU",      Key::Escape);
  icon("character", left(122),  top(36), 50, "CHARACTER", Key::Status);
  // quick save: next to the speed button; not when the player is dead
  if(!dead)
    icon("quicksave", left(183), top(36), 50, "SAVE",    Key::Enter, false, Special::QuickSave);
  // fast forward is not in the vanilla game, a mod switches it on (touch.fastForward); not when the player is dead
  if(featureSpeed && !dead)
    icon("speed",   left(244),  top(36), 50, "SPEED",     Key::Enter, false, Special::Speed);
  icon("log",       right(124), top(36), 50, "LOG",       Key::Log);
  // NB fix 199: a marker in the log of the game, at the moment the player sees something wrong
  if(!dead)
    icon("logmark", right(186), top(36), 50, "MARK",      Key::Enter, false, Special::LogMark);
  icon("map",       right(62),  top(36), 50, "MAP",       Key::Map);

  if(dead && !editing) {
    // the player has died: one button loads the newest save
    auto& b = add(width/2-90*s*k,height*0.62f,180*k,56*k,"LOAD LAST SAVE",Key::Enter);
    b.special = Special::LoadSave;
    }

  const float stickSize = 180*k*s;
  stick = {left(153.5f)-stickSize/2,bottom(166.5f)-stickSize/2,stickSize,stickSize};
  icon("sneak",     left(61),  bottom(36.5f), 50, "SNEAK", Key::Sneak);
  icon("walk",      left(123), bottom(36.5f), 50, "WALK",  Key::Walk);
  // NB fix 40: the sprint of New Balance, next to the walk (the key ~ in the original)
  if(featureSprint && !dead)
    icon("sprint",  left(185), bottom(36.5f), 50, "SPRINT", Key::Enter, false, Special::Sprint);
  // step buttons, right next to the floating stick: an option of the settings. The side steps, and the arrows forward and back
  // (the back one is the jump back of the fight) over and under them: smaller, to stand between the bars of the status and the
  // upper buttons, and to leave no overlap.
  if(featureStrafe) {
    icon("stepleft",    left(284), bottom(166.5f), 56, "< STEP",   Key::StrafeLeft,  true);
    icon("stepright",   left(350), bottom(166.5f), 56, "STEP >",   Key::StrafeRight, true);
    icon("stepforward", left(317), bottom(219),    44, "FORWARD",  Key::Up,          true);
    icon("stepback",    left(317), bottom(114),    44, "BACK STEP",Key::Down,        true);
    }

  icon("action",    right(198),   bottom(221.5f), 88, "ACTION", Key::Action, true);
  icon("hitleft",   right(285),   bottom(166.5f), 68, "< HIT",  Key::AttackLeft, true);
  icon("hitright",  right(111),   bottom(166.5f), 68, "HIT >",  Key::AttackRight, true);
  icon("block",     right(198),   bottom(111),    88, "BLOCK",  Key::Block, true);
  icon("jump",      right(72),    bottom(266.5f), 66, "JUMP",   Key::Jump, true);
  icon("inventory", right(62),    bottom(36.5f),  50, "INVENTORY", Key::Inventory);
  icon("target",    right(372),   bottom(230),    56, "TARGET", Key::Enter, false, Special::Target);
  icon("spells",    right(372),   bottom(150),    56, "SPELLS", Key::Enter, false, Special::Spell);
  icon("weapon",    right(300),   bottom(276),    52, "WEAPON", Key::Weapon);
  // shown only while a transformation spell is on (see MainWindow::updateMobileAvailability): turns the character back (icon human.png)
  icon("human",     right(300),   bottom(340),    52, "HUMAN",  Key::Enter);
  // NB fix 85: the quick attack (a step to the side, forward and the attack), over the action button, with a melee weapon
  icon("quickattack", right(198), bottom(330),    56, "QUICK",  Key::Enter, false, Special::QuickAttack);
  icon("wheel",     right(150),   bottom(40),     56, "WHEEL",  Key::Enter, false, Special::Wheel);   // NB fix 111
  // NB fix 131: the summoned creatures (New Balance): the button, and its choices on its left - attack the target,
  // active / passive, away. The choices go with the button, when it is moved in the editor.
  // NB fix 176: two rows - ATAK and AKTYWNE next to the button, over them PRZYWOŁAJ (the summons to the hero) and RESET
  if(featureSprint && !dead) {
    icon("summons", right(372), bottom(310), 56, "SUMMONS", Key::Enter, false, Special::Summons);
    const Button* sb = nullptr;
    for(auto& b:layout)
      if(b.special==Special::Summons)
        sb = &b;
    if(sb!=nullptr && !editing) {
      const Mobile::Rect r  = sb->rect;
      const float        bw = 118.f, bh = 46.f;
      const float        gap = 8.f*s;
      const char*        labels[4]   = {"ATAK", "TRYB", "PRZYWOŁAJ", "RESET"};
      const int          specials[4] = {Special::SummonAttack, Special::SummonMode, Special::SummonCall, Special::SummonReset};
      const float        y0 = r.y+r.h/2-bh*s/2;
      for(int i=0; i<4; ++i) {
        const int   col = i%2, row = i/2;
        const float x   = r.x-gap-float(col+1)*(bw*s+gap)+gap;
        auto& o   = add(x, y0-float(row)*(bh*s+gap), bw, bh, labels[i], Key::Enter);
        o.special = specials[i];
        o.id      = std::string("summon")+std::to_string(i);
        }
      }
    }

  // NB fix 318: the choice of the arrows/bolts (New Balance): the button with a bow or a crossbow in the hands slot; its kinds are
  // in a column on its left (the labels - the name and the count - come with ammo())
  if(featureSprint && !dead) {
    icon("ammo", right(372), bottom(78), 56, "AMMO", Key::Enter, false, Special::Ammo);
    const Button* ab = nullptr;
    for(auto& b:layout)
      if(b.special==Special::Ammo)
        ab = &b;
    if(ab!=nullptr && !editing) {
      const Mobile::Rect r  = ab->rect;
      const float        bw = 170.f, bh = 38.f;
      const float        gap = 6.f*s;
      const float        x  = r.x-8.f*s-bw*s;   
      // the button in the upper half of the screen: the kinds go down from it; in the lower half: up (above the quick slots bar)
      const bool  down = r.y+r.h/2 < float(height)/2.f;
      const float y0   = r.y+r.h/2-bh*s/2-(down ? 0.f : 52.f*s);
      const float dir  = down ? 1.f : -1.f;
      for(int i=0; i<Special::AmmoPickCount; ++i) {
        auto& o   = add(x, y0+dir*float(i)*(bh*s+gap), bw, bh, i<int(ammoLabels.size()) ? ammoLabels[size_t(i)].c_str() : "", Key::Enter);
        o.special = Special::AmmoPick+i;
        o.id      = std::string("ammopick")+std::to_string(i);
        }
      }
    }

  // NB fix 143: "POMIŃ" in the middle under the top row - while a scene of New Balance can be skipped (the keys G and R of
  // the plugin: Script_Use_Button_Cutscene)
  if(featureSprint && !dead && !editing) {
    const float bw = 150.f, bh = 46.f;
    auto& b   = add(width/2-bw*s/2, top(80)-bh*s/2, bw, bh, "POMIŃ", Key::Enter);
    b.special = Special::SkipScene;
    b.id      = "skipscene";
    }

  // NB fix 42: the status bars in the editor: their frames are dragged (the bars are drawn by the window)
  if(editing) {
    for(int i=0; i<HudBarCount; ++i) {
      if(i==1 && !featureStamina)
        continue;
      if(i==3 && !featureXp)
        continue;   // NB fix 137
      HudPlace place;
      if(auto it = places.find(HudBarIds[i]); it!=places.end())
        place = it->second;
      auto& b  = add(0,0,0,0,"",Key::Enter);
      b.rect   = hudBarRect(i,width,height,buttonScale,place);
      b.id     = HudBarIds[i];
      b.bar    = true;
      b.dimmed = place.hidden;
      }
    }

  // The hotbar is centered below the status bars. Its slots are of the size of the buttons.
  const float slot = HotbarSlot*k;
  for(int i=0; i<10; ++i) {
    const std::string label = std::to_string((i+1)%10);
    // slots touch each other, the half unit gap only protects from rounding
    add(width/2-slot*5*s+float(i)*slot*s+0.25f*s,height-(HotbarBottom+slot)*s,
        slot-0.5f,slot-0.5f,label.c_str(),Key(int(Key::One)+i));
    }
  applyAvailability();
  }

/// The game screen in which the buttons are dragged. DONE goes back to the settings.
void Controls::buildHudEditor() {
  buildGame({});
  const float s = scale;
  auto add2 = [&](float x, float y, const char* label, int special) {
    auto& b = add(x,y,150,44,label,Key::Enter);
    b.special = special;
    };
  // in the middle of the screen: the corners are taken by the buttons
  add2(width/2-160*s,height*0.5f-22*s,"DONE",Special::HudDone);
  add2(width/2+10*s, height*0.5f-22*s,"RESET",Special::HudReset);
  }

void Controls::buildMenu(const Anchor&) {
  if(bareOpen) {
    // the way out of the window: Escape, as the BACK of the other menus (top right, nothing of the window there)
    round(fromRight(62), fromTop(36), 50,"BACK",Key::Escape);
    return;
    }
  if(modsOpen) {
    // the window of the mods has its own close button at the top right: the settings do not cover it
    round(fromRight(70), fromBottom(70),  66,"BACK",    Key::Escape);
    return;
    }
  round(fromRight(62), fromTop(36),     50,"SETTINGS",Key::Enter).special = Special::Settings;
  round(fromRight(70), fromBottom(70),  66,"BACK",    Key::Escape);
  round(fromRight(150),fromBottom(70),  66,"KEYBOARD",Key::Enter).special = Special::Keyboard;
  }

void Controls::buildInventory() {
  const auto l = inventoryLayout(width,height,twoLists,guiScale);
  auto tile = [&](const Rect& r, const char* label, Key key, int special=0) {
    Button b;
    b.rect    = r;
    b.label   = label;
    b.key     = key;
    b.special = special;
    layout.push_back(std::move(b));
    };

  static const char* categories[CategoryCount] = {
    "ALL", "WEAPONS", "ARMOR", "JEWELRY", "MAGIC", "FOOD", "POTIONS", "DOCUMENTS", "OTHER"
    };
  tile(l.close,"CLOSE",Key::Escape);
  for(int i=0; i<CategoryCount; ++i)
    tile(l.tab[i],categories[i],Key::Enter,Special::FirstCategory+i);

  // The lists are scrolled with a finger, so there are no arrows
  tile(l.use,  "USE",  Key::Enter);
  tile(l.drop, "DROP", Key::Weapon);
  tile(l.stack,"STACK",Key::Jump);
  tile(l.hotbar,"HOTBAR",Key::Sneak);   // NB fix 110: the inventory draws it, the key C toggles the hotbar
  tile(l.wheel, "WHEEL", Key::Walk);    // NB fix 111: the key Shift toggles the wheel
  applyAvailability();
  }

void Controls::buildDialog(const Anchor&) {
  round(fromLeft(61),fromTop(36),50,"MENU",Key::Escape);

  // leaves the phrase or the conversation
  round(fromRight(70),fromBottom(70),66,"BACK",Key::Escape);

  // answers are tapped, the cross is a spare way to choose them
  if(padVisible) {
    const float cx  = fromLeft(100);
    const float cy  = fromBottom(100);
    const float gap = 62*sizeFactor()*scale;
    round(cx,    cy-gap,56,"UP",   Key::Up).repeat    = true;
    round(cx,    cy+gap,56,"DOWN", Key::Down).repeat  = true;
    round(cx-gap,cy,    56,"<",    Key::Left).repeat  = true;
    round(cx+gap,cy,    56,">",    Key::Right).repeat = true;
    round(fromRight(170),fromBottom(70),66,"OK",Key::Enter);
    }
  }

bool Controls::hasOwner(bool Finger::* role) const {
  for(const auto& p:fingers) {
    if(p.second.*role && !p.second.blocked)
      return true;
    }
  return false;
  }

void Controls::down(int id, float x, float y, uint64_t now) {
  if(fingers.find(id)!=fingers.end() || fingers.size()>=MaxFingers)
    return;

  if(editing) {
    downEditor(id,x,y,now);
    return;
    }

  Finger f;
  f.startX = f.x = x;
  f.startY = f.y = y;
  f.downAt = now;   // NB fix 298
  for(size_t i=0; i<layout.size(); ++i) {
    if(layout[i].visible && layout[i].enabled && layout[i].rect.contains(x,y)) {
      f.button = int(i);
      break;
      }
    }

  const bool game = current==Mode::Game && !settingsOpen;
  if(f.button>=0) {
    const auto& button = layout[size_t(f.button)];
    if(button.hold) {
      acquire(button.key);
      } else
    if(button.repeat) {
      pulse(button.key);
      f.repeatAt = now+RepeatDelay;
      }
    } else
  if(game && availableMovement && x<width*MenuGestureSplit) {
    // the left part of the screen is the joystick, it appears under the finger
    if(!hasOwner(&Finger::joystick)) {
      f.joystick = true;
      f.originX  = x;
      f.originY  = y;
      joyOx      = x;
      joyOy      = y;
      joyActive  = true;
      joystick(x,y,x,y);
      }
    } else
  if(game && x>width*MenuGestureSplit) {
    f.camera = !hasOwner(&Finger::camera);
    } else
  if(current==Mode::Menu || current==Mode::Inventory || current==Mode::Dialog) {
    f.swipe = true;
    }

  if(f.swipe && (current==Mode::Menu || current==Mode::Inventory || current==Mode::Dialog) && !keyboard) {
    // Menu input has a single gesture owner
    if(hasOwner(&Finger::swipe))
      return;
    events.push_back({Event::MenuTouch,Key::Enter,x,y,0});
    }
  fingers.emplace(id,f);
  }

void Controls::joystick(float x, float y, float ox, float oy) {
  const float radius = stick.w/2;
  joyX = (x-ox)/radius;
  joyY = (y-oy)/radius;
  const float len = std::sqrt(joyX*joyX+joyY*joyY);
  if(len>1) {
    joyX /= len;
    joyY /= len;
    }

  // Forward/back use hysteresis; horizontal displacement steers continuously in tick().
  // A generous central cone prevents accidental turning while walking straight.
  const float values[2] = {-joyY,joyY};
  const Key   keys  [2] = {Key::Up,Key::Down};
  for(size_t i=0; i<2; ++i) {
    const bool on = values[i]>(joyHeld[i] ? StickReleaseAt : StickPressAt);
    if(on==joyHeld[i])
      continue;
    joyHeld[i] = on;
    if(on)
      acquire(keys[i]); else
      release(keys[i]);
    }
  }

void Controls::aimFraction(float& fx, float& fy) const {
  fx = std::clamp(Special::AimScreenX+aimDx,0.08f,0.92f);
  fy = std::clamp(Special::AimScreenY+aimDy,0.08f,0.85f);
  }

void Controls::aimActive(bool on) {
  aimOn = on;
  if(!on)
    aimDx = aimDy = 0.f;
  }

void Controls::move(int id, float x, float y) {
  auto it = fingers.find(id);
  if(it==fingers.end() || it->second.blocked)
    return;

  auto& f = it->second;
  if(f.drag) {
    moveEditor(f,x,y);
    return;
    }
  if(f.swipe && (current==Mode::Menu || current==Mode::Inventory || current==Mode::Dialog) && !keyboard)
    events.push_back({Event::MenuTouch,Key::Enter,x,y,1});
  if(f.swipe && std::hypot(x-f.startX,y-f.startY)>TapSlop*scale)
    f.cancelled = true;
  if(f.joystick)
    joystick(x,y,f.originX,f.originY);
  if(f.camera) {
    const float yaw   = (x-f.x)/width *CameraYawSpan  *lookSensitivity;
    const float pitch = (y-f.y)/height*CameraPitchSpan*lookSensitivity;
    events.push_back({Event::Look,Key::Enter,yaw,pitch});
    }
  if(f.button>=0) {
    auto& button = layout[size_t(f.button)];
    if(!button.hold && (!button.rect.contains(x,y) || std::hypot(x-f.startX,y-f.startY)>TapSlop*scale))
      f.cancelled = true;
    // NB fix 322: the finger that holds the button of the shot moves the crosshair (the finger may leave the button), the shot
    // flies on the release; the crosshair stays where it was left until the weapon is put away
    if(aimOn && button.hold && button.key==Key::Action && current==Mode::Game && std::hypot(x-f.startX,y-f.startY)>TapSlop*scale) {
      aimDx = std::clamp(aimDx+(x-f.x)/width, Special::AimScreenX-0.92f, 0.92f-Special::AimScreenX);
      aimDy = std::clamp(aimDy+(y-f.y)/height,Special::AimScreenY-0.85f, 0.85f-Special::AimScreenY);
      }
    }
  f.x = x;
  f.y = y;
  }

void Controls::cancelFinger(Finger& f) {
  if(f.blocked)
    return;
  if(f.button>=0 && layout[size_t(f.button)].hold)
    release(layout[size_t(f.button)].key);
  if(f.joystick) {
    const Key keys[2] = {Key::Up,Key::Down};
    for(size_t i=0; i<2; ++i) {
      if(joyHeld[i])
        release(keys[i]);
      joyHeld[i] = false;
      }
    joyX = joyY = 0;
    joyActive = false;
    }
  f.blocked = true;
  }

void Controls::bareMenu(bool on) {
  if(bareOpen==on)
    return;
  cancel();
  bareOpen = on;
  rebuild();
  }

void Controls::modMenu(bool on) {
  if(modsOpen==on)
    return;
  cancel();
  modsOpen = on;
  if(on)
    settingsOpen = false;
  rebuild();
  }

void Controls::showKeyboard(bool on) {
  if(keyboard==on)
    return;
  cancel();
  keyboard = on;
  rebuild();
  }

void Controls::activate(Button button) {
  if(button.special==Special::Keyboard) {
    cancel();
    keyboard = !keyboard;
    rebuild();
    return;
    }
  if(button.special==Special::Shift) {
    cancel();
    shift = !shift;
    rebuild();
    return;
    }
  if(button.special==Special::Settings) {
    cancel();
    settingsOpen = !settingsOpen;
    rebuild();
    events.push_back({Event::Special,Key::Enter,0,0,uint32_t(button.special)});
    return;
    }
  if(button.special==Special::EditHud) {
    // the settings give the screen to the HUD: the buttons are dragged where they should be
    cancel();
    settingsOpen = false;
    editing      = true;
    rebuild();
    events.push_back({Event::Special,Key::Enter,0,0,uint32_t(button.special)});
    return;
    }
  if(button.special==Special::HudDone) {
    cancel();
    editing      = false;
    settingsOpen = true;
    rebuild();
    events.push_back({Event::Special,Key::Enter,0,0,uint32_t(button.special)});
    return;
    }
  if(button.special==Special::HudReset) {
    cancel();
    places.clear();
    hudChanged = true;
    rebuild();
    return;
    }
  if(button.special==Special::Mods) {
    // the menu of the mods has the screen: the settings are closed first, they would stay on top of it
    cancel();
    settingsOpen = false;
    rebuild();
    events.push_back({Event::Special,Key::Enter,0,0,uint32_t(button.special)});
    return;
    }
  if(button.special!=Special::None) {
    events.push_back({Event::Special,Key::Enter,0,0,uint32_t(button.special)});
    return;
    }
  if(button.character!=0) {
    events.push_back({Event::Text,Key::Enter,0,0,button.character});
    if(shift) {
      // a capital letter is for one letter only
      shift = false;
      rebuild();
      }
    return;
    }
  if(keyboard && button.key==Key::Enter) {
    cancel();
    keyboard = false;
    rebuild();
    }
  pulse(button.key);
  }

void Controls::up(int id, float x, float y) {
  auto it = fingers.find(id);
  if(it==fingers.end())
    return;

  const Finger f = it->second;
  cancelFinger(it->second);
  fingers.erase(it);
  if(f.blocked)
    return;
  if(f.drag) {
    upEditor(f);
    return;
    }

  const float slop = TapSlop*scale;
  if(f.button>=0) {
    // Buttons confirm on release, only when the finger has not wandered off
    const Button button = layout[size_t(f.button)];
    if(button.hold || button.repeat || f.cancelled || !button.rect.contains(x,y) ||
       std::hypot(x-f.startX,y-f.startY)>slop)
      return;
    activate(button);
    return;
    }

  // NB fix 298: a short tap on the empty place of the game (the right part is the camera, the left the joystick) - the game
  // takes two of them in a row as the place of the blink
  if(current==Mode::Game && (f.camera || f.joystick) && !keyboard && !settingsOpen && !f.cancelled &&
     std::hypot(x-f.startX,y-f.startY)<=slop && lastTick>=f.downAt && lastTick-f.downAt<=350) {
    events.push_back({Event::WorldTap,Key::Enter,x,y});
    return;
    }

  if(!f.swipe || keyboard || settingsOpen)
    return;

  const float dx = x-f.startX;
  const float dy = y-f.startY;
  const bool  vertical = std::abs(dy)>SwipeDistance*scale && std::abs(dy)>std::abs(dx)*1.25f;
  if(current==Mode::Menu || current==Mode::Inventory) {
    events.push_back({Event::MenuTouch,Key::Enter,x,y,2});
    // The inventory list follows the finger, see InventoryMenu::mobileTouch
    if(vertical && current==Mode::Menu)
      events.push_back({Event::Scroll,Key::Enter,0,dy}); else
    if(!f.cancelled && std::hypot(dx,dy)<=slop)
      events.push_back({Event::Tap,Key::Enter,x,y});
    return;
    }
  if(current==Mode::Dialog) {
    events.push_back({Event::MenuTouch,Key::Enter,x,y,2});
    if(!vertical && !f.cancelled && std::hypot(dx,dy)<=slop)
      events.push_back({Event::Tap,Key::Enter,x,y}); else
    if(vertical && padVisible)
      pulse(dy<0 ? Key::Up : Key::Down);
    return;
    }
  if(vertical)
    pulse(dy<0 ? Key::Up : Key::Down);
  }

void Controls::cancel() {
  // A second layout change may happen before drain(). Keep releases queued by
  // the first one: dropping them leaves keys (notably Action/Ctrl) held in the
  // window dispatcher and prevents text fields from accepting characters.
  events.erase(std::remove_if(events.begin(),events.end(),[](const Event& e) {
    return e.kind!=Event::Up;
    }),events.end());
  if((current==Mode::Menu || current==Mode::Inventory || current==Mode::Dialog) && hasOwner(&Finger::swipe))
    events.push_back({Event::MenuTouch,Key::Enter,0,0,3});

  // Release only held controls; cancelling must never commit a tap action.
  for(size_t i=0; i<refs.size(); ++i) {
    if(refs[i])
      events.push_back({Event::Up,Key(i)});
    }
  refs.fill(0);
  physicalHeld.fill(false);
  padHeld_.fill(false);
  joyHeld.fill(false);
  joyX = joyY = 0;
  padYaw = padSide = 0;
  joyActive = false;
  for(auto& p:fingers)
    p.second.blocked = true;
  }

void Controls::tick(uint64_t now) {
  const float dt = lastTick && now>=lastTick ? float(std::min<uint64_t>(now-lastTick,100))/1000.f : 0.f;
  lastTick = now;

  if(current==Mode::Game && std::abs(joyX)>deadzone) {
    const float turn = std::copysign((std::abs(joyX)-deadzone)/(1.f-deadzone),joyX);
    events.push_back({Event::Look,Key::Enter,turn*StickTurnRate*dt,0});
    }

  if(editing) {
    for(auto& p:fingers) {
      auto& f = p.second;
      if(!f.drag || f.moved || f.held || f.holdAt==0 || now<f.holdAt || f.button<0 || size_t(f.button)>=layout.size())
        continue;
      const auto id = layout[size_t(f.button)].id;
      if(id.empty() || id=="menu")
        continue;
      f.held = true;
      auto& place = places[id];
      place.hidden = !place.hidden;
      hudChanged = true;
      rebuild();
      break;
      }
    }

  for(auto& p:fingers) {
    auto& f = p.second;
    if(f.blocked || f.cancelled || f.button<0 || f.repeatAt==0 || now<f.repeatAt)
      continue;
    pulse(layout[size_t(f.button)].key);
    f.repeatAt = now+RepeatInterval;
    }
  }

std::vector<Event> Controls::drain() {
  std::vector<Event> ret;
  ret.swap(events);
  return ret;
  }

bool Controls::pressed(size_t index) const {
  for(const auto& p:fingers) {
    if(!p.second.blocked && !p.second.cancelled && p.second.button==int(index))
      return true;
    }
  return false;
  }

void Controls::applyAvailability() {
  if((current!=Mode::Game && current!=Mode::Inventory) || settingsOpen || keyboard || editing)
    return;

  for(auto& b:layout) {
    bool usable = (availableKeys & keyMask(b.key))!=0;
    if(b.special>=Special::FirstCategory && b.special<Special::FirstCategory+CategoryCount)
      usable = true; else
    if(b.special==Special::Summons)
      usable = availableSummons && availableMovement; else   // NB fix 131
    if(b.special==Special::SummonAttack || b.special==Special::SummonMode || b.special==Special::SummonReset ||
       b.special==Special::SummonCall)
      usable = summonMenu && availableSummons && availableMovement; else
    if(b.special==Special::Ammo)
      usable = availableAmmo && availableMovement; else   // NB fix 318
    if(b.special>=Special::AmmoPick && b.special<Special::AmmoPick+Special::AmmoPickCount)
      usable = ammoMenu && availableAmmo && availableMovement && !b.label.empty(); else
    if(b.special==Special::SkipScene)
      usable = availableSkip; else   // NB fix 143
    if(b.special==Special::Target)
      usable = availableTarget; else
    if(b.special==Special::Spell)
      usable = availableSpells; else
    if(b.special==Special::QuickSave)
      usable = availableQuickSave; else   // NB fix 327
    if(b.special==Special::Speed || b.special==Special::LoadSave || b.special==Special::LogMark)
      usable = true; else
    if(b.special==Special::Sprint)
      usable = availableMovement; else
    if(b.special==Special::QuickAttack)
      usable = availableQuick; else   // NB fix 103: a melee weapon or magic in the hands
    if(b.special==Special::Wheel)
      usable = availableMovement;     // NB fix 111

    // The hotbar stays visible while the player can move, other controls hide when unusable
    // Inventory actions disappear when there is no item to act on, the tabs and the close button stay.
    const bool hotbar  = b.key>=Key::One && b.key<=Key::Zero && availableMovement;
    const bool pinned  = current==Mode::Inventory && ((b.special>=Special::FirstCategory &&
                                                       b.special<Special::FirstCategory+CategoryCount) || b.key==Key::Escape);
    b.visible = (pinned || hotbar) ? true : usable;
    b.enabled = usable;
    }
  }

void Controls::availability(uint64_t keys, bool target, bool spells, bool movement, bool quick) {
  availableKeys     = keys;
  availableQuick    = quick;
  availableTarget   = target;
  availableSpells   = spells;
  availableMovement = movement;
  applyAvailability();

  // Release only controls that disappeared; never reset a walking finger on focus changes.
  for(auto& pair:fingers) {
    auto& f = pair.second;
    const bool hidden = f.button>=0 && (!layout[size_t(f.button)].visible || !layout[size_t(f.button)].enabled);
    if(hidden || (f.joystick && !movement))
      cancelFinger(f);
    }
  }

/// A finger in the editor: a button of the HUD is taken by its place, the others (DONE, RESET) are tapped as usual
void Controls::downEditor(int id, float x, float y, uint64_t now) {
  Finger f;
  f.startX = f.x = x;
  f.startY = f.y = y;
  for(size_t i=0; i<layout.size(); ++i) {
    if(!layout[i].visible || !layout[i].rect.contains(x,y))
      continue;
    f.button = int(i);
    if(!layout[i].id.empty()) {
      f.drag  = true;
      f.grabX = x-(layout[i].rect.x+layout[i].rect.w/2);
      f.grabY = y-(layout[i].rect.y+layout[i].rect.h/2);
      // a long hold hides the button (or shows it again), the menu cannot be hidden
      if(layout[i].id!="menu")
        f.holdAt = now+HoldTime;
      }
    break;
    }
  fingers.emplace(id,f);
  }

void Controls::moveEditor(Finger& f, float x, float y) {
  f.x = x;
  f.y = y;
  if(f.button<0 || size_t(f.button)>=layout.size())
    return;
  if(!f.moved && std::hypot(x-f.startX,y-f.startY)<=TapSlop*scale)
    return;
  f.moved = true;

  // the button follows the finger and stays on the screen, but it is solid: it slides around the other buttons of
  // the HUD and never lies on one of them (when there is no free place, it stays where it was)
  auto&       b  = layout[size_t(f.button)];
  float       cx = x-f.grabX;
  float       cy = y-f.grabY;
  if(b.bar) {
    // a status bar is not solid: it only stays on the screen
    cx = std::clamp(cx,b.rect.w/2,width -b.rect.w/2);
    cy = std::clamp(cy,b.rect.h/2,height-b.rect.h/2);
    } else
  if(!hudResolve(layout,size_t(f.button),width,height,HudGap*scale,cx,cy))
    return;
  b.rect.x = cx-b.rect.w/2;
  b.rect.y = cy-b.rect.h/2;
  }

void Controls::upEditor(const Finger& f) {
  if(f.button<0 || size_t(f.button)>=layout.size())
    return;
  const auto& b = layout[size_t(f.button)];
  auto&       p = places[b.id];
  if(f.moved) {
    p.placed = true;
    p.x      = (b.rect.x+b.rect.w/2)/width;
    p.y      = (b.rect.y+b.rect.h/2)/height;
    } else
  if(f.held) {
    // it was hidden or shown by the hold
    return;
    } else {
    // a tap: the next size of the button (5 steps, after the biggest the smallest). A size at which the button would
    // lie on another one is skipped; a smaller one always fits.
    if(b.bar) {
      // a status bar: the next of the 5 sizes, it lies over the others anyway
      if(!p.placed) {
        p.placed = true;
        p.x      = (b.rect.x+b.rect.w/2)/width;
        p.y      = (b.rect.y+b.rect.h/2)/height;
        }
      p.size     = (p.size+1)%HudSizeSteps;
      hudChanged = true;
      rebuild();
      return;
      }
    const size_t self   = size_t(f.button);
    const float  base   = b.rect.w/hudSizeFactor(p.size);   // the diameter of the normal size
    const float  px     = b.rect.x+b.rect.w/2;
    const float  py     = b.rect.y+b.rect.h/2;
    int          next   = p.size;
    for(int step=1; step<HudSizeSteps; ++step) {
      const int t = (p.size+step)%HudSizeSteps;
      if(t<p.size || !hudCollides(layout,self,px,py,base*hudSizeFactor(t)/2,HudGap*scale)) {
        next = t;
        break;
        }
      }
    if(next==p.size)
      return;
    p.size = next;
    }
  hudChanged = true;
  rebuild();
  }
