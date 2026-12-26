#pragma once
// RME Studio「文件 → 导出角色…」: one rigged GLB to GTA SA / VC, PES 2021, MMD, VRChat and
// Live2D. The work is done by tools/character_pipeline/pipeline.py, run hidden as a child
// process; this window starts it, shows how far it is, and lets the user drag the eyes,
// brows, mouth and chin it found to where they belong. Corrections are kept in
// <output>/<Name>-profile.json, the same file the command line takes with --profile.
#include <functional>
#include <memory>
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace rme::gui {
// Child control ids (scripted checks find them with GetDlgItem).
enum CharacterControl : unsigned {
  CxSource = 100,
  CxBrowseSource,
  CxName,
  CxDisplay,
  CxOutput,
  CxBrowseOutput,
  CxDetect,
  CxExport,
  CxStop,
  CxProgress,
  CxStatus,
  CxLog,
  CxOpenFolder,
  CxPicture,   // which picture is shown
  CxWholeView,
  CxCanvas,    // the picture with the marks
  CxCoat,
  CxSkirt,
  CxPickSkin,
  CxPickHair,
  CxReset,
  CxHint,
  CxTargetFirst = 140, // six check boxes: sa, vc, pes, mmd, vrchat, live2d
  CxStateFirst = 150,  // and their state texts
  CxLabelFirst = 160
};

class CharacterExport {
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  // notify: a line for Studio's status bar, and whether it is an error.
  CharacterExport(HWND owner, std::function<void(const std::wstring &, bool)> notify);
  ~CharacterExport(); // ends a running export; finished steps are kept and skipped next time
  CharacterExport(const CharacterExport &) = delete;
  CharacterExport &operator=(const CharacterExport &) = delete;
  // Shows the window; model fills in the source when none has been chosen yet.
  void open(const std::wstring &model = {});
  void retranslate();
  bool message(MSG &); // keyboard navigation; true when handled
  HWND hwnd() const;
};
} // namespace rme::gui
