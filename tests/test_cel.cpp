#include "rme/anime/Cel.hpp"
#include <cmath>
#include <iostream>
#include <map>

using namespace rme::anime;
namespace {
int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
  }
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
  auto ghost = tinted(store[{"A", 1}], Color{60, 120, 255, 255}, .3f);
  check(ghost.at(40, 10)[2] == 255 && ghost.at(40, 10)[3] == 76 && ghost.at(10, 10)[3] == 0, "onion tint");

  // Timesheet shows drawing numbers and blank cels.
  auto sheet = timesheetCsv(t);
  check(sheet.find("\n1,0+0,1,1,") != std::string::npos, "sheet shows drawing 1");
  check(sheet.find("\n2,0+1,|,|,") != std::string::npos, "held drawing marked |");
  check(sheet.find("\n13,0+12,×,|,") != std::string::npos, "blank cel ×");
  auto back = parseTimeline(timelineText(t));
  check(back.tracks.size() == 3 && back.paperWidth == 64 && exposedDrawing(back, "A", 6) == 2, "2D round trip");
  if (failures)
    return 1;
  std::cout << "cel tests passed\n";
}
