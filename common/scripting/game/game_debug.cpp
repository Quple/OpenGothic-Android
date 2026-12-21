#include "scripting/gameapi.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <map>

#include "camera.h"
#include "game/compatibility/gaplog.h"
#include "game/dialogtest.h"
#include "scripting/modhost.h"
#include "scripting/modutil.h"
#include "game/gamescript.h"
#include "gothic.h"
#include "game/playercontrol.h"
#include "ui/debugui.h"
#include "utils/autorun.h"
#include "utils/keycodec.h"
#include "resources.h"
#include <Tempest/Log>
#include "utils/gamelog.h"
#include "world/objects/npc.h"
#include "world/objects/item.h"
#include "world/objects/interactive.h"
#include "world/focus.h"
#include "world/triggers/touchdamage.h"
#include "world/triggers/earthquake.h"
#include "world/triggers/movetrigger.h"
#include "world/waypoint.h"
#include "world/world.h"

using namespace Scripting;

/// debug: for the developers of mods and of the game: the log of the game, the symbols and the functions of the
/// scripts of the game (Daedalus), the triggers and the points of the world. The menu mods/devtools is made of it.
namespace {

World* world() {
  return Gothic::inst().world();
  }

bool contains(std::string_view text, std::string_view filter) {
  if(filter.empty())
    return true;
  auto it = std::search(text.begin(),text.end(),filter.begin(),filter.end(),[](char a, char b) {
    return std::toupper(static_cast<unsigned char>(a))==std::toupper(static_cast<unsigned char>(b));
    });
  return it!=text.end();
  }

uint32_t number(JSContext* ctx, int argc, JSValueConst* argv, int at, uint32_t def) {
  uint32_t v = def;
  if(at<argc && !JS_IsUndefined(argv[at]) && JS_ToUint32(ctx,&v,argv[at])<0) {
    JS_FreeValue(ctx,JS_GetException(ctx));
    return def;
    }
  return v;
  }

const char* typeName(zenkit::DaedalusDataType t) {
  switch(t) {
    case zenkit::DaedalusDataType::VOID:      return "void";
    case zenkit::DaedalusDataType::FLOAT:     return "float";
    case zenkit::DaedalusDataType::INT:       return "int";
    case zenkit::DaedalusDataType::STRING:    return "string";
    case zenkit::DaedalusDataType::CLASS:     return "class";
    case zenkit::DaedalusDataType::FUNCTION:  return "func";
    case zenkit::DaedalusDataType::PROTOTYPE: return "prototype";
    case zenkit::DaedalusDataType::INSTANCE:  return "instance";
    default: break;
    }
  return "?";
  }

// --- log

/// debug.log(after, max) -> {serial, lines: [[level, text], ...]}: the lines after the serial; level 0 is info, 1 error, 2 debug
JSValue log(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const uint64_t after = number(ctx,argc,argv,0,0);
  const size_t   max   = std::min<size_t>(number(ctx,argc,argv,1,400),2000);

  std::vector<GameLog::Line> lines;
  const uint64_t last = GameLog::since(after,max,lines);

  JSValue arr = JS_NewArray(ctx);
  for(uint32_t i=0; i<lines.size(); ++i) {
    JSValue e = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx,e,0,JS_NewInt32(ctx,int32_t(lines[i].level)));
    JS_SetPropertyUint32(ctx,e,1,JS_NewString(ctx,lines[i].text.c_str()));
    JS_SetPropertyUint32(ctx,arr,i,e);
    }
  JSValue ret = JS_NewObject(ctx);
  // when there are more lines than the answer holds, the next call goes on after the last one that was given
  const uint64_t serial = lines.empty() ? std::max<uint64_t>(after,last) : lines.back().serial;
  JS_SetPropertyStr(ctx,ret,"serial",JS_NewFloat64(ctx,double(serial)));
  // the serial of the newest line of the log: a later debug.log(last) has only what came after
  JS_SetPropertyStr(ctx,ret,"last",JS_NewFloat64(ctx,double(last)));
  JS_SetPropertyStr(ctx,ret,"lines",arr);
  return ret;
  }

// --- scripts of the game

/// debug.functions(filter, max) -> names of the functions of the scripts that have the text in the name
JSValue functions(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  JSValue arr = JS_NewArray(ctx);
  auto*   w   = world();
  if(w==nullptr)
    return arr;

  const std::string filter = argc>0 ? js::str(ctx,argv[0]) : std::string();
  const size_t      max    = std::min<size_t>(number(ctx,argc,argv,1,100),1000);
  auto&             vm     = w->script().getVm();
  uint32_t          n      = 0;
  for(auto& s:vm.symbols()) {
    if(s.type()!=zenkit::DaedalusDataType::FUNCTION || s.is_member() || !contains(s.name(),filter))
      continue;
    JS_SetPropertyUint32(ctx,arr,n++,JS_NewString(ctx,s.name().c_str()));
    if(n>=max)
      break;
    }
  return arr;
  }

/// debug.symbols(filter, max) -> names of the variables and the constants
JSValue symbols(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  JSValue arr = JS_NewArray(ctx);
  auto*   w   = world();
  if(w==nullptr)
    return arr;

  const std::string filter = argc>0 ? js::str(ctx,argv[0]) : std::string();
  const size_t      max    = std::min<size_t>(number(ctx,argc,argv,1,100),1000);
  auto&             vm     = w->script().getVm();
  uint32_t          n      = 0;
  for(auto& s:vm.symbols()) {
    const auto t = s.type();
    if(s.is_member() || (t!=zenkit::DaedalusDataType::INT && t!=zenkit::DaedalusDataType::FLOAT && t!=zenkit::DaedalusDataType::STRING))
      continue;
    if(s.name().find('.')!=std::string::npos || !contains(s.name(),filter))
      continue;
    JS_SetPropertyUint32(ctx,arr,n++,JS_NewString(ctx,s.name().c_str()));
    if(n>=max)
      break;
    }
  return arr;
  }

/// debug.signature(name) -> "func int NAME(int a, string b)" or null
JSValue signature(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  if(w==nullptr || argc<1)
    return JS_NULL;
  auto& vm  = w->script().getVm();
  auto* sym = vm.find_symbol_by_name(js::str(ctx,argv[0]));
  if(sym==nullptr || sym->type()!=zenkit::DaedalusDataType::FUNCTION)
    return JS_NULL;

  std::string text = std::string("func ")+(sym->has_return() ? typeName(sym->rtype()) : "void")+" "+sym->name()+"(";
  for(uint32_t i=0; i<sym->count(); ++i) {
    auto* p = vm.find_symbol_by_index(sym->index()+1+i);
    if(p==nullptr)
      break;
    if(i>0)
      text += ", ";
    text += typeName(p->type());
    text += " ";
    auto name = p->name();
    const auto dot = name.rfind('.');
    text += dot==std::string::npos ? name : name.substr(dot+1);
    }
  text += ")";
  return JS_NewString(ctx,text.c_str());
  }

/// debug.call(name, args, {self, other}) -> {ok, result, error}
/// The arguments are in the order of the declaration: numbers, strings, a character for a parameter of a class.
/// self and other are the characters of the call, as for a script of a dialog.
JSValue call(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  JSValue ret = JS_NewObject(ctx);
  auto fail = [&](const std::string& text) {
    JS_SetPropertyStr(ctx,ret,"ok",JS_FALSE);
    JS_SetPropertyStr(ctx,ret,"error",JS_NewString(ctx,text.c_str()));
    return ret;
    };

  auto* w = world();
  if(w==nullptr || argc<1)
    return fail("there is no game");
  auto& vm   = w->script().getVm();
  auto* sym  = vm.find_symbol_by_name(js::str(ctx,argv[0]));
  if(sym==nullptr || sym->type()!=zenkit::DaedalusDataType::FUNCTION)
    return fail("there is no such function");

  Npc* self  = nullptr;
  Npc* other = nullptr;
  if(argc>2 && JS_IsObject(argv[2])) {
    JSValue a = JS_GetPropertyStr(ctx,argv[2],"self");
    JSValue b = JS_GetPropertyStr(ctx,argv[2],"other");
    if(JS_IsObject(a)) self  = game::resolveNpc(ctx,a);
    if(JS_IsObject(b)) other = game::resolveNpc(ctx,b);
    JS_FreeValue(ctx,a);
    JS_FreeValue(ctx,b);
    }

  const uint32_t count = sym->count();
  JSValue list = argc>1 ? argv[1] : JS_UNDEFINED;
  std::vector<Npc*> characters(count,nullptr);
  // Validate instance arguments before putting anything on the VM stack.
  for(uint32_t i=0; i<count; ++i) {
    auto* parameter = vm.find_symbol_by_index(sym->index()+1+i);
    if(parameter==nullptr)
      return fail("invalid parameter symbol");
    if(parameter->type()!=zenkit::DaedalusDataType::INSTANCE) {
      // an object for a number or a string would be pushed as 0 or "[object Object]" without a word
      JSValue value = JS_IsArray(list) ? JS_GetPropertyUint32(ctx,list,i) : JS_UNDEFINED;
      const bool object = JS_IsObject(value);
      JS_FreeValue(ctx,value);
      if(object)
        return fail("parameter "+std::to_string(i+1)+" is "+typeName(parameter->type())+", not a character (for MEM_InstToPtr(hero) pass debug.symbol(\"HERO\").index)");
      continue;
      }
    JSValue value = JS_IsArray(list) ? JS_GetPropertyUint32(ctx,list,i) : JS_UNDEFINED;
    characters[i] = JS_IsObject(value) ? game::resolveNpc(ctx,value) : nullptr;
    JS_FreeValue(ctx,value);
    if(characters[i]==nullptr)
      return fail("parameter "+std::to_string(i+1)+" is a character");
    }
  std::shared_ptr<zenkit::DaedalusInstance> prevSelf, prevOther;
  auto* gs = vm.global_self();
  auto* go = vm.global_other();
  if(self!=nullptr)  { prevSelf  = gs->get_instance(); gs->set_instance(self->handlePtr()); }
  if(other!=nullptr) { prevOther = go->get_instance(); go->set_instance(other->handlePtr()); }
  auto restore = [&]() {
    if(self!=nullptr)  gs->set_instance(prevSelf);
    if(other!=nullptr) go->set_instance(prevOther);
    };

  try {
    for(uint32_t i=0; i<count; ++i) {
      auto* p = vm.find_symbol_by_index(sym->index()+1+i);
      JSValue v = JS_IsArray(list) ? JS_GetPropertyUint32(ctx,list,i) : JS_UNDEFINED;
      switch(p->type()) {
        case zenkit::DaedalusDataType::FLOAT: {
          double d = 0;
          JS_ToFloat64(ctx,&d,v);
          vm.push_float(float(d));
          break;
          }
        case zenkit::DaedalusDataType::STRING:
          vm.push_string(js::str(ctx,v));
          break;
        case zenkit::DaedalusDataType::INSTANCE: {
          vm.push_instance(characters[i]->handlePtr());
          break;
          }
        default: {
          int32_t d = 0;
          JS_ToInt32(ctx,&d,v);
          vm.push_int(d);
          break;
          }
        }
      JS_FreeValue(ctx,v);
      }

    vm.invoke_function(sym);
    JS_SetPropertyStr(ctx,ret,"ok",JS_TRUE);
    if(sym->has_return()) {
      switch(sym->rtype()) {
        case zenkit::DaedalusDataType::FLOAT:  JS_SetPropertyStr(ctx,ret,"result",JS_NewFloat64(ctx,double(vm.pop_float()))); break;
        case zenkit::DaedalusDataType::STRING: JS_SetPropertyStr(ctx,ret,"result",JS_NewString(ctx,vm.pop_string().c_str())); break;
        default:                               JS_SetPropertyStr(ctx,ret,"result",JS_NewInt32(ctx,vm.pop_int())); break;
        }
      }
    }
  catch(const std::exception& e) {
    restore();
    return fail(e.what());
    }
  restore();
  return ret;
  }

/// debug.symbol(name) -> {type, value} or null; a variable of an instance has "instance": the name of the instance it points to, or null
JSValue symbol(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  if(w==nullptr || argc<1)
    return JS_NULL;
  auto* sym = w->script().getVm().find_symbol_by_name(js::str(ctx,argv[0]));
  if(sym==nullptr || sym->is_member())
    return JS_NULL;

  JSValue ret = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx,ret,"type",JS_NewString(ctx,typeName(sym->type())));
  JS_SetPropertyStr(ctx,ret,"const",JS_NewBool(ctx,sym->is_const()));
  JS_SetPropertyStr(ctx,ret,"index",JS_NewUint32(ctx,sym->index()));
  try {
    switch(sym->type()) {
      case zenkit::DaedalusDataType::INT:    JS_SetPropertyStr(ctx,ret,"value",JS_NewInt32(ctx,sym->get_int()));              break;
      case zenkit::DaedalusDataType::FLOAT:  JS_SetPropertyStr(ctx,ret,"value",JS_NewFloat64(ctx,double(sym->get_float()))); break;
      case zenkit::DaedalusDataType::STRING: JS_SetPropertyStr(ctx,ret,"value",JS_NewString(ctx,sym->get_string().c_str()));  break;
      case zenkit::DaedalusDataType::INSTANCE: {
        // what the variable of the instance points to: the instance of a character or an item (its symbol), null if none
        auto inst = sym->get_instance();
        if(inst==nullptr) {
          JS_SetPropertyStr(ctx,ret,"instance",JS_NULL);
          break;
          }
        auto* is = w->script().getVm().find_symbol_by_index(inst->symbol_index());
        JS_SetPropertyStr(ctx,ret,"instance",JS_NewString(ctx,is!=nullptr ? is->name().c_str() : "?"));
        break;
        }
      default: break;
      }
    }
  catch(const std::exception&) {
    // a symbol without a value
    }
  return ret;
  }

/// debug.setSymbol(name, value): true if it was set
JSValue setSymbol(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  if(w==nullptr || argc<2)
    return JS_FALSE;
  auto* sym = w->script().getVm().find_symbol_by_name(js::str(ctx,argv[0]));
  if(sym==nullptr || sym->is_member())
    return JS_FALSE;
  try {
    switch(sym->type()) {
      case zenkit::DaedalusDataType::INT: {
        int32_t v = 0;
        JS_ToInt32(ctx,&v,argv[1]);
        sym->set_int(v);
        return JS_TRUE;
        }
      case zenkit::DaedalusDataType::FLOAT: {
        double v = 0;
        JS_ToFloat64(ctx,&v,argv[1]);
        sym->set_float(float(v));
        return JS_TRUE;
        }
      case zenkit::DaedalusDataType::STRING:
        sym->set_string(js::str(ctx,argv[1]));
        return JS_TRUE;
      default: break;
      }
    }
  catch(const std::exception&) {
    }
  return JS_FALSE;
  }

/// debug.ikarus() -> what the layer for Ikarus and LeGo has to say, "" if the mod does not use them
JSValue ikarus(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  auto* w = world();
  return JS_NewString(ctx,w==nullptr ? "" : w->script().dmaReport().c_str());
  }

/// debug.gaps() -> the gaps of the compatibility layer as JSON text ({total, gaps:[{kind, address, name, class, stack, count}]}),
/// see game/compatibility/gaplog.h; debug.gaps(true) also writes ikarus-gaps.json
JSValue gaps(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto& g = Compatibility::GapLog::inst();
  if(argc>0 && JS_ToBool(ctx,argv[0])>0)
    g.flush();
  return JS_NewString(ctx,g.json().c_str());
  }

// --- the world

/// debug.placeOnGround(npc, waypoint, dx, dz) -> landing position or null.
/// Resolve each offset against terrain; a waypoint's Y is not valid nearby.
JSValue placeOnGround(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* npc = argc>0 ? game::resolveNpc(ctx,argv[0]) : nullptr;
  if(npc==nullptr || argc<2)
    return JS_NULL;
  auto& w = npc->world();
  auto* wp = w.findPoint(js::str(ctx,argv[1]),false);
  if(wp==nullptr)
    return JS_NULL;
  double dx = 0, dz = 0;
  if((argc>2 && JS_ToFloat64(ctx,&dx,argv[2])<0) ||
     (argc>3 && JS_ToFloat64(ctx,&dz,argv[3])<0))
    return JS_EXCEPTION;
  if(!std::isfinite(dx) || !std::isfinite(dz) || std::abs(dx)>2000 || std::abs(dz)>2000)
    return JS_NULL;

  const auto old = npc->position();
  const auto aim = wp->position()+Tempest::Vec3(float(dx),0,float(dz));
  for(int radius=0; radius<=200; radius+=50) {
    const int samples = radius==0 ? 1 : 8;
    for(int i=0; i<samples; ++i) {
      const float angle = float(i)*float(2*M_PI)/float(samples);
      auto p = aim+Tempest::Vec3(std::cos(angle)*float(radius),0,std::sin(angle)*float(radius));
      auto hit = w.physic()->landRay(p+Tempest::Vec3(0,500,0),1100);
      if(!hit.hasCol || hit.n.y<0.65f || std::abs(hit.v.y-aim.y)>500)
        continue;
      p.y = hit.v.y+5;
      npc->setPosition(p);
      const bool blocked = npc->hasCollision();
      npc->setPosition(old);
      if(blocked)
        continue;
      if(!npc->setInteraction(nullptr,true))
        return JS_NULL;
      npc->clearAiQueue();
      npc->clearSpeed();
      npc->stopAnim("");
      npc->setAnim(Npc::Anim::Idle);
      npc->setPosition(p);
      npc->updateTransform();
      if(npc->isPlayer()) {
        if(auto* camera = Gothic::inst().camera())
          camera->reset(npc);
        }
      JSValue ret = JS_NewObject(ctx);
      JS_SetPropertyStr(ctx,ret,"x",JS_NewFloat64(ctx,p.x));
      JS_SetPropertyStr(ctx,ret,"y",JS_NewFloat64(ctx,p.y));
      JS_SetPropertyStr(ctx,ret,"z",JS_NewFloat64(ctx,p.z));
      return ret;
      }
    }
  return JS_NULL;
  }

/// debug.parkNpc(npc): leave a disposable character under queue control only.
/// Unlike a puppet it still processes AI commands, including aiming/shooting.
JSValue parkNpc(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* npc = argc>0 ? game::resolveNpc(ctx,argv[0]) : nullptr;
  if(npc==nullptr || npc->isPlayer() || npc->isPuppet())
    return JS_FALSE;
  npc->clearState(true);
  npc->excRoutine(size_t(-1));
  npc->clearAiQueue();
  npc->setTarget(nullptr);
  npc->setOther(nullptr);
  npc->handlePtr()->daily_routine = 0;
  npc->handlePtr()->start_aistate  = 0;
  for(size_t i=0; i<PERC_Count; ++i)
    npc->setPerceptionDisable(PercType(i));
  npc->setAttitude(ATT_FRIENDLY);
  npc->setTempAttitude(ATT_FRIENDLY);
  return JS_TRUE;
  }

/// debug.queues(radius) -> ["name (distance): state ..., queue: ..."]: the characters near the player that are busy with a queue of
/// commands. For a scene that does not go on: who waits for whom.
JSValue queues(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  JSValue arr = JS_NewArray(ctx);
  auto*   w   = world();
  auto*   pl  = Gothic::inst().player();
  if(w==nullptr || pl==nullptr)
    return arr;
  double radius = 6000;
  if(argc>0)
    JS_ToFloat64(ctx,&radius,argv[0]);
  uint32_t n = 0;
  for(uint32_t i=0, c=w->npcCount(); i<c && n<60; ++i) {
    auto* npc = w->npcById(i);
    if(npc==nullptr)
      continue;
    const float dist = (npc->position()-pl->position()).length();
    if(double(dist)>radius || (npc->isAiQueueEmpty() && !npc->isPlayer() && npc->weaponState()==WeaponState::NoWeapon))
      continue;
    if(npc->isAiQueueEmpty() && !npc->isPlayer())
      continue;
    std::string line = std::string(npc->displayName()) + " (" + std::to_string(int(dist)) + "): " + npc->debugAiQueue();
    JS_SetPropertyUint32(ctx,arr,n++,JS_NewString(ctx,line.c_str()));
    }
  return arr;
  }

/// debug.findNpc(name) -> ["name (distance) x y z: state ..."]: the characters of the world whose name contains the text (also those that
/// are far from the player: a scene that has to move them somewhere)
/// debug.findNpc(name, maxDistance): only those nearer to the player than maxDistance (the rats of the ship among the rats of the world)
JSValue findNpc(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  JSValue arr = JS_NewArray(ctx);
  auto*   w   = world();
  auto*   pl  = Gothic::inst().player();
  if(w==nullptr || pl==nullptr || argc<1)
    return arr;
  const char* q = JS_ToCString(ctx,argv[0]);
  if(q==nullptr)
    return arr;
  std::string key = q;
  JS_FreeCString(ctx,q);
  double maxDist = 0;
  if(argc>1)
    JS_ToFloat64(ctx,&maxDist,argv[1]);
  for(auto& c:key)
    c = char(std::tolower(static_cast<unsigned char>(c)));

  uint32_t n = 0;
  for(uint32_t i=0, c=w->npcCount(); i<c && n<20; ++i) {
    auto* npc = w->npcById(i);
    if(npc==nullptr)
      continue;
    std::string name = std::string(npc->displayName());
    std::string low  = name;
    for(auto& ch:low)
      ch = char(std::tolower(static_cast<unsigned char>(ch)));
    if(low.find(key)==std::string::npos)
      continue;
    auto p = npc->position();
    if(maxDist>0 && (p-pl->position()).length()>maxDist)
      continue;
    std::string line = name + " #" + std::to_string(i) + " (" + std::to_string(int((p-pl->position()).length())) + ") at " +
                       std::to_string(int(p.x)) + " " + std::to_string(int(p.y)) + " " + std::to_string(int(p.z)) + ": " + npc->debugAiQueue();
    if(auto* wp = npc->currentWayPoint())
      line += ", way point " + wp->name;
    {
    // what the character stands on: the first surface under a point 100 above him and the first under the point of his routine
    auto r0 = w->physic()->landRay(p+Tempest::Vec3(0,100,0));
    line += r0.hasCol ? ", ground y " + std::to_string(int(r0.v.y)) : std::string(", no ground");
    if(auto* wp0 = npc->currentWayPoint())
      line += " (way point y " + std::to_string(int(wp0->position().y)) + ", ground of it " + std::to_string(int(wp0->groundPos.y)) + ")";
    }
    {
    // C_NPC.WP, the point of the routine that the conditions of the dialogs compare with (Npc_GetDistToWP)
    const std::string rtn = std::string(npc->handle().wp);
    line += ", C_NPC.WP '" + rtn + "'";
    if(auto* rwp = w->findWayPoint(rtn))
      line += " (" + std::to_string(int(std::sqrt(npc->qDistTo(rwp)))) + ")"; else
      line += " (not a way point)";
    }
    JS_SetPropertyUint32(ctx,arr,n++,JS_NewString(ctx,line.c_str()));
    }
  return arr;
  }

/// debug.moveNpc(name, mode) -> text or null: "home" puts the first character with the name at the point of its routine (C_NPC.WP), "here"
/// next to the player, "go" the player next to the character. For the characters that are stuck.
JSValue moveNpc(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w  = world();
  auto* pl = Gothic::inst().player();
  if(w==nullptr || pl==nullptr || argc<2)
    return JS_NULL;
  std::string key = js::str(ctx,argv[0]);
  const std::string mode = js::str(ctx,argv[1]);
  for(auto& c:key)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  for(uint32_t i=0, c=w->npcCount(); i<c; ++i) {
    auto* n = w->npcById(i);
    if(n==nullptr)
      continue;
    std::string name = std::string(n->displayName());
    for(auto& ch:name)
      ch = char(std::tolower(static_cast<unsigned char>(ch)));
    if(name.find(key)==std::string::npos)
      continue;
    if(mode=="home") {
      auto* wp = w->findWayPoint(std::string(n->handle().wp));
      if(wp==nullptr)
        return JS_NewString(ctx,"the character has no way point of the routine");
      n->clearGoTo();
      n->setPosition(wp->position());
      return JS_NewString(ctx,("placed at "+wp->name).c_str());
      }
    if(mode=="here") {
      auto p = pl->position() + Tempest::Vec3(150,0,0);
      n->clearGoTo();
      n->setPosition(p);
      return JS_NewString(ctx,"placed next to you");
      }
    if(mode=="go") {
      auto p = n->position() + Tempest::Vec3(150,50,0);
      pl->setPosition(p);
      return JS_NewString(ctx,"you are next to the character");
      }
    return JS_NULL;
    }
  return JS_NULL;
  }

// --- the tool of the dialogs (game/dialogtest): the tab Dialogs of mods/devtools

/// the time limit of the script starts again when the work of the game is done (see ModHost::renewDeadline)
struct DeadlineAfter final {
  ~DeadlineAfter() { Scripting::ModHost::inst().renewDeadline(); }
  };

DialogTest* dlgTool() {
  auto* w = world();
  return w==nullptr ? nullptr : &w->script().dialogTest();
  }

JSValue strArray(JSContext* ctx, const std::vector<std::string>& v) {
  JSValue arr = JS_NewArray(ctx);
  for(uint32_t i=0; i<v.size(); ++i)
    JS_SetPropertyUint32(ctx,arr,i,JS_NewString(ctx,v[i].c_str()));
  return arr;
  }

JSValue dlgResult(JSContext* ctx, DialogTest& t, const DialogTest::Result& r) {
  JSValue o = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx,o,"name",   JS_NewString(ctx,r.name.c_str()));
  JS_SetPropertyStr(ctx,o,"npc",    JS_NewString(ctx,r.npc.c_str()));
  JS_SetPropertyStr(ctx,o,"status", JS_NewString(ctx,r.status.c_str()));
  JS_SetPropertyStr(ctx,o,"before", JS_NewBool(ctx,r.conditionBefore));
  JS_SetPropertyStr(ctx,o,"after",  JS_NewBool(ctx,r.conditionAfter));
  JS_SetPropertyStr(ctx,o,"executed",JS_NewBool(ctx,r.executed));
  JS_SetPropertyStr(ctx,o,"outputs",JS_NewInt32(ctx,r.outputs));
  JS_SetPropertyStr(ctx,o,"actions",JS_NewInt32(ctx,r.actions));
  JS_SetPropertyStr(ctx,o,"applied", strArray(ctx,r.applied));
  JS_SetPropertyStr(ctx,o,"unsolved",strArray(ctx,r.unsolved));
  JS_SetPropertyStr(ctx,o,"issues",  strArray(ctx,r.issues));
  JS_SetPropertyStr(ctx,o,"text",    JS_NewString(ctx,t.describe(r).c_str()));
  return o;
  }

/// debug.dlgList(filter, skip, max) -> {total, rows: [{name, npc, npcName, description, nr, important, permanent, trade, known, inWorld, worldHere, status}]}
JSValue dlgList(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const DeadlineAfter renew;
  auto* t = dlgTool();
  if(t==nullptr)
    return JS_NULL;
  size_t total = 0;
  auto rows = t->list(argc>0 ? js::str(ctx,argv[0]) : std::string(),number(ctx,argc,argv,1,0),std::min<size_t>(number(ctx,argc,argv,2,50),500),&total);
  JSValue arr = JS_NewArray(ctx);
  for(uint32_t i=0; i<rows.size(); ++i) {
    auto& r = rows[i];
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx,o,"name",       JS_NewString(ctx,r.name.c_str()));
    JS_SetPropertyStr(ctx,o,"npc",        JS_NewString(ctx,r.npc.c_str()));
    JS_SetPropertyStr(ctx,o,"npcName",    JS_NewString(ctx,r.npcName.c_str()));
    JS_SetPropertyStr(ctx,o,"description",JS_NewString(ctx,r.description.c_str()));
    JS_SetPropertyStr(ctx,o,"nr",         JS_NewInt32(ctx,r.nr));
    JS_SetPropertyStr(ctx,o,"important",  JS_NewBool(ctx,r.important));
    JS_SetPropertyStr(ctx,o,"permanent",  JS_NewBool(ctx,r.permanent));
    JS_SetPropertyStr(ctx,o,"trade",      JS_NewBool(ctx,r.trade));
    JS_SetPropertyStr(ctx,o,"known",      JS_NewBool(ctx,r.known));
    JS_SetPropertyStr(ctx,o,"inWorld",    JS_NewBool(ctx,r.inWorld));
    JS_SetPropertyStr(ctx,o,"worldHere",  JS_NewBool(ctx,r.worldHere));
    JS_SetPropertyStr(ctx,o,"status",     JS_NewString(ctx,r.status.c_str()));
    JS_SetPropertyUint32(ctx,arr,i,o);
    }
  JSValue ret = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx,ret,"total",JS_NewUint32(ctx,uint32_t(total)));
  JS_SetPropertyStr(ctx,ret,"rows", arr);
  return ret;
  }

/// debug.dlgAnalyze(info) -> text: what the condition of the dialog needs and what the tool can do about it
JSValue dlgAnalyze(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const DeadlineAfter renew;
  auto* t = dlgTool();
  if(t==nullptr || argc<1)
    return JS_NULL;
  return JS_NewString(ctx,t->analyze(js::str(ctx,argv[0])).c_str());
  }

/// debug.dlgRun(info, solve, execute) -> the result of the run
JSValue dlgRun(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const DeadlineAfter renew;
  auto* t = dlgTool();
  if(t==nullptr || argc<1)
    return JS_NULL;
  const bool solve   = argc<2 || JS_ToBool(ctx,argv[1])>0;
  const bool execute = argc<3 || JS_ToBool(ctx,argv[2])>0;
  DialogTest::Result r;
  try {
    r = t->run(js::str(ctx,argv[0]),solve,execute);
    }
  catch(const std::exception& e) {
    // a failure of the scripts or of the engine in one dialog must not end the game, the run goes on with the next one
    r.name   = js::str(ctx,argv[0]);
    r.status = "error";
    r.issues.push_back(std::string("exception: ")+e.what());
    Tempest::Log::e("dialog test: ",r.name," ",e.what());
    }
  return dlgResult(ctx,*t,r);
  }

/// debug.dlgRunFn(function, selfNpcInstance) -> the result of the run of a scene (a function of the scripts)
JSValue dlgRunFn(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const DeadlineAfter renew;
  auto* t = dlgTool();
  if(t==nullptr || argc<1)
    return JS_NULL;
  DialogTest::Result r;
  try {
    r = t->runFunction(js::str(ctx,argv[0]),argc>1 ? js::str(ctx,argv[1]) : std::string());
    }
  catch(const std::exception& e) {
    r.name   = js::str(ctx,argv[0]);
    r.status = "error";
    r.issues.push_back(std::string("exception: ")+e.what());
    Tempest::Log::e("dialog test: ",r.name," ",e.what());
    }
  return dlgResult(ctx,*t,r);
  }

JSValue dlgReport(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  const DeadlineAfter renew;
  auto* t = dlgTool();
  return t==nullptr ? JS_NULL : JS_NewString(ctx,t->report().c_str());
  }

/// debug.dlgSave(path) -> bool
JSValue dlgSave(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const DeadlineAfter renew;
  auto* t = dlgTool();
  if(t==nullptr || argc<1)
    return JS_FALSE;
  const bool ok = t->saveReport(js::str(ctx,argv[0]));
  return JS_NewBool(ctx,ok);
  }

/// debug.testError(text): the log gets an exception of the scripts as the VM writes it (with a call stack), so that the screen of errors can be
/// tried (the touch version shows it, the others with -showerrors)
JSValue testError(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const std::string text = argc>0 ? js::str(ctx,argv[0]) : std::string("a test of the screen of errors");
  Tempest::Log::e("[zenkit] Internal Exception: ",text);
  Tempest::Log::e("[zenkit] ------- CALL STACK (MOST RECENT CALL FIRST) -------");
  Tempest::Log::e("[zenkit] in COMTEST_FAKE_FUNCTION at 1a2b3");
  Tempest::Log::e("[zenkit] in B_CALLER_OF_THE_TEST at 4c5d6");
  Tempest::Log::e("[zenkit] ------- STACK (MOST RECENT PUSH FIRST) -------");
  Tempest::Log::e("[zenkit] 1: [IMMEDIATE INT] = 42");
  Tempest::Log::e("[zenkit] ------- GLOBAL VARIABLES -------");
  Tempest::Log::e("[zenkit] HERO = PC_HERO (50091)");
  Tempest::Log::e("[zenkit] SELF = NONE_1_JORN (51439)");
  Tempest::Log::e("[zenkit] OTHER = PC_HERO (50091)");
  return JS_TRUE;
  }

/// debug.paused() -> the game is paused (the menu is open): the world does not run and the commands of the queues wait
JSValue paused(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  return JS_NewBool(ctx,Gothic::inst().isPause());
  }

/// debug.lastCallOther() -> the name of OTHER in the last command that AI_Function of a mod ran ("" if none ran)
JSValue lastCallOther(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  auto* w = world();
  return JS_NewString(ctx,w==nullptr ? "" : w->script().dmaLastCallOther().c_str());
  }

/// debug.dlgGuard(on): during a run of many dialogs the scripts cannot end the game
JSValue dlgGuard(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  DialogTest::guardExit = argc>0 && JS_ToBool(ctx,argv[0])>0;
  return JS_TRUE;
  }

/// debug.dlgGoTo("ARCHOLOS_VOLFZACKE.ZEN", "WAYPOINT"): the run of all the dialogs sends the player to another world (the scripts
/// cannot do it during the run, see GameSession::changeWorld). Returns false when there is no world or no name
JSValue dlgGoTo(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  if(w==nullptr || argc<1)
    return JS_FALSE;
  const auto zen   = js::str(ctx,argv[0]);
  const auto point = argc>1 ? js::str(ctx,argv[1]) : std::string();
  if(zen.empty())
    return JS_FALSE;
  struct Allow {
    Allow()  { DialogTest::toolChangesWorld = true;  }
    ~Allow() { DialogTest::toolChangesWorld = false; }
    } allow;
  Tempest::Log::i("dlgall: the player goes to ",zen," for the dialogs of that world");
  w->triggerChangeWorld(zen,point);
  return JS_TRUE;
  }

/// debug.dlgPoints("NONE_202_KESSEL_VZ") -> ["VOLFZACK_02 (here)", "VOLFZACK_SWORD_01"]: the way points of the character (his
/// routine, his Wld_InsertNpc) and whether this world has them, the dialogs of dlgall go to the world that has them
JSValue dlgPoints(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  JSValue arr = JS_NewArray(ctx);
  auto*   t   = dlgTool();
  if(t==nullptr || argc<1)
    return arr;
  uint32_t n = 0;
  for(auto& [p,here]:t->npcPoints(js::str(ctx,argv[0])))
    JS_SetPropertyUint32(ctx,arr,n++,JS_NewString(ctx,(p+(here ? " (here)" : "")).c_str()));
  return arr;
  }

/// debug.snapshot() -> {key: value}: the state that a save has to keep, to compare before a save and after its load:
/// the variables of the scripts (not the constants), the world, the hero (place, attributes, items), the journal, the
/// dialogs that the hero has had, and every character (health, death, guild, AI variables)
JSValue snapshot(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  const DeadlineAfter renew;   // thousands of values: the time of the script starts again after it
  JSValue o = JS_NewObject(ctx);
  auto*   w = world();
  if(w==nullptr)
    return o;
  auto put = [&](const std::string& k, const std::string& v) {
    JS_SetPropertyStr(ctx,o,k.c_str(),JS_NewString(ctx,v.c_str()));
    };
  auto& sc = w->script();
  auto& vm = sc.getVm();
  put("world",std::string(w->name()));

  for(auto& sym:vm.symbols()) {
    if(sym.is_member() || sym.is_const() || sym.name().empty() || sym.name()[0]=='\xFF')
      continue;
    const auto t = sym.type();
    if(t!=zenkit::DaedalusDataType::INT && t!=zenkit::DaedalusDataType::FLOAT && t!=zenkit::DaedalusDataType::STRING)
      continue;
    // the local variables of the functions (FUNC.VAR) are not a state of the game
    if(sym.name().find('.')!=std::string::npos)
      continue;
    std::string v;
    try {
      for(uint32_t i=0; i<sym.count() && i<256; ++i) {
        if(i>0)
          v += ",";
        if(t==zenkit::DaedalusDataType::INT)
          v += std::to_string(sym.get_int(uint16_t(i)));
        else if(t==zenkit::DaedalusDataType::FLOAT)
          v += std::to_string(sym.get_float(uint16_t(i)));
        else
          v += sym.get_string(uint16_t(i));
        }
      }
    catch(const std::exception&) {
      continue;
      }
    put("var:"+sym.name(),v);
    }

  if(auto* hero = w->player()) {
    auto p = hero->position();
    put("hero:place",std::to_string(int(std::lround(p.x/10)))+" "+std::to_string(int(std::lround(p.y/10)))+" "+std::to_string(int(std::lround(p.z/10))));
    for(int a=0; a<int(ATR_MAX); ++a)
      put("hero:attribute:"+std::to_string(a),std::to_string(hero->attribute(Attribute(a))));
    put("hero:level",std::to_string(hero->level()));
    put("hero:experience",std::to_string(hero->experience()));
    std::map<std::string,size_t> items;
    for(auto it=hero->inventory().iterator(Inventory::T_Inventory); it.isValid(); ++it) {
      auto* is = vm.find_symbol_by_index(uint32_t(it->clsId()));
      const std::string n = is!=nullptr ? is->name() : std::to_string(it->clsId());
      items[n] += it.count();
      if(it.isEquipped())
        put("hero:equipped:"+n,"1");
      }
    for(auto& [n,c]:items)
      put("hero:item:"+n,std::to_string(c));
    for(auto& info:sc.infoList()) {
      auto* isym = vm.find_symbol_by_index(uint32_t(info->symbol_index()));
      if(isym!=nullptr && sc.npcKnowsInfo(*hero,isym->index()))
        put("told:"+isym->name(),"1");
      }
    }

  auto& ql = sc.questLog();
  for(size_t i=0; i<ql.questCount(); ++i) {
    auto& q = ql.quest(i);
    put("quest:"+q.name,std::to_string(int(q.section))+" "+std::to_string(int(q.status))+" "+std::to_string(q.entry.size()));
    }

  // the characters of one instance (a mob, the wolves of a pack) have no order of their own: their values are sorted, so that
  // the same characters give the same keys after a load
  std::map<std::string,std::vector<std::string>> byInstance;
  for(uint32_t i=0; i<w->npcCount(); ++i) {
    auto* npc = w->npcById(i);
    if(npc==nullptr || npc->isPlayer())
      continue;
    auto* ns = vm.find_symbol_by_index(npc->instanceSymbol());
    const std::string key = "npc:"+(ns!=nullptr ? ns->name() : std::to_string(npc->instanceSymbol()));
    auto& h = npc->handle();
    std::string v = std::to_string(npc->attribute(ATR_HITPOINTS))+"/"+std::to_string(npc->attribute(ATR_HITPOINTSMAX))+
                    (npc->isDead() ? " dead" : "")+" guild "+std::to_string(h.guild)+" aivar";
    for(auto a:h.aivar)
      v += " "+std::to_string(a);
    byInstance[key].push_back(std::move(v));
    }
  for(auto& [key,values]:byInstance) {
    std::sort(values.begin(),values.end());
    for(size_t n=0; n<values.size(); ++n)
      put(n==0 ? key : key+"#"+std::to_string(n),values[n]);
    }
  return o;
  }

/// debug.saveGame("file.sav", "name"): saves the game as the menu does (the save goes on in the background:
/// debug.loadState() is 0 when it is done). false when there is no game
JSValue saveGame(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if(world()==nullptr || argc<1)
    return JS_FALSE;
  const auto file = js::str(ctx,argv[0]);
  const auto name = argc>1 ? js::str(ctx,argv[1]) : std::string("autotest");
  if(file.empty() || file.find_first_of("/\\:")!=std::string::npos)
    return JS_FALSE;   // a file next to the other saves only
  Gothic::inst().save(file,name);
  return JS_TRUE;
  }

/// debug.canSave() -> the game would save now: a world, no dialog, no cutscene, the scripts allow it, nothing is loading
JSValue canSave(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  auto* w = world();
  const bool ok = w!=nullptr && !Gothic::inst().isInDialog() && w->currentCs()==nullptr && !w->script().dmaSaveDisabled() &&
                  Gothic::inst().checkLoading()==Gothic::LoadState::Idle;
  return JS_NewBool(ctx,ok);
  }

/// debug.saveBlock() -> what stops a save now ("" when nothing): the dialog, a cutscene, the scripts, the loading
JSValue saveBlock(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  auto* w = world();
  std::string r;
  if(w==nullptr) r += "no world ";
  else {
    if(Gothic::inst().isInDialog()) r += "dialog ";
    if(w->currentCs()!=nullptr) r += "cutscene ";
    if(w->script().dmaSaveDisabled()) r += "scripts ";
    }
  if(Gothic::inst().checkLoading()!=Gothic::LoadState::Idle) r += "loading ";
  return JS_NewString(ctx,r.c_str());
  }

/// debug.heroMove() -> "state bodystate jump fly x y z": the movement of the player (MoveAlgo::State: 0 run, 1 in the air,
/// 2 falling, 3 slide, 4 jump, 5 jump up, 6 climb), the body state of the scripts, a jump and a fly animation
JSValue heroMove(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  auto* w  = world();
  auto* pl = w==nullptr ? nullptr : w->player();
  if(pl==nullptr)
    return JS_NULL;
  const auto p = pl->position();
  char buf[160] = {};
  std::snprintf(buf,sizeof(buf),"%d %d %d %d %.0f %.1f %.0f",pl->moveState(),int(pl->bodyStateMasked()),int(pl->isJumpAnim()),
                int(pl->isFlyAnim()),double(p.x),double(p.y),double(p.z));
  return JS_NewString(ctx,buf);
  }

/// debug.heroKey(action, down): the key of the player as if pressed ("forward", "back", "left", "right", "jump", "rotl", "rotr",
/// "action": held down it casts a ready spell, as the key of the action)
JSValue heroKey(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* pc = PlayerControl::active;
  if(pc==nullptr || argc<2)
    return JS_FALSE;
  const auto name = js::str(ctx,argv[0]);
  KeyCodec::Action a = KeyCodec::Idle;
  if(name=="forward") a = KeyCodec::Forward;
  else if(name=="back")  a = KeyCodec::Back;
  else if(name=="left")  a = KeyCodec::Left;
  else if(name=="right") a = KeyCodec::Right;
  else if(name=="jump")  a = KeyCodec::Jump;
  else if(name=="rotl")  a = KeyCodec::RotateL;
  else if(name=="rotr")  a = KeyCodec::RotateR;
  else if(name=="action") a = KeyCodec::ActionGeneric;
  else return JS_FALSE;
  if(JS_ToBool(ctx,argv[1])>0)
    pc->onKeyPressed(a,Tempest::KeyEvent::K_NoKey,KeyCodec::Mapping::Primary); else
    pc->onKeyReleased(a,KeyCodec::Mapping::Primary);
  return JS_TRUE;
  }

/// debug.uiKey(key, shift) -> bool: a key through the window as from the keyboard (ui/debugui.h: "Home", "End",
/// "Escape", "A".."Z", or an action: "weapon", "inventory"...)
JSValue uiKey(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if(argc<1)
    return JS_FALSE;
  const bool shift = argc>1 && JS_ToBool(ctx,argv[1])>0;
  return JS_NewBool(ctx,DebugUi::key(js::str(ctx,argv[0]),shift));
  }

/// debug.uiMenu(name) -> bool: opens a menu of the scripts (MENU_MAIN...); debug.uiMenu() -> is a menu open
JSValue uiMenu(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if(argc<1)
    return JS_NewBool(ctx,DebugUi::menuActive());
  return JS_NewBool(ctx,DebugUi::openMenu(js::str(ctx,argv[0])));
  }

/// debug.uiInventory(open) -> {state, category, scriptCategory, active, sel, mine:["ITEM:count"], other:[...]}: the
/// inventory window; with open=true the inventory of the player is opened first
JSValue uiInventory(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if(argc>0 && JS_ToBool(ctx,argv[0])>0)
    DebugUi::openInventory();
  const auto s = DebugUi::inventory();
  if(s.empty())
    return JS_NULL;
  return JS_ParseJSON(ctx,s.c_str(),s.size(),"<uiInventory>");
  }

/// debug.uiDialog() -> {active, sel, choices:[titles]}: the menu of the choices of a dialog
JSValue uiDialog(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  // the titles are texts of the game (CP1250 of the Polish mods)
  const auto s = Scripting::gameToUtf8(DebugUi::dialog());
  if(s.empty())
    return JS_NULL;
  return JS_ParseJSON(ctx,s.c_str(),s.size(),"<uiDialog>");
  }

/// debug.autoChoices(on): an unattended run (-autorun) picks the choices of the dialogs by itself; a check that leads a
/// dialog turns it off and on again (the autorun command "choices off" does the same)
JSValue autoChoices(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if(argc>0)
    AutoRun::inst().setPickChoices(JS_ToBool(ctx,argv[0])>0);
  return JS_NewBool(ctx,AutoRun::inst().picksChoices());
  }

/// debug.mobPoint(tag) -> [x, y, z] | null: the point of a mob where the player uses it (the nearest free one)
JSValue mobPoint(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w  = world();
  auto* pl = Gothic::inst().player();
  if(w==nullptr || pl==nullptr || argc<1)
    return JS_NULL;
  const auto tag = js::str(ctx,argv[0]);
  for(uint32_t i=0; auto* mob = w->mobsiById(i); ++i) {
    if(mob->tag()!=tag)
      continue;
    const auto p = mob->nearestPoint(*pl);
    JSValue ret = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx,ret,0,JS_NewFloat64(ctx,double(p.x)));
    JS_SetPropertyUint32(ctx,ret,1,JS_NewFloat64(ctx,double(p.y)));
    JS_SetPropertyUint32(ctx,ret,2,JS_NewFloat64(ctx,double(p.z)));
    return ret;
    }
  return JS_NULL;
  }

/// debug.focus() -> {focus, locked, mob}: the character in the focus of the player and the one held by the lock button (or null);
/// mob: [vob name, focus name constant] of the mob in the focus
JSValue focus(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  auto*   pc  = PlayerControl::active;
  JSValue ret = JS_NewObject(ctx);
  Npc*    f   = pc!=nullptr ? pc->focus().npc : nullptr;
  Npc*    l   = pc!=nullptr ? pc->lockedTarget() : nullptr;
  auto*   m   = pc!=nullptr ? pc->focus().interactive : nullptr;
  JS_SetPropertyStr(ctx,ret,"focus", f!=nullptr ? game::wrapNpc(ctx,*f) : JS_NULL);
  JS_SetPropertyStr(ctx,ret,"locked",l!=nullptr ? game::wrapNpc(ctx,*l) : JS_NULL);
  if(m!=nullptr) {
    JSValue mob = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx,mob,0,JS_NewString(ctx,std::string(m->tag()).c_str()));
    JS_SetPropertyUint32(ctx,mob,1,JS_NewString(ctx,std::string(m->focusName()).c_str()));
    JS_SetPropertyStr(ctx,ret,"mob",mob);
    } else {
    JS_SetPropertyStr(ctx,ret,"mob",JS_NULL);
    }
  return ret;
  }

/// debug.cycleTarget(): the lock button: the next target, the last one lets the lock go
JSValue cycleTarget(JSContext*, JSValueConst, int, JSValueConst*) {
  if(auto* pc = PlayerControl::active)
    pc->cycleTarget(false);
  return JS_UNDEFINED;
  }

/// debug.uiCategory(index) -> bool: the category of the open inventory window by the order of the scripts, as a tab
/// of the touch screen; debug.uiCategory() -> is the interface the one of the touch screen
JSValue uiCategory(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if(argc<1)
    return JS_NewBool(ctx,DebugUi::touch());
  int32_t index = 0;
  JS_ToInt32(ctx,&index,argv[0]);
  return JS_NewBool(ctx,DebugUi::setCategory(index));
  }

/// debug.uiInteract(target) -> bool: the player uses a container (its vob name) or a body (a character) as with the key
/// of the action: the window of the chest or of the ransack opens
JSValue uiInteract(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* pc = PlayerControl::active;
  auto* w  = world();
  if(pc==nullptr || w==nullptr || argc<1)
    return JS_FALSE;
  if(JS_IsString(argv[0])) {
    const auto tag = js::str(ctx,argv[0]);
    for(uint32_t i=0; auto* mob = w->mobsiById(i); ++i)
      if(mob->tag()==tag)
        return JS_NewBool(ctx,pc->interact(*mob));
    return JS_FALSE;
    }
  if(auto* npc = game::resolveNpc(ctx,argv[0]))
    return JS_NewBool(ctx,pc->interact(*npc));
  return JS_FALSE;
  }

/// debug.groundScan(x0,z0,x1,z1,step,yFrom) -> ["x z y", ...]: the first surface down from yFrom on a grid (the stairs under a hatch)
JSValue groundScan(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  JSValue arr = JS_NewArray(ctx);
  if(w==nullptr || argc<6)
    return arr;
  double v[6] = {};
  for(int i=0; i<6; ++i)
    JS_ToFloat64(ctx,&v[i],argv[i]);
  uint32_t n = 0;
  const double step = std::max(10.0,v[4]);
  for(double x=v[0]; x<=v[2] && n<4000; x+=step)
    for(double z=v[1]; z<=v[3] && n<4000; z+=step) {
      auto r = w->physic()->landRay(Tempest::Vec3(float(x),float(v[5]),float(z)),2000.f);
      std::string s = std::to_string(int(x))+" "+std::to_string(int(z))+" "+(r.hasCol ? std::to_string(int(r.v.y))+(r.object ? "o" : "") : std::string("-"));
      JS_SetPropertyUint32(ctx,arr,n++,JS_NewString(ctx,s.c_str()));
      }
  return arr;
  }

/// debug.loadGame("file.sav"): loads a save as the menu does
JSValue loadGame(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if(argc<1)
    return JS_FALSE;
  const auto file = js::str(ctx,argv[0]);
  if(file.empty() || file.find_first_of("/\\:")!=std::string::npos)
    return JS_FALSE;
  Gothic::inst().load(file);
  return JS_TRUE;
  }

#ifdef _WIN32
// after the other headers: windows.h defines ERROR, which the logger of ZenKit has as a name
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#undef ERROR
#endif

/// debug.stats() -> {processMB, privateMB, scriptRegions, scriptBytes, npcs, callStack}: the memory of the process (the working
/// set and the private bytes), the memory of the scripts of Ikarus/LeGo, the characters of the world, the frames left on the
/// call stack of the VM; the long run (soak) logs them to see whether the game grows with the time
JSValue stats(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  JSValue o = JS_NewObject(ctx);
  double ws = 0, priv = 0;
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS_EX pmc = {};
  pmc.cb = sizeof(pmc);
  if(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),sizeof(pmc))) {
    ws   = double(pmc.WorkingSetSize)/(1024.0*1024.0);
    priv = double(pmc.PrivateUsage)/(1024.0*1024.0);
    }
#endif
  JS_SetPropertyStr(ctx,o,"processMB",JS_NewFloat64(ctx,ws));
  JS_SetPropertyStr(ctx,o,"privateMB",JS_NewFloat64(ctx,priv));
  if(auto* w = world()) {
    JS_SetPropertyStr(ctx,o,"scriptRegions",JS_NewFloat64(ctx,double(w->script().dmaMemoryRegions())));
    JS_SetPropertyStr(ctx,o,"scriptBytes",  JS_NewFloat64(ctx,double(w->script().dmaMemoryBytes())));
    JS_SetPropertyStr(ctx,o,"npcs",         JS_NewInt32(ctx,int32_t(w->npcCount())));
    JS_SetPropertyStr(ctx,o,"callStack",    JS_NewInt32(ctx,int32_t(w->script().getVm().call_stack().size())));
    }
  return o;
  }

/// debug.loadState() -> 0 idle, 1 loading, 2 saving, 3 finishing, 4 the load failed, 5 the save failed
JSValue loadState(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  return JS_NewInt32(ctx,int(Gothic::inst().checkLoading()));
  }

/// debug.dlgWorlds() -> the worlds of the game or of the mod: the names X of the functions STARTUP_X of the scripts that have a file
/// X.ZEN, in the order of the scripts (["ARCHOLOS_MAINLAND", "ARCHOLOS_VOLFZACKE", ...])
JSValue dlgWorlds(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  JSValue arr = JS_NewArray(ctx);
  auto*   w   = world();
  if(w==nullptr)
    return arr;
  auto&    vm = w->script().getVm();
  uint32_t n  = 0;
  for(auto& s:vm.symbols()) {
    if(s.type()!=zenkit::DaedalusDataType::FUNCTION || s.is_member() || s.name().rfind("STARTUP_",0)!=0)
      continue;
    const std::string name = s.name().substr(8);
    if(name.empty() || !Resources::hasFile(name+".ZEN"))
      continue;
    JS_SetPropertyUint32(ctx,arr,n++,JS_NewString(ctx,name.c_str()));
    }
  return arr;
  }

/// debug.file(name) -> "<size> <fnv1a-32 in hex>" of a file of the archives as the game reads it (a packed volume of Union is
/// unpacked), "" when there is none: a test compares it with the file unpacked by another tool
JSValue file(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  const std::string name = argc>0 ? js::str(ctx,argv[0]) : std::string();
  if(name.empty() || !Resources::hasFile(name))
    return JS_NewString(ctx,"");
  const auto data = Resources::getFileData(name);
  uint32_t h = 2166136261u;
  for(auto b:data)
    h = (h^b)*16777619u;
  char buf[48] = {};
  std::snprintf(buf,sizeof(buf),"%u %08x",unsigned(data.size()),unsigned(h));
  return JS_NewString(ctx,buf);
  }

/// debug.dlgResume() -> the number of results that were read from dialogtest_progress.txt (a run that the game did not finish)
JSValue dlgResume(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  const DeadlineAfter renew;
  auto* t = dlgTool();
  return JS_NewUint32(ctx,t==nullptr ? 0 : uint32_t(t->loadProgress()));
  }

JSValue dlgReset(JSContext*, JSValueConst, int, JSValueConst*) {
  const DeadlineAfter renew;
  if(auto* t = dlgTool())
    t->reset();
  return JS_TRUE;
  }

JSValue dlgCount(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  auto* t = dlgTool();
  return JS_NewUint32(ctx,t==nullptr ? 0 : uint32_t(t->resultCount()));
  }

/// debug.infoCondition(npcName, infoName) -> [condition, known] or null: why a dialog does not appear (condition of the info and
/// whether the player has had it already)
JSValue infoCondition(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w  = world();
  auto* pl = Gothic::inst().player();
  if(w==nullptr || pl==nullptr || argc<2)
    return JS_NULL;
  std::string key = js::str(ctx,argv[0]);
  for(auto& c:key)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  Npc* npc = nullptr;
  for(uint32_t i=0, c=w->npcCount(); i<c && npc==nullptr; ++i) {
    auto* n = w->npcById(i);
    if(n==nullptr)
      continue;
    std::string name = std::string(n->displayName());
    for(auto& ch:name)
      ch = char(std::tolower(static_cast<unsigned char>(ch)));
    if(name.find(key)!=std::string::npos)
      npc = n;
    }
  if(npc==nullptr)
    return JS_NULL;
  bool        known = false;
  std::string detail;
  int  r     = w->script().debugInfoCondition(*npc,*pl,js::str(ctx,argv[1]),known,detail);
  if(r<0)
    return JS_NULL;
  JSValue e = JS_NewArray(ctx);
  JS_SetPropertyUint32(ctx,e,0,JS_NewInt32(ctx,r));
  JS_SetPropertyUint32(ctx,e,1,JS_NewBool(ctx,known));
  JS_SetPropertyUint32(ctx,e,2,JS_NewString(ctx,detail.c_str()));
  return e;
  }

/// debug.faint(npc, on): knocks the character out (the same path as a blow of a human: the weapon drop, ZS_Unconscious) or
/// wakes him up
JSValue faint(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* npc = argc>0 ? game::resolveNpc(ctx,argv[0]) : nullptr;
  if(npc==nullptr)
    return JS_FALSE;
  npc->debugUnconscious(argc<2 || JS_ToBool(ctx,argv[1])>0);
  return JS_TRUE;
  }

/// debug.vobVisual(name, show, collide) -> [count, x, y, z] or null: what CHANGEVOBCOLLISION of the scripts does to the vobs of
/// the name; without the arguments the vob is only looked up
JSValue vobVisual(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  if(w==nullptr || argc<1)
    return JS_NULL;
  const std::string name = js::str(ctx,argv[0]);
  Tempest::Vec3 pos;
  if(!w->vobPosition(name,pos))
    return JS_NULL;
  size_t count = 1;
  if(argc>=3)
    count = w->setVobVisual(name,JS_ToBool(ctx,argv[1])>0,JS_ToBool(ctx,argv[2])>0);
  JSValue ret = JS_NewArray(ctx);
  JS_SetPropertyUint32(ctx,ret,0,JS_NewInt32(ctx,int32_t(count)));
  JS_SetPropertyUint32(ctx,ret,1,JS_NewFloat64(ctx,double(pos.x)));
  JS_SetPropertyUint32(ctx,ret,2,JS_NewFloat64(ctx,double(pos.y)));
  JS_SetPropertyUint32(ctx,ret,3,JS_NewFloat64(ctx,double(pos.z)));
  return ret;
  }

/// debug.setInfoKnown(info, known): reset/prepare the player's dialog history.
JSValue setInfoKnown(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* pl = Gothic::inst().player();
  if(pl==nullptr || argc<2)
    return JS_FALSE;
  return JS_NewBool(ctx,pl->world().script().setInfoKnown(*pl,js::str(ctx,argv[0]),JS_ToBool(ctx,argv[1])>0));
  }

/// debug.triggers(filter, max) -> [[name, kind, state, x, y, z], ...]: kind is "mover", "earthquake", "damage" or "trigger", the state of a mover is of
/// zTMoverState, of a damage the damage of a touch (a touch damage without a name is listed too, as "")
JSValue triggers(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  JSValue arr = JS_NewArray(ctx);
  auto*   w   = world();
  if(w==nullptr)
    return arr;

  const std::string filter = argc>0 ? js::str(ctx,argv[0]) : std::string();
  const size_t      max    = std::min<size_t>(number(ctx,argc,argv,1,200),2000);
  uint32_t          n      = 0;
  w->forEachTrigger([&](AbstractTrigger& t) {
    auto* dmg = dynamic_cast<TouchDamage*>(&t);
    if(n>=max || (t.name().empty() && dmg==nullptr) || !contains(t.name(),filter))
      return;
    JSValue e = JS_NewArray(ctx);
    JS_SetPropertyUint32(ctx,e,0,JS_NewString(ctx,std::string(t.name()).c_str()));
    if(dmg!=nullptr) {
      JS_SetPropertyUint32(ctx,e,1,JS_NewString(ctx,dmg->damageTypes()>0 ? "damage" : "damage-without-type"));
      JS_SetPropertyUint32(ctx,e,2,JS_NewFloat64(ctx,dmg->damageAmount()));
      JS_SetPropertyUint32(ctx,e,6,JS_NewString(ctx,dmg->describe().c_str()));
      }
    else if(auto* mv = dynamic_cast<MoveTrigger*>(&t)) {
      JS_SetPropertyUint32(ctx,e,1,JS_NewString(ctx,"mover"));
      JS_SetPropertyUint32(ctx,e,2,JS_NewInt32(ctx,mv->moverState()));
      }
    else if(dynamic_cast<Earthquake*>(&t)!=nullptr) {
      JS_SetPropertyUint32(ctx,e,1,JS_NewString(ctx,"earthquake"));
      JS_SetPropertyUint32(ctx,e,2,JS_NewInt32(ctx,0));
      } else {
      JS_SetPropertyUint32(ctx,e,1,JS_NewString(ctx,"trigger"));
      JS_SetPropertyUint32(ctx,e,2,JS_NewInt32(ctx,0));
      }
    const auto pos = t.position();
    JS_SetPropertyUint32(ctx,e,3,JS_NewFloat64(ctx,pos.x));
    JS_SetPropertyUint32(ctx,e,4,JS_NewFloat64(ctx,pos.y));
    JS_SetPropertyUint32(ctx,e,5,JS_NewFloat64(ctx,pos.z));
    JS_SetPropertyUint32(ctx,arr,n++,e);
    });
  return arr;
  }

/// debug.focusColor("BAU_904_BAUER") -> "AARRGGBB": the color of the name of the character in the focus of the hero, as a hook
/// of the mod gives it (LeGo FocusNames), "" without such a hook; the character is put in the focus for it
JSValue focusColor(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w  = world();
  auto* pl = w==nullptr ? nullptr : w->player();
  if(pl==nullptr || argc<1)
    return JS_NewString(ctx,"");
  const auto id  = game::findInstance(*w,js::str(ctx,argv[0]));
  auto*      npc = id==size_t(-1) ? nullptr : w->findNpcByInstance(id);
  if(npc==nullptr)
    return JS_NewString(ctx,"");
  w->script().dmaFocus(*pl,Focus(*npc));
  uint32_t c = 0;
  if(!w->script().dmaFocusNameColor(c))
    return JS_NewString(ctx,"");
  char buf[16] = {};
  std::snprintf(buf,sizeof(buf),"%08X",c);
  return JS_NewString(ctx,buf);
  }

/// debug.consoleCommand("LeGo") -> the answer of a command of the mod (LeGo CC_Register), "" when no command of the mod answers
JSValue consoleCommand(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  std::string answer;
  if(w==nullptr || argc<1 || !w->script().dmaConsoleCommand(js::str(ctx,argv[0]),answer))
    return JS_NewString(ctx,"");
  return JS_NewString(ctx,answer.c_str());
  }

/// debug.cameraShake() -> the length of the offset of the camera by an earthquake now, in cm (0 without one)
JSValue cameraShake(JSContext* ctx, JSValueConst, int, JSValueConst*) {
  auto* c = Gothic::inst().camera();
  return JS_NewFloat64(ctx,c==nullptr ? 0.0 : double(c->shakeOffset().length()));
  }

/// debug.trigger(name, untrigger): sends the event to the vob, as Wld_SendTrigger and Wld_SendUntrigger of the scripts do
JSValue trigger(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  if(w==nullptr || argc<1)
    return JS_FALSE;
  const bool untrigger = argc>1 && JS_ToBool(ctx,argv[1])>0;
  w->triggerEvent(TriggerEvent(js::str(ctx,argv[0]),"",untrigger ? TriggerEvent::T_Untrigger : TriggerEvent::T_Trigger));
  return JS_TRUE;
  }

/// debug.points(filter, max) -> names of the way points and the free points
JSValue points(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  JSValue arr = JS_NewArray(ctx);
  auto*   w   = world();
  if(w==nullptr)
    return arr;

  const std::string filter = argc>0 ? js::str(ctx,argv[0]) : std::string();
  const size_t      max    = std::min<size_t>(number(ctx,argc,argv,1,200),2000);
  uint32_t          n      = 0;
  w->forEachPoint([&](const WayPoint& p) {
    if(n<max && !p.name.empty() && contains(p.name,filter))
      JS_SetPropertyUint32(ctx,arr,n++,JS_NewString(ctx,p.name.c_str()));
    });
  return arr;
  }

/// debug.god(on) and debug.marvin(on): the immortality of the player and the keys of the developer of the game
/// debug.containers(radius) -> nearby container vob names, nearest first.
JSValue containers(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  JSValue result = JS_NewArray(ctx);
  auto* w = world();
  auto* player = Gothic::inst().player();
  if(w==nullptr || player==nullptr)
    return result;
  const float radius = float(number(ctx,argc,argv,0,500));
  std::vector<std::pair<float,std::string>> found;
  for(uint32_t i=0; auto* mob = w->mobsiById(i); ++i) {
    const float distance = (mob->position()-player->position()).quadLength();
    if(mob->isContainer() && !mob->tag().empty() && distance<=radius*radius)
      found.emplace_back(distance,std::string(mob->tag()));
    }
  std::sort(found.begin(),found.end());
  for(uint32_t i=0; i<found.size() && i<100; ++i)
    JS_SetPropertyUint32(ctx,result,i,JS_NewString(ctx,found[i].second.c_str()));
  return result;
  }

/// debug.setLock(tag, code) -> {code, cracked} | null: the container gets the code of a lock (L and R) and is locked again,
/// an empty code takes the lock off. Without the tag it is the nearest container.
JSValue setLock(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  auto* player = Gothic::inst().player();
  if(w==nullptr || player==nullptr)
    return JS_NULL;
  const std::string tag  = argc>0 && JS_IsString(argv[0]) ? js::str(ctx,argv[0]) : std::string();
  const std::string code = argc>1 ? js::str(ctx,argv[1]) : std::string();
  Interactive* best = nullptr;
  float        dist = 0;
  for(uint32_t i=0; auto* mob = w->mobsiById(i); ++i) {
    if(!mob->isContainer())
      continue;
    if(!tag.empty() && !(mob->tag()==tag))
      continue;
    const float d = (mob->position()-player->position()).quadLength();
    if(best==nullptr || d<dist) {
      best = mob;
      dist = d;
      }
    }
  if(best==nullptr)
    return JS_NULL;
  best->setPickLockCode(code);
  best->setAsCracked(code.empty());
  JSValue o = JS_NewObject(ctx);
  JS_SetPropertyStr(ctx,o,"tag",    JS_NewString(ctx,std::string(best->tag()).c_str()));
  JS_SetPropertyStr(ctx,o,"code",   JS_NewString(ctx,std::string(best->pickLockCode()).c_str()));
  JS_SetPropertyStr(ctx,o,"cracked",JS_NewBool(ctx,best->isCracked()));
  return o;
  }

JSValue god(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if(argc>0)
    Gothic::inst().setGodMode(JS_ToBool(ctx,argv[0])>0);
  return JS_NewBool(ctx,Gothic::inst().isGodMode());
  }

/// debug.rain(mode) -> is it raining. The mode: 1 the rain is on, 0 the rain is off, -1 the weather of the day (the setting of the rain
/// must not be off). Without the mode it only tells the state.
JSValue rain(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  auto* w = world();
  if(w==nullptr)
    return JS_FALSE;
  if(argc>0) {
    int32_t mode = -1;
    JS_ToInt32(ctx,&mode,argv[0]);
    w->forceRain(mode);
    }
  return JS_NewBool(ctx,w->isRaining());
  }

JSValue marvin(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
  if(argc>0)
    Gothic::inst().setMarvinEnabled(JS_ToBool(ctx,argv[0])>0);
  return JS_NewBool(ctx,Gothic::inst().isMarvinEnabled());
  }

}

void game::installDebug(JSContext* ctx) {
  JSValue global = JS_GetGlobalObject(ctx);
  JSValue dbg    = JS_NewObject(ctx);
  js::fn(ctx,dbg,"log",       log,2);
  js::fn(ctx,dbg,"functions", functions,2);
  js::fn(ctx,dbg,"symbols",   symbols,2);
  js::fn(ctx,dbg,"signature", signature,1);
  js::fn(ctx,dbg,"call",      call,3);
  js::fn(ctx,dbg,"symbol",    symbol,1);
  js::fn(ctx,dbg,"setSymbol", setSymbol,2);
  js::fn(ctx,dbg,"ikarus",    ikarus,0);
  js::fn(ctx,dbg,"gaps",      gaps,1);
  js::fn(ctx,dbg,"triggers",  triggers,2);
  js::fn(ctx,dbg,"heroMove",  heroMove,0);
  js::fn(ctx,dbg,"trigger",   trigger,2);
  js::fn(ctx,dbg,"cameraShake",cameraShake,0);
  js::fn(ctx,dbg,"focusColor",focusColor,1);
  js::fn(ctx,dbg,"consoleCommand",consoleCommand,1);
  js::fn(ctx,dbg,"points",    points,2);
  js::fn(ctx,dbg,"containers",containers,1);
  js::fn(ctx,dbg,"parkNpc",   parkNpc,1);
  js::fn(ctx,dbg,"faint",     faint,2);
  js::fn(ctx,dbg,"queues",    queues,1);
  js::fn(ctx,dbg,"findNpc",   findNpc,1);
  js::fn(ctx,dbg,"moveNpc",   moveNpc,2);
  js::fn(ctx,dbg,"dlgList",   dlgList,3);
  js::fn(ctx,dbg,"dlgAnalyze",dlgAnalyze,1);
  js::fn(ctx,dbg,"dlgRun",    dlgRun,3);
  js::fn(ctx,dbg,"dlgRunFn",  dlgRunFn,2);
  js::fn(ctx,dbg,"dlgReport", dlgReport,0);
  js::fn(ctx,dbg,"dlgSave",   dlgSave,1);
  js::fn(ctx,dbg,"dlgReset",  dlgReset,0);
  js::fn(ctx,dbg,"dlgResume", dlgResume,0);
  js::fn(ctx,dbg,"dlgGuard",  dlgGuard,1);
  js::fn(ctx,dbg,"dlgGoTo",   dlgGoTo,2);
  js::fn(ctx,dbg,"dlgWorlds", dlgWorlds,0);
  js::fn(ctx,dbg,"file",      file,1);
  js::fn(ctx,dbg,"dlgPoints", dlgPoints,1);
  js::fn(ctx,dbg,"snapshot",  snapshot,0);
  js::fn(ctx,dbg,"saveGame",  saveGame,2);
  js::fn(ctx,dbg,"loadGame",  loadGame,1);
  js::fn(ctx,dbg,"loadState", loadState,0);
  js::fn(ctx,dbg,"canSave",   canSave,0);
  js::fn(ctx,dbg,"stats",     stats,0);
  js::fn(ctx,dbg,"lastCallOther",lastCallOther,0);
  js::fn(ctx,dbg,"paused",    paused,0);
  js::fn(ctx,dbg,"testError", testError,1);
  js::fn(ctx,dbg,"dlgCount",  dlgCount,0);
  js::fn(ctx,dbg,"infoCondition",infoCondition,2);
  js::fn(ctx,dbg,"vobVisual", vobVisual,3);
  js::fn(ctx,dbg,"placeOnGround",placeOnGround,4);
  js::fn(ctx,dbg,"setInfoKnown",setInfoKnown,2);
  js::fn(ctx,dbg,"setLock",   setLock,2);
  js::fn(ctx,dbg,"god",       god,1);
  js::fn(ctx,dbg,"saveBlock", saveBlock,0);
  js::fn(ctx,dbg,"heroKey",   heroKey,2);
  js::fn(ctx,dbg,"uiKey",     uiKey,2);
  js::fn(ctx,dbg,"uiMenu",    uiMenu,1);
  js::fn(ctx,dbg,"uiInventory",uiInventory,1);
  js::fn(ctx,dbg,"uiInteract",uiInteract,1);
  js::fn(ctx,dbg,"uiCategory",uiCategory,1);
  js::fn(ctx,dbg,"mobPoint",  mobPoint,1);
  js::fn(ctx,dbg,"focus",     focus,0);
  js::fn(ctx,dbg,"uiDialog",  uiDialog,0);
  js::fn(ctx,dbg,"autoChoices",autoChoices,1);
  js::fn(ctx,dbg,"cycleTarget",cycleTarget,0);
  js::fn(ctx,dbg,"groundScan",groundScan,6);
  js::fn(ctx,dbg,"marvin",    marvin,1);
  js::fn(ctx,dbg,"rain",      rain,1);
  JS_SetPropertyStr(ctx,global,"debug",dbg);
  JS_FreeValue(ctx,global);
  }
