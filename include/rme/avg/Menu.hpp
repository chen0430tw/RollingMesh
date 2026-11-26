#pragma once
#include <string>
#include <vector>
// Designed 2D menus: the title screen shown when the game starts and the Esc menu.
namespace rme::avg {
struct MenuButton {
  std::string label;
  // start, continue, quit on the title screen; resume, save, load, title, quit in Esc.
  std::string action;
};
struct MenuScreen {
  bool enabled = false;
  std::string title, subtitle, background; // background: absolute path or empty
  float dim = .35f;                        // darkening over the background or game
  bool left = false;                       // buttons on the left instead of centred
  std::vector<MenuButton> buttons;
};
struct MenuDesign {
  MenuScreen title, pause;
  static MenuDesign defaults();
  // .rmeui text; background paths are stored relative to `file`'s folder.
  std::string save(const std::string &file) const;
  static MenuDesign parse(const std::string &text, const std::string &file);
  static MenuDesign load(const std::string &file);
  std::vector<std::string> references() const;
};
// Actions a screen allows, with their display names.
const std::vector<std::pair<std::string, std::string>> &menuActions(bool title);
} // namespace rme::avg
