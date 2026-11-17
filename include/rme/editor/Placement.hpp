#pragma once
#include "rme/editor/EditorProject.hpp"
#include "rme/math/Camera.hpp"
#include "rme/physics/Collision.hpp"
#include "rme/scene/SceneFile.hpp"
#include <iosfwd>
#include <optional>
#include <span>
namespace rme::editor {
struct Placement {
  Vec3 position{};
  float yaw = 0, scale = 1;
  void validate() const;
  Vec3 point(Vec3) const;
  Vec3 normal(Vec3) const;
};
struct Object {
  uint64_t id = 0;
  std::string source, name, kind = "model", motion;
  Placement placement;
  AABB localBounds;
  std::optional<Material> material;
  std::optional<SceneItem>
      import; // Optional original scene import recipe, local origin.
  // Sparks preset: rate, gravity, bounce, smoke. Position is the object
  // transform.
  std::array<float, 4> emitter{900, -9.81f, .45f, 1};
};
void validateObject(const Object &);
void writeObject(std::ostream &, const Object &);
Object readObject(std::istream &, unsigned version);
struct ScreenRect {
  float x0 = 0, y0 = 0, x1 = 1, y1 = 1;
};
Ray viewRay(const Camera &, float u, float v);
AABB worldBounds(const Object &);
class PlacementScene {
  std::vector<Object> objects_;
  std::vector<uint64_t> selected_;
  uint64_t next_ = 1, revision_ = 0;

public:
  uint64_t add(Object);
  void restore(std::vector<Object>, std::vector<uint64_t> selection = {});
  void remove(uint64_t);
  void replace(uint64_t, Object);
  const Object &object(uint64_t) const;
  const std::vector<Object> &objects() const { return objects_; }
  const std::vector<uint64_t> &selected() const { return selected_; }
  uint64_t revision() const { return revision_; }
  void select(std::span<const uint64_t>, bool additive = false);
  std::optional<uint64_t> pick(const Ray &) const;
  void selectRect(const Camera &, ScreenRect, bool additive = false);
  void selectRegion(AABB, bool fullyContained = false, bool additive = false);
  Vec3 pivot() const;
  Placement selectionPlacement() const;
  void moveSelection(Placement, float snap = 0);
  void placeSelection(Vec3, float snap = 0);
};
struct Prefab {
  std::vector<Object> members;
  void validate() const;
};
Prefab capturePrefab(const PlacementScene &);
Prefab readPrefab(const std::string &);
void savePrefab(const std::string &, const Prefab &);
std::vector<Object> instantiate(const Prefab &, Placement);
} // namespace rme::editor
