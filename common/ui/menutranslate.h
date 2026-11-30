#pragma once

#include <string>
#include <string_view>

namespace zenkit { struct IMenuItem; }

/// The language of the menus of the options, chosen in the corner of the screen of the options: the texts of the scripts of the
/// game (its language) or English, Polish, Russian for the standard items of Gothic 1 and 2 (MENUITEM_GAME_SUB_TITLES, ...).
/// A player with a German game reads the options in English. The fonts of the game are pictures of one code page: Russian is
/// offered only by a game with Cyrillic fonts, Polish letters on another game lose their accents.
class MenuTranslate {
  public:
    enum Lang : int { Game = 0, English = 1, Polish = 2, Russian = 3 };

    static Lang        language();
    static void        setLanguage(Lang l);
    /// the next language of the button: Russian only with Cyrillic fonts
    static Lang        next(Lang l);
    static const char* label(Lang l);

    /// replaces the texts of a known item by the chosen language
    static void        apply(std::string_view itemName, zenkit::IMenuItem& item);

  private:
    static void        learnFonts(std::string_view text);
    static std::string encode(std::string_view utf8, Lang l);
  };
