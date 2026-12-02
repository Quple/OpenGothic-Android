#include "playercontrol.h"

#include <Tempest/Log>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <vector>

#include "world/objects/npc.h"
#include "world/objects/item.h"
#include "world/objects/interactive.h"
#include "world/world.h"
#include "ui/dialogmenu.h"
#include "ui/inventorymenu.h"
#include "gothic.h"

namespace {

// 25 m: the units of the world are centimeters
constexpr float LockRange = 2500.f;
constexpr float LockTurnSpeed = 360.f;   // degrees per second
constexpr float PadStepAt     = 0.5f;    // the push of the gamepad stick to the side that is a side step around the locked target

}

PlayerControl::PlayerControl(DialogMenu& dlg, InventoryMenu &inv)
  :dlg(dlg),inv(inv) {
  Gothic::inst().onSettingsChanged.bind(this,&PlayerControl::setupSettings);
  setupSettings();
  }

PlayerControl::~PlayerControl() {
  Gothic::inst().onSettingsChanged.ubind(this,&PlayerControl::setupSettings);
  }

void PlayerControl::setupSettings() {
#ifdef OPENGOTHIC_TOUCH_UI
  // Touch combat buttons use the single-action scheme of Gothic 2
  g2Ctrl = true;
#else
  if(Gothic::inst().version().game==2) {
    g2Ctrl = Gothic::inst().settingsGetI("GAME","USEGOTHIC1CONTROLS")==0;
    } else {
    g2Ctrl = false;
    }
#endif
  }

void PlayerControl::setTarget(Npc *other) {
  auto w  = Gothic::inst().world();
  auto pl = w ? w->player() : nullptr;
  if(pl==nullptr || pl->isFinishingMove())
    return;
  const auto ws    = pl->weaponState();
  const bool melle = (ws==WeaponState::Fist || ws==WeaponState::W1H || ws==WeaponState::W2H);
  if(other==nullptr) {
    if(!(melle && ctrl[Action::ActionGeneric])) {
      // dont lose focus in melee combat
      pl->setTarget(nullptr);
      }
    } else {
    pl->setTarget(other);
    }
  }

void PlayerControl::onKeyPressed(KeyCodec::Action a, Tempest::KeyEvent::KeyType key, KeyCodec::Mapping mapping) {
  auto       w    = Gothic::inst().world();
  auto       c    = Gothic::inst().camera();
  auto       pl   = w  ? w->player() : nullptr;
  auto       ws   = pl ? pl->weaponState() : WeaponState::NoWeapon;
  uint8_t    slot = pl ? pl->inventory().currentSpellSlot() : Item::NSLOT;

  if(w!=nullptr && w->isCutsceneLock())
    return;

  // NB fix 80: the locked chest in the focus is opened as in New Balance (the key Y / Shift+Y of the plugin): the action
  // with the weapon (strength), the rune of the unlocking (magic) or nothing in the hands (lock picks, 100 of dexterity)
  if(a==Action::ActionGeneric && w!=nullptr && pl!=nullptr) {
    auto* mob = w->validateFocus(currentFocus).interactive;
    if(mob!=nullptr && w->script().nbCanBreakLock(mob)) {
      if(const int32_t mode = w->script().nbLockMode(*pl); mode!=0) {
        w->script().nbBreakLock(*pl,*mob,mode);
        return;
        }
      }
    }

  // NB fix 95: in the quick attack W "resets the position" - after the blow of the attack the hero is back in the stance
  // at once (it waits for the blow, if W comes before it); no attack forward
  if(quickCombo.load() && a==Action::Forward && pl!=nullptr && w!=nullptr && ctrl[KeyCodec::ActionGeneric]) {
    if(!pl->resetAttack())
      pendingReset = w->tickCount()+500;
    ctrl[a] = false;
    return;
    }

  handleMovementAction(KeyCodec::ActionMapping{a,mapping}, true);

  if(pl!=nullptr && pl->interactive()!=nullptr && c!=nullptr && !c->isFree()) {
    auto inter = pl->interactive();
    if(inter->needToLockpick(*pl)) {
      processPickLock(*pl,*inter,a);
      return;
      }
    if(inter->isLadder()) {
      ctrl[a] = true;
      return;
      }
    }

  if(pl!=nullptr) {
    if(a==Action::Weapon) {
      if(ws!=WeaponState::NoWeapon) //Currently a weapon is active
        wctrl[WeaponClose] = true;
      else {
        if(wctrlLast>=WeaponAction::Weapon3 && pl->inventory().currentSpell(static_cast<uint8_t>(wctrlLast-3))==nullptr)
          wctrlLast=WeaponAction::WeaponBow;  //Spell no longer available -> fallback to Bow.
        if(wctrlLast==WeaponAction::WeaponBow && pl->currentRangedWeapon()==nullptr)
          wctrlLast=WeaponAction::WeaponMele; //Bow no longer available -> fallback to Mele.
        wctrl[wctrlLast] = true;
        }
      return;
      }

    if(a==Action::WeaponMele) {
      if(ws==WeaponState::Fist || ws==WeaponState::W1H || ws==WeaponState::W2H)
        wctrl[WeaponClose] = true; else
        wctrl[WeaponMele ] = true;
      return;
      }

    if(a==Action::WeaponBow) {
      if(ws==WeaponState::Bow || ws==WeaponState::CBow)
        wctrl[WeaponClose] = true; else
        wctrl[WeaponBow  ] = true;
      return;
      }

    if(a>=Action::WeaponMage3 && a<=Action::WeaponMage10) {
      int id = (a-Action::WeaponMage3+3);
      if(ws==WeaponState::Mage && slot==id)
        wctrl[WeaponClose] = true; else
        wctrl[id         ] = true;
      return;
      }

    if(key==Tempest::KeyEvent::K_Return)
      ctrl[Action::K_ENTER] = true;
    }

  // this odd behaviour is from original game, seem more like a bug
  // const bool actTunneling = (pl!=nullptr && pl->isAttackAnim());
  const bool actTunneling = false;

  int fk = -1;
  const bool g2Ctrl = this->g2Ctrl && !quickCombo.load();   // NB fix 94
  if((ctrl[KeyCodec::ActionGeneric] || actTunneling) && !g2Ctrl) {
    if(a==Action::Forward) {
      if(pl!=nullptr && pl->target()!=nullptr && pl->canFinish(*pl->target()) && !pl->isAttackAnim()) {
        fk = ActKill;
        } else {
        fk = ActForward;
        }
      }
    if(ws==WeaponState::Fist || ws==WeaponState::W1H || ws==WeaponState::W2H) {
      if(a==Action::Back)
        fk = ActBack;
      }
    if(ws!=WeaponState::NoWeapon && !g2Ctrl && !pl->hasState(BS_RUN)) {
      if(a==Action::Left  || a==Action::RotateL)
        fk = ActLeft;
      if(a==Action::Right || a==Action::RotateR)
        fk = ActRight;
      }
    }

  if(g2Ctrl) {
    if(ws!=WeaponState::NoWeapon) {
      if(a==Action::ActionGeneric) {
        if(pl!=nullptr && pl->target()!=nullptr && pl->canFinish(*pl->target()) && !pl->isAttackAnim()) {
          fk = ActKill;
          } else {
          if(this->wantsToMoveForward())
            fk = ActMove; else
            fk = ActForward;
          }
        }
      }
    if(ws==WeaponState::Fist || ws==WeaponState::W1H || ws==WeaponState::W2H) {
      if(a==Action::Parade)
        fk = ActBack;
      }
    if(ws!=WeaponState::NoWeapon && !pl->hasState(BS_RUN)) {
      if(a==Action::ActionLeft)
        fk = ActLeft;
      if(a==Action::ActionRight)
        fk = ActRight;
      }
    }

  if(fk>=0) {
    std::memset(actrl,0,sizeof(actrl));
    actrl[ActGeneric] = ctrl[KeyCodec::ActionGeneric];
    actrl[fk]         = true;

    ctrl[a] = true;
    return;
    }

  if(a==KeyCodec::ActionGeneric) {
    FocusAction fk = ActGeneric;
    if(this->wantsToMoveForward())
      fk = ActMove;
    std::memset(actrl,0,sizeof(actrl));
    actrl[fk] = true;
    ctrl[a]   = true;
    return;
    }

  if(a==Action::Walk) {
    toggleWalkMode();
    return;
    }

  if(a==Action::Sneak) {
    toggleSneakMode();
    return;
    }

  if(a==Action::FirstPerson) {
    if(auto c = Gothic::inst().camera())
      c->setFirstPerson(!c->isFirstPerson());
    return;
    }

  if(a==Action::K_O && Gothic::inst().isMarvinEnabled())
    marvinO();

  ctrl[a] = true;
  }

void PlayerControl::onKeyReleased(KeyCodec::Action a, KeyCodec::Mapping mapping) {
  auto w  = Gothic::inst().world();
  auto pl = w ? w->player() : nullptr;

  // The key of the way back from a transformation is read by implMove() in the next tick. A tap of the touch screen
  // presses and releases it in the same frame, so it is kept until implMove() takes it (and drops it itself).
  const bool latch = (a==Action::K_ENTER && pl!=nullptr && pl->isTransformed());
  if(!latch)
    ctrl[a] = false;

  handleMovementAction(KeyCodec::ActionMapping{a, mapping}, false);

  if(a==KeyCodec::Map && pl!=nullptr) {
    w->script().playerHotKeyScreenMap(*pl);
    }
  if(a==KeyCodec::Heal && pl!=nullptr) {
    w->script().playerHotLameHeal(*pl);
    }
  if(a==KeyCodec::Potion && pl!=nullptr) {
    w->script().playerHotLamePotion(*pl);
    }

  auto ws = pl==nullptr ? WeaponState::NoWeapon : pl->weaponState();
  if(ws==WeaponState::Bow || ws==WeaponState::CBow || ws==WeaponState::Mage) {
    if(a==KeyCodec::ActionGeneric || (!g2Ctrl && ws==WeaponState::Mage && a==KeyCodec::Forward))
      std::memset(actrl,0,sizeof(actrl));
    } else {
    std::memset(actrl,0,sizeof(actrl));
    }
  }

auto PlayerControl::handleMovementAction(KeyCodec::ActionMapping actionMapping, bool pressed) -> void {
  auto[action, mapping] = actionMapping;
  auto mappingIndex = (mapping == KeyCodec::Mapping::Primary ? size_t(0) : size_t(1));
  if (action == Action::Forward)
    movement.forwardBackward.main[mappingIndex] = pressed;
  else if (action == Action::Back)
    movement.forwardBackward.reverse[mappingIndex] = pressed;
  else if (action == Action::Right)
    movement.strafeRightLeft.main[mappingIndex] = pressed;
  else if (action == Action::Left)
    movement.strafeRightLeft.reverse[mappingIndex] = pressed;
  else if (action == Action::RotateR)
    movement.turnRightLeft.main[mappingIndex] = pressed;
  else if (action == Action::RotateL)
    movement.turnRightLeft.reverse[mappingIndex] = pressed;
  }

bool PlayerControl::isPressed(KeyCodec::Action a) const {
  return ctrl[a];
  }

void PlayerControl::onRotateMouse(float dAngleX, float dAngleY) {
  rotMouse  += dAngleX;
  rotMouseY += dAngleY;
  }

void PlayerControl::drawVobRay(DbgPainter& p) const {
  auto w = Gothic::inst().world();
  if(w==nullptr || w->player()==nullptr)
    return;
  auto pl    = w->player();
  auto focus = findFocus(&currentFocus);
  if(focus.interactive!=nullptr) {
    focus.interactive->drawVobRay(p, *pl);
    }
  if(focus.item!=nullptr) {
    focus.item->drawVobRay(p, *pl);
    }
  if(focus.npc!=nullptr) {
    pl->drawVobRay(p, *focus.npc);
    }
  }

/// The focus of a melee fight is sticky, as in the original game: the enemy stays the target, also when
/// he jumps out of the narrow focus cone in front of the hero (wolves and scavengers circle around),
/// so the hero keeps turning to him and the hits land. It is lost when he is down, far or behind a wall.
static bool keepFightFocus(Npc& pl, Npc* prev, Npc* found) {
  constexpr float StickyRange = 1000.f;
  if(prev==nullptr || prev==found)
    return false;
  const auto ws = pl.weaponState();
  if(ws!=WeaponState::Fist && ws!=WeaponState::W1H && ws!=WeaponState::W2H)
    return false;
  if(pl.isDown() || pl.interactive()!=nullptr)
    return false;
  // the pointer may outlive the character: the world knows which of them are still there
  auto w = Gothic::inst().world();
  if(w==nullptr || w->validateFocus(Focus(*prev)).npc!=prev)
    return false;
  if(prev->isDown())
    return false;
  if(found!=nullptr && !found->isDown() && pl.isEnemy(*found) && pl.qDistTo(*found)<pl.qDistTo(*prev))
    return false; // a closer enemy right in front: the focus goes to him
  if(!pl.isEnemy(*prev) && prev->target()!=&pl)
    return false;
  if(pl.qDistTo(*prev)>StickyRange*StickyRange)
    return false;
  return !w->physic()->ray(pl.collosionCenter(),prev->collosionCenter()).hasCol;
  }

void PlayerControl::tickFocus() {
  Npc* prevNpc = currentFocus.npc;
  currentFocus = findFocus(&currentFocus);
  if(lockedNpc==nullptr) {
    auto w = Gothic::inst().world();
    if(auto pl = (w!=nullptr ? w->player() : nullptr))
      if(keepFightFocus(*pl,prevNpc,currentFocus.npc))
        currentFocus = Focus(*prevNpc);
    }
  if(lockedNpc!=nullptr) {
    Npc* prev = lockedNpc;
    if(validateLock()) {
      // the lock holds a target that is farther than the focus of the game would see
      currentFocus = Focus(*lockedNpc);
      } else {
      lockedNpc = nullptr;
      // the held target has died or is knocked out: the lock goes to the next enemy in range, if there is one,
      // and is released only when nobody is left
      if(lockedTargetDown(prev) && reacquireLock())
        currentFocus = Focus(*lockedNpc);
      }
    }
  setTarget(currentFocus.npc);

  if(!ctrl[Action::ActionGeneric])
    return;

  auto focus = currentFocus;
  if(focus.interactive!=nullptr && interact(*focus.interactive)) {
    clearInput();
    }
  else if(focus.npc!=nullptr && interact(*focus.npc)) {
    clearInput();
    }
  else if(focus.item!=nullptr && interact(*focus.item)) {
    clearInput();
    }

  if(focus.npc)
    actionFocus(*focus.npc); else
    emptyFocus();
  }

// NB fix 115: the tempo of QUICK by the overlay of the fighting style that New Balance put on the hero
// (RX_ApplyAnim_Weapons): the sabre - HUMANS_1HDEXST1..3, the rapier - HUMANS_RAPIER_ST1..3
float PlayerControl::quickMeleeSpeed(const Npc& pl) {
  if(auto* w = Gothic::inst().world(); w!=nullptr && w->script().nbIntVar("AIV_HALLBERD")>0)
    return QuickSpeedHalberd;   // NB fix 267
  // NB fix 329: the orcish weapons keep the fast tempo (2.3) - by the name of the instance (ITMW_2H_ORCAXE_*, ORCSWORD, ORCMACE,
  // ORCHUMAN*, ...; the Orcslayer sword is a human one) or by the overlay of the orcish style (HUMANS_AXEST2)
  if(auto* w = Gothic::inst().world(); w!=nullptr)
    if(auto* it = const_cast<Npc&>(pl).currentMeleeWeapon(); it!=nullptr) {
      const std::string nm = w->script().nbItemName(it->clsId());
      if(nm.find("ORC")!=std::string::npos && nm.find("ORCSLAYER")==std::string::npos)
        return QuickSpeedOrc;
      if(nm.find("SPEER")!=std::string::npos)   // the spears (ITMW_SPEER*, ...)
        return QuickSpeedSpear;
      }
  for(auto& n:pl.overlayNames()) {
    std::string s = n;
    for(auto& c:s)
      c = char(std::toupper(static_cast<unsigned char>(c)));
    if(s.find("RAPIER")!=std::string::npos)
      return QuickSpeedRapier;
    if(s.find("1HDEXST")!=std::string::npos)
      return QuickSpeedSaber;
    if(s.find("AXEST2")!=std::string::npos)
      return QuickSpeedOrc;   // NB fix 329
    if(s.find("SPST")!=std::string::npos)
      return QuickSpeedSpear;   // NB fix 329: the style of the spear
    }
  return QuickSpeedMelee;   // NB fix 329: was QuickSpeed (2.3)
  }

/// NB fix 329: a spear in the hand (not the halberd, not an orcish weapon) - QUICK does not work with it
bool PlayerControl::isSpear(const Npc& pl) {
  auto* w = Gothic::inst().world();
  if(w==nullptr || w->script().nbIntVar("AIV_HALLBERD")>0)
    return false;
  if(auto* it = const_cast<Npc&>(pl).currentMeleeWeapon(); it!=nullptr) {
    const std::string nm = w->script().nbItemName(it->clsId());
    if(nm.find("ORC")!=std::string::npos && nm.find("ORCSLAYER")==std::string::npos)
      return false;
    if(nm.find("SPEER")!=std::string::npos)
      return true;
    }
  for(auto& n:pl.overlayNames()) {
    std::string s = n;
    for(auto& c:s)
      c = char(std::toupper(static_cast<unsigned char>(c)));
    if(s.find("SPST")!=std::string::npos)
      return true;
    }
  return false;
  }

/// NB fix 300: the times of the quick attack are the ticks of the world; a loaded save (or another world) starts the count of the
/// ticks again, and a time kept from before it was far ahead - QUICK did nothing for as long (the log 32af2d7d: "swing at 17188").
/// None of them can lie far in the future, so a time that does is dropped
void PlayerControl::nbQuickTimesSane(uint64_t now) {
  if(quickSwingAt>now+1000)
    quickSwingAt = 0;
  if(pendingReset>now+5000)
    pendingReset = 0;
  if(quickUntil>now+2*QuickTime+1000) {
    quickUntil = 0;
    Npc::nbQuickSpeed = 1.f;
    }
  }

void PlayerControl::quickAttack() {
  // NB fix 96, 98: QUICK of the touch screen - the forward blows of the sword button, faster and reset after each hit
  auto w  = Gothic::inst().world();
  auto pl = w!=nullptr ? w->player() : nullptr;
  if(pl==nullptr)
    return;
  if(isSpear(*pl))
    return;   // NB fix 329: no QUICK with a spear
  const auto ws = pl->weaponState();
  nbQuickTimesSane(w->tickCount());   // NB fix 300
  // NB fix 293 (diagnostics): what the tap finds - the quick attack of the sword stopped working until the next start
  Tempest::Log::i("[ctx] quick attack: tap, weapon state ",int(ws)," pending ",int(quickPending)," active ",int(quickActive),
                  " until ",int(quickUntil!=0)," attack anim ",int(pl->isAttackAnim())," prehit ",int(pl->isPrehit()),
                  " casting ",int(casting)," swing at ",int64_t(quickSwingAt)-int64_t(w->tickCount()));
  if(ws==WeaponState::W1H || ws==WeaponState::W2H) {
    quickPending  = 1;                     // NB fix 114: one tap - one blow
    quickSpeedNow = quickMeleeSpeed(*pl);   // NB fix 115: the tempo of the fighting style
    return;
    }
  if(ws!=WeaponState::Mage || quickUntil!=0)
    return;
  quickCount   = 0;
  quickSwingAt = 0;
  quickUntil = w->tickCount()+(ws==WeaponState::Mage ? 2*QuickTime : QuickTime);   // NB fix 103: the spells are longer
  }

/// NB fix 133: the forward / back of the movement are let go, when the touch controls hold them no longer; true when
/// one of them was still on
bool PlayerControl::nbReleaseStuckMove(bool forward, bool back) {
  bool ret = false;
  if(forward && movement.forwardBackward.value()>0.f) {
    movement.forwardBackward.releaseMain();
    ctrl[KeyCodec::Forward] = false;
    ret = true;
    }
  if(back && movement.forwardBackward.value()<0.f) {
    movement.forwardBackward.releaseReverse();
    ctrl[KeyCodec::Back] = false;
    ret = true;
    }
  return ret;
  }

std::string PlayerControl::nbInputDebug() const {
  std::string ret = "fwd="+std::to_string(int(movement.forwardBackward.value()))+
                    " side="+std::to_string(int(movement.strafeRightLeft.value()))+
                    " act="+std::to_string(int(ctrl[KeyCodec::ActionGeneric]))+
                    " ctrlFwd="+std::to_string(int(ctrl[KeyCodec::Forward]))+" actrl=";
  for(bool b:actrl)
    ret += b ? '1' : '0';
  ret += " quick="+std::to_string(int(quickPending))+std::to_string(int(quickActive))+(quickUntil!=0 ? "u" : "");
  return ret;
  }

void PlayerControl::clearFocus() {
  currentFocus = Focus();
  lockedNpc    = nullptr;
  }

void PlayerControl::actionFocus(Npc& other) {
  setTarget(&other);
  }

void PlayerControl::emptyFocus() {
  setTarget(nullptr);
  }

Focus PlayerControl::focus() const {
  return currentFocus;
  }

bool PlayerControl::hasActionFocus() const {
  if(!ctrl[Action::ActionGeneric])
    return false;
  return currentFocus.npc!=nullptr;
  }

bool PlayerControl::interact(Interactive &it) {
  auto w = Gothic::inst().world();
  if(w==nullptr || w->player()==nullptr)
    return false;
  auto pl = w->player();
  if(w->player()->isDown())
    return true;
  if(!canInteract())
    return false;
  if(it.isContainer()){
    inv.open(*pl,it);
    return true;
    }
  if(pl->setInteraction(&it)){
    }
  return true;
  }

bool PlayerControl::interact(Npc &other) {
  auto w = Gothic::inst().world();
  if(w==nullptr || w->player()==nullptr)
    return false;
  auto pl = w->player();
  if(pl->isDown())
    return true;
  if(!canInteract())
    return false;
  auto state = pl->bodyStateMasked();
  if(other.isDown()) {
    if(state!=BS_STAND && state!=BS_SNEAK && state!=BS_SWIM && state!=BS_DIVE)
      return false;
    if(!inv.ransack(*w->player(),other))
      w->script().printNothingToGet();
    } else {
    if((state&BS_MAX)!=BS_NONE)
      return false;
    other.startDialog(*pl);
    }
  return true;
  }

bool PlayerControl::interact(Item &item) {
  auto w = Gothic::inst().world();
  if(w==nullptr || w->player()==nullptr)
    return false;
  auto pl = w->player();
  if(item.isTorchBurn() && pl->isUsingTorch())
    return false;
  if(pl->isDown())
    return true;
  if(!canInteract())
    return false;
  return pl->takeItem(item)!=nullptr;
  }

void PlayerControl::moveFocus(FocusAction act) {
  auto w = Gothic::inst().world();
  auto c = Gothic::inst().camera();
  if(w==nullptr || c==nullptr || currentFocus.npc==nullptr)
    return;

  auto vp  = c->viewProj();
  auto pos = currentFocus.npc->centerPosition();
  vp.project(pos);

  Npc* next = nullptr;
  auto npos = Tempest::Vec3();
  for(uint32_t i=0; i<w->npcCount(); ++i) {
    auto npc = w->npcById(i);
    if(npc->isPlayer())
      continue;
    auto p = npc->centerPosition();
    vp.project(p);

    if(std::abs(p.x)>1.f || std::abs(p.y)>1.f || p.z<0.f)
      continue;

    if(!w->testFocusNpc(npc))
      continue;

    if(act==ActLeft && p.x<pos.x && (next==nullptr || npos.x<p.x)) {
      npos = p;
      next = npc;
      }
    if(act==ActRight && p.x>pos.x && (next==nullptr || npos.x>p.x)) {
      npos = p;
      next = npc;
      }
    }

  if(next==nullptr)
    return;
  currentFocus.npc = next;
  if(lockedNpc!=nullptr)
    lockedNpc = next;
  }

void PlayerControl::toggleWalkMode() {
  auto w = Gothic::inst().world();
  if(w==nullptr || w->player()==nullptr)
    return;
  auto pl = w->player();
  pl->setWalkMode(pl->walkMode()^WalkBit::WM_Walk);
  }

void PlayerControl::toggleSneakMode() {
  auto w = Gothic::inst().world();
  if(w==nullptr || w->player()==nullptr)
    return;
  auto pl = w->player();
  if(!pl->canSneak() || (pl->walkMode()&WalkBit::WM_Sneak)==WalkBit::WM_Sneak) {
    pl->setWalkMode(pl->walkMode() & (~WalkBit::WM_Sneak));
    } else {
    pl->setWalkMode(pl->walkMode()^WalkBit::WM_Sneak);
    }
  }

bool PlayerControl::canInteract() const {
  auto w = Gothic::inst().world();
  if(w==nullptr || w->player()==nullptr)
    return false;
  auto pl = w->player();
  if(pl->weaponState()!=WeaponState::NoWeapon || pl->isAiBusy())
    return false;
  return true;
  }

void PlayerControl::clearInput() {
  movement.reset();
  std::memset(ctrl, 0,sizeof(ctrl));
  std::memset(actrl,0,sizeof(actrl));
  std::memset(wctrl,0,sizeof(wctrl));
  }

void PlayerControl::marvinF8(uint64_t dt) {
  auto w = Gothic::inst().world();
  if(w==nullptr || w->player()==nullptr)
    return;

  auto& pl  = *w->player();
  auto  pos = pl.position();
  float rot = pl.rotationRad();
  float s   = std::sin(rot), c = std::cos(rot);

  Tempest::Vec3 dp(c,0.8f,s);
  pos += dp*6000*float(dt)/1000.f;

  pl.changeAttribute(ATR_HITPOINTS,pl.attribute(ATR_HITPOINTSMAX),false);
  pl.changeAttribute(ATR_MANA,     pl.attribute(ATR_MANAMAX),     false);
  pl.clearState(false);
  pl.clearSpeed();
  pl.clearAiQueue();
  pl.setPosition(pos);
  pl.setInteraction(nullptr,true);
  pl.setAnim(AnimationSolver::Idle);

  if(auto c = Gothic::inst().camera())
    c->reset();
  }

void PlayerControl::marvinK(uint64_t dt) {
  auto w = Gothic::inst().world();
  if (w == nullptr || w->player() == nullptr)
    return;

  auto& pl = *w->player();
  auto  pos = pl.position();
  float rot = pl.rotationRad();
  float s = std::sin(rot), c = std::cos(rot);

  Tempest::Vec3 dp(c, 0.0f, s);
  pos += dp * 6000 * float(dt) / 1000.f;

  pl.clearState(false);
  pl.clearSpeed();
  pl.setPosition(pos);
  pl.setInteraction(nullptr,true);
  // pl.setAnim(AnimationSolver::Idle); // Original G2 behaviour: K doesn't stop running
  }

void PlayerControl::marvinO() {
  auto w = Gothic::inst().world();
  if (w == nullptr || w->player() == nullptr || w->player()->target() == nullptr)
    return;

  auto target = w->player()->target();

  w->setPlayer(target);
  }

Focus PlayerControl::findFocus(const Focus* prev) const {
  auto w = Gothic::inst().world();
  auto c = Gothic::inst().camera();
  if(w==nullptr)
    return Focus();
  if(w->player()!=nullptr && w->player()->isDown())
    return Focus();
  if(c!=nullptr && c->isCutscene())
    return Focus();
  if(!cacheFocus)
    prev = nullptr;

  if(prev)
    return w->findFocus(*prev);
  return w->findFocus(Focus());
  }

bool PlayerControl::tickCameraMove(uint64_t dt) {
  auto w = Gothic::inst().world();
  if(w==nullptr)
    return false;

  Npc*  pl     = w->player();
  auto  camera = Gothic::inst().camera();
  if(camera==nullptr || (pl!=nullptr && !camera->isFree()))
    return false;

  rotMouse = 0;
  if(ctrl[KeyCodec::Left] || (ctrl[KeyCodec::RotateL] && ctrl[KeyCodec::Jump])) {
    camera->moveLeft(dt);
    return true;
    }
  if(ctrl[KeyCodec::Right] || (ctrl[KeyCodec::RotateR] && ctrl[KeyCodec::Jump])) {
    camera->moveRight(dt);
    return true;
    }

  auto turningVal = movement.turnRightLeft.value();
  if(turningVal > 0.f)
    camera->rotateRight(dt);
  else if(turningVal < 0.f)
    camera->rotateLeft(dt);

  auto forwardVal = movement.forwardBackward.value();
  if(forwardVal > 0.f)
    camera->moveForward(dt);
  else if(forwardVal < 0.f)
    camera->moveBack(dt);
  return true;
  }

bool PlayerControl::tickMove(uint64_t dt) {
  auto w = Gothic::inst().world();
  if(w==nullptr)
    return false;
  const float dtF = float(dt)/1000.f;

  Npc*  pl     = w->player();
  auto  camera = Gothic::inst().camera();

  if(w->isCutsceneLock())
    clearInput();

  if(tickCameraMove(dt))
    return true;

  if(ctrl[Action::K_F8] && Gothic::inst().isMarvinEnabled())
    marvinF8(dt);
  if(ctrl[Action::K_K] && Gothic::inst().isMarvinEnabled())
    marvinK(dt);
  cacheFocus = ctrl[Action::ActionGeneric];
  if(camera!=nullptr)
    camera->setLookBack(ctrl[Action::LookBack]);

  if(pl==nullptr)
    return true;

  diagonalOk = false;
  implMove(dt);

  {
    // a diagonal walk of the gamepad: the body and the step turn to the side smoothly, and back to straight when the walk is over
    const float dest = diagonalOk ? padYaw : 0.f;
    const float cur  = pl->moveYaw();
    const float stp  = 540.f*dtF;
    pl->setMoveYaw(cur+std::clamp(dest-cur,-stp,stp));
    }

  float runAngle = pl->runAngle();
  if(runAngle!=0.f || std::fabs(runAngleDest)>0.01f) {
    const float speed = 35.f;
    if(runAngle<runAngleDest) {
      runAngle+=speed*dtF;
      if(runAngle>runAngleDest)
        runAngle = runAngleDest;
      pl->setRunAngle(runAngle);
      }
    else if(runAngle>runAngleDest) {
      runAngle-=speed*dtF;
      if(runAngle<runAngleDest)
        runAngle = runAngleDest;
      pl->setRunAngle(runAngle);
      }
    }

  rotMouseY = 0;
  return true;
  }

void PlayerControl::implMove(uint64_t dt) {
  auto  w         = Gothic::inst().world();
  Npc&  pl        = *w->player();
  nbQuickTimesSane(w->tickCount());
  float rot       = pl.rotation();
  float rotY      = pl.rotationY();
  // 100 / 200 according to some sources, yet my mesures are 90/180
  float rspeed    = (pl.weaponState()==WeaponState::NoWeapon ? 90.f : 180.f)*(float(dt)/1000.f);
  auto  ws        = pl.weaponState();
  auto  bs        = pl.bodyStateMasked();
  bool  allowRot  = !ctrl[KeyCodec::ActionGeneric] && pl.isRotationAllowed();

  Npc::Anim ani = Npc::Anim::Idle;

  if(bs==BS_DEAD)
    return;
  if(bs==BS_UNCONSCIOUS)
    return;

  if(!pl.isAiQueueEmpty()) {
    runAngleDest = 0;
    return;
    }

  if(pl.interactive()!=nullptr) {
    runAngleDest = 0;
    implMoveMobsi(pl,dt);
    return;
    }

  if(pl.canSwitchWeapon()) {
    if(wctrl[WeaponClose]) {
      wctrl[WeaponClose] = !(pl.closeWeapon(false) || pl.isMonster());
      return;
      }
    if(wctrl[WeaponMele]) {
      bool ret=false;
      if(pl.currentMeleeWeapon()!=nullptr)
        ret = pl.drawWeaponMelee(); else
        ret = pl.drawWeaponFist();
      wctrl[WeaponMele] = !ret;
      wctrlLast         = WeaponMele;
      if(!wctrl[WeaponMele])
        return;
      }
    if(wctrl[WeaponBow]) {
      if(pl.currentRangedWeapon()!=nullptr) {
        wctrl[WeaponBow] = !pl.drawWeaponBow();
        wctrlLast        = WeaponBow;
        } else {
        wctrl[WeaponBow] = false;
        }
      if(!wctrl[WeaponBow])
        return;
      }
    for(uint8_t i=0;i<8;++i) {
      if(wctrl[Weapon3+i]){
        if(pl.inventory().currentSpell(i)!=nullptr){
          bool ret = pl.drawMage(uint8_t(3+i));
          wctrl[Weapon3+i] = !ret;
          wctrlLast = static_cast<WeaponAction>(Weapon3+i);
          if(ret) {
            if(auto spl = pl.inventory().currentSpell(i)) {
              Gothic::inst().onPrint(spl->description());
              }
            }
          } else {
          wctrl[Weapon3+i] = false;
          return;
          }
        }
      }
    }

  if(!pl.isInState(ScriptFn()) || dlg.isActive()) {
    runAngleDest = 0;
    return;
    }

  // The lock holds the hero turned to the target all the time (not only while the action key is held): turning by hand would only
  // fight it, so the turn input of the stick is the step to the side instead and goes around the target.
  // NB fix 194: with the partial focus the lock turns the hero to his target only while he stands; a step to the side or a
  // turn goes where the stick points (as with the mouse on the PC: the target stays marked, the hero does not circle it)
  const bool moveInput = wantsToMoveForward() || wantsToMoveBackward() || wantsToStrafeLeft() || wantsToStrafeRight() ||
                         wantsToTurnLeft() || wantsToTurnRight() || std::fabs(padSide)>PadStepAt;
  const bool lockFace = lockedNpc!=nullptr && ws!=WeaponState::NoWeapon && pl.isRotationAllowed() &&
                        !(partialFocus.load() && moveInput);

  int rotation = 0;
  if(allowRot) {
    if(lockFace) {
      rotMouse = 0;
      } else {
      if(this->wantsToTurnLeft()) {
        rot += rspeed;
        rotation = -1;
        rotMouse=0;
        }
      if(this->wantsToTurnRight()) {
        rot -= rspeed;
        rotation = 1;
        rotMouse=0;
        }
      if(std::fabs(rotMouse)>0.f) {
        if(rotMouse>0)
          rotation = -1; else
          rotation = 1;
        rot += rotMouse;
        rotMouse  = 0;
        }
      }
    rotY+=rotMouseY;
    } else {
    rotMouse  = 0;
    rotMouseY = 0;
    }

  if(lockFace)
    processLockRotate(pl,rot,dt);

  pl.setDirectionY(rotY);
  if(pl.isFalling() || pl.isSlide() || pl.isInAir() || pl.isJump() || pl.isJumpUp()){
    pl.setDirection(rot);
    runAngleDest = 0;
    return;
    }

  if(casting) {
    if(!actrl[ActForward] || (Gothic::inst().version().game==1 && pl.attribute(ATR_MANA)==0)) {
      casting = false;
      pl.endCastSpell(true);
      }
    return;
    }

  if(ctrl[Action::K_ENTER]) {
    pl.transformBack();
    ctrl[Action::K_ENTER] = false;
    }

  // NB fix 96, 98: the quick attack - the forward blow (the sword button) played faster, cut off right after its hit
  // (the reset of the position) and the next one at once
  // NB fix 135: the quick attack returns before the movement below - the run the hero had when QUICK was tapped went on by
  // itself (and the turn to the target steered it at the target). Without the stick the hero stands
  const bool noMoveInput = !wantsToMoveForward() && !wantsToMoveBackward() && !wantsToStrafeLeft() && !wantsToStrafeRight();
  const auto quickStand  = [&]() {
    if(noMoveInput && !pl.isInAir() && !pl.isSwim() && !pl.isDive())
      pl.setAnim(Npc::Anim::Idle);
    };
  if(quickUntil!=0) {
    auto*      wr  = Gothic::inst().world();
    const auto now = wr!=nullptr ? wr->tickCount() : 0;
    const bool mage     = ws==WeaponState::Mage;
    // NB fix 103: the last spell is cast to its end before the speed goes back
    const bool castDone = !mage || pl.bodyStateMasked()==BS_STAND;
    if(wr==nullptr || now>quickUntil || (quickCount>=QuickHits && castDone) ||
       (ws!=WeaponState::W1H && ws!=WeaponState::W2H && !mage)) {
      quickUntil = 0;
      Npc::nbQuickSpeed = 1.f;
      } else
    if(mage) {
      // NB fix 103: QUICK with magic - the spell in the hand cast QuickHits times in a row, faster (QuickSpellSpeed)
      Npc::nbQuickSpeed = QuickSpellSpeed;
      quickStand();   // NB fix 135
      if(auto other = pl.target()) {
        auto dp = other->centerPosition()-pl.centerPosition();
        pl.turnTo(dp.x,dp.z,true,dt);
        }
      if(quickCount<QuickHits && !casting) {
        const auto r = pl.beginCastSpell();
        if(r==Npc::BC_Invest) {
          pl.endCastSpell(true);   // a spell that is charged goes at its first level
          ++quickCount;
          } else
        if(r==Npc::BC_Cast) {
          ++quickCount;
          } else
        if(r==Npc::BC_NoMana) {
          quickCount = QuickHits;
          }
        }
      return;
      } else {
      // melee: done below (NB fix 114)
      quickUntil = 0;
      }
    }

  // NB fix 114: QUICK with a melee weapon - one tap, one blow, faster (QuickSpeed). A tap during a blow waits for its hit,
  // cuts the rest of it (the reset of the position, as W on the PC) and starts the next blow. Without a new tap the blow
  // plays to its end, then the speed goes back.
  if(quickPending>0 || quickActive) {
    auto*      wr  = Gothic::inst().world();
    const auto now = wr!=nullptr ? wr->tickCount() : 0;
    if(wr==nullptr || (ws!=WeaponState::W1H && ws!=WeaponState::W2H) || pl.isDead() || pl.isDown()) {
      quickPending = 0;
      quickActive  = false;
      Npc::nbQuickSpeed = 1.f;
      } else {
      Npc::nbQuickSpeed = quickSpeedNow;   // NB fix 115: by the fighting style
      quickStand();   // NB fix 135
      if(auto other = pl.target()) {
        auto dp = other->centerPosition()-pl.centerPosition();
        pl.turnTo(dp.x,dp.z,true,dt);
        }
      bool attacking = pl.isAttackAnim();
      if(quickPending>0) {
        if(attacking && now>=quickSwingAt && pl.resetAttack())   // only after the hit of the blow
          attacking = false;
        if(!attacking && now>=quickSwingAt) {
          pl.swingSword();
          quickPending = 0;
          quickActive  = true;
          quickSwingAt = now+200;   // the blow starts a few frames later
          }
        return;
        }
      if(attacking || now<quickSwingAt)
        return;
      quickActive = false;
      Npc::nbQuickSpeed = 1.f;
      }
    }

  // NB fix 95: the reset of the position of the quick attack, as soon as the blow is done
  if(pendingReset!=0) {
    auto* wr = Gothic::inst().world();
    if(wr==nullptr || wr->tickCount()>pendingReset || pl.resetAttack())
      pendingReset = 0;
    }

  bool aimMove = false;   // NB fix 335
  // NB fix 336: the PC walks crouched while aiming (the hero is low with the bow drawn): the sneak walk mode, only for the time of the
  // walk with the aim held; the mode the player had comes back at once
  {
  const bool aimWantsMove = freeAimNow.load() && (ws==WeaponState::Bow || ws==WeaponState::CBow) && ctrl[KeyCodec::ActionGeneric] &&
                            (wantsToMoveForward() || wantsToMoveBackward() || wantsToStrafeLeft() || wantsToStrafeRight());
  const bool sneaking = (pl.walkMode()&WalkBit::WM_Sneak)==WalkBit::WM_Sneak;
  if(aimWantsMove && !sneaking && !aimSneak && pl.canSneak()) {
    pl.setWalkMode(pl.walkMode()|WalkBit::WM_Sneak);
    aimSneak = true;
    } else
  if(!aimWantsMove && aimSneak) {
    pl.setWalkMode(pl.walkMode() & (~WalkBit::WM_Sneak));
    aimSneak = false;
    }
  // NB fix 337: the arms of the aiming (the draw of the string) over the walk
  if(aimWantsMove!=aimOverlay) {
    aimOverlay = aimWantsMove;
    pl.nbAimOverlay(aimWantsMove);
    }
  }
  if((ws==WeaponState::Bow || ws==WeaponState::CBow) && pl.hasAmmunition()) {
    // NB fix 335: with the free aiming the hero walks while he aims (PC): the stick makes the usual movement below (forward, back,
    // side steps), the aim button stays held and the crosshair works. A shot (ActForward) goes the old way, Npc::shootBow takes it from the walk
    // (the aim button is held: ctrl[ActionGeneric]; in the controls of Gothic 2 its press also sets actrl[ActForward], the shot loop)
    aimMove = freeAimNow.load() && ctrl[KeyCodec::ActionGeneric] &&
              (wantsToMoveForward() || wantsToMoveBackward() || wantsToStrafeLeft() || wantsToStrafeRight());
    if(aimMove) {
      actrl[ActLeft]  = false;
      actrl[ActRight] = false;
      actrl[ActBack]  = false;
      if(auto* wr = Gothic::inst().world())
        aimWalkAt = wr->tickCount();
      // the held aim shoots by itself (the shot loop below, every reload); here it shoots from the walk and does NOT return - the
      // movement below goes on (the log of 3.12: the shot loop ended the tick before the movement, "either walks or shoots")
      if(pl.shootBow(currentFocus.interactive))
        Tempest::Log::i("[hero] shot from the walk");
      } else
    if(actrl[ActGeneric] || actrl[ActForward]) {
      // NB fix 322: with the free aiming the hero does not turn to the focus, the camera aims
      if(auto other = freeAimNow.load() ? nullptr : pl.target()) {
        auto dp = other->position()-pl.position();
        pl.turnTo(dp.x,dp.z,true,dt);
        pl.aimBow();
        }
      else if(currentFocus.interactive!=nullptr && !freeAimNow.load()) {
        auto dp = currentFocus.interactive->position()-pl.position();
        pl.turnTo(dp.x,dp.z,false,dt);
        pl.aimBow();
        }
      else {
        pl.aimBow();
        }

      if(actrl[ActLeft]) {
        moveFocus(ActLeft);
        actrl[ActLeft]  = false;
        }
      if(actrl[ActRight]) {
        moveFocus(ActRight);
        actrl[ActRight]  = false;
        }
      if(!actrl[ActForward])
        return;
      }
    }

  if(ws==WeaponState::Mage) {
    if(actrl[ActGeneric] || actrl[ActForward] || ctrl[KeyCodec::ActionGeneric]) {
      if(auto other = pl.target()) {
        auto dp = other->centerPosition() - pl.centerPosition();
        pl.turnTo(dp.x,dp.z,true,dt);
        } else
      if(currentFocus.interactive!=nullptr) {
        auto dp = currentFocus.interactive->position()-pl.position();
        pl.turnTo(dp.x,dp.z,false,dt);
        }

      if(actrl[ActLeft]) {
        moveFocus(ActLeft);
        actrl[ActLeft]  = false;
        }
      if(actrl[ActRight]) {
        moveFocus(ActRight);
        actrl[ActRight]  = false;
        }
      if(!actrl[ActForward]) {
        pl.setAnim(Npc::Anim::Idle);
        return;
        }
      }
    }

  if(!aimMove && (actrl[ActForward] || actrl[ActMove])) {
    ctrl [Action::Forward] = actrl[ActMove];
    actrl[ActMove]         = false;
    if(ws!=WeaponState::Mage && !(g2Ctrl && (ws==WeaponState::Bow || ws==WeaponState::CBow))) {
      actrl[ActForward] = false;
      if(!ctrl[Action::Forward])
        movement.reset();
      }
    switch(ws) {
      case WeaponState::NoWeapon:
        break;
      case WeaponState::Fist:
        pl.fistShoot();
        return;
      case WeaponState::W1H:
      case WeaponState::W2H: {
        pl.swingSword();
        return;
        }
      case WeaponState::Bow:
      case WeaponState::CBow: {
        pl.shootBow(currentFocus.interactive);
        return;
        }
      case WeaponState::Mage: {
        casting = (pl.beginCastSpell()==Npc::BC_Invest);
        if(!casting)
          actrl[ActForward] = false;
        return;
        }
      }
    }

  if(actrl[ActKill]) {
    if((ws==WeaponState::W1H || ws==WeaponState::W2H) && pl.target()!=nullptr && pl.canFinish(*pl.target()))
      pl.finishingMove();
    actrl[ActKill] = false;
    }

  if(actrl[ActLeft] || actrl[ActRight] || actrl[ActBack]) {
    auto ws = pl.weaponState();
    if(ws==WeaponState::Fist) {
      if(actrl[ActBack])
        pl.blockFist();
      return;
      }
    else if(ws==WeaponState::W1H || ws==WeaponState::W2H) {
      if(actrl[ActLeft] && pl.swingSwordL()) {
        movement.strafeRightLeft.reset();
        }
      else if(actrl[ActRight] && pl.swingSwordR()) {
        movement.strafeRightLeft.reset();
        }
      else if(actrl[ActBack] && pl.blockSword()) {
        // movement.forwardBackward.reset();
        }

      actrl[ActLeft]  = false;
      actrl[ActRight] = false;
      // actrl[ActBack]  = false;
      return;
      }
    else if(ws==WeaponState::Mage) {
      if(actrl[ActLeft]) {
        moveFocus(ActLeft);
        actrl[ActLeft]  = false;
        }
      if(actrl[ActRight]) {
        moveFocus(ActRight);
        actrl[ActRight]  = false;
        }
      }
    }

  // the left stick of a gamepad pushed to the side while the target is locked: a side step around it
  const bool padLeft  = lockFace && padSide<-PadStepAt;
  const bool padRight = lockFace && padSide> PadStepAt;
  if(this->wantsToStrafeLeft() || padLeft || (lockFace && this->wantsToTurnLeft())) {
    ani = Npc::Anim::MoveL;
    }
  else if(this->wantsToStrafeRight() || padRight || (lockFace && this->wantsToTurnRight())) {
    ani = Npc::Anim::MoveR;
    }
  else if(this->wantsToMoveForward()) {
    if((pl.walkMode()&WalkBit::WM_Dive)!=WalkBit::WM_Dive) {
      ani = Npc::Anim::Move;
      }
    else if(pl.isDive()) {
      pl.setDirectionY(rotY - rspeed);
      return;
      }
    }
  else if(this->wantsToMoveBackward()) {
    if((pl.walkMode()&WalkBit::WM_Dive)!=WalkBit::WM_Dive) {
      ani = Npc::Anim::MoveBack;
      } else if(pl.isDive()) {
      pl.setDirectionY(rotY + rspeed);
      return;
      }
    }


  if(ctrl[Action::Jump]) {
    if(pl.bodyStateMasked()==BS_JUMP) {
      ani = Npc::Anim::Idle;
      }
    else if(pl.isDive()) {
      ani = Npc::Anim::Move;
      }
    else if(pl.isSwim()) {
      pl.startDive();
      }
    else if(pl.isInWater()) {
      auto& g  = w->script().guildVal();
      auto  gl = pl.guild();

      if(0<=gl && gl<GIL_MAX && pl.isStanding()) {
        MoveAlgo::JumpStatus jump;
        jump.anim   = Npc::Anim::JumpUp;
        jump.height = float(g.jumpup_height[gl])+pl.position().y;
        pl.startClimb(jump);
        }
      }
    else if(pl.isStanding()) {
      auto jump = pl.tryJump();
      if(!pl.isFalling() && !pl.isSlide() && jump.anim!=Npc::Anim::Jump){
        pl.startClimb(jump);
        return;
        }
      ani = Npc::Anim::Jump;
      }
    else if(!pl.isAttackAnim() && !pl.isCasting()) {
      ani = Npc::Anim::Jump;
      }
    }

  if(!pl.isCasting()) {
    if(ani==Npc::Anim::Jump) {
      pl.setAnimRotate(0);
      rotation = 0;
      }

    if(pl.isAttackAnim()) {
      if((ani==Npc::Anim::MoveL || ani==Npc::Anim::MoveR/* || ani==Npc::Anim::MoveBack*/) && pl.hasState(BS_RUN)) {
        ani = Npc::Anim::Idle;
        }

      if(!pl.hasState(BS_RUN) && ani==Npc::Anim::Idle) {
        // charge-run
        ani = Npc::Anim::NoAnim;
        }
      if((ani==Npc::Anim::MoveL || ani==Npc::Anim::MoveR) &&
          pl.hasState(BS_STAND) && pl.hasState(BS_HIT)) {
        // no charge to strafe transition
        ani = Npc::Anim::NoAnim;
        }
      }

    if(bs==BS_LIE) {
      ani = (ani==Npc::Anim::Move) ? Npc::Anim::Idle : Npc::Anim::NoAnim;
      rot = pl.rotation();
      }

    // NB fix 305: the acrobatics of New Balance - one press of a side key is ONE roll (PC). The roll (T_*RUNSTRAFEL) is a
    // transition that ends in S_RUN, so a key that is still held when it ends started the next roll at once. Now a held
    // key starts a roll only once: the next one needs a release (or the other side) first
    {
      const int side = ani==Npc::Anim::MoveL ? -1 : (ani==Npc::Anim::MoveR ? 1 : 0);
      if(side==0 || !pl.hasOverlay("HUMANS_ACROBATIC.MDS")) {
        if(nbRollKey!=0)
          Tempest::Log::i("[hero] acro: key released (",nbRollKey<0 ? "left" : "right",")");
        nbRollKey  = 0;
        nbRollSeen = false;
        }
      else if(side!=nbRollKey) {
        nbRollKey  = side;   // a new press: the roll starts
        nbRollSeen = false;
        Tempest::Log::i("[hero] acro: key pressed (",side<0 ? "left" : "right",")");
        }
      else if(pl.nbInSideStep())
        nbRollSeen = true;
      else if(nbRollSeen) {
        ani = Npc::Anim::Idle;   // the roll of this press is over and the key is still held: no second one
        if(!nbRollBlockLogged) {
          nbRollBlockLogged = true;
          Tempest::Log::i("[hero] acro: the key is still held, the next roll is held back");
          }
        }
      if(side==0 || side!=nbRollKey || !nbRollSeen)
        nbRollBlockLogged = false;
      }

    if(ani!=Npc::Anim::NoAnim)
      pl.setAnim(ani);
    diagonalOk = ani==Npc::Anim::Move && !lockFace && !pl.isAttackAnim();
    }

  setAnimRotate(pl, rot, ani==Npc::Anim::Idle ? rotation : 0, movement.turnRightLeft.any(), dt);
  // NB fix 194: with the partial focus a side step does not turn the hero to his target - only the action key (a spell, a
  // blow) does; the focus itself stays
  const bool sideTurn = (ani==Npc::Anim::MoveL || ani==Npc::Anim::MoveR) && !partialFocus.load();
  if(actrl[ActGeneric] || sideTurn || pl.isFinishingMove()) {
    processAutoRotate(pl,rot,dt);
    }

  if(ani==Npc::Anim::Move && (rotation!=0 || rotY!=0)) {
    assignRunAngle(pl,rot,dt);
    } else {
    assignRunAngle(pl,pl.rotation(),dt);
    }
  pl.setDirection(rot);
  }

void PlayerControl::implMoveMobsi(Npc& pl, uint64_t /*dt*/) {
  // animation handled in MOBSI
  auto inter = pl.interactive();

  if(ctrl[KeyCodec::Back] && !inter->isLadder()) {
    pl.setInteraction(nullptr);
    return;
    }

  if(inter->needToLockpick(pl) && !inter->isCracked()) {
    return;
    }

  if(!inter->isLadder() && inter->isStaticState() && !inter->isDetachState(pl)) {
    auto stateId = inter->stateId();
    if(inter->canQuitAtState(pl,stateId))
      pl.setInteraction(nullptr,false);
    }

  if(inter->isLadder()) {
    if(ctrl[KeyCodec::ActionGeneric]) {
      inter->onKeyInput(KeyCodec::ActionGeneric);
      ctrl[KeyCodec::ActionGeneric] = false;
      }
    else if(ctrl[KeyCodec::Forward]) {
      inter->onKeyInput(KeyCodec::Forward);
      }
    else if(ctrl[KeyCodec::Back]) {
      inter->onKeyInput(KeyCodec::Back);
      }
    }
  }

void PlayerControl::processPickLock(Npc& pl, Interactive& inter, KeyCodec::Action k) {
  auto                   w             = Gothic::inst().world();
  auto&                  script        = w->script();
  const size_t           ItKE_lockpick = script.lockPickId();

  char ch = '\0';
  if(k==KeyCodec::Left || k==KeyCodec::RotateL)
    ch = 'L';
  else if(k==KeyCodec::Right || k==KeyCodec::RotateR)
    ch = 'R';
  else if(k==KeyCodec::Back) {
    quitPicklock(pl);
    return;
    }
  else
    return;

  auto cmp = inter.pickLockCode();
  // mods of Ikarus and LeGo (CoM): the talent and the bonus shorten the code that has to be entered
  cmp = cmp.substr(0,script.dmaPickLockLength(inter,cmp.size()));
  while(pickLockProgress<cmp.size()) {
    auto c = cmp[pickLockProgress];
    if(c=='l' || c=='L' || c=='r' || c=='R')
      break;
    ++pickLockProgress;
    }

  if(pickLockProgress<cmp.size() && std::toupper(cmp[pickLockProgress])!=ch) {
    pickLockProgress = 0;
    const int32_t dex = Gothic::inst().version().game==2 ? pl.attribute(ATR_DEXTERITY) : (100 - pl.talentValue(TALENT_PICKLOCK));
    if(dex<=int32_t(script.rand(100)))  {
      script.invokePickLock(pl,0,1);
      pl.delItem(ItKE_lockpick,1);
      if(pl.inventory().itemCount(ItKE_lockpick)==0) {
        quitPicklock(pl);
        return;
        }
      } else {
      script.invokePickLock(pl,0,0);
      }
    } else {
    pickLockProgress++;
    if(pickLockProgress>=cmp.size()) {
      script.invokePickLock(pl,1,1);
      inter.setAsCracked(true);
      pickLockProgress = 0;
      } else {
      script.invokePickLock(pl,1,0);
      }
    }
  }

void PlayerControl::processLadder(Npc& pl, Interactive& inter, KeyCodec::Action key) {
  if(key!=KeyCodec::ActionGeneric && key!=KeyCodec::Forward && key!=KeyCodec::Back)
    return;

  ctrl[key] = true;
  inter.onKeyInput(key);
  }

void PlayerControl::quitPicklock(Npc& pl) {
  inv.close();
  pickLockProgress = 0;
  pl.setInteraction(nullptr);
  }

void PlayerControl::assignRunAngle(Npc& pl, float rotation, uint64_t dt) {
  float dtF    = (float(dt)/1000.f);
  auto  camera = Gothic::inst().camera();

  float dest = 0;
  if(camera!=nullptr && pl.walkMode()==WalkBit::WM_Run && pl.bodyState()==BS_RUN) {
    const float az   = camera->azimuth();
    const float maxV = 14.5f;
    dest = std::min(std::abs(az), maxV)*(az>=0 ? 1 : -1);
    }

  float a = std::min(dtF*5.f, 1.f);
  runAngleDest = runAngleDest*(1.f-a)+dest*a;
  }

void PlayerControl::setAnimRotate(Npc& pl, float rotation, int anim, bool force, uint64_t dt) {
  float dtF    = (float(dt)/1000.f);
  float angle  = pl.rotation();
  float dangle = (rotation-angle)/dtF;
  auto& wrld   = pl.world();

  if(std::fabs(dangle)<30.f && !force) // 30 deg per second threshold
    anim = 0;
  if(anim!=0 && pl.isAttackAnim())
    anim = 0;
  if(rotationAni==anim && anim!=0)
    force = true;
  if(!force && wrld.tickCount()<turnAniSmooth)
    return;
  turnAniSmooth = wrld.tickCount() + 100;
  rotationAni   = anim;
  pl.setAnimRotate(anim);
  }

void PlayerControl::processAutoRotate(Npc& pl, float& rot, uint64_t dt) {
  if(auto other = pl.target()) {
    if(pl.weaponState()==WeaponState::NoWeapon || pl.isFinishingMove()){
      pl.setTarget(nullptr);
      }
    else if(!pl.isAttack()) {
      auto  dp   = other->centerPosition() - pl.centerPosition();
      auto  gl   = pl.guild();
      float step = float(pl.world().script().guildVal().turn_speed[gl]);
      if(actrl[ActGeneric])
        step*=2.f;
      pl.rotateTo(dp.x,dp.z,step,AnimationSolver::TurnType::Std,dt);
      rot = pl.rotation();
      }
    }
  }

/// Turns the hero to the held target, as fast as the turn of the hero with the action key held (or faster for a slow one)
void PlayerControl::processLockRotate(Npc& pl, float& rot, uint64_t dt) {
  if(lockedNpc==nullptr)
    return;
  auto  dp   = lockedNpc->centerPosition() - pl.centerPosition();
  auto  gl   = pl.guild();
  float step = float(pl.world().script().guildVal().turn_speed[gl])*2.f;
  step = std::max(step,LockTurnSpeed);
  pl.rotateTo(dp.x,dp.z,step,AnimationSolver::TurnType::Std,dt);
  rot = pl.rotation();
  }

bool PlayerControl::validateLock() {
  auto w  = Gothic::inst().world();
  auto pl = w!=nullptr ? w->player() : nullptr;
  if(pl==nullptr || lockedNpc==nullptr)
    return false;
  if(pl->isDown() || pl->interactive()!=nullptr || pl->weaponState()==WeaponState::NoWeapon)
    return false;

  // the pointer may outlive the character, the world knows which of them are still there
  const Focus checked = w->validateFocus(Focus(*lockedNpc));
  if(checked.npc!=lockedNpc)
    return false;
  if(lockedNpc->isDown())
    return false;
  return pl->qDistTo(*lockedNpc)<=LockRange*LockRange;
  }

/// The held target is still in the world, but it is dead or unconscious
bool PlayerControl::lockedTargetDown(Npc* prev) {
  auto w = Gothic::inst().world();
  if(w==nullptr || prev==nullptr)
    return false;
  const Focus checked = w->validateFocus(Focus(*prev));
  return checked.npc==prev && prev->isDown();
  }

/// Takes the nearest living enemy in range (not behind a wall) after the held target is gone
bool PlayerControl::reacquireLock() {
  auto w  = Gothic::inst().world();
  auto pl = w!=nullptr ? w->player() : nullptr;
  if(w==nullptr || pl==nullptr)
    return false;
  if(pl->isDown() || pl->interactive()!=nullptr || pl->weaponState()==WeaponState::NoWeapon)
    return false;

  Npc*  best     = nullptr;
  float bestDist = LockRange*LockRange;
  for(uint32_t i=0; i<w->npcCount(); ++i) {
    Npc* npc = w->npcById(i);
    if(npc==nullptr || npc==pl || npc->isPlayer() || npc->isDown())
      continue;
    if(!pl->isEnemy(*npc))
      continue;
    const float d = pl->qDistTo(*npc);
    if(d>bestDist)
      continue;
    if(w->physic()->ray(pl->collosionCenter(),npc->collosionCenter()).hasCol)
      continue;
    best     = npc;
    bestDist = d;
    }
  if(best==nullptr)
    return false;
  lockedNpc = best;
  setTarget(best);
  return true;
  }

void PlayerControl::unlockTarget(Npc& pl) {
  lockedNpc    = nullptr;
  currentFocus = Focus();
  pl.setTarget(nullptr);
  }

void PlayerControl::autoLock() {
  if(lockedNpc!=nullptr)
    return;
  cycleTarget(true);
  }

void PlayerControl::cycleTarget(bool fightOnly) {
  auto w  = Gothic::inst().world();
  auto c  = Gothic::inst().camera();
  auto pl = w!=nullptr ? w->player() : nullptr;
  if(w==nullptr || c==nullptr || pl==nullptr || pl->isDown())
    return;
  if(pl->weaponState()==WeaponState::NoWeapon) {
    if(lockedNpc!=nullptr)
      unlockTarget(*pl);
    return;
    }
  if(lockedNpc!=nullptr && !validateLock())
    lockedNpc = nullptr;

  struct Candidate {
    Npc*  npc;
    float x;
    float score;
    bool  hostile;
    };
  std::vector<Candidate> list;

  auto vp = c->viewProj();
  for(uint32_t i=0; i<w->npcCount(); ++i) {
    Npc* npc = w->npcById(i);
    if(npc==nullptr || npc==pl || npc->isPlayer() || npc->isDown())
      continue;
    const float dist = std::sqrt(pl->qDistTo(*npc));
    if(dist>LockRange)
      continue;

    auto p = npc->centerPosition();
    vp.project(p);
    if(std::abs(p.x)>1.f || std::abs(p.y)>1.f || p.z<0.f)
      continue;
    // a new target must not be behind a wall, the current one is kept
    if(npc!=lockedNpc && w->physic()->ray(pl->collosionCenter(),npc->collosionCenter()).hasCol)
      continue;

    Candidate cand;
    cand.npc     = npc;
    cand.x       = p.x;
    cand.score   = std::abs(p.x) + 0.5f*std::abs(p.y) + 0.3f*dist/LockRange;
    // An enemy by the attitude, or a character that attacks the hero now: the opponent of a duel (the arena) is not an enemy by the attitude,
    // the script of the dialog only sends him to attack (Npc_SetTarget, AI_StartState ZS_Attack).
    cand.hostile = pl->isEnemy(*npc) || (npc->isAttack() && npc->target()==pl);
    list.push_back(cand);
    }
  if(fightOnly) {
    // the lock that is taken by itself is for a fight: a peaceful character is never locked
    list.erase(std::remove_if(list.begin(),list.end(),[](const Candidate& c) { return !c.hostile; }),list.end());
    }
  if(list.empty()) {
    // nobody to take: the button lets the held target go
    if(lockedNpc!=nullptr)
      unlockTarget(*pl);
    return;
    }

  // enemies first: the others only when there is nobody to fight
  const bool anyHostile = std::any_of(list.begin(),list.end(),[](const Candidate& c) { return c.hostile; });
  if(anyHostile)
    list.erase(std::remove_if(list.begin(),list.end(),[](const Candidate& c) { return !c.hostile; }),list.end());
  std::sort(list.begin(),list.end(),[](const Candidate& a, const Candidate& b) { return a.x<b.x; });

  Npc* next = nullptr;
  if(lockedNpc!=nullptr) {
    // the next one to the right; after the last one (or when the held target is out of the view) the lock is
    // released, so the button can turn the lock off. The next press takes the nearest to the center again.
    for(size_t i=0; i<list.size(); ++i) {
      if(list[i].npc==lockedNpc) {
        if(i+1<list.size())
          next = list[i+1].npc;
        break;
        }
      }
    if(next==nullptr) {
      unlockTarget(*pl);
      return;
      }
    }
  if(next==nullptr) {
    auto best = std::min_element(list.begin(),list.end(),[](const Candidate& a, const Candidate& b) {
      return a.score<b.score;
      });
    next = best->npc;
    }

  lockedNpc    = next;
  currentFocus = Focus(*next);
  setTarget(next);
  }
