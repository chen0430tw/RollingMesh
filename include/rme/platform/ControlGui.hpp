#pragma once
#include "rme/anime/CelStore.hpp"
#include "rme/anime/Timeline.hpp"
#include "rme/editor/EditorProject.hpp"
#include "rme/editor/Placement.hpp"
#include "rme/render/ParticleField.hpp"
#include "rme/render/RenderingSpectrum.hpp"
#include "rme/stack/SpriteStack.hpp"
#include "rme/editor/ProjectDocument.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rme::gui {
// Studio window arrangement remembered between runs (see editor::EngineSettings).
struct Layout {
  std::array<int, 4> window{}; // x, y, width, height of the restored window; width 0 = default
  bool maximized = false, panelsCollapsed = false;
  int panel = -1;              // tool panel page, -1 = default
  int collapsedGroups = 0;     // bit g set: navigation group g (场景, 资产, 画面, 项目) is folded
  int language = 0;            // rme::gui::Language: 0 中文, 1 English, 2 日本語
};
struct Options {
  bool enabled = false, report = false, integrated = true;
  bool anime = false; // RollingAnime: its own title and a timeline in the bottom dock
  std::string project;
  Layout layout;
  bool parse(const std::string &);
};
enum class ActionType {
  TimeScale,
  StreamRange,
  ResetCamera,
  TogglePreview,
  Join,
  Host,
  Leave,
  ImportAsset,
  LoadAsset,
  RefreshProject,
  ApplyMaterial,
  SaveMaterial,
  LoadMotion,
  PlayMotion,
  SeekMotion,
  PutKey,
  DeleteKey,
  SaveMotion,
  ApplyParticles,
  ResetParticles,
  EnablePlugin,
  DisablePlugin,
  InstallPlugin,
  RemovePlugin,
  ApplyStack,      // values: enabled, voxel, maxSize, shade, pitch, side-scroll
  ExportStack,     // text: PNG path; bakes the selected objects together
  ApplyAudio,      // arguments: bgm, ambient, jump, footstep, menu; values: bgm volume, loop, ambient volume, effects volume
  PreviewMusic,    // text: file, value: volume, second: channel (0 music, 1 ambience)
  StopPreview,
  SelectObjects,
  SelectRegion,
  ApplyPlacement,
  PlacementMode,
  SavePrefab,
  LoadPrefab,
  SaveProject,
  OpenProject,
  RegisterProject,
  CloseEditor,
  ApplySpectrum,
  EditLight,
  ApplyMedium,
  ConfigureGameplay,
  TogglePlay,
  ExportProject,
  CheckExportTarget,
  DeleteAsset,
  DeleteObjects,
  NewProject,
  ShowScriptEditor,
  Undo,
  Redo,
  AddPrimitive,
  DragAsset, // text = source, value/second = viewport u/v (second < 0: outside)
  DropAsset,
  SetBackground, // value 0 background / 1 floor / -1 reset; values = colour r g b (0..1) or text = image
  ConfigureAvg, // text = script, value = enabled
  NewAvgScript, // value = enabled
  ConfigureMenu, // text = RME_UI design
  MenuPreview,   // value = screen shown in the viewport (0 title, 1 Esc, -1 none), text = design
  // RollingAnime timeline. target strings follow anime::Track::target.
  AnimeSeek,        // value = frame
  AnimePlay,        // value = 1 play, 0 stop, -1 toggle
  AnimeKey,         // text = target ("" = selected objects, else the camera), value = frame
  AnimeDeleteKey,   // text = target, value = frame
  AnimeMoveKey,     // text = target, value = from frame, second = to frame
  AnimeEase,        // text = target, value = frame, second = anime::Ease
  AnimeTrack,       // text = target, extra = "hide" | "lock" | "delete"
  AnimeSettings,    // values = fps, frames, on N
  AnimeStyle,       // values = toon, outline, outline width
  AnimeMorph,       // text = morph name, value = weight, second = 1 to key it at the current frame
  AnimeAutoKey,     // value = 1 records a key whenever a placement is applied
  AnimeExportVideo, // text = .mp4 path (frames go to a sibling "<name>_frames" folder)
  AnimeExportSheet, // text = .csv path
  AnimeOptions,     // values = onion on, ghosts before, after, spacing, export width, height (0 0 = default), paper width, height
  AnimeMode2D,      // value = 1 hand-drawn cel mode, 0 3D
  AnimeExpose,      // text = cel layer, value = frame, second = drawing number (0 blank, -1 remove the exposure)
  AnimeLayer,       // text = layer name, extra = "add"
  AnimeActorTracks, // 三渲二: a track for every actor of the scene that has none yet
  AnimeDrawn,       // text = layer, value = drawing: the canvas changed a drawing (marks the project unsaved)
  AnimeLook,        // values = shadow rgb, border, highlight, line rgb, colour trace, taper, inner lines,
                    //          glow, diffusion, gradient, gradient rgb, gradient angle, export layers, cels over 3D
  AnimePalette,     // 色指定表: value = style index (0-based), values = r g b a (0..255), text = its
                    // name. Every drawing painted with that style is repainted.
  AnimeStylePreset, // 画风预设: value = anime::stylePreset index. Sets the whole look at once.
  AnimeMaterial     // 色指定 of the selected objects' own materials. extra = "apply" | "clear";
                    // values (apply only) = shadow rgb, border, highlight, line rgb
};
struct Action {
  ActionType type;
  double value = 0, second = 0;
  std::string text;
  std::vector<double> values;
  std::string extra;
  std::vector<std::string> arguments;
};
struct Content {
  std::string root;
  std::vector<editor::Asset> assets;
  std::vector<editor::File> files;
  std::vector<editor::Plugin> plugins;
  std::vector<std::string> bones;
  std::vector<editor::Key> keys;
  std::vector<editor::Object> objects;
  std::vector<uint64_t> selection;
  editor::Placement selectionTransform;
};
struct Status {
  std::string backend, device, network = "离线", address = "127.0.0.1:7777";
  std::string model, pluginState;
  double motionTime = 0, motionDuration = 3;
  bool motionPlaying = true, particles = false;
  // Presented frames: average rate and time, and the slowest frame of the sample.
  double fps = 0, frameMs = 0, worstMs = 0;
  unsigned particleTicks = 0;
  double world = 0, real = 0, scale = 1, rtt = 0;
  unsigned players = 0, localId = 0;
  uint64_t tick = 0, dropped = 0, residentBytes = 0, budgetBytes = 0;
  unsigned resident = 0, queued = 0, loading = 0, ready = 0, failed = 0;
  float loadRadius = 25, unloadRadius = 35;
  bool clockEditable = true, streaming = false, canStart = true,
       canLeave = false;
};
struct Frame {
  std::string name;
  void *window = nullptr;
  void *parent = nullptr;
  bool visible = false;
};
// An owned native tool window, with a collection of named direct child frames.
// This is inspired by Window.frames, not an embedded browser/DOM
// implementation.
class Window {
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  Window(void *owner, Options = {}, bool hidden = false);
  ~Window();
  Window(const Window &) = delete;
  Window &operator=(const Window &) = delete;
  bool message(void *nativeMsg);
  void update(const Status &);
  void content(const Content &);
  void material(const editor::Material &);
  void spectrum(const rs::State &);
  void lighting(const rs::Lighting &);
  void medium(const rs::Medium &);
  void projectInformation(const std::string &, bool dirty);
  void projectSaved(const std::string &);
  void gameplay(const std::string& character,const std::string& assembly,const std::array<int,3>& clips);
  void playState(bool playing);
  void avg(const std::string &script, bool enabled);
  void stack(const stack::Options &);
  void audio(const editor::ProjectAudio &);
  // Project background and floor, for the colour pickers' starting colours.
  void scenery(const editor::Scenery &);
  // RollingAnime timeline shown in the bottom dock; morphs lists the MMD expressions.
  void timeline(const anime::Timeline &, double frame, bool playing, const std::vector<std::string> &morphs);
  void timelineCursor(double frame, bool playing);
  // Drawings of the 2D cel layers (owned by the engine, outlives the window).
  void cels(anime::CelStore *);
  // RME_UI text of the designed menus (empty: none).
  void menus(const std::string &design);
  void exportBusy(bool busy);
  // Labels of the next undo / redo step; empty disables the command.
  // serial: the engine history's step counter (EditHistory::serial), so RollingAnime can put
  // drawing-desk strokes and project edits into one undo order.
  void history(const std::string &undo, const std::string &redo, uint64_t serial = 0);
  // Highlights a catalog asset in every asset list.
  void pickAsset(const std::string &source);
  // Transient status-bar text that is not logged.
  void hint(const std::string &);
  std::string projectDialog(bool save);
  void placementMode(bool enabled, float plane, float snap);
  std::vector<Action> takeActions();
  void feedback(const std::string &, bool error = false);
  void toggle();
  // Current Studio window arrangement (the start layout before the window exists).
  Layout layout() const;
  bool created() const;
  void *nativeWindow() const;
  size_t length() const;
  Frame frame(size_t index) const;
  std::optional<Frame> frame(std::string_view name) const;
  void report() const;
};
// Stable IDs allow UI automation and future native integrations to address
// controls.
enum Control : unsigned {
  WorldTab = 101,
  StreamTab = 102,
  NetworkTab = 103,
  WorldStatus = 200,
  ScaleEdit = 201,
  ScaleApply = 202,
  Pause = 203,
  CameraReset = 204,
  Preview = 205,
  StreamStatus = 300,
  LoadRadius = 301,
  UnloadRadius = 302,
  RangeApply = 303,
  NetworkStatus = 400,
  Address = 401,
  Join = 402,
  Host = 403,
  Leave = 404,
  Feedback = 500,
  AssetsTab = 104,
  MaterialsTab = 105,
  MotionTab = 106,
  ParticlesTab = 107,
  ProjectTab = 108,
  PluginsTab = 109,
  AssetList = 600,
  ImportPath = 601,
  BrowseAsset = 602,
  ImportAsset = 603,
  LoadAsset = 604,
  RefreshAssets = 605,
  DeleteAsset = 606,
  DeleteAssetInstances = 607,
  MaterialPath = 700,
  BrowseMaterial = 701,
  ImportMaterial = 702,
  ColorR = 703,
  ColorG = 704,
  ColorB = 705,
  Metallic = 706,
  Roughness = 707,
  TexturePath = 708,
  BrowseTexture = 709,
  ApplyMaterial = 710,
  SaveMaterial = 711,
  MaterialOutput = 712,
  MotionStatus = 800,
  MotionPath = 801,
  BrowseMotion = 802,
  LoadMotion = 803,
  PlayMotion = 804,
  SeekTime = 805,
  SeekMotion = 806,
  BoneList = 807,
  RotateX = 808,
  RotateY = 809,
  RotateZ = 810,
  PutKey = 811,
  DeleteKey = 812,
  KeyList = 813,
  MotionDuration = 814,
  SaveMotion = 815,
  MotionOutput = 816,
  MotionTimeline = 817,
  ParticleStatus = 900,
  ParticleEnabled = 901,
  ParticleRate = 902,
  ParticleGravity = 903,
  ParticleBounce = 904,
  ParticleX = 905,
  ParticleY = 906,
  ParticleZ = 907,
  ApplyParticles = 908,
  ResetParticles = 909,
  ParticleSmoke = 910,
  ProjectTree = 1000,
  RefreshProject = 1001,
  ProjectRoot = 1003,
  PluginList = 1100,
  EnablePlugin = 1101,
  DisablePlugin = 1102,
  RefreshPlugins = 1103,
  PluginPath = 1104,
  BrowsePlugin = 1105,
  InstallPlugin = 1106,
  PluginStatus = 1107,
  AddPlugin = 1108,
  RemovePluginButton = 1109,
  PlacementTab = 110,
  ObjectList = 1200,
  SelectAll = 1201,
  ClearSelection = 1202,
  PositionX = 1203,
  PositionY = 1204,
  PositionZ = 1205,
  PlacementYaw = 1206,
  PlacementScale = 1207,
  ApplyPlacement = 1208,
  PlaceOnClick = 1209,
  SnapStep = 1210,
  PlaneHeight = 1211,
  RegionMinX = 1212,
  RegionMinY = 1213,
  RegionMinZ = 1214,
  RegionMaxX = 1215,
  RegionMaxY = 1216,
  RegionMaxZ = 1217,
  SelectRegion = 1218,
  RegionContained = 1219,
  PrefabPath = 1220,
  BrowsePrefab = 1221,
  SavePrefab = 1222,
  LoadPrefab = 1223,
  PlacementStatus = 1224,
  DeleteObjects = 1225,
  SaveProject = 1300,
  SaveProjectAs = 1301,
  OpenProject = 1302,
  RegisterProject = 1303,
  ProjectFile = 1304,
  NewProject = 1305,
  MenuExport = 2100,
  MenuExit = 2101,
  MenuScript = 2102,
  MenuAbout = 2103,
  MenuImport = 2104,
  MenuSettings = 2105,
  MenuCharacter = 2106,
  ExportTarget = 2000,
  ExportOutput = 2001,
  BrowseExport = 2002,
  ExportName = 2003,
  ExportArchive = 2004,
  ExportGame = 2005,
  CheckExport = 2006,
  ExportStatus = 2007,
  CharacterPath = 1800,
  GameplayAssembly = 1801,
  IdleClip = 1802,
  WalkClip = 1803,
  RunClip = 1804,
  ApplyGameplay = 1805,
  TogglePlay = 1806,
  BrowseCharacter = 1807,
  BrowseGameplay = 1808,
  AvgEnabled = 1810,
  AvgScript = 1811,
  BrowseAvg = 1812,
  NewAvg = 1813,
  EditAvg = 1814,
  PlayAvg = 1815,
  MenuTitleOn = 1820,
  MenuPauseOn = 1821,
  MenuScreenPick = 1822,
  MenuPreviewOn = 1823,
  MenuTitleText = 1824,
  MenuSubtitle = 1825,
  MenuBackground = 1826,
  BrowseMenuBackground = 1827,
  MenuDim = 1828,
  MenuLeft = 1829,
  MenuButtons = 1830,
  MenuButtonText = 1831,
  MenuButtonAction = 1832,
  MenuAddButton = 1833,
  MenuRemoveButton = 1834,
  MenuButtonUp = 1835,
  MenuButtonDown = 1836,
  MenuApply = 1837,
  MenuDefaults = 1838,
  StackEnabled = 1840,
  StackVoxel = 1841,
  StackMaxSize = 1842,
  StackShade = 1843,
  StackPitch = 1844,
  StackApply = 1845,
  StackExport = 1846,
  StackSide = 1847,
  BgmPath = 1850,
  BrowseBgm = 1851,
  BgmVolume = 1852,
  BgmLoop = 1853,
  AmbientPath = 1854,
  BrowseAmbient = 1855,
  AmbientVolume = 1856,
  JumpSound = 1857,
  BrowseJump = 1858,
  StepSound = 1859,
  BrowseStep = 1860,
  MenuSound = 1861,
  BrowseMenuSound = 1862,
  EffectsVolume = 1863,
  AudioApply = 1864,
  PreviewBgm = 1865,
  PreviewAmbient = 1866,
  StopAudioPreview = 1867,
  SpectrumTab = 111,
  SpectrumMode = 1400,
  SpectrumEnabled = 1401,
  SpectrumBlend = 1402,
  SpectrumExposure = 1403,
  SpectrumSaturation = 1404,
  SpectrumContrast = 1405,
  SpectrumLevels = 1406,
  SpectrumEdge = 1407,
  PaletteMix = 1408,
  PaletteDark = 1409,
  PaletteMid = 1410,
  PaletteLight = 1411,
  PickDark = 1412,
  PickMid = 1413,
  PickLight = 1414,
  ApplySpectrum = 1415,
  ResetSpectrum = 1416,
  PaletteWarm = 1417,
  PaletteCool = 1418,
  PaletteMono = 1419,
  SpectrumPreset = 1420,
  SpectrumBarFirst = 1700,
  SpectrumBarLast = 1706,
  PaletteBarFirst = 1710,
  PaletteBarLast = 1718,
  LightsTab = 112,
  MediumTab = 113,
  LightList = 1500,
  AddPointLight = 1501,
  AddSunLight = 1502,
  RemoveLight = 1503,
  LightEnabled = 1504,
  LightX = 1506,
  LightY = 1507,
  LightZ = 1508,
  LightDX = 1509,
  LightDY = 1510,
  LightDZ = 1511,
  LightR = 1512,
  LightG = 1513,
  LightB = 1514,
  LightIntensity = 1515,
  LightRange = 1516,
  AmbientLight = 1517,
  ApplyLight = 1518,
  MediumEnabled = 1600,
  MediumDensity = 1601,
  MediumIOR = 1602,
  MediumScattering = 1603,
  MediumG = 1604,
  MediumKernel = 1605,
  MediumCoupling = 1606,
  MediumRoughness = 1607,
  MediumAbsorbR = 1608,
  MediumAbsorbG = 1609,
  MediumAbsorbB = 1610,
  MediumSteps = 1611,
  ApplyMedium = 1612,
  MediumStatus = 1613,
  // Integrated workspace: direct children of the suite window.
  DeviceText = 2200,
  StatusText = 2201,
  HierarchyTitle = 2202,
  HierarchyList = 2203,
  LightTitle = 2204,
  DockLights = 2205,
  DockAssets = 2206,
  DockOutput = 2207,
  DockImport = 2208,
  DockDelete = 2209,
  DockFilter = 2210,
  DockAssetList = 2211,
  DockLog = 2212,
  ToggleDocks = 2213,
  UndoEdit = 2214,
  RedoEdit = 2215,
  AddObject = 2216,
  UseAsCharacter = 2217,
  DefaultCharacter = 2218,
  FpsText = 2219,
  DockPreview = 2230,
  DockPreviewText = 2231,
  AddPrimitiveFirst = 2220, // one command per editor::primitiveNames entry
  AddPrimitiveLast = 2225,
  NavGroupFirst = 2240,     // the four navigation group headers: click to fold / unfold
  NavGroupLast = 2243,
  // RollingAnime timeline dock
  DockTimeline = 2250,
  TimelineCanvas = 2251,
  TlFirst = 2252,
  TlPrevKey = 2253,
  TlPlay = 2254,
  TlNextKey = 2255,
  TlLast = 2256,
  TlFrame = 2257,
  TlKey = 2258,
  TlDeleteKey = 2259,
  TlEase = 2260,
  TlAutoKey = 2261,
  TlFps = 2262,
  TlLength = 2263,
  TlOnN = 2264,
  TlApply = 2265,
  TlToon = 2266,
  TlOutline = 2267,
  TlOutlineWidth = 2268,
  TlMorph = 2269,
  TlMorphWeight = 2270,
  TlMorphKey = 2271,
  TlExportVideo = 2272,
  TlExportSheet = 2273,
  TlCameraKey = 2274,
  TlFpsLabel = 2275,
  TlLengthLabel = 2276,
  TlWidthLabel = 2277,
  TlMorphLabel = 2278,
  CelCanvasId = 2279,   // 2D drawing desk (replaces the 3D view in 2D mode)
  TlLightKey = 2280,
  TlOnion = 2281,
  TlOnionSpacing = 2282,
  TlOnionLabel = 2283,
  TlExportWidth = 2284,
  TlExportHeight = 2285,
  TlExportLabel = 2286,
  TlMode2D = 2287,
  MenuLanguageFirst = 2290, // 中文, English, 日本語
  MenuLanguageLast = 2292,
  MenuCelImport = 2293,     // RollingAnime: import an image as a drawing of the current cel layer
  // RollingAnime look row (色指定, lines, 撮影) under the timeline settings.
  TlShadeColor = 2294,
  TlThresholdLabel = 2295,
  TlThreshold = 2296,
  TlHighlightLabel = 2297,
  TlHighlight = 2298,
  TlInkColor = 2299,
  TlTraceLabel = 2300,
  TlTrace = 2301,
  TlTaperLabel = 2302,
  TlTaper = 2303,
  TlInnerLabel = 2304,
  TlInner = 2305,
  TlLayers = 2306,
  TlCelsOver = 2307,
  TlGlowLabel = 2308,
  TlGlow = 2309,
  TlDiffusionLabel = 2310,
  TlDiffusion = 2311,
  TlParaLabel = 2312,
  TlPara = 2313,
  TlParaColor = 2314,
  TlAngleLabel = 2315,
  TlAngle = 2316,
  TlLookApply = 2317,
  TlPhotoKey = 2318,
  TlShadeSwatch = 2319,
  TlInkSwatch = 2320,
  TlParaSwatch = 2321,
  MenuSceneColor = 2322,      // 编辑 → 背景和地板 → 背景颜色…
  MenuSceneColorReset = 2323, // … → 恢复默认背景和地板
  MenuSceneImage = 2324,      // … → 背景图片…
  MenuFloorColor = 2325,      // … → 地板颜色…
  MenuFloorImage = 2326,      // … → 地板图片…
  TlMaterialApply = 2327,     // 色指定 → 所选物件（本材质自己的影色和线色）
  TlMaterialClear = 2328,
  BoneTimelineKey = 2329,    // 动作面板 → 把这根骨骼写进时间轴的 bone 轨道
  TlPresetLabel = 2330,      // 画风：低画质 / アニメ風 / 高画质 / 自定义
  TlPreset = 2331,
  TlCelsPhoto = 2332,       // 赛璐璐吃撮影: the cels go in before the 撮影 pass, not on top of it
  TlActorTracks = 2333      // 三渲二: one track per actor of the scene, keyed where it stands
};
// RME Studio registers .rmeproj; RollingAnime (anime = true) registers .raeproj.
void registerProjectFiles(bool anime = false);
} // namespace rme::gui
