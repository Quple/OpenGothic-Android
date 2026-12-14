#pragma once

#include "abstracttrigger.h"

class World;

class TouchDamage : public AbstractTrigger {
  public:
    TouchDamage(Vob* parent, World &world, const zenkit::VTouchDamage& data, Flags flags);

    /// the damage of a touch and the number of its types (the checks of the mods console: debug.triggers)
    float damageAmount() const { return damage; }
    int   damageTypes()  const { return int(barrier)+int(blunt)+int(edge)+int(fire)+int(fly)+int(magic)+int(point)+int(fall); }
    /// "class collision scale sx,sy,sz": the class of the archive (zC or oC), damageCollType, damageVolDownScale, the box
    std::string describe() const;

  private:
    void onTrigger(const TriggerEvent &evt) override;
    void onIntersect(Npc& n) override;
    void tick(uint64_t dt) override;
    void moveEvent() override;
    void takeDamage(Npc& npc, int32_t val, int32_t prot);

    uint64_t repeatTimeout = 0;
    uint64_t movedAt       = 0;
    bool     onMover       = false;
    bool     barrier = false;
    bool     blunt = false;
    bool     edge = false;
    bool     fire = false;
    bool     fly = false;
    bool     magic = false;
    bool     point = false;
    bool     fall = false;
    float    damage = 0;
    float    repeatDelaySec = 0;
    bool     engineBase     = false;
    int      collision      = 0;
    float    volumeScale    = 1;
    Tempest::Vec3 boxSize;
  };
