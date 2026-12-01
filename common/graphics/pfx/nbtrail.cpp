#include "nbtrail.h"

#include <cmath>
#include <cctype>
#include <memory>
#include <string>

#include <Tempest/Pixmap>

#include "graphics/pfx/particlefx.h"
#include "resources.h"

using namespace Tempest;

// a ribbon texture: u goes across the ribbon (a soft edge, bright in the middle), v along it (the engine fades the ribbon
// with its age by the color of the vertices); kept to the end of the program (the device dies before the statics)
static const Tempest::Texture2d* ribbonTex(float peak, uint8_t r=255, uint8_t g=255, uint8_t b=255) {
  constexpr int W = 32, H = 4;
  Pixmap pm(W,H,TextureFormat::RGBA8);
  auto*  p = reinterpret_cast<uint8_t*>(pm.data());
  for(int y=0; y<H; ++y)
    for(int x=0; x<W; ++x) {
      const float u = (float(x)+0.5f)/float(W);
      const float s = std::sin(u*3.14159265f);
      const float a = s*s*peak;
      uint8_t*    px = p+(y*W+x)*4;
      px[0] = r; px[1] = g; px[2] = b;
      px[3] = uint8_t(std::min(1.f,a)*255.f);
      }
  return new Tempest::Texture2d(Resources::loadTexturePm(pm));
  }

/// A ribbon after a point: the particles stay on the emitter (useEmittersFOR), so the ribbon of each follows the way
/// of the emitter. The particles themselves are invisible: only the ribbons are seen.
static std::unique_ptr<ParticleFx> makeRibbon(const char* name, float pps, float life, float fadeSec, float width, float peak,
                                              Material::AlphaFunc func, uint8_t cr=255, uint8_t cg=255, uint8_t cb=255) {
  auto fx = std::make_unique<ParticleFx>();
  fx->dbgName          = name;
  fx->ppsValue         = pps;
  fx->ppsIsLooping     = true;
  fx->shpType          = ParticleFx::EmitterType::Point;
  fx->shpFOR           = ParticleFx::Frame::Object;
  fx->dirMode          = ParticleFx::Dir::Rand;
  fx->dirFOR           = ParticleFx::Frame::World;
  fx->velAvg           = 0.f;
  fx->velVar           = 0.f;
  fx->lspPartAvg       = life;                          // ms
  fx->lspPartVar       = 0.f;
  const auto* tex      = ribbonTex(peak,cr,cg,cb);
  fx->visMaterial.tex   = tex;
  fx->visMaterial.alpha = func;
  fx->visOrientation   = ParticleFx::Orientation::None;
  fx->visTexIsQuadPoly = true;
  fx->visTexColorStart = Vec3(255,255,255);
  fx->visTexColorEnd   = Vec3(255,255,255);
  fx->visSizeStart     = Vec2(1.f,1.f);
  fx->visSizeEndScale  = 1.f;
  fx->visAlphaStart    = 0.f;                           // the sprite of the particle is not drawn
  fx->visAlphaEnd      = 0.f;
  fx->trlTexture       = tex;
  fx->trlFadeSpeed     = fadeSec;
  fx->trlWidth         = width;
  fx->useEmittersFOR   = true;
  fx->prefferedTime    = uint64_t(life);
  return fx;
  }

const ParticleFx* NbTrail::arrow() {
  static std::unique_ptr<ParticleFx> fx;
  if(fx==nullptr)
    fx = makeRibbon("NB_TRAIL_ARROW",30.f,300.f,0.30f,4.f,0.55f,Material::AdditiveLight);
  return fx.get();
  }

// The additive-light material of the engine is lifted (inverse tonemapping, x3) so the color must be dark and the peak low:
// white 255 at the alpha 0.09 was a solid white sheet. The particles of an emitter share one point and their ribbons add up,
// so only ~2-3 are alive at once (10 pps, 240 ms).
const ParticleFx* NbTrail::sword() {
  static std::unique_ptr<ParticleFx> fx;
  if(fx==nullptr)
    fx = makeRibbon("NB_TRAIL_SWORD",10.f,240.f,0.22f,4.f,0.16f,Material::AdditiveLight,150,160,175);
  return fx.get();
  }

// NB fix 319: a soft round sprite (bright in the middle, transparent on the edge), shared by the particles of the ammunition
static const Tempest::Texture2d* softDotTex() {
  static const Tempest::Texture2d* tex = nullptr;
  if(tex!=nullptr)
    return tex;
  constexpr int S = 32;
  Pixmap pm(S,S,TextureFormat::RGBA8);
  auto*  p = reinterpret_cast<uint8_t*>(pm.data());
  for(int y=0; y<S; ++y)
    for(int x=0; x<S; ++x) {
      const float dx = (float(x)+0.5f)/float(S)*2.f-1.f;
      const float dy = (float(y)+0.5f)/float(S)*2.f-1.f;
      const float d  = std::sqrt(dx*dx+dy*dy);
      const float a  = d>=1.f ? 0.f : (1.f-d)*(1.f-d)*(3.f-2.f*(1.f-d));
      uint8_t*    px = p+(y*S+x)*4;
      px[0] = 255; px[1] = 255; px[2] = 255;
      px[3] = uint8_t(a*255.f);
      }
  tex = new Tempest::Texture2d(Resources::loadTexturePm(pm));
  return tex;
  }

struct SpriteDesc {
  const char*          name;
  float                pps, life, speed, speedVar;     // particles per second, ms, cm/ms
  float                size, endScale;                 // cm, the scale at the end of the life
  Vec3                 c0, c1;                         // the color at the start and at the end (0..255)
  float                a0, a1;                         // the alpha at the start and at the end
  Vec3                 gravity;                        // cm/ms^2 (y is up)
  Material::AlphaFunc  func;
  };

static std::unique_ptr<ParticleFx> makeSprite(const SpriteDesc& d) {
  auto fx = std::make_unique<ParticleFx>();
  fx->dbgName          = d.name;
  fx->ppsValue         = d.pps;
  fx->ppsIsLooping     = true;
  fx->shpType          = ParticleFx::EmitterType::Sphere;
  fx->shpIsVolume      = true;
  fx->shpDim           = Vec3(3.f,3.f,3.f);
  fx->shpFOR           = ParticleFx::Frame::World;
  fx->dirMode          = ParticleFx::Dir::Rand;
  fx->dirFOR           = ParticleFx::Frame::World;
  fx->velAvg           = d.speed;
  fx->velVar           = d.speedVar;
  fx->lspPartAvg       = d.life;
  fx->lspPartVar       = d.life*0.3f;
  fx->flyGravity       = d.gravity;
  fx->visMaterial.tex   = softDotTex();
  fx->visMaterial.alpha = d.func;
  fx->visOrientation   = ParticleFx::Orientation::None;
  fx->visTexIsQuadPoly = true;
  fx->visTexColorStart = d.c0;
  fx->visTexColorEnd   = d.c1;
  fx->visSizeStart     = Vec2(d.size,d.size);
  fx->visSizeEndScale  = d.endScale;
  fx->visAlphaStart    = d.a0;
  fx->visAlphaEnd      = d.a1;
  fx->useEmittersFOR   = false;                         // stays in the world where it was emitted: the trail of the flight
  fx->prefferedTime    = uint64_t(d.life*1.3f);
  return fx;
  }

const ParticleFx* NbTrail::ammo(std::string_view effect, std::string_view item) {
  std::string n(effect);
  for(auto& c:n)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  auto has = [&](const char* k) { return n.find(k)!=std::string::npos; };

  // the additive-light material of the engine is lifted (see sword()), so the colors and the alphas are dark and low
  static std::unique_ptr<ParticleFx> fire, snow, poison, holy, blast, steel, edge, dust;
  if(has("FIREARROW")) {
    if(fire==nullptr)
      fire = makeSprite({"NB_AMMO_FIRE",90.f,420.f,0.012f,0.01f, 13.f,0.25f, Vec3(255,110,30),Vec3(120,20,0), 0.55f,0.f,
                         Vec3(0.f,0.00003f,0.f), Material::AdditiveLight});
    return fire.get();
    }
  if(has("MAGICARROW") || has("MAGICBOLT")) {
    if(snow==nullptr)
      snow = makeSprite({"NB_AMMO_SNOW",70.f,800.f,0.025f,0.02f, 6.f,0.5f, Vec3(210,235,255),Vec3(110,160,255), 0.6f,0.f,
                         Vec3(0.f,-0.00002f,0.f), Material::AdditiveLight});
    return snow.get();
    }
  if(has("POISONARROW")) {
    if(poison==nullptr)
      poison = makeSprite({"NB_AMMO_POISON",40.f,1000.f,0.01f,0.008f, 9.f,3.2f, Vec3(110,210,60),Vec3(40,100,30), 0.6f,0.f,
                           Vec3(0.f,0.00002f,0.f), Material::Transparent});
    return poison.get();
    }
  if(has("HOLYARROW") || has("HOLYBOLT")) {
    if(holy==nullptr)
      holy = makeSprite({"NB_AMMO_HOLY",70.f,700.f,0.02f,0.015f, 6.f,0.5f, Vec3(255,215,110),Vec3(200,140,40), 0.6f,0.f,
                         Vec3(0.f,0.00001f,0.f), Material::AdditiveLight});
    return holy.get();
    }
  // by the instance of the item (the scripts give no effect to them)
  std::string in(item);
  for(auto& c:in)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  auto is = [&](const char* k) { return in.find(k)!=std::string::npos; };
  if(is("EXPLOSIVE")) {      // hot sparks that fly out and fall
    if(blast==nullptr)
      blast = makeSprite({"NB_AMMO_BLAST",110.f,500.f,0.05f,0.04f, 5.f,0.3f, Vec3(255,170,50),Vec3(150,40,0), 0.6f,0.f,
                          Vec3(0.f,-0.00006f,0.f), Material::AdditiveLight});
    return blast.get();
    }
  if(is("PIERCING")) {       // steel glints: a thin cold streak
    if(steel==nullptr)
      steel = makeSprite({"NB_AMMO_STEEL",80.f,350.f,0.004f,0.003f, 5.f,0.4f, Vec3(200,225,255),Vec3(120,140,180), 0.55f,0.f,
                          Vec3(), Material::AdditiveLight});
    return steel.get();
    }
  if(is("SHARP")) {          // a red edge: sparks of a whetstone
    if(edge==nullptr)
      edge = makeSprite({"NB_AMMO_EDGE",70.f,380.f,0.012f,0.01f, 5.f,0.4f, Vec3(255,80,70),Vec3(120,20,20), 0.55f,0.f,
                         Vec3(), Material::AdditiveLight});
    return edge.get();
    }
  if(is("CRUSHING")) {       // a heavy bolt: grey dust puffs
    if(dust==nullptr)
      dust = makeSprite({"NB_AMMO_DUST",35.f,800.f,0.008f,0.006f, 8.f,2.6f, Vec3(150,135,115),Vec3(90,80,70), 0.5f,0.f,
                         Vec3(0.f,-0.00001f,0.f), Material::Transparent});
    return dust.get();
    }
  return nullptr;
  }
