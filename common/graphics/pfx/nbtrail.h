#pragma once

#include <string_view>

class ParticleFx;

/// NB fix 260: the traces that the PC version draws: a pale streak after the blade of a swing and a bright streak after
/// a flying arrow or a bolt. The particles are made in the code (no data of the game): a soft white sprite generated
/// in the memory, in the world frame, so they stay where they were emitted and fade out in a fraction of a second
namespace NbTrail {
  const ParticleFx* arrow();   // a tiny bright dots after the ammunition
  const ParticleFx* sword();   // a wide pale smear after the blade
  /// NB fix 319: the flight effect of the special ammunition by the name of its effect (SPELLFX_FIREARROW, SPELLFX_MAGICARROW,
  /// SPELLFX_MAGICBOLT, SPELLFX_POISONARROW, SPELLFX_HOLYARROW, SPELLFX_HOLYBOLT); nullptr for any other. Fire: embers, magic: snow,
  /// poison: green smoke, holy: gold sparks. The particles stay in the world after the ammunition.
  /// NB fix 319: the ammunition without an effect in the scripts gets one by the name of its instance (ITRW_EXPLOSIVEARROW, ITRW_EXPLOSIVEBOLT,
  /// ITRW_PIERCINGBOLT, ITRW_SHARPBOLT, ITRW_CRUSHINGBOLT): sparks, steel glints, dust.
  const ParticleFx* ammo(std::string_view effect, std::string_view item=std::string_view());
  }
