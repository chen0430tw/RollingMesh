#include "rme/anime/CelStore.hpp"
#include "rme/editor/EditorAssets.hpp"
#include "rme/stack/SpriteStack.hpp"
#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace rme::anime {
namespace {
std::filesystem::path fromUtf8(const std::string &s) {
  return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(s.data()), s.size()));
}
std::string utf8(const std::filesystem::path &p) {
  auto s = p.u8string();
  return {reinterpret_cast<const char *>(s.data()), s.size()};
}
// 色指定 record of a drawing: the two planes, run-length encoded, beside its PNG.
constexpr char recordMagic[6] = {'R', 'M', 'E', 'C', 'M', '1'};
void writePlane(std::ofstream &f, const std::vector<uint8_t> &plane) {
  for (size_t i = 0; i < plane.size();) {
    size_t run = 1;
    while (run < 65535 && i + run < plane.size() && plane[i + run] == plane[i])
      ++run;
    uint8_t head[3]{uint8_t(run & 0xff), uint8_t(run >> 8), plane[i]};
    f.write(reinterpret_cast<const char *>(head), 3);
    i += run;
  }
}
bool readPlane(std::ifstream &f, std::vector<uint8_t> &plane, size_t pixels) {
  plane.clear();
  plane.reserve(pixels);
  while (plane.size() < pixels) {
    uint8_t head[3]{};
    if (!f.read(reinterpret_cast<char *>(head), 3))
      return false;
    size_t run = size_t(head[0]) | (size_t(head[1]) << 8);
    if (!run || plane.size() + run > pixels)
      return false;
    plane.insert(plane.end(), run, head[2]);
  }
  return true;
}
std::string folderName(const std::string &layer) {
  std::string out;
  for (char c : layer)
    out += std::string("\\/:*?\"<>|").find(c) == std::string::npos ? c : '_';
  return out.empty() || out == "." || out == ".." ? std::string("_") : out;
}
} // namespace

void CelStore::open(const std::string &projectRoot) {
  root_ = projectRoot.empty() ? std::filesystem::path{} : fromUtf8(projectRoot) / L"Anime" / L"cels";
  cache_.clear();
  missing_.clear();
  ++revision_;
  dirty_.clear();
}
std::filesystem::path CelStore::file(const std::string &layer, int number) const {
  return root_ / fromUtf8(folderName(layer)) / (std::to_wstring(number) + L".png");
}
std::filesystem::path CelStore::record(const std::string &layer, int number) const {
  return root_ / fromUtf8(folderName(layer)) / (std::to_wstring(number) + L".rmecm");
}
const Image *CelStore::get(const std::string &layer, int number) {
  auto key = std::make_pair(layer, number);
  if (auto it = cache_.find(key); it != cache_.end())
    return &it->second;
  if (root_.empty() || number <= 0 || missing_.contains(key))
    return nullptr;
  std::error_code e;
  auto path = file(layer, number);
  if (!std::filesystem::is_regular_file(path, e)) {
    missing_.insert(key);
    return nullptr;
  }
  auto t = editor::loadTexture(utf8(path));
  Image img;
  img.width = t.width;
  img.height = t.height;
  img.rgba = std::move(t.rgba);
  // 色指定 record, when the drawing was painted with the palette.
  std::ifstream rec(record(layer, number), std::ios::binary);
  if (rec) {
    char magic[6]{};
    int32_t w = 0, h = 0;
    if (rec.read(magic, 6) && std::equal(std::begin(magic), std::end(magic), std::begin(recordMagic)) &&
        rec.read(reinterpret_cast<char *>(&w), 4) && rec.read(reinterpret_cast<char *>(&h), 4) && w == img.width &&
        h == img.height) {
      auto pixels = size_t(w) * size_t(h);
      if (!readPlane(rec, img.style, pixels) || !readPlane(rec, img.share, pixels))
        img.untrack(); // a damaged record is no record; the drawing itself is fine
    }
  }
  return &(cache_[key] = std::move(img));
}
Image &CelStore::edit(const std::string &layer, int number, int width, int height) {
  if (number <= 0)
    throw std::invalid_argument("drawing numbers start at 1");
  ++revision_;
  if (auto *found = get(layer, number))
    return const_cast<Image &>(*found);
  missing_.erase({layer, number});
  dirty_.insert({layer, number});
  return cache_[{layer, number}] = Image(width, height);
}
void CelStore::put(const std::string &layer, int number, Image img) {
  if (number <= 0)
    throw std::invalid_argument("drawing numbers start at 1");
  missing_.erase({layer, number});
  dirty_.insert({layer, number});
  cache_[{layer, number}] = std::move(img);
  ++revision_;
}
int CelStore::next(const std::string &layer) const {
  int top = 0;
  for (auto &[key, _] : cache_)
    if (key.first == layer)
      top = std::max(top, key.second);
  std::error_code e;
  auto dir = root_ / fromUtf8(folderName(layer));
  if (!root_.empty() && std::filesystem::is_directory(dir, e))
    for (auto &entry : std::filesystem::directory_iterator(dir, e))
      if (entry.path().extension() == L".png")
        try {
          top = std::max(top, std::stoi(entry.path().stem().wstring()));
        } catch (...) {
        }
  return top + 1;
}
size_t CelStore::save() {
  if (root_.empty())
    return 0;
  size_t n = 0;
  for (auto &key : dirty_) {
    auto it = cache_.find(key);
    if (it == cache_.end())
      continue;
    auto path = file(key.first, key.second);
    std::filesystem::create_directories(path.parent_path());
    TxdTexture t;
    t.width = it->second.width;
    t.height = it->second.height;
    t.rgba = it->second.rgba;
    stack::savePng(utf8(path), t);
    auto side = record(key.first, key.second);
    std::error_code e;
    if (it->second.tracked()) {
      std::ofstream rec(side, std::ios::binary | std::ios::trunc);
      int32_t w = it->second.width, h = it->second.height;
      rec.write(recordMagic, 6);
      rec.write(reinterpret_cast<const char *>(&w), 4);
      rec.write(reinterpret_cast<const char *>(&h), 4);
      writePlane(rec, it->second.style);
      writePlane(rec, it->second.share);
    } else
      std::filesystem::remove(side, e); // the drawing no longer carries a record
    ++n;
  }
  dirty_.clear();
  return n;
}
size_t CelStore::recolor(const std::vector<std::string> &layers, uint8_t style, Color from, Color to) {
  size_t changed = 0;
  for (auto &layer : layers) {
    int top = next(layer); // drawings are numbered 1..top-1, in memory or on disk
    for (int n = 1; n < top; ++n) {
      auto *img = get(layer, n);
      if (!img || !img->tracked())
        continue;
      auto &edited = const_cast<Image &>(*img);
      if (anime::recolor(edited, style, from, to)) {
        touched(layer, n);
        ++changed;
      }
    }
  }
  return changed;
}
Drawings CelStore::lookup() {
  return [this](const std::string &layer, int number) { return get(layer, number); };
}
} // namespace rme::anime
