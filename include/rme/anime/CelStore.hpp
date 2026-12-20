#pragma once
// Drawings of the 2D cel layers, kept as PNG files in <project>/Anime/cels/<layer>/<n>.png.
// Loaded on first use and written back by save(); shared by the drawing canvas and the
// exporter, both on the editor thread.
#include "rme/anime/Cel.hpp"
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rme::anime {
class CelStore {
  std::filesystem::path root_;
  std::map<std::pair<std::string, int>, Image> cache_;
  std::set<std::pair<std::string, int>> missing_, dirty_;
  uint64_t revision_ = 0;

public:
  // Project folder; forgets everything loaded from the previous one.
  void open(const std::string &projectRoot);
  bool opened() const { return !root_.empty(); }
  const Image *get(const std::string &layer, int number);
  // Drawing to paint on: created blank (width x height) when it does not exist yet.
  Image &edit(const std::string &layer, int number, int width, int height);
  void put(const std::string &layer, int number, Image);
  void touched(const std::string &layer, int number) {
    dirty_.insert({layer, number});
    ++revision_;
  }
  // Changes on every edit, import or project switch (what is drawn may have changed).
  uint64_t revision() const { return revision_; }
  // First unused drawing number of the layer (files and unsaved drawings).
  int next(const std::string &layer) const;
  bool dirty() const { return !dirty_.empty(); }
  size_t save(); // writes changed drawings, returns how many
  // 色指定: gives every drawing of these layers painted with `style` the new colour, loading
  // the ones not in memory yet. Returns how many drawings changed.
  size_t recolor(const std::vector<std::string> &layers, uint8_t style, Color from, Color to);
  std::filesystem::path file(const std::string &layer, int number) const;
  // Where the 色指定 record of that drawing lives, beside its PNG.
  std::filesystem::path record(const std::string &layer, int number) const;
  Drawings lookup();
};
} // namespace rme::anime
