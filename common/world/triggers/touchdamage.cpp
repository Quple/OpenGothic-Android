#include "touchdamage.h"

#include <Tempest/Log>

#include "world/objects/npc.h"
#include "world/world.h"
#include "game/gamescript.h"
#include "game/serialize.h"

TouchDamage::TouchDamage(Vob* parent, World &world, const zenkit::VTouchDamage& dmg, Flags flags)
  :AbstractTrigger(parent,world,dmg,flags) {
  barrier        = dmg.barrier;
  blunt          = dmg.blunt;
  edge           = dmg.edge;
  fire           = dmg.fire;
  fly            = dmg.fly;
  magic          = dmg.magic;
  point          = dmg.point;
  fall           = dmg.fall;
  damage         = dmg.damage;
  repeatDelaySec = dmg.repeat_delay_sec;
  // NB fix 338: diagnostics of the spike traps that do not hurt
  Tempest::Log::i("[touchdmg] '",dmg.vob_name,"' damage=",damage," repeat=",repeatDelaySec,"s types:",
                  barrier ? " barrier" : "",blunt ? " blunt" : "",edge ? " edge" : "",fire ? " fire" : "",fly ? " fly" : "",
                  magic ? " magic" : "",point ? " point" : "",fall ? " fall" : "",
                  " bbox ",dmg.bbox.min.x," ",dmg.bbox.min.y," ",dmg.bbox.min.z," .. ",dmg.bbox.max.x," ",dmg.bbox.max.y," ",dmg.bbox.max.z);
  }

void TouchDamage::onTrigger(const TriggerEvent&/*evt*/) {
  }

void TouchDamage::onIntersect(Npc& n) {
  if(n.isPlayer())
    Tempest::Log::i("[touchdmg] '",name(),"' hero touches, damage=",damage);
  AbstractTrigger::onIntersect(n);
  enableTicks();
  }

void TouchDamage::tick(uint64_t dt) {
  AbstractTrigger::tick(dt);

  if(world.tickCount()<=repeatTimeout)
    return;

  for(auto npc:intersections()) {
    bool mask[zenkit::DamageType::NUM] = {};
    mask[zenkit::DamageType::BARRIER] = barrier;
    mask[zenkit::DamageType::BLUNT]   = blunt;
    mask[zenkit::DamageType::EDGE]    = edge;
    mask[zenkit::DamageType::FIRE]    = fire;
    mask[zenkit::DamageType::FLY]     = fly;
    mask[zenkit::DamageType::MAGIC]   = magic;
    mask[zenkit::DamageType::POINT]   = point;
    mask[zenkit::DamageType::FALL]    = fall;

    auto& hnpc = npc->handle();
    // NB fix 339: the spikes and the falling ceilings (edge/blunt, hit every frame) kill at once whatever the armor - in the
    // original even the bosses of 50k hp died on them; only an immunity (protection < 0) saves
    if((edge || blunt) && repeatDelaySec<=0.f && !npc->isDead()) {
      const bool immune = (edge && hnpc.protection[zenkit::DamageType::EDGE]<0) || (blunt && hnpc.protection[zenkit::DamageType::BLUNT]<0);
      if(!immune) {
        if(npc->isPlayer())
          Tempest::Log::i("[touchdmg] '",name(),"' kills the hero");
        npc->changeAttribute(ATR_HITPOINTS,-npc->attribute(ATR_HITPOINTS),false);
        continue;
        }
      }
    for(size_t i=0; i<zenkit::DamageType::NUM; ++i) {
      if(!mask[i])
        continue;
      takeDamage(*npc,int32_t(damage),hnpc.protection[i]);
      }
    }

  repeatTimeout = world.tickCount() + uint64_t(repeatDelaySec*1000);

  if(intersections().empty())
    disableTicks();
  }

void TouchDamage::takeDamage(Npc& npc, int32_t val, int32_t prot) {
  if(prot<0) { // Filter immune
    if(npc.isPlayer())
      Tempest::Log::i("[touchdmg] '",name(),"' hero is immune (protection ",prot,")");
    return;
    }
  const int32_t hp0 = npc.attribute(ATR_HITPOINTS);
  // NB fix 339: as in the engine a touch is a hit with the least damage of the chapter (the armor of New Balance, protection 385,
  // made the spikes of 90 harmless)
  const int32_t minimal = npc.isPlayer() ? world.script().nbMinimalDamage() : 0;
  npc.changeAttribute(ATR_HITPOINTS,-std::max(std::max(val-prot,minimal),0),false);
  if(npc.isPlayer())
    Tempest::Log::i("[touchdmg] '",name(),"' hero: damage ",val," protection ",prot," hp ",hp0," -> ",npc.attribute(ATR_HITPOINTS));
  }
