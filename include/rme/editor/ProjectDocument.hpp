#pragma once
#include "rme/editor/Placement.hpp"
#include "rme/platform/OrbitCamera.hpp"
#include "rme/render/ParticleField.hpp"
#include "rme/render/RenderingSpectrum.hpp"
#include "rme/runtime/AssetStream.hpp"
namespace rme::editor {
struct ProjectDocument {
  std::string root, scene, activeMotion, activePose;
  // Optional playable-character settings. Version 1..3 projects use defaults.
  std::string character, gameplayAssembly;
  std::array<int,3> locomotionClips{0,1,2};
  // AVG story (version 5): script and whether Play runs it.
  std::string avgScript;
  bool avgEnabled = false;
  // Title and Esc menus as RME_UI text with absolute paths; empty for none.
  std::string menuDesign;
  stream::Options streaming;
  std::vector<Object> objects;
  std::vector<uint64_t> selection;
  preview::CameraState camera;
  Clip clip;
  rs::State spectrum;
  rs::Lighting lighting;
  rs::Medium medium;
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
