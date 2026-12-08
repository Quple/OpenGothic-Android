#include "npc.h"
#include "utils/nbcalls.h"

#include "game/combatfx.h"

#include <Tempest/Matrix4x4>
#include <Tempest/Log>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <unordered_map>

#include "graphics/mesh/skeleton.h"
#include "graphics/visualfx.h"
#include "game/damagecalculator.h"
#include "game/globaleffects.h"
#include "game/serialize.h"
#include "game/gamescript.h"
#include "utils/string_frm.h"
#include "world/objects/interactive.h"
#include "world/objects/item.h"
#include "world/world.h"
#include "utils/versioninfo.h"
#include "utils/fileext.h"
#include "utils/dbgpainter.h"
#include "camera.h"
#include "gothic.h"
#include "resources.h"
#include "graphics/mesh/protomesh.h"
#include "graphics/mesh/submesh/animmesh.h"
#include "graphics/effect.h"
#include "world/objects/pfxemitter.h"
#include <unordered_set>

using namespace Tempest;

// NB fix 204: the blows that a character gave, took, and the stumbles it got from them - for [idle]
struct NbBlowStat { uint32_t given = 0, taken = 0, stumbles = 0; };
static std::unordered_map<const Npc*,NbBlowStat>& nbBlowStats() {
  static std::unordered_map<const Npc*,NbBlowStat> m;
  if(m.size()>4096)
    m.clear();
  return m;
  }


/// Returning NB: why a monster near the hero does not react (the state, the queue, the perceptions, the attitude).
/// "NB ai" in the log, when the state or the target of the character changes (NB fix 52). false, once the AI works.
static constexpr bool  NB_AI_TRACE      = true;
static constexpr float NB_AI_TRACE_DIST = 2500.f;

static bool nbAiTraceDue(const void* npc, uint64_t now) {
  static std::unordered_map<const void*,uint64_t> next;
  if(next.size()>4096)
    next.clear();
  auto& t = next[npc];
  if(now<t)
    return false;
  t = now+3000;
  return true;
  }

static bool nbAiTraceChanged(const void* npc, std::string key) {
  static std::unordered_map<const void*,std::string> last;
  if(last.size()>4096)
    last.clear();
  auto& l = last[npc];
  if(l==key)
    return false;
  l = std::move(key);
  return true;
  }

/// NB fix 54: an animation of AI_PlayAni that the model has but cannot start now (e.g. T_WARN of a goblin that holds its
/// club - the goblins are in the fight mode from Npc_SetToFightMode) was put back to the queue without end: the queue
/// never got empty and the monster stood still (AI_Attack waits for an empty queue). It is tried 1.5 s, then dropped.
static bool nbAniRetry(const void* npc, const std::string& ani, uint64_t now) {
  static std::unordered_map<const void*,std::pair<std::string,uint64_t>> since;
  if(since.size()>4096)
    since.clear();
  auto it = since.find(npc);
  if(it==since.end() || it->second.first!=ani) {
    since[npc] = {ani,now};
    return true;
    }
  if(now<it->second.second+1500)
    return true;
  since.erase(it);
  return false;
  }

/// NB fix 33: the hits a character got since its last jump back
static std::unordered_map<const void*,int>& nbHitsSinceJump() {
  static std::unordered_map<const void*,int> m;
  if(m.size()>4096)
    m.clear();
  return m;
  }

/// how long AI_WaitTillEnd waits for a character before the scene goes on (ms)
static constexpr uint64_t WAIT_TILL_END_MAX = 30000;

/// a character that walks to a way point and does not move for that long is carried there (the scenes of the mods; ms)
static constexpr uint64_t GO_STUCK_MAX = 12000;
static constexpr uint64_t ANIM_RETRY_MAX = 8000;

static std::string_view humansTorchOverlay = "_TORCH.MDS";

std::string_view Npc::Routine::wayPointName() const {
  return point!=nullptr ? point->name : fallbackName;
  }


void Npc::GoTo::save(Serialize& fout) const {
  fout.write(npc, uint8_t(flag), wp, pos);
  }

void Npc::GoTo::load(Serialize& fin) {
  fin.read(npc, reinterpret_cast<uint8_t&>(flag), wp, pos);
  //NOTE: no real need to version check
  //if(fin.version()<53) {
    if(flag==GoToHint::GT_Enemy || flag==GoToHint::GT_EnemyG)
      clear(); // not persistent flags, and should be cleared by FAI
  //  }
  }

Vec3 Npc::GoTo::target() const {
  if(npc!=nullptr)
    return npc->centerPosition();
  if(wp!=nullptr)
    return wp->position();
  return pos;
  }

bool Npc::GoTo::isClose(const Npc& self, float dist) const {
  if(flag==GT_Enemy)
    return self.fghAlgo.isInWRange(self, *npc, self.owner.script()); //need to be consistent with implAttack
  if(npc!=nullptr)
    return MoveAlgo::isClose(self, *npc, dist);
  if(wp!=nullptr)
    return MoveAlgo::isClose(self, *wp, dist);
  return MoveAlgo::isClose(self, pos, dist);
  }

bool Npc::GoTo::empty() const {
  return flag==Npc::GT_No;
  }

void Npc::GoTo::clear() {
  npc  = nullptr;
  wp   = nullptr;
  flag = Npc::GT_No;
  }

void Npc::GoTo::set(Npc* to, Npc::GoToHint hnt) {
  npc  = to;
  wp   = nullptr;
  flag = hnt;
  }

void Npc::GoTo::set(const WayPoint* to, GoToHint hnt) {
  npc  = nullptr;
  wp   = to;
  flag = hnt;
  }

void Npc::GoTo::set(const Item* to) {
  pos  = to->position();
  flag = Npc::GT_Item;
  }

void Npc::GoTo::set(const Vec3& to) {
  pos  = to;
  flag = GT_Point;
  }

void Npc::GoTo::setFlee() {
  flag = GT_Flee;
  }


struct Npc::TransformBack {
  TransformBack(Npc& self) {
    hnpc        = std::make_shared<zenkit::INpc>(*self.hnpc);
    invent      = std::move(self.invent);
    self.invent = Inventory(); // cleanup

    std::memcpy(talentsSk,self.talentsSk,sizeof(talentsSk));
    std::memcpy(talentsVl,self.talentsVl,sizeof(talentsVl));

    body     = std::move(self.body);
    head     = std::move(self.head);
    vHead    = self.vHead;
    vTeeth   = self.vTeeth;
    vColor   = self.vColor;
    bdColor  = self.bdColor;

    skeleton = self.visual.visualSkeleton();
    }

  TransformBack(Npc& owner, zenkit::DaedalusVm& vm, Serialize& fin) {
    hnpc           = std::make_shared<zenkit::INpc>();
    hnpc->user_ptr = nullptr;
    fin.readNpc(vm, hnpc);
    invent.load(fin,owner);
    fin.read(talentsSk,talentsVl);
    fin.read(body,head,vHead,vTeeth,vColor,bdColor);

    std::string sk;
    fin.read(sk);
    skeleton = Resources::loadSkeleton(sk);
    }

  void undo(Npc& self) {
    int32_t aivar[zenkit::INpc::aivar_count]={};

    auto exp      = self.hnpc->exp;
    auto exp_next = self.hnpc->exp_next;
    auto lp       = self.hnpc->lp;
    auto level    = self.hnpc->level;
    std::memcpy(aivar,self.hnpc->aivar,sizeof(aivar));

    *self.hnpc          = *hnpc;

    self.hnpc->user_ptr = &self;
    self.hnpc->exp      = exp;
    self.hnpc->exp_next = exp_next;
    self.hnpc->lp       = lp;
    self.hnpc->level    = level;
    std::memcpy(self.hnpc->aivar,aivar,sizeof(aivar));

    self.invent = std::move(invent);
    std::memcpy(self.talentsSk,talentsSk,sizeof(talentsSk));
    std::memcpy(self.talentsVl,talentsVl,sizeof(talentsVl));

    self.body    = std::move(body);
    self.head    = std::move(head);
    self.vHead   = vHead;
    self.vTeeth  = vTeeth;
    self.vColor  = vColor;
    self.bdColor = bdColor;
    }

  void save(Serialize& fout) {
    fout.write(*hnpc);
    invent.save(fout);
    fout.write(talentsSk,talentsVl);
    fout.write(body,head,vHead,vTeeth,vColor,bdColor);
    fout.write(skeleton!=nullptr ? skeleton->name() : "");
    }

  std::shared_ptr<zenkit::INpc>   hnpc={};
  Inventory                       invent;
  int32_t                         talentsSk[TALENT_MAX_G2]={};
  int32_t                         talentsVl[TALENT_MAX_G2]={};

  std::string                     body,head;
  int32_t                         vHead=0, vTeeth=0, vColor=0;
  int32_t                         bdColor=0;

  const Skeleton*                 skeleton = nullptr;
  };


Npc::Npc(World &owner, size_t instance, std::string_view waypoint, NpcProcessPolicy aiPolicy)
  :owner(owner),aiPolicy(aiPolicy),mvAlgo(*this) {
  outputPipe     = owner.script().openAiOuput();
  npcUid         = owner.nextNpcUid();

  hnpc           = std::make_shared<zenkit::INpc>();
  hnpc->user_ptr = this;
  hnpc->id       = int32_t(instance & 0x7FFFFFFF);
  hnpc->wp       = std::string(waypoint);

  if(instance==size_t(-1))
    return;

  owner.script().initializeInstanceNpc(hnpc, instance);

  // vanilla behavior: equip best weapon and set non-zero damage type
  if(!isPlayer())
    invent.autoEquipWeapons(*this);
  if(hnpc->damage_type==0)
    hnpc->damage_type = 2;
  setTrueGuild(hnpc->guild); // https://worldofplayers.ru/threads/12446/post-878087
  setPerceptionTime(5000);   // https://github.com/Try/OpenGothic/pull/720#issuecomment-2602908614
  }

Npc::~Npc(){
  if(currentInteract)
    currentInteract->detach(*this,true);
  if(hnpc!=nullptr && hnpc->user_ptr==this)
    hnpc->user_ptr = nullptr;
  }

int32_t Npc::newBalanceGetNpcVar(int32_t index) const {
  if(index<0) {
    Log::e("RX_GETNPCVAR: negative index ",index);
    return 0;
    }
  auto it = newBalanceNpcVars.find(index);
  return it==newBalanceNpcVars.end() ? 0 : it->second;
  }

void Npc::newBalanceSetNpcVar(int32_t index, int32_t value) {
  if(index<0) {
    Log::e("RX_SETNPCVAR: negative index ",index);
    return;
    }
  if(value==0)
    newBalanceNpcVars.erase(index);
  else
    newBalanceNpcVars[index] = value;
  }

void Npc::save(Serialize &fout, size_t id, std::string_view directory) {
  fout.setEntry("worlds/",fout.worldName(),directory,id,"/data");
  fout.write(*hnpc);
  fout.write(body,head,vHead,vTeeth,bdColor,vColor,bdFatness);
  fout.write(x,y,z,angle,sz);
  fout.write(wlkMode,trGuild,talentsSk,talentsVl,refuseTalkMilis);
  fout.write(permAttitude,tmpAttitude);
  fout.write(perceptionTime,perceptionNextTime);
  for(auto& i:perception)
    fout.write(i.func);

  // extra state
  fout.write(lastHitType,lastHitSpell);
  if(currentSpellCast<uint32_t(-1))
    fout.write(uint32_t(currentSpellCast)); else
    fout.write(uint32_t(-1));
  fout.write(uint8_t(castLevel),castNextTime,manaInvested,aiExpectedInvest);
  fout.write(spellInfo);

  saveTrState(fout);
  saveAiState(fout);

  fout.write(currentInteract,currentOther,currentVictim);
  fout.write(currentLookAt,currentLookAtNpc,currentTarget,nearestEnemy);

  go2.save(fout);
  fout.write(currentFp,currentFpLock);
  wayPath.save(fout);

  mvAlgo.save(fout);
  fghAlgo.save(fout);
  fout.write(lastEventTime,angleY,runAng);
  fout.write(invTorch);
  fout.write(isUsingTorch());

  Vec3 phyPos = physic.position();
  fout.write(phyPos);

  fout.setEntry("worlds/",fout.worldName(),directory,id,"/visual");
  visual.save(fout,*this);

  fout.setEntry("worlds/",fout.worldName(),directory,id,"/inventory");
  if(!invent.isEmpty() || id==size_t(-1))
    invent.save(fout);
  if(!newBalanceNpcVars.empty()) {
    fout.setEntry("worlds/",fout.worldName(),directory,id,"/new-balance-npc-vars");
    fout.write(uint8_t(1),uint32_t(newBalanceNpcVars.size()));
    for(const auto& [index,value]:newBalanceNpcVars)
      fout.write(index,value);
    }
  if(!walkStopChasmEnabled) {
    fout.setEntry("worlds/",fout.worldName(),directory,id,"/compat-movement");
    fout.write(uint8_t(1),walkStopChasmEnabled);
    }
  if(compatDiveLimit>=0) {
    fout.setEntry("worlds/",fout.worldName(),directory,id,"/compat-breath");
    fout.write(uint8_t(1),compatDiveLimit,compatDiveRemaining);
    }
  if(visual.pose().hasModelClock()) {
    fout.setEntry("worlds/",fout.worldName(),directory,id,"/compat-model-clock");
    fout.write(uint8_t(1));
    visual.pose().saveModelClock(fout);
    }
  if(!randomAni.empty()) {
    fout.setEntry("worlds/",fout.worldName(),directory,id,"/compat-random-ani");
    fout.write(uint8_t(1),uint32_t(randomAni.size()));
    for(auto& r:randomAni) {
      fout.write(r.base,r.freq,uint32_t(r.list.size()));
      for(auto& i:r.list)
        fout.write(i);
      }
    }
  if(auto* light = owner.script().findSymbol("SPL_LIGHT"); light!=nullptr && light->type()==zenkit::DaedalusDataType::INT) {
    const uint64_t remaining = visual.spellRemainingTime(light->get_int(),owner.tickCount());
    if(remaining>0) {
      fout.setEntry("worlds/",fout.worldName(),directory,id,"/compat-light-spell");
      fout.write(uint8_t(1),light->get_int(),remaining);
      }
    }
  }

void Npc::load(Serialize &fin, size_t id, std::string_view directory) {
  fin.setStage("npc");
  fin.requireEntry("worlds/",fin.worldName(),directory,id,"/data");

  hnpc = std::make_shared<zenkit::INpc>();
  hnpc->user_ptr        = this;
  fin.readNpc(owner.script().getVm(), hnpc);
  fin.read(body,head,vHead,vTeeth,bdColor,vColor,bdFatness);

  auto* sym = owner.script().findSymbol(hnpc->symbol_index());
  if (sym != nullptr)
    sym->set_instance(hnpc);

  fin.read(x,y,z,angle,sz);
  fin.read(wlkMode,trGuild,talentsSk,talentsVl,refuseTalkMilis);
  durtyTranform = TR_Pos|TR_Rot|TR_Scale;
  if(fin.version()<55)
    angle -= 90;

  fin.read(permAttitude,tmpAttitude);
  fin.read(perceptionTime,perceptionNextTime);
  for(auto& i:perception)
    fin.read(i.func);

  // extra state
  fin.read(lastHitType,lastHitSpell);
  {
  uint32_t currentSpellCastU32 = uint32_t(-1);
  fin.read(currentSpellCastU32);
  currentSpellCastU32 = fin.mapSymbol(currentSpellCastU32);   // NB fix 209: the class of the rune
  currentSpellCast = (currentSpellCastU32==uint32_t(-1) ? size_t(-1) : currentSpellCastU32);
  }
  fin.read(reinterpret_cast<uint8_t&>(castLevel),castNextTime);
  if(fin.version()>44)
    fin.read(manaInvested,aiExpectedInvest);
  fin.read(spellInfo);
  loadTrState(fin);
  loadAiState(fin);

  fin.read(currentInteract,currentOther,currentVictim);
  if(fin.version()>=42)
    fin.read(currentLookAt);
  fin.read(currentLookAtNpc,currentTarget,nearestEnemy);

  go2.load(fin);
  fin.read(currentFp,currentFpLock);
  wayPath.load(fin);

  mvAlgo.load(fin);
  fghAlgo.load(fin);
  fin.read(lastEventTime,angleY,runAng);

  bool isUsingTorch = false;
  if(fin.version()>36) {
    fin.read(invTorch);
    fin.read(isUsingTorch);
    }

  Vec3 phyPos = {};
  fin.read(phyPos);

  fin.requireEntry("worlds/",fin.worldName(),directory,id,"/visual");
  visual.load(fin,*this);
  physic.setPosition(phyPos);

  setVisualBody(vHead,vTeeth,vColor,bdColor,body,head);

  if(fin.setEntry("worlds/",fin.worldName(),directory,id,"/inventory"))
    invent.load(fin,*this);

  newBalanceNpcVars.clear();
  if(fin.setEntry("worlds/",fin.worldName(),directory,id,"/new-balance-npc-vars")) {
    uint8_t version = 0;
    uint32_t count = 0;
    fin.read(version,count);
    if(version!=1 || count>fin.remaining()/8)
      throw SaveGameError("Invalid New Balance NPC variables in savegame");
    for(uint32_t i=0; i<count; ++i) {
      int32_t index = 0, value = 0;
      fin.read(index,value);
      if(index<0 || !newBalanceNpcVars.emplace(index,value).second)
        throw SaveGameError("Invalid New Balance NPC variable index in savegame");
      }
    }

  walkStopChasmEnabled = true;
  if(fin.setEntry("worlds/",fin.worldName(),directory,id,"/compat-movement")) {
    uint8_t version = 0;
    fin.read(version);
    if(version==1)
      fin.read(walkStopChasmEnabled);
    }
  compatDiveLimit = -1;
  compatDiveRemaining = 0;
  if(fin.setEntry("worlds/",fin.worldName(),directory,id,"/compat-breath")) {
    uint8_t version = 0;
    fin.read(version);
    if(version==1)
      fin.read(compatDiveLimit,compatDiveRemaining);
    }

  randomAni.clear();
  if(fin.setEntry("worlds/",fin.worldName(),directory,id,"/compat-random-ani")) {
    uint8_t  version = 0;
    uint32_t count   = 0;
    fin.read(version);
    if(version==1) {
      fin.read(count);
      for(uint32_t i=0; i<count && i<64; ++i) {
        RandomAni r;
        uint32_t  n = 0;
        fin.read(r.base,r.freq,n);
        for(uint32_t j=0; j<n && j<256; ++j) {
          std::string name;
          fin.read(name);
          r.list.push_back(std::move(name));
          }
        randomAni.push_back(std::move(r));
        }
      }
    }

  // post-alignment
  if(fin.setEntry("worlds/",fin.worldName(),directory,id,"/compat-model-clock")) {
    uint8_t version = 0;
    fin.read(version);
    if(version==1)
      visual.pose().loadModelClock(fin);
    }
  if(fin.setEntry("worlds/",fin.worldName(),directory,id,"/compat-light-spell")) {
    uint8_t version = 0;
    fin.read(version);
    if(version==1) {
      int32_t spell = -1;
      uint64_t remaining = 0;
      fin.read(spell,remaining);
      auto* light = owner.script().findSymbol("SPL_LIGHT");
      if(light!=nullptr && light->type()==zenkit::DaedalusDataType::INT && light->get_int()==spell)
        visual.restoreLightSpell(owner,*this,spell,remaining);
      }
    }
  updateTransform();
  if(isUsingTorch)
    visual.setTorch(true,owner);
  if(isDead())
    physic.setEnable(false);
  }

void Npc::postValidate() {
  if(currentInteract!=nullptr && !currentInteract->isAttached(*this))
    currentInteract = nullptr;
  }

void Npc::saveAiState(Serialize& fout) const {
  fout.write(aniWaitTime,waitTime,faiWaitTime,outWaitTime);
  fout.write(uint8_t(aiPolicy));
  fout.write(aiState.funcIni,aiState.funcLoop,aiState.funcEnd,aiState.sTime,aiState.eTime,aiState.started,aiState.loopNextTime);
  fout.write(aiPrevState);

  aiQueue.save(fout);
  aiQueueOverlay.save(fout);

  fout.write(uint32_t(routines.size()));
  for(auto& i:routines) {
    fout.write(i.start,i.end,i.callback,i.point,i.fallbackName);
    }
  }

void Npc::loadAiState(Serialize& fin) {
  fin.read(aniWaitTime);
  fin.read(waitTime,faiWaitTime);
  fin.read(outWaitTime);
  fin.read(reinterpret_cast<uint8_t&>(aiPolicy));
  fin.read(aiState.funcIni,aiState.funcLoop,aiState.funcEnd,aiState.sTime,aiState.eTime,aiState.started,aiState.loopNextTime);
  fin.read(aiPrevState);

#ifndef NDEBUG
  if(auto s = owner.script().findSymbol(aiState.funcIni.ptr)) {
    aiState.hint = s->name().c_str();
    }
#endif

  aiQueue.load(fin);
  aiQueueOverlay.load(fin);

  uint32_t size=0;
  fin.read(size);
  routines.resize(size);
  for(auto& i:routines) {
    fin.read(i.start,i.end,i.callback,i.point);
    if(fin.version()>51)
      fin.read(i.fallbackName);
    }
  // NB fix 209: a state of the routine that is not in the scripts now (a save-game of older scripts): the routine is made
  // again by its function at the first tick
  if(fin.symbolMap()!=nullptr) {
    const size_t was = routines.size();
    routines.erase(std::remove_if(routines.begin(),routines.end(),[](const Routine& r){ return !r.callback.isValid(); }),
                   routines.end());
    nbRoutineLost = routines.size()!=was;
    }
  }

void Npc::saveTrState(Serialize& fout) const {
  if(transformSpl!=nullptr) {
    fout.write(true);
    transformSpl->save(fout);
    } else {
    fout.write(false);
    }
  }

void Npc::loadTrState(Serialize& fin) {
  bool hasTr = false;
  fin.read(hasTr);
  if(hasTr)
    transformSpl.reset(new TransformBack(*this, owner.script().getVm(), fin));
  }

bool Npc::setPosition(float ix, float iy, float iz) {
  if(x==ix && y==iy && z==iz)
    return false;
  x = ix;
  y = iy;
  z = iz;
  durtyTranform |= TR_Pos;
  physic.setPosition(Vec3{x,y,z});
  return true;
  }

bool Npc::setPosition(const Tempest::Vec3& pos) {
  return setPosition(pos.x,pos.y,pos.z);
  }

void Npc::setViewPosition(const Tempest::Vec3& pos) {
  x = pos.x;
  y = pos.y;
  z = pos.z;
  durtyTranform |= TR_Pos;
  }

int Npc::aiOutputOrderId() const {
  return aiQueue.aiOutputOrderId();
  }

bool Npc::performOutput(const AiQueue::AiAction &act) {
  if(act.target==nullptr) //FIXME: target is null after loading
    return true;
  const int order = act.target->aiOutputOrderId();
  if(order<act.i0)
    return false;
  if(aiOutputBarrier>owner.tickCount() && act.target==this && !isPlayer())
    return false;
  if(act.act==AI_Output && act.s0.empty())
    return true; // no text, no sound: only the place in the order of the lines (TRIA_Start of LeGo)
  if(aiPolicy>=NpcProcessPolicy::AiFar)
    return true; // don't waste CPU on far-away svm-talks
  //if(act.act!=AI_OutputSvmOverlay && bodyStateMasked()!=BS_STAND)
  //  return false;
  if(act.act==AI_Output           && outputPipe->output   (*this,act.s0)) {
    if(owner.script().hasDma())
      Log::d("[",owner.tickCount(),"] ",displayName().data(),": ",act.s0);
    return true;
    }
  auto svm = owner.script().messageFromSvm(act.s0,hnpc->voice);
  if(act.act==AI_OutputSvm        && outputPipe->outputSvm(*this,svm))
    return true;
  if(act.act==AI_OutputSvmOverlay && outputPipe->outputOv(*this,svm))
    return true;
  return false;
  }

void Npc::setDirection(const Tempest::Vec3& pos) {
  float a = angleDir(pos.x, pos.z);
  setDirection(a);
  }

void Npc::setDirection(float rotation) {
  durtyTranform |= TR_Rot;
  angle = rotation;
  physic.setRotation(angle);
  }

void Npc::setDirectionY(float rotation) {
  if(rotation>90)
    rotation = 90;
  if(rotation<-90)
    rotation = -90;
  rotation = std::fmod(rotation,360.f);
  if(!mvAlgo.isDive() && !(interactive()!=nullptr && interactive()->isLadder()))
    return;
  angleY = rotation;
  durtyTranform |= TR_Rot;
  }

void Npc::setRunAngle(float angle) {
  durtyTranform |= TR_Rot;
  runAng = angle;
  }

void Npc::setMoveYaw(float angle) {
  if(moveYawDeg==angle)
    return;
  durtyTranform |= TR_Rot;
  moveYawDeg = angle;
  }

float Npc::angleDir(float x, float z) {
  float a = 0;
  if(x!=0.f || z!=0.f)
    a = 180.f*std::atan2(z,x)/float(M_PI);
  return a;
  }

void Npc::leaveDeadPoint(std::string_view wpName) {
  if(isPlayer() || isDead() || wpName.empty() || wpName.compare(0,3,"TOT")==0 || !owner.script().hasDma())
    return;
  const auto& dead = owner.deadPoint();
  if((position()-dead.position()).length()>5000.f)
    return;
  auto* wp = owner.findPoint(wpName,false);
  if(wp==nullptr || (wp->position()-dead.position()).length()<5000.f)
    return;
  Log::d("[",displayName().data(),"] leaves the dead point for the routine at ",wpName);
  clearGoTo();
  attachToPoint(nullptr);
  setPosition(wp->groundPos);
  setDirection(wp->direction());
  attachToPoint(wp);
  updateTransform();
  }

/// The scripts mark a body that must stay in the world with an old coin: B_KillNpc (the dead pirates of the Addon, Angus and Hank in the
/// cave), the corpses of the paladins and of the dragon hunters. The coin is not a mission item, but it keeps the body.
static bool hasBodyMarker(World& world, const Inventory& inv) {
  const size_t coin = world.script().findSymbolIndex("ITMI_OLDCOIN");
  return coin!=size_t(-1) && inv.itemCount(coin)>0;
  }

bool Npc::resetPositionToTA() {
  const bool g2       = owner.version().game==2;
  const bool isDragon = (g2 && guild()==GIL_DRAGON);
  const bool isDead   = this->isDead();

  if(isDead && !invent.hasMissionItems() && !hasBodyMarker(owner,invent) && !isDragon)
    return false;

  invent.clearSlot(*this,"",currentInteract!=nullptr);
  if(!isPlayer())
    setInteraction(nullptr,true);

  // the player on a bed (Wld_SetTime of the sleep, in the dialog of the mob): the animation of the bed and the
  // queue of the dialog stay, otherwise he stands up at once and then plays the animation of leaving the bed
  if(isPlayer() && currentInteract!=nullptr)
    return true;

  // return monsters to their way-points
  // if(routines.empty() && !isPlayer())
  //   return currentTaPoint()!=nullptr;

  attachToPoint(nullptr);
  clearAiQueue();

  if(!isDead) {
    visual.stopAnim(*this,"");
    clearState(true);
    }

  if(isPlayer())
    return true;

  auto at = currentTaPoint();
  if(at==nullptr)
    return false;

  if(at->isLocked() && !isDead) {
    auto p = owner.findNextPoint(*at);
    if(p!=nullptr)
      at = p;
    }
  setPosition (at->position() );
  setDirection(at->direction());
  owner.script().fixNpcPosition(*this,0,100);

  if(!isDead) {
    attachToPoint(at);
    invent.autoEquipWeapons(*this);
    }

  owner.script().invokeRefreshAtInsert(*this);
  return true;
  }

void Npc::stopDlgAnim() {
  visual.stopDlgAnim(*this);
  }

void Npc::clearSpeed() {
  mvAlgo.clearSpeed();
  }

void Npc::nbSetGuideWait(size_t stateFn) {
  if(nbGuideWaitFn==stateFn)
    return;
  nbGuideWaitFn = stateFn;
  if(stateFn==size_t(-1))
    aiState.loopNextTime = owner.tickCount();   // the loop sends it on at once
  }

void Npc::nbSetNoCollision(bool n) {
  if(nbNoCol==n)
    return;
  nbNoCol = n;
  physic.setEnable(!n && !isDead());
  }

void Npc::setProcessPolicy(NpcProcessPolicy t) {
  if(aiPolicy==t)
    return;
  if(aiPolicy==NpcProcessPolicy::Player)
    runAng = 0;
  aiPolicy=t;
  }

void Npc::setWalkMode(WalkBit m) {
  //NOTE: other bits are situational, and should not be set directly
  wlkMode = m & (WalkBit::WM_Run | WalkBit::WM_Walk | WalkBit::WM_Sneak);
  }

WalkBit Npc::walkMode() const {
  auto wlk = wlkMode;
  if(mvAlgo.isDive())
    wlk = WalkBit::WM_Dive;
  else if(mvAlgo.isSwim())
    wlk = WalkBit::WM_Swim;
  else if(mvAlgo.isInWater())
    wlk = WalkBit::WM_Water;
  return wlk;
  }

bool Npc::isPlayer() const {
  return aiPolicy==NpcProcessPolicy::Player;
  }

bool Npc::startClimb(JumpStatus jump) {
  setPosition(physic.position());
  visual.setAnimRotate(*this,0);
  return mvAlgo.startClimb(jump);
  }

bool Npc::checkHealth(bool onChange, bool allowUnconscious) {
  if(isDead()) {
    return false;
    }
  // NB fix 244: while the music of a boss plays every blow that takes the last life of the hero kills him (a weapon, a spell,
  // a special attack), he is never knocked out
  if(isPlayer() && allowUnconscious && !isUnconscious() && owner.script().nbBossFightOn())
    allowUnconscious = false;
  if(isUnconscious() && allowUnconscious) {
    return false;
    }

  const int minHp = isMonster() ? 0 : 1;
  if(hnpc->attribute[ATR_HITPOINTS]<=minHp) {
    // Gothic 1: B_CombatReactToDamage / ZS_ReactToDamage set the TEMPORARY attitude to ATT_HOSTILE on every hit of the hero
    // (except for friends). Counted here, it made every beaten man a dead one. Whether a man is knocked out or killed
    // depends on the permanent attitude (and the guilds), as in the attitude of the engine without the temporary value.
    const bool g1   = owner.version().game==1;
    const bool hostile = currentOther!=nullptr &&
                         (g1 ? owner.script().personAttitudeNoTemp(*this,*currentOther)
                             : owner.script().personAttitude      (*this,*currentOther))==ATT_HOSTILE;
    if(currentOther==nullptr || !allowUnconscious || !isHuman() || hostile){
      if(hnpc->attribute[ATR_HITPOINTS]<=0) {
        // a human is killed instead of being knocked out: the reason (see the attitude) goes to the log
        if(onChange && isHuman() && currentOther!=nullptr && !isMonster())
          Log::d("Npc::checkHealth: '",displayName().data(),"' is killed, not knocked out: allowUnconscious=",allowUnconscious,
                 ", attitude=",int(owner.script().personAttitude(*this,*currentOther)),
                 " (temp=",int(tempAttitude()),", perm=",int(attitude()),")");
        onNoHealth(true,HS_Dead);
        }
      return false;
      }

    if(onChange) {
      onNoHealth(false,HS_Dead);
      return false;
      }
    }
  physic.setEnable(!nbNoCol);   // NB fix 175
  return true;
  }

// The blood of the original engine: a hit shows the particles of C_GilValues.blood_emitter of the guild
// of the victim (in New Balance: BFX_Preset1 = the feathers of a scavenger, BFX_Golem = stones ...),
// and the death - the same emitter with "_DEAD" (BFX_Preset1_DEAD), if the scripts define one.
// OpenGothic played only the sound of a hit, so a hit "did not land".
static void emitBloodFx(World& world, const Npc& victim, const Npc* attacker, bool death) {
  const auto& gv = world.script().guildVal();
  const auto  gl = std::min<uint32_t>(victim.guild(),zenkit::IGuildValues::count-1);
  if(gv.blood_disabled[gl]!=0)
    return;
  std::string name = gv.blood_emitter[gl];
  if(name.empty())
    return;
  if(death)
    name += "_DEAD";
  if(Gothic::inst().loadParticleFx(name,true)==nullptr)
    return;

  Tempest::Vec3 p = victim.centerPosition();
  if(attacker!=nullptr && attacker!=&victim)
    p += (attacker->centerPosition()-p)*0.3f;
  Tempest::Matrix4x4 pos;
  pos.identity();
  pos.translate(p);

  Effect e(PfxEmitter(world,name),"");
  e.setObjMatrix(pos);
  e.setActive(true);
  world.runEffect(std::move(e));
  }

void Npc::onNoHealth(bool death, HitSound sndMask) {
  if(death)
    emitBloodFx(owner,*this,lastHit,true);
  invent.switchActiveWeapon(*this,Item::NSLOT);
  // The runes of a monster are its body parts: the heart of an ice golem is the rune of Ice Cube. The rune that the monster had
  // cast with stays equipped, and the equipped items are not shown in the list of the dead body: the heart could not be taken
  // (Xardas asks for the hearts of the golems).
  if(death && isMonster())
    invent.unequipRunes(*this);  // CoM: in some scenes the hero keeps the weapon when he falls unconscious
  if(death || !owner.script().dmaDropUnconscious(*this))
    visual.dropWeapon(*this);
  visual.dropShield(*this);
  dropTorch();
  visual.setToFightMode(WeaponState::NoWeapon);
  updateWeaponSkeleton();

  setOther(lastHit);
  clearAiQueue();
  attachToPoint(nullptr);

  const char* svm   = death ? "SVM_%d_DEAD" : "SVM_%d_AARGH";
  const char* state = death ? "ZS_Dead"     : "ZS_Unconscious";

  if(!death)
    hnpc->attribute[ATR_HITPOINTS]=1;

  size_t fdead=owner.script().findSymbolIndex(state);
  startState(fdead,"",gtime::endOfTime(),true);
  // Note: clear perceptions for William in Jarkentar
  for(size_t i=0;i<PERC_Count;++i)
    setPerceptionDisable(PercType(i));
  if(hnpc->voice>0 && sndMask!=HS_NoSound && !isDive()) {
    emitSoundSVM(svm);
    }

  setInteraction(nullptr,true);
  invent.clearSlot(*this,"",false);

  if(death)
    physic.setEnable(false);

  if(death)
    setAnim(lastHitType=='A' ? Anim::DeadA        : Anim::DeadB); else
    setAnim(lastHitType=='A' ? Anim::UnconsciousA : Anim::UnconsciousB);
  }

bool Npc::hasAutoroll() const {
  auto gl = std::min<uint32_t>(guild(),GIL_MAX);
  return owner.script().guildVal().disable_autoroll[gl]==0;
  }

void Npc::stopWalkAnimation() {
  if(interactive()==nullptr)
    visual.stopWalkAnim(*this);
  setAnimRotate(0);
  }

World& Npc::world() {
  return owner;
  }

Vec3 Npc::position() const {
  return {x,y,z};
  }

Matrix4x4 Npc::transform() const {
  return visual.transform();
  }

Vec3 Npc::cameraBone(bool isFirstPerson) const {
  const size_t head = visual.pose().findNode("BIP01 HEAD");

  Vec3 r = {};
  if(isFirstPerson && head!=size_t(-1)) {
    r = visual.mapBone(head);
    } else {
    auto mt = visual.pose().rootBone();
    mt.project(r);
    }

  return r;
  }

Matrix4x4 Npc::cameraMatrix(bool isFirstPerson) const {
  const size_t head = visual.pose().findNode("BIP01 HEAD");
  if(isFirstPerson && head!=size_t(-1)) {
    return visual.pose().bone(head);
    }
  return visual.pose().rootBone();
  }

float Npc::rotation() const {
  return angle;
  }

float Npc::rotationRad() const {
  return angle*float(M_PI)/180.f;
  }

float Npc::rotationY() const {
  return angleY;
  }

float Npc::rotationYRad() const {
  return angleY*float(M_PI)/180.f;
  }

Bounds Npc::bounds() const {
  return visual.bounds();
  }

auto Npc::bBoxCol() const -> const Vec3* {
  if(visual.visualSkeleton()==nullptr)
    return nullptr;
  return visual.visualSkeleton()->bboxCol;
  }

auto Npc::bBox() const -> const Vec3* {
  if(visual.visualSkeleton()==nullptr)
    return nullptr;
  return visual.visualSkeleton()->bbox;
  }

Vec3 Npc::centerPosition() const {
  auto p = position();
  // p.y += 15; // seem to be off by ~15 centimeters, according to comparations vanilla testing
  p.y += visual.pose().translateY();
  return p;
  }

Vec3 Npc::collosionCenter() const {
  auto p = position();
  p += physic.centerAsym();
  return p;
  }

Npc* Npc::lookAtTarget() const {
  return currentLookAtNpc;
  }

std::string_view Npc::portalName() {
  return mvAlgo.portalName();
  }

std::string_view Npc::formerPortalName() {
  return mvAlgo.formerPortalName();
  }

float Npc::qDistTo(const Vec3 pos) const {
  auto dp = pos - centerPosition();
  return dp.quadLength();
  }

float Npc::qDistTo(const WayPoint *f) const {
  if(f==nullptr)
    return 0.f;
  return qDistTo(f->position());
  }

float Npc::qDistTo(const Npc &p) const {
  return qDistTo(p.centerPosition());
  }

float Npc::qDistTo(const Interactive &p) const {
  auto pos = p.nearestPoint(*this);
  return qDistTo(pos);
  }

float Npc::qDistTo(const Item& p) const {
  auto pos = p.midPosition();
  return qDistTo(pos);
  }

Tempest::Vec3 Npc::fightDistanceTo(const Npc& tg) const {
  //NOTE: game script decribe comabt distance as distance between BIP01
  // however, in practice, it's easier and more relieble to use rootTr
  //NOTE2: the root of the swamp shark is at the tip of its tail, 3.6 meters behind the origin of the model, and 2 meters
  // outside of its collision box. The distance from there made the shark come to the character with its tail and cover
  // it with the body, and it did not bite (the character was beside the head): the middle of the body is used for a root
  // that is far outside of the body. The rotation and the scale of every character are its own.
  static const float rootFarOutside = 150;

  auto fightPoint = [](const Npc& n) {
    Vec3 pos = n.position();
    auto sk  = n.visual.visualSkeleton();
    if(sk==nullptr)
      return pos;

    Vec3 root = sk->rootTr;
    const auto& bMin = sk->bboxCol[0];
    const auto& bMax = sk->bboxCol[1];
    const float dx   = std::max(std::max(bMin.x-root.x, root.x-bMax.x), 0.f);
    const float dz   = std::max(std::max(bMin.z-root.z, root.z-bMax.z), 0.f);
    if(dx*dx+dz*dz>rootFarOutside*rootFarOutside) {
      root.x = (bMin.x+bMax.x)*0.5f;
      root.z = (bMin.z+bMax.z)*0.5f;
      }

    // the matrix of the model has the position too, and it can be one frame late: only the rotation and the scale are taken
    Vec3 zero = {};
    n.transform().project(zero);
    n.transform().project(root);
    return pos + (root-zero);
    };
  return fightPoint(*this) - fightPoint(tg);
  }

/// NB fix 205: the squared fight distance of FightAlgo. The scripts measure the reach "from Bip01 to the box" of the target
/// (FAI_W = BASE + the weapon). The port measures it between two points, with the base of the target for its body - that
/// is right for a man or a wolf, but a long creature (the desert snake: 6 m) is far longer than its base: the golems
/// stood at its side, 4.1-4.2 m from its middle with the reach of 4.2 m, every blow at the edge of the reach and none
/// landed (commitDamage: out of range), while the snake bit them. For a target whose box reaches out more than its base,
/// the distance is from the fight point of the attacker to the box of the target (its rotation and scale) plus the base
/// of the target - so the sums of the bases in the scripts stay right
float Npc::fightQDistTo(const Npc& tg) const {
  const Vec3 d  = fightDistanceTo(tg);
  const auto sk = tg.visual.visualSkeleton();
  if(sk==nullptr)
    return d.quadLength();
  const float baseTg = float(owner.script().guildVal().fight_range_base[tg.guild()]);
  const auto& bMin = sk->bboxCol[0];
  const auto& bMax = sk->bboxCol[1];

  Vec3 zero = {}, ex = {1,0,0}, ez = {0,0,1};
  const auto m = tg.transform();
  m.project(zero);
  m.project(ex);
  m.project(ez);
  ex -= zero;
  ez -= zero;
  ex.y = 0;
  ez.y = 0;
  const float lx = ex.length(), lz = ez.length();
  if(lx<0.001f || lz<0.001f)
    return d.quadLength();
  const float halfX = (bMax.x-bMin.x)*0.5f*lx, halfZ = (bMax.z-bMin.z)*0.5f*lz;
  if(std::max(halfX,halfZ)<=baseTg*1.2f)
    return d.quadLength();   // an ordinary body: as before

  // the fight point of the attacker in the axes of the box of the target
  Vec3 me = position();
  if(auto msk = visual.visualSkeleton()) {
    Vec3 root = msk->rootTr, z0 = {};
    transform().project(z0);
    transform().project(root);
    me = position()+(root-z0);
    }
  me.y = 0;
  Vec3 o = tg.position();
  o.y = 0;
  const Vec3  rel = me-o;
  const float px  = Vec3::dotProduct(rel,ex)/(lx*lx);
  const float pz  = Vec3::dotProduct(rel,ez)/(lz*lz);
  const float cx  = std::clamp(px,bMin.x,bMax.x);
  const float cz  = std::clamp(pz,bMin.z,bMax.z);
  const float dx  = (px-cx)*lx, dz = (pz-cz)*lz;
  const float box = std::sqrt(dx*dx+dz*dz)+baseTg;
  return box*box+d.y*d.y;
  }

uint8_t Npc::calcAniComb() const {
  if(currentTarget==nullptr)
    return 0;
  auto dpos = currentTarget->position() - position();
  return Pose::calcAniComb(dpos,angle);
  }

std::string_view Npc::displayName() const {
  return hnpc->name[0];
  }

Tempest::Vec3 Npc::displayPosition() const {
  auto p = visual.displayPosition();
  return p+position();
  }

void Npc::setVisual(std::string_view visual) {
  auto skelet = Resources::loadSkeleton(visual);
  setVisual(skelet);
  setPhysic(owner.physic()->addGhostObj(skelet));
  }

bool Npc::hasOverlay(std::string_view sk) const {
  return visual.hasOverlay(sk);   // NB fix 172: by the name, nothing is loaded
  }

/// NB fix 305: the side step of the hero (with the acrobatics - the roll) is playing, in any weapon mode
bool Npc::nbInSideStep() const {
  static const char* const modes[] = {"","1H","2H","FIST","MAG","BOW","CBOW"};
  for(const char* m:modes)
    for(const char* d:{"L","R"})
      if(visual.pose().isInAnim(std::string("T_")+m+"RUNSTRAFE"+d))
        return true;
  return false;
  }

/// NB fix 317: the animation of that name is playing (the rolls of the dodge)
bool Npc::nbInAnim(const char* name) const {
  return visual.pose().isInAnim(name);
  }

/// NB fix 307: the landing of a jump (T_JUMP_2_STAND / T_JUMP_2_RUN*) is playing, or it ended less than 0.5 s ago
bool Npc::nbInLanding() const {
  static uint64_t until = 0;   // only the hero (the one who calls it) is asked, see MoveAlgo
  const uint64_t now = owner.tickCount();
  const auto& pose = visual.pose();
  if(pose.isInAnim("T_JUMP_2_STAND") || pose.isInAnim("T_JUMP_2_RUNL") || pose.isInAnim("T_JUMP_2_RUNR"))
    until = now+500;
  return now<until;
  }

bool Npc::hasOverlay(const Skeleton* sk) const {
  return visual.hasOverlay(sk);
  }

void Npc::addOverlay(std::string_view sk, uint64_t time) {
  auto skelet = Resources::loadSkeleton(sk);
  addOverlay(skelet,time);
  }

void Npc::addOverlay(const Skeleton* sk, uint64_t time) {
  if(time!=0)
    time+=owner.tickCount();
  visual.addOverlay(sk,time);
  }

void Npc::delOverlay(std::string_view sk) {
  visual.delOverlay(sk);
  }

void Npc::delOverlay(const Skeleton *sk) {
  visual.delOverlay(sk);
  }

bool Npc::toggleTorch() {
  string_frm overlay(visual.visualSkeletonScheme(), humansTorchOverlay);
  if(isUsingTorch()) {
    visual.setTorch(false,owner);
    delOverlay(overlay);
    return false;
    }
  visual.setTorch(true,owner);
  addOverlay(overlay,0);
  return true;
  }

void Npc::setTorch(bool use) {
  if(isUsingTorch()==use)
    return;

  string_frm overlay(visual.visualSkeletonScheme(), humansTorchOverlay);
  visual.setTorch(use,owner);
  if(use) {
    addOverlay(overlay,0);
    } else {
    delOverlay(overlay);
    }
  }

bool Npc::isUsingTorch() const {
  return visual.isUsingTorch();
  }

const std::shared_ptr<zenkit::IItem>& Npc::torchItem() const {
  return visual.torchItem();
  }

void Npc::dropTorch(bool burnout) {
  auto sk = visual.visualSkeleton();
  if(sk==nullptr)
    return;

  if(!isUsingTorch())
    return;

  string_frm overlay(visual.visualSkeletonScheme(), humansTorchOverlay);
  visual.setTorch(false,owner);
  delOverlay(overlay);

  size_t torchId = 0;
  if(burnout)
    torchId = owner.script().findSymbolIndex("ItLsTorchburned"); else
    torchId = owner.script().findSymbolIndex("ItLsTorchburning");

  size_t leftHand = sk->findNode("ZS_LEFTHAND");
  if(torchId!=size_t(-1) && leftHand!=size_t(-1)) {

    auto mat = visual.transform();
    if(leftHand<visual.pose().boneCount())
      mat = visual.pose().bone(leftHand);

    owner.addItemDyn(torchId,mat,hnpc->symbol_index());
    }
  }

Tempest::Vec3 Npc::animMoveSpeed(uint64_t dt) const {
  // the movement of the animation (root motion) is scaled with the model, as in the original engine:
  // a scaled down creature (Mdl_SetModelScale, e.g. the young wolf of New Balance with 0.7) also makes shorter
  // steps. Without it the small wolf ran 1/0.7 = ~1.4x too fast for its legs.
  auto v = visual.pose().animMoveSpeed(owner.tickCount(),dt);
  v.x *= sz[0];
  v.y *= sz[1];
  v.z *= sz[2];
  return v;
  }

void Npc::setVisual(const Skeleton* v) {
  if(visual.visualSkeleton()==v)
    return;
  visual.setVisual(v);
  visual.clearOverlays();
  randomAni.clear();   // they belong to the model
  invalidateTalentOverlays();
  }

void Npc::setVisualBody(int32_t headTexNr, int32_t teethTexNr, int32_t bodyTexNr, int32_t bodyTexColor,
                        std::string_view ibody, std::string_view ihead) {
  body    = ibody;
  head    = ihead;
  vHead   = headTexNr;
  vTeeth  = teethTexNr;
  vColor  = bodyTexNr;
  bdColor = bodyTexColor;

  // Ikarus oCNpc appearance, used by CoM's NPC_ChangeFace and
  // B_RefreshAtInsert. These are engine bitfields, not C_NPC.MISSION.
  hnpc->compat_body_visual = body;
  hnpc->compat_head_visual = head;
  auto packed = [](int32_t value, uint32_t mask, int shift, int32_t previous) {
    return int32_t((uint32_t(previous)&~mask) | ((uint32_t(value)<<shift)&mask));
    };
  hnpc->compat_bitfield[0] = packed(vColor,0x3FFFC000u,14,hnpc->compat_bitfield[0]);
  hnpc->compat_bitfield[1] = packed(vHead, 0xFFFF0000u,16,hnpc->compat_bitfield[1]);
  hnpc->compat_bitfield[2] = packed(vTeeth,0x0000FFFFu, 0,hnpc->compat_bitfield[2]);

  auto  vhead = head.empty() ? MeshObjects::Mesh() : owner.addView(FileExt::addExt(head,".MMB"),vHead,vTeeth,bdColor);
  auto  vbody = body.empty() ? MeshObjects::Mesh() : owner.addView(FileExt::addExt(body,".ASC"),vColor,0,bdColor);
  visual.setVisualBody(*this,std::move(vhead),std::move(vbody),bdColor);
  updateArmor();

  durtyTranform|=TR_Pos; // update obj matrix
  }

void Npc::updateArmor() {
  auto  ar = invent.currentArmor();
  auto& w  = owner;

  if(ar==nullptr) {
    auto  vbody = body.empty() ? MeshObjects::Mesh() : w.addView(FileExt::addExt(body,".ASC"),vColor,0,bdColor);
    visual.setBody(*this,std::move(vbody),bdColor);
    } else {
    auto& itData = ar->handle();
    auto  flag   = ItmFlags(itData.main_flag);
    if(flag & ITM_CAT_ARMOR){
      auto& asc   = itData.visual_change;
      auto  vbody = asc.empty() ? MeshObjects::Mesh() : w.addView(asc,vColor,0,bdColor);
      visual.setArmor(*this,std::move(vbody));
      }
    }

  // NB fix 39: the helmet (an armor with wear=WEAR_HEAD) hangs in the slot ZS_HELMET, the armor of the body stays.
  // Before it took the place of the armor: the paladins of New Balance (Lothar, Lord Andre) had only the head.
  auto* sk = visual.visualSkeleton();
  if(sk==nullptr)
    return;
  const std::string_view slot = sk->findNode("ZS_HELMET")!=size_t(-1) ? "ZS_HELMET" : "BIP01 HEAD";
  if(auto hm = invent.currentHelmet()) {
    auto& itData = hm->handle();
    auto& vis    = itData.visual_change.empty() ? itData.visual : itData.visual_change;
    visual.setDecor(vis.empty() ? MeshObjects::Mesh() : w.addView(vis),slot);
    } else {
    visual.clearDecor(slot);
    }
  }

void Npc::setSword(MeshObjects::Mesh&& s) {
  visual.setSword(std::move(s));
  updateWeaponSkeleton();
  }

void Npc::setRangedWeapon(MeshObjects::Mesh&& b) {
  visual.setRangedWeapon(std::move(b));
  updateWeaponSkeleton();
  }

void Npc::setItemFx(uint8_t slot, std::string_view effect) {
  visual.setItemFx(slot,effect,owner);
  }

void Npc::setShield(MeshObjects::Mesh&& s) {
  visual.setShield(std::move(s));
  updateWeaponSkeleton();
  }

void Npc::setMagicWeapon(Effect&& s) {
  s.setOrigin(this);
  visual.setMagicWeapon(std::move(s),owner);
  updateWeaponSkeleton();
  }

void Npc::setSlotItem(MeshObjects::Mesh&& itm, std::string_view slot) {
  visual.setSlotItem(std::move(itm),slot);
  }

void Npc::setStateItem(MeshObjects::Mesh&& itm, std::string_view slot) {
  visual.setStateItem(std::move(itm),slot);
  }

void Npc::setAmmoItem(MeshObjects::Mesh&& itm, std::string_view slot) {
  visual.setAmmoItem(std::move(itm),slot);
  }

void Npc::clearSlotItem(std::string_view slot) {
  visual.clearSlotItem(slot);
  }

void Npc::setDecor(MeshObjects::Mesh&& itm, std::string_view slot) {
  visual.setDecor(std::move(itm),slot);
  }

void Npc::clearDecor(std::string_view slot) {
  visual.clearDecor(slot);
  }

void Npc::updateWeaponSkeleton() {
  visual.updateWeaponSkeleton(invent.currentMeleeWeapon(),invent.currentRangedWeapon());
  }

void Npc::setPhysic(DynamicWorld::NpcItem &&item) {
  physic = std::move(item);
  physic.setUserPointer(this);
  physic.setPosition(Vec3{x,y,z});
  physic.setRotation(angle);
  // the scale of the model (Mdl_SetModelScale) is set by the script before the body exists, or the body is new
  if(sz[0]!=1.f || sz[1]!=1.f || sz[2]!=1.f)
    physic.setScale(Vec3{sz[0],sz[1],sz[2]});
  if(nbNoCol)
    physic.setEnable(false);   // NB fix 175: the new body of a character without the collision
  }

void Npc::setFatness(float f) {
  bdFatness = f;
  visual.setFatness(f);
  }

void Npc::setScale(float x, float y, float z) {
  sz[0]=x;
  sz[1]=y;
  sz[2]=z;
  durtyTranform |= TR_Scale;
  physic.setScale(Vec3{x,y,z});
  }

const Animation::Sequence* Npc::playAnimByName(std::string_view name, BodyState bs) {
  return visual.startAnimAndGet(*this,name,calcAniComb(),bs);
  }

static std::string upperName(std::string_view name) {
  std::string ret(name);
  for(auto& c:ret)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  return ret;
  }

void Npc::setRandomAni(std::string_view base, std::string_view ani) {
  if(base.empty() || ani.empty())
    return;
  const std::string b = upperName(base), a = upperName(ani);
  auto it = std::find_if(randomAni.begin(),randomAni.end(),[&b](const RandomAni& r){ return r.base==b; });
  if(it==randomAni.end()) {
    randomAni.emplace_back();
    randomAni.back().base = b;
    it = randomAni.end()-1;
    }
  if(std::find(it->list.begin(),it->list.end(),a)==it->list.end())
    it->list.push_back(a);
  }

void Npc::setRandomAniFreq(std::string_view base, float seconds) {
  if(base.empty() || !std::isfinite(seconds) || seconds<=0.f)
    return;
  const std::string b = upperName(base);
  auto it = std::find_if(randomAni.begin(),randomAni.end(),[&b](const RandomAni& r){ return r.base==b; });
  if(it==randomAni.end()) {
    randomAni.emplace_back();
    randomAni.back().base = b;
    it = randomAni.end()-1;
    }
  it->freq   = seconds;
  it->nextAt = 0;
  }

void Npc::tickRandomAni() {
  const uint64_t now = owner.tickCount();
  const auto&    pose = visual.pose();

  for(auto& r:randomAni) {
    if(!r.playing.empty()) {
      if(pose.isInAnim(r.playing))
        continue;
      // it has ended: the 'next' of the animation leads back to the base one
      r.playing.clear();
      r.nextAt = 0;
      }

    if(r.list.empty() || !pose.isInAnim(r.base)) {
      r.nextAt = 0;
      continue;
      }

    if(r.nextAt==0) {
      // between half and one and a half of the frequency
      const uint64_t span = uint64_t(double(r.freq)*1000.0);
      r.nextAt = now + span/2 + owner.script().rand(uint32_t(std::min<uint64_t>(span+1,UINT32_MAX)));
      continue;
      }
    if(now<r.nextAt)
      continue;
    r.nextAt = 0;

    // only the animations that lead back to the base one: otherwise the character would be left in a pose that nobody ends
    const std::string& pick = r.list[owner.script().rand(uint32_t(r.list.size()))];
    const auto* sq = visual.findAnim(pick);
    if(sq==nullptr || sq->next!=r.base) {
      Log::d("random animation ",pick," of ",r.base," is not played: ",sq==nullptr ? "there is no such animation" : "it does not lead back");
      r.list.erase(r.list.begin()+(&pick-r.list.data()));
      continue;
      }
    if(playAnimByName(pick,BS_NONE)!=nullptr)
      r.playing = pick;
    }
  }

bool Npc::setAnim(Npc::Anim a) {
  return setAnimAngGet(a)!=nullptr;
  }

const Animation::Sequence* Npc::setAnimAngGet(Anim a) {
  return setAnimAngGet(a,calcAniComb());
  }

const Animation::Sequence* Npc::setAnimAngGet(Anim a, uint8_t comb) {
  auto st  = weaponState();
  auto wlk = walkMode();
  return visual.startAnimAndGet(*this,a,comb,st,wlk);
  }

bool Npc::nbAimMove(const char* dir) {
  const auto st = weaponState();
  if(st!=WeaponState::Bow && st!=WeaponState::CBow)
    return false;
  char name[96] = {};
  std::snprintf(name,sizeof(name),"S_%s_AIM_MOVE%s",st==WeaponState::CBow ? "CBOW" : "BOW",dir);
  if(visual.startAnimAndGet(*this,name,0,BS_AIMNEAR)==nullptr)
    return false;
  if(!nbAimMoving)
    Tempest::Log::i("[aim] walk with the bow: ",name);
  nbAimMoving = true;
  return true;
  }

void Npc::nbAimMoveStop() {
  if(!nbAimMoving)
    return;
  nbAimMoving = false;
  const auto st = weaponState();
  char name[96] = {};
  std::snprintf(name,sizeof(name),"T_%s_AIM_MOVE_2_AIM_STAND",st==WeaponState::CBow ? "CBOW" : "BOW");
  if(st==WeaponState::Bow || st==WeaponState::CBow) {
    visual.startAnimAndGet(*this,name,0,BS_AIMNEAR);
    return;
    }
  // the weapon is put away: the legs of the walk must not stay
  for(const char* w : {"BOW","CBOW"})
    for(const char* d : {"F","B","L","R","LF","RF","LB","RB"}) {
      std::snprintf(name,sizeof(name),"S_%s_AIM_MOVE%s",w,d);
      visual.stopAnim(*this,name);
      }
  }

bool Npc::nbAimReady() const {
  std::vector<Pose::LayerInfo> lay;
  visual.pose().layerInfo(lay,owner.tickCount());
  for(auto& l:lay)
    if(l.seq!=nullptr && (l.seq->name=="S_BOWAIM" || l.seq->name=="S_CBOWAIM"))
      return true;
  return false;
  }

void Npc::setAnimRotate(int rot) {
  visual.setAnimRotate(*this,rot);
  }

bool Npc::setAnimItem(std::string_view scheme, int state) {
  if(scheme.empty())
    return true;
  if(bodyStateMasked()!=BS_STAND) {
    setAnim(Anim::Idle);
    return false;
    }
  if(auto sq = visual.startAnimItem(*this,scheme,state)) {
    implAniWait(uint64_t(sq->totalTime()));
    return true;
    }
  return false;
  }

void Npc::stopAnim(std::string_view ani) {
  visual.stopAnim(*this,ani);
  }

void Npc::startFaceAnim(std::string_view anim, float intensity, uint64_t duration) {
  visual.startFaceAnim(*this,anim,intensity,duration);
  }

bool Npc::stopItemStateAnim() {
  return visual.stopItemStateAnim(*this);
  }

bool Npc::hasAnim(std::string_view scheme) const {
  return visual.hasAnim(scheme);
  }

bool Npc::hasAnim(Anim a) const {
  auto st  = weaponState();
  auto wlk = walkMode();
  return visual.hasAnim(a,st,wlk);
  }

bool Npc::hasSwimAnimations() const {
  return hasAnim("S_SWIM") && hasAnim("S_SWIMF");
  }

bool Npc::isFinishingMove() const {
  if(weaponState()==WeaponState::NoWeapon)
    return false;
  return visual.pose().isInAnim("T_1HSFINISH") || visual.pose().isInAnim("T_2HSFINISH");
  }

bool Npc::isStanding() const {
  return visual.isStanding();
  }

bool Npc::isSwim() const {
  return mvAlgo.isSwim();
  }

bool Npc::isInWater() const {
  return mvAlgo.isInWater();
  }

bool Npc::isDive() const {
  return mvAlgo.isDive();
  }

bool Npc::isCasting() const {
  return castLevel!=CS_NoCast;
  }

bool Npc::isJumpAnim() const {
  return visual.pose().isJumpAnim();
  }

bool Npc::isScriptDriven() {
  if(aiQueue.size()==0 && go2.empty()) {
    aiLockTime = 0;
    return false;
    }
  const uint64_t now = owner.tickCount();
  if(aiLockTime==0 || aiLockSize!=aiQueue.size()) {
    aiLockSize = aiQueue.size();
    aiLockTime = now;
    }
  return now-aiLockTime < 60000;
  }

bool Npc::isCutsceneJump() const {
  return jumpUntil>owner.tickCount();
  }

bool Npc::isFlyAnim() const {
  return visual.pose().isFlyAnim();
  }

bool Npc::isFalling() const {
  return mvAlgo.state()==MoveAlgo::Falling;
  }

float Npc::falldownHeight() const {
  return mvAlgo.falldownHeight();
  }

bool Npc::isFallingDeep() const {
  return (mvAlgo.isInAir() || mvAlgo.isFalling()) && (visual.pose().isInAnim("S_FALL") || visual.pose().isInAnim("S_FALLB"));
  }

bool Npc::isSlide() const {
  return mvAlgo.state()==MoveAlgo::Slide;
  }

bool Npc::isInAir() const {
  return mvAlgo.state()==MoveAlgo::InAir;
  }

bool Npc::isJump() const {
  return mvAlgo.state()==MoveAlgo::Jump;
  }

bool Npc::isJumpUp() const {
  return mvAlgo.state()==MoveAlgo::JumpUp;
  }

void Npc::invalidateTalentOverlays() {
  const Talent tl[] = {TALENT_1H, TALENT_2H, TALENT_BOW, TALENT_CROSSBOW, TALENT_ACROBAT};
  for(Talent i:tl) {
    invalidateTalentOverlays(i);
    }
  }

void Npc::invalidateTalentOverlays(Talent t) {
  const auto scheme = visual.visualSkeletonScheme();
  if(scheme.empty())
    return;

  const auto lvl = talentsSk[t];
  if(t==TALENT_1H){
    if(lvl==0){
      delOverlay(string_frm(scheme,"_1HST1.MDS"));
      delOverlay(string_frm(scheme,"_1HST2.MDS"));
      }
    else if(lvl==1){
      addOverlay(string_frm(scheme,"_1HST1.MDS"),0);
      delOverlay(string_frm(scheme,"_1HST2.MDS"));
      }
    else if(lvl==2){
      delOverlay(string_frm(scheme,"_1HST1.MDS"));
      addOverlay(string_frm(scheme,"_1HST2.MDS"),0);
      }
    }
  else if(t==TALENT_2H){
    if(lvl==0){
      delOverlay(string_frm(scheme,"_2HST1.MDS"));
      delOverlay(string_frm(scheme,"_2HST2.MDS"));
      }
    else if(lvl==1){
      addOverlay(string_frm(scheme,"_2HST1.MDS"),0);
      delOverlay(string_frm(scheme,"_2HST2.MDS"));
      }
    else if(lvl==2){
      delOverlay(string_frm(scheme,"_2HST1.MDS"));
      addOverlay(string_frm(scheme,"_2HST2.MDS"),0);
      }
    }
  else if(t==TALENT_BOW){
    if(lvl==0){
      delOverlay(string_frm(scheme,"_BOWT1.MDS"));
      delOverlay(string_frm(scheme,"_BOWT2.MDS"));
      }
    else if(lvl==1){
      addOverlay(string_frm(scheme,"_BOWT1.MDS"),0);
      delOverlay(string_frm(scheme,"_BOWT2.MDS"));
      }
    else if(lvl==2){
      delOverlay(string_frm(scheme,"_BOWT1.MDS"));
      addOverlay(string_frm(scheme,"_BOWT2.MDS"),0);
      }
    }
  else if(t==TALENT_CROSSBOW){
    if(lvl==0){
      delOverlay(string_frm(scheme,"_CBOWT1.MDS"));
      delOverlay(string_frm(scheme,"_CBOWT2.MDS"));
      }
    else if(lvl==1){
      addOverlay(string_frm(scheme,"_CBOWT1.MDS"),0);
      delOverlay(string_frm(scheme,"_CBOWT2.MDS"));
      }
    else if(lvl==2){
      delOverlay(string_frm(scheme,"_CBOWT1.MDS"));
      addOverlay(string_frm(scheme,"_CBOWT2.MDS"),0);
      }
    }
  else if(t==TALENT_ACROBAT){
    if(lvl==0)
      delOverlay(string_frm(scheme,"_ACROBATIC.MDS")); else
      addOverlay(string_frm(scheme,"_ACROBATIC.MDS"),0);
    }
  }

void Npc::setTalentSkill(Talent t, int32_t lvl) {
  if(t>=TALENT_MAX_G2)
    return;
  talentsSk[t] = lvl;
  invalidateTalentOverlays(t);
  }

int32_t Npc::talentSkill(Talent t) const {
  if(t<TALENT_MAX_G2)
    return talentsSk[t];
  return 0;
  }

void Npc::setTalentValue(Talent t, int32_t lvl) {
  if(t<TALENT_MAX_G2)
    talentsVl[t] = lvl;
  }

int32_t Npc::talentValue(Talent t) const {
  if(t<TALENT_MAX_G2)
    return talentsVl[t];
  return 0;
  }

int32_t Npc::hitChance(Talent t) const {
  if(t<=zenkit::INpc::hitchance_count)
    return hnpc->hitchance[t];
  return 0;
  }

bool Npc::isRefuseTalk() const {
  return refuseTalkMilis>=owner.tickCount();
  }

int32_t Npc::mageCycle() const {
  return talentSkill(TALENT_MAGE);
  }

bool Npc::canSneak() const {
  return talentSkill(TALENT_SNEAK)!=0;
  }

void Npc::setRefuseTalk(uint64_t milis) {
  refuseTalkMilis = owner.tickCount()+milis;
  }

int32_t Npc::attribute(Attribute a) const {
  if(a<ATR_MAX)
    return hnpc->attribute[a];
  // NB fix 46: the conditions of the items of New Balance (C_ITEM.COND_ATR) name also the variables of the plugin:
  // AIVRX_NPC_ATR_BOW 89, _SHIELD 90, _CROSSBOW 91, _STAMINA 92 (RX_GetNpcVar). The stamina is kept there as
  // ATR_STAMINA_MAX (x1, B_CheckMenuOption keeps it so), the conditions are x10 like everything shown by NB:
  // "the stamina needed: 650" with 780 of stamina. Before every such item was refused ("not enough stamina").
  if(89<=int32_t(a) && int32_t(a)<=92) {
    const int32_t v = newBalanceGetNpcVar(int32_t(a));
    return int32_t(a)==92 ? v*10 : v;
    }
  return 0;
  }

void Npc::changeAttribute(Attribute a, int32_t val, bool allowUnconscious) {
  if(a>=ATR_MAX || val==0)
    return;

  // Ikarus and LeGo mods hook oCNpc::ChangeAttribute and may change the value
  val = owner.script().dmaChangeAttribute(*this,int(a),val);
  if(val==0)
    return;

  if(val<0 && a==ATR_HITPOINTS) {
    if(puppet && !puppetApply) {
      puppetDamage += -val;
      return;
      }
    if(isPlayer() && Gothic::inst().isGodMode())
      return;
    if(isPlayer() && owner.currentCs()!=nullptr)
      return;
    if(isImmortal())
      return;
    }

  hnpc->attribute[a]+=val;
  if(hnpc->attribute[a]<0)
    hnpc->attribute[a]=0;
  if(a==ATR_HITPOINTS && hnpc->attribute[a]>hnpc->attribute[ATR_HITPOINTSMAX])
    hnpc->attribute[a] = hnpc->attribute[ATR_HITPOINTSMAX];
  if(a==ATR_MANA && hnpc->attribute[a]>hnpc->attribute[ATR_MANAMAX])
    hnpc->attribute[a] = hnpc->attribute[ATR_MANAMAX];

  if(val<0)
    invent.invalidateCond(*this);

  if(a==ATR_HITPOINTS) {
    checkHealth(true,allowUnconscious);
    if(aiPolicy==NpcProcessPolicy::AiFar || aiPolicy==NpcProcessPolicy::AiFar2)
      aiState.started = true;
    }
  }

int32_t Npc::protection(Protection p) const {
  if(p<PROT_MAX)
    return hnpc->protection[p];
  return 0;
  }

void Npc::changeProtection(Protection p, int32_t val) {
  if(p<PROT_MAX)
    hnpc->protection[p]=val;
  }

uint32_t Npc::instanceSymbol() const {
  return uint32_t(hnpc->symbol_index());
  }

uint32_t Npc::guild() const {
  return std::min(uint32_t(hnpc->guild), uint32_t(GIL_MAX-1));
  }

bool Npc::isMonster() const {
  // the borders are the ones of the scripts: New Balance moves GIL_SEPERATOR_HUM to 21 (its guilds 17..20 are humans)
  auto&         sc  = owner.script();
  const int32_t gil = int32_t(guild());
  return sc.guildSeparatorHum()<gil && gil<sc.guildSeparatorOrc();
  }

bool Npc::isHuman() const {
  return int32_t(guild()) < owner.script().guildSeparatorHum();
  }

void Npc::setTrueGuild(int32_t g) {
  trGuild = g;
  }

int32_t Npc::trueGuild() const {
  if(trGuild==GIL_NONE)
    return hnpc->guild;
  return trGuild;
  }

int32_t Npc::magicCyrcle() const {
  return talentSkill(TALENT_RUNES);
  }

int32_t Npc::level() const {
  return hnpc->level;
  }

int32_t Npc::experience() const {
  return hnpc->exp;
  }

int32_t Npc::experienceNext() const {
  return hnpc->exp_next;
  }

int32_t Npc::learningPoints() const {
  return hnpc->lp;
  }

int32_t Npc::diveTime() const {
  if(compatDiveLimit>=0 && isDive())
    return int32_t(std::min<int64_t>(int64_t(compatDiveLimit)-compatDiveRemaining,INT32_MAX));
  return mvAlgo.diveTime();
  }

int32_t Npc::diveTimeLimit() const {
  if(compatDiveLimit>=0)
    return compatDiveLimit;
  return int32_t(std::clamp<int64_t>(int64_t(owner.script().guildVal().dive_time[guild()])*1000,
                                    INT32_MIN,INT32_MAX));
  }

void Npc::setDiveBreath(int32_t limit, int32_t remaining) {
  if(limit<0)
    return;
  compatDiveLimit = limit;
  compatDiveRemaining = remaining;
  }

void Npc::setAttitude(Attitude att) {
  permAttitude = att;
  }

bool Npc::isFriend() const {
  bool g2 = owner.version().game==2;
  return ( g2 && hnpc->type==zenkit::NpcType::G2_FRIEND) ||
         (!g2 && hnpc->type==zenkit::NpcType::G1_FRIEND);
  }

void Npc::setTempAttitude(Attitude att) {
  tmpAttitude = att;
  }

bool Npc::implPointAt(const Tempest::Vec3& to) {
  auto    dpos = to-position();
  uint8_t comb = Pose::calcAniComb(dpos,angle);

  return (setAnimAngGet(Npc::Anim::PointAt,comb)!=nullptr);
  }

bool Npc::implLookAtWp(uint64_t dt) {
  if(currentLookAt==nullptr)
    return false;
  auto dvec = currentLookAt->position();
  return implLookAt(dvec.x,dvec.y,dvec.z,dt);
  }

bool Npc::implLookAtNpc(uint64_t dt) {
  if(currentLookAtNpc==nullptr)
    return false;
  auto selfHead  = visual.mapHeadBone();
  auto otherHead = currentLookAtNpc->visual.mapHeadBone();
  auto dvec = otherHead - selfHead;
  return implLookAt(dvec.x,dvec.y,dvec.z,dt);
  }

bool Npc::implLookAt(float dx, float dy, float dz, uint64_t dt) {
  static const float rotSpeed = 200; // deg per second
  static const float maxRot   = 80; // maximum rotation
  Vec2 dst;

  dst.x = visual.viewDirection()-angleDir(dx,dz);
  while(dst.x>180)
    dst.x -= 360;
  while(dst.x<-180)
    dst.x += 360;

  dst.y = std::atan2(dy,std::sqrt(dx*dx+dz*dz));
  dst.y = dst.y*180.f/float(M_PI);

  if(dst.x<-maxRot || dst.x>maxRot) {
    dst.x = 0;
    dst.y = 0;
    }

  if(dst.y<-20)
    dst.y = -20;
  if(dst.y>20)
    dst.y = 20;

  auto rot  = visual.headRotation();
  auto drot = dst-rot;

  drot.x = std::min(std::abs(drot.x),rotSpeed*float(dt)/1000.f);
  drot.y = std::min(std::abs(drot.y),rotSpeed*float(dt)/1000.f);
  if(dst.x<rot.x)
    drot.x = -drot.x;
  if(dst.y<rot.y)
    drot.y = -drot.y;

  rot+=drot;
  visual.setHeadRotation(rot.x,rot.y);

  return false;
  }

bool Npc::implTurnAway(const Npc &oth, uint64_t dt) {
  if(&oth==this)
    return true;

  // turn npc's back to oth, so calculate direction from oth to npc
  auto dx = x-oth.x;
  auto dz = z-oth.z;
  auto  gl   = guild();
  float step = float(owner.script().guildVal().turn_speed[gl]);
  return rotateTo(dx,dz,step,AnimationSolver::TurnType::Std,dt);
  }

bool Npc::implTurnToFai(const Npc& oth, uint64_t dt) {
  if(&oth==this || oth.isDown())
    return false;

  auto ws = weaponState();
  if(ws==WeaponState::NoWeapon)
    return false;

  auto  gl   = guild();
  auto& gv   = owner.script().guildVal();
  float step = float(gv.turn_speed[gl]);
  //auto  dpos = fghAlgo.distVec(*currentTarget, *this);
  auto dpos = currentTarget->collosionCenter() - collosionCenter();

  // vanilla has a bug(or quirk) apparently, for that
  // also would need to fallthru in FAI code, if no animation is performed
  bool skipAnim = gv.turn_speed[gl] >= 100;
  auto anim = skipAnim ? AnimationSolver::TurnType::None : AnimationSolver::TurnType::Std;
  if(ws==WeaponState::Bow || ws==WeaponState::CBow || ws==WeaponState::Mage) {
    anim = AnimationSolver::TurnType::None;
    }

  auto bs = bodyStateMasked();
  if(bs!=BS_HIT) {
    //NOTE: Troll rotates during the hit, but not very fast - seem to be regulat speed
    step *= 2.f; // faster in combat
    }
  // NB fix 334: the ogre and the other monsters with override=1 that are not bosses turn slowly on the PC: a turn round takes
  // about 1.5 s (the video of the stream), the combat speed of the port (2 x turn_speed 240 = 0.4 s) was 4 times too fast
  if(bs!=BS_HIT && hnpc->bodystate_interruptable_override!=0 && owner.script().nbForcedStagger(*this))
    step *= 0.25f;
  return rotateTo(dpos.x,dpos.z,step,anim,dt) && !skipAnim;
  }

bool Npc::implTurnTo(const Npc &oth, uint64_t dt) {
  if(&oth==this)
    return false;
  auto dx = oth.x-x;
  auto dz = oth.z-z;
  return implTurnTo(dx,dz,AnimationSolver::TurnType::Std,dt);
  }

bool Npc::implTurnTo(const Npc& oth, AnimationSolver::TurnType anim, uint64_t dt) {
  if(&oth==this)
    return false;
  auto dx = oth.x-x;
  auto dz = oth.z-z;
  return implTurnTo(dx,dz,anim,dt);
  }

bool Npc::implTurnTo(const WayPoint* wp, AnimationSolver::TurnType anim, uint64_t dt) {
  if(wp==nullptr)
    return false;
  return implTurnTo(wp->dir.x,wp->dir.z,anim,dt);
  }

bool Npc::implTurnTo(float dx, float dz, AnimationSolver::TurnType anim, uint64_t dt) {
  auto  gl   = guild();
  float step = float(owner.script().guildVal().turn_speed[gl]);
  return rotateTo(dx,dz,step,anim,dt);
  }

bool Npc::implWhirlTo(const Npc &oth, uint64_t dt) {
  return implTurnTo(oth,AnimationSolver::TurnType::Whirl,dt);
  }

bool Npc::implGoTo(uint64_t dt) {
  float dist = 0;
  if(go2.npc) {
    dist = fghAlgo.prefferedAttackDistance(*this,*go2.npc,owner.script());
    } else {
    // use smaller threshold, to avoid edge-looping in script
    dist = MoveAlgo::closeToPointThreshold*0.5f;
    if(!mvAlgo.checkLastBounce())
      dist = MoveAlgo::closeToPointThreshold*1.5f;
    if(go2.wp!=nullptr && go2.wp->useCounter()>1)
      dist = float(MAX_AI_USE_DISTANCE);
    }
  return implGoTo(dt,dist);
  }

bool Npc::implGoTo(uint64_t dt, float destDist) {
  if(go2.flag==GT_No) {
    goStuckTime = 0;
    nbDetourWp  = nullptr;   // NB fix 224
    return false;
    }

  // a scene of a mod waits for the characters that it sends to the way points (AI_WaitTillEnd): one that is blocked by a collision
  // that the scripts should have switched off would hold the scene for ever.
  const Npc* player = owner.player();
  if(go2.wp!=nullptr && !isInAir() && !isSwim() && !isDive() && !isDown() && interactive()==nullptr && owner.script().hasDma() &&
     player!=nullptr && (player->position()-position()).length()<4000.f &&   // near the player: a routine or the commands of a script
     (go2.flag==GT_Way || go2.flag==GT_NextFp || go2.flag==GT_Point)) {
    if((position()-goStuckPos).length()>60.f) {
      goStuckPos  = position();
      goStuckTime = 0;
      } else {
      goStuckTime += dt;
      if(goStuckTime>GO_STUCK_MAX) {
        Log::i("[",displayName().data(),"] has not moved for ",GO_STUCK_MAX/1000," seconds on the way to a way point, it is carried there (body state ",
               int(bodyStateMasked()),", waits: ani ",aniWaitTime>=owner.tickCount()," wait ",waitTime>=owner.tickCount()," out ",outWaitTime>owner.tickCount(),
               ", from ",position().x," ",position().y," ",position().z," to ",go2.wp->position().x," ",go2.wp->position().y," ",go2.wp->position().z,")");
        setPosition(go2.wp->position());
        goStuckPos  = position();
        goStuckTime = 0;
        }
      }
    } else {
    goStuckTime = 0;
    goStuckPos  = position();
    }

  // A character that is far from the player (60+ meters) does not walk to its way point: nobody sees it. A quest sends the character
  // to another place, or the player teleports away, and later the character is found on the way, or not at its place at all (Lester,
  // Bartholo). The original game puts such a character at the place of its routine. Only the walk along the way points of a script
  // or of a routine; a fight, a follower, a talk, a swim or a mob are not touched.
  if(go2.flag==GT_Way && go2.wp!=nullptr && go2.npc==nullptr && aiPolicy==NpcProcessPolicy::AiFar2 && currentTarget==nullptr &&
     !isDown() && !isTalk() && !isInAir() && !isSwim() && !isDive() && interactive()==nullptr) {
    const WayPoint* last = wayPath.last()!=nullptr ? wayPath.last() : go2.wp;
    Log::d("[",displayName().data(),"] is far from the player, it does not walk to the way point ",last->name);
    wayPath.clear();
    attachToPoint(nullptr);
    setPosition(last->groundPos);
    setDirection(last->direction());
    attachToPoint(last);
    go2.wp = last;
    updateTransform();
    }

  if(isInAir() || interactive()!=nullptr) {
    mvAlgo.tick(dt);
    return true;
    }

  if(owner.script().hasDma() && interactive()==nullptr && (int(bodyState()) & int(BS_MAX))==(int(BS_ITEMINTERACT) & int(BS_MAX))) {
    // a character that uses an item (the broom of Martha) does not walk: the original ends the use when the character is sent somewhere
    if(!invent.putState(*this,0,0)) {
      mvAlgo.tick(dt);
      return true;
      }
    }

  // NB fix 224: going to a character (the summons follow the hero: AI_GotoNpc) went straight at it - from the floor below
  // a golem walked round under the hero in the winding stair of the tower of Xardas. The original engine goes along the way
  // points when the other one cannot be reached straight; here: the other one is on another level (1.5 m) or behind a wall
  if(go2.npc!=nullptr && go2.flag==GT_Way)
    nbDetourTick(); else
    nbDetourWp = nullptr;
  if(nbDetourWp!=nullptr) {
    const auto dw = nbDetourWp->position()-position();
    if(setGoToLadder()) {
      mvAlgo.tick(dt);
      return true;
      }
    if(mvAlgo.checkLastBounce() && implTurnTo(dw.x,dw.z,AnimationSolver::TurnType::Std,dt)) {
      mvAlgo.tick(dt);
      return true;
      }
    setAnim(AnimationSolver::Move);
    mvAlgo.tick(dt);
    return true;
    }

  auto target = go2.target();
  auto dpos   = target - position();

  if(go2.flag==GT_Flee) {
    // nop
    }
  else if(go2.isClose(*this, destDist)) {
    bool finished = true;
    if(go2.flag==GT_Way) {
      go2.wp = go2.wp->hasLadderConn(wayPath.first()) ? wayPath.first() : wayPath.pop();
      if(go2.wp!=nullptr) {
        attachToPoint(go2.wp);
        if(setGoToLadder()) {
          mvAlgo.tick(dt);
          return true;
          }
        finished = false;
        }
      }
    if(finished) {
      if(go2.flag==Npc::GT_NextFp && implTurnTo(go2.wp,AnimationSolver::TurnType::Std,dt))
        return true;
      clearGoTo();
      }
    }
  else {
    if(setGoToLadder()) {
      mvAlgo.tick(dt);
      return true;
      }
    if(mvAlgo.checkLastBounce() && implTurnTo(dpos.x,dpos.z,AnimationSolver::TurnType::Std,dt)) {
      mvAlgo.tick(dt);
      return true;
      }
    }

  if(!go2.empty()) {
    setAnim(AnimationSolver::Move);
    mvAlgo.tick(dt);
    return true;
    }
  return false;
  }

void Npc::nbDetourTick() {
  if(nbDetourWp!=nullptr && MoveAlgo::isClose(*this,*nbDetourWp)) {
    nbDetourWp = nbDetourPath.pop();
    if(nbDetourWp==nullptr)
      nbDetourNext = 0;   // the end of the way: look again
    }
  const uint64_t now = owner.tickCount();
  if(now<nbDetourNext)
    return;
  nbDetourNext = now+800;

  const Npc& tg     = *go2.npc;
  const float dy    = std::abs(tg.position().y-position().y);
  const bool  direct = dy<150.f && canSeeNpc(tg,true);
  if(direct) {
    nbDetourWp = nullptr;
    nbDetourPath.clear();
    return;
    }
  auto* goal = owner.findWayPoint(tg.position(),[&tg](const WayPoint& wp) {
    return std::abs(wp.position().y-tg.position().y)<250.f && tg.canRayHitPoint(wp.position()+Tempest::Vec3(0,50,0),true);
    });
  if(goal==nullptr)
    goal = owner.findWayPoint(tg.position());
  if(goal==nullptr) {
    nbDetourWp = nullptr;
    return;
    }
  if(nbDetourWp!=nullptr && nbDetourPath.last()==goal)
    return;   // on the way already
  WayPath path = owner.wayTo(*this,*goal);
  const WayPoint* next = path.pop();
  if(next==nullptr) {
    // at the point of the other one: the last steps straight
    nbDetourWp = nullptr;
    nbDetourPath.clear();
    return;
    }
  nbDetourPath = std::move(path);
  nbDetourWp   = next;
  if(nbDetourPath.last()==nullptr)
    nbDetourPath.add(*next);   // remember the goal of a one-point way
  }

bool Npc::implAttack(uint64_t dt) {
  if(currentTarget==nullptr || isPlayer() || isTalk())
    return false;

  if(currentTarget->isDown()){
    // NOTE: don't clear internal target, to make scripts happy
    // currentTarget=nullptr;
    fghAlgo.onClearTarget();
    return false;
    }

  if(aiQueue.size()>0) {
    // do not messup weapon change animations by MOVE intruction
    return false;
    }

  const auto ws = weaponState();
  const auto bs = bodyStateMasked();

  if(bs==BS_HIT && (ws==WeaponState::Fist || ws==WeaponState::W1H || ws==WeaponState::W2H)) {
    //NOTE: 'storm' attack has BS_RUN state and not meant to be auto-rotated
    implTurnToFai(*currentTarget,dt);
    mvAlgo.tick(dt,MoveAlgo::FaiMove);
    return true;
    }

  if(!fghAlgo.hasInstructions())
    return false;

  if(bs==BS_LIE) {
    setAnim(Npc::Anim::Idle);
    mvAlgo.tick(dt,MoveAlgo::FaiMove);
    return true;
    }
  if(bs==BS_STUMBLE || bs==BS_FALL || isInAir()) {
    // NB fix 334: a character in the stumble still turns to the enemy (the ogre in the stunlock of the PC turns slowly
    // between the blows; here it stood turned away and never turned, the fight AI did not turn it in the stumble)
    if(bs==BS_STUMBLE && !isPlayer() && currentTarget!=nullptr)
      implTurnToFai(*currentTarget,dt);
    mvAlgo.tick(dt,MoveAlgo::FaiMove);
    return true;
    }

  if(faiWaitTime>=owner.tickCount() || waitTime>=owner.tickCount()) {
    implTurnToFai(*currentTarget,dt);
    mvAlgo.tick(dt,MoveAlgo::FaiMove);
    return true;
    }

  const auto act = fghAlgo.nextFromQueue(*this,*currentTarget,owner.script());
  nbLastAct = uint8_t(act);   // NB fix 235
  ++nbActCount;

  // NOTE: in original-game, this behaviour seem to be hardcoded
  // test case: wolf jump-back quite often when close, but programmed to jump only if attacked
  // so far promoting wait to jump seem to work best
  // Fix (NB, Renovation, vanilla G2 alike): the promotion was done for any WAIT/TURN within 0.75 of the
  // base fight distance - that is the normal melee distance of a wolf or a scavenger, so with
  // FA_MY_W_FOCUS = {ATTACK, WAIT} every second decision became a jump back: monsters kept backing off
  // and circling instead of fighting. Now only a WAIT, and only when the bodies really overlap
  // (closer than half of the base distance), is a step back - the "too close" correction of the script.
  const float closeD = fghAlgo.baseDistance(*this,*currentTarget,owner.script())*0.5f;
  const bool  jmp    = !nbNoSpinClose && fghAlgo.qDistTo(*this,*currentTarget)<=closeD*closeD && fghAlgo.isInFocusAngle(*this,*currentTarget);

  // NB fix 277/278: Li'Kerh does not jump back and does not strafe (the parry is his again): the decision is dropped, the next one comes
  if(nbNoSpinClose && (act==FightAlgo::MV_JUMPBACK || act==FightAlgo::MV_STRAFEL || act==FightAlgo::MV_STRAFER)) {
    fghAlgo.consumeAction();
    return true;
    }

  // vanilla behavior, required for orcs in G1 orcgraveyard
  if(ws==WeaponState::NoWeapon && isAiQueueEmpty() && canSwitchWeapon()) {
    // NB fix 54: a goblin (a monster with a club, Npc_SetToFightMode) that put the club away to sleep has no animation
    // to take it again: drawWeaponMelee failed every frame and the goblin stood in ZS_MM_Attack (weapon=0, the queue
    // empty). In Gothic it has the club in the hand at once - here after 1 s of failures too.
    static std::unordered_map<const Npc*,uint64_t> drawFail;
    if(drawWeaponMelee()) {
      drawFail.erase(this);
      }
    else if(!isHuman() && invent.currentMeleeWeapon()!=nullptr) {
      if(drawFail.size()>4096)
        drawFail.clear();
      auto it = drawFail.find(this);
      if(it==drawFail.end())
        drawFail[this] = owner.tickCount(); else
      if(owner.tickCount()>it->second+1000) {
        drawFail.erase(it);
        Log::i("NB ai: ",displayName().data()," cannot draw its weapon - it takes it at once");
        setToFightMode(invent.currentMeleeWeapon()->clsId());
        }
      }
    return true;
    }

  if(act==FightAlgo::MV_BLOCK) {
    if(!fghAlgo.isInFocusAngle(*this, *currentTarget)) {
      fghAlgo.consumeAction();
      return true;
      }

    switch(ws) {
      case WeaponState::Fist: {
        if(blockFist())
          fghAlgo.consumeAction();
        break;
        }
      case WeaponState::W1H:
      case WeaponState::W2H: {
        if(blockSword())
          fghAlgo.consumeAction();
        break;
        }
      default:
        fghAlgo.consumeAction();
        break;
      }
    return true;
    }

  if(act==FightAlgo::MV_ATTACK || act==FightAlgo::MV_ATTACKL || act==FightAlgo::MV_ATTACKR) {
    //NOTE: FIGHT_DIST_CANCEL in scipts is often longer, than senses_range of npc
    const auto sense = fghAlgo.isInFocusAngle(*this,*currentTarget,5.f);
    if(!sense) {
      implTurnToFai(*currentTarget,dt);
      mvAlgo.tick(dt,MoveAlgo::FaiMove);
      return true;
      }
#if 0
    fghAlgo.consumeAction(); //debug
    return true;
#endif

    static const Anim ani[4] = {Anim::Attack, Anim::AttackL, Anim::AttackR};
    if((act!=FightAlgo::MV_ATTACK && bodyState()!=BS_RUN) &&
       !fghAlgo.isInWRange(*this,*currentTarget,owner.script())) {
      fghAlgo.consumeAction();
      return true;
      }

    if(ws==WeaponState::Bow || ws==WeaponState::CBow || ws==WeaponState::Mage) {
      bool obsticle = false;
      if(currentTarget!=nullptr) {
        auto hit = owner.physic()->rayNpc(this->mapWeaponBone(),currentTarget->centerPosition(),this);
        if(hit.hasCol && hit.npcHit!=currentTarget) {
          obsticle = true;
          // if(hit.npcHit!=nullptr && owner.script().personAttitude(*this,*hit.npcHit)==ATT_HOSTILE)
          //   obsticle = false;
          if(hit.npcHit!=nullptr && hit.npcHit!=currentTarget && owner.script().isFriendlyFire(*this,*hit.npcHit))
            obsticle = false;
          }
        }
      if(auto spl = activeWeapon()) {
        if(spl->isSpell() && !spl->isSpellShoot())
          obsticle = false;
        }
      if(obsticle) {
        auto anim = (owner.script().rand(2)==0 ? Npc::Anim::MoveL : Npc::Anim::MoveR);
        if(setAnim(anim)){
          visual.setAnimRotate(*this,0);
          implFaiWait(visual.pose().animationTotalTime());
          fghAlgo.consumeAction();
          return true;
          }
        }
      }

    if(ws==WeaponState::Mage) {
      const auto cast = beginCastSpell();
      if(cast==BeginCastResult::BC_No)
        return false;
      fghAlgo.consumeAction();
      }
    else if(ws==WeaponState::Bow || ws==WeaponState::CBow) {
      if(shootBow()) {
        fghAlgo.consumeAction();
        }
      else if(!implTurnToFai(*currentTarget,dt)) {
        aimBow();
        }
      }
    else if(ws==WeaponState::Fist || ws==WeaponState::W1H || ws==WeaponState::W2H) {
      const auto hit = owner.physic()->ray(this->collosionCenter(),currentTarget->collosionCenter());
      if(hit.hasCol) {
        // blocked by wall
        fghAlgo.consumeAction();
        return true;
        }
      const auto atkType = (ws==WeaponState::Fist) ? Anim::Attack : ani[act-FightAlgo::MV_ATTACK];
      const bool atk     = doAttack(atkType, BS_HIT);

      if(atk || mvAlgo.isSwim() || mvAlgo.isDive()) {
        // NB fix 26: atkTotalTime ends at DEF_HIT_END - the window of the combo of a weapon. A monster (and a
        // fist) has no combo: the next decision came at the end of the hit and the new attack cut the
        // animation, so the animals bit ~1.5 times faster than in Gothic. They wait for the whole animation.
        uint64_t aniTime = (ws==WeaponState::Fist ? visual.pose().animationTotalTime()
                                                  : visual.pose().atkTotalTime())+1;
        implFaiWait(aniTime);
        if(bs==BS_RUN)
          implAniWait(aniTime);
        fghAlgo.consumeAction();
        } else {
        // NB fix 291: a fighter with fists that stands in the run loop (S_FISTRUNL) after a jump back or a parry has no attack
        // from the run (no T_FISTATTACKMOVE, the Argul of Rage.mds), and the fight AI chose ATTACK again and again: the
        // creature ran in place next to the hero for a minute (nbcalls: fai=4 wr=1 wall=0). The run stops, the next attack
        // is the normal one from the stand (S_FISTATTACK).
        if(ws==WeaponState::Fist && bs==BS_RUN)
          stopWalkAnimation();
        implTurnToFai(*currentTarget,dt);
        }
      }
    else {
      // Attack action without any weapon. Can happend at weapon transition(orc shaman) - skip it.
      fghAlgo.consumeAction();
      }
    return true;
    }

  if(act==FightAlgo::MV_TURN2HIT) {
    if(!implTurnTo(*currentTarget,dt))
      fghAlgo.consumeAction();
    return true;
    }

  if(act==FightAlgo::MV_STRAFEL) {
    if(setAnim(Npc::Anim::MoveL)) {
      visual.setAnimRotate(*this,0);
      implFaiWait(visual.pose().animationTotalTime());
      fghAlgo.consumeAction();
      }
    else if(!hasAnim(Npc::Anim::MoveL)) {
      // avoid soft-locks
      visual.setAnimRotate(*this,0);
      fghAlgo.consumeAction();
      }
    return true;
    }

  if(act==FightAlgo::MV_STRAFER) {
    if(setAnim(Npc::Anim::MoveR)) {
      visual.setAnimRotate(*this,0);
      implFaiWait(visual.pose().animationTotalTime());
      fghAlgo.consumeAction();
      }
    else if(!hasAnim(Npc::Anim::MoveR)) {
      // avoid soft-locks
      visual.setAnimRotate(*this,0);
      fghAlgo.consumeAction();
      }
    return true;
    }

  if(act==FightAlgo::MV_STRAFE_E) {
    // finalize strafe
    if(!setAnim(Npc::Anim::Idle))
      return false;
    fghAlgo.consumeAction();
    return true;
    }

  // NB fix 22: WAIT->JUMPBACK promotion (too close) limited by a cooldown, so W_FOCUS={ATTACK,WAIT}
  // does not turn into a jump-back every second decision
  // (kept here, not in FightAlgo, so npc.cpp builds with the fightalgo.h of the project)
  static std::unordered_map<const Npc*,uint64_t> closeJumpTime;
  const uint64_t now       = owner.tickCount();
  const auto     cjIt      = closeJumpTime.find(this);
  const bool     cjReady   = (cjIt==closeJumpTime.end() || now>=cjIt->second+2500);
  // NB fix 28: the promotion is a trick for the monsters (a wolf that is too close); a human with a weapon
  // (Lares) jumped back instead of hitting whenever its tactic chose WAIT near the enemy
  const bool     closeJump = (act==FightAlgo::MV_WAIT && jmp && cjReady && ws==WeaponState::Fist);
  // NB fix 33: the rhythm of a scavenger in Gothic: it jumps back from the swing of the hero only after it got two
  // hits (the engine lets it decide only when its action ended and its stagger is over). OpenGothic decided every
  // 0.2 s and the scavenger jumped back already from the first swing. Until the second hit it does not jump, it
  // waits (and runs into the blade). Fix 34: every monster (a fight with fists/claws), not only FAI_SCAVENGER.
  if(act==FightAlgo::MV_JUMPBACK && !closeJump && ws==WeaponState::Fist && currentTarget->isPrehit()) {
    auto& hits = nbHitsSinceJump();
    auto  it   = hits.find(this);
    if(it==hits.end() || it->second<2) {
      fghAlgo.consumeAction();
      implFaiWait(200);
      return true;
      }
    }
  if(act==FightAlgo::MV_JUMPBACK || closeJump) {
    if(closeJump)
      closeJumpTime[this] = now;
    if(isSwim()) {
      fghAlgo.consumeAction();
      return true;
      }
    if(bodyStateMasked()==BS_PARADE) {
      fghAlgo.consumeAction();
      return true;
      }
    if(!fghAlgo.isInFocusAngle(*this, *currentTarget) && !jmp) {
      //NOTE: jump-back is ultimate defence, so better to use it only if npc face player directly
      fghAlgo.consumeAction();
      aiState.loopNextTime = owner.tickCount(); // force ZS_MM_Attack_Loop call
      return true;
      }
    if(setAnim(Npc::Anim::MoveBack)) {
      nbHitsSinceJump().erase(this);
      implFaiWait(visual.pose().animationTotalTime());
      fghAlgo.consumeAction();
      }
    return true;
    }

  if(act==FightAlgo::MV_MOVE || act==FightAlgo::MV_TURN) {
    if(currentTarget->isDown()) {
      if(setAnim(Anim::Idle))
        fghAlgo.consumeAction();
      return true;
      }

    const bool prGRange = fghAlgo.isInGRange(*this, *currentTarget, owner.script());
    const bool prWRange = fghAlgo.isInWRange(*this, *currentTarget, owner.script());
    const auto prBs     = bs;

    const float distance = qDistTo(*currentTarget);
    const float range    = float(handle().senses_range);

    // NB fix 231: the way around an obstacle to the target goes on, also when it leads farther than the senses range for a
    // while. It was dropped at the range and the creature ran straight at the target again, into the same rock, back
    // within the range, onto the way again... - in the log of 25.11 Hubaxis stood for minutes exactly 28 m (his range)
    // from a goblin and a field raider ("[AGGRO] ... out of range 2802 > 2800" hundreds of times) and did not attack.
    // Too long out of the range, the creature loses the target (tickAggroLeash).
    if(!prGRange && distance>=range*range && go2.flag==GT_Way && wayPath.last()!=nullptr &&
       currentTarget->qDistTo(wayPath.last())<range*range)
      return false;

    if(!prGRange && distance<range*range) {
      // if npc is reasonably far, we can switch to propper pathfinding
      const auto hit = owner.physic()->ray(this->collosionCenter(), currentTarget->collosionCenter());
      // NB fix 224: a target on another level (2 m) is reached along the way points too, even when it can be seen (the
      // stairwell of a tower: straight up the golem walked into the walls of the winding stair)
      const bool otherLevel = std::abs(currentTarget->position().y-position().y)>200.f;
      if(hit.hasCol || otherLevel) {
        auto near = owner.findWayPoint(currentTarget->position(), [this](const WayPoint &wp) {
          if(!currentTarget->canRayHitPoint(wp.pos))
            return false;
          return true;
          });
        // NB fix 224: not only the points in the view cone of the target: one it sees behind it, on its own level
        if(near==nullptr) {
          near = owner.findWayPoint(currentTarget->position(), [this](const WayPoint &wp) {
            return std::abs(wp.pos.y-currentTarget->position().y)<250.f && currentTarget->canRayHitPoint(wp.pos,true);
            });
          }
        // NB fix 216: a monster that stood at that way point already (the target 6-8 m away behind a rock or a corner)
        // got a path of this one point again on every tick, reached it at once and stood there in the run animation for
        // the whole fight (Smoczy zębacz: "stands 8 s, sees it 0"). AI_Attack of the original engine runs straight at the
        // target in such a case, so it does that too: when the point is near or there is no way to it.
        const float nearWp = 250.f;
        if(near!=nullptr && qDistTo(near)>nearWp*nearWp) {
          if(near!=wayPath.last()) {
            wayPath = owner.wayTo(*this,*near);
            if(wayPath.first()!=nullptr) {
              go2.set(wayPath.first(), GT_Way);
              return false;
              }
            }
          else if(go2.flag==GT_Way) {
            return false;
            }
          }
        }
      }

    if(prWRange) {
      //NOTE: bloodfly and other monsters may run to close to player otherwise
      //NOTE2: also for bloodfly we have to use 'hard-stop', to avoid trailing flight
      visual.stopWalkAnim(*this);
      //setAnim(Anim::Idle);
      implTurnToFai(*currentTarget,dt);
      } else {
      if(mvAlgo.checkLastBounce()) {
        if(implTurnToFai(*currentTarget,dt))
          return true;
        }
      setAnim(AnimationSolver::Move);
      go2.set(currentTarget, GT_Enemy);
      mvAlgo.tick(dt, MoveAlgo::FaiMove);
      go2.clear();
      wayPath.clear();
      }

    const bool isGRange = fghAlgo.isInGRange(*this, *currentTarget, owner.script());
    const bool isWRange = fghAlgo.isInWRange(*this, *currentTarget, owner.script());
    const bool isFocus  = fghAlgo.isInFocusAngle(*this, *currentTarget, 5.f);

    if((isWRange || (isGRange!=prGRange) || prBs!=bodyStateMasked()) && isFocus) {
      visual.setAnimRotate(*this, 0);
      fghAlgo.consumeAction();
      aiState.loopNextTime = owner.tickCount(); // force ZS_MM_Attack_Loop call
      implAiTick(dt);
      return true;
      }

    implAiTick(dt);
    return true;
    }

  if(act==FightAlgo::MV_WAIT) {
    implFaiWait(200);
    fghAlgo.consumeAction();
    stopWalkAnimation();
    return true;
    }

  if(act==FightAlgo::MV_WAITLONG) {
    implFaiWait(300);
    fghAlgo.consumeAction();
    stopWalkAnimation();
    return true;
    }

  if(act==FightAlgo::MV_NULL) {
    fghAlgo.consumeAction();
    stopWalkAnimation();
    return true;
    }

  return true;
  }

bool Npc::implAiTick(uint64_t dt) {
  // Note AI-action queue takes priority, test case: Vatras pray at night
  if(aiQueue.size()==0) {
    tickRoutine();
    if(aiQueue.size()>0)
      nextAiAction(aiQueue,dt);
    return false;
    }
  nextAiAction(aiQueue,dt);
  return true;
  }

void Npc::implAiWait(uint64_t dt) {
  auto w = owner.tickCount()+dt;
  if(w>waitTime)
    waitTime = w;
  }

void Npc::implAniWait(uint64_t dt) {
  auto w = owner.tickCount()+dt;
  if(w>aniWaitTime)
    aniWaitTime = w;
  }

void Npc::implFaiWait(uint64_t dt) {
  faiWaitTime          = owner.tickCount()+dt;
  aiState.loopNextTime = faiWaitTime;
  }

void Npc::implSetFightMode(const Animation::EvCount& ev) {
  const auto ws = visual.fightMode();
  if(!visual.setFightMode(ev.weaponCh))
    return;

  if(ev.weaponCh==zenkit::MdsFightMode::NONE && (ws==WeaponState::W1H || ws==WeaponState::W2H)) {
    if(auto melee = invent.currentMeleeWeapon()) {
      auto at = centerPosition();
      if(melee->handle().material==ItemMaterial::MAT_METAL)
        sfxWeapon = ::Sound(owner,::Sound::T_Regular,"UNDRAWSOUND_ME.WAV",at,2500,false); else
        sfxWeapon = ::Sound(owner,::Sound::T_Regular,"UNDRAWSOUND_WO.WAV",at,2500,false);
      sfxWeapon.play();
      }
    }
  else if(ev.weaponCh==zenkit::MdsFightMode::SINGLE_HANDED || ev.weaponCh==zenkit::MdsFightMode::DUAL_HANDED) {
    if(auto melee = invent.currentMeleeWeapon()) {
      auto at = centerPosition();
      if(melee->handle().material==ItemMaterial::MAT_METAL)
        sfxWeapon = ::Sound(owner,::Sound::T_Regular,"DRAWSOUND_ME.WAV",at,2500,false); else
        sfxWeapon = ::Sound(owner,::Sound::T_Regular,"DRAWSOUND_WO.WAV",at,2500,false);
      sfxWeapon.play();
      }
    }
  else if(ev.weaponCh==zenkit::MdsFightMode::BOW || ev.weaponCh==zenkit::MdsFightMode::CROSSBOW) {
    auto at = centerPosition();
    sfxWeapon = ::Sound(owner,::Sound::T_Regular,"DRAWSOUND_BOW",at,2500,false);
    sfxWeapon.play();
    }
  dropTorch();
  visual.stopDlgAnim(*this);
  updateWeaponSkeleton();
  }

bool Npc::implAiFlee(uint64_t dt) {
  if(currentTarget==nullptr)
    return true;

  if(isFalling())
    return true;

  auto& oth = *currentTarget;

  const WayPoint* wp      = nullptr;
  const float     maxDist = 5*100; // 5 meters

  owner.findWayPoint(position(),[&](const WayPoint& p) {
    if(p.useCounter()>0 || qDistTo(&p)>maxDist*maxDist)
      return false;
    if(p.underWater)
      return false;
    if(!canRayHitPoint(p.position() + Vec3(0,10,0),true))
      return false;
    if(wp==nullptr || oth.qDistTo(&p)>oth.qDistTo(wp))
      wp = &p;
    return false;
    });

  if(go2.flag!=GT_Flee && go2.flag!=GT_No) {
    clearGoTo();
    }

  auto anim = (go2.flag!=GT_No)?AnimationSolver::TurnType::None:AnimationSolver::TurnType::Std;
  if(wp==nullptr || oth.qDistTo(wp)<oth.qDistTo(*this)) {
    auto  dx  = oth.x-x;
    auto  dz  = oth.z-z;
    if(implTurnTo(-dx,-dz,anim,dt))
      return (go2.flag==GT_Flee);
    } else {
    auto  dx  = wp->pos.x-x;
    auto  dz  = wp->pos.z-z;
    if(implTurnTo(dx,dz,anim,dt))
      return (go2.flag==GT_Flee);
    }

  go2.setFlee();
  setAnim(Anim::Move);
  return true;
  }

bool Npc::setGoToLadder() {
  if(go2.wp==nullptr || go2.wp!=wayPath.first())
    return false;
  auto inter = go2.wp->ladder;
  if(inter==nullptr)
    return false;
  auto pos   = inter->nearestPoint(*this);
  if(MoveAlgo::isClose(*this,pos,MAX_AI_USE_DISTANCE)) {
    if(!inter->isAvailable())
      setAnim(AnimationSolver::Idle);
    else if(setInteraction(inter))
      wayPath.pop();
    return true;
    }
  return false;
  }

void Npc::commitDamage() {
  if(currentTarget==nullptr)
    return;
  if(!fghAlgo.isInAttackRange(*this,*currentTarget,owner.script()))
    return;
  if(!fghAlgo.isInFocusAngle(*this,*currentTarget))
    return;
  currentTarget->takeDamage(*this,nullptr);
  }

bool Npc::nbKeepsTarget(const Npc& other) const {
  // NB fix 259: a companion of the hero (AIV_PARTYMEMBER) that fights one target keeps it: the blows of the others do not
  // go to the assessment of the damage of the scripts (it changes the target and restarts the attack), so against two
  // snappers or three bandits he finishes the first one and takes the next after it. The target must be alive and near,
  // a stale target of a fight that is over does not count
  constexpr size_t AIV_PARTYMEMBER = 15;
  if(isPlayer() || hnpc->aivar[AIV_PARTYMEMBER]==0 || owner.script().nbIsSummon(*this))   // the summons keep their own AI (fix 81, 253)
    return false;
  if(currentTarget==nullptr || currentTarget==&other || currentTarget->isDown())
    return false;
  const float dx = currentTarget->x-x, dz = currentTarget->z-z;
  return dx*dx+dz*dz<=1200.f*1200.f;
  }

bool Npc::nbReactToHit(const Npc& other) {
  // NB fix 152: see takeDamage. The player decides by himself; a character without a target reacts as before
  if(isPlayer())
    return true;
  if(currentTarget!=nullptr && currentTarget!=&other && !currentTarget->isDown())
    return false;
  static std::unordered_map<const Npc*,uint64_t> lastReact;
  if(lastReact.size()>4096)
    lastReact.clear();
  const uint64_t now = owner.tickCount();
  auto it = lastReact.find(this);
  if(it!=lastReact.end() && now<it->second+1500)
    return false;
  lastReact[this] = now;
  return true;
  }

void Npc::takeDamage(Npc &other, const Bullet* b) {
  if(isDown())
    return;

  assert(b==nullptr || !b->isSpell());
  const auto& pose    = visual.pose();
  const bool  isJumpb = pose.isJumpBack(owner.tickCount()) && fghAlgo.isInJumpBackAngle(*this,other);
  const bool  isBlock = (!other.isMonster() || other.inventory().activeWeapon()!=nullptr) &&
                         fghAlgo.isInFocusAngle(*this,other) &&
                         pose.isDefence(owner.tickCount());

  lastHit = &other;
  if(!isPlayer())
    setOther(&other);
  // The witnesses (B_AssessFightSound) help a friend who fights for a serious reason: the reason is the variable AIV_ATTACKREASON of the attacker.
  // The scripts keep it for the characters that they control, the hero has none: a stale value (it was AR_GuildEnemy in a save) sent his friends
  // (the dragon hunters) against the character that he hit.
  if(other.isPlayer() && !isPlayer()) {
    const int stale = owner.script().clearHeroAttackReason(other);
    Log::d("[fight] the hero hits ",displayName(),": guild of the hero ",other.handle().guild,", guild of the victim ",handle().guild,
           stale!=0 ? ", the stale AIV_ATTACKREASON of the hero is cleared: " : "", stale!=0 ? stale : 0);
    }
  owner.sendPassivePerc(*this,other,*this,PERC_ASSESSFIGHTSOUND);

  if(!(isBlock || isJumpb) || b!=nullptr) {
    takeDamage(other,b,COLL_DOEVERYTHING,0,false);
    if(b==nullptr && nbSplashPct==0)
      owner.script().nbSplash(*this,other);   // NB fix 106: the blow hits the characters next to the target
    } else {
    if(invent.activeWeapon()!=nullptr)
      visual.emitBlockEffect(*this,other);
    }
  }

void Npc::takeDamage(Npc& other, const Bullet* b, const VisualFx* vfx, int32_t splId) {
  if(isDown())
    return;

  lastHitSpell = splId;
  lastHit      = &other;
  if(!isPlayer())
    setOther(&other);

  CollideMask bMask = owner.script().canNpcCollideWithSpell(*this,&other,splId);
  if(bMask!=COLL_DONOTHING)
    Effect::onCollide(owner,vfx,position(),this,&other,splId);
  takeDamage(other,b,bMask,splId,true);
  }

void Npc::takeDamage(Npc& other, const Bullet* b, const CollideMask bMask, int32_t splId, bool isSpell, const DamageCalculator::Damage* custom) {
  float a  = angleDir(other.x-x,other.z-z);
  float da = a-angle;
  if(std::cos(da*M_PI/180.0)<0)
    lastHitType='A'; else
    lastHitType='B';

  DamageCalculator::Damage dmg={};
  DamageCalculator::Val    hitResult;
  SpellCategory            splCat     = SpellCategory::SPELL_BAD;
  bool                     dontKill   = ((b==nullptr && splId==0) || (bMask & COLL_DONTKILL)) && (!isSwim());
  int32_t                  damageType = DamageCalculator::damageTypeMask(other);

  if(custom!=nullptr) {
    // the damage of an effect of a script (the fireball of the Sleeper): it kills, it does not knock out
    dontKill   = false;
    dmg        = *custom;
    damageType = 0;
    for(size_t i=0; i<zenkit::DamageType::NUM; ++i)
      if(dmg[i]!=0)
        damageType |= (1<<i);
    }
  else if(isSpell) {
    auto& spl  = owner.script().spellDesc(splId);
    splCat     = SpellCategory(spl.spell_type);
    damageType = spl.damage_type;
    for(size_t i=0; i<zenkit::DamageType::NUM; ++i)
      if((damageType&(1<<i))!=0)
        dmg[i] = spl.damage_per_level;
    }

  if(!isSpell || splCat==SpellCategory::SPELL_BAD) {
    if(!nbKeepsTarget(other))   // NB fix 259
      perceptionProcess(other,this,0,PERC_ASSESSDAMAGE);
    // NB fix 152: the reaction of the fight AI to a hit (the plan is dropped, the next move from MY_W_STRAFE - a step
    // aside, a parade) came at every blow. Two or three monsters bite in turns, so a character (a companion against
    // two snappers) only stepped aside and turned between them and never hit back. The reaction is for the blow of
    // its own target, and at most once in 1.5 s; the blows of the others do not break the attack on the target
    if(nbReactToHit(other)) {
      fghAlgo.onTakeHit();
      implFaiWait(0);
      }
    }

  // mods of Ikarus and LeGo hook oCNpc::OnDamage: they take the armor into account and may forbid to kill
  if(b!=nullptr)
    dmg = b->damage();
  else if(!isSpell)
    for(size_t i=0; i<zenkit::DamageType::NUM; ++i)
      dmg[i] = other.handle().damage[i];
  auto dmaDamage = owner.script().dmaDamageBegin(*this,other,isSpell,splId,b!=nullptr && !isSpell,dontKill,dmg);
  dontKill       = dmaDamage.dontKill;
  if(isSpell)
    dmg = dmaDamage.damage;
  hitResult = DamageCalculator::damageValue(other,*this,b,isSpell,dmg,bMask);
  owner.script().dmaDamageEnd(*this,dmaDamage);
  dontKill = dmaDamage.dontKill;
  // NB fix 106: the damage of New Balance (RX_CallDamage: the bonuses and the effects of the weapons of the hero - fire,
  // poison, the special weapons) and the splash (a part of the blow for the characters next to the target)
  if(hitResult.hasHit) {
    if(nbSplashPct>0)
      hitResult.value = std::max(1,hitResult.value*nbSplashPct/100);
    if(other.isPlayer() && !isPlayer())
      hitResult.value = std::max(0,hitResult.value+owner.script().nbCallDamage(*this,other,isSpell,splId,nbSplashPct>0));
    }
  // NB fix 317: the dodge of the hero (the armor, the skill Unik): the blow does nothing, no stumble, no blood
  if(hitResult.hasHit && hitResult.value>0 && isPlayer() && other.isPlayer()==false && owner.script().nbHeroDodge(*this,damageType)) {
    hitResult.hasHit = false;
    hitResult.value  = 0;
    }
  // NB fix 164: the potion against the next blow takes it away
  if(hitResult.hasHit && hitResult.value>0 && isPlayer() && owner.script().nbNextHitIgnore(*this))
    hitResult.value = 0;
  if(!isSpell && !isDown() && hitResult.hasHit) {
    owner.addWeaponHitEffect(other,b,*this).play();
    if(hitResult.value>0)
      emitBloodFx(owner,*this,&other,false);
    }

  if(isDown()) {
    onNoHealth(dontKill,HS_NoSound);
    return;
    }

  // NB fix 83: the stagger of New Balance (RX_ApplyStagger): whether this blow interrupts the character, before the stumble
  if(hitResult.hasHit)
    owner.script().nbBeforeHit(*this,other);

  if(hitResult.hasHit) {
    ++nbHitsSinceJump()[this];   // NB fix 33
    auto state = bodyStateMasked();
    if(other.isPlayer() && !isPlayer() && !(interactive()==nullptr && ((state&BS_FLAG_INTERRUPTABLE)!=BS_NONE || state==BS_RUN || state==BS_NONE))) {
      std::string w = "HIT not-interruptable-bodystate body=" + std::to_string(int(state)) +
                      " override=" + std::to_string(int(hnpc->bodystate_interruptable_override)) +
                      " attackAnim=" + std::to_string(int(isAttackAnim())) + owner.script().nbHitInfo(*this);
      NbCalls::event(w.c_str(),std::string(displayName()));
      }
    const bool forced = (hnpc->bodystate_interruptable_override!=0) && owner.script().nbForcedStagger(*this);   // NB fix 333
    if(interactive()==nullptr && ((state&BS_FLAG_INTERRUPTABLE)!=BS_NONE || state==BS_RUN || state==BS_NONE || forced)) {
      //NONE/RUN requires for monsters like waran
      const bool noInter = (hnpc->bodystate_interruptable_override!=0) && !forced;
      if(!noInter) {
        //NOTE: kepp rotation animation: this results in more accurate fight with trolls
        // visual.setAnimRotate(*this,0);
        visual.interrupt(); // TODO: put down in pipeline, at Pose and merge with setAnimAngGet
        }

      // NB fix 332: the log of a blow of the hero (nbcalls.cfg): whether it interrupted the character (the stunlock of the PC)
      if(other.isPlayer() && !isPlayer()) {
        std::string w = "HIT override=" + std::to_string(int(hnpc->bodystate_interruptable_override)) +
                        " body=" + std::to_string(int(state)) + " interrupted=" + std::to_string(int(!noInter)) +
                        " stumble=" + std::to_string(int((damageType & (1<<zenkit::DamageType::FLY))==0 && !noInter)) +
                        " attackAnim=" + std::to_string(int(isAttackAnim())) + owner.script().nbHitInfo(*this);
        NbCalls::event(w.c_str(),std::string(displayName()));
        }

      // NB fix 188: C_NPC.bodystate_interruptable_override - a blow does not interrupt the character at all, the stumble
      // too (the bosses of New Balance: Im'Arah stumbled at each spell of the hero and could not cast his own)
      if((damageType & (1<<zenkit::DamageType::FLY))==0 && !noInter) {
        setAnimAngGet(lastHitType=='A' ? Anim::StumbleA  : Anim::StumbleB);
        nbBlowStats()[this].stumbles++;   // NB fix 204
        }
      }
    }
  if(hitResult.hasHit) {
    // NB fix 204: for [idle]
    nbBlowStats()[this].taken++;
    nbBlowStats()[&other].given++;
    }

  // throw enemy
  // NB fix 237: not a character with C_NPC.bodystate_interruptable_override (the bosses of New Balance) - a blow does not
  // interrupt it, being thrown is the strongest interruption of all: every blow of the stone golems (blunt + fly) threw
  // Zeld to the ground, in the log he lay or fell in 150 of 330 lines of [fight] and cast 7 times in 5 minutes
  if(hitResult.hasHit && (damageType & (1<<zenkit::DamageType::FLY)) && hnpc->bodystate_interruptable_override==0) {
    mvAlgo.accessDamFly(x-other.x, z-other.z, lastHitType);
    }

  if(hitResult.value>0) {
    currentOther = &other;
    CombatFx::inst().onHit(*this,other,hitResult.value);
    changeAttribute(ATR_HITPOINTS,-hitResult.value,dontKill);
    owner.script().nbOnDamage(*this,other);   // NB fix 82: the music of the bosses
    owner.script().nbSummonHitBy(*this,other);   // NB fix 198

    if(bMask&(COLL_APPLYVICTIMSTATE|COLL_DOEVERYTHING)) {
      owner.sendPassivePerc(*this,other,*this,PERC_ASSESSOTHERSDAMAGE);
      if(isUnconscious()){
        owner.sendPassivePerc(*this,other,*this,PERC_ASSESSDEFEAT);
        }
      else if(isDead()) {
        owner.sendPassivePerc(*this,other,*this,PERC_ASSESSMURDER);
        }
      else {
        if(owner.script().rand(2)==0) {
          emitSoundSVM("SVM_%d_AARGH");
          }
        }
      }
    }
  }

void Npc::takeFallDamage(const Vec3& fallSpeed) {
  owner.script().dmaFallDamage(*this);
  if(bodyStateMasked()==BS_FALL) {
    if(!isFallingDeep()) {
      // small fall
      setAnim(Anim::Idle);
      } else {
      const float a  = angleDir(-fallSpeed.x,-fallSpeed.z);
      const float da = a-angle;
      if(std::cos(da*M_PI/180.0)<0 || Vec2(fallSpeed.x,fallSpeed.z).length()<0.1f)
        lastHitType='A'; else
        lastHitType='B';
      setAnim(lastHitType=='A' ? Anim::FallenA : Anim::FallenB);
      }
    }
  // only the vertical speed counts: the speed of a run or a jump forward made a small drop look like a high one
  auto dmg = DamageCalculator::damageFall(*this,std::abs(fallSpeed.y));
  if(!dmg.hasHit)
    return;
  int32_t hp = attribute(ATR_HITPOINTS);
  if(hp>dmg.value) {
    emitSoundSVM("SVM_%d_AARGH");
    clearState(true);
    }
  changeAttribute(ATR_HITPOINTS,-dmg.value,false);
  }

void Npc::takeDrownDamage() {
  changeAttribute(Attribute::ATR_HITPOINTS, -attribute(Attribute::ATR_HITPOINTSMAX), false);
  }

Npc *Npc::updateNearestEnemy() {
  if(aiPolicy!=NpcProcessPolicy::AiNormal)
    return nullptr;

  Npc*  ret  = nullptr;
  float dist = std::numeric_limits<float>::max();
  if(nearestEnemy!=nullptr &&
     (!nearestEnemy->isDown() && canSenseNpc(*nearestEnemy,true)!=SensesBit::SENSE_NONE) &&
     owner.script().dmaEnemyCandidate(*this,*nearestEnemy)) {
    ret  = nearestEnemy;
    dist = qDistTo(*ret);
    }

  owner.detectNpcNear([this,&ret,&dist](Npc& n){
    if(!isEnemy(n) || n.isDown() || &n==this)
      return;

    float d = qDistTo(n);
    if(d<dist && canSenseNpc(n,true)!=SensesBit::SENSE_NONE && owner.script().dmaEnemyCandidate(*this,n)) {
      ret  = &n;
      dist = d;
      }
    });
  nearestEnemy = ret;
  return nearestEnemy;
  }

Npc* Npc::updateNearestBody() {
  if(aiPolicy!=NpcProcessPolicy::AiNormal)
    return nullptr;

  Npc*  ret  = nullptr;
  float dist = std::numeric_limits<float>::max();

  owner.detectNpcNear([this,&ret,&dist](Npc& n){
    if(!n.isDead())
      return;

    float d = qDistTo(n);
    if(d<dist && canSenseNpc(n,true)!=SensesBit::SENSE_NONE) {
      ret  = &n;
      dist = d;
      }
    });
  return ret;
  }

void Npc::tickTimedEvt(Animation::EvCount& ev) {
  if(ev.timed.empty())
    return;

  std::sort(ev.timed.begin(),ev.timed.end(),[](const Animation::EvTimed& a,const Animation::EvTimed& b){
    return a.time<b.time;
    });

  // https://auronen.cokoliv.eu/gmc/zengin/anims/events/
  for(auto& i:ev.timed) {
    switch(i.def) {
      case zenkit::MdsEventType::ITEM_CREATE: {
        if(auto it = invent.addItem(i.item,1,world())) {
          invent.putToSlot(*this,it->clsId(),i.slot[0]);
          }
        break;
        }
      case zenkit::MdsEventType::ITEM_INSERT: {
        invent.putCurrentToSlot(*this,i.slot[0]);
        break;
        }
      case zenkit::MdsEventType::ITEM_REMOVE:
      case zenkit::MdsEventType::ITEM_DESTROY: {
        invent.clearSlot(*this, "", i.def != zenkit::MdsEventType::ITEM_REMOVE);
        break;
        }
      case zenkit::MdsEventType::ITEM_PLACE: {
        if(currentInteract!=nullptr)
          Inventory::moveItem(*this, invent, *currentInteract);
        break;
        }
      case zenkit::MdsEventType::ITEM_EXCHANGE: {
        if(!invent.clearSlot(*this,i.slot[0],true)) {
          // fallback for cooking animations
          invent.putCurrentToSlot(*this,i.slot[0]);
          invent.clearSlot(*this,"",true);
          }
        if(auto it = invent.addItem(i.item,1,world())) {
          invent.putToSlot(*this,it->clsId(),i.slot[0]);
          }
        break;
        }
      case zenkit::MdsEventType::SET_FIGHT_MODE:
        break;
      case zenkit::MdsEventType::MUNITION_PLACE: {
        auto active=invent.activeWeapon();
        if(active!=nullptr) {
          const int32_t munition = active->handle().munition;
          invent.putAmmunition(*this,uint32_t(munition),i.slot[0]);
          }
        break;
        }
      case zenkit::MdsEventType::MUNITION_REMOVE: {
        invent.putAmmunition(*this,0,"");
        break;
        }
      case zenkit::MdsEventType::TORCH_DRAW:
        setTorch(true);
        break;
      case zenkit::MdsEventType::TORCH_INVENTORY:
        processDefInvTorch();
        break;
      case zenkit::MdsEventType::TORCH_DROP:
        dropTorch();
        break;
      case zenkit::MdsEventType::SOUND_DRAW:
        break;
      case zenkit::MdsEventType::SOUND_UNDRAW:
        break;
      case zenkit::MdsEventType::MESH_SWAP:
        break;
      case zenkit::MdsEventType::HIT_LIMB:
        break;
      case zenkit::MdsEventType::HIT_DIRECTION:
        break;
      case zenkit::MdsEventType::DAMAGE_MULTIPLIER:
        break;
      case zenkit::MdsEventType::PARRY_FRAME:
        break;
      case zenkit::MdsEventType::OPTIMAL_FRAME:
        break;
      case zenkit::MdsEventType::HIT_END:
        break;
      case zenkit::MdsEventType::COMBO_WINDOW:
        break;
      case zenkit::MdsEventType::UNKNOWN:
        break;
      }
    }
  }

void Npc::tickRegen(int32_t& v, const int32_t max, const int32_t chg, const uint64_t dt) {
  uint64_t tick = owner.tickCount();
  if(tick<dt || chg==0)
    return;
  int32_t time0 = int32_t(tick%1000);
  int32_t time1 = time0+int32_t(dt);

  int32_t val0 = (time0*chg)/1000;
  int32_t val1 = (time1*chg)/1000;

  int32_t nextV = std::max(0,std::min(v+val1-val0,max));
  if(v!=nextV) {
    v = nextV;
    // check health, in case of negative chg
    checkHealth(true,false);
    }
  }

void Npc::setPuppet(bool on) {
  if(puppet==on)
    return;
  puppet      = on;
  puppetPrev  = position();
  puppetRemoteAnim = false;
  puppetSpeed = 0;
  if(on) {
    // what the character was doing is dropped
    aiQueue.clear();
    aiQueueOverlay.clear();
    clearGoTo();
    mvAlgo.clearSpeed();
    }
  }

std::vector<Npc::AnimLayer> Npc::animationLayers() const {
  std::vector<Pose::LayerInfo> info;
  visual.pose().layerInfo(info,owner.tickCount());

  std::vector<AnimLayer> ret;
  for(auto& i:info) {
    if(i.seq==nullptr)
      continue;
    AnimLayer l;
    l.name    = i.seq->name;
    l.elapsed = i.elapsed;
    l.comb    = i.comb;
    l.bs      = uint32_t(i.bs);
    ret.push_back(std::move(l));
    }
  return ret;
  }

size_t Npc::setPuppetAnimation(const std::vector<AnimLayer>& layers) {
  if(!puppet)
    return 0;
  std::vector<MdlVisual::RemoteLayer> set;
  for(auto& l:layers) {
    MdlVisual::RemoteLayer r;
    r.name    = l.name;
    r.elapsed = l.elapsed;
    r.comb    = l.comb;
    r.bs      = l.bs;
    set.push_back(std::move(r));
    }
  const size_t n = set.empty() ? 0 : visual.setRemoteLayers(set,owner.tickCount());
  puppetRemoteAnim = n>0;
  return n;
  }

std::vector<std::string> Npc::overlayNames() const {
  return visual.overlayNames();
  }

/// A puppet has the overlays of its owner: the missing ones are added, the others are taken off
void Npc::setPuppetOverlays(const std::vector<std::string>& names) {
  if(!puppet)
    return;
  const auto have = visual.overlayNames();
  for(auto& h:have) {
    if(std::find(names.begin(),names.end(),h)==names.end())
      delOverlay(h);
    }
  for(auto& n:names) {
    if(std::find(have.begin(),have.end(),n)==have.end())
      addOverlay(n,0);
    }
  }

size_t Npc::armorInstance() {
  if(auto a = invent.currentArmor())
    return a->clsId();
  return size_t(-1);
  }

void Npc::setPuppetArmor(size_t item) {
  if(!puppet || armorInstance()==item)
    return;
  if(item==size_t(-1)) {
    invent.unequipArmor(owner.script(),*this);
    return;
    }
  if(invent.itemCount(item)==0)
    addItem(item,1);
  invent.equipArmor(int32_t(item),*this);
  }

size_t Npc::meleeWeaponInstance() {
  if(auto w = invent.currentMeleeWeapon())
    return w->clsId();
  return size_t(-1);
  }

void Npc::setPuppetWeapon(WeaponState ws, size_t item) {
  if(!puppet || ws==visual.fightMode())
    return;
  switch(ws) {
    case WeaponState::NoWeapon:
      invent.switchActiveWeapon(*this,Item::NSLOT);
      if(visual.setToFightMode(ws))
        updateWeaponSkeleton();
      break;
    case WeaponState::Fist:
      setToFistMode();
      break;
    case WeaponState::W1H:
    case WeaponState::W2H:
      if(item!=size_t(-1)) {
        setToFightMode(item);
        break;
        }
      if(visual.setToFightMode(ws))
        updateWeaponSkeleton();
      break;
    default:
      if(visual.setToFightMode(ws))
        updateWeaponSkeleton();
      break;
    }
  }

void Npc::hurtBy(Npc& other, int32_t dmg) {
  if(isDown() || dmg<=0 || puppet)
    return;

  // as the hit of a player: the character turns to the attacker, the script of it decides what to do, and it stumbles
  const float a  = angleDir(other.x-x,other.z-z);
  const float da = a-angle;
  lastHitType = std::cos(da*M_PI/180.0)<0 ? 'A' : 'B';
  lastHit     = &other;
  if(!isPlayer())
    setOther(&other);
  owner.sendPassivePerc(*this,other,*this,PERC_ASSESSFIGHTSOUND);
  if(!nbKeepsTarget(other))   // NB fix 259
    perceptionProcess(other,this,0,PERC_ASSESSDAMAGE);
  if(nbReactToHit(other)) {   // NB fix 152
    fghAlgo.onTakeHit();
    implFaiWait(0);
    }

  const auto state = bodyStateMasked();
  if(interactive()==nullptr && ((state&BS_FLAG_INTERRUPTABLE)!=BS_NONE || state==BS_RUN || state==BS_NONE)) {
    visual.interrupt();
    setAnimAngGet(lastHitType=='A' ? Anim::StumbleA : Anim::StumbleB);
    }

  currentOther = &other;
  // NB fix 243: the special attacks of the bosses (Im'Arah's wave) kill the hero as the plugin does; knocked out (1 life, "down")
  // he was only for a character, and the hero lay with 1 life while the boss walked away
  changeAttribute(ATR_HITPOINTS,-dmg,!isPlayer());
  }

int32_t Npc::takePuppetDamage() {
  const int32_t ret = puppetDamage;
  puppetDamage = 0;
  return ret;
  }

void Npc::nbSetBaseFightAnims(bool v) {
  visual.nbSetBaseFightAnims(v);
  }

void Npc::nbRevive() {
  if(!isDead())
    return;
  clearAiQueue();
  clearState(true);
  hnpc->attribute[ATR_HITPOINTS] = std::max(1,attribute(ATR_HITPOINTSMAX));
  physic.setEnable(true);
  setAnim(Anim::Idle);
  }

void Npc::puppetSetHealth(int32_t hp) {
  const int32_t cur = attribute(ATR_HITPOINTS);
  hp = std::max(0,std::min(hp,attribute(ATR_HITPOINTSMAX)));
  if(hp==cur)
    return;
  const bool prev = puppetApply;
  puppetApply = true;
  // a character that is unconscious dies only if the unconscious are not spared
  changeAttribute(ATR_HITPOINTS,hp-cur,hp>0);
  puppetApply = prev;
  }

size_t Npc::rangedWeaponInstance() {
  if(auto w = invent.currentRangedWeapon())
    return w->clsId();
  return size_t(-1);
  }

void Npc::setPuppetEquipment(size_t melee, size_t ranged) {
  if(!puppet)
    return;
  for(size_t cls:{melee,ranged}) {
    if(cls==size_t(-1))
      continue;
    if(invent.itemCount(cls)==0)
      addItem(cls,1);
    invent.equip(cls,*this,true);
    }
  updateWeaponSkeleton();
  }

bool Npc::takePuppetInteraction() {
  const bool ret = puppetInteract;
  puppetInteract = false;
  return ret;
  }

bool Npc::takePuppetFinish() {
  const bool ret = puppetFinish;
  puppetFinish = false;
  return ret;
  }

void Npc::finishOff() {
  if(isDead())
    return;
  hnpc->attribute[ATR_HITPOINTS] = 0;
  checkHealth(true,false);
  }

void Npc::setPuppetUnconscious(bool on) {
  if(!puppet || isDead())
    return;
  if(on && !isUnconscious()) {
    onNoHealth(false,HS_NoSound);
    } else
  if(!on && isUnconscious()) {
    clearState(true);
    }
  }

/// The developer tools: knock out any character (the player too) as a hit of a human would, and wake him up
void Npc::debugUnconscious(bool on) {
  if(isDead())
    return;
  if(on && !isUnconscious()) {
    onNoHealth(false,HS_NoSound);
    } else
  if(!on) {
    // the character stays lying after the state is gone: the queue gets him up
    clearState(true);
    clearAiQueue();
    aiPush(AiQueue::aiStandupQuick());
    }
  }

/// The mod moves the character, so the speed is taken from the movement and the animation follows it
void Npc::tickPuppet(uint64_t dt) {
  // perceptions can still push orders, nobody executes them. Not the ones of a talk that a player has started:
  // the mod is about to give the character back to the game, and the talk is in the queue.
  if(!puppetInteract) {
    aiQueue.clear();
    aiQueueOverlay.clear();
    }

  const auto  pos = position();
  const float dx  = pos.x-puppetPrev.x;
  const float dz  = pos.z-puppetPrev.z;
  puppetPrev = pos;

  const float speed = dt>0 ? std::sqrt(dx*dx+dz*dz)*1000.f/float(dt) : 0.f;
  puppetSpeed = puppetSpeed*0.8f + speed*0.2f;
  if(isDead() || isUnconscious())
    return;

  // the owner tells what to play, the movement is only for the characters that he has not told about
  if(puppetRemoteAnim)
    return;

  if(puppetSpeed>40.f) {
    setWalkMode(puppetSpeed>260.f ? WalkBit::WM_Run : WalkBit::WM_Walk);
    setAnim(AnimationSolver::Move);
    } else {
    setAnim(AnimationSolver::Idle);
    }
  }

void Npc::tickAnimationTags() {
  Animation::EvCount ev;
  const bool hasEvents = visual.processEvents(owner,lastEventTime,ev);
  visual.processLayers(owner);
  visual.setNpcEffect(owner,*this,hnpc->effect,hnpc->flags);
  if(!hasEvents)
    return;

  for(auto& i:ev.morph)
    visual.startMMAnim(*this,i.anim,i.node);
  if(ev.groundSounds>0 && isPlayer() && bodyStateMasked()!=BodyState::BS_SNEAK)
    world().sendImmediatePerc(*this,*this,*this,PERC_ASSESSQUIETSOUND);
  if(ev.def_opt_frame>0)
    commitDamage();
  implSetFightMode(ev);
  tickTimedEvt(ev);
  }

void Npc::tick(uint64_t dt) {
  if(nbRoutineLost) {
    // NB fix 209
    nbRoutineLost = false;
    if(hnpc->daily_routine>0 && !isPlayer()) {
      Log::i("[save] ",displayName()," gets the routine again: a state of it is not in the scripts now");
      excRoutine(size_t(hnpc->daily_routine));
      }
    }
  {
    // NB fix 98: QUICK speeds up the animations of the player
    float scale = 1.f;
    if(auto* effects = owner.globalFx())
      scale = effects->modelTimeScale(*this);
    if(isPlayer())
      scale *= nbQuickSpeed;
    scale *= nbSpeed;   // NB fix 101
    scale *= nbAuraScale();   // NB fix 227: the auras of the necromancer
    if(nbFrozen())
      scale = 0.001f;   // NB fix 217: AST_FreezeNpc - the animation stands still
    visual.pose().setTimeScale(scale,owner.tickCount());
  }
  static bool dbg = false;
  static int  kId = 432;
  if(dbg && !isPlayer() && hnpc->id!=kId)
    return;

  assert(go2.flag!=GoToHint::GT_Enemy && go2.flag!=GoToHint::GT_EnemyG);

  // NB fix 260: the smear after a blade in a blow (a human with a melee weapon in the hand)
  {
  const auto ws = weaponState();
  visual.nbSwing(owner,isAttackAnim() && (ws==WeaponState::W1H || ws==WeaponState::W2H) && !isMonster());
  }

  tickAnimationTags();

  if(!visual.pose().hasAnim())
    setAnim(AnimationSolver::Idle);

  if(puppet) {
    tickPuppet(dt);
    return;
    }

  if(!randomAni.empty() && !isDead())
    tickRandomAni();

  tickAggroLeash();
  tickEffectHits();
  nbWatchIdle();   // NB fix 201

  if(compatDiveLimit>=0) {
    // Gothic counts remaining milliseconds down under water, and refills them
    // at twice that rate outside it. CoM's Dive10 buff writes 30000/31000 every
    // second; keep those values independent of the movement animation clock.
    const int64_t step = int64_t(std::min<uint64_t>(dt,INT32_MAX));
    const int64_t left = int64_t(compatDiveRemaining) + (isDive() ? -step : 2*step);
    compatDiveRemaining = int32_t(isDive() ? std::max<int64_t>(left,INT32_MIN)
                                         : std::min<int64_t>(left,compatDiveLimit));
    }
  if(isDive()) {
    int32_t  v  = diveTimeLimit();
    int32_t  t  = diveTime();
    if(v>=0 && t>v+int(dt)) {
      int tickSz = world().script().npcDamDiveTime();
      if(tickSz>0) {
        t-=v;
        int dmg = t/tickSz - (t-int(dt))/tickSz;
        if(dmg>0) {
          lastHit = nullptr;
          changeAttribute(ATR_HITPOINTS,-dmg,false);
          }
        }
      }
    }

  nextAiAction(aiQueueOverlay,dt);

  if(tickCast(dt))
    return;

  if(!isDead()) {
    tickRegen(hnpc->attribute[ATR_HITPOINTS],hnpc->attribute[ATR_HITPOINTSMAX],
              hnpc->attribute[ATR_REGENERATEHP],dt);
    tickRegen(hnpc->attribute[ATR_MANA],hnpc->attribute[ATR_MANAMAX],
              hnpc->attribute[ATR_REGENERATEMANA],dt);
    }

  if(nbFrozen() && !isPlayer()) {
    // NB fix 217: AST_FreezeNpc (the ice arrows, the frost weapons) - no step, no blow, no command of the AI until it thaws
    mvAlgo.tick(dt,MoveAlgo::WaitMove);
    return;
    }

  if(waitTime>=owner.tickCount() || aniWaitTime>=owner.tickCount() || outWaitTime>owner.tickCount()) {
    if(!isPlayer() && go2.flag!=GT_Flee && faiWaitTime<owner.tickCount() && currentTarget!=nullptr) {
      implTurnToFai(*currentTarget,dt);
      }
    mvAlgo.tick(dt,MoveAlgo::WaitMove);
    return;
    }

  if(!isDown()) {
    implLookAtNpc(dt);
    implLookAtWp(dt);

    if(implAttack(dt))
      return;

    if(implGoTo(dt)) {
      if(go2.flag==GT_Flee)
        implAiTick(dt);
      return;
      }
    }

  mvAlgo.tick(dt);
  implAiTick(dt);
  }

bool Npc::prepareTurn() {
  const auto st = bodyStateMasked();
  if(interactive()==nullptr && (st==BS_WALK || st==BS_SNEAK)) {
    visual.stopWalkAnim(*this);
    setAnimRotate(0);
    return false;
    }
  if(interactive()==nullptr) {
    visual.stopWalkAnim(*this);
    visual.stopDlgAnim(*this);
    }
  return true;
  }

void Npc::nextAiAction(AiQueue& queue, uint64_t dt) {
  if(isInAir())
    return;
  if(queue.size()==0)
    return;
  auto act = queue.pop();
  ++nbAiPops;   // NB fix 222: the STUCK line of the log - the queue was taken, not stuck
  switch(act.act) {
    case AI_None: break;
    case AI_LookAtNpc:{
      currentLookAt=nullptr;
      currentLookAtNpc=act.target;
      break;
      }
    case AI_LookAt:{
      currentLookAtNpc=nullptr;
      currentLookAt=act.point;
      break;
      }
    case AI_TurnAway: {
      if(!prepareTurn()) {
        queue.pushFront(std::move(act));
        break;
        }
      if(act.target!=nullptr && implTurnAway(*act.target,dt)) {
        queue.pushFront(std::move(act));
        break;
        }
      break;
      }
    case AI_TurnToNpc: {
      if(!prepareTurn()) {
        queue.pushFront(std::move(act));
        break;
        }
      if(act.target!=nullptr && implTurnTo(*act.target,dt)) {
        queue.pushFront(std::move(act));
        break;
        }
      // Not looking quite correct in dialogs, when npc turns around
      // Example: Esteban dialog
      // currentLookAt    = nullptr;
      // currentLookAtNpc = nullptr;
      break;
      }
    case AI_WhirlToNpc: {
      if(!prepareTurn()) {
        queue.pushFront(std::move(act));
        break;
        }
      if(act.target!=nullptr && implWhirlTo(*act.target,dt)) {
        queue.pushFront(std::move(act));
        break;
        }
      break;
      }
    case AI_GoToNpc:
      if(!setInteraction(nullptr)) {
        queue.pushFront(std::move(act));
        break;
        }
      attachToPoint(nullptr);
      go2.set(act.target);
      wayPath.clear();
      break;
    case AI_GoToNextFp: {
      if(!setInteraction(nullptr)) {
        queue.pushFront(std::move(act));
        break;
        }
      auto fp = owner.findNextFreePoint(*this,act.s0);
      if(fp!=nullptr) {
        attachToPoint(fp);
        go2.set(fp,GoToHint::GT_NextFp);
        wayPath.clear();
        }
      break;
      }
    case AI_GoToPoint: {
      if(isInAir() || !setInteraction(nullptr)) {
        queue.pushFront(std::move(act));
        break;
        }
      if(wayPath.last()!=act.point) {
        wayPath     = owner.wayTo(*this,*act.point);
        auto wpoint = wayPath.pop();

        if(wpoint!=nullptr) {
          go2.set(wpoint);
          attachToPoint(wpoint);
          } else
        if(owner.script().hasDma() && !MoveAlgo::isClose(*this,*act.point)) {
          // the way net has no path (the points of a scene on a ship are not connected): the scene of a mod still needs the character
          // at the point, so he walks to it straight
          Log::d("[",displayName().data(),"] AI_GotoWP: no path to '",act.point->name,"', goes straight");
          go2.set(act.point);
          attachToPoint(act.point);
          } else {
          attachToPoint(act.point);
          clearGoTo();
          }
        }
      break;
      }
    case AI_StopLookAt:
      currentLookAtNpc=nullptr;
      currentLookAt=nullptr;
      visual.setHeadRotation(0,0);
      break;
    case AI_RemoveWeapon:
      if(!isDead()) {
        if(closeWeapon(false)) {
          stopWalkAnimation();
          }
        else if(isMonster() && !isPlayer()) {
          // the monsters have no animation to put the weapon away (a wolf in the fist mode, a goblin with its club):
          // without it, AI_RemoveWeapon stays in the queue for ever and blocks everything after it
          // (ZS_MM_AllScheduler of Returning NB: AI_RemoveWeapon + AI_StartState, the monster never gets its state
          // and its perceptions). The same as drawWeaponFist does for the monsters: the mode without the animation.
          closeWeapon(true);
          stopWalkAnimation();
          }
        auto ws = weaponState();
        if(ws!=WeaponState::NoWeapon){
          queue.pushFront(std::move(act));
          }
        }
      break;
    case AI_StartState: {
      // NOTE: a new state can be stater within a daly routiine, such as TA_Sleep, with: ZS_GotoBed -> ZS_Sleep.
      // In such cases it's important to preserve aiState.eTime.
      // The mods of Ikarus queue the commands after the one that starts a state (the lines of a character of a trialog after
      // AI_StartState(npc, ZS_TRIA)): they stay in the queue.
      const bool keep = &queue==&aiQueue && queue.size()>0 && owner.script().hasDma();
      AiQueue::Saved saved;
      if(keep)
        saved = queue.take();
      if(startState(act.func,act.s0,aiState.eTime,act.i0==0)) {
        setOther(act.target);
        setVictim(act.victim);
        }
      if(keep)
        queue.restore(std::move(saved));
      break;
      }
    case AI_ForceFall: {
      // the animation of the jump of a cutscene (T_CUTSCENEJUMP_START) goes off the edge of the plank: the collision of the character
      // keeps him on it, so the jump ends there. He is carried over the edge and falls.
      if((position()-jumpFrom).length()<150.f) {
        const float   r   = rotationRad();
        const Tempest::Vec3 fwd(std::cos(r),0.f,std::sin(r));
        const auto to = position()+fwd*400.f;
        Log::i("[",displayName().data(),"] has not left the edge after the jump of the cutscene, it is carried forward");
        setPosition(to);
        }
      break;
      }
    case AI_PlayAnim:{
      if(act.s0.find("T_PET")==0 || act.s0.find("CALL ")==0 || act.s0=="T_NO")
        Log::d("AI_PlayAni: ", act.s0, " (", isPlayer() ? "player" : "npc", ")");
      owner.script().eventPlayAni(*this, act.s0);
      if(auto sq = playAnimByName(act.s0,BS_NONE)) {
        implAniWait(uint64_t(sq->totalTime()));
        implFaiWait(uint64_t(sq->totalTime()));
        if(owner.script().hasDma() && act.s0.size()>=17 && std::strncmp(act.s0.c_str(),"T_CUTSCENEJUMP",14)==0) {
          Log::i("[",displayName().data(),"] plays ",act.s0," (",sq->totalTime()," ms) at ",position().x," ",position().y," ",position().z);
          jumpFrom  = position();
          jumpUntil = owner.tickCount() + uint64_t(sq->totalTime()) + 2000;
          queue.pushFront(AiQueue::aiForceFall());
          }
        } else {
        if(act.s0.compare(0,14,"T_CUTSCENEJUMP")==0)
          Log::i("[",displayName().data(),"] the animation ",act.s0," was not found");
        if(visual.hasAnim(act.s0)) {
          // a human waits (e.g. T_STAND_2_LGUARD until it has put away the item in its hand), as before
          if(isHuman() || nbAniRetry(this,act.s0,owner.tickCount()))
            queue.pushFront(std::move(act)); else
            Log::i("NB ai: ",displayName().data()," cannot start ",act.s0," (weapon=",int(weaponState()),
                   ", body=",int(bodyStateMasked()),") - skipped, the AI goes on");
          }
        }
      break;
      }
    case AI_PlayAnimBs:{
      BodyState bs = BodyState(act.i0);
      if(auto sq = playAnimByName(act.s0,bs)) {
        animRetrySince = 0;
        implAniWait(uint64_t(sq->totalTime()));
        implFaiWait(uint64_t(sq->totalTime()));
        } else {
        if(visual.hasAnim(act.s0)) {
          const uint64_t now = owner.tickCount();
          if(animRetrySince==0)
            animRetrySince = now;
          if(owner.script().hasDma() && now-animRetrySince>ANIM_RETRY_MAX) {
            // the animation cannot start (the character stands where the scripts did not expect him): the queue must go on, otherwise
            // the routine of the character never starts
            Log::i("[",displayName().data(),"] cannot start the animation ",act.s0," for ",ANIM_RETRY_MAX/1000," seconds, it is skipped (",debugAiQueue(),")");
            animRetrySince = 0;
            } else {
            queue.pushFront(std::move(act));
            }
          } else {
          /* ZS_MM_Rtn_Sleep will set NPC_WALK mode and run T_STAND_2_SLEEP animation.
           * The problem is: T_STAND_2_SLEEP may not exists, in that case only NPC_WALK should be applied,
           * we will do so by playing Idle anim.
           */
          setAnim(Anim::Idle);
          }
        }
      break;
      }
    case AI_Synchronize:
      break; // AiQueue::pop completes the ticket after all preceding commands.
    case AI_WaitTillEnd:
      if(act.target!=nullptr && act.target!=this && !act.target->isDown() &&
         !act.target->aiQueue.isSynchronized(uint32_t(act.i0))) {
        // a scene must not wait for ever for a character that is stuck (a blocked path, a missing animation): his queue does not
        // move for a long time. A long talk is not that, the queue goes on with every line.
        const uint64_t now = owner.tickCount();
        auto& tg = *act.target;
        if(tg.aiWatchSize!=tg.aiQueue.size() || tg.aiWatchSync!=tg.aiQueue.syncDone() || tg.aiWatchTime==0) {
          tg.aiWatchSize = tg.aiQueue.size();
          tg.aiWatchSync = tg.aiQueue.syncDone();
          tg.aiWatchTime = now;
          }
        if(now-tg.aiWatchTime>WAIT_TILL_END_MAX) {
          tg.aiWatchTime = now;
          Log::e("[",displayName().data(),"] AI_WaitTillEnd: [",act.target->displayName().data(),
                 "] has not finished for ",WAIT_TILL_END_MAX/1000," seconds: ",act.target->debugAiQueue());
          break;
          }
        queue.pushFront(std::move(act));
        }
      break;
    case AI_AimAt:
    case AI_ShootAt: {
      if(act.target==nullptr || act.target->isDead() || isDown())
        break;
      const auto ws = weaponState();
      if(ws!=WeaponState::Bow && ws!=WeaponState::CBow)
        break;
      setTarget(act.target);
      if(implTurnTo(*act.target,dt)) {
        queue.pushFront(std::move(act));
        break;
        }
      if(act.act==AI_AimAt) {
        if(!aimBow())
          queue.pushFront(std::move(act));
        } else if(hasAmmunition()) {
        const auto state = bodyStateMasked();
        if(state!=BS_STAND && state!=BS_AIMNEAR && state!=BS_AIMFAR && state!=BS_HIT) {
          setAnim(Anim::Idle);
          queue.pushFront(std::move(act));
          break;
          }
        if(shootBow())
          implAniWait(visual.pose().animationTotalTime());
        else
          queue.pushFront(std::move(act));
        }
      break;
      }
    case AI_StopAim:
      setAnim(Anim::Idle);
      setTarget(nullptr);
      fghAlgo.onClearTarget();
      break;
    case AI_DropItem:
      if(act.i0>0 && invent.itemCount(size_t(act.i0))>0) {
        const auto count = invent.itemCount(size_t(act.i0));
        dropItem(size_t(act.i0),1);
        if(invent.itemCount(size_t(act.i0))==count)
          queue.pushFront(std::move(act));
        else
          implAniWait(visual.pose().animationTotalTime());
        }
      break;
    case AI_SndPlay:
      if(aiPolicy<NpcProcessPolicy::AiFar2)
        Gothic::inst().emitGlobalSound(act.s0);
      break;
    case AI_StopFx:
      if(auto* fx = Gothic::inst().loadVisualFx(act.s0))
        stopEffect(*fx);
      break;
    case AI_PlayEffect: {
      // NB fix 217: AI_PlayEffect(self, fx, other, damage, type) of the plugin (0x101c7c50): after the turn and the animation
      // of the queue the spell of the monster flies at the target (fire bolt of the Draconians, the web of the queen of the
      // minecrawlers, the ice bolt) and hurts it like Wld_PlayEffect_Vec; at itself - the effect only (the ritual of Cronos)
      Npc* tg = act.target!=nullptr ? act.target : this;
      const VisualFx* vfx = Gothic::inst().loadVisualFx(act.s0);
      if(tg!=this && !tg->isDead()) {
        if(vfx!=nullptr) {
          owner.script().nbShoot(*this,*tg,*vfx,act.i0,act.i1);
          } else {
          owner.script().nbVecDamage(*this,*tg,act.i0,act.i1);
          }
        }
      else if(vfx!=nullptr) {
        startEffect(*tg,*vfx);
        }
      break;
      }
    case AI_TurnToPos: {
      // NB fix 218: AI_TurnToVob - the turn to the place of the vob, as AI_TurnToNpc
      if(!prepareTurn()) {
        queue.pushFront(std::move(act));
        break;
        }
      const float dx = float(act.i0)-position().x;
      const float dz = float(act.i1)-position().z;
      if((dx*dx+dz*dz)>1.f && implTurnTo(dx,dz,AnimationSolver::TurnType::Std,dt))
        queue.pushFront(std::move(act));
      break;
      }
    case AI_Wait:
      implAiWait(uint64_t(act.i0));
      break;
    case AI_StandUp:
    case AI_StandUpQuick: {
      const auto bs = bodyStateMasked();
      // NOTE: B_ASSESSTALK calls AI_StandUp, to make npc stand, if it's not on a chair or something
      if(interactive()!=nullptr) {
        if((interactive()->isLadder() && !isPlayer()) || !setInteraction(nullptr,false)) {
          queue.pushFront(std::move(act));
          }
        break;
        }
      else if(bs==BS_UNCONSCIOUS || bs==BS_LIE) {
        if(!setAnim(Anim::Idle))
          queue.pushFront(std::move(act)); else
          implAniWait(visual.pose().animationTotalTime());
        }
      else if(bs!=BS_DEAD) {
        visual.stopAnim(*this,"");
        setStateItem(MeshObjects::Mesh(),"");
        setAnim(Anim::Idle);
        }
      break;
      }
    case AI_EquipArmor:
      invent.equipArmor(act.i0,*this);
      break;
    case AI_EquipBestArmor:
      invent.equipBestArmor(*this);
      break;
    case AI_EquipMelee:
      invent.equipBestMeleeWeapon(*this);
      break;
    case AI_EquipRange:
      invent.equipBestRangedWeapon(*this);
      break;
    case AI_UseMob: {
      if(act.i0<0) {
        if(!setInteraction(nullptr))
          queue.pushFront(std::move(act));
        break;
        }
      /*
       * Rhademes doesn't quit talk properly
      if(owner.script().isTalk(*this)) {
        queue.pushFront(std::move(act));
        break;
        }*/

      auto inter = owner.availableMob(*this,act.s0);
      if(inter==nullptr) {
        /* in L`Hiver, version 1.3 there is a typo: "COOL" instead of "BSCOOL"
         * maybe 'scheme' need to be checked loosely, or maybe ignored.
         *
         * For now, if no mob found - discard command, to avoid npc soft-lock.
         */
        // queue.pushFront(std::move(act));
        break;
        }

      if(currentInteract!=nullptr && inter!=currentInteract) {
        setInteraction(nullptr);
        queue.pushFront(std::move(act));
        break;
        }

      if(inter!=nullptr) {
        auto pos = inter->nearestPoint(*this);
        if(currentInteract==nullptr && !MoveAlgo::isClose(*this, pos, MAX_AI_USE_DISTANCE)) { // too far
          go2.set(pos);
          // go to MOBSI and then complete AI_UseMob
          queue.pushFront(std::move(act));
          return;
          }
        if(!setInteraction(inter)) {
          // queue.pushFront(std::move(act));
          }
        }

      if(currentInteract==nullptr || currentInteract->stateId()!=act.i0) {
        queue.pushFront(std::move(act));
        return;
        }

      clearGoTo();
      break;
      }
    case AI_UseItem: {
      if(!isStanding()) {
        setAnim(Npc::Anim::Idle);
        queue.pushFront(std::move(act));
        break;
        }
      if(act.i0!=0)
        useItem(uint32_t(act.i0));
      break;
      }
    case AI_UseItemToState:
      if(act.i0!=0) {
        uint32_t itm   = uint32_t(act.i0);
        int      state = act.i1;
        if(state>0)
          visual.stopDlgAnim(*this);
        if(!invent.putState(*this,state>=0 ? itm : 0,state))
          queue.pushFront(std::move(act));
        }
      break;
    case AI_Teleport: {
      setPosition (act.point->position() );
      setDirection(act.point->direction());
      // NB fix 284: the free point of the old place is let go: Wld_IsFPAvailable found it again (the current point of the
      // character) and the character walked back to it from the new place (Hoshkar after the teleport: towards the cliff)
      if(currentFp!=nullptr && currentFp!=act.point && qDistTo(currentFp)>300.f*300.f) {
        currentFp     = nullptr;
        currentFpLock = FpLock();
        }
      if(isPlayer()) {
        updateTransform();
        Gothic::inst().camera()->reset(this);
        }
      }
      break;
    case AI_DrawWeapon:
      if(canSwitchWeapon()) {
        if(!drawWeaponMelee() &&
           !drawWeaponBow())
          queue.pushFront(std::move(act));
        }
      break;
    case AI_DrawWeaponMelee:
      if(canSwitchWeapon()) {
        if(!drawWeaponMelee())
          queue.pushFront(std::move(act));
        }
      break;
    case AI_DrawWeaponRange:
      if(canSwitchWeapon()) {
        if(!drawWeaponBow())
          queue.pushFront(std::move(act));
        }
      break;
    case AI_DrawSpell: {
      if(canSwitchWeapon()) {
        const int32_t spell = act.i0;
        if(!invent.hasSpell(spell))
          break;
        if(drawSpell(spell))
          aiExpectedInvest = act.i1; else
          queue.pushFront(std::move(act));
        }
      break;
      }
    case AI_Attack:
      if(currentTarget!=nullptr) {
        if(!fghAlgo.fetchInstructions(*this,*currentTarget,owner.script()))
          queue.pushFront(std::move(act));
        }
      break;
    case AI_Flee:
      if(!implAiFlee(dt))
        queue.pushFront(std::move(act));
      break;
    case AI_Dodge:
      if(auto sq = setAnimAngGet(Anim::MoveBack)) {
        visual.setAnimRotate(*this,0);
        implAniWait(uint64_t(sq->totalTime()));
        } else {
        queue.pushFront(std::move(act));
        }
      break;
    case AI_UnEquipWeapons:
      invent.unequipWeapons(owner.script(),*this);
      break;
    case AI_UnEquipArmor:
      invent.unequipArmor(owner.script(),*this);
      break;
    case AI_Output:
    case AI_OutputSvm:
    case AI_OutputSvmOverlay:{
      if(performOutput(act)) {
        if(aiPolicy!=NpcProcessPolicy::AiFar2) {
          uint64_t msgTime = 0;
          if(act.act==AI_Output) {
            msgTime = owner.script().messageTime(act.s0);
            } else {
            auto svm  = owner.script().messageFromSvm(act.s0,hnpc->voice);
            msgTime   = owner.script().messageTime(svm);
            }
          visual.startFaceAnim(*this,"VISEME",1,msgTime);
          }
        if(act.act!=AI_OutputSvmOverlay) {
          visual.startAnimDialog(*this);
          visual.setAnimRotate(*this,0);
          }
        } else {
        queue.pushFront(std::move(act));
        }
      break;
      }
    case AI_ProcessInfo: {
      const int PERC_DIST_DIALOG = 2000;

      if(act.target==nullptr)
        break;

      if(owner.isInDialog()) {
        queue.pushFront(std::move(act));
        break;
        }

      if(this!=act.target && act.target->isPlayer() && act.target->currentInteract!=nullptr) {
        //queue.pushFront(std::move(act));
        break;
        }

      if(act.target->qDistTo(*this)>PERC_DIST_DIALOG*PERC_DIST_DIALOG) {
        break;
        }

      // a character that talks does not hold the weapon in hand (unless it is an enemy)
      if(!isPlayer() && !isMonster() && currentTarget==nullptr && !owner.script().hasDma() && !isEnemy(*act.target)) {
        const auto ws = weaponState();
        if(ws!=WeaponState::NoWeapon && ws!=WeaponState::Mage && canSwitchWeapon())
          closeWeapon(false);
        }

      if(act.target->interactive()==nullptr && !act.target->isAiBusy())
        act.target->stopWalkAnimation();
      if(interactive()==nullptr && !isAiBusy())
        stopWalkAnimation();

      if(auto p = owner.script().openDlgOuput(*this,*act.target)) {
        outputPipe = p;
        setOther(act.target);
        act.target->setOther(this);
        act.target->outputPipe = p;
        } else {
        queue.pushFront(std::move(act));
        }
      }
      break;
    case AI_StopProcessInfo:
      if(outputPipe->close()) {
        outputPipe = owner.script().openAiOuput();
        if(currentOther!=nullptr)
          currentOther->outputPipe = owner.script().openAiOuput();
        } else {
        queue.pushFront(std::move(act));
        }
      break;
    case AI_ContinueRoutine:
      resumeAiRoutine();
      break;
    case AI_AlignToWp:
    case AI_AlignToFp:{
      if(auto fp = currentFp){
        if(fp->dir.x!=0.f || fp->dir.z!=0.f){
          if(implTurnTo(fp->dir.x,fp->dir.z,AnimationSolver::TurnType::Std,dt))
            queue.pushFront(std::move(act));
          }
        }
      break;
      }
    case AI_SetNpcsToState:{
      const int32_t r = act.i0*act.i0;
      owner.detectNpc(position(),float(hnpc->senses_range),[&act,this,r](Npc& other) {
        if(&other==this)
          return;
        if(other.isDead())
          return;
        if(qDistTo(other)>float(r))
          return;
        other.aiPush(AiQueue::aiStartState(act.func,1,other.currentOther,other.currentVictim,other.hnpc->wp));
        });
      break;
      }
    case AI_SetWalkMode:{
      setWalkMode(WalkBit(act.i0));
      break;
      }
    case AI_FinishingMove:{
      if(act.target==nullptr || !act.target->isUnconscious())
        break;

      if(!fghAlgo.isInFinishRange(*this,*act.target,owner.script())){
        queue.pushFront(std::move(act));
        go2.set(act.target);
        setAnim(Npc::Anim::Move);
        implGoTo(dt,fghAlgo.attackFinishDistance(owner.script()));
        }
      else if(!isStanding()) {
        clearGoTo();
        queue.pushFront(std::move(act));
        }
      else if(!implTurnTo(*act.target,dt)) {
        queue.pushFront(std::move(act));
        }
      else if(canFinish(*act.target)){
        setTarget(act.target);
        if(!finishingMove())
          queue.pushFront(std::move(act));
        }
      break;
      }
    case AI_TakeItem:{
      if(act.item==nullptr)
        break;
      if(takeItem(*act.item)==nullptr)
        queue.pushFront(std::move(act));
      break;
      }
    case AI_GotoItem:{
      // the item may be gone from the world while the action waited (AiQueue::onWldItemRemoved: nullptr) - NB fix 63:
      // a crash when the wisp of NB had brought the item before it started its AI_GotoItem
      if(act.item==nullptr)
        break;
      go2.set(act.item);
      break;
      }
    case AI_PointAt:{
      if(act.point==nullptr)
        break;
      if(!implPointAt(act.point->position()))
        queue.pushFront(std::move(act));
      break;
      }
    case AI_PointAtNpc:{
      if(act.target==nullptr)
        break;
      if(!implPointAt(act.target->position()))
        queue.pushFront(std::move(act));
      break;
      }
    case AI_StopPointAt:{
      visual.stopAnim(*this,"T_POINT");
      break;
      }
    case AI_PrintScreen:{
      auto  msg     = act.s0;
      auto  posx    = act.i0;
      auto  posy    = act.i1;
      int   timesec = act.i2;
      auto  font    = act.s1;

      bool complete = false;
      if(aiOutputBarrier<=owner.tickCount()) {
        if(outputPipe->printScr(*this,timesec,msg,posx,posy,font))
          complete = true;
        }

      if(!complete)
        queue.pushFront(std::move(act));
      break;
      }
    }
  }

bool Npc::startState(ScriptFn id, std::string_view wp) {
  return startState(id,wp,gtime::endOfTime(),false);
  }

bool Npc::startState(ScriptFn id, std::string_view wp, gtime endTime, bool noFinalize) {
  if(!id.isValid())
    return false;

  if(aiState.funcIni==id) {
    // NB fix 252: B_AssessDamage / ZS_Attack_Loop turn the attacker to another target with B_ClearPerceptions + AI_StartState
    // (ZS_Attack again): on PC the init runs anew and PERCEPTION_SET_MINIMAL gives the perceptions back. Here (state 0 =
    // noFinalize) the same state was skipped, the perceptions stayed off and the boss no longer answered any blow
    static size_t symAtt = size_t(-2), symMmAtt = size_t(-2);
    if(symAtt==size_t(-2)) {
      symAtt   = owner.script().findSymbolIndex("ZS_ATTACK");
      symMmAtt = owner.script().findSymbolIndex("ZS_MM_ATTACK");
      }
    const bool attackState = id.ptr==symAtt || id.ptr==symMmAtt;
    if(!noFinalize || attackState) {
      // NOTE: B_AssessQuietSound can cause soft-lock on npc without this
      aiState.started = false;
      }
    if(!wp.empty())
      hnpc->wp = wp;
    return true;
    }

  clearAiQueue();
  clearState(noFinalize);
  if(!wp.empty())
    hnpc->wp = wp;

  {
    // ZS_GotoBed -> ZS_Sleep relie on clean state
    for(size_t i=0; i<PERC_Count; ++i)
      setPerceptionDisable(PercType(i));
  }

  if(wp=="TOT" && aiPolicy!=NpcProcessPolicy::Player && aiPolicy!=NpcProcessPolicy::AiNormal) {
    // workaround for Pedro removal script
    auto& point = owner.deadPoint();
    attachToPoint(nullptr);
    setPosition(point.position());
    }

  auto& st = owner.script().aiState(id);
  if(isPlayer() && !isPlayerEnabledState(st)) {
    // disable for now, as it causes infinite lock in freeze state
    // https://github.com/Try/OpenGothic/issues/906
    // extra 'aiStandup' to avoid issue with B_StopMagicFreeze
    aiPush(AiQueue::aiStandup());
    return false;
    }

  aiState.started      = false;
  aiState.funcIni      = st.funcIni;
  aiState.funcLoop     = st.funcLoop;
  aiState.funcEnd      = st.funcEnd;
  aiState.sTime        = owner.tickCount();
  aiState.eTime        = endTime;
  aiState.loopNextTime = owner.tickCount();
  aiState.hint         = st.name();
  return true;
  }

void Npc::clearState(bool noFinalize) {
  if(aiState.funcIni.isValid() && aiState.started) {
    if(!noFinalize) {
      const bool prev = stateEnding;
      stateEnding = true;
      owner.script().invokeState(this,currentOther,currentVictim,aiState.funcEnd);  // cleanup
      stateEnding = prev;
      }
    aiPrevState = aiState.funcIni;
    invent.putState(*this,0,0);
    visual.stopItemStateAnim(*this);
    }
  aiState = AiState();
  }

bool Npc::isPlayerEnabledState(const ::AiState& st) const {
  // allowed player states are hard-coded
  // https://forum.worldofplayers.de/forum/threads/1533803-G1-AI_StartState-hardcoded-ZS-states-for-Player?p=26034737&viewfull=1#post26034737

  static const std::array playerEnabledStatesG1 = {
    "ZS_DEAD",   "ZS_UNCONSCIOUS", "ZS_MAGICFREEZE",
    "ZS_PYRO",   "ZS_ASSESSMAGIC", "ZS_ASSESSSTOPMAGIC",
    "ZS_ZAPPED", "ZS_SHORTZAPPED", "ZS_MAGICSLEEP",
    "ZS_MAGICFEAR"
    };
  static const std::array playerEnabledStatesG2 = {
    "ZS_DEAD",   "ZS_UNCONSCIOUS", "ZS_MAGICFREEZE",
    "ZS_PYRO",   "ZS_ASSESSMAGIC", "ZS_ASSESSSTOPMAGIC",
    "ZS_ZAPPED", "ZS_SHORTZAPPED", "ZS_MAGICSLEEP",
    "ZS_WHIRLWIND"
    };

  const auto* sym = owner.script().findSymbol(st.funcIni);
  if(sym==nullptr)
    return false;

  const auto& playerEnabledStates = (owner.version().game==2 ? playerEnabledStatesG2 : playerEnabledStatesG1);
  for(auto* pState:playerEnabledStates)
    if(sym->name()==pState)
      return true;
  return false;
  }

void Npc::tickRoutine() {
  tickLooseWeapon();

  if(!aiState.funcIni.isValid() && !isPlayer()) {
    auto r = currentRoutine();
    if(r.callback.isValid()) {
      auto t = endTime(r);
      leaveDeadPoint(r.wayPointName());
      startState(r.callback, r.wayPointName(), t, false);
      }
    else if(hnpc->start_aistate!=0) {
      auto endTime = owner.time();
      endTime.addMilis(uint64_t(gtime(4, 0).toInt()));
      startState(uint32_t(hnpc->start_aistate), "", endTime, false);
      }
    }

  if(!aiState.funcIni.isValid())
    return;

  auto& sc = owner.script();
  if(!aiState.started) {
    // NB fix 201: a character that starts the same state again and again (the loop ends at once and the perception starts it
    // anew) does nothing else: 10 starts in 5 s near the hero - one line in the log
    if(!isPlayer() && owner.player()!=nullptr && qDistTo(*owner.player())<4000.f*4000.f) {
      struct Starts { uint64_t t0 = 0; size_t fn = 0; int n = 0; bool logged = false; };
      static std::unordered_map<const Npc*,Starts> starts;
      if(starts.size()>4096)
        starts.clear();
      auto&          e   = starts[this];
      const uint64_t now = owner.tickCount();
      if(e.fn!=aiState.funcIni.ptr || now>e.t0+5000) {
        e = Starts{now,aiState.funcIni.ptr,0,e.fn==aiState.funcIni.ptr && e.logged};
        }
      if(++e.n==10 && !e.logged) {
        e.logged = true;
        Log::i("[thrash] ",displayName().data()," starts ",nbStateName()," 10 times in ",now-e.t0," ms: target ",
               currentTarget!=nullptr ? (currentTarget->isPlayer() ? std::string("hero") : std::string(currentTarget->displayName())) : std::string("-"),
               ", ai [",aiQueue.describe(4),"], weapon ",int(weaponState()),", body ",int(bodyStateMasked()));
        }
      }
    aiState.started      = true;
    aiState.loopNextTime = owner.tickCount();
    // WA: for gothic1 dialogs
    perceptionNextTime   = owner.tickCount();
    sc.invokeState(this,currentOther,currentVictim,aiState.funcIni);
    return;
    }

  const bool fastPath = (aiPolicy==NpcProcessPolicy::AiFar2 && routines.empty()); //HACK: don't process far away Npc
  if(aiState.loopNextTime<=owner.tickCount()) {
    // NB fix 249: the loop of the attack state runs every frame on PC (the PC log of Im'Arah: B_SelectSpell every 22 ms in
    // series of 30-137 calls; here every perception time, ~242 ms). The other states keep the perception time
    {
    static size_t symAttack = size_t(-2), symMmAttack = size_t(-2), symCircle = size_t(-2);
    if(symAttack==size_t(-2)) {
      symAttack   = owner.script().findSymbolIndex("ZS_ATTACK");
      symMmAttack = owner.script().findSymbolIndex("ZS_MM_ATTACK");
      symCircle   = owner.script().findSymbolIndex("ZS_CIRCLE");
      }
    // NB fix 303: the ritual circle (Eye of Innos) too: ZS_Circle_Loop plays the effect and the animation when
    // Npc_GetStateTime (s) > Hlp_Random(1000); the plugin's PC runs the loop every frame (~30 draws a second, an effect every
    // ~7 s), here once per perception time (~1.2 s): an effect every ~40 s, so the ritual looked dead
    const bool attackLoop = aiState.funcIni.isValid() && (aiState.funcIni.ptr==symAttack || aiState.funcIni.ptr==symMmAttack ||
                                                          aiState.funcIni.ptr==symCircle);
    aiState.loopNextTime = owner.tickCount() + (attackLoop ? 0 : perceptionTimeClampt());
    }

    // The character that warns the player about the weapon (ZS_AssessFighter) waits for the perception of the removed weapon. The perception
    // is lost when the player puts the weapon away before the state has started, and 5 seconds later the character attacks. Here the state asks
    // the player directly.
    if(!isPlayer() && currentOther!=nullptr && currentOther->isPlayer() && hasPerc(PERC_ASSESSREMOVEWEAPON) && stateTime()>1500 &&
       currentOther->weaponState()==WeaponState::NoWeapon) {
      const auto* st = owner.script().findSymbol(aiState.funcIni.ptr);
      if(st!=nullptr && (st->name()=="ZS_ASSESSFIGHTER" || st->name()=="ZS_ASSESSFIGHTERWAIT")) {
        Log::d("[",displayName().data(),"] the player has put the weapon away, ",st->name());
        perceptionProcess(*currentOther,nullptr,0,PERC_ASSESSREMOVEWEAPON);
        return;
        }
      }

    int loop = LOOP_CONTINUE;
    // NB fix 342: the guide waits for the hero - its loop would send it on (AI_GotoWP)
    const bool guideWait = nbGuideWaitFn!=size_t(-1) && aiState.funcIni.isValid() && aiState.funcIni.ptr==nbGuideWaitFn;
    if(guideWait) {
      loop = LOOP_CONTINUE;
      }
    else if(aiState.funcLoop.isValid()) {
      static const float MAX_DIST = 300;
      if(fastPath && currentFp!=nullptr && qDistTo(currentFp) < MAX_DIST*MAX_DIST) {
        loop = LOOP_CONTINUE;
        }
      else if(fastPath && currentFp!=nullptr) {
        // for debugging
        loop = sc.invokeState(this,currentOther,currentVictim,aiState.funcLoop);
        }
      else {
        const size_t q0 = aiQueue.size();
        loop = sc.invokeState(this,currentOther,currentVictim,aiState.funcLoop);
        // NB fix 235: what the loop of the state gave the character to do (the fight trace)
        if(aiQueue.size()>q0)
          nbLoopPushed = aiQueue.describe(8);
        else if(aiQueue.size()==0)
          nbLoopPushed = "nothing";
        }
      ++nbLoopRuns;      // NB fix 235
      nbLoopRet = loop;
      } else {
      // ZS_DEATH   have no loop-function, in G1, G2-classic
      // ZS_GETMEAT have no loop-function, in G2-notr
      loop = owner.version().hasZSStateLoop() ? 1 : 0;
      }

    if(aiState.eTime<=owner.time()) {
      // Avoid interruption of ZS_TALK/ZS_ATTACK
      if(currentTarget==nullptr && outputPipe->isFinished())
        loop = LOOP_END;
      }

    if(loop!=LOOP_CONTINUE) {
      clearState(false);
      currentOther  = nullptr;
      currentVictim = nullptr;
      }
    }
  }

/// NB fix 201: a character in a fight (ZS_Attack, ZS_MM_Attack) near the hero, with a living target out of its reach, that
/// does not move and does not strike for 8 s: one line in the log with what the engine sees (the golems that stood beside
/// a snake with another snake 22 m away as the target). Again only after it has moved, struck or changed the target
void Npc::nbWatchIdle() {
  struct Idle { uint64_t next = 0, since = 0, reachSince = 0; Tempest::Vec3 pos; const Npc* tg = nullptr; bool logged = false, reachLogged = false;
                NbBlowStat base; };
  static std::unordered_map<const Npc*,Idle> idle;
  const uint64_t now = owner.tickCount();
  const Npc*     pl  = owner.player();
  if(isPlayer() || pl==nullptr)
    return;
  auto it = idle.find(this);
  if(it!=idle.end() && now<it->second.next)
    return;
  if(isDown() || currentTarget==nullptr || currentTarget->isDown() || qDistTo(*pl)>3000.f*3000.f) {
    if(it!=idle.end())
      idle.erase(it);
    return;
    }
  const std::string_view st = nbStateName();
  if(st!="ZS_ATTACK" && st!="ZS_MM_ATTACK") {
    if(it!=idle.end())
      idle.erase(it);
    return;
    }
  if(idle.size()>4096)
    idle.clear();
  auto& e = idle[this];
  e.next = now+1000;
  const float fd   = std::sqrt(fghAlgo.qDistTo(*this,*currentTarget));
  const float pref = fghAlgo.prefferedAttackDistance(*this,*currentTarget,owner.script());
  const bool  moved = (position()-e.pos).length()>40.f;
  // NB fix 204: in reach of the target, but no blow lands for 8 s (the golems that a desert snake bit every second: each
  // bite stopped their own blow) - the blows taken and the stumbles in that time
  {
    const NbBlowStat cur = nbBlowStats()[this];
    if(e.tg!=currentTarget || fd>pref*1.3f || cur.given!=e.base.given) {
      e.reachSince  = now;
      e.reachLogged = false;
      e.base        = cur;
      }
    else if(!e.reachLogged && now>=e.reachSince+8000) {
      e.reachLogged = true;
      Log::i("[idle] ",displayName().data()," in reach of ",
             currentTarget->isPlayer() ? std::string("hero") : std::string(currentTarget->displayName()),
             " for ",(now-e.reachSince)/1000," s without a blow: fight ",int(fd)," cm (reach ",int(pref),"), sees it ",
             int(canSeeNpc(*currentTarget,false)),", blows taken ",cur.taken-e.base.taken,", stumbles ",cur.stumbles-e.base.stumbles,
             ", attack anim ",int(isAttackAnim()),", ai [",aiQueue.describe(4),"], body ",int(bodyStateMasked()),
             ", interruptable override ",int(hnpc->bodystate_interruptable_override));
      }
  }
  if(e.tg!=currentTarget || moved || isAttackAnim() || fd<=pref*1.3f) {
    e.pos    = position();
    e.since  = now;
    e.tg     = currentTarget;
    e.logged = false;
    return;
    }
  if(e.logged || now<e.since+8000)
    return;
  e.logged = true;
  Log::i("[idle] ",displayName().data()," stands ",(now-e.since)/1000," s in ",st," - target ",
         currentTarget->isPlayer() ? std::string("hero") : std::string(currentTarget->displayName()),
         " at ",int(fd)," cm (reach ",int(pref),"), sees it ",int(canSeeNpc(*currentTarget,false)),
         ", ai [",aiQueue.describe(4),"], go2 ",int(go2.flag),", in air ",int(isInAir()),", walk ",int(walkMode()),
         ", weapon ",int(weaponState()),", body ",int(bodyStateMasked()));
  }

void Npc::tickAggroLeash() {
  // A monster has to give up when its target runs away. The scripts do it in the original game, but here some monsters
  // (swamp sharks, snappers, ...) follow the character over the whole map. This is a safety net that does not depend on
  // the script: the target is out of the senses range for a long time -> the monster loses it.
  // Two kinds of the chase:
  //  - the fight state (ZS_MM_Attack) with the target;
  //  - the slow walk to the enemy (AI_GotoNpc) before the fight. The script loop of the state does not run while the
  //    monster walks, so the script can not stop this walk itself.
  static const uint64_t LOST_TIME_MS = 6000;
  static const float    MIN_RANGE    = 1500;   // cm

  Npc* tg = nullptr;
  if(!isPlayer() && !isDown() && !isTalk()) {
    if(currentTarget!=nullptr && (owner.script().isMonsterAttack(*this) || (isMonster() && isAttack())))
      tg = currentTarget;
    else if(go2.npc!=nullptr && go2.flag==GT_Way && isMonster() && isEnemy(*go2.npc))
      tg = go2.npc;
    }
  if(tg==nullptr || tg->isDown()) {
    aggroLostSince = 0;
    return;
    }

  const float range = std::max(float(hnpc->senses_range), MIN_RANGE);
  if(qDistTo(*tg)<=range*range) {
    aggroLostSince = 0;
    return;
    }

  const uint64_t now = owner.tickCount();
  if(aggroLostSince==0) {
    aggroLostSince = now;
    // NB fix 231: once in 10 s for the same target (a creature at the edge of its range wrote it on every step)
    if(tg!=aggroLogTarget || now>=aggroLogAt+10000) {
      aggroLogTarget = tg;
      aggroLogAt     = now;
      Log::i("[AGGRO] [",displayName().data(),"] [",tg->displayName().data(),"] is out of range ",int(std::sqrt(qDistTo(*tg)))," > ",int(range),
             ", state ",(aiState.funcIni.isValid() ? aiState.hint : "none"),(tg==currentTarget ? ", fight" : ", walk to the enemy"));
      }
    return;
    }
  if(now-aggroLostSince<LOST_TIME_MS)
    return;

  Log::i("[AGGRO] [",displayName().data(),"] loses [",tg->displayName().data(),"]: out of range ",int(std::sqrt(qDistTo(*tg)))," > ",int(range),
         " for ",(now-aggroLostSince)/1000," s, state ",(aiState.funcIni.isValid() ? aiState.hint : "none")," (state time ",stateTime()/1000," s)");

  aggroLostSince = 0;
  clearAiQueue();      // also stops the walk to the enemy
  clearState(false);   // ZS_MM_Attack_End; the routine of the monster starts on the next tick
  currentOther  = nullptr;
  currentVictim = nullptr;
  nearestEnemy  = nullptr;
  setTarget(nullptr);
  fghAlgo.onClearTarget();
  }
void Npc::takeEffectDamage(Npc& source, int32_t damage, int32_t damageType, uint64_t delayMs) {
  if(damage<=0 || isDown())
    return;
  EffectHit h;
  h.at     = owner.tickCount()+delayMs;
  h.src    = &source;
  h.damage = damage;
  h.type   = damageType;
  effectHits.push_back(h);
  }

void Npc::tickEffectHits() {
  if(effectHits.empty())
    return;
  const uint64_t now = owner.tickCount();
  for(size_t i=0; i<effectHits.size();) {
    if(effectHits[i].at>now) {
      ++i;
      continue;
      }
    const EffectHit h = effectHits[i];
    effectHits.erase(effectHits.begin()+int(i));
    if(isDown() || h.src==nullptr)
      continue;
    DamageCalculator::Damage dmg = {};
    for(size_t t=0; t<zenkit::DamageType::NUM; ++t)
      if((h.type & (1<<t))!=0)
        dmg[t] = h.damage;
    takeDamage(*h.src,nullptr,COLL_DOEVERYTHING,0,true,&dmg);
    }
  }

void Npc::tickLooseWeapon() {
  // A character that walks about with a weapon in hand and has nothing to fight puts it away. The scripts do it with the perception
  // of the removed weapon or at the end of the state, and when it is missed the character goes on with the weapon (and talks with it).
  // NB fix 232: only the humans - the orcs of New Balance (guilds above GIL_SEPERATOR_ORC, not monsters) stand guard with
  // the weapon in hand (ZS_Stand_WP) and drew it again at once: 40 lines "puts the weapon away" in one log
  if(isPlayer() || !isHuman() || isDown() || isTalk() || currentTarget!=nullptr || owner.script().hasDma()) {
    looseWeaponSince = 0;
    return;
    }
  const auto ws = weaponState();
  if(ws==WeaponState::NoWeapon || ws==WeaponState::Mage || !aiState.funcIni.isValid() || !aiState.started) {
    looseWeaponSince = 0;
    return;
    }

  // only the state of the routine, and not the one that trains with a sword or the like
  const auto* sym = owner.script().findSymbol(aiState.funcIni.ptr);
  if(sym==nullptr || !isInRoutine(aiState.funcIni)) {
    looseWeaponSince = 0;
    return;
    }
  const auto name = std::string_view(sym->name());
  if(name.find("PRACTICE")!=std::string_view::npos || name.find("TRAIN")!=std::string_view::npos || name.find("FIGHT")!=std::string_view::npos ||
     name.find("ORC")!=std::string_view::npos      || name.find("TEST")!=std::string_view::npos) {
    looseWeaponSince = 0;
    return;
    }

  const uint64_t now = owner.tickCount();
  if(looseWeaponSince==0) {
    looseWeaponSince = now;
    return;
    }
  if(now-looseWeaponSince<10000)
    return;
  looseWeaponSince = now;
  Log::d("[",displayName().data(),"] walks about with a weapon in hand in ",name,", it puts the weapon away");
  aiPush(AiQueue::aiRemoveWeapon());
  }

void Npc::setTarget(Npc *t) {
  if(currentTarget==t)
    return;

  currentTarget = t;
  if(!go2.empty() && !isPlayer())
    clearGoTo();
  }

Npc *Npc::target() const {
  return currentTarget;
  }

void Npc::clearNearestEnemy() {
  nearestEnemy = nullptr;
  }

void Npc::setOther(Npc *ot) {
  if(isTalk() && ot && !ot->isPlayer())
    Log::e("unxepected perc acton");
  currentOther = ot;
  }

void Npc::setVictim(Npc* ot) {
  currentVictim = ot;
  }

bool Npc::haveOutput() const {
  if(owner.tickCount()<aiOutputBarrier)
    return true;
  return aiOutputOrderId()!=std::numeric_limits<int>::max();
  }

void Npc::setAiOutputBarrier(uint64_t dt, bool overlay) {
  aiOutputBarrier = owner.tickCount()+dt;
  if(!overlay)
    outWaitTime = aiOutputBarrier;
  }

void Npc::emitSoundEffect(std::string_view sound, float range, bool freeSlot) {
  auto sfx = ::Sound(owner,::Sound::T_Regular,sound,centerPosition(),range,freeSlot);
  sfx.play();
  }

void Npc::emitSoundGround(std::string_view sound, float range, bool freeSlot) {
  auto mat = mvAlgo.groundMaterial();
  string_frm buf(sound,"_",MaterialGroupNames[uint8_t(mat)]);
  auto sfx = ::Sound(owner,::Sound::T_Regular,buf,{x,y,z},range,freeSlot);
  sfx.play();
  }

void Npc::emitSoundSVM(std::string_view svm) {
  if(hnpc->voice==0)
    return;
  char frm [32]={};
  std::snprintf(frm,sizeof(frm),"%.*s",int(svm.size()),svm.data());

  char name[32]={};
  std::snprintf(name,sizeof(name),frm,int(hnpc->voice));
  emitSoundEffect(name,2500,true);
  }

void Npc::startEffect(Npc& to, const VisualFx& vfx) {
  Effect e(vfx,owner,*this,SpellFxKey::Cast);
  e.setOrigin(this);
  e.setActive(true);
  e.setTarget(&to);
  visual.startEffect(owner, std::move(e), 0, true);
  }

void Npc::stopEffect(const VisualFx& vfx) {
  visual.stopEffect(vfx);
  }

void Npc::runEffect(Effect&& e) {
  visual.startEffect(owner, std::move(e), 0, true);
  }

bool Npc::isTargetableBySpell(TargetType t) const {
  if(bool(t&(TARGET_TYPE_ALL|TARGET_TYPE_NPCS)))
    return true;

  const Guild gil = Guild(trueGuild());

  const bool g2 = owner.version().game==2;
  const auto SEPERATOR_ORC = g2 ? GIL_SEPERATOR_ORC : GIL_G1_SEPERATOR_ORC;
  const auto G1_UNDEAD = (gil == GIL_G1_ZOMBIE || gil == GIL_G1_UNDEADORC || gil == GIL_G1_SKELETON);
  const auto G2_UNDEAD = (gil == GIL_GOBBO_SKELETON ||
    gil == GIL_SUMMONED_GOBBO_SKELETON || gil == GIL_SKELETON      ||
    gil == GIL_SUMMONED_SKELETON       || gil == GIL_SKELETON_MAGE ||
    gil == GIL_SHADOWBEAST_SKELETON    || gil == GIL_ZOMBIE);

  if(bool(t&TARGET_TYPE_HUMANS) && isHuman())
    return true;
  if(bool(t&TARGET_TYPE_ORCS) && gil>SEPERATOR_ORC)
    return true;
  if(bool(t&TARGET_TYPE_UNDEAD) && g2 && G2_UNDEAD)
    return true;
  if(bool(t&TARGET_TYPE_UNDEAD) && !g2 && G1_UNDEAD)
    return true;

  return false;
  }

void Npc::commitSpell() {
  auto active = invent.getItem(currentSpellCast);
  if(active==nullptr || !active->isSpellOrRune())
    return;

  const int32_t splId = active->spellId();
  const auto&   spl   = owner.script().spellDesc(splId);

  if(owner.version().game==2)
    owner.script().invokeSpell(*this,currentTarget,*active);

  // NB fix 298: the Blink of the hero - the jump itself (the plugin did it natively)
  // NB fix 299: it is not a projectile (the target collecting of the spell makes it look like one: a bullet with no
  // trajectory crashed DynamicWorld::tick) - the effect of the cast only, nobody is hit or alarmed
  const bool nbBlink = isPlayer() && owner.script().nbIsBlinkSpell(splId);
  if(nbBlink)
    owner.script().nbHeroBlinkGo(*this);

  if(active->isSpellShoot() && !nbBlink) {
    const int lvl = (castLevel-CS_Emit_0)+1;
    DamageCalculator::Damage dmg={};
    for(size_t i=0; i<zenkit::DamageType::NUM; ++i)
      if((spl.damage_type&(1<<i))!=0) {
        dmg[i] = spl.damage_per_level*lvl;
        }

    // NB fix 322: the free aiming - the spell flies to the crosshair, not to the focus (and does not follow it)
    const bool freeAim = isPlayer() && owner.playerAim();
    auto& b = owner.shootSpell(*active, *this, freeAim ? nullptr : currentTarget);
    ++nbShots;   // NB fix 236
    b.setDamage(dmg);
    b.setOrigin(this);
    b.setTarget(nullptr);
    // NB fix 84: the projectile of the player follows the creature he aims at
    if(isPlayer() && currentTarget!=nullptr && !freeAim)
      b.setHoming(currentTarget);
    // NB fix 239: no homing for the spells of characters (fix 238 withdrawn) - Gothic has none, they fly straight
    visual.setMagicWeaponKey(owner,SpellFxKey::Init);
    } else {
    // NOTE: use pfx_ppsIsLoopingChg ?
    const VisualFx* vfx = owner.script().spellVfx(splId);
    if(vfx!=nullptr) {
      auto e = Effect(*vfx,owner,Vec3(x,y,z),SpellFxKey::Cast);
      e.setOrigin(this);
      e.setTarget((currentTarget==nullptr) ? this : currentTarget);
      e.setSpellId(splId,owner);
      e.setActive(true);
      visual.startEffect(owner,std::move(e),0,true);
      }
    visual.setMagicWeaponKey(owner,SpellFxKey::Init);
    if(currentTarget!=nullptr && !nbBlink) {
      currentTarget->lastHitSpell = splId;
      currentTarget->perceptionProcess(*this,nullptr,0,PERC_ASSESSMAGIC);
      }
    }

  // CoM: the scroll of the lock picking spell stays when the lock is not opened
  if(active->isSpell() && !owner.script().dmaSpellKeepsItem(splId)) {
    size_t cnt = active->count();
    invent.delItem(active->clsId(),1,*this);
    if(cnt<=1) {
      Item* spl = nullptr;
      for(uint8_t i=0;i<8;++i) {
        if(auto s = invent.currentSpell(i)) {
          spl = s;
          break;
          }
        }
      if(spl==nullptr) {
        if(spellInfo==0)
          aiPush(AiQueue::aiRemoveWeapon());
        } else {
        drawSpell(spl->spellId());
        }
      }
    }

  if(spellInfo!=0 && transformSpl==nullptr) {
    transformSpl.reset(new TransformBack(*this));
    invent.updateView(*this);

    owner.script().initializeInstanceNpc(hnpc, size_t(spellInfo));
    spellInfo  = 0;
    hnpc->level = transformSpl->hnpc->level;
    }
  }

static bool nbEqualNoCase(std::string_view a, std::string_view b) {
  if(a.size()!=b.size())
    return false;
  for(size_t i=0; i<a.size(); ++i)
    if(std::toupper(uint8_t(a[i]))!=std::toupper(uint8_t(b[i])))
      return false;
  return true;
  }

bool Npc::nbHasGotoVob() const {
  return aiQueue.has(AI_GoToNpc) || go2.flag==GoToHint::GT_Item;
  }

// NB fix 235: one line of the fight trace - what the engine knows about a character in a fight near the hero. The key
// (without the counters and the life) says if something changed since the last line
std::string Npc::nbFightLine(bool& keyChanged, std::string& key) const {
  static const char* wsN[] = {"none","fist","1h","2h","bow","cbow","magic"};
  static const char* actN[] = {"-","moveG","move","jumpBack","attack","attackL","attackR","strafeL","strafeR","block",
                               "wait","waitLong","turn2hit","turn","turnG","strafeE"};
  const Npc* tg = currentTarget;
  std::string tgs = "-";
  int dist = -1, ang = 0, seeCone = 0, seeFree = 0;
  if(tg!=nullptr) {
    tgs  = tg->isPlayer() ? std::string("hero") : std::string(tg->displayName());
    if(tg->isDown())
      tgs += "(down)";
    dist = int(std::sqrt(qDistTo(*tg)));
    const auto d  = tg->position()-position();
    float a = angleDir(d.x,d.z)-rotation();
    while(a>180.f)  a -= 360.f;
    while(a<-180.f) a += 360.f;
    ang     = int(a);
    seeCone = int(canSeeNpc(*tg,false));
    seeFree = int(canSeeNpc(*tg,true));
    }
  const auto ws   = uint8_t(weaponState());
  const auto st   = nbStateName();
  const int  act  = fghAlgo.hasInstructions() ? int(nbLastAct) : -1;
  std::string k;
  k += std::string(st)+"|"+tgs+"|"+std::to_string(int(ws))+"|"+std::to_string(int(currentSpellCast!=size_t(-1) ? int(currentSpellCast) : -1))+"|"+
       std::to_string(int(castLevel))+"|"+std::to_string(seeCone)+std::to_string(seeFree)+"|"+std::to_string(act)+"|"+
       aiQueue.describe(3)+"|"+std::to_string(int(bodyStateMasked()))+"|"+std::to_string(int(isDown()));
  keyChanged = (k!=key);
  key = k;
  const NbBlowStat b = nbBlowStats()[this];
  std::string out;
  out += std::string(displayName())+": "+std::string(st.empty() ? std::string_view("-") : st);
  out += " (loop "+std::to_string(nbLoopRuns)+" ret "+std::to_string(nbLoopRet)+" gave ["+nbLoopPushed+"])";
  out += " target "+tgs;
  if(tg!=nullptr)
    out += " "+std::to_string(dist)+" cm angle "+std::to_string(ang)+" sees "+std::to_string(seeCone)+"/"+std::to_string(seeFree);
  out += " | hp "+std::to_string(attribute(ATR_HITPOINTS))+"/"+std::to_string(attribute(ATR_HITPOINTSMAX));
  out += " mana "+std::to_string(attribute(ATR_MANA));
  out += " | "+std::string(ws<7 ? wsN[ws] : "?");
  if(ws==uint8_t(WeaponState::Mage))
    out += " spell "+std::to_string(invent.activeWeapon()!=nullptr && invent.activeWeapon()->isSpellOrRune() ? int(invent.activeWeapon()->spellId()) : -1)+
           " cast "+std::to_string(int(castLevel))+" (begun "+std::to_string(nbCastBegun)+", shot "+std::to_string(nbShots)+")";
  out += " | fight ai "+std::string(act<0 ? "none" : (act<16 ? actN[act] : "?"))+" x"+std::to_string(nbActCount);
  out += " | queue ["+aiQueue.describe(3)+"] taken "+std::to_string(nbAiPops);
  out += " | body "+std::to_string(int(bodyStateMasked()));
  out += " | blows given "+std::to_string(b.given)+" taken "+std::to_string(b.taken);
  out += " | perc damage ran "+std::to_string(nbDmgPercRun)+" dropped "+std::to_string(nbDmgPercDrop);
  if(nbDmgPercDrop>0)
    out += " (last: "+nbDmgPercWhy+")";
  return out;
  }

// NB fix 229: the animations that play now (the watch of the hero in the log)
void Npc::nbAnimLayers(std::vector<Pose::LayerInfo>& out) const {
  visual.pose().layerInfo(out,owner.tickCount());
  }

std::string Npc::nbAiTraceLine(const Npc& hero, std::string& key) const {
  auto*       st     = owner.script().findSymbol(aiState.funcIni.ptr);
  const char* stName = (aiState.funcIni.isValid() && st!=nullptr ? st->name().c_str() : "-");
  std::vector<Pose::LayerInfo> lays;
  nbAnimLayers(lays);
  std::string anim;
  for(auto& l:lays) {
    if(l.seq==nullptr)
      continue;
    if(!anim.empty())
      anim += "+";
    anim += l.seq->name;
    }
  if(anim.empty())
    anim = "-";
  std::string tgt = currentTarget==nullptr ? "-" : (currentTarget->isPlayer() ? "hero" : std::string(currentTarget->displayName()));
  std::string q   = aiQueue.describe(3);
  std::string wp  = currentFp!=nullptr ? std::string(currentFp->name) : std::string("-");
  std::string go;
  if(go2.npc!=nullptr)
    go = std::string("npc:")+std::string(go2.npc->displayName());
  else if(go2.flag!=0)
    go = "point";
  else
    go = "-";
  std::string cmn = std::string("st=")+stName+" tgt="+tgt+" body="+std::to_string(int(bodyStateMasked()))+
                    " wpn="+std::to_string(int(weaponState()))+" walk="+std::to_string(int(walkMode()))+
                    " go="+go+" fp="+wp+" air="+std::to_string(int(isInAir()))+" anim="+anim+" q=["+q+"]";
  // NB fix 290: a fight: the last decision of the fight AI, the ranges, the angle, a wall to the target (the Argul stood
  // in the run animation for a minute, next to the hero, and did not attack)
  if(currentTarget!=nullptr && std::string_view(stName).find("ATTACK")!=std::string_view::npos) {
    auto&       sc  = owner.script();
    const auto  ray = owner.physic()->ray(collosionCenter(),currentTarget->collosionCenter());
    const int64_t fw = int64_t(faiWaitTime)-int64_t(owner.tickCount());
    cmn += " fai="+std::to_string(int(nbLastAct))+
           " wr="+std::to_string(int(fghAlgo.isInWRange(*this,*currentTarget,sc)))+
           " gr="+std::to_string(int(fghAlgo.isInGRange(*this,*currentTarget,sc)))+
           " foc="+std::to_string(int(fghAlgo.isInFocusAngle(*this,*currentTarget,5.f)))+
           " wall="+std::to_string(int(ray.hasCol))+
           " fw="+std::to_string(int(fw>0 ? 1 : 0))+
           " bd="+std::to_string(int(fghAlgo.baseDistance(*this,*currentTarget,sc)))+
           " rng="+std::to_string(int(hnpc->senses_range));
    }
  key = cmn;
  char buf[160];
  const auto  p = position();
  std::snprintf(buf,sizeof(buf)," hp=%d/%d d=%d pos=%d %d %d",
                int(hnpc->attribute[ATR_HITPOINTS]),int(hnpc->attribute[ATR_HITPOINTSMAX]),
                int(std::sqrt(qDistTo(hero))),int(p.x),int(p.y),int(p.z));
  return std::string(displayName())+" #"+std::to_string(int(hnpc->id))+" guild="+std::to_string(int(guild()))+" "+cmn+buf+
         (isDead() ? " DEAD" : (isDown() ? " DOWN" : ""));
  }

float Npc::nbAuraScale() const {
  if(nbAuraSpeed==1.f || (nbAuraUntil!=0 && nbAuraUntil<owner.tickCount()))
    return 1.f;
  return nbAuraSpeed;
  }

bool Npc::nbFrozen() const {
  return nbFreezeUntil>owner.tickCount() && !isDead();
  }

std::string Npc::nbPatrolNextPoint() const {
  // NB fix 214: the plugin (0x10456cf0): the current entry of the routine of the character ends in 3 minutes at most and the
  // character is at its way point - the way point of the entry that begins when it ends
  if(routines.empty())
    return {};
  auto&         r     = currentRoutine();
  const int64_t now   = owner.time().timeInDay().toInt()/(60*1000);
  const int64_t end   = r.end.toInt()/(60*1000);
  const int64_t left  = ((end-now)%1440+1440)%1440;
  if(left>3)
    return {};
  auto name = std::string(r.wayPointName());
  if(name.empty() || !nbEqualNoCase(name,hnpc->wp))
    return {};
  for(auto& i:routines)
    if(&i!=&r && i.start==r.end)
      return std::string(i.wayPointName());
  return {};
  }

const Npc::Routine& Npc::currentRoutine(bool assertWp) const {
  // find routine for current time
  // if there is no such routine search counter clock-wise until one is found
  auto time = owner.time().timeInDay();
  for(auto& i:routines) {
    if(assertWp && i.point==nullptr)
      continue;
    if(i.end<i.start && (time<i.end || i.start<=time))
      return i;
    if(i.start<=time && time<i.end)
      return i;
    }

  const auto     day   = gtime(24,0).toInt();
  const Routine* rtn   = nullptr;
  int64_t        delta = std::numeric_limits<int64_t>::max();
  for(auto& i:routines) {
    if(assertWp && i.point==nullptr)
      continue;
    int64_t d = time.toInt() - i.end.toInt();
    if(d<0)
      d += day;
    // take the last one if multiple with same end time exist
    if(d<=delta) {
      rtn   = &i;
      delta = d;
      }
    }

  if(rtn!=nullptr)
    return *rtn;
  static Routine r;
  return r;
  }

const WayPoint* Npc::currentTaPoint() const {
  if(routines.empty())
    return owner.findPoint(hnpc->wp,false);
  return currentRoutine(true).point;
  }

gtime Npc::endTime(const Npc::Routine &r) const {
  auto wtime = owner.time();
  auto time  = wtime.timeInDay();

  //NOTE: should we consider time extension for invalid routine sequences?
  if(r.end<r.start) {
    if(time<r.end)
      return gtime(wtime.day(),r.end.hour(),r.end.minute());
    return gtime(wtime.day()+1,r.end.hour(),r.end.minute());
    }
  if(r.start<r.end) {
    if(r.end.hour()==0 || r.end<time)
      return gtime(wtime.day()+1,r.end.hour(),r.end.minute()); else
      return gtime(wtime.day(),r.end.hour(),r.end.minute());
    }
  if(r.start==r.end && r.end.toInt()==0) {
    // for example Rtn_Start_1081 in NTR is filled with zeros
    return gtime(wtime.day()+1,r.end.hour(),r.end.minute());
    }
  // error - routine is not active now
  return wtime;
  }

BodyState Npc::bodyState() const {
  if(isDead())
    return BS_DEAD;
  if(isUnconscious())
    return BS_UNCONSCIOUS;
  if(isFalling())
    return BS_FALL;

  uint32_t s = visual.pose().bodyState();
  if(auto i = interactive())
    s = i->stateMask();
  return BodyState(s);
  }

BodyState Npc::bodyStateMasked() const {
  BodyState bs = bodyState();
  return BodyState(bs & (BS_MAX | BS_FLAG_MASK));
  }

bool Npc::hasState(BodyState s) const {
  if(visual.pose().hasState(s))
    return true;
  if(auto i = interactive())
    return s==i->stateMask();
  return false;
  }

bool Npc::hasStateFlag(BodyState flg) const {
  if(visual.pose().hasStateFlag(flg))
    return true;
  if(auto i = interactive())
    return flg==(i->stateMask() & (BS_FLAG_MASK|BS_MOD_MASK));
  return false;
  }

void Npc::setToFightMode(const size_t item) {
  if(invent.itemCount(item)==0)
    addItem(item,1);

  invent.equip(item,*this,true);
  invent.switchActiveWeapon(*this,1);

  auto w = invent.currentMeleeWeapon();
  if(w==nullptr || w->clsId()!=item)
    return;

  auto weaponSt = WeaponState::W1H;
  if(w->is2H()) {
    weaponSt = WeaponState::W2H;
    } else {
    weaponSt = WeaponState::W1H;
    }

  if(visual.setToFightMode(weaponSt))
    updateWeaponSkeleton();

  auto& weapon = *currentMeleeWeapon();
  auto  st     = weapon.is2H() ? WeaponState::W2H : WeaponState::W1H;
  hnpc->weapon  = (st==WeaponState::W1H ? 3:4);
  }

void Npc::setToFistMode() {
  auto weaponSt=weaponState();
  if(weaponSt==WeaponState::Fist)
    return;
  invent.switchActiveWeaponFist();
  if(visual.setToFightMode(WeaponState::Fist))
    updateWeaponSkeleton();
  hnpc->weapon  = 1;
  }

std::string Npc::nbMoveDebug() const {
  std::string ret = "queue:"+aiQueue.describe(6);
  ret += " go2=";
  ret += go2.empty() ? "none" : (go2.npc!=nullptr ? std::string(go2.npc->displayName()) : std::string("point"));
  ret += " state=";
  ret += aiState.funcIni.isValid() ? std::string(aiState.hint) : std::string("none");
  ret += " target=";
  ret += currentTarget!=nullptr ? std::string(currentTarget->displayName()) : std::string("none");
  ret += " bs="+std::to_string(int(bodyStateMasked()))+" ws="+std::to_string(int(weaponState()));
  return ret;
  }

void Npc::aiPush(AiQueue::AiAction&& a) {
  // NB fix 134: a command of the scripts for the hero outside of a cutscene and a dialog - in the log (the hero who runs alone)
  if(isPlayer() && owner.currentCs()==nullptr && !isTalk() &&
     (a.act==AI_GoToNpc || a.act==AI_GoToNextFp || a.act==AI_GoToPoint || a.act==AI_Attack || a.act==AI_StartState ||
      a.act==AI_TurnToNpc || a.act==AI_WhirlToNpc || a.act==AI_DrawWeaponMelee || a.act==AI_DrawSpell || a.act==AI_Flee)) {
    static uint64_t last = 0;
    if(owner.tickCount()>=last+250) {
      last = owner.tickCount();
      Log::i("[hero-ai] a command for the hero: act=",int(a.act)," target=",
             (a.target!=nullptr ? std::string(a.target->displayName()) : std::string("-")));
      }
    }
  if(a.act==AI_OutputSvmOverlay)
    aiQueueOverlay.pushBack(std::move(a)); else
    aiQueue.pushBack(std::move(a));
  }

void Npc::resumeAiRoutine() {
  clearState(false);
  auto& r = currentRoutine();
  if(r.callback.isValid()) {
    auto t = endTime(r);
    leaveDeadPoint(r.wayPointName());
    startState(r.callback,r.wayPointName(),t,false);
    }
  }

Item* Npc::addItem(const size_t item, size_t count) {
  Item* ret = invent.addItem(item,count,owner);
  notifyItemTaken(ret);
  return ret;
  }

Item* Npc::addItem(std::unique_ptr<Item>&& i) {
  Item* ret = invent.addItem(std::move(i));
  notifyItemTaken(ret);
  return ret;
  }

/// Ikarus and LeGo mods hook oCNpcInventory::Insert, the quests of such mods wait for the items that the player takes
void Npc::notifyItemTaken(Item* it) {
  if(it!=nullptr && isPlayer())
    owner.script().dmaItemTaken(*this,*it);
  }

Item* Npc::takeItem(Item& item, bool animate) {
  if(interactive()!=nullptr)
    return nullptr;
  if(item.isTorchBurn() && (isUsingTorch() || weaponState()!=WeaponState::NoWeapon))
    return nullptr;

  auto state = bodyStateMasked();
  // without the animation (a mod picks the item up "on the move") the player can walk or run, it does not have to stop
  const bool onTheMove = !animate && (state==BS_WALK || state==BS_RUN || state==BS_SPRINT);
  if(state!=BS_STAND && state!=BS_SNEAK && state!=BS_SWIM && state!=BS_DIVE && !onTheMove) {
    return nullptr;
    }

  const Animation::Sequence* sq = nullptr;
  const bool waterPickup = isDive() && owner.script().dmaUnderwaterPickup();
  if(animate) {
    if(waterPickup) {
      // CoM's diving hook uses this animation instead of the ground pickup.
      sq = playAnimByName("T_WATERTAKEITEM",BS_DIVE);
      } else {
      const auto dpos = item.midPosition()-centerPosition();
      sq = setAnimAngGet(Npc::Anim::ItmGet,Pose::calcAniCombVert(dpos));
      }
    if(sq==nullptr)
      return nullptr;
    }

  std::unique_ptr<Item> ptr = owner.takeItem(item);
  if(ptr!=nullptr && ptr->isTorchBurn()) {
   if(!toggleTorch())
     return nullptr;
    size_t torchId = owner.script().findSymbolIndex("ItLsTorch");
    if(torchId!=size_t(-1))
      return nullptr;
    ptr.reset(new Item(owner,torchId,Item::T_Inventory));
    }

  auto it = ptr.get();
  if(it==nullptr)
    return nullptr;

  it = addItem(std::move(ptr));
  if(isPlayer() && it!=nullptr)
    owner.sendPassivePerc(*this,*this,*it,PERC_ASSESSTHEFT);

  if(sq!=nullptr)
    implAniWait(uint64_t(sq->totalTime()));
  if(it!=nullptr && animate && waterPickup && isPlayer()) {
    auto* received = owner.script().getVm().find_symbol_by_name("PRINT_ADDON_ERHALTEN");
    if(received!=nullptr && received->type()==zenkit::DaedalusDataType::STRING)
      Gothic::inst().onPrint(std::string(it->displayName())+received->get_string());
    }
  return it;
  }

void Npc::onWldItemRemoved(const Item& itm) {
  aiQueue.onWldItemRemoved(itm);
  aiQueueOverlay.onWldItemRemoved(itm);
  }

void Npc::addItem(size_t id, Interactive &chest, size_t count) {
  Inventory::transfer(invent,chest.inventory(),nullptr,id,count,owner);
  notifyItemTaken(invent.getItem(id));
  }

void Npc::addItem(size_t id, Npc &from, size_t count) {
  Inventory::transfer(invent,from.invent,&from,id,count,owner);
  notifyItemTaken(invent.getItem(id));
  }

void Npc::moveItem(size_t id, Interactive &to, size_t count) {
  Inventory::transfer(to.inventory(),invent,this,id,count,owner);
  }

void Npc::sellItem(size_t id, Npc &to, size_t count) {
  if(id==owner.script().goldId()->index())
    return;
  // mods of Ikarus and LeGo (CoM) do not let the player sell the important items
  if(isPlayer()) {
    if(auto* itm = invent.getItem(id))
      if(owner.script().dmaSellItem(*this,*itm))
        return;
    }
  int32_t price = invent.sellPriceOf(id);
  Inventory::transfer(to.invent,invent,this,id,count,owner);
  invent.addItem(owner.script().goldId()->index(),size_t(price)*count,owner);
  }

void Npc::buyItem(size_t id, Npc &from, size_t count) {
  if(id==owner.script().goldId()->index())
    return;

  int32_t price = from.invent.priceOf(id);
  if(price>0 && size_t(price)*count>invent.goldCount()) {
    count = invent.goldCount()/size_t(price);
    }
  if(count==0) {
    owner.script().printCannotBuyError(*this);
    return;
    }

  Inventory::transfer(invent,from.invent,nullptr,id,count,owner);
  notifyItemTaken(invent.getItem(id));
  if(price>=0)
    invent.delItem(owner.script().goldId()->index(),size_t( price)*count,*this); else
    invent.addItem(owner.script().goldId()->index(),size_t(-price)*count,owner);
  }

void Npc::dropItem(size_t id, size_t count) {
  if(id==size_t(-1))
    return;
  size_t cnt = invent.itemCount(id);
  if(count>cnt)
    count = cnt;
  if(count<1)
    return;

  // mods of Ikarus and LeGo (CoM) keep the important items
  if(isPlayer()) {
    if(auto* itm = invent.getItem(id))
      if(owner.script().dmaDropVob(*this,*itm))
        return;
    }

  auto sk = visual.visualSkeleton();
  if(sk==nullptr)
    return;

  size_t rightHand = sk->findNode("ZS_RIGHTHAND");
  if(rightHand==size_t(-1))
    return;

  if(!setAnim(Anim::ItmDrop))
    return;

  auto mat = visual.transform();
  if(rightHand<visual.pose().boneCount())
    mat = visual.pose().bone(rightHand);

  auto it = owner.addItemDyn(id,mat,hnpc->symbol_index());
  it->setCount(count);
  invent.delItem(id,count,*this);
  }

void Npc::clearInventory() {
  invent.clear(owner.script(),*this);
  }

Item* Npc::itemInSlot(std::string_view slot) {
  if(auto* it = invent.itemInSlot(slot))
    return it;
  std::string name(slot);
  for(auto& c:name)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  const auto mode = visual.fightMode();
  const bool meleeDrawn = mode==WeaponState::W1H || mode==WeaponState::W2H;
  const bool rangedDrawn = mode==WeaponState::Bow || mode==WeaponState::CBow;
  auto* melee = invent.currentMeleeWeapon();
  auto* ranged = invent.currentRangedWeapon();
  if(name=="ZS_RIGHTHAND") {
    if(meleeDrawn)
      return melee;
    if(mode==WeaponState::CBow)
      return ranged;
    } else if(name=="ZS_LEFTHAND") {
    if(mode==WeaponState::Bow)
      return ranged;
    } else if(name=="ZS_SWORD" || name=="ZS_LONGSWORD") {
    if(!meleeDrawn && melee!=nullptr && name==(melee->is2H() ? "ZS_LONGSWORD" : "ZS_SWORD"))
      return melee;
    } else if(name=="ZS_BOW" || name=="ZS_CROSSBOW") {
    if(!rangedDrawn && ranged!=nullptr && name==(ranged->isCrossbow() ? "ZS_CROSSBOW" : "ZS_BOW"))
      return ranged;
    } else if(name=="ZS_LEFTARM" || name=="ZS_SHIELD") {
    if(name==(mode==WeaponState::W1H ? "ZS_LEFTARM" : "ZS_SHIELD"))
      return invent.currentShield();
    }
  return nullptr;
  }

bool Npc::dropFromSlot(std::string_view slot) {
  std::string name(slot);
  for(auto& c:name)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  if(name=="ZS_LEFTHAND" && isUsingTorch()) {
    dropTorch();
    return !isUsingTorch();
    }
  auto* it = itemInSlot(name);
  auto* sk = visual.visualSkeleton();
  if(it==nullptr || sk==nullptr || it->count()==0)
    return false;
  const auto bone = sk->findNode(name);
  if(bone==size_t(-1))
    return false;
  if(isPlayer() && owner.script().dmaDropVob(*this,*it))
    return false;
  const auto cls = it->clsId();
  auto mat = visual.transform();
  if(bone<visual.pose().boneCount())
    mat = visual.pose().bone(bone);
  auto* dropped = owner.addItemDyn(cls,mat,hnpc->symbol_index());
  if(dropped==nullptr)
    return false;
  dropped->setCount(1);
  invent.clearSlot(*this,name,false);
  invent.unequip(cls,*this);
  invent.delItem(cls,1,*this);
  return true;
  }

bool Npc::isSpellActive(int32_t spell) const {
  return visual.isSpellActive(spell,owner.tickCount());
  }

Item* Npc::currentArmor() {
  return invent.currentArmor();
  }

Item* Npc::currentMeleeWeapon() {
  return invent.currentMeleeWeapon();
  }

Item* Npc::currentRangedWeapon() {
  return invent.currentRangedWeapon();
  }

Item* Npc::currentShield() {
  return invent.currentShield();
  }

Vec3 Npc::mapWeaponBone() const {
  return visual.mapWeaponBone();
  }

Vec3 Npc::mapHeadBone() const {
  return visual.mapHeadBone();
  }

Vec3 Npc::mapBone(std::string_view bone) const {
  if(auto sk = visual.visualSkeleton()) {
    size_t id = sk->findNode(bone);
    if(id!=size_t(-1))
      return visual.mapBone(id);
    }

  Vec3 ret = {};
  ret.y = physic.centerY()-y;
  return ret+position();
  }

bool Npc::turnTo(float dx, float dz, bool noAnim, uint64_t dt) {
  return implTurnTo(dx,dz,noAnim?AnimationSolver::TurnType::None:AnimationSolver::TurnType::Std,dt);
  }

bool Npc::rotateTo(float dx, float dz, float step, AnimationSolver::TurnType anim, uint64_t dt) {
  //step *= (float(dt)/1000.f)*60.f/100.f;
  step *= (float(dt)/1000.f);

  if(dx==0.f && dz==0.f) {
    setAnimRotate(0);
    return false;
    }

  if(!isRotationAllowed())
    return false;

  // NB fix 271/273: the target almost inside the character - the direction to it changes every frame and it would spin. It
  // does turn (else it never attacks, the log: 17-49 cm, 34-51 degrees, 'turn'), but slowly
  if(nbNoSpinClose && currentTarget!=nullptr) {
    const auto d = currentTarget->position()-position();
    if(d.x*d.x+d.z*d.z<60.f*60.f)
      step *= 0.25f;
    }

  float a  = angleDir(dx,dz);
  float da = a-angle;

  if(anim == AnimationSolver::TurnType::None || std::cos(double(da)*M_PI/180.0)>0) {
    if(float(std::abs(int(da)%360))<=(step*2.f)) {
      setAnimRotate(0);
      setDirection(a);
      return false;
      }
    } else {
    visual.stopWalkAnim(*this);
    }

  const auto sgn = std::sin(double(da)*M_PI/180.0);
  if(sgn==0) {
    setAnimRotate(0);
    } else {
    const int rot = (sgn<0) ? +1 : -1;
    switch(anim) {
      case AnimationSolver::TurnType::Std:
        setAnimRotate(rot);
        break;
      case AnimationSolver::TurnType::None:
        setAnimRotate(0);
        break;
      case AnimationSolver::TurnType::Whirl:
        visual.setAnimWhirl(*this, rot);
        break;
      }
    setDirection(angle - float(rot)*step);
    }
  return true;
  }

bool Npc::isRotationAllowed() const {
  auto bs  = bodyStateMasked();
  bool air = (!isPlayer() && isInAir()) || isFallingDeep();
  return currentInteract==nullptr && !isFinishingMove() && bs!=BS_CLIMB && bs!=BS_LIE && !air;
  }

bool Npc::checkGoToNpcdistance(const Npc &other) {
  return fghAlgo.isInAttackRange(*this,other,owner.script());
  }

/// NB fix 304: the focus of the armed hero holds a dragon as far as the hero hits it (the same reach as the blow:
/// FightAlgo::prefferedAttackDistance with the extra reach), not only at the 3 m of the focus of the scripts
bool Npc::nbDragonInHitReach(const Npc& dragon) const {
  if(!isPlayer() || weaponState()==WeaponState::NoWeapon || !FightAlgo::nbIsDragon(dragon,owner.script()))
    return false;
  return fghAlgo.isInAttackRange(*this,dragon,owner.script());
  }

size_t Npc::itemCount(size_t id) const {
  return invent.itemCount(id);
  }

Item* Npc::activeWeapon() {
  return invent.activeWeapon();
  }

Item *Npc::getItem(size_t id) {
  return invent.getItem(id);
  }

void Npc::delItem(size_t item, uint32_t amount) {
  invent.delItem(item,amount,*this);
  }

void Npc::useItem(size_t item) {
  useItem(item,Item::NSLOT,false);
  }

void Npc::useItem(size_t item, uint8_t slotHint, bool force) {
  invent.use(item,*this,slotHint,force);
  }

void Npc::equipItem(size_t item) {
  auto* it = invent.getItem(item);
  if(it==nullptr)
    return;
  // Equip is idempotent. Inventory::use toggles equipment, including torches.
  if((uint32_t(it->itemFlag()) & uint32_t(ITM_TORCH))!=0) {
    setTorch(true);
    return;
    }
  invent.equip(item,*this,true);
  }

void Npc::setCurrentItem(size_t item) {
  invent.setCurrentItem(item);
  }

void Npc::equipBestWeapon(ItmFlags category) {
  if(category==ITM_CAT_NF)
    invent.equipBestMeleeWeapon(*this);
  else if(category==ITM_CAT_FF)
    invent.equipBestRangedWeapon(*this);
  }

void Npc::unequipItem(size_t item) {
  invent.unequip(item,*this);
  }

bool Npc::canSwitchWeapon() const {
  if(isUnconscious())
    return false;
  auto bs = bodyStateMasked();
  if(bs==BS_STAND || bs==BS_WALK || bs==BS_RUN || bs==BS_SNEAK || bs==BS_NONE)
    return true;
  return false;
  // return !(mvAlgo.isFalling() || mvAlgo.isInAir() || mvAlgo.isSlide() || mvAlgo.isSwim());
  }

bool Npc::closeWeapon(bool noAnim) {
  auto weaponSt=weaponState();
  if(weaponSt==WeaponState::NoWeapon)
    return true;
  if(!noAnim && !visual.startAnim(*this,WeaponState::NoWeapon))
    return false;
  visual.setAnimRotate(*this,0);
  if(isPlayer())
    setTarget(nullptr);
  invent.switchActiveWeapon(*this,Item::NSLOT);
  invent.putAmmunition(*this,0,"");
  if(noAnim) {
    visual.setToFightMode(WeaponState::NoWeapon);
    updateWeaponSkeleton();
    }
  hnpc->weapon      = 0;
  // clear spell-cast state
  castLevel        = CS_NoCast;
  currentSpellCast = size_t(-1);
  castNextTime     = 0;
  if(isPlayer())
    owner.sendPassivePerc(*this,*this,PERC_ASSESSREMOVEWEAPON);
  return true;
  }

bool Npc::drawWeaponFist() {
  if(!canSwitchWeapon())
    return false;
  auto weaponSt=weaponState();
  if(weaponSt==WeaponState::Fist)
    return true;
  if(weaponSt!=WeaponState::NoWeapon) {
    closeWeapon(false);
    return false;
    }

  if(isMonster()) {
    if(!visual.startAnim(*this,WeaponState::Fist))
      visual.setToFightMode(WeaponState::Fist);
    } else {
    if(!visual.startAnim(*this,WeaponState::Fist))
      return false;
    }

  invent.switchActiveWeaponFist();
  hnpc->weapon = 1;
  return true;
  }

bool Npc::drawWeaponMelee() {
  if(!canSwitchWeapon())
    return false;
  auto weaponSt=weaponState();
  if(weaponSt==WeaponState::Fist || weaponSt==WeaponState::W1H || weaponSt==WeaponState::W2H)
    return true;
  if(invent.currentMeleeWeapon()==nullptr)
    return drawWeaponFist();
  if(weaponSt!=WeaponState::NoWeapon) {
    closeWeapon(false);
    return false;
    }

  if(!setInteraction(nullptr,true))
    return false;

  auto& weapon = *invent.currentMeleeWeapon();
  auto  st     = weapon.is2H() ? WeaponState::W2H : WeaponState::W1H;
  if(!visual.startAnim(*this,st))
    return false;

  invent.switchActiveWeapon(*this,1);
  hnpc->weapon = (st==WeaponState::W1H ? 3:4);
  return true;
  }

bool Npc::drawWeaponBow() {
  if(!canSwitchWeapon())
    return false;
  auto weaponSt=weaponState();
  if(weaponSt==WeaponState::Bow || weaponSt==WeaponState::CBow || invent.currentRangedWeapon()==nullptr)
    return true;
  if(weaponSt!=WeaponState::NoWeapon) {
    closeWeapon(false);
    return false;
    }

  if(!setInteraction(nullptr,true))
    return false;

  auto& weapon = *invent.currentRangedWeapon();
  auto  st     = weapon.isCrossbow() ? WeaponState::CBow : WeaponState::Bow;
  if(!visual.startAnim(*this,st))
    return false;
  invent.switchActiveWeapon(*this,2);
  hnpc->weapon = (st==WeaponState::Bow ? 5:6);
  return true;
  }

bool Npc::drawMage(uint8_t slot) {
  if(!canSwitchWeapon())
    return false;
  Item* it = invent.currentSpell(uint8_t(slot-3));
  if(it==nullptr) {
    closeWeapon(false);
    return true;
    }
  return drawSpell(it->spellId());
  }

bool Npc::drawSpell(int32_t spell) {
  if(mvAlgo.isFalling() || mvAlgo.isSwim() || bodyStateMasked()==BS_CASTING)
    return false;
  auto weaponSt=weaponState();
  if(weaponSt!=WeaponState::NoWeapon && weaponSt!=WeaponState::Mage) {
    closeWeapon(false);
    return false;
    }

  if(!setInteraction(nullptr,true))
    return false;

  if(!visual.startAnim(*this,WeaponState::Mage))
    return false;

  invent.switchActiveSpell(spell,*this);
  hnpc->weapon = 7;

  updateWeaponSkeleton();
  return true;
  }

WeaponState Npc::weaponState() const {
  return visual.fightMode();
  }

bool Npc::canFinish(Npc& oth) {
  auto ws = weaponState();
  if(ws!=WeaponState::W1H && ws!=WeaponState::W2H)
    return false;

  if(!oth.isUnconscious())
    return false;

  if(!fghAlgo.isInFinishRange(*this,oth,owner.script()))
    return false;
  return true;
  }

bool Npc::doAttack(Anim anim, BodyState bs) {
  auto weaponSt = weaponState();
  if(weaponSt==WeaponState::NoWeapon || weaponSt==WeaponState::Mage)
    return false;

  if(mvAlgo.isSwim())
    return false;

  if(bs==BS_PARADE && hasState(BS_PARADE))
    return false;

  const auto wlk = walkMode();
  visual.setAnimRotate(*this,0);
  if(auto sq = visual.continueCombo(*this,anim,bs,weaponSt,wlk)) {
    // NB diagnostics (fix 47): which attack the hero plays and with which overlays of the animations (the rapier
    // of the fighter and of the master look otherwise than in the original). Once for every new combination.
    if(isPlayer()) {
      static std::string lastAtk;
      std::string ov;
      for(auto& n:visual.overlayNames())
        ov += n + " ";
      const std::string key = sq->name + "|" + ov;
      if(key!=lastAtk) {
        lastAtk = key;
        Log::i("[anim] hero attack ",sq->name," comb=",int(sq->comb.size())," comboLen=",int(visual.comboLength()),
               " hit1h=",hnpc->hitchance[TALENT_1H]," overlays: ",ov);
        }
      }
    // implAniWait(uint64_t(sq->atkTotalTime(visual.comboLength())+1));
    return true;
    }
  return false;
  }

void Npc::fistShoot() {
  doAttack(Anim::Attack,BS_HIT);
  }

bool Npc::blockFist() {
  auto weaponSt=weaponState();
  if(weaponSt!=WeaponState::Fist)
    return false;
  visual.setAnimRotate(*this,0);
  return setAnim(Anim::AttackBlock);
  }

bool Npc::finishingMove() {
  if(currentTarget==nullptr || !canFinish(*currentTarget))
    return false;

  // mods of Ikarus and LeGo (CoM) hook the finishing move of the player
  if(isPlayer() && !isFinishingMove() && owner.script().dmaFinishingMove(*this,*currentTarget))
    return false;

  if(doAttack(Anim::AttackFinish,BS_HIT)) {
    if(currentTarget->isPuppet()) {
      // the game of the owner finishes it off, see Npc::takePuppetFinish
      currentTarget->puppetFinish = true;
      return true;
      }
    currentTarget->lastHit = this;   // the killer: OTHER of ZS_DEAD (the experience of the player)
    if(owner.script().hasDma()) {
      // the mods of Ikarus and LeGo hook ChangeAttribute (CoM keeps its important characters alive, hit points stay 1)
      currentTarget->changeAttribute(ATR_HITPOINTS,-currentTarget->hnpc->attribute[ATR_HITPOINTS],false);
      if(currentTarget->hnpc->attribute[ATR_HITPOINTS]>0)
        return true;
      } else {
      currentTarget->hnpc->attribute[ATR_HITPOINTS] = 0;
      currentTarget->checkHealth(true,false);
      }
    owner.sendPassivePerc(*this,*this,*currentTarget,PERC_ASSESSMURDER);
    return true;
    }
  return false;
  }

void Npc::swingSword() {
  auto active=invent.activeWeapon();
  if(active==nullptr)
    return;
  doAttack(Anim::Attack,BS_HIT);
  }

bool Npc::swingSwordL() {
  auto active=invent.activeWeapon();
  if(active==nullptr)
    return false;
  return doAttack(Anim::AttackL,BS_HIT);
  }

bool Npc::swingSwordR() {
  auto active=invent.activeWeapon();
  if(active==nullptr)
    return false;
  return doAttack(Anim::AttackR,BS_HIT);
  }

bool Npc::blockSword() {
  auto active=invent.activeWeapon();
  if(active==nullptr)
    return false;
  return doAttack(Anim::AttackBlock,BS_PARADE);
  // return setAnimAngGet(Anim::AttackBlock,calcAniComb())!=nullptr;
  }

Npc::BeginCastResult Npc::beginCastSpell() {
  if(castLevel!=CS_NoCast)
    return BeginCastResult::BC_No;

  auto bs = bodyStateMasked();
  if(bs!=BS_STAND)
    return BeginCastResult::BC_No;

  auto active=invent.activeWeapon();
  if(active==nullptr)
    return BeginCastResult::BC_No;

  setAnimRotate(0);
  if(attribute(ATR_MANA)<=0) {
    setAnim(Anim::MagNoMana);
    return BeginCastResult::BC_NoMana;
    }

  // castLevel        = CS_Invest_0;
  owner.script().dmaSpellBegin(*this);
  currentSpellCast = active->clsId();
  castNextTime     = owner.tickCount();
  hnpc->aivar[88]  = 0; // HACK: clear AIV_SpellLevel
  manaInvested     = 0;

  const SpellCode code = SpellCode(owner.script().invokeMana(*this,currentTarget,manaInvested));
  ++nbCastBegun;   // NB fix 236
  switch(code) {
    case SPL_SENDSTOP:
    case SPL_DONTINVEST:
      // NB fix 229: the logic of the spell refused the cast (Spell_Logic_*: the price, a condition of NB) - in the log
      if(isPlayer())
        Log::i("[hero] spell refused: ",active->displayName()," (spell ",active->spellId(),", ",
               code==SPL_SENDSTOP ? "SPL_SENDSTOP" : "SPL_DONTINVEST",", mana ",attribute(ATR_MANA),")");
      setAnim(Anim::MagNoMana);
      castLevel        = CS_NoCast;
      currentSpellCast = size_t(-1);
      castNextTime     = 0;
      return BeginCastResult::BC_NoMana;
    case SPL_STATUS_CANINVEST_NO_MANADEC:
    case SPL_RECEIVEINVEST:
    case SPL_NEXTLEVEL: {
      ++manaInvested;
      auto ani = owner.script().spellCastAnim(*this,*active);
      if(!visual.startAnimSpell(*this,ani,true))
        Log::d("Couldn't start animation for spell '",currentSpellCast,"'");
      castLevel = CS_Invest_0;
      return BeginCastResult::BC_Invest;
      }
    case SPL_SENDCAST: {
      castLevel = CS_Cast_0;
      return BeginCastResult::BC_Cast;
      }
    default:
      Log::d("unexpected Spell_ProcessMana result: '",int(code),"' for spell '",currentSpellCast,"'");
      endCastSpell();
      return BeginCastResult::BC_No;
    }

  return BeginCastResult::BC_No;
  }

bool Npc::tickCast(uint64_t dt) {
  if(castLevel==CS_NoCast)
    return false;

  auto active = currentSpellCast!=size_t(-1) ? invent.getItem(currentSpellCast) : nullptr;

  if(currentSpellCast!=size_t(-1)) {
    if(active==nullptr || !active->isSpellOrRune() || isDown()) {
      // canot cast spell
      castLevel        = CS_NoCast;
      currentSpellCast = size_t(-1);
      castNextTime     = 0;
      return true;
      }

    if(!isPlayer() && currentTarget!=nullptr) {
      implTurnTo(*currentTarget,AnimationSolver::TurnType::None,dt);
      }
    }

  if(CS_Cast_0<=castLevel && castLevel<=CS_Cast_Last) {
    // cast anim
    if(active!=nullptr) {
      auto ani = owner.script().spellCastAnim(*this,*active);
      bool g2  = owner.version().game==2;
      if(g2 || visual.hasAnim(string_frm("T_MAGRUN_2_",ani,"CAST")))
        if(!visual.startAnimSpell(*this,ani,false))
          return true;
      }
    castLevel    = CastState(int(castLevel) + int(CS_Emit_0) - int(CS_Cast_0));
    castNextTime = 0;
    return true;
    }

  if((CS_Emit_0<=castLevel && castLevel<=CS_Emit_Last) || castLevel==CS_Finalize) {
    // final commit
    if(!setAnim(Npc::Anim::Idle))
      return true;
    if(castLevel!=CS_Finalize)
      commitSpell();
    castLevel        = CS_NoCast;
    currentSpellCast = size_t(-1);
    castNextTime     = 0;
    spellInfo        = 0;
    return false;
    }

  if(active==nullptr)
    return false;

  if(bodyStateMasked()!=BS_CASTING)
    return true;

  if(owner.tickCount()<castNextTime)
    return true;

  const SpellCode code = SpellCode(owner.script().invokeMana(*this,currentTarget,manaInvested));

  if(owner.version().game==1) {
    changeAttribute(ATR_MANA,-1,false);
    if(!isPlayer() && code!=SpellCode::SPL_SENDCAST)
      assert(attribute(ATR_MANA)>0);
    }

  if(!isPlayer() && aiExpectedInvest<=manaInvested) {
    endCastSpell();
    return true;
    }

  switch(code) {
    case SpellCode::SPL_NEXTLEVEL:
    case SpellCode::SPL_RECEIVEINVEST:
    case SpellCode::SPL_STATUS_CANINVEST_NO_MANADEC: {
      if(code==SPL_NEXTLEVEL) {
        int32_t castLvl = int(castLevel)-int(CS_Invest_0);
        if(castLvl<15)
          castLevel = CastState(castLevel+1);
        visual.setMagicWeaponKey(owner,SpellFxKey::Invest,castLvl+1);
        }
      auto& spl = owner.script().spellDesc(active->spellId());
      castNextTime += uint64_t(spl.time_per_mana);
      ++manaInvested;
      return true;
      }
    case SpellCode::SPL_DONTINVEST:
    case SpellCode::SPL_SENDCAST:
    case SpellCode::SPL_SENDSTOP: {
      if(code==SPL_DONTINVEST && isPlayer())
        return true;
      endCastSpell();
      return true;
      }
    default:
      Log::d("unexpected Spell_ProcessMana result: '",int(code),"' for spell '",currentSpellCast,"'");
      return false;
    }
  return true;
  }

void Npc::endCastSpell(bool playerCtrl) {
  if(castLevel<CS_Invest_0 || castLevel>CS_Invest_Last)
    return;
  int32_t castLvl = int(castLevel)-int(CS_Invest_0);
  if(!playerCtrl) {
    castLevel = CastState(castLvl+CS_Cast_0);
    return;
    }
  SpellCode code = SpellCode(owner.script().invokeManaRelease(*this,currentTarget,manaInvested));
  if(code==SpellCode::SPL_SENDCAST)
    castLevel = CastState(castLvl+CS_Cast_0); else
    castLevel = CS_Finalize;
  }

void Npc::setActiveSpellInfo(int32_t info) {
  spellInfo = info;
  }

int32_t Npc::activeSpellLevel() const {
  if(CS_Cast_0<=castLevel && castLevel<=CS_Cast_Last)
    return int(castLevel)-int(CS_Cast_0)+1;
  if(CS_Invest_0<=castLevel && castLevel<=CS_Invest_Last)
    return int(castLevel)-int(CS_Invest_0)+1;
  if(CS_Emit_0<=castLevel && castLevel<=CS_Emit_Last)
    return int(castLevel)-int(CS_Emit_0)+1;
  return 0;
  }

bool Npc::aimBow() {
  auto active=invent.activeWeapon();
  if(active==nullptr)
    return false;
  auto bs = bodyStateMasked();
  if(bs!=BS_STAND && bs!=BS_AIMNEAR && bs!=BS_AIMFAR && bs!=BS_HIT) {
    setAnim(Anim::Idle);
    return false;
    }
  if(!setAnim(Anim::AimBow))
    return false;
  visual.setAnimRotate(*this,0);
  return true;
  }

bool Npc::shootBow(Interactive* focOverride) {
  auto active=invent.activeWeapon();
  if(active==nullptr)
    return false;

  auto bs = bodyStateMasked();
  // NB fix 335: the hero shoots from the walk while he aims freely (he walks with the bow drawn)
  const bool fromMove = isPlayer() && (bs==BS_WALK || bs==BS_RUN || bs==BS_SNEAK);
  if(isPlayer() && !fromMove && bs!=BS_STAND && bs!=BS_AIMNEAR && bs!=BS_AIMFAR && bs!=BS_HIT)
    Tempest::Log::i("[hero] shot refused: body state ",int(bs));
  if(bs!=BS_STAND && bs!=BS_AIMNEAR && bs!=BS_AIMFAR && bs!=BS_HIT && !fromMove) {
    setAnim(Anim::Idle);
    return true;
    }

  const int32_t munition = active->handle().munition;
  if(!hasAmmunition())
    return false;

  // NB fix 335: from the walk there is no shooting animation (S_BOWSHOOT only follows the aim): the arrow flies at once and
  // the hero keeps walking. A pause between such shots instead of the reload animation
  if(fromMove) {
    const uint64_t now = owner.tickCount();
    if(now<nbMoveShotAt+1100)
      return false;
    nbMoveShotAt = now;
    } else
  if(!setAnim(Anim::Attack))
    return false;

  auto itm = invent.getItem(size_t(munition));
  if(itm==nullptr)
    return false;

  auto& b = owner.shootBullet(*itm,*this,currentTarget,focOverride);
  ++rangedProjectiles;

  invent.delItem(size_t(munition),1,*this);
  b.setOrigin(this);
  b.setDamage(DamageCalculator::rangeDamageValue(*this));

  auto rgn = currentRangedWeapon();
  if(isPlayer() && owner.playerAim()) {
    b.setHitChance(2.f);   // NB fix 322: the free aiming - the skill is in the scatter of the shot (World::shootBullet), no second roll
    owner.script().nbHeroStaminaCost(12);   // and the shot takes the stamina (12 of ATR_STAMINA_MAX*10, like the TrueShot needs)
    if(Gothic::inst().version().game==1 && rgn!=nullptr)
      b.setCritChance(float(talentsVl[rgn->isCrossbow() ? TALENT_CROSSBOW : TALENT_BOW])/100.f);
    } else
  if(Gothic::inst().version().game==1) {
    b.setHitChance(float(hnpc->attribute[ATR_DEXTERITY])/100.f);
    if(rgn!=nullptr && rgn->isCrossbow())
      b.setCritChance(float(talentsVl[TALENT_CROSSBOW])/100.f); else
      b.setCritChance(float(talentsVl[TALENT_BOW]     )/100.f);
    }
  else {
    if(rgn!=nullptr && rgn->isCrossbow())
      b.setHitChance(float(hnpc->hitchance[TALENT_CROSSBOW])/100.f); else
      b.setHitChance(float(hnpc->hitchance[TALENT_BOW]     )/100.f);
    }
  return true;
  }

bool Npc::hasAmmunition() const {
  auto active=invent.activeWeapon();
  if(active==nullptr)
    return false;
  const int32_t munition = active->handle().munition;
  if(munition<0 || invent.itemCount(size_t(munition))<=0)
    return false;
  return true;
  }

bool Npc::isEnemy(const Npc &other) const {
  return owner.script().personAttitude(*this,other)==ATT_HOSTILE;
  }

bool Npc::isDead() const {
  return owner.script().isDead(*this);
  }

bool Npc::isLie() const {
  return bodyStateMasked()==BS_LIE;
  }

bool Npc::isUnconscious() const {
  return owner.script().isUnconscious(*this);
  }

bool Npc::isDown() const {
  return isUnconscious() || isDead();
  }

bool Npc::isAttack() const {
  return owner.script().isAttack(*this);
  }

bool Npc::isTalk() const {
  return owner.script().isTalk(*this);
  }

bool Npc::isAttackAnim() const {
  return visual.pose().isAttackAnim();
  }

bool Npc::resetAttack() {
  // NB fix 95: the quick attack of New Balance - W after the blow "resets the position": the rest of the attack is cut off
  // and the hero stands in the stance of the fight at once, ready for the next blow
  if(!isAttackAnim() || isPrehit())
    return false;
  visual.interrupt();
  setAnim(Anim::Idle);
  return true;
  }

bool Npc::isPrehit() const {
  return visual.pose().isPrehit(owner.tickCount());
  }

bool Npc::isImmortal() const {
  return hnpc->flags & zenkit::NpcFlag::IMMORTAL;
  }

void Npc::setPerceptionTime(uint64_t time) {
  perceptionTime = time;
  }

uint64_t Npc::perceptionTimeClampt() const {
  return std::max<uint64_t>(perceptionTime, 1);
  }

void Npc::setPerceptionEnable(PercType t, size_t fn) {
  if(t>0 && t<PERC_Count)
    perception[t].func = fn;
  }

void Npc::setPerceptionDisable(PercType t) {
  if(t>0 && t<PERC_Count)
    perception[t].func = ScriptFn();
  }

void Npc::startDialog(Npc& pl) {
  if(pl.isDown() || pl.isInAir() || isPlayer())
    return;
  if(puppet)
    puppetInteract = true;
  // NB fix 163 (diagnostics): a talk - the state of the character, its perception of the talk and the flags of the
  // scripts that stop B_AssessTalk (CAMMODEON, HEROTRANS); once in 5 s for a character
  static std::unordered_map<const Npc*,uint64_t> nextLog;
  if(auto& at = nextLog[this]; owner.tickCount()>=at) {
    at = owner.tickCount()+5000;
    auto& sc     = owner.script();
    auto  fnName = [&](const ScriptFn& f) -> std::string_view {
      auto* s = f.isValid() ? sc.findSymbol(f.ptr) : nullptr;
      return s!=nullptr ? std::string_view(s->name()) : std::string_view("-");
      };
    Log::i("[ctx] talk: \"",displayName(),"\" state=",fnName(aiState.funcIni),
           " assessTalk=",fnName(perception[PERC_ASSESSTALK].func)," talk=",int(isTalk())," down=",int(isDown()),
           " CAMMODEON=",sc.nbIntVar("CAMMODEON")," HEROTRANS=",sc.nbIntVar("HEROTRANS"),
           " queue=",int(aiQueue.size()));
    }
  if(perceptionProcess(pl,nullptr,0,PERC_ASSESSTALK))
    setOther(&pl);
  }

bool Npc::perceptionProcess(Npc &pl) {
  static bool dbg = false;
  static int  kId = -1;
  if(dbg && hnpc->id!=kId)
    return false;

  if(isPlayer())
    return true;

  bool ret=false;
  if(processPolicy()!=NpcProcessPolicy::AiNormal) {
    perceptionNextTime = owner.tickCount()+perceptionTimeClampt();
    return ret;
    }

  const float quadDist = pl.qDistTo(*this);
  // NB fix 187: the bosses too (aivar[90], Im'Arah is a human mage) - their state, the target and the spell in the log
  constexpr size_t AIV_BOSS = 90;
  const bool nbBoss = hnpc->aivar[AIV_BOSS]!=0;
  if(NB_AI_TRACE && pl.isPlayer() && (!isHuman() || nbBoss) && !isDown() && quadDist<NB_AI_TRACE_DIST*NB_AI_TRACE_DIST &&
     owner.script().findSymbol("RX_ISSPACETNET")!=nullptr) {
    auto*       st     = owner.script().findSymbol(aiState.funcIni.ptr);
    const char* stName = (aiState.funcIni.isValid() && st!=nullptr ? st->name().c_str() : "<none>");
    float       range  = float(world().script().percRanges().at(PERC_ASSESSENEMY, hnpc->senses_range));
    if(nbAiTraceChanged(this,std::string(stName)+"|"+(currentTarget!=nullptr ? std::string(currentTarget->displayName()) : "-")+
                        (nbBoss ? "|"+std::to_string(int(weaponState()))+"|"+aiQueue.describe(2) : std::string())))
    Log::i("NB ai: ",displayName().data()," guild=",int(guild()),
           " state=",stName,
           " started=",int(aiState.started)," queue=",int(aiQueue.size()),
           " percEnemy=",int(hasPerc(PERC_ASSESSENEMY))," percDamage=",int(hasPerc(PERC_ASSESSDAMAGE)),
           " attitude=",int(owner.script().personAttitude(*this,pl)),
           " sense=",int(canSenseNpc(pl,true)),
           " dist=",int(std::sqrt(quadDist))," range=",int(range),
           " target=",(currentTarget!=nullptr ? (currentTarget->isPlayer() ? "hero" : currentTarget->displayName().data()) : "-"),
           " weapon=",int(weaponState()),
           " spell=",(nbBoss && invent.activeWeapon()!=nullptr && invent.activeWeapon()->isSpellOrRune() ? invent.activeWeapon()->spellId() : -1),
           " body=",int(bodyStateMasked())," ai=[",aiQueue.describe(4),"]");
    // NB fix 54: the same not empty AI queue for 5 s near the hero - what blocks the monster
    // NB fix 222: the same queue at two samples is not stuck when an action was taken in between (the golem started
    // ZS_MM_Attack anew again and again: SetWalkMode at each sample, but a new one each time)
    if(aiQueue.size()>0) {
      static std::unordered_map<const void*,std::tuple<std::string,uint64_t,bool>> stall;
      if(stall.size()>4096)
        stall.clear();
      auto  desc = aiQueue.describe(4)+"#"+std::to_string(nbAiPops);
      auto& e    = stall[this];
      if(std::get<0>(e)!=desc) {
        e = {desc,owner.tickCount(),false};
        }
      else if(!std::get<2>(e) && owner.tickCount()>std::get<1>(e)+5000) {
        std::get<2>(e) = true;
        // NB fix 197: what holds the queue - Npc::tick takes the next action only when the character is not in the air,
        // does not wait (AI_Wait, an animation, a dialog line), does not walk (go2) and does not cast
        const uint64_t now  = owner.tickCount();
        const auto     left = [now](uint64_t t) { return t>now ? int64_t(t-now) : int64_t(0); };
        int fightD = -1, fightPref = -1;
        if(currentTarget!=nullptr) {
          fightD    = int(std::sqrt(fghAlgo.qDistTo(*this,*currentTarget)));
          fightPref = int(fghAlgo.prefferedAttackDistance(*this,*currentTarget,owner.script()));
          }
        Log::i("NB ai: ",displayName().data()," STUCK 5 s: state=",stName," weapon=",int(weaponState()),
               " body=",int(bodyStateMasked())," ai=[",aiQueue.describe(4),"] inAir=",int(isInAir())," move=",int(mvAlgo.state()),
               " go2=",int(go2.flag),(go2.npc!=nullptr ? std::string(" ")+std::string(go2.npc->displayName()) : std::string()),
               " wait=",left(waitTime)," ani=",left(aniWaitTime)," out=",left(outWaitTime)," fai=",left(faiWaitTime),
               " walk=",int(walkMode())," cast=",int(currentSpellCast!=size_t(-1)),"/",int(castLevel),
               " frozen=",int(nbFrozen())," down=",int(isDown())," policy=",int(processPolicy()),   // NB fix 232
               " fight=",fightD,"/",fightPref," see=",int(currentTarget!=nullptr && canSeeNpc(*currentTarget,false)));
        }
      }
    }
  // NB fix 301: the ritual circle (Eye of Innos) - the mages stand with their backs/sides to the hero and the statues
  // block the ray, so Vatras never "saw" the hero and the important dialog (DIA_Vatras_AugeGeheilt) did not start until the
  // hero walked around. In ZS_CIRCLE the hero within the dialog range is noticed without the view cone and the ray.
  bool nbCircleNear = false;
  if(hasPerc(PERC_ASSESSPLAYER) && quadDist<=500.f*500.f && aiState.funcIni.isValid()) {
    auto* st = owner.script().findSymbol(aiState.funcIni.ptr);
    nbCircleNear = st!=nullptr && st->name()=="ZS_CIRCLE";
    }
  if(hasPerc(PERC_ASSESSPLAYER) && (nbCircleNear || canSenseNpc(pl,false)!=SensesBit::SENSE_NONE)) {
    if(nbCircleNear) {
      static uint64_t lastLog = 0;
      if(owner.tickCount()>lastLog+10000) {
        lastLog = owner.tickCount();
        Log::i("NB circle: ",displayName().data()," notices the hero at ",int(std::sqrt(quadDist))," cm (view cone and ray ignored), sense=",
               int(canSenseNpc(pl,false)));
        }
      }
    if(perceptionProcess(pl,nullptr,quadDist,PERC_ASSESSPLAYER)) {
      ret = true;
      }
    }

  Npc* enem=hasPerc(PERC_ASSESSENEMY) ? updateNearestEnemy() : nullptr;
  if(enem!=nullptr){
    float dist=qDistTo(*enem);
    if(perceptionProcess(*enem,nullptr,dist,PERC_ASSESSENEMY)){
      ret          = true;
      } else {
      nearestEnemy = nullptr;
      }
    }

  Npc* body=hasPerc(PERC_ASSESSBODY) ? updateNearestBody() : nullptr;
  if(body!=nullptr){
    float dist=qDistTo(*body);
    if(perceptionProcess(*body,nullptr,dist,PERC_ASSESSBODY)) {
      ret = true;
      }
    }

  // if(aiQueue.size()==0) // NOTE: Gothic1 fights
  perceptionNextTime = owner.tickCount()+perceptionTimeClampt();
  return ret;
  }

bool Npc::perceptionProcess(Npc &pl, Npc* victim, float quadDist, PercType perc) {
  if(NB_AI_TRACE && !aiState.started && aiState.funcIni.isValid() && (perc==PERC_ASSESSDAMAGE || perc==PERC_ASSESSENEMY) &&
     !isHuman() && owner.script().findSymbol("RX_ISSPACETNET")!=nullptr && nbAiTraceDue(&perception[perc],owner.tickCount())) {
    auto* st = owner.script().findSymbol(aiState.funcIni.ptr);
    Log::i("NB ai: ",displayName().data()," DROPS ",(perc==PERC_ASSESSDAMAGE ? "PERC_ASSESSDAMAGE" : "PERC_ASSESSENEMY"),
           ": the state ",(st!=nullptr ? st->name().c_str() : "?")," is not started, queue=",int(aiQueue.size()));
    }
  // NB fix 235: what happens to the perception of a blow ([fight] in the log)
  auto* self = this;
  const auto dmgDrop = [self,perc,&pl](const char* why) {
    if(perc==PERC_ASSESSDAMAGE) {
      ++self->nbDmgPercDrop;
      self->nbDmgPercWhy = std::string(why)+" ("+std::string(pl.displayName())+")";
      }
    };
  if(!aiState.started && aiState.funcIni.isValid()) {
    // avoid ugly soft-lock (ZS_MM_Attack <-> B_MM_AssessWarn) for the orks near ramp
    dmgDrop("the state is not started");
    return false;
    }

  float r = float(world().script().percRanges().at(perc, hnpc->senses_range));
  r = r*r;

  if(quadDist>r) {
    dmgDrop("out of the range of the perception");
    return false;
    }

  if(!hasPerc(perc))
    dmgDrop("no function for it");
  else if(perc==PERC_ASSESSDAMAGE)
    ++nbDmgPercRun;

  if(hasPerc(perc)) {
    if(isPlayer()) {   // NB fix 134: a perception of the hero runs a script - in the log
      auto* fn = owner.script().findSymbol(perception[perc].func.ptr);
      Log::i("[hero-ai] perception ",int(perc)," of the hero: ",(fn!=nullptr ? fn->name().c_str() : "?"),
             " (other: ",pl.displayName().data(),")");
      }
    owner.script().invokeState(this,&pl,victim,perception[perc].func);
    return true;
    }
  if(perc==PERC_ASSESSMAGIC && isPlayer()) {
    auto defaultFn = owner.script().playerPercAssessMagic();
    if(defaultFn.isValid())
      owner.script().invokeState(this,&pl,victim,defaultFn);
    return true;
    }
  return false;
  }

bool Npc::hasPerc(PercType perc) const {
  return perception[perc].func.isValid();
  }

uint64_t Npc::percNextTime() const {
  return perceptionNextTime;
  }

bool Npc::setInteraction(Interactive *id, bool quick) {
  if(currentInteract==id)
    return true;

  if(currentInteract!=nullptr) {
    return currentInteract->detach(*this,quick);
    }

  if(id==nullptr)
    return (currentInteract==nullptr);

  if(id->attach(*this)) {
    currentInteract = id;
    attachToPoint(nullptr); //NOTE: Fajeth campfire
    if(!quick) {
      visual.stopAnim(*this,"");
      setAnimRotate(0);
      }
    return true;
    }

  return false;
  }

void Npc::quitInteraction() {
  if(currentInteract==nullptr)
    return;
  if(invTorch)
    processDefInvTorch();
  setDirectionY(0);
  currentInteract=nullptr;
  }

void Npc::processDefInvTorch() {
  if(invTorch || isUsingTorch()) {
    visual.setTorch(invTorch,owner);
    invTorch = !invTorch;
    }
  }

void Npc::setDetectedMob(Interactive* id) {
  moveMob         = id;
  moveMobCacheKey = position();
  }

Interactive* Npc::detectedMob() const {
  if(currentInteract!=nullptr)
    return currentInteract;
  if((moveMobCacheKey-position()).quadLength()<10.f*10.f)
    return moveMob;
  return nullptr;
  }

bool Npc::isInState(ScriptFn stateFn) const {
  return aiState.funcIni==stateFn;
  }

std::string_view Npc::nbStateName() const {
  if(!aiState.funcIni.isValid())
    return "-";
  auto* st = owner.script().findSymbol(aiState.funcIni.ptr);
  return st!=nullptr ? std::string_view(st->name()) : std::string_view("?");
  }

std::string Npc::nbAiQueueDesc() const {
  return aiQueue.describe(4);
  }

std::string Npc::nbFightInfo() {
  if(currentTarget==nullptr)
    return "";
  const int fd   = int(std::sqrt(fghAlgo.qDistTo(*this,*currentTarget)));
  const int pref = int(fghAlgo.prefferedAttackDistance(*this,*currentTarget,owner.script()));
  auto& b = nbBlowStats()[this];
  return ", fight "+std::to_string(fd)+"/"+std::to_string(pref)+" cm, sees "+std::to_string(int(canSeeNpc(*currentTarget,false)))+
         ", blows given "+std::to_string(b.given)+" taken "+std::to_string(b.taken)+" stumbles "+std::to_string(b.stumbles);
  }

bool Npc::isInRoutine(ScriptFn stateFn) const {
  auto& rout = currentRoutine();
  return rout.callback==stateFn && aiState.funcIni==stateFn;
  }

bool Npc::wasInState(ScriptFn stateFn) const {
  return aiPrevState==stateFn;
  }

uint64_t Npc::stateTime() const {
  return owner.tickCount()-aiState.sTime;
  }

void Npc::setStateTime(int64_t time) {
  aiState.sTime = owner.tickCount()-uint64_t(time);
  }

void Npc::addRoutine(gtime s, gtime e, uint32_t callback, std::string_view point) {
  auto wp = world().findPoint(point,false);

  Routine r;
  r.start    = s;
  r.end      = e;
  r.callback = callback;
  r.point    = wp;
  if(wp==nullptr)
    r.fallbackName = point;
  routines.push_back(r);

  std::stable_sort(routines.begin(), routines.end(), [](const Routine& l, const Npc::Routine& r) {
    return l.start < r.start;
    });
  }

void Npc::excRoutine(size_t callback) {
  routines.clear();
  owner.script().invokeState(this,currentOther,currentVictim,callback);
  // (not from the end function of the state that is ended here: a state that changes the routine of its own character would end itself for ever)
  if(!isPlayer() && !stateEnding && !isTalk() && !isDown() && currentTarget==nullptr && owner.script().hasDma() && aiState.funcIni.isValid()) {
    // The scenes of the mods (CoM) move a character to another place with the new routine (B_StartOtherRoutine, TeleportNpcToWP): the state
    // of the old routine must not go on, the character would walk back to its free point (Ezekiel on the ship, after the teleport to the beach)
    // (the commands in the queue stay: the scripts that queue the change of the routine of the character queue the rest of the scene
    // for him as well, Fabio of Q102)
    clearGoTo();
    clearState(false);
    }
  // aiState.eTime = gtime();
  }

void Npc::multSpeed(float s) {
  mvAlgo.multSpeed(s);
  }

bool Npc::testMove(const Vec3& pos) {
  DynamicWorld::CollisionTest out;
  return physic.testMove(pos,out);
  }

bool Npc::tryMove(const Vec3& dp) {
  DynamicWorld::CollisionTest out;
  return tryMove(dp, out);
  }

bool Npc::tryMove(const Vec3& dp, DynamicWorld::CollisionTest& out) {
  return tryTranslate(Vec3(x,y,z) + dp, out);
  }

bool Npc::tryTranslate(const Vec3& to) {
  DynamicWorld::CollisionTest out;
  return tryTranslate(to,out);
  }

bool Npc::tryTranslate(const Vec3& to, DynamicWorld::CollisionTest& out) {
  switch(physic.tryMove(to, out)) {
    case DynamicWorld::MoveCode::MC_Fail:
      return false;
    case DynamicWorld::MoveCode::MC_Partial:
      setViewPosition(out.partial);
      return true;
    case DynamicWorld::MoveCode::MC_Skip:
    case DynamicWorld::MoveCode::MC_OK:
      setViewPosition(to);
      return true;
    }
  return false;
  }

Npc::JumpStatus Npc::tryJump() {
  float len = MoveAlgo::climbMove;
  float rot = rotationRad();
  float s   = std::sin(rot), c = std::cos(rot);
  Vec3  dp  = Vec3{len*c, 0, len*s};

  auto& g  = owner.script().guildVal();
  auto  gl = guild();

  if(isSlide() || isSwim() || isDive()) {
    JumpStatus ret;
    ret.anim   = Anim::Idle;
    return ret;
    }

  const float jumpLow = float(g.jumplow_height[gl]);
  const float jumpMid = float(g.jumpmid_height[gl]);
  const float jumpUp  = float(g.jumpup_height[gl]);

  auto pos0 = physic.position();

  JumpStatus ret;
  DynamicWorld::CollisionTest info;
  if(!mvAlgo.isJumpUp() && physic.testMove(pos0+dp,info)) {
    // jump forward
    ret.anim   = Anim::Jump;
    ret.noClimb = true;
    return ret;
    }

  auto  lnd   = owner.physic()->landRay(pos0 + dp + Vec3(0, jumpUp + jumpLow, 0));
  float jumpY = lnd.v.y;
  auto  pos1  = Vec3(pos0.x,jumpY,pos0.z);
  auto  pos2  = pos1 + dp;

  float dY    = jumpY - y;

  // A low obstacle with gaps (a fence): the ray above falls through the gaps and finds only the ground behind it, so there is
  // no ledge. If the top of the obstacle is in reach and the ground behind it is lower, climb to the top and go on from there.
  // Only for the player: the characters of the world follow their routes and must not start to jump over fences.
  auto vault = [&](JumpStatus& res) -> bool {
    if(!isPlayer() || mvAlgo.isJumpUp())
      return false;

    const float minH  = 40.f;
    const float from  = y + jumpMid + 20.f;
    const float range = jumpMid*2.f + 40.f;
    const Vec3  side  = Vec3{-s, 0, c}*10.f;

    float top = -1e9f;
    for(int i=1; i<=10; ++i) {
      for(int j=-1; j<=1; ++j) {
        const Vec3 at  = pos0 + dp*(float(i)/10.f) + side*float(j);
        auto       hit = owner.physic()->landRay(Vec3(at.x,from,at.z), range);
        if(hit.hasCol && hit.v.y>y+minH)
          top = std::max(top,hit.v.y);
        }
      }
    if(top<=y+minH || top>y+jumpMid)
      return false;

    // the ground behind: not much lower than the player, and lower than the top of the obstacle (else it is a slope, not a fence)
    auto behind = owner.physic()->landRay(Vec3(pos0.x+dp.x*1.6f,from,pos0.z+dp.z*1.6f), range);
    if(!behind.hasCol || behind.v.y<y-jumpMid || behind.v.y>top-20.f)
      return false;

    const float          h = top + 5.f;
    const Vec3           posTop(pos0.x,h,pos0.z);
    DynamicWorld::CollisionTest test;
    if(!physic.testMove(posTop,pos0,test) || !physic.testMove(posTop+dp,posTop,test))
      return false;

    res.anim    = (top-y<=jumpLow) ? Anim::JumpUpLow : Anim::JumpUpMid;
    res.height  = h;
    res.noClimb = false;
    return true;
    };

  if(dY<=0.f ||
     !physic.testMove(pos2,pos1,info)) {
    JumpStatus over;
    if(vault(over))
      return over;
    ret.anim    = Anim::JumpUp;
    ret.height  = y + jumpUp;
    ret.noClimb = true;
    return ret;
    }

  if(!physic.testMove(pos1,pos0,info) ||
     !physic.testMove(pos2,pos1,info)) {
    // check approximate path of climb failed
    ret.anim    = Anim::JumpUp;
    ret.noClimb = true;
    return ret;
    }

  if(dY>=jumpUp || dY>=jumpMid) {
    // Jump to the edge, and then pull up. Height: 200-350cm
    ret.anim   = Anim::JumpUp;
    ret.height = y + jumpUp;
    return ret;
    }

  DynamicWorld::CollisionTest out;
  if(mvAlgo.testSlide(Vec3{pos0.x,jumpY,pos0.z}+dp,out)) {
    // cannot climb to non angled surface
    ret.anim    = Anim::Jump;
    ret.noClimb = true;
    return ret;
    }

  if(mvAlgo.isJumpUp() && dY<=jumpLow + visual.pose().translateY()) {
    // jumpup -> climb
    ret.anim   = Anim::JumpHang;
    ret.height = jumpY;
    return ret;
    }

  if(mvAlgo.isJumpUp()) {
    ret.anim    = Anim::Idle;
    ret.noClimb = true;
    return ret;
    }

  if(dY<=jumpLow) {
    // Without using the hands, just big footstep. Height: 50-100cm
    ret.anim   = Anim::JumpUpLow;
    ret.height = jumpY;
    return ret;
    }

  if(dY<=jumpMid) {
    // Supported on the hands in one sentence. Height: 100-200cm
    ret.anim   = Anim::JumpUpMid;
    ret.height = jumpY;
    return ret;
    }

  return JumpStatus(); // error
  }

void Npc::startDive() {
  mvAlgo.startDive();
  }

void Npc::transformBack() {
  if(transformSpl==nullptr)
    return;
  transformSpl->undo(*this);
  setVisual(transformSpl->skeleton);
  setVisualBody(vHead,vTeeth,vColor,bdColor,body,head);
  closeWeapon(true);

  invent.updateView(*this);
  transformSpl.reset();
  }

std::vector<GameScript::DlgChoice> Npc::dialogChoices(Npc& player,const std::vector<uint32_t> &except,bool includeImp) {
  return owner.script().dialogChoices(player.hnpc,this->hnpc,except,includeImp);
  }

bool Npc::isAiQueueEmpty() const {
  return aiQueue.size()==0 &&
         go2.empty() &&
         waitTime<owner.tickCount();
  }

void Npc::aiWaitTillEnd(Npc& other) {
  if(&other==this)
    return;
  const uint32_t ticket = other.aiQueue.synchronize();
  aiPush(AiQueue::aiWaitTillEnd(other,ticket));
  }

/// The state and the queue of the character in words: the developer tools show who waits for whom in a scene
std::string Npc::debugAiQueue() const {
  std::string ret = "state ";
  if(aiState.funcIni.isValid()) {
    if(auto* sym = owner.script().findSymbol(aiState.funcIni.ptr))
      ret += sym->name();
    } else {
    ret += "-";
    }
  ret += ", queue:" + aiQueue.describe();
  if(!go2.empty())
    ret += ", walking";
  ret += ", body " + std::to_string(int(bodyStateMasked()));
  if(isInAir())    ret += " air";
  if(isSlide())    ret += " slide";
  if(isStanding()) ret += " standing";
  if(interactive()!=nullptr) ret += " mobsi";
  ret += " walk " + std::to_string(int(walkMode()));
  ret += " fall " + std::to_string(int(mvAlgo.falldownHeight()));
  {
  // what plays: the sequences with their time, the cause of a character that does not walk
  std::vector<Pose::LayerInfo> layers;
  visual.pose().layerInfo(layers,owner.tickCount());
  ret += ", plays";
  for(auto& l:layers)
    if(l.seq!=nullptr)
      ret += " [" + std::string(l.seq->name) + " " + std::to_string(l.elapsed) + "ms bs " + std::to_string(int(l.bs)) + "]";
  }
  if(waitTime>=owner.tickCount())
    ret += ", waiting " + std::to_string((waitTime-owner.tickCount())/1000) + "s";
  return ret;
  }

void Npc::debugDrainQueue(DrainReport& rep, int maxActions) {
  for(int n=0; n<maxActions && aiQueue.size()>0; ++n) {
    auto act = aiQueue.pop();
    ++rep.actions;
    switch(act.act) {
      case AI_Output:
      case AI_OutputSvm:
      case AI_OutputSvmOverlay: {
        if(act.s0.empty())
          break;
        ++rep.outputs;
        if(act.act==AI_Output) {
          if(Gothic::inst().messageByName(act.s0).empty())
            rep.issues.push_back("no text of the line (OU): "+act.s0);
          }
        break;
        }
      case AI_PlayAnim:
      case AI_PlayAnimBs: {
        if(act.s0.compare(0,5,"CALL ")==0) {
          owner.script().eventPlayAni(*this,act.s0);
          break;
          }
        if(!act.s0.empty() && act.s0!="T_NO" && !visual.hasAnim(act.s0))
          rep.issues.push_back("no animation "+act.s0+" in the model of "+std::string(displayName()));
        break;
        }
      case AI_Teleport:
        if(act.point!=nullptr)
          setPosition(act.point->position());
        break;
      case AI_StartState:
        if(!act.func.isValid())
          rep.issues.push_back("AI_StartState without a function");
        break;
      default:
        break;
      }
    }
  if(aiQueue.size()>0) {
    rep.issues.push_back("the queue of "+std::string(displayName())+" has not ended after "+std::to_string(maxActions)+" commands");
    aiQueue.clear();
    }
  }

bool Npc::isAiBusy() const {
  return !isAiQueueEmpty() ||
         aniWaitTime>=owner.tickCount() ||
         outWaitTime>=owner.tickCount();
  }

void Npc::clearAiQueue() {
  currentLookAt    = nullptr;
  currentLookAtNpc = nullptr;
  visual.setHeadRotation(0,0);

  aiQueue.clear();
  aiQueueOverlay.clear();
  aniWaitTime = 0;
  waitTime    = 0;
  faiWaitTime = 0;
  fghAlgo.onClearTarget();
  wayPath.clear();
  clearGoTo();
  }

void Npc::attachToPoint(const WayPoint *p) {
  currentFp     = p;
  currentFpLock = FpLock(currentFp);
  }

void Npc::clearGoTo() {
  if(!go2.empty()) {
    stopWalking();
    go2.clear();
    }
  }

void Npc::stopWalking() {
  if(setAnim(Anim::Idle))
    return;
  // hard stop
  stopWalkAnimation();
  }

void Npc::drawVobBox(DbgPainter& p) const {
  physic.debugDraw(p);

  p.setBrush(Tempest::Color(0,1,0));
  p.drawPoint(position());

  const auto cen = centerPosition();
  p.setBrush(Tempest::Color(0,0,1));
  p.drawPoint(cen);

  p.setPen(Tempest::Color(1,1,1));
  p.drawLine(cen, cen+Tempest::Vec3(0,25,0));
  p.setPen(Tempest::Color(1,1,0));
  p.drawLine(cen, cen+Tempest::Vec3(25,0,0));
  p.setPen(Tempest::Color(1,0.5f,0));
  p.drawLine(cen, cen+Tempest::Vec3(0,0,25));

  if(auto sk = visual.visualSkeleton()) {
    auto bbox = sk->bboxCol;

    auto tr = transform();
    tr.translate(0,visual.pose().translateY(),0);

    p.setPen(Color(1,0,0));
    p.drawObb(tr, bbox);
    }
  }

void Npc::drawVobRay(DbgPainter& p, const Npc& oth) const {
  const bool freeLos = true;
  const auto mid     = oth.physic.center();
  p.setPen(Color(0,1,0));

  if(canRayHitPoint(mid,freeLos)) {
    // mid of dead npc may endedup inside a wall; extra check for physical center
    p.drawLine(mapHeadBone(), mid);
    return;
    }
  if(oth.visual.visualSkeleton()==nullptr)
    return;
  if(oth.visual.visualSkeleton()->BIP01_HEAD==size_t(-1))
    return;
  auto head = oth.visual.mapHeadBone();
  if(canRayHitPoint(head,freeLos)) {
    p.drawLine(mapHeadBone(), head);
    return;
    }
  p.setPen(Color(1,0,0));
  p.drawLine(mapHeadBone(), head);
  }

bool Npc::canSeeNpc(const Npc &oth, bool freeLos) const {
  const auto mid = oth.physic.center();
  if(canRayHitPoint(mid,freeLos)) {
    // mid of dead npc may endedup inside a wall; extra check for physical center
    return true;
    }
  if(oth.visual.visualSkeleton()==nullptr)
    return false;
  if(oth.visual.visualSkeleton()->BIP01_HEAD==size_t(-1))
    return false;
  auto head = oth.visual.mapHeadBone();
  if(canRayHitPoint(head,freeLos))
    return true;
  return false;
  }

bool Npc::canSeeSource() const {
  const auto head = visual.mapHeadBone();
  const bool ret  = owner.sound()->canSeeSource(head);
  if(ret)
    return ret;
  if(currentLookAtNpc!=nullptr)
    return canSeeNpc(*currentLookAtNpc, false);
  return false;
  }

bool Npc::canRayHitPoint(const Tempest::Vec3 pos, bool freeLos, float extRange) const {
  float ang = freeLos ? 180.f : -1;
  return canRayHitPoint(pos, ang, extRange);
  }

bool Npc::canRayHitPoint(const Tempest::Vec3 pos, float angOverride, float extRange) const {
  const float range = float(hnpc->senses_range) + extRange;
  if(qDistTo(pos)>range*range)
    return false;
  // npc eyesight height by default
  return canRayHitPoint(visual.mapHeadBone(), pos, angOverride, extRange);
  }

bool Npc::canRayHitPoint(const Tempest::Vec3 self, const Tempest::Vec3 pos, float angOverride, float extRange) const {
  const float range = float(hnpc->senses_range) + extRange;
  if(qDistTo(pos)>range*range)
    return false;

  static const double ref = std::cos(100*M_PI/180.0); // spec requires +-100 view angle range
  const DynamicWorld* w   = owner.physic();
  bool freeLos = angOverride>=180.f;
  if(freeLos) {
    return !w->ray(self, pos).hasCol;
    }

  float dx  = self.x-pos.x, dz=self.z-pos.z;
  float dir = angleDir(dx,dz);
  float da  = float(M_PI)*(visual.viewDirection()-dir)/180.f;
  auto  ca  = angOverride > 0 ? std::cos(angOverride*M_PI/180.0) : ref;
  if(double(std::cos(da))<=ca) {
    if(!w->ray(self, pos).hasCol)
      return true;
    }
  return false;
  }

SensesBit Npc::canSenseNpc(const Npc &oth, bool freeLos, float extRange) const {
  // NOTE1: https://github.com/Try/OpenGothic/pull/589#issuecomment-2045897394
  // NOTE2: interacting with chest(lockpicking) or some MOBSI should not produce 'noise'
  // NOTE3: seem npc can't hear player in general case, and hearing relevant only for sendImmediatePerc cases
  const bool isNoisy = false;
  const auto mid     = oth.centerPosition();
  return canSenseNpc(mid,freeLos,isNoisy,extRange);
  }

SensesBit Npc::canSenseNpc(const Tempest::Vec3 pos, bool freeLos, bool isNoisy, float extRange) const {
  const float range = float(hnpc->senses_range)+extRange;
  if(qDistTo(pos)>range*range)
    return SensesBit::SENSE_NONE;

  SensesBit ret = SensesBit::SENSE_SMELL;

  if(isNoisy) {
    // no need to be in same room: https://github.com/Try/OpenGothic/issues/420
    ret = ret | SensesBit::SENSE_HEAR;
    }

  if((hnpc->senses & int32_t(SensesBit::SENSE_SEE))!=0 && canRayHitPoint(pos, freeLos, extRange)) {
    ret = ret | SensesBit::SENSE_SEE;
    }

  return ret & SensesBit(hnpc->senses);
  }

bool Npc::canSeeItem(const Item& it, bool freeLos) const {
  static const double ref = std::cos(100*M_PI/180.0); // spec requires +-100 view angle range

  const auto  itMid = it.midPosition();
  const auto  cen   = visual.mapHeadBone();
  const auto  dir   = itMid - cen;
  const float range = float(hnpc->senses_range);

  if(dir.quadLength()>range*range)
    return false;

  if(!freeLos) {
    float dx  = dir.x, dz = dir.z;
    float dir = angleDir(dx,dz);
    float da  = float(M_PI)*(visual.viewDirection()-dir)/180.f;
    if(double(std::cos(da))>ref)
      return false;
    }

  if(auto bbox = it.bBox()) {
    // npc eyesight height
    auto  at     = it.midPosition();
    auto  tMax   = (at - cen).length();
    auto  dir    = (at - cen)/tMax;
    float tHit   = DynamicWorld::rayBox(cen, dir, tMax, it.transform(), bbox[0], bbox[1]);

    const auto r = owner.physic()->ray(cen, cen+dir*tHit);
    if(r.hasCol)
      return false;
    } else {
    const auto r = owner.physic()->ray(cen, itMid);
    if(r.hasCol)
      return false;
    }

  return true;
  }

bool Npc::isAlignedToGround() const {
  auto gl = guild();
  return (owner.script().guildVal().surface_align[gl]!=0) || isDead() || isLie();
  }

Vec3 Npc::groundNormal() const {
  auto ground = mvAlgo.groundNormal();
  const bool align = isAlignedToGround();

  if(!align || mvAlgo.isInAir() || mvAlgo.isSwim())
    ground = {0,1,0};
  if(ground==Vec3())
    ground = {0,1,0};
  return ground;
  }

Matrix4x4 Npc::mkPositionMatrix() const {
  const auto ground = groundNormal();
  const bool align  = isAlignedToGround();

  float angY = mvAlgo.isDive() ? angleY : 0;
  if(nbNoSpinClose) {   // NB fix 276: Li'Kerh stays upright (no tilt to the ground, none from diving)
    angY = 0;
    }
  else if(align) {
    float rot  = rotationRad();
    float s    = std::sin(rot), c = std::cos(rot);
    auto  dir  = Vec3(c,0,s);
    auto  norm = Vec3::normalize(ground);

    float cx = Vec3::dotProduct(norm,dir);
    angY = -std::asin(cx)*180.f/float(M_PI);
    }

  Matrix4x4 mt = Matrix4x4();
  mt.identity();
  mt.translate(x,y,z);
  mt.rotateOY(90-angle-(isPlayer() ? moveYawDeg : 0.f));
  if(angY!=0)
    mt.rotateOX(-angY);
  if(isPlayer() && !align) {
    mt.rotateOZ(runAng);
    }
  mt.scale(sz[0],sz[1],sz[2]);
  return mt;
  }

void Npc::updateTransform() {
  updateAnimation(0, true);
  }

void Npc::updateAnimation(uint64_t dt, bool force) {
  {
    // NB fix 98: QUICK speeds up the animations of the player
    float scale = 1.f;
    if(auto* effects = owner.globalFx())
      scale = effects->modelTimeScale(*this);
    if(isPlayer())
      scale *= nbQuickSpeed;
    scale *= nbSpeed;   // NB fix 101
    scale *= nbAuraScale();   // NB fix 227: the auras of the necromancer
    if(nbFrozen())
      scale = 0.001f;   // NB fix 217: AST_FreezeNpc - the animation stands still
    visual.pose().setTimeScale(scale,owner.tickCount());
  }
  const auto camera = Gothic::inst().camera();
  if(isPlayer() && camera!=nullptr && camera->isFree())
    dt = 0;

  if(durtyTranform) {
    const auto ground = groundNormal();
    if(lastGroundNormal!=ground) {
      durtyTranform |= TR_Rot;
      lastGroundNormal = ground;
      }

    sfxWeapon.setPosition(x,y,z);
    Matrix4x4 pos;
    if(durtyTranform==TR_Pos) {
      pos = visual.transform();
      pos.set(3,0,x);
      pos.set(3,1,y);
      pos.set(3,2,z);
      } else {
      pos = mkPositionMatrix();
      }

    visual.setObjMatrix(pos,false);
    durtyTranform = 0;
    }

  bool syncAtt = visual.updateAnimation(this,nullptr,owner,dt,force);
  if(syncAtt)
    visual.syncAttaches();
  }

bool Npc::nbIsWaiting() const {
  return waitTime>=owner.tickCount();
  }

void Npc::nbStopWait() {
  waitTime = 0;
  }
