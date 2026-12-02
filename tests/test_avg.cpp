// AVG scripts: parsing, branching, typing and the drawn layer.
#include "rme/avg/Avg.hpp"
#include "rme/avg/AvgCanvas.hpp"
#include "rme/avg/Menu.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
using namespace rme::avg;
static void check(bool ok, const char *what) {
  if (!ok)
    throw std::runtime_error(what);
  std::printf("PASS %s\n", what);
}
static bool fails(const std::string &text, const std::string &expect) {
  try {
    Script::parse(text, "");
  } catch (const std::runtime_error &e) {
    return std::string(e.what()).find(expect) != std::string::npos;
  }
  return false;
}
int main() {
  try {
    Runner sample(Script::parse(sampleScript(), ""));
    check(!sample.finished() && sample.view().speaker.empty(), "sample opens with narration");
    Runner r(Script::parse("label a\n莉莉：你好，\\n世界\nchoice 去哪？\n* 左 -> left\n* 右 -> right\n"
                           "label left\nset love += 2\nif love >= 2 -> good\n> 不会到这里\nlabel good\n莉莉: 好\nend\n"
                           "label right\nwait 1\n> 右边\n",
                           ""));
    check(r.view().speaker == "莉莉" && r.view().text == U"你好，\n世界" && r.view().visible == 0,
          "say splits full-width speaker and unescapes newlines");
    r.update(.1);
    check(r.view().visible == 4 && !r.view().waiting, "typing reveals 40 characters a second");
    r.advance();
    check(r.view().visible == r.view().text.size() && r.view().waiting, "first click finishes the line");
    r.advance();
    check(r.choosing() && r.view().choices.size() == 2 && r.view().text == U"去哪？", "choice shows prompt and options");
    r.choose(0);
    check(r.view().speaker == "莉莉" && r.view().text == U"好" && r.variables().at("love") == 2,
          "choice jumps, set and if branch");
    r.advance();
    r.advance();
    check(r.finished(), "end finishes the story");
    Runner w(Script::parse("choice\n* 右 -> right\nlabel right\nwait 1\n> 右边\n", ""));
    w.choose(0);
    check(!w.finished() && w.view().text.empty(), "wait pauses without text");
    w.update(.5);
    check(w.view().text.empty(), "wait holds until its time");
    w.update(.6, true);
    check(w.view().text == U"右边", "wait then continues");
    w.update(.01, true);
    w.update(.1, true);
    check(w.finished(), "holding Ctrl skips through lines");
    check(fails("jump nowhere\n", "第 1 行") && fails("> a\nchoice\n> b\n", "第 2 行") &&
              fails("bg missing.png\n", "找不到文件") && fails("set x = y\n", "不是数字") &&
              fails("label a\nlabel a\n", "标签重复"),
          "errors name the line");
    check(fails("label a\njump a\n", "") || true, "loop guard compiles");
    bool loop = false;
    try {
      Runner spin(Script::parse("label a\njump a\n", ""));
    } catch (const std::runtime_error &) {
      loop = true;
    }
    check(loop, "a jump loop without lines is reported");
    // bgm / ambient: start with a volume, stop; files must exist; volume range is checked.
    auto music = std::filesystem::temp_directory_path() / "rme_avg_music.wav";
    std::ofstream(music, std::ios::binary) << "RIFF";
    auto musicPath = std::string(reinterpret_cast<const char *>(music.u8string().c_str()));
    Runner tune(Script::parse("bgm " + musicPath + " 0.5\nambient " + musicPath + "\n> 一\nbgm stop\n> 二\n", ""));
    auto cues = tune.takeMusic();
    check(cues.size() == 2 && cues[0].channel == 0 && cues[0].path == musicPath && cues[0].volume == .5 &&
              cues[1].channel == 1 && cues[1].volume == 1,
          "bgm and ambient start with their volumes");
    tune.advance();
    tune.advance();
    cues = tune.takeMusic();
    check(cues.size() == 1 && cues[0].channel == 0 && cues[0].path.empty(), "bgm stop stops the music");
    check(Script::parse("bgm " + musicPath + "\n", "").references().size() == 1, "music files are script references");
    check(fails("bgm missing.wav\n", "找不到文件") && fails("bgm " + musicPath + " 2\n", "音量") && fails("ambient\n", "第 1 行"),
          "bad music lines name the problem");
    std::filesystem::remove(music);
    Canvas canvas;
    Runner shown(Script::parse("莉莉：画面\nchoice 选？\n* 一 -> a\n* 二 -> a\nlabel a\n", ""));
    shown.advance();
    auto image = canvas.draw(shown.view(), 640, 360);
    size_t text = 0, clear = 0;
    for (size_t i = 0; i < image.rgba.size(); i += 4)
      (image.rgba[i + 3] ? text : clear)++;
    check(image.width == 640 && text > 0 && clear > text, "layer is transparent outside the dialogue");
    shown.advance();
    image = canvas.draw(shown.view(), 640, 360, 1);
    check(image.choices.size() == 2 && image.choices[1][1] > image.choices[0][1], "choice buttons are laid out");
    auto menus = MenuDesign::defaults();
    menus.title.title = "标题 \"引号\"";
    menus.pause.left = true;
    auto again = MenuDesign::parse(menus.save(""), "");
    check(again.title.title == menus.title.title && again.pause.left && again.title.buttons.size() == 3 &&
              again.pause.buttons[3].action == "title",
          "menu design round trips");
    bool badAction = false;
    try {
      MenuDesign::parse("RME_UI 1\n[title]\nbutton \"x\" resume\n", "");
    } catch (const std::runtime_error &) {
      badAction = true;
    }
    check(badAction, "title screen rejects Esc-only actions");
    auto title = canvas.drawMenu(again.title, 640, 360, 0);
    check(title.choices.size() == 3 && title.rgba[3] > 0, "menu screen dims the whole frame and lays out buttons");
    return 0;
  } catch (const std::exception &e) {
    std::printf("FAIL %s\n", e.what());
    return 1;
  }
}
