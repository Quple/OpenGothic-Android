#pragma once

#include "world/focus.h"
#include "utils/keycodec.h"
#include "constants.h"

#include <array>
#include <atomic>

class DialogMenu;
class InventoryMenu;
class DbgPainter;
class World;
class Interactive;
class Npc;
class Item;
class Camera;
class Gothic;

class PlayerControl final {
  public:
    PlayerControl(DialogMenu& dlg, InventoryMenu& inv);
    ~PlayerControl();

    /// NB fix 94: the quick attack of the touch screen sends the keys of the PC (Ctrl held, A/D held, W tapped): while it
    /// runs, the keys are read as in the controls of Gothic 1 - with the attack key held, A/D is the blow to the side and W
    /// the blow forward (the touch screen has the controls of Gothic 2 otherwise, where only the attack key strikes)
    static inline std::atomic<bool> quickCombo{false};
    static inline std::atomic<bool> partialFocus{false};   // NB fix 194: the setting "Partial focus"
    static inline std::atomic<bool> freeAim{true};         // NB fix 322: the setting "Free aiming"
    static inline std::atomic<bool> freeAimNow{false};     // NB fix 322: the free aiming works now (a bow, a crossbow or a spell in the hands)
    void  quickAttack();   // NB fix 96: QUICK of the touch screen
    void  nbQuickTimesSane(uint64_t now);   // NB fix 300
    bool  nbReleaseStuckMove(bool forward, bool back);   // NB fix 133
    std::string nbInputDebug() const;                     // NB fix 134
    uint64_t       pendingReset = 0;   // NB fix 95: W of the quick attack - the reset of the position after the blow
    bool           aimOverlay    = false;   // NB fix 337: the arms of the aiming play over the walk
    bool           aimSneak      = false;   // NB fix 336: the sneak mode is on only for the walk with the aim
    uint64_t       aimWalkAt     = 0;   // NB fix 335: the tick when the hero last walked while aiming (the release of the aim shoots from the walk)
    // NB fix 96: the quick attack of New Balance as on the PC (Ctrl + A/D held, W clicked): blows to the side one after
    // another, each one cut off right after its hit (the reset of W)
    uint64_t       quickUntil = 0;
    // NB fix 98: QUICK - the number of the blows, their time limit and the speed of the animations
    static constexpr int      QuickHits  = 1;
    static constexpr uint64_t QuickTime  = 2000;   // ms
    static constexpr float    QuickSpeed = 2.3f;
    static constexpr float    QuickSpellSpeed = 1.3f;   // NB fix 103: the magic - slower than the blows
    int            quickCount = 0;
    uint64_t       quickSwingAt = 0;   // the next blow of QUICK may start (one blow, not one in every frame)
    // NB fix 114: QUICK with a melee weapon - one tap, one blow; a tap during a blow waits for its hit, cuts the rest
    // off (the reset) and starts the next blow
    int            quickPending = 0;   // the taps not done yet (at most 1)
    bool           quickActive  = false;  // a blow of QUICK is playing (faster)
    // NB fix 115: the speed of QUICK by the fighting style of New Balance. The animations of the styles have their own
    // tempo: the sabre (HUMANS_1HDEXST*) is fast by itself, the rapier (HUMANS_RAPIER_ST*) slow; the orcish weapons and
    // the other styles keep QuickSpeed
    static constexpr float    QuickSpeedSaber  = 1.0f;    // NB fix 329: was 1.15
    static constexpr float    QuickSpeedRapier = 1.3f;              // NB fix 266 (was 3.45)
    // NB fix 267: the halberd shares the overlay (HUMANS_AXEST2 / Humans_SPST*) with the orcish weapon and the spear, so it is
    // told by the script flag AIV_HALLBERD (set by EQUIP_2H_*_HALLEBERDE, cleared by RX_UnequipWeapon)
    static constexpr float    QuickSpeedHalberd = 1.3f;
    // NB fix 329: every other melee weapon (one-handed, two-handed, spears, club) 1.0 (was QuickSpeed 2.3, then 1.3, 0.65)
    static constexpr float    QuickSpeedMelee = 1.0f;    // 1.3 too fast, 0.65 too slow (1.12)
    static constexpr float    QuickSpeedSpear = 0.6f;    // 0.65 too fast, 0.5 a bit slow, 0.6 chosen (1.12)
    static constexpr float    QuickSpeedOrc   = QuickSpeed;   // NB fix 329: the orcish weapons keep 2.3
    float          quickSpeedNow = QuickSpeed;
    static float   quickMeleeSpeed(const Npc& pl);
    static bool    isSpear(const Npc& pl);   // NB fix 329: QUICK is off with a spear (its animation is too fast, the hero looks slow)

    void  onKeyPressed (KeyCodec::Action a, Tempest::Event::KeyType key, KeyCodec::Mapping mapping);
    void  onKeyReleased(KeyCodec::Action a, KeyCodec::Mapping mapping);
    bool  isPressed(KeyCodec::Action a) const;
    void  onRotateMouse(float dAngleX, float dAngleY);
    /// The left stick of a gamepad: the angle of a diagonal walk (degrees) and the push to the side (-1..1, a side step while the target is locked)
    void  setPadMove(float yaw, float side) { padYaw = yaw; padSide = side; }

    void  drawVobRay(DbgPainter& p) const;

    void  changeZoom(int delta);
    void  tickFocus();
    void  clearFocus();
    /// The lock button: the next target to the right, after the last one the lock is released. fightOnly: only a character that fights the hero is taken (the lock that is taken by itself).
    void  cycleTarget(bool fightOnly=false);
    /// A weapon has just been drawn: locks the opponent nearest to the center of the view (an enemy, or a character that attacks the hero: the opponent of a duel),
    /// nobody is locked when there is none (no peaceful character)
    void  autoLock();
    void  unlockTarget(Npc& pl);
    bool  hasLock() const { return lockedNpc!=nullptr; }
    void  releaseLock() { lockedNpc = nullptr; }

    bool  interact(Interactive& it);
    bool  interact(Npc&         other);
    bool  interact(Item&        item);

    void  clearInput();

    void  setTarget(Npc* other);
    void  actionFocus(Npc& other);
    void  emptyFocus();

    Focus focus() const;
    bool  hasActionFocus() const;

    bool  tickMove(uint64_t dt);
    bool  tickCameraMove(uint64_t dt);

  private:
    enum WeaponAction : uint8_t {
      WeaponClose,
      WeaponMele,
      WeaponBow,
      Weapon3,
      Weapon4,
      Weapon5,
      Weapon6,
      Weapon7,
      Weapon8,
      Weapon9,
      Weapon10,

      Last,
      };

    enum FocusAction : uint8_t {
      ActForward=0,
      ActBack   =1,
      ActLeft   =2,
      ActRight  =3,
      ActGeneric=4,
      ActMove   =5,
      ActKill   =6,
      };

    using Action=KeyCodec::Action;

    struct AxisStatus { 
        /// Main direction (e.g. W or Up arrow)
        std::array<bool, KeyCodec::NumMappings> main;
        
        /// Reverse direction (e.g. S or Down arrow)
        std::array<bool, KeyCodec::NumMappings> reverse;

        /// Current axis value (scale from -1 to 1)
        auto value() const -> float {
          return
              (this->anyMain() ? 1.f : 0.f)
            + (this->anyReverse() ? -1.f : 0.f);
          }

        /// True if only one of directions is active
        /// (e.g. false if none or both directions are active).
        auto any() const -> bool {
          return this->value() != 0;
          }

        void reset() {
          this->main.fill(false);
          this->reverse.fill(false);
          }
        void releaseMain()    { this->main.fill(false); }      // NB fix 133
        void releaseReverse() { this->reverse.fill(false); }

      private:
        /// Is any key pressed that activates the main direction
        /// (e.g. W or Up Arrow in Forward-Backward axis)
        auto anyMain() const -> bool {
          for(auto elem : main) {
            if(elem) return true;
            }
          return false;
          }
        
        /// Is any key pressed that activates the reverse direction
        /// (e.g. S or Down arrow in Forward-Backward axis)
        auto anyReverse() const -> bool {
          for(auto elem : reverse) {
            if(elem) return true;
            }
          return false;
          }
      };

    struct MovementStatus {
      AxisStatus forwardBackward;  
      AxisStatus strafeRightLeft;
      AxisStatus turnRightLeft;

      /// Resets all axes to their default state.
      void reset() {
        this->forwardBackward.reset();
        this->strafeRightLeft.reset();
        this->turnRightLeft.reset();
        }
      } movement;
    
    bool           ctrl[Action::Last]={};
    bool           wctrl[WeaponAction::Last]={};
    bool           actrl[7]={};

    WeaponAction   wctrlLast = WeaponAction::WeaponMele; //!< Reminder for weapon toggle.

    bool           cacheFocus=false;
    Focus          currentFocus;
    Npc*           lockedNpc = nullptr;   //!< the target held by the lock button
    float          rotMouse=0;
    float          rotMouseY=0;
    bool           casting = false;
    size_t         pickLockProgress = 0;

    float          runAngleDest   = 0.f;
    float          padYaw         = 0.f;
    float          padSide        = 0.f;
    bool           diagonalOk     = false;   //!< the walk of this tick may go off the direction of the hero
    int            nbRollKey      = 0;       //!< NB fix 305: the side key of the roll that is held (-1 left, 1 right, 0 none)
    bool           nbRollBlockLogged = false;
    bool           nbRollSeen     = false;   //!< NB fix 305: the roll of this press has been seen playing
    uint64_t       turnAniSmooth  = 0;
    int            rotationAni    = 0;
    bool           g2Ctrl         = false;

    DialogMenu&    dlg;
    InventoryMenu& inv;

    void           setupSettings();
    bool           canInteract() const;
    bool           validateLock();
    bool           lockedTargetDown(Npc* prev);
    bool           reacquireLock();
    void           marvinF8(uint64_t dt);
    void           marvinK(uint64_t dt);
    void           marvinO();
    void           toggleWalkMode();
    void           toggleSneakMode();
    void           moveFocus(FocusAction act);
    Focus          findFocus(const Focus* prev) const;

    void           clrDraw();
    void           implMove(uint64_t dt);
    void           implMoveMobsi(Npc& pl, uint64_t dt);
    void           processPickLock(Npc& pl, Interactive& inter, KeyCodec::Action key);
    void           processLadder(Npc& pl, Interactive& inter, KeyCodec::Action key);
    void           quitPicklock(Npc& pl);
    void           setPos(std::array<float,3> a, uint64_t dt, float speed);
    void           assignRunAngle(Npc& pl, float rotation, uint64_t dt);
    void           setAnimRotate (Npc& pl, float rotation, int anim, bool force, uint64_t dt);
    void           processAutoRotate(Npc& pl, float& rot, uint64_t dt);
    void           processLockRotate(Npc& pl, float& rot, uint64_t dt);


    //////////////////////////////////
    // Helper functions for movement
    //////////////////////////////////

    auto wantsToMoveForward() const -> bool {
      return movement.forwardBackward.value() > 0.f;
      }
    auto wantsToMoveBackward() const -> bool {
      return movement.forwardBackward.value() < 0.f;
      }

    auto wantsToStrafeRight() const -> bool {
      return movement.strafeRightLeft.value() > 0.f;
      }
    auto wantsToStrafeLeft() const -> bool {
      return movement.strafeRightLeft.value() < 0.f;
      }

    auto wantsToTurnRight() const -> bool {
      return movement.turnRightLeft.value() > 0.f;
      }
    auto wantsToTurnLeft() const -> bool {
      return movement.turnRightLeft.value() < 0.f;
      }

    /// @brief Analyses the input action mapping and updates the movement status accordingly.
    ///        Meant to be used when key is pressed or released.
    /// @param actionMapping - the pressed/released action
    /// @param pressed - true if the key was pressed, false if it was released
    auto handleMovementAction(KeyCodec::ActionMapping actionMapping, bool pressed) -> void;
  };
