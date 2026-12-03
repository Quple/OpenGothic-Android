#pragma once

#include <string>
#include <string_view>

/// The windows of the game for the unattended checks of the mods console (debug.ui...): a key goes through the window
/// as from the keyboard, the state is read from the menus. MainWindow answers while it exists.
namespace DebugUi {
  /// the key is a name of a key ("Home", "End", "Left", "Escape", "Return", "Space", "A".."Z") or an action of the game
  /// ("weapon", "inventory", "forward"...); a press and a release
  bool        key(std::string_view key, bool shift);
  bool        openMenu(std::string_view name);
  bool        menuActive();
  bool        openInventory();
  std::string inventory();
  /// the category of the inventory window by the order of the scripts (0 all ... 8 other), as a tab of the touch screen
  bool        setCategory(int index);
  bool        touch();
  std::string dialog();
  }
