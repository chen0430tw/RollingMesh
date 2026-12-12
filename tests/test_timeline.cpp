#include "rme/anime/Timeline.hpp"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace rme::anime;
namespace {
int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
  }
}
bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
template <class F> bool throws(F f) {
  try {
    f();
  } catch (const std::exception &) {
    return true;
  }
  return false;
}
} // namespace

int main() {
  Timeline t;
  t.fps = 24;
  t.frames = 48;
  auto box = t.ensure(objectTarget(7), "箱子");
  check(t.ensure(objectTarget(7), "other") == box, "ensure reuses a track");
  check(objectId(t.tracks[box].target) == 7u, "object id parses");
  check(!objectId("object:x"), "bad object id rejected");
  t.put(box, {0, Ease::Linear, {0, 0, 0, 0, 1}});
  t.put(box, {24, Ease::Linear, {10, 0, 0, 90, 2}});
  auto mid = t.sample(t.tracks[box], 12);
  check(mid && near((*mid)[0], 5) && near((*mid)[3], 45) && near((*mid)[4], 1.5f), "linear tween halfway");
  check(near((*t.sample(t.tracks[box], -5))[0], 0), "before the first key holds it");
  check(near((*t.sample(t.tracks[box], 40))[0], 10), "after the last key holds it");

  t.setEase(box, 0, Ease::EaseIn);
  check(near((*t.sample(t.tracks[box], 12))[0], 2.5f), "ease in is slow at the start");
  t.setEase(box, 0, Ease::Hold);
  check(near((*t.sample(t.tracks[box], 23))[0], 0), "hold keeps the value until the next key");

  // Shooting on 2s / 3s: frames inside a pair show the even one.
  t.setEase(box, 0, Ease::Linear);
  t.onN = 2;
  check(t.exposed(13) == 12 && t.exposed(12) == 12, "on 2s exposes even frames");
  check(near((*t.sample(t.tracks[box], 13))[0], 5), "on 2s samples the exposed frame");
  t.onN = 3;
  check(t.exposed(5) == 3, "on 3s");
  t.onN = 1;

  // Replacing, moving and erasing keys.
  t.put(box, {24, Ease::Linear, {20, 0, 0, 0, 1}});
  check(t.tracks[box].keys.size() == 2 && near(t.tracks[box].keys[1].value[0], 20), "same frame replaces");
  check(t.move(box, 24, 30) && t.tracks[box].keys[1].frame == 30, "move key");
  check(!t.move(box, 5, 6), "moving a missing key does nothing");
  check(throws([&] { t.move(box, 30, 48); }), "cannot move past the end");
  check(throws([&] { t.put(box, {1, Ease::Linear, {1, 2}}); }), "wrong value width rejected");
  check(throws([&] { t.ensure("sun:1", ""); }), "unknown target rejected");

  auto cam = t.ensure("camera", "镜头");
  t.put(cam, {0, Ease::EaseInOut, {0, 1, 0, .5f, .4f, 10, 1}});
  t.put(cam, {47, Ease::Linear, {0, 1, 0, 1.5f, .4f, 6, 1}});
  auto smile = t.ensure("morph:笑い", "笑い");
  t.put(smile, {10, Ease::Linear, {0}});
  t.put(smile, {20, Ease::Linear, {1}});
  check(near((*t.sample(t.tracks[smile], 15))[0], .5f), "morph tween");
  auto keys = t.keyFrames();
  check(keys.size() == 5 && keys.front() == 0 && keys.back() == 47, "key frames union");
  check(t.erase(smile, 10) && !t.erase(smile, 10), "erase key once");

  // Round trip through the file, with Chinese names and a non-default style.
  t.onN = 2;
  t.render.toon = false;
  t.render.outlineWidth = 2.5f;
  t.tracks[cam].locked = true;
  auto dir = std::filesystem::temp_directory_path() / "rme_timeline_test";
  std::filesystem::remove_all(dir);
  auto file = (dir / "动画" / "timeline.rmetl").u8string();
  std::string path(file.begin(), file.end());
  saveTimeline(path, t);
  auto back = readTimeline(path);
  check(back.fps == 24 && back.frames == 48 && back.onN == 2, "header round trip");
  check(!back.render.toon && back.render.outline && near(back.render.outlineWidth, 2.5f), "style round trip");
  check(back.tracks.size() == 3 && back.tracks[0].name == "箱子" && back.tracks[1].locked, "tracks round trip");
  check(back.tracks[0].keys.size() == 2 && near(back.tracks[0].keys[1].value[0], 20), "keys round trip");
  check(back.tracks[2].target == "morph:笑い", "morph name round trip");

  auto sheet = timesheetCsv(back);
  check(sheet.find("帧,秒+帧,箱子,镜头,笑い") != std::string::npos, "timesheet heading");
  check(sheet.find("\n1,0+0,1,1,\n") != std::string::npos, "first row shows drawings 1");
  check(sheet.find("\n2,0+1,|,|,\n") != std::string::npos, "tween frames marked");

  t.frames = 0;
  check(throws([&] { t.validate(); }), "empty timeline rejected");
  std::filesystem::remove_all(dir);
  if (failures)
    return 1;
  std::cout << "timeline tests passed\n";
}
