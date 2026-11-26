#include "rme/avg/Menu.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace rme::avg {
namespace {
namespace fs = std::filesystem;
fs::path path8(const std::string &s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string utf8(const fs::path &p) {
  auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
void require(bool ok, const std::string &why) {
  if (!ok)
    throw std::runtime_error("菜单设计：" + why);
}
} // namespace
const std::vector<std::pair<std::string, std::string>> &menuActions(bool title) {
  static const std::vector<std::pair<std::string, std::string>> titleActions{
      {"start", "开始游戏"}, {"continue", "读取进度"}, {"quit", "退出游戏"}};
  static const std::vector<std::pair<std::string, std::string>> pauseActions{
      {"resume", "继续"}, {"save", "保存进度"}, {"load", "读取进度"}, {"title", "返回主画面"}, {"quit", "退出游戏"}};
  return title ? titleActions : pauseActions;
}
MenuDesign MenuDesign::defaults() {
  MenuDesign d;
  d.title.enabled = true;
  d.title.title = "我的游戏";
  d.title.subtitle = "RollingMesh Engine";
  d.title.dim = .45f;
  for (auto &[action, label] : menuActions(true))
    d.title.buttons.push_back({label, action});
  d.pause.enabled = true;
  d.pause.title = "暂停";
  d.pause.dim = .55f;
  for (auto &[action, label] : menuActions(false))
    d.pause.buttons.push_back({label, action});
  return d;
}
std::string MenuDesign::save(const std::string &file) const {
  auto base = file.empty() ? fs::path{} : path8(file).parent_path();
  std::ostringstream out;
  out << "RME_UI 1\n";
  for (auto [name, screen] : {std::pair{"title", &title}, {"pause", &pause}}) {
    std::string background = screen->background;
    if (!background.empty() && !base.empty()) {
      auto relative = path8(background).lexically_relative(base);
      if (!relative.empty() && *relative.begin() != "..") {
        background = utf8(relative);
        std::replace(background.begin(), background.end(), '\\', '/');
      }
    }
    out << '[' << name << "]\nenabled " << screen->enabled << "\ntitle " << std::quoted(screen->title)
        << "\nsubtitle " << std::quoted(screen->subtitle) << "\nbackground " << std::quoted(background)
        << "\ndim " << screen->dim << "\nalign " << (screen->left ? "left" : "center") << '\n';
    for (auto &b : screen->buttons)
      out << "button " << std::quoted(b.label) << ' ' << b.action << '\n';
  }
  return out.str();
}
MenuDesign MenuDesign::parse(const std::string &text, const std::string &file) {
  std::istringstream in(text);
  std::string magic;
  int version = 0;
  require(bool(in >> magic >> version) && magic == "RME_UI" && version == 1, "不是 RME_UI 1 文件");
  MenuDesign d;
  MenuScreen *screen = nullptr;
  bool titleScreen = false;
  std::string line;
  std::getline(in, line);
  unsigned number = 1;
  auto base = file.empty() ? fs::path{} : path8(file).parent_path();
  while (std::getline(in, line)) {
    ++number;
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.empty() || line[0] == '#')
      continue;
    if (line == "[title]" || line == "[pause]") {
      titleScreen = line == "[title]";
      screen = titleScreen ? &d.title : &d.pause;
      screen->buttons.clear();
      continue;
    }
    require(screen != nullptr, "第 " + std::to_string(number) + " 行不在 [title] 或 [pause] 之内");
    std::istringstream row(line);
    std::string key;
    row >> key;
    bool ok = true;
    if (key == "enabled")
      ok = bool(row >> screen->enabled);
    else if (key == "title")
      ok = bool(row >> std::quoted(screen->title));
    else if (key == "subtitle")
      ok = bool(row >> std::quoted(screen->subtitle));
    else if (key == "background") {
      ok = bool(row >> std::quoted(screen->background));
      if (!screen->background.empty() && path8(screen->background).is_relative() && !base.empty())
        screen->background = utf8((base / path8(screen->background)).lexically_normal());
    } else if (key == "dim")
      ok = bool(row >> screen->dim) && std::isfinite(screen->dim) && screen->dim >= 0 && screen->dim <= 1;
    else if (key == "align") {
      std::string a;
      ok = bool(row >> a) && (a == "left" || a == "center");
      screen->left = a == "left";
    } else if (key == "button") {
      MenuButton b;
      ok = bool(row >> std::quoted(b.label) >> b.action);
      auto &allowed = menuActions(titleScreen);
      ok = ok && !b.label.empty() &&
           std::any_of(allowed.begin(), allowed.end(), [&](auto &a) { return a.first == b.action; });
      screen->buttons.push_back(b);
    } else
      ok = false;
    require(ok, "第 " + std::to_string(number) + " 行无效：" + line);
  }
  require(d.title.buttons.size() <= 12 && d.pause.buttons.size() <= 12, "每个画面最多 12 个按钮");
  return d;
}
MenuDesign MenuDesign::load(const std::string &file) {
  std::ifstream in(path8(file), std::ios::binary);
  require(bool(in), "无法打开 " + file);
  std::string text((std::istreambuf_iterator<char>(in)), {});
  return parse(text, file);
}
std::vector<std::string> MenuDesign::references() const {
  std::vector<std::string> out;
  for (auto *s : {&title, &pause})
    if (!s->background.empty())
      out.push_back(s->background);
  return out;
}
} // namespace rme::avg
