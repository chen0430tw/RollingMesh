#pragma once
#include "rme/editor/ProjectDocument.hpp"
#include <iomanip>
#include <limits>
#include <sstream>
namespace rme::editor {
// Undo granularity: an edit restores only the sections it changed, so camera,
// clock and unrelated settings keep their current values.
enum class Section {
  Objects,
  Motion,
  Spectrum,
  Lighting,
  Medium,
  Particles,
  Gameplay,
  Anime,
  Count
};
using Sections = std::array<std::string, size_t(Section::Count)>;
inline Sections sections(const ProjectDocument &d) {
  std::array<std::ostringstream, size_t(Section::Count)> out;
  for (auto &s : out)
    s << std::setprecision(std::numeric_limits<double>::max_digits10);
  auto at = [&](Section s) -> std::ostream & { return out[size_t(s)]; };
  for (auto &o : d.objects) {
    at(Section::Objects) << o.id << ' ';
    writeObject(at(Section::Objects), o);
  }
  auto &motion = at(Section::Motion);
  motion << std::quoted(d.activeMotion) << std::quoted(d.activePose)
         << d.clip.duration;
  for (auto &k : d.clip.keys)
    motion << ' ' << k.time << ' ' << k.bone << ' ' << k.euler[0] << ' '
           << k.euler[1] << ' ' << k.euler[2];
  at(Section::Spectrum) << d.spectrum.enabled;
  for (float v : d.spectrum.constants())
    at(Section::Spectrum) << ' ' << v;
  auto &light = at(Section::Lighting);
  auto &s = d.scenery;
  light << d.lighting.ambient << ' ' << s.background[0] << ' ' << s.background[1] << ' ' << s.background[2] << ' '
        << std::quoted(s.backgroundImage) << ' ' << s.floorColored << ' ' << s.floorColor[0] << ' ' << s.floorColor[1]
        << ' ' << s.floorColor[2] << ' ' << std::quoted(s.floorImage);
  for (auto &l : d.lighting.lights)
    light << '|' << l.enabled << ' ' << l.directional << ' ' << l.position.x
          << ' ' << l.position.y << ' ' << l.position.z << ' ' << l.direction.x
          << ' ' << l.direction.y << ' ' << l.direction.z << ' ' << l.color[0]
          << ' ' << l.color[1] << ' ' << l.color[2] << ' ' << l.intensity << ' '
          << l.range;
  auto &m = d.medium;
  at(Section::Medium) << m.enabled << ' ' << m.target << ' ' << m.density << ' '
                      << m.ior << ' ' << m.scattering << ' ' << m.anisotropy
                      << ' ' << m.kernel << ' ' << m.coupling << ' '
                      << m.roughness << ' ' << m.absorption[0] << ' '
                      << m.absorption[1] << ' ' << m.absorption[2] << ' '
                      << m.steps;
  auto &p = at(Section::Particles);
  for (float v : d.particlePhysics)
    p << v << ' ';
  p << d.particleCapacity << ' ' << d.particleSeed << ' ' << d.particleRate
    << ' ' << d.particleOrigin.x << ' ' << d.particleOrigin.y << ' '
    << d.particleOrigin.z << ' ' << d.particleSmoke << ' '
    << d.particleMeshCollision;
  at(Section::Gameplay) << std::quoted(d.character)
                        << std::quoted(d.gameplayAssembly)
                        << d.locomotionClips[0] << ' ' << d.locomotionClips[1]
                        << ' ' << d.locomotionClips[2] << std::quoted(d.avgScript)
                        << d.avgEnabled << std::quoted(d.menuDesign) << ' '
                        << d.stack.enabled << ' ' << d.stack.voxel << ' ' << d.stack.maxSize
                        << ' ' << d.stack.shade << ' ' << d.stack.pitchDegrees << ' ' << d.stack.sideScroll
                        << std::quoted(d.audio.bgm) << d.audio.bgmVolume << ' ' << d.audio.bgmLoop << std::quoted(d.audio.ambient)
                        << d.audio.ambientVolume << std::quoted(d.audio.jump) << std::quoted(d.audio.footstep)
                        << std::quoted(d.audio.menu) << d.audio.effectsVolume;
  at(Section::Anime) << d.animeTimeline;
  Sections result;
  for (size_t i = 0; i < out.size(); ++i)
    result[i] = out[i].str();
  return result;
}
inline void copySection(Section s, const ProjectDocument &from,
                        ProjectDocument &to) {
  switch (s) {
  case Section::Objects:
    to.objects = from.objects;
    to.selection = from.selection;
    break;
  case Section::Motion:
    to.activeMotion = from.activeMotion;
    to.activePose = from.activePose;
    to.clip = from.clip;
    break;
  case Section::Spectrum: to.spectrum = from.spectrum; break;
  case Section::Lighting:
    to.lighting = from.lighting;
    to.scenery = from.scenery;
    break;
  case Section::Medium: to.medium = from.medium; break;
  case Section::Particles:
    to.particlePhysics = from.particlePhysics;
    to.particleCapacity = from.particleCapacity;
    to.particleSeed = from.particleSeed;
    to.particleRate = from.particleRate;
    to.particleOrigin = from.particleOrigin;
    to.particleSmoke = from.particleSmoke;
    to.particleMeshCollision = from.particleMeshCollision;
    break;
  case Section::Gameplay:
    to.character = from.character;
    to.gameplayAssembly = from.gameplayAssembly;
    to.locomotionClips = from.locomotionClips;
    to.avgScript = from.avgScript;
    to.avgEnabled = from.avgEnabled;
    to.menuDesign = from.menuDesign;
    to.stack = from.stack;
    to.audio = from.audio;
    break;
  case Section::Anime: to.animeTimeline = from.animeTimeline; break;
  case Section::Count: break;
  }
}
struct Edit {
  std::string label;
  ProjectDocument before, after;
  std::vector<std::string> removedAssets; // catalog sources, never files
  uint64_t merge = 0;                     // nonzero edits with one key coalesce
};
class EditHistory {
  std::vector<Edit> edits_;
  size_t cursor_ = 0;
  uint64_t serial_ = 0;

public:
  static constexpr size_t limit = 100;
  void clear() {
    edits_.clear();
    cursor_ = 0;
  }
  // Returns false when nothing undoable changed; redo is kept in that case.
  bool push(Edit e) {
    if (e.removedAssets.empty() && sections(e.before) == sections(e.after))
      return false;
    edits_.resize(cursor_);
    if (e.merge && !edits_.empty() && edits_.back().merge == e.merge) {
      edits_.back().after = std::move(e.after);
      if (sections(edits_.back().before) == sections(edits_.back().after)) {
        edits_.pop_back();
        --cursor_;
      }
      return true;
    }
    edits_.push_back(std::move(e));
    ++serial_;
    if (edits_.size() > limit)
      edits_.erase(edits_.begin());
    cursor_ = edits_.size();
    return true;
  }
  // Counts new undo steps (merged edits extend the last one): lets a second history, such as
  // the 2D drawing desk's strokes, interleave with this one in the order things were done.
  uint64_t serial() const { return serial_; }
  const Edit *undo() const { return cursor_ ? &edits_[cursor_ - 1] : nullptr; }
  const Edit *redo() const {
    return cursor_ < edits_.size() ? &edits_[cursor_] : nullptr;
  }
  // Call only after the corresponding state was applied successfully.
  void undone() {
    if (cursor_)
      --cursor_;
  }
  void redone() {
    if (cursor_ < edits_.size())
      ++cursor_;
  }
};
} // namespace rme::editor
