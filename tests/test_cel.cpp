#include "rme/anime/Cel.hpp"
#include <cmath>
#include <iostream>
#include <map>
#include <stdexcept>

using namespace rme::anime;
namespace {
int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
  }
}
template <class F> bool throws(F &&f) {
  try {
    f();
  } catch (const std::exception &) {
    return true;
  }
  return false;
}
// Closed square outline with a 3 px gap in its top edge.
Image square(bool gap) {
  Image img(64, 64);
  Brush ink;
  ink.size = 2;
  ink.pressureSize = false;
  auto line = [&](float x0, float y0, float x1, float y1) { stroke(img, {{x0, y0}, {x1, y1}}, ink); };
  line(10, 10, gap ? 30 : 54, 10);
  if (gap)
    line(33, 10, 54, 10);
  line(54, 10, 54, 54);
  line(54, 54, 10, 54);
  line(10, 54, 10, 10);
  return img;
}
} // namespace

int main() {
  // Strokes: antialiased, opaque in the middle, tapered by pressure.
  Image paper(100, 40);
  Brush pen;
  pen.size = 6;
  stroke(paper, {{10, 20.3f, 1}, {90, 20.3f, 1}}, pen);
  check(paper.at(50, 20)[3] == 255 && paper.at(50, 20)[0] == 20, "line is opaque ink");
  check(paper.at(50, 30)[3] == 0, "nothing far from the line");
  bool soft = false;
  for (int y = 14; y < 26; ++y)
    soft |= paper.at(50, y)[3] > 0 && paper.at(50, y)[3] < 255;
  check(soft, "antialiased edge");
  Image taper(100, 40);
  stroke(taper, {{10, 20, .1f}, {90, 20, 1}}, pen);
  int thin = 0, thick = 0;
  for (int y = 0; y < 40; ++y) {
    thin += taper.at(15, y)[3] > 128;
    thick += taper.at(85, y)[3] > 128;
  }
  check(thin < thick, "pressure tapers the line (入り)");
  Brush eraser = pen;
  eraser.erase = true;
  stroke(paper, {{50, 10}, {50, 30}}, eraser);
  check(paper.at(50, 20)[3] == 0, "eraser clears");

  auto wobbly = std::vector<StrokePoint>{{0, 0}, {10, 3}, {20, -3}, {30, 3}, {40, -3}, {50, 0}};
  auto calm = stabilize(wobbly, .8f);
  float raw = 0, smooth = 0;
  for (size_t i = 1; i + 1 < wobbly.size(); ++i)
    raw += std::fabs(wobbly[i].y);
  for (size_t i = 1; i + 1 < calm.size(); ++i)
    smooth += std::fabs(calm[i].y);
  check(smooth < raw * .6f && calm.back().x == 50, "stabilizer calms the line and keeps its end");

  // Paint bucket inside a closed outline stays inside; lines stay on top.
  Image closed = square(false);
  Color skin{250, 214, 190, 255};
  auto n = fill(closed, 30, 30, skin);
  check(n > 1500 && n < 2200, "fills the inside only");
  check(closed.at(5, 5)[3] == 0, "outside untouched");
  check(closed.at(10, 30)[0] < 120, "line still dark on top");
  check(closed.at(12, 30)[0] > 200 && closed.at(12, 30)[3] == 255, "paint reaches the line (no halo)");
  // The bucket on a line recolours that line (色トレス), not the paint around it.
  Color red{200, 40, 40, 255};
  check(fill(closed, 10, 30, red) > 100 && closed.at(10, 30)[0] == 200 && closed.at(30, 30)[0] == 250,
        "bucket on a line recolours the line only");
  // Repaint the area in a shadow colour.
  Color shadow{214, 160, 150, 255};
  check(fill(closed, 30, 30, shadow) > 1500 && closed.at(30, 30)[0] == 214, "repaint a flat area");

  // A 3 px gap: closed with gap 2 (chessboard distance covers it), leaks with gap 0.
  Image open = square(true);
  FillOptions tight;
  tight.gap = 2;
  auto inside = fill(open, 30, 30, skin, tight);
  check(open.at(5, 5)[3] == 0 && inside < 2300, "gap closing keeps paint inside");
  Image leak = square(true);
  FillOptions none;
  none.gap = 0;
  fill(leak, 30, 30, skin, none);
  check(leak.at(5, 5)[3] == 255, "without gap closing the paint leaks out");

  // An iris ring around a small closed pupil: painting the ring leaves the pupil alone.
  {
    Image eye(80, 80);
    Brush thin;
    thin.size = 2;
    thin.pressureSize = false;
    std::vector<StrokePoint> outer, inner;
    for (int i = 0; i <= 48; ++i) {
      float a = i * 6.2831853f / 48;
      outer.push_back({40 + 30 * std::cos(a), 40 + 30 * std::sin(a)});
      inner.push_back({40 + 8 * std::cos(a), 40 + 10 * std::sin(a)});
    }
    stroke(eye, outer, thin);
    stroke(eye, inner, thin);
    check(fill(eye, 40, 18, Color{70, 130, 196, 255}) > 1500, "iris ring painted");
    check(eye.at(40, 40)[3] == 0 && eye.at(37, 40)[3] == 0, "paint does not cross the pupil line");
    check(fill(eye, 40, 40, Color{20, 24, 40, 255}) > 100, "pupil painted on its own");
  }

  // A one-pixel diagonal staircase line still holds the paint (no diagonal slip).
  {
    Image stairs(40, 40);
    for (int i = 0; i < 40; ++i)
      std::copy_n(Color{30, 30, 36, 255}.data(), 4, stairs.at(i, 39 - i));
    FillOptions o;
    o.gap = 2;
    fill(stairs, 5, 5, Color{255, 0, 0, 255}, o);
    check(stairs.at(30, 30)[3] == 0, "paint stays on its side of a diagonal hairline");
  }

  // Exposure sheet and camera work.
  Timeline t;
  t.frames = 24;
  t.paperWidth = 64;
  t.paperHeight = 64;
  auto a = t.ensure("cel:A", "A");
  auto bg = t.ensure("cel:BG", "BG");
  t.put(a, {0, Ease::Linear, {1}});
  t.put(a, {6, Ease::Linear, {2}});
  t.put(a, {12, Ease::Linear, {0}});
  t.put(bg, {0, Ease::Hold, {1}});
  check(exposedDrawing(t, "A", 3) == 1 && exposedDrawing(t, "A", 6) == 2 && exposedDrawing(t, "A", 13) == 0,
        "cels are held, never tweened");
  check(neighbourDrawing(t, "A", 7, -1) == 1 && neighbourDrawing(t, "A", 2, 1) == 2, "light table neighbours");
  std::map<std::pair<std::string, int>, Image> store;
  store[{"A", 1}] = Image(64, 64);
  fill(store[{"A", 1}], 1, 1, Color{255, 0, 0, 255});        // A1: all red
  store[{"A", 2}] = Image(64, 64);                            // A2: empty
  store[{"BG", 1}] = Image(64, 64, Color{0, 0, 255, 255});    // BG: blue
  Drawings look = [&](const std::string &l, int k) -> const Image * {
    auto it = store.find({l, k});
    return it == store.end() ? nullptr : &it->second;
  };
  auto f1 = compose(t, 0, look, 32, 32);
  check(f1.at(16, 16)[0] == 255 && f1.at(16, 16)[2] == 0, "top layer over background");
  auto f7 = compose(t, 7, look, 32, 32);
  check(f7.at(16, 16)[2] == 255 && f7.at(16, 16)[0] == 0, "empty drawing shows the background");
  // Camera: zoom 2 on the right half of a half-red paper.
  store[{"A", 1}] = Image(64, 64);
  for (int y = 0; y < 64; ++y)
    for (int x = 32; x < 64; ++x)
      std::copy_n(Color{255, 0, 0, 255}.data(), 4, store[{"A", 1}].at(x, y));
  auto cam = t.ensure("camera2d", "镜头");
  t.put(cam, {0, Ease::Linear, {16, 0, 2, 0}});
  auto zoomed = compose(t, 0, look, 32, 32);
  check(zoomed.at(2, 16)[0] == 255 && zoomed.at(30, 16)[0] == 255, "camera pans and zooms into the red half");
  t.tracks[cam].keys[0].value = {0, 0, 1, 180};
  auto turned = compose(t, 0, look, 32, 32);
  check(turned.at(4, 16)[0] == 255 && turned.at(28, 16)[2] == 255, "camera rotation 180 swaps sides");
  // Layer opacity and the 撮影 blend modes: A (red) over BG (blue).
  t.tracks[cam].keys.clear();
  t.tracks[a].opacity = .5f;
  auto half = compose(t, 0, look, 32, 32);
  check(half.at(16, 16)[0] == 128 && half.at(16, 16)[2] == 128, "half opacity mixes the layers");
  t.tracks[a].opacity = 1;
  t.tracks[a].blend = Blend::Add;
  auto added = compose(t, 0, look, 32, 32);
  check(added.at(16, 16)[0] == 255 && added.at(16, 16)[2] == 255, "add brightens (透過光)");
  t.tracks[a].blend = Blend::Multiply;
  auto multiplied = compose(t, 0, look, 32, 32);
  check(multiplied.at(16, 16)[0] == 0 && multiplied.at(16, 16)[2] == 0, "multiply darkens red over blue to black");
  t.tracks[a].blend = Blend::Screen;
  auto screened = compose(t, 0, look, 32, 32);
  check(screened.at(16, 16)[0] == 255 && screened.at(16, 16)[2] == 255, "screen lightens");
  // The blend only acts where the backdrop is: the lowest layer keeps its own colour over
  // bare paper instead of being multiplied down to black.
  t.tracks[a].blend = Blend::Normal;
  t.tracks[bg].blend = Blend::Multiply;
  auto bottom = compose(t, 0, look, 32, 32, Color{0, 0, 0, 0});
  check(bottom.at(4, 16)[2] == 255, "the lowest layer is not darkened by bare paper");
  t.tracks[bg].blend = Blend::Normal;
  // 動画台: layer A alone slides right while BG stays where it is (multiplane).
  {
    check(pegbar(t, "A", 0).zoom == 1 && pegbar(t, "A", 0).x == 0, "a layer without a 動画台 sits still");
    auto peg = t.ensure("pegbar:A", "A 動画台");
    check(valueWidth("pegbar:A") == 4 && isPegbar("pegbar:A") && pegbarLayer("pegbar:A") == "A", "動画台 target");
    t.put(peg, {0, Ease::Linear, {0, 0, 1, 0}});
    t.put(peg, {4, Ease::Linear, {-32, 0, 1, 0}}); // drawing A1 is exposed up to frame 6
    check(std::lround(pegbar(t, "A", 2).x) == -16, "the 動画台 tweens like any other track");
    auto still = compose(t, 0, look, 32, 32);
    auto slid = compose(t, 4, look, 32, 32);
    check(still.at(8, 16)[2] == 255 && still.at(24, 16)[0] == 255, "at frame 1 the red half is still on the right");
    check(slid.at(4, 16)[0] == 255, "the layer slid left, so its red half is now over the left of the paper");
    check(slid.at(28, 16)[2] == 255, "and the background shows where the layer no longer reaches");
    auto bgOnly = Image(64, 64, Color{0, 0, 255, 255});
    check(store[{"BG", 1}].rgba == bgOnly.rgba, "the background drawing itself is untouched");
    t.tracks[peg].keys.clear();
    t.put(peg, {0, Ease::Linear, {0, 0, .5f, 0}});
    auto small = compose(t, 0, look, 32, 32);
    check(small.at(20, 16)[0] == 255, "動画台 zoom shrinks the layer around the middle of the paper");
    check(small.at(25, 16)[2] == 255, "so what the layer no longer covers shows the background");
    t.tracks.erase(t.tracks.begin() + peg);
  }
  t.tracks[a].opacity = .4f;
  auto roundTrip = parseTimeline(timelineText(t));
  check(std::abs(roundTrip.tracks[a].opacity - .4f) < 1e-6f && roundTrip.tracks[bg].blend == Blend::Normal,
        "opacity and blend survive the timeline file");
  t.tracks[a].opacity = 1;
  // The drawing desk composes the paper itself, without the 2D camera: A1 covers the right
  // half of the paper, so the left half stays background even at zoom 2.
  t.put(cam, {0, Ease::Linear, {16, 0, 2, 0}});
  auto desk = compose(t, 0, look, 64, 64, Color{255, 255, 255, 255}, false);
  check(desk.at(56, 32)[0] == 255 && desk.at(8, 32)[2] == 255, "no camera: the whole paper");
  std::string skip = "A";
  auto without = compose(t, 0, look, 64, 64, Color{255, 255, 255, 255}, false, &skip);
  check(without.at(56, 32)[2] == 255 && without.at(56, 32)[0] == 0, "a skipped layer is left out");
  t.tracks[cam].keys.clear();

  auto ghost = tinted(store[{"A", 1}], Color{60, 120, 255, 255}, .3f);
  check(ghost.at(40, 10)[2] == 255 && ghost.at(40, 10)[3] == 76 && ghost.at(10, 10)[3] == 0, "onion tint");

  // Selection, transform (選択範囲の変形) and auto in-between (自動中割).
  {
    Image sheet(64, 64);
    for (int y = 10; y < 20; ++y)
      for (int x = 10; x < 20; ++x)
        std::copy_n(Color{255, 0, 0, 255}.data(), 4, sheet.at(x, y));
    auto box = rectSelection(sheet, -5, 10, 20, 10);
    check(box.x == 0 && box.width == 15 && box.height == 10, "rectangle selection is clipped to the paper");
    auto piece = cutSelection(sheet, rectSelection(sheet, 10, 10, 10, 10), false);
    check(piece.width == 10 && piece.at(5, 5)[0] == 255 && sheet.at(15, 15)[3] == 255, "a copy leaves the drawing");
    check(transformSelection(sheet, rectSelection(sheet, 10, 10, 10, 10), {20, 0, 1, 0}), "transform applied");
    check(sheet.at(35, 15)[0] == 255 && sheet.at(15, 15)[3] == 0, "the block moved and left paper behind");
    // Turning a quarter turn keeps the block, now around the same centre.
    Image tall(64, 64);
    for (int y = 8; y < 12; ++y)
      for (int x = 4; x < 28; ++x)
        std::copy_n(Color{0, 0, 0, 255}.data(), 4, tall.at(x, y));
    transformSelection(tall, rectSelection(tall, 4, 8, 24, 4), {0, 0, 1, 90});
    check(tall.at(16, 16)[3] > 200 && tall.at(16, 4)[3] > 200 && tall.at(4, 10)[3] == 0, "90 degrees stands it up");
    // Lasso: a triangle over the left half.
    auto lasso = lassoSelection(sheet, {{0, 0}, {32, 0}, {0, 32}});
    check(lasso.at(4, 4) == 255 && lasso.at(30, 30) == 0, "lasso fills its polygon");
    // Wand: the inside of a closed square outline, lines included as its edge.
    auto outline = square(false);
    auto wand = wandSelection(outline, 32, 32);
    check(wand.at(32, 32) == 255 && wand.at(2, 2) == 0, "wand takes the area it is clicked in");
  }
  {
    auto disc = [](int cx, Color c) {
      Image img(64, 64);
      for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x)
          if (std::hypot(x + .5 - cx, y + .5 - 32) <= 8)
            std::copy_n(c.data(), 4, img.at(x, y));
      return img;
    };
    auto left = disc(16, Color{255, 0, 0, 255}), right = disc(48, Color{0, 0, 255, 255});
    auto mid = inbetween(left, right, .5f);
    check(mid.at(32, 32)[3] > 200, "the in-between drawing sits between the two");
    check(mid.at(16, 32)[3] < 60 && mid.at(48, 32)[3] < 60, "it left both originals");
    check(mid.at(32, 32)[0] > 100 && mid.at(32, 32)[2] > 100, "it takes the colour of both");
    auto atStart = inbetween(left, right, 0);
    check(atStart.at(16, 32)[3] > 200 && atStart.at(48, 32)[3] < 60, "t = 0 is the first drawing");
    check(throws([&] { inbetween(left, Image(32, 32), .5f); }), "sizes must match");
  }

  // Timesheet shows drawing numbers and blank cels.
  auto sheet = timesheetCsv(t);
  check(sheet.find("\n1,0+0,1,1,") != std::string::npos, "sheet shows drawing 1");
  check(sheet.find("\n2,0+1,|,|,") != std::string::npos, "held drawing marked |");
  check(sheet.find("\n13,0+12,×,|,") != std::string::npos, "blank cel ×");
  auto back = parseTimeline(timelineText(t));
  check(back.tracks.size() == 3 && back.paperWidth == 64 && exposedDrawing(back, "A", 6) == 2, "2D round trip");

  {
    // クリンナップ of a scan: grey paper with a soft pencil line across it.
    Image scan(16, 8, {245, 243, 240, 255});
    for (int x = 0; x < 16; ++x) {
      std::fill_n(scan.at(x, 4), 3, uint8_t(40));
      std::fill_n(scan.at(x, 3), 3, uint8_t(190));
    }
    auto clean = cleanup(scan);
    check(pick(clean, 2, 0)[3] == 0 && pick(clean, 2, 6)[3] == 0, "the paper of a scan goes away");
    auto line = pick(clean, 2, 4);
    check(line[3] == 255 && line[0] == 20 && line[2] == 28, "a dark line becomes solid ink");
    auto soft = pick(clean, 2, 3);
    check(soft[3] > 0 && soft[3] < 255, "the grey ramp becomes an antialiased edge");
    CleanupOptions keep;
    keep.keepColor = true;
    Image blue(4, 4, {255, 255, 255, 255});
    std::fill_n(blue.at(1, 1), 3, uint8_t(0));
    blue.at(1, 1)[2] = 220; // a blue pencil 下書き
    auto kept = cleanup(blue, keep);
    check(pick(kept, 1, 1)[2] > pick(kept, 1, 1)[0], "keepColor leaves the pencil its own colour");
    check(throws([&] { cleanup(scan, {0, 200, 100}); }), "paper lighter than the line is refused");

    // 色指定表: the palette and the picture are apart, so a colour can change afterwards.
    {
      Image art(16, 16);
      Brush pen;
      pen.size = 3;
      pen.color = {30, 30, 36, 255};
      pen.style = 1; // 主线 黑
      stroke(art, {{2, 8, 1}, {13, 8, 1}}, pen);
      FillOptions paint;
      paint.style = 4; // 肤 普通
      Color skin{255, 228, 212, 255}, blue{120, 150, 255, 255};
      check(fill(art, 8, 2, skin, paint) > 0, "paint above the line");
      check(art.tracked(), "painting with a style records it");
      check(pick(art, 8, 2) == skin, "the flat area is the style's colour");
      int edgeY = -1; // where the paint meets the soft edge of the line
      for (int y = 3; y < 8 && edgeY < 0; ++y) {
        auto p = pick(art, 8, y);
        if (p != skin && p[3] == 255 && p[0] != pen.color[0])
          edgeY = y;
      }
      check(edgeY > 0, "the paint runs under the antialiased edge of the line");
      auto edge = pick(art, 8, edgeY);
      check(recolor(art, 4, skin, blue) > 0, "the paint style is repainted");
      check(pick(art, 8, 2) == blue, "the flat area took the new colour whole");
      int step = int(pick(art, 8, edgeY)[0]) - int(edge[0]);
      check(step < 0 && step > int(blue[0]) - int(skin[0]),
            "the soft edge moved part of the way, so the line still shades it");
      check(pick(art, 8, 8)[0] == 30, "the line itself keeps the line colour");
      check(recolor(art, 7, skin, blue) == 0, "a style nothing was painted with changes nothing");
      Image plain(8, 8);
      check(recolor(plain, 1, skin, blue) == 0 && !plain.tracked(), "a drawing with no record is left alone");
      art.untrack();
      check(!art.tracked() && recolor(art, 4, blue, skin) == 0, "a transformed drawing loses its record");
    }

    // 塗り残しチェック: a box with paper in it, and paper outside that does not count.
    Image sheet(12, 12);
    Color ink{0, 0, 0, 255};
    for (int i = 3; i <= 8; ++i) {
      std::copy_n(ink.data(), 4, sheet.at(i, 3));
      std::copy_n(ink.data(), 4, sheet.at(i, 8));
      std::copy_n(ink.data(), 4, sheet.at(3, i));
      std::copy_n(ink.data(), 4, sheet.at(8, i));
    }
    auto holes = unpainted(sheet);
    check(pick(holes, 5, 5)[3] > 0, "paper inside the lines is marked");
    check(pick(holes, 0, 0)[3] == 0 && pick(holes, 11, 6)[3] == 0, "paper around the drawing is not");
    fill(sheet, 5, 5, {200, 150, 120, 255});
    check(pick(unpainted(sheet), 5, 5)[3] == 0, "once painted, nothing is left to mark");
  }
  if (failures)
    return 1;
  std::cout << "cel tests passed\n";
}
