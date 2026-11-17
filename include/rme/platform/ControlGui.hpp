#pragma once
#include "rme/editor/EditorProject.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rme::gui {
struct Options {
  bool enabled = false, report = false;
  std::string project;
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
  InstallPlugin
};
struct Action {
  ActionType type;
  double value = 0, second = 0;
  std::string text;
  std::vector<double> values;
  std::string extra;
};
struct Content {
  std::string root;
  std::vector<editor::Asset> assets;
  std::vector<editor::File> files;
  std::vector<editor::Plugin> plugins;
  std::vector<std::string> bones;
  std::vector<editor::Key> keys;
};
struct Status {
  std::string backend, device, network = "离线", address = "127.0.0.1:7777";
  std::string model, pluginState;
  double motionTime = 0, motionDuration = 3;
  bool motionPlaying = true, particles = false;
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
  std::vector<Action> takeActions();
  void feedback(const std::string &, bool error = false);
  void toggle();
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
  PluginStatus = 1107
};
} // namespace rme::gui
