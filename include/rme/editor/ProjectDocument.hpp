#pragma once
#include "rme/editor/Placement.hpp"
#include "rme/stack/SpriteStack.hpp"
#include "rme/platform/OrbitCamera.hpp"
#include "rme/render/ParticleField.hpp"
#include "rme/render/RenderingSpectrum.hpp"
#include "rme/runtime/AssetStream.hpp"
namespace rme::editor {
// Music and sound effects of a playable project (version 6). Paths are absolute in
// memory and relative to the project file on disk; empty means none.
struct ProjectAudio {
  std::string bgm, ambient;               // looping background music and ambience
  std::string jump, footstep, menu;       // one-shot effects: jump, each step, menu / choice clicks
  float bgmVolume = .8f, ambientVolume = .6f, effectsVolume = 1;
  bool bgmLoop = true;
  void validate() const;                  // volumes 0..1
  bool operator==(const ProjectAudio &) const = default;
};
// Colour behind the scene as it shows on screen (sRGB 0..1, after tone mapping): the clear
// colour of the 3D view, also in play and exported games. The default is the engine's blue.
inline constexpr std::array<float, 3> defaultBackground{0.467f, 0.556f, 0.652f};
// What surrounds the scene (version 7): the background behind it and the floor (the boxes
// whose top sits on the scene's floor height). Image paths are absolute in memory and
// relative to the project file on disk; empty means none.
struct Scenery {
  std::array<float, 3> background = defaultBackground; // on-screen colour behind the scene
  std::string backgroundImage;                         // fills the view behind the scene instead
  bool floorColored = false;                           // floor takes floorColor, not the scene file's colour
  std::array<float, 3> floorColor{.5f, .53f, .58f};    // as picked on screen (sRGB 0..1)
  std::string floorImage;                              // stretched over the floor instead of its colour
  bool operator==(const Scenery &) const = default;
  void validate() const;                               // colours 0..1
};
struct ProjectDocument {
  std::string root, scene, activeMotion, activePose;
  // RollingAnime timeline text (anime::timelineText) for undo; kept in Anime/timeline.rmetl, not in the project file.
  std::string animeTimeline;
  // Optional playable-character settings. Version 1..3 projects use defaults.
  std::string character, gameplayAssembly;
  std::array<int,3> locomotionClips{0,1,2};
  // AVG story (version 5): script and whether Play runs it.
  std::string avgScript;
  bool avgEnabled = false;
  // Title and Esc menus as RME_UI text with absolute paths; empty for none.
  std::string menuDesign;
  // 2.5D sprite-stack mode (version 6).
  stack::Options stack;
  ProjectAudio audio;
  stream::Options streaming;
  std::vector<Object> objects;
  std::vector<uint64_t> selection;
  preview::CameraState camera;
  Clip clip;
  rs::State spectrum;
  rs::Lighting lighting;
  rs::Medium medium;
  Scenery scenery; // version 7
  double motionTime = 0, worldTime = 0, timeScale = 1;
  bool motionPlaying = true, placementMode = false, sceneModelsIncluded = true;
  float plane = 0, snap = 0;
  std::array<float, 6> particlePhysics{
      0,    -9.81f, .35f,
      .45f, .18f,   1}; // floor, gravity, drag, bounce, friction, burst
  uint32_t particleCapacity = 8192, particleSeed = 12345, particleRate = 900;
  Vec3 particleOrigin{2, .05f, 2.5f};
  bool particleSmoke = true, particleMeshCollision = true;
  void validate() const;
};
void saveProject(const std::string &, const ProjectDocument &);
ProjectDocument readProject(const std::string &);
bool projectFilename(const std::string &);
} // namespace rme::editor
