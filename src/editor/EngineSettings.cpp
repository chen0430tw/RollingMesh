#include "rme/editor/EngineSettings.hpp"
#include "rme/io/AtomicFile.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <windows.h>
namespace rme::editor {
namespace {
namespace fs = std::filesystem;
std::string utf8(const fs::path &p) {
  auto s = p.generic_u8string();
  return {reinterpret_cast<const char *>(s.data()), s.size()};
}
fs::path environment(const wchar_t *name) {
  wchar_t value[32768]{};
  auto n = GetEnvironmentVariableW(name, value, 32768);
  return n && n < 32768 ? fs::path(value) : fs::path{};
}
std::wstring &program() {
  static std::wstring name = L"RollingMesh";
  return name;
}
} // namespace
void EngineSettings::application(const std::wstring &name) {
  if (name.empty() || name.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos)
    throw std::invalid_argument("invalid program name for engine settings");
  program() = name;
}
std::string EngineSettings::folder() {
  auto dir = environment(L"RME_SETTINGS_DIR");
  if (dir.empty()) {
    auto local = environment(L"LOCALAPPDATA");
    if (local.empty())
      throw std::runtime_error("cannot locate LOCALAPPDATA");
    dir = local / program() / L"Studio";
  }
  fs::create_directories(dir);
  return utf8(fs::absolute(dir).lexically_normal());
}
std::string EngineSettings::file() {
  return utf8(fs::path(std::u8string(reinterpret_cast<const char8_t *>(folder().c_str()))) / L"engine.rmesettings");
}
std::string EngineSettings::pluginFolder() {
  auto dir = fs::path(std::u8string(reinterpret_cast<const char8_t *>(folder().c_str()))) / L"Plugins";
  fs::create_directories(dir);
  return utf8(dir);
}
EngineSettings EngineSettings::load() {
  EngineSettings s;
  std::ifstream in(fs::path(std::u8string(reinterpret_cast<const char8_t *>(file().c_str()))), std::ios::binary);
  if (!in)
    return s;
  std::string line;
  unsigned number = 0;
  while (std::getline(in, line)) {
    ++number;
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.empty() || line[0] == '#')
      continue;
    std::istringstream row(line);
    std::string key;
    row >> key;
    bool ok = true;
    if (number == 1 && key == "RME_SETTINGS")
      continue;
    if (key == "project")
      ok = bool(row >> std::quoted(s.lastProject));
    else if (key == "backend")
      ok = bool(row >> s.backend) && (s.backend == "vulkan" || s.backend == "d3d12");
    else if (key == "window") {
      std::array<int, 4> w{};
      std::string state;
      ok = bool(row >> w[0] >> w[1] >> w[2] >> w[3]) && w[2] > 0 && w[3] > 0 && w[2] < 100000 && w[3] < 100000;
      if (ok) {
        s.window = w;
        if (row >> state)
          s.maximized = state == "maximized";
      }
    } else if (key == "panel")
      ok = bool(row >> s.panel) && s.panel >= 0 && s.panel < 64;
    else if (key == "language")
      ok = bool(row >> s.language) && (s.language == "zh" || s.language == "en" || s.language == "ja");
    else if (key == "navgroups")
      ok = bool(row >> s.collapsedGroups) && s.collapsedGroups >= 0 && s.collapsedGroups < 16;
    else if (key == "panels") {
      std::string state;
      ok = bool(row >> state);
      s.panelsCollapsed = state == "collapsed";
    } else if (key == "plugin") {
      std::string manifest;
      ok = bool(row >> std::quoted(manifest)) && !manifest.empty();
      if (ok)
        s.enabledPlugins.insert(manifest);
    } else
      ok = false;
    if (!ok) {
      if (key == "backend")
        s.backend.clear();
      if (key == "panel")
        s.panel = -1;
      std::fprintf(stderr, "[settings] skipped line %u: %s\n", number, line.c_str());
    }
  }
  return s;
}
void EngineSettings::save() const {
  std::ostringstream out;
  out << "RME_SETTINGS 1\n"
      << "# RME Studio engine settings. Written by Studio; safe to edit while it is closed.\n";
  if (!lastProject.empty())
    out << "project " << std::quoted(lastProject) << '\n';
  if (!backend.empty())
    out << "backend " << backend << '\n';
  if (window[2] > 0 && window[3] > 0)
    out << "window " << window[0] << ' ' << window[1] << ' ' << window[2] << ' ' << window[3]
        << (maximized ? " maximized" : " normal") << '\n';
  if (panel >= 0)
    out << "panel " << panel << '\n';
  out << "panels " << (panelsCollapsed ? "collapsed" : "shown") << '\n';
  if (collapsedGroups)
    out << "navgroups " << collapsedGroups << '\n';
  if (language != "zh")
    out << "language " << language << '\n';
  for (auto &p : enabledPlugins)
    out << "plugin " << std::quoted(p) << '\n';
  if (!writeTextAtomically(file(), out.str()))
    throw std::runtime_error("无法写入引擎设定档 " + file());
}
} // namespace rme::editor
