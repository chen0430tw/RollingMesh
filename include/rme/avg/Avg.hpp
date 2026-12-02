#pragma once
#include <map>
#include <string>
#include <vector>
// AVG (visual novel) scripts: dialogue, character pictures, backgrounds, choices and
// branches. The script is plain UTF-8 text; see docs/AVG.md for the language.
namespace rme::avg {
struct Statement {
  enum class Kind {
    Say,     // a: speaker (may be empty), b: text
    Label,   // a: name
    Jump,    // a: label
    Background, // a: picture path, empty clears
    Show,    // a: name, b: picture path, value: 0 left 1 centre 2 right
    Hide,    // a: name, empty hides every picture
    Choice,  // a: prompt, options
    Set,     // a: variable, b: "=", "+=" or "-=", value
    If,      // a: variable, b: operator, value, target: label
    Wait,    // seconds
    Sound,   // a: path
    Music,   // a: path (empty stops), b: "bgm" or "ambient", value: volume 0..1
    End
  } kind;
  std::string a, b, target;
  double value = 0;
  struct Option {
    std::string text, label;
  };
  std::vector<Option> options;
  unsigned line = 0;
};
struct Script {
  std::string file, directory;
  std::vector<Statement> statements;
  std::map<std::string, size_t> labels;
  // Throws std::runtime_error naming the line on any error, including missing
  // labels and missing picture or sound files.
  static Script parse(const std::string &text, const std::string &file);
  static Script load(const std::string &file);
  // Every picture, sound and music file the script uses, as absolute paths.
  std::vector<std::string> references() const;
};
// What the player sees right now.
struct View {
  struct Picture {
    std::string name, path;
    int position = 1;
  };
  std::string background;
  std::vector<Picture> pictures;
  std::string speaker;
  std::u32string text;
  size_t visible = 0; // characters of text revealed so far
  std::string prompt;
  std::vector<std::string> choices;
  bool waiting = false; // a line is fully shown and waits for the player
};
class Runner {
public:
  explicit Runner(Script);
  void update(double seconds, bool fast = false);
  // Click / Space / Enter: finish the typing, or go on to the next line.
  void advance();
  void choose(size_t option);
  bool finished() const { return state_ == State::Done; }
  bool choosing() const { return state_ == State::Choice; }
  const View &view() const { return view_; }
  // Bumped on every change to the view, so drawing can be cached.
  uint64_t revision() const { return revision_; }
  std::vector<std::string> takeSounds();
  // bgm / ambient commands since the last call: channel 0 music, 1 ambience; an empty
  // path stops that channel.
  struct MusicCue {
    unsigned channel = 0;
    std::string path;
    double volume = 1;
  };
  std::vector<MusicCue> takeMusic();
  const std::map<std::string, double> &variables() const { return variables_; }
  // Spoken lines so far: speaker, text.
  const std::vector<std::pair<std::string, std::string>> &history() const {
    return history_;
  }
  double charactersPerSecond = 40;

private:
  enum class State { Say, Choice, Wait, Done } state_ = State::Done;
  void run();
  Script script_;
  View view_;
  size_t pc_ = 0;
  double typed_ = 0, waitLeft_ = 0, fastHold_ = 0;
  uint64_t revision_ = 1;
  std::map<std::string, double> variables_;
  std::vector<std::string> sounds_;
  std::vector<MusicCue> music_;
  std::vector<std::pair<std::string, std::string>> history_;
};
// A starting script that shows the language; nothing outside the file is needed.
std::string sampleScript();
} // namespace rme::avg
