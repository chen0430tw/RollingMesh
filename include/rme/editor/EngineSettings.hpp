#pragma once
// Engine-wide Studio settings, kept per user rather than per project:
//   %LOCALAPPDATA%/RollingMesh/Studio/engine.rmesettings
// (or the folder named by the RME_SETTINGS_DIR environment variable, which the
// validators use to stay away from the user's own settings).
// Plugins installed from Studio live in <that folder>/Plugins and are listed in
// every project; the ones the user enabled are enabled again at the next start.
#include <array>
#include <set>
#include <string>
namespace rme::editor {
struct EngineSettings {
  std::string lastProject;              // reopened when Studio starts without a project
  std::string backend;                  // "vulkan" / "d3d12": used when none is given on the command line
  std::array<int, 4> window{};          // x, y, width, height of the restored Studio window; width 0 = default
  bool maximized = false, panelsCollapsed = false;
  int panel = -1;                       // last tool panel page, -1 = default
  int collapsedGroups = 0;              // folded navigation groups, one bit each
  std::string language = "zh";          // UI language: zh, en or ja
  std::set<std::string> enabledPlugins; // manifest paths, plus "builtin:<kind>" for built-in modules

  // Program whose settings these are: "RollingMesh" (RME Studio, default) or
  // "RollingAnime"; picks %LOCALAPPDATA%\<program>\Studio. Call before folder().
  static void application(const std::wstring &program);
  static std::string folder();          // created on demand
  static std::string file();
  static std::string pluginFolder();    // created on demand
  // A missing file gives defaults; an unreadable line is skipped (the rest still loads).
  static EngineSettings load();
  void save() const;                    // atomic write; throws when the folder is not writable
};
} // namespace rme::editor
