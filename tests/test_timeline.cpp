#include "rme/anime/Timeline.hpp"
#include <algorithm>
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

  { // 赛璐璐吃撮影: saved on the layers line, and off in a file written before it existed.
    check(!t.celsInPhoto, "a cut starts with the cels laid on the finished frame");
    t.celsOver3d = t.celsInPhoto = true;
    auto text = timelineText(t);
    check(text.find("\nlayers 0 1 1\n") != std::string::npos, "the flag is the third number of layers");
    check(parseTimeline(text).celsInPhoto, "it round trips");
    auto older = text; // the same cut as the fifth version wrote it
    older.replace(older.find("rmetimeline 6"), 13, "rmetimeline 5");
    older.erase(older.find("layers 0 1") + 10, 2);
    check(!parseTimeline(older).celsInPhoto && parseTimeline(older).celsOver3d,
          "a version 5 file keeps 2D over 3D and leaves the cels out of 撮影");
    t.celsOver3d = t.celsInPhoto = false;
  }

  { // 画风预设: three ready-made looks, and 自定义 once one of them is changed by hand.
    check(std::string(stylePresetName(1)) == "アニメ風", "the middle preset is the TV look");
    check(stylePreset(1) == RenderStyle{}, "アニメ風 is what a new cut already looks like");
    auto limited = stylePreset(0), theatre = stylePreset(2);
    check(limited.inner == 0 && limited.taper == 0 && limited.trace == 0 && limited.glow == 0,
          "低画质 has no 色トレス, no taper, no inner lines and no 撮影");
    check(theatre.glow > 0 && theatre.diffusion > 0 && theatre.highlight > 0 && theatre.taper > limited.taper,
          "高画质 turns 撮影 on and shades more softly");
    bool known = true;
    for (size_t i = 0; i < stylePresetCount; ++i)
      known = known && matchStylePreset(stylePreset(i)) == i;
    check(known, "each preset is recognised from its own values");
    auto tweaked = theatre;
    tweaked.glow += .5f;
    check(!matchStylePreset(tweaked), "a look changed by hand is 自定义");
    auto rounded = theatre; // the look row shows three digits, so a round trip stays the preset
    rounded.threshold = .0200001f;
    check(matchStylePreset(rounded) == 2, "a rounded value is still the same preset");
    t.render = theatre;
    check(parseTimeline(timelineText(t)).render == theatre, "the look round trips whole");
    t.render = RenderStyle{};
  }

  { // 色指定表: saved with the cut, and an older file simply gets the standard one.
    check(t.palette.size() == defaultPalette().size() && !t.palette.empty(), "a cut starts with the 色指定表");
    t.palette[3].color = {1, 2, 3, 255};
    t.palette.push_back({"自己加的色", {9, 9, 9, 255}});
    auto back = parseTimeline(timelineText(t));
    check(back.palette == t.palette, "the 色指定表 round trips");
    check(timelineText(t).find("rmetimeline 6") == 0, "the format says 6");
    auto older = timelineText(t); // the same cut as RollingAnime wrote it before the 色指定表
    older.erase(older.find("palette "), older.find("tracks ") - older.find("palette "));
    older.replace(older.find("rmetimeline 6"), 13, "rmetimeline 4");
    older.erase(older.find("layers 0 0") + 10, 2); // the third number came with the sixth version
    auto plain = parseTimeline(older);
    check(plain.palette == defaultPalette(), "a version 4 file is read with the standard 色指定表");
    auto broken = t;
    broken.palette[0].name.clear();
    check(throws([&] { broken.validate(); }), "a 色指定 needs a name");
    t.palette = defaultPalette();
  }

  { // 律表 cell editing: a cel layer exposed 1, 2, 3 on frames 0, 1, 2.
    auto cel = t.ensure("cel:A", "A");
    t.put(cel, {0, Ease::Hold, {1}});
    t.put(cel, {1, Ease::Hold, {2}});
    t.put(cel, {2, Ease::Hold, {3}});
    auto on = [&](int f) {
      for (auto &k : t.tracks[cel].keys)
        if (k.frame == f)
          return int(std::lround(k.value[0]));
      return -1; // nothing starts here: the drawing before it is held
    };
    check(t.shift(cel, 1, 1) == 2, "inserting a cell moves the two after it");
    check(on(0) == 1 && on(1) == -1 && on(2) == 2 && on(3) == 3, "the new cell is empty, so 1 is held over it");
    check(t.shift(cel, 1, -1) == 2 && on(1) == 2 && on(2) == 3, "closing the gap pulls them back");
    check(t.shift(cel, 1, -1) == 1 && t.tracks[cel].keys.size() == 2 && on(1) == 3,
          "deleting a cell drops the drawing that was on it");
    check(t.shift(cel, 0, 0) == 0, "no shift, nothing moves");
    check(throws([&] { t.shift(cel, t.frames, 1); }), "a cell outside the timeline is refused");
    t.put(cel, {t.frames - 1, Ease::Hold, {9}});
    check(t.shift(cel, t.frames - 1, 1) == 0 && on(t.frames - 1) == -1, "a cell pushed past the end is dropped");
    t.tracks.erase(t.tracks.begin() + std::ptrdiff_t(cel));
  }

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

  // タメ / ツメ: Tame lingers (below linear at mid-tween), Tsume runs ahead (above it).
  check(ease(Ease::Tame, .5f) < .2f && ease(Ease::Tsume, .5f) > .8f, "tame / tsume curves");
  check(easeFromName("tame") == Ease::Tame && std::string(easeName(Ease::Tsume)) == "tsume", "tame / tsume names");

  // Per-track exposure: the camera on 1s, the box on 3s.
  {
    Timeline k;
    k.frames = 30;
    auto box = k.ensure("object:1", "box");
    k.put(box, {0, Ease::Linear, {0, 0, 0, 0, 1}});
    k.put(box, {29, Ease::Linear, {29, 0, 0, 0, 1}});
    k.tracks[box].onN = 3;
    check(near((*k.sample(k.tracks[box], 4))[0], 3), "track on 3s holds frame 3 at frame 4");
    check(k.mixedExposure() && k.held(4) && !k.held(3), "held frames follow the track exposure");
    auto cam2 = k.ensure("camera", "cam");
    k.put(cam2, {0, Ease::Linear, {0, 0, 0, 0, 0, 5, 1}});
    k.put(cam2, {29, Ease::Linear, {0, 0, 0, 1, 0, 5, 1}});
    check(!k.held(4), "a track on 1s makes every frame new");
    // Bake to held keys: every 3 frames, keeping the turning point of a there-and-back move.
    k.put(box, {10, Ease::Linear, {10, 0, 0, 0, 1}});
    k.put(box, {29, Ease::Linear, {0, 0, 0, 0, 1}});
    auto n = k.bake(box, 4);
    auto &baked = k.tracks[box].keys;
    check(n == baked.size() && baked.front().ease == Ease::Hold && k.tracks[box].onN == 0, "bake gives held keys");
    check(std::any_of(baked.begin(), baked.end(), [](auto &key) { return key.frame == 10; }), "bake keeps the extreme");
    check(near((*k.sample(k.tracks[box], 13))[0], (*k.sample(k.tracks[box], 12))[0]), "baked motion holds between keys");
    // 撮影 track drives the look; layers and 色指定 round trip in version 3.
    auto photo = k.ensure("photo", "撮影");
    k.put(photo, {0, Ease::Linear, {0, 0, 0}});
    k.put(photo, {10, Ease::Linear, {2, .5f, 1}});
    auto look = k.style(5);
    check(near(look.glow, 1) && near(look.diffusion, .25f) && near(look.para, .5f), "photo track animates the look");
    k.render.shadow = {.5f, .4f, .9f};
    k.render.highlight = .7f;
    k.render.ink = {.3f, 0, 0};
    k.render.trace = .6f;
    k.render.paraAngle = 45;
    k.exportLayers = k.celsOver3d = true;
    k.tracks[cam2].onN = 2;
    auto again = parseTimeline(timelineText(k));
    check(near(again.render.shadow[2], .9f) && near(again.render.highlight, .7f) && near(again.render.ink[0], .3f) &&
              near(again.render.trace, .6f) && near(again.render.paraAngle, 45),
          "look round trip");
    check(again.exportLayers && again.celsOver3d && again.tracks[1].onN == 2, "layers and track exposure round trip");
    // Version 2 files (no look lines, no track exposure) still read.
    auto old = parseTimeline("rmetimeline 2\nfps 24 frames 10 on 2\nrender 1 1 1.5\nonion 0 2 2 3\nexport 0 0\n"
                             "paper 1920 1080 0\ntracks 1\n\"cam\" \"camera\" 0 0 1\n 0 linear 0 0 0 0 0 5 1\n");
    check(old.tracks.size() == 1 && old.tracks[0].onN == 0 && !old.exportLayers && near(old.render.threshold, .05f),
          "version 2 still reads");
    // Version 3 files (no layer opacity or blend mode) read as plain, fully opaque layers.
    auto v3 = parseTimeline("rmetimeline 3\nfps 24 frames 10 on 1\nrender 1 1 1.5\nonion 0 2 2 3\nexport 0 0\n"
                            "paper 1920 1080 1\nshade .6 .5 .7 .05 0\nink 0 0 0 .25 .5 1\n"
                            "photo 0 0 0 1 .7 .5 0\nlayers 0 0\ntracks 1\n\"A\" \"cel:A\" 0 0 2 1\n 0 hold 3\n");
    check(v3.tracks.size() == 1 && v3.tracks[0].onN == 2 && near(v3.tracks[0].opacity, 1) &&
              v3.tracks[0].blend == Blend::Normal,
          "version 3 still reads");
    check(!blendFromName("glow") && blendFromName("screen") == Blend::Screen &&
              std::string(blendName(Blend::Multiply)) == "multiply",
          "blend mode names");
    // Per-bone tracks: three angles, and the number has to be a plain index.
    check(valueWidth("bone:0") == 3 && valueWidth("bone:12") == 3 && valueWidth("bone:") == 0 &&
              valueWidth("bone:x") == 0 && valueWidth("light:2") == 7 && valueWidth("light:") == 0,
          "bone and light track widths");
    check(boneTarget(7) == "bone:7" && boneIndex("bone:7") == 7 && !boneIndex("bone:-1") && !boneIndex("bonefoo") &&
              !boneIndex("bone:123456") && lightIndex("light:3") == 3,
          "bone target names");
    auto bone = k.ensure("bone:4", "骨骼 右腕");
    k.put(bone, {0, Ease::Linear, {0, 0, 0}});
    k.put(bone, {12, Ease::EaseInOut, {30, -15, 5}});
    k.validate();
    auto posed = parseTimeline(timelineText(k));
    auto *row = &posed.tracks[size_t(posed.find("bone:4"))];
    check(row->name == "骨骼 右腕" && row->keys.size() == 2, "bone track round trips");
    // 三渲二 actors: where the figure stands (x, z), which way it faces, and where it is in
    // which clip — five values, so a cut renders the same pose every time.
    check(valueWidth("actor:0") == 5 && valueWidth("actor:12") == 5 && valueWidth("actor:") == 0 &&
              valueWidth("actor:x") == 0 && valueWidth("actorfoo") == 0,
          "actor track width");
    check(actorTarget(2) == "actor:2" && actorIndex("actor:2") == 2 && !actorIndex("actor:-1") &&
              !actorIndex("actor:12345") && !actorIndex("bone:2"),
          "actor target names");
    auto cast = k.ensure("actor:1", "四五");
    k.put(cast, {0, Ease::Linear, {-1.5f, .5f, 180, 0, 0}});
    k.put(cast, {23, Ease::Linear, {1.5f, .5f, 90, 0, 1.03f}});
    k.validate();
    auto staged = parseTimeline(timelineText(k));
    auto *walker = &staged.tracks[size_t(staged.find("actor:1"))];
    check(walker->name == "四五" && walker->keys.size() == 2 && walker->keys[1].value.size() == 5 &&
              std::fabs(walker->keys[1].value[4] - 1.03f) < 1e-5f,
          "actor track round trips");
    auto midway = staged.sample(*walker, 11.5);
    check(midway && std::fabs((*midway)[0] - 0) < 1e-4f && std::fabs((*midway)[4] - .515f) < 1e-3f,
          "an actor tweens across the cut");
    auto mid = posed.sample(*row, 6);
    check(mid && mid->size() == 3 && near((*mid)[0], 15) && near((*mid)[1], -7.5f) && near((*mid)[2], 2.5f),
          "bone rotation eases between its keys");
    k.tracks[bone].keys[1].value = {30, -15};
    check(throws([&] { k.validate(); }), "bone key with two angles rejected");
    k.tracks[bone].keys[1].value = {30, -15, 5};
    k.tracks[cam2].opacity = 2;
    check(throws([&] { k.validate(); }), "layer opacity out of range rejected");
    k.tracks[cam2].opacity = 1;
    k.render.glow = 9;
    check(throws([&] { k.validate(); }), "glow out of range rejected");
  }

  t.frames = 0;
  check(throws([&] { t.validate(); }), "empty timeline rejected");
  std::filesystem::remove_all(dir);
  if (failures)
    return 1;
  std::cout << "timeline tests passed\n";
}
