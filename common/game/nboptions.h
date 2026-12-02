#pragma once

// Returning New Balance: the options of the menu of its Union plugin (UNION_ABI.DLL), read out of the plugin.
// zCOption::ReadInt of the engine writes the default value into Gothic.ini when the key is not there, and the
// plugin reads all of them at the start, so the scripts (Menu_ReadInt) always see these defaults.

#include <string>
#include <string_view>
#include <cstdint>

#include "gothic.h"

namespace NbOptions {

struct Default {
  const char* section;
  const char* key;
  int32_t     value;
  };

// the options of the plugin with their default values (only its own sections: [GAME], [ENGINE]...
// are the options of the engine, OpenGothic has its own defaults for them)
inline constexpr Default defaults[] = {
  // NB fix 44: read by the plugin outside of its menu (zCOption::ReadInt with the default 1, 0x10280A31); without it
  // RX_ApplyAni_1H_DexSword gives the weapons of dexterity (sabres) the animations of the usual swords
  {"AST", "IsEnabledDexSwordAnims", 1},
  // NB fix 49: read by the scripts, written by the plugin with these defaults (zCOption::ReadInt) - the difficulty of
  // a new game, chosen in a window of the plugin that OpenGothic does not have. Without them: 0 learning points for
  // a level (bOptionLP), monsters with 25% of the life (bOptionMonsterHealth 0)...
  {"AST", "bOptionLP", 10},
  {"AST", "bOptionHealth", 3},
  {"AST", "bOptionMonsterExp", 2},
  {"AST", "bOptionMonsterHealth", 3},
  {"AST", "bOptionMonsterPower", 2},
  {"AST", "bOptionMonsterProt", 2},
  {"AST", "FULLSNC_MENU_OPTION", 19},
  {"AST", "bToggleQuickLootMessage", 1},
  {"AST", "bToggleDamageAboveHead", 1},
  {"AST", "bToggleDamageShow", 0},
  {"AST", "bToggleShieldBlockShow", 1},
  {"AST", "iMsgPositionX", 0},
  {"AST", "bTogglePetDamageShow", 0},
  {"AST", "bToggleHealAboveHead", 0},
  {"AST", "bShowEnemyHealth", 1},
  {"AST", "bShowKarma", 1},
  {"AST", "bHFTStatus", 1},
  {"AST", "bWatchTime", 1},
  {"AST", "bToggleFPS", 1},
  {"AST", "bShowBuffInfo", 1},
  {"AST", "bShowMonstersSkillEffect", 1},
  {"AST", "bShowNotice", 1},
  {"AST", "bSetColorNames", 1},
  {"AST", "bToggleShowCanSteal", 1},
  {"AST", "bShowDeadScreen", 1},
  {"AST", "bHealthAboveTarget", 1},
  {"AST", "bToggleManaAboveHead", 0},
  {"AST", "bShowDamagePlayerGot", 0},
  {"AST", "bHideStatusBars", 0},
  {"AST", "enableSaveReminder", 1},
  {"AST", "bScaleStr", 0},
  {"AST", "bShowSaveSlotText", 1},
  {"AST", "bShowPocket", 0},
  {"AST", "bShowBag", 0},
  {"AST", "bSkipLogo", 0},
  {"AST", "bFistBattleTip", 0},
  {"AST", "bToggle_SightColorAimBySpellLevel", 1},
  {"AST", "bToggleSpellHint", 0},
  {"AST", "bShowArrowBloodEffect", 0},
  {"AST", "bShowPlatoSandStorm", 0},
  {"AST", "bEnableDPSCounter", 0},
  {"AST", "bHidePotionSmokeEffect", 0},
  {"AST", "bSeparatePoisonDam", 0},
  {"AST", "bShowMesMemoryFull", 1},
  {"AST", "minSlotSL", 10},
  {"AST", "maxSlotSL", 15},
  {"AST", "bUseOldSavegameMenu", 0},
  {"AST", "keyDelayMenuPress", 300},
  {"AST", "bMinimalHealShow", 5},
  {"AST", "bToggleSeparateHealManaNumbers", 0},
  {"AST", "bToggleSeparateManaNumbers", 0},
  {"AST", "bHideWaterMageIceShield", 0},
  {"AST", "bShowSummonHealthBar", 1},
  {"AST", "bShowSummonHealthBarPosX", -1},
  {"AST", "bShowSummonHealthBarPosY", -1},
  {"AST", "bShowBleedMeleeProcBloodEffect", 1},
  {"AST", "bAnimateMessages", 0},
  {"AST", "bDeathCounterShow", 1},
  {"AST", "bHideBarsText", 0},
  {"AST", "bHideBarsTextValues", 0},
  {"AST", "bShowEffectPalUndeadProc", 1},
  {"AST", "bHeroStatusFoodX", 15},
  {"AST", "bHeroStatusFoodY", 1},
  {"AST", "fGallahadEffectLerp", 100},
  {"AST", "bShowMagicIceAddEffects", 1},
  {"AST", "bShowPoisonHero", 1},
  {"AST", "bWindFire", 1},
  {"AST", "bShowDiaryNumbers", 1},
  {"AST", "bShowHelpTextForHotbars", 1},
  {"AST", "pInvWithCategory", 0},
  {"AST", "bShowInvRender", 1},
  {"AST", "bShowNewItems", 1},
  {"AST", "bInvShowQuestItems", 1},
  {"AST", "bToggleInventoryLabels", 0},
  {"AST", "bNewInvView", 0},
  {"AST", "bReleaseMouseWindows", 1},
  {"AST", "bCheckSavegameBadFiles", 1},
  {"AST", "bMakeIniCopies", 1},
  {"AST", "bShowStaminaWhenInvOpen", 0},
  {"AST", "itemDescrSizeValue", 1},
  {"AST", "bToggleHotbar", 1},
  {"AST", "hotBarCellSize", 50},
  {"AST", "bToggleSpellBar", 1},
  {"AST", "bToggleHotbarSets", 0},
  {"AST", "bQuickLootEnabled", 1},
  {"AST", "bCanRenderHotbarInBattle", 1},
  {"AST", "bToggleHardBosses", 1},
  {"AST", "bCanSaveLeg", 1},
  {"AST", "AutoAIM", 0},
  {"AST", "aimLastTextureSize", 0},
  {"AST", "aimLastTextureId", 0},
  {"AST", "bToggleNontargetMagic", 1},
  {"AST", "ntmLastCursorId", 0},
  {"AST", "ntmLastTextureSize", 0},
  {"AST", "bTogglePartySprint", 0},
  {"AST", "bToggleDynamicNpcFocus", 0},
  {"AST", "bHideBadFocus", 0},
  {"AST", "bStrafeNFocusMelee", 1},
  {"AST", "bStrafeNFocusBow", 1},
  {"AST", "bStrafeNFocusMag", 1},
  {"AST", "bRemoveEmptyBodys", 0},
  {"AST", "bSafeHumanBodies", 0},
  {"AST", "bWispLootReaction", 0},
  {"AST", "bNewStrafe", 0},
  {"AST", "bToggleBossMusic", 1},
  {"AST", "bToggleMusicAnimalBoss", 0},
  {"AST", "bToggleHeroVoice", 1},
  {"AST", "bGlobalStaggerEnabled", 1},
  {"AST", "bShowStaggerVisual", 0},
  {"AST", "bShowPoisonBarVisual", 1},
  {"AST", "bFastSmoking", 0},
  {"AST", "bDualDepends", 0},
  {"AST", "bToggleWorldTimeAcceleration", 0},
  {"AST", "bG1ComboEnable", 0},
  {"AST", "bDontForceRotateHero", 0},
  {"AST", "FreezeHeroSpeedNormal", 0},
  {"AST", "bToggleLockPickHelper", 1},
  {"AST", "messagesMaxCountOnScreen", 7},
  {"AST", "bKillZSpyDebug", 0},
  {"AST", "bHidePocketsNpc", 1},
  {"AST", "noGrassGrassVal", 10},
  {"AST", "noGrassBushVal", 10},
  {"RENDERER_D3D", "zFogRadial", 1},
  {"BELIARS_RAGE", "RX_BeliarRage_Opt_MonstersExp", 70},
  {"BELIARS_RAGE", "RX_BeliarRage_Opt_SpawnMonsters", 1},
  {"BELIARS_RAGE", "RX_BeliarRage_Opt_HardCurse", 0},
  {"BELIARS_RAGE", "RX_BeliarRage_Opt_StaminaReduce", 1},
  {"BELIARS_RAGE", "RX_BeliarRage_Opt_AddDamageReduce", 1},
  {"BELIARS_RAGE", "RX_BeliarRage_Opt_RegenEnemies", 1},
  {"BELIARS_RAGE", "bSoundActive", 1},
  {"BELIARS_RAGE", "RX_BeliarRage_ShowVisualPos", 1},
  {"NB_OG", "bNewItems", 1},   // NB fix 121, 122: the marks of the unread documents in the inventory
  {"NB_OG", "bRemoveBodies", 1},   // NB fix 136: the empty bodies go away
  {"NB_OG", "bSkipMageSpeech", 0},   // NB fix 302: the speech of Xardas and Pyrokar before the ritual of the Eye of Innos
  {"NB_OG", "staggerPower", 3},    // NB fix 314: the stagger power (the choice: the fill per point of damage 0.08 / 0.16 / 0.24 / 0.32 = like the PC, the default), gamescript.cpp nbStaggerOnHit
  {"NB_OG", "bFreeAimBow", 1},     // NB fix 322: the free aiming of the bow and the crossbow (the crosshair; off - the old way, the focus)
  {"NB_OG", "bFreeAimMagic", 1},   // NB fix 322: the free aiming of the spells
  {"NB_OG", "bBossStunlock", 1},   // NB fix 333: the monsters that are not bosses (Ogr, skeleton warriors) are interrupted by every blow like on the PC
  {"NB_OG", "bDodge", 1},          // NB fix 317: the dodge of the hero (the armor, the skill Unik), gamescript.cpp nbHeroDodge
  {"NB_OG", "damageTaken", 0},     // NB fix 315: the damage the hero takes from the enemies (the choice: 100/75/50/35%), damagecalculator.cpp
  {"NB_OG", "worldLight", 4},      // NB fix 309: the brightness of the picture (the choice: x3), graphics/renderer.cpp
  {"NB_OG", "bXpBar", 1},          // NB fix 137: the bar of the experience on the HUD
  {"NB_OG", "bVobsWithWorld", 1},  // NB fix 147: the objects (trees, fences, rocks) are drawn as far as the land
  };

struct Option {
  const char* name;     // RX_MENU_TITLE_STR_<name> in GOTHIC.DAT
  const char* section;
  const char* key;
  int         category; // RX_MENU_CAT_<category>
  const char* label = nullptr; // the text when GOTHIC.DAT has no RX_MENU_TITLE_STR_<name> (the options of OpenGothic)
  const char* choices = nullptr; // NB fix 109: the values "a|b|c" (the index is written), nullptr - off/on
  };

// the options shown in OpenGothic: the switches that the scripts themselves read (Menu_ReadInt),
// the rest of the menu of the plugin changes things that only the plugin does
// (not here: AutoAIM - the scripts set it back to 0 themselves; bShowStaminaWhenInvOpen - the inventory of the plugin)
inline constexpr Option shown[] = {
  // NB fix 108: only the switches that work in OpenGothic, by the categories of the plugin (RX_MENU_CAT_*)
  // the interface
  {"SHOW_GODS_KARMA", "AST", "bShowKarma", 0},
  {"SHOW_BUFFS", "AST", "bShowBuffInfo", 0},   // NB fix 62: the list of the effects (game/gamescript.cpp)
  {"SHOW_HUNGER", "AST", "bHFTStatus", 0},
  {"SHOW_PLACES_NAMES", "AST", "bShowNotice", 0},
  {"SHOW_DEATH_SCREEN", "AST", "bShowDeadScreen", 0},   // NB fix 108: YOU_DIE.TGA (mainwindow.cpp) and the music
  {"SHOW_POISON_HERO", "AST", "bShowPoisonHero", 0},
  {"SHOW_PAL_UNDEAD_PROC", "AST", "bShowEffectPalUndeadProc", 0},
  {"SHOW_SKIP_LOGO", "AST", "bSkipLogo", 0},
  // NB fix 121, 122: the marks of the unread documents in the inventory (ui/inventorymenu.cpp), on by default
  {"OG_NEW_ITEMS", "NB_OG", "bNewItems", 0, "Oznaczanie nowych przedmiot\xF3w w ekwipunku"},
  // NB fix 137: the bar of the experience (mainwindow.cpp, drawTouchBars), moved and resized in the editor of the HUD
  {"OG_XP_BAR", "NB_OG", "bXpBar", 0, "Pasek do\x9Cwiadczenia"},
  // the gameplay
  {"GAMEPLAY_HARDBOSSES", "AST", "bToggleHardBosses", 2},   // NB fix 332: shown as "Ulepszone AI przeciwników" (the text of the scripts); off = RX_ApplyStagger makes the bosses interruptable
  {"GAMEPLAY_SAVES", "AST", "bCanSaveLeg", 2},
  {"GAMEPLAY_HERO_REACTIONS", "AST", "bToggleHeroVoice", 2},
  // NB fix 315: the touch screen is harder than the PC - less damage taken from the enemies (any save)
  // NB fix 317: the chance to dodge a blow from the armor and the skill Unik (like the PC)
  // NB fix 322: the free aiming of the touch screen - the crosshair; when it is off, the shot goes the old way (to the focus)
  {"OG_FREEAIM_BOW", "NB_OG", "bFreeAimBow", 2, "Auto celowanie \xB3ukiem/kusz\xB9"},
  {"OG_FREEAIM_MAGIC", "NB_OG", "bFreeAimMagic", 2, "Auto celowanie magi\xB9"},
  {"OG_BOSS_STUNLOCK", "NB_OG", "bBossStunlock", 2, "Stunlock du\xBFych potwor\xF3w (jak na PC)"},
  {"OG_DODGE", "NB_OG", "bDodge", 2, "Uniki bohatera"},
  {"OG_DAMAGE_TAKEN", "NB_OG", "damageTaken", 3, "Obra\xBF" "enia otrzymywane", "100%|75%|50%|35%"},
  // NB fix 314: the knock down of the enemies by the blows of the hero (game/gamescript.cpp, nbStaggerOnHit)
  {"OG_STAGGER", "AST", "bGlobalStaggerEnabled", 2, "Og\xB3uszanie wrog\xF3w"},
  {"OG_STAGGER_POWER", "NB_OG", "staggerPower", 3, "Si\xB3" "a og\xB3uszania", "S\xB3" "abe (0,08)|\x8Credni (0,16)|Mocne (0,24)|Jak na PC (0,32)"},
  {"GAMEPLAY_MUSIC_BOSS", "AST", "bToggleBossMusic", 2},             // NB fix 108: RX_CheckMusicBoss
  {"GAMEPLAY_MUSIC_BOSS_ANIMAL", "AST", "bToggleMusicAnimalBoss", 2},
  {"GAMEPLAY_PARTY_SPRINT", "AST", "bTogglePartySprint", 2},         // NB fix 108: RX_RestoreSprint
  // NB fix 136: the bodies with nothing to take go away (game/gamescript.cpp, nbBodiesTick)
  {"OG_REMOVE_BODIES", "NB_OG", "bRemoveBodies", 2, "Usuwanie pustych cia³"},
  // NB fix 302: AST/bSkipXardasPyrokarSpeech of the scripts (B_GetTime) reads this one (gamescript.cpp, Menu_ReadInt)
  {"OG_SKIP_MAGE_SPEECH", "NB_OG", "bSkipMageSpeech", 2, "Pomijaj mow\xEA Xardasa i Pyrokara"},
  // NB fix 108: the acrobatics of the touch screen (NB fix 86) - here instead of the settings of the touch screen
  {"OG_ACROBATIC", "MOBILE", "acrobatic", 2, "Akrobatyka (przewrotki na A/D)"},
  // the details
  // NB fix 109: the range of the characters (a slider of the plugin, 3000-7000): drawcommands.cpp, visibility_pass.comp
  // NB fix 309: the whole picture (the sky, the clouds, the world) brighter than OpenGothic gives - the multiplier of the
  // exposure before the tonemapping (the index of the choice: graphics/renderer.cpp, kWorldLight)
  {"OG_WORLD_LIGHT", "NB_OG", "worldLight", 3, "Jasno\x9C\xE6 obrazu", "standardowa|x1,5|x2|x2,5|x3|x4"},
  {"OG_NPC_DISTANCE", "NB_OG", "npcDistance", 3, "Zasi\xEAg rysowania postaci", "bez limitu|30 m|40 m|50 m|60 m|70 m|100 m"},
  // NB fix 146, 147: "Rysowanie świata" - the range of the land and of the objects on it together (trees, fences, rocks,
  // shrines: NB_OG/bVobsWithWorld), the same setting as "Zasięg widzenia" of the options of the game
  // (PERFORMANCE/sightValue 0..14 = 50..750 m)
  {"OG_WORLD_DISTANCE", "PERFORMANCE", "sightValue", 3, "Rysowanie \x9Cwiata", "50 m|100 m|150 m|200 m|250 m|300 m|350 m|400 m|450 m|500 m|550 m|600 m|650 m|700 m|750 m"},
  {"SHOW_SCALE_NPC", "AST", "bScaleStr", 3},
  {"SHOW_HIDE_NPC_POCKETS", "AST", "bHidePocketsNpc", 3},
  // the rage of Beliar
  {"BR_SPAWN_MONSTERS", "BELIARS_RAGE", "RX_BeliarRage_Opt_SpawnMonsters", 4},
  {"BR_HARD_CURSE", "BELIARS_RAGE", "RX_BeliarRage_Opt_HardCurse", 4},
  {"BR_STAMINA_REDUCE", "BELIARS_RAGE", "RX_BeliarRage_Opt_StaminaReduce", 4},
  {"BR_DAMAGE_REDUCE", "BELIARS_RAGE", "RX_BeliarRage_Opt_AddDamageReduce", 4},
  {"BR_REGEN_ENEMIES", "BELIARS_RAGE", "RX_BeliarRage_Opt_RegenEnemies", 4},
  // NB fix 53: not of the plugin - the light of the day also at night (graphics/sky/sky.cpp), for testing the mod
  {"OG_NIGHT_AS_DAY", "NB_OG", "bNightAsDay", 0, "Jasna noc (do test\xF3w)"},
  // not here: bShowPocket, bShowBag - the models on the hero are not done yet (EXT_PutInSlot)
  };


/// writes the default value of every option that is not in Gothic.ini yet (as zCOption::ReadInt does)
inline void ensureDefaults() {
  for(auto& d:defaults) {
    if(Gothic::settingsGetS(d.section,d.key).empty())
      Gothic::settingsSetI(d.section,d.key,d.value);
    }
  }

}
