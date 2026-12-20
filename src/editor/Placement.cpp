#include "rme/editor/Placement.hpp"
#include "rme/io/AtomicFile.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
namespace rme::editor {
namespace {
void require(bool ok, const char *s) {
  if (!ok)
    throw std::invalid_argument(s);
}
bool finite(Vec3 v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
void bounds(AABB b) {
  require(finite(b.mn) && finite(b.mx) && b.mn.x <= b.mx.x &&
              b.mn.y <= b.mx.y && b.mn.z <= b.mx.z,
          "无效的选取范围");
}
void valid(const Object &o) {
  o.placement.validate();
  bounds(o.localBounds);
  require(o.kind == "model" || o.kind == "mmd" || o.kind == "particles",
          "不支持的套装对象");
  if (o.kind != "particles")
    require(!o.source.empty(), "对象缺少资源路径");
  if (o.material)
    o.material->validate();
  for (auto x : o.emitter)
    require(std::isfinite(x), "无效粒子预设");
  require(o.emitter[0] >= 0 && o.emitter[0] <= 20000 &&
              std::floor(o.emitter[0]) == o.emitter[0] &&
              o.emitter[1] >= -100 && o.emitter[1] <= 100 &&
              o.emitter[2] >= 0 && o.emitter[2] <= 1 &&
              (o.emitter[3] == 0 || o.emitter[3] == 1),
          "粒子预设参数超出范围");
}
float snapped(float v, float step) {
  return step > 0 ? std::round(v / step) * step : v;
}
} // namespace
void Placement::validate() const {
  require(finite(position) && std::abs(position.x) <= 100000 &&
              std::abs(position.y) <= 100000 && std::abs(position.z) <= 100000,
          "摆放坐标须在 ±100000 内");
  require(std::isfinite(yaw) && std::abs(yaw) <= 36000, "无效朝向");
  require(std::isfinite(scale) && scale >= .001f && scale <= 1000,
          "缩放须为 0.001..1000");
}
Vec3 Placement::normal(Vec3 p) const {
  float r = yaw * 3.14159265f / 180, c = std::cos(r), s = std::sin(r);
  return {c * p.x + s * p.z, p.y, -s * p.x + c * p.z};
}
Vec3 Placement::point(Vec3 p) const { return normal(p * scale) + position; }
AABB worldBounds(const Object &o) {
  AABB out{{INFINITY, INFINITY, INFINITY}, {-INFINITY, -INFINITY, -INFINITY}};
  for (int i = 0; i < 8; ++i) {
    auto p =
        o.placement.point({(i & 1) ? o.localBounds.mx.x : o.localBounds.mn.x,
                           (i & 2) ? o.localBounds.mx.y : o.localBounds.mn.y,
                           (i & 4) ? o.localBounds.mx.z : o.localBounds.mn.z});
    out.mn = {std::min(out.mn.x, p.x), std::min(out.mn.y, p.y),
              std::min(out.mn.z, p.z)};
    out.mx = {std::max(out.mx.x, p.x), std::max(out.mx.y, p.y),
              std::max(out.mx.z, p.z)};
  }
  return out;
}
Ray viewRay(const Camera &c, float u, float v) {
  require(std::isfinite(u) && std::isfinite(v), "无效视口坐标");
  auto f = normalize(c.target() - c.eye()), right = normalize(cross(f, c.up())),
       up = cross(right, f);
  if (c.orthoHeight() > 0) {
    // Parallel rays: start far behind the eye so everything in view is ahead.
    float half = c.orthoHeight() * .5f;
    auto origin = c.eye() + right * ((u * 2 - 1) * half * c.aspect()) + up * ((1 - v * 2) * half);
    return {origin - f * 1000.f, f};
  }
  float t = std::tan(c.fovY() * .5f);
  return {c.eye(), normalize(f + right * ((u * 2 - 1) * t * c.aspect()) +
                             up * ((1 - v * 2) * t))};
}
uint64_t PlacementScene::add(Object o) {
  valid(o);
  o.id = next_++;
  objects_.push_back(std::move(o));
  ++revision_;
  return objects_.back().id;
}
const Object &PlacementScene::object(uint64_t id) const {
  auto i = std::find_if(objects_.begin(), objects_.end(),
                        [&](auto &o) { return o.id == id; });
  if (i == objects_.end())
    throw std::out_of_range("对象不存在");
  return *i;
}
void PlacementScene::replace(uint64_t id, Object o) {
  valid(o);
  object(id);
  o.id = id;
  *std::find_if(objects_.begin(), objects_.end(),
                [&](auto &a) { return a.id == id; }) = std::move(o);
  ++revision_;
}
void PlacementScene::remove(uint64_t id) {
  object(id);
  std::erase_if(objects_, [&](auto &o) { return o.id == id; });
  std::erase(selected_, id);
  ++revision_;
}
void PlacementScene::select(std::span<const uint64_t> ids, bool additive) {
  auto out = additive ? selected_ : std::vector<uint64_t>{};
  for (auto id : ids) {
    object(id);
    if (std::find(out.begin(), out.end(), id) == out.end())
      out.push_back(id);
  }
  if (out != selected_) {
    selected_ = std::move(out);
    ++revision_;
  }
}
std::optional<uint64_t> PlacementScene::pick(const Ray &r) const {
  float best = INFINITY;
  std::optional<uint64_t> id;
  for (auto &o : objects_) {
    float t = 0;
    if (rayVsAABB(r, worldBounds(o), t) && t < best) {
      id = o.id;
      best = t;
    }
  }
  return id;
}
void PlacementScene::selectRect(const Camera &c, ScreenRect rect,
                                bool additive) {
  float x0 = std::min(rect.x0, rect.x1), x1 = std::max(rect.x0, rect.x1),
        y0 = std::min(rect.y0, rect.y1), y1 = std::max(rect.y0, rect.y1);
  require(std::isfinite(x0) && std::isfinite(x1) && std::isfinite(y0) &&
              std::isfinite(y1),
          "无效选框");
  std::vector<uint64_t> ids;
  auto forward = normalize(c.target() - c.eye());
  for (auto &o : objects_) {
    auto b = worldBounds(o);
    float l = INFINITY, r = -INFINITY, t = INFINITY, d = -INFINITY;
    for (int i = 0; i < 8; ++i) {
      Vec3 p{(i & 1) ? b.mx.x : b.mn.x, (i & 2) ? b.mx.y : b.mn.y,
             (i & 4) ? b.mx.z : b.mn.z};
      if (dot(p - c.eye(), forward) <= c.zNear())
        continue;
      auto s = c.project(p, 10000, 10000);
      if (s.z < 0 || s.z > 1)
        continue;
      l = std::min(l, s.x / 10000);
      r = std::max(r, s.x / 10000);
      t = std::min(t, s.y / 10000);
      d = std::max(d, s.y / 10000);
    }
    if (l <= x1 && r >= x0 && t <= y1 && d >= y0)
      ids.push_back(o.id);
  }
  select(ids, additive);
}
void PlacementScene::selectRegion(AABB b, bool contained, bool additive) {
  bounds(b);
  std::vector<uint64_t> ids;
  for (auto &o : objects_) {
    auto a = worldBounds(o);
    bool hit =
        contained ? (a.mn.x >= b.mn.x && a.mn.y >= b.mn.y && a.mn.z >= b.mn.z &&
                     a.mx.x <= b.mx.x && a.mx.y <= b.mx.y && a.mx.z <= b.mx.z)
                  : (a.mn.x <= b.mx.x && a.mn.y <= b.mx.y && a.mn.z <= b.mx.z &&
                     a.mx.x >= b.mn.x && a.mx.y >= b.mn.y && a.mx.z >= b.mn.z);
    if (hit)
      ids.push_back(o.id);
  }
  select(ids, additive);
}
Vec3 PlacementScene::pivot() const {
  require(!selected_.empty(), "请先选择对象");
  Vec3 p{};
  float y = INFINITY;
  for (auto id : selected_) {
    auto v = object(id).placement.position;
    p = p + v;
    y = std::min(y, v.y);
  }
  p = p * (1.f / float(selected_.size()));
  p.y = y;
  return p;
}
Placement PlacementScene::selectionPlacement() const {
  auto p = object(selected_.empty() ? 0 : selected_.front()).placement;
  p.position = pivot();
  return p;
}
void PlacementScene::moveSelection(Placement target, float snap) {
  target.validate();
  require(std::isfinite(snap) && snap >= 0 && snap <= 10000, "无效吸附间隔");
  auto from = selectionPlacement();
  target.position = {snapped(target.position.x, snap),
                     snapped(target.position.y, snap),
                     snapped(target.position.z, snap)};
  Placement delta{{}, target.yaw - from.yaw, target.scale / from.scale};
  std::vector<Object> copy;
  for (auto id : selected_) {
    auto o = object(id);
    o.placement.position =
        delta.point(o.placement.position - from.position) + target.position;
    o.placement.yaw += delta.yaw;
    o.placement.scale *= delta.scale;
    valid(o);
    copy.push_back(std::move(o));
  }
  for (auto &o : copy)
    replace(o.id, std::move(o));
}
void PlacementScene::placeSelection(Vec3 position, float snap) {
  auto t = selectionPlacement();
  t.position = position;
  moveSelection(t, snap);
}
void Prefab::validate() const {
  require(!members.empty() && members.size() <= 256,
          "套装须包含 1..256 个对象");
  unsigned mmd = 0, particles = 0;
  for (auto &o : members) {
    valid(o);
    mmd += o.kind == "mmd";
    particles += o.kind == "particles";
  }
  require(mmd <= 1 && particles <= 1,
          "当前套装最多一个动态 MMD 和一个粒子发射器");
}
Prefab capturePrefab(const PlacementScene &s) {
  Prefab p;
  auto center = s.pivot();
  for (auto id : s.selected()) {
    auto o = s.object(id);
    o.id = 0;
    o.placement.position = o.placement.position - center;
    p.members.push_back(std::move(o));
  }
  p.validate();
  return p;
}
std::vector<Object> instantiate(const Prefab &p, Placement at) {
  p.validate();
  at.validate();
  auto out = p.members;
  for (auto &o : out) {
    o.id = 0;
    o.placement.position = at.point(o.placement.position);
    o.placement.yaw += at.yaw;
    o.placement.scale *= at.scale;
    valid(o);
  }
  return out;
}
void validateObject(const Object &o) {
  valid(o);
  if (o.import) {
    auto &i = *o.import;
    require(i.type != SceneItemType::Box && !i.asset.empty() &&
                std::isfinite(i.fit) && i.fit > 0 && i.fit <= 10000 &&
                std::isfinite(i.yawDegrees) && std::isfinite(i.metallic) &&
                i.metallic >= 0 && i.metallic <= 1 &&
                std::isfinite(i.roughness) && i.roughness >= 0 &&
                i.roughness <= 1,
            "无效场景导入设置");
    for (float v : {i.color.r, i.color.g, i.color.b, i.color.a})
      require(std::isfinite(v) && v >= 0 && v <= 1, "无效场景颜色");
  }
}
void PlacementScene::restore(std::vector<Object> objects,
                             std::vector<uint64_t> selection) {
  uint64_t next = 1;
  std::set<uint64_t> ids;
  for (auto &o : objects) {
    validateObject(o);
    require(o.id > 0 && o.id < 1000000000 && ids.insert(o.id).second,
            "无效或重复的对象编号");
    next = std::max(next, o.id + 1);
  }
  std::set<uint64_t> selectedIds;
  for (auto id : selection)
    require(ids.contains(id) && selectedIds.insert(id).second,
            "选择引用无效或重复");
  objects_ = std::move(objects);
  selected_ = std::move(selection);
  next_ = next;
  ++revision_;
}
void writeObject(std::ostream &f, const Object &o) {
  validateObject(o);
  auto &t = o.placement;
  f << std::quoted(o.kind) << ' ' << std::quoted(o.name) << ' '
    << std::quoted(o.source) << ' ' << std::quoted(o.motion) << '\n'
    << t.position.x << ' ' << t.position.y << ' ' << t.position.z << ' '
    << t.yaw << ' ' << t.scale << '\n'
    << o.localBounds.mn.x << ' ' << o.localBounds.mn.y << ' '
    << o.localBounds.mn.z << ' ' << o.localBounds.mx.x << ' '
    << o.localBounds.mx.y << ' ' << o.localBounds.mx.z << '\n'
    // 0 no material, 1 a plain one, 2 one that also carries its own RollingAnime 色指定.
    // Projects that set no 色指定 still write 1, so older builds keep reading them.
    << (o.material ? (o.material->anime() ? 2 : 1) : 0);
  if (o.material) {
    auto &m = *o.material;
    for (float v : m.color)
      f << ' ' << v;
    f << ' ' << m.metallic << ' ' << m.roughness << ' '
      << std::quoted(m.texture);
    if (m.anime()) {
      f << ' ' << m.toon << ' ' << m.shadow[0] << ' ' << m.shadow[1] << ' '
        << m.shadow[2] << ' ' << m.threshold << ' ' << m.highlight << ' '
        << m.inked << ' ' << m.ink[0] << ' ' << m.ink[1] << ' ' << m.ink[2];
    }
  }
  f << '\n';
  for (float v : o.emitter)
    f << v << ' ';
  f << '\n' << bool(o.import);
  if (o.import) {
    auto &i = *o.import;
    f << ' ' << unsigned(i.type) << ' ' << std::quoted(i.asset) << ' '
      << std::quoted(i.texture) << ' ' << i.fit << ' ' << i.yawDegrees << ' '
      << i.metallic << ' ' << i.roughness << ' ' << i.color.r << ' '
      << i.color.g << ' ' << i.color.b << ' ' << i.color.a;
  }
  f << '\n';
}
Object readObject(std::istream &f, unsigned version) {
  Object o;
  auto &t = o.placement;
  int material = 0;
  require(bool(f >> std::quoted(o.kind) >> std::quoted(o.name) >>
               std::quoted(o.source) >> std::quoted(o.motion) >> t.position.x >>
               t.position.y >> t.position.z >> t.yaw >> t.scale >>
               o.localBounds.mn.x >> o.localBounds.mn.y >> o.localBounds.mn.z >>
               o.localBounds.mx.x >> o.localBounds.mx.y >> o.localBounds.mx.z >>
               material),
          "对象记录损坏");
  require(material >= 0 && material <= 2, "对象材质记录无法识别");
  if (material) {
    Material m;
    require(bool(f >> m.color[0] >> m.color[1] >> m.color[2] >> m.color[3] >>
                 m.metallic >> m.roughness >> std::quoted(m.texture)),
            "对象材质损坏");
    if (material == 2)
      require(bool(f >> m.toon >> m.shadow[0] >> m.shadow[1] >> m.shadow[2] >>
                   m.threshold >> m.highlight >> m.inked >> m.ink[0] >>
                   m.ink[1] >> m.ink[2]),
              "对象色指定损坏");
    o.material = m;
  }
  require(
      bool(f >> o.emitter[0] >> o.emitter[1] >> o.emitter[2] >> o.emitter[3]),
      "对象粒子参数损坏");
  if (version >= 2) {
    bool recipe = false;
    require(bool(f >> recipe), "对象缺少导入信息");
    if (recipe) {
      SceneItem i;
      unsigned type = 0;
      require(bool(f >> type >> std::quoted(i.asset) >>
                   std::quoted(i.texture) >> i.fit >> i.yawDegrees >>
                   i.metallic >> i.roughness >> i.color.r >> i.color.g >>
                   i.color.b >> i.color.a) &&
                  type >= unsigned(SceneItemType::Model) &&
                  type <= unsigned(SceneItemType::Gimi),
              "导入设置损坏");
      i.type = SceneItemType(type);
      o.import = i;
    }
  }
  validateObject(o);
  return o;
}
void savePrefab(const std::string &path, const Prefab &p) {
  p.validate();
  std::ostringstream f;
  f << std::setprecision(9) << "RME_PREFAB 2\n" << p.members.size() << '\n';
  for (auto &o : p.members)
    writeObject(f, o);
  if (!writeTextAtomically(path, f.str()))
    throw std::runtime_error("套装保存失败");
}
Prefab readPrefab(const std::string &path) {
  std::ifstream f(fromUtf8(path));
  require(bool(f), "套装文件无法读取");
  std::string magic;
  unsigned version = 0, count = 0;
  require(bool(f >> magic >> version >> count) && magic == "RME_PREFAB" &&
              (version == 1 || version == 2) && count > 0 && count <= 256,
          "无效套装文件");
  Prefab p;
  for (unsigned i = 0; i < count; ++i)
    p.members.push_back(readObject(f, version));
  f >> std::ws;
  require(f.eof(), "套装包含多余数据");
  p.validate();
  return p;
}
} // namespace rme::editor
