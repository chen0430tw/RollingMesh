#include "rme/avg/Avg.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
namespace rme::avg {
namespace {
namespace fs = std::filesystem;
fs::path fromUtf8(const std::string &s) {
  return fs::path(std::u8string(s.begin(), s.end()));
}
std::string utf8(const fs::path &p) {
  auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
std::string trim(const std::string &s) {
  auto a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos)
    return {};
  auto b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}
std::u32string decode(const std::string &s) {
  std::u32string out;
  for (size_t i = 0; i < s.size();) {
    unsigned char c = s[i];
    char32_t v = c;
    size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (!n || i + n > s.size())
      throw std::runtime_error("剧本不是有效的 UTF-8");
    if (n > 1) {
      v = c & (0x3f >> (n - 1));
      for (size_t k = 1; k < n; ++k)
        v = (v << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3f);
    }
    out.push_back(v);
    i += n;
  }
  return out;
}
bool isName(const std::string &s) {
  if (s.empty())
    return false;
  for (unsigned char c : s)
    if (!(std::isalnum(c) || c == '_' || c >= 0x80))
      return false;
  return true;
}
[[noreturn]] void fail(unsigned line, const std::string &why) {
  throw std::runtime_error("剧本第 " + std::to_string(line) + " 行：" + why);
}
double number(const std::string &s, unsigned line) {
  size_t used = 0;
  double v = 0;
  try {
    v = std::stod(s, &used);
  } catch (...) {
    fail(line, "“" + s + "”不是数字");
  }
  if (used != s.size() || !std::isfinite(v))
    fail(line, "“" + s + "”不是数字");
  return v;
}
// "text -> label"
std::pair<std::string, std::string> arrow(const std::string &s, unsigned line) {
  auto at = s.rfind("->");
  if (at == std::string::npos)
    fail(line, "缺少“-> 标签”");
  auto label = trim(s.substr(at + 2));
  if (!isName(label))
    fail(line, "标签名无效：" + label);
  return {trim(s.substr(0, at)), label};
}
} // namespace

Script Script::parse(const std::string &text, const std::string &file) {
  Script s;
  s.file = file;
  s.directory = file.empty() ? std::string{} : utf8(fromUtf8(file).parent_path());
  std::istringstream in(text);
  std::string raw;
  unsigned line = 0;
  auto resolve = [&](const std::string &path) {
    auto p = fromUtf8(path);
    if (p.is_relative() && !s.directory.empty())
      p = fromUtf8(s.directory) / p;
    return utf8(p.lexically_normal());
  };
  auto mustExist = [&](const std::string &path) {
    std::error_code ec;
    if (!fs::is_regular_file(fromUtf8(path), ec))
      fail(line, "找不到文件 " + path);
  };
  while (std::getline(in, raw)) {
    ++line;
    if (line == 1 && raw.rfind("\xEF\xBB\xBF", 0) == 0)
      raw = raw.substr(3);
    auto t = trim(raw);
    if (t.empty() || t[0] == '#')
      continue;
    Statement st{};
    st.line = line;
    auto space = t.find_first_of(" \t");
    auto word = t.substr(0, space);
    auto rest = space == std::string::npos ? std::string{} : trim(t.substr(space));
    using K = Statement::Kind;
    if (t[0] == '*') {
      if (s.statements.empty() || s.statements.back().kind != K::Choice)
        fail(line, "选项“*”必须紧跟在 choice 之后");
      auto [label, target] = arrow(t.substr(1), line);
      if (label.empty())
        fail(line, "选项文字为空");
      s.statements.back().options.push_back({label, target});
      continue;
    }
    if (!s.statements.empty() && s.statements.back().kind == K::Choice &&
        s.statements.back().options.empty())
      fail(s.statements.back().line, "choice 之后至少需要一个“* 文字 -> 标签”");
    if (word == "label") {
      if (!isName(rest))
        fail(line, "标签名无效：" + rest);
      if (s.labels.count(rest))
        fail(line, "标签重复：" + rest);
      s.labels[rest] = s.statements.size();
      st = {K::Label, rest};
    } else if (word == "jump") {
      if (!isName(rest))
        fail(line, "标签名无效：" + rest);
      st = {K::Jump, rest};
    } else if (word == "bg") {
      st = {K::Background};
      if (rest.empty())
        fail(line, "bg 需要图片路径，或 none");
      if (rest != "none") {
        st.a = resolve(rest);
        mustExist(st.a);
      }
    } else if (word == "show") {
      std::istringstream args(rest);
      std::string name, path, where;
      args >> name >> std::ws;
      std::getline(args, path);
      path = trim(path);
      for (auto [key, pos] : {std::pair{" left", 0}, {" center", 1}, {" right", 2}})
        if (path.size() > std::string(key).size() &&
            path.compare(path.size() - std::string(key).size(), std::string::npos, key) == 0) {
          where = key;
          st.value = pos;
          path = trim(path.substr(0, path.size() - where.size()));
        }
      if (where.empty())
        st.value = 1;
      if (!isName(name) || path.empty())
        fail(line, "用法：show 名字 图片 [left|center|right]");
      st.kind = K::Show;
      st.a = name;
      st.b = resolve(path);
      mustExist(st.b);
    } else if (word == "hide") {
      st = {K::Hide, rest == "all" ? std::string{} : rest};
      if (rest.empty())
        fail(line, "用法：hide 名字，或 hide all");
    } else if (word == "choice") {
      st = {K::Choice, rest};
    } else if (word == "set") {
      std::istringstream args(rest);
      std::string name, op, value;
      args >> name >> op >> value;
      if (!isName(name) || (op != "=" && op != "+=" && op != "-="))
        fail(line, "用法：set 变量 = / += / -= 数字");
      st = {K::Set, name, op};
      st.value = number(value, line);
    } else if (word == "if") {
      auto [condition, target] = arrow(rest, line);
      std::istringstream args(condition);
      std::string name, op, value;
      args >> name >> op >> value;
      static const char *ops[]{"==", "!=", ">", "<", ">=", "<="};
      if (!isName(name) || std::find_if(std::begin(ops), std::end(ops),
                                        [&](auto o) { return op == o; }) == std::end(ops))
        fail(line, "用法：if 变量 比较符 数字 -> 标签");
      st = {K::If, name, op, target};
      st.value = number(value, line);
    } else if (word == "wait") {
      st = {K::Wait};
      st.value = number(rest, line);
      if (st.value < 0 || st.value > 600)
        fail(line, "等待时间须为 0..600 秒");
    } else if (word == "sound") {
      st = {K::Sound, resolve(rest)};
      mustExist(st.a);
    } else if (word == "bgm" || word == "ambient") {
      // bgm 文件 [音量]  /  bgm stop  (ambient alike)
      st = {K::Music};
      st.b = word;
      st.value = 1;
      if (rest != "stop") {
        std::string file = rest;
        auto space = rest.find_last_of(" \t");
        if (space != std::string::npos) {
          char *end = nullptr;
          auto tail = rest.substr(space + 1);
          double v = std::strtod(tail.c_str(), &end);
          if (end && *end == 0 && !tail.empty()) {
            if (!(v >= 0 && v <= 1))
              fail(line, word + " 的音量须在 0..1 之间");
            st.value = v;
            file = rest.substr(0, space);
            while (!file.empty() && (file.back() == ' ' || file.back() == '\t'))
              file.pop_back();
          }
        }
        if (file.empty())
          fail(line, word + " 需要音频文件或 stop");
        st.a = resolve(file);
        mustExist(st.a);
      }
    } else if (word == "end" && rest.empty()) {
      st = {K::End};
    } else {
      // "Name: text" (half- or full-width colon), otherwise narration. A leading
      // ">" forces narration for lines that would look like a command.
      std::string body = t;
      if (body[0] == '>')
        st = {K::Say, {}, trim(body.substr(1))};
      else {
        auto colon = body.find("\xEF\xBC\x9A"); // ：
        size_t width = 3;
        auto ascii = body.find(':');
        if (ascii != std::string::npos && (colon == std::string::npos || ascii < colon))
          colon = ascii, width = 1;
        auto speaker = colon == std::string::npos ? std::string{} : trim(body.substr(0, colon));
        if (!speaker.empty() && speaker.size() <= 48 && speaker.find_first_of(" \t") == std::string::npos)
          st = {K::Say, speaker, trim(body.substr(colon + width))};
        else
          st = {K::Say, {}, body};
      }
      std::string unescaped;
      for (size_t i = 0; i < st.b.size(); ++i)
        if (st.b[i] == '\\' && i + 1 < st.b.size() && st.b[i + 1] == 'n')
          unescaped += '\n', ++i;
        else
          unescaped += st.b[i];
      st.b = unescaped;
      decode(st.b);
    }
    st.line = line;
    s.statements.push_back(std::move(st));
  }
  if (!s.statements.empty() && s.statements.back().kind == Statement::Kind::Choice &&
      s.statements.back().options.empty())
    fail(s.statements.back().line, "choice 之后至少需要一个“* 文字 -> 标签”");
  for (auto &st : s.statements) {
    auto need = [&](const std::string &label) {
      if (!s.labels.count(label))
        fail(st.line, "找不到标签 " + label);
    };
    if (st.kind == Statement::Kind::Jump)
      need(st.a);
    if (st.kind == Statement::Kind::If)
      need(st.target);
    for (auto &o : st.options)
      need(o.label);
  }
  return s;
}
Script Script::load(const std::string &file) {
  std::ifstream in(fromUtf8(file), std::ios::binary);
  if (!in)
    throw std::runtime_error("无法打开剧本 " + file);
  std::string text((std::istreambuf_iterator<char>(in)), {});
  if (text.size() > 8 * 1024 * 1024)
    throw std::runtime_error("剧本过大");
  return parse(text, utf8(fs::absolute(fromUtf8(file)).lexically_normal()));
}
std::vector<std::string> Script::references() const {
  std::vector<std::string> out;
  for (auto &st : statements) {
    if ((st.kind == Statement::Kind::Background || st.kind == Statement::Kind::Sound || st.kind == Statement::Kind::Music) && !st.a.empty())
      out.push_back(st.a);
    if (st.kind == Statement::Kind::Show)
      out.push_back(st.b);
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

Runner::Runner(Script script) : script_(std::move(script)) {
  state_ = State::Wait;
  run();
}
void Runner::run() {
  using K = Statement::Kind;
  for (unsigned guard = 0;; ++guard) {
    if (guard > 100000)
      throw std::runtime_error("剧本可能陷入无限循环（没有对白或选项的跳转）");
    if (pc_ >= script_.statements.size()) {
      state_ = State::Done;
      view_.waiting = false;
      ++revision_;
      return;
    }
    auto &st = script_.statements[pc_++];
    switch (st.kind) {
    case K::Label:
      break;
    case K::Jump:
      pc_ = script_.labels.at(st.a);
      break;
    case K::Background:
      view_.background = st.a;
      break;
    case K::Show: {
      auto it = std::find_if(view_.pictures.begin(), view_.pictures.end(),
                             [&](auto &p) { return p.name == st.a; });
      View::Picture p{st.a, st.b, int(st.value)};
      if (it != view_.pictures.end())
        *it = p;
      else
        view_.pictures.push_back(p);
      break;
    }
    case K::Hide:
      if (st.a.empty())
        view_.pictures.clear();
      else
        std::erase_if(view_.pictures, [&](auto &p) { return p.name == st.a; });
      break;
    case K::Set: {
      auto &v = variables_[st.a];
      v = st.b == "=" ? st.value : st.b == "+=" ? v + st.value : v - st.value;
      break;
    }
    case K::If: {
      double v = variables_.count(st.a) ? variables_.at(st.a) : 0;
      bool yes = st.b == "==" ? v == st.value : st.b == "!=" ? v != st.value
               : st.b == ">"  ? v > st.value  : st.b == "<"  ? v < st.value
               : st.b == ">=" ? v >= st.value : v <= st.value;
      if (yes)
        pc_ = script_.labels.at(st.target);
      break;
    }
    case K::Sound:
      sounds_.push_back(st.a);
      break;
    case K::Music:
      music_.push_back({st.b == "ambient" ? 1u : 0u, st.a, st.value});
      break;
    case K::Wait:
      state_ = State::Wait;
      waitLeft_ = st.value;
      view_.speaker.clear();
      view_.text.clear();
      view_.visible = 0;
      view_.choices.clear();
      view_.waiting = false;
      ++revision_;
      return;
    case K::Say:
      state_ = State::Say;
      view_.speaker = st.a;
      view_.text = decode(st.b);
      view_.visible = 0;
      view_.choices.clear();
      view_.prompt.clear();
      view_.waiting = view_.text.empty();
      typed_ = 0;
      history_.push_back({st.a, st.b});
      ++revision_;
      return;
    case K::Choice:
      state_ = State::Choice;
      view_.prompt = st.a;
      // A prompt takes the dialogue box; without one the last line stays readable.
      if (!st.a.empty()) {
        view_.speaker.clear();
        view_.text = decode(st.a);
        view_.visible = view_.text.size();
      }
      view_.choices.clear();
      for (auto &o : st.options)
        view_.choices.push_back(o.text);
      view_.waiting = true;
      ++revision_;
      return;
    case K::End:
      pc_ = script_.statements.size();
      break;
    }
  }
}
void Runner::update(double seconds, bool fast) {
  if (!std::isfinite(seconds) || seconds < 0)
    return;
  if (state_ == State::Wait) {
    waitLeft_ -= fast ? seconds * 8 : seconds;
    if (waitLeft_ <= 0)
      run();
    return;
  }
  if (state_ != State::Say)
    return;
  if (!view_.waiting) {
    typed_ += seconds * (fast ? 100000 : charactersPerSecond);
    auto shown = std::min(view_.text.size(), size_t(typed_));
    if (shown != view_.visible) {
      view_.visible = shown;
      view_.waiting = shown == view_.text.size();
      ++revision_;
    }
    fastHold_ = 0;
  } else if (fast) {
    // Skipping still lets each line be seen for a moment.
    fastHold_ += seconds;
    if (fastHold_ > .08)
      advance();
  }
}
void Runner::advance() {
  if (state_ != State::Say)
    return;
  if (!view_.waiting) {
    view_.visible = view_.text.size();
    view_.waiting = true;
    ++revision_;
    return;
  }
  fastHold_ = 0;
  run();
}
void Runner::choose(size_t option) {
  if (state_ != State::Choice || option >= view_.choices.size())
    return;
  // The choice is the statement just before the current position.
  auto &st = script_.statements[pc_ - 1];
  history_.push_back({"", "▶ " + st.options[option].text});
  pc_ = script_.labels.at(st.options[option].label);
  view_.choices.clear();
  view_.prompt.clear();
  run();
}
std::vector<Runner::MusicCue> Runner::takeMusic() {
  std::vector<MusicCue> out;
  out.swap(music_);
  return out;
}
std::vector<std::string> Runner::takeSounds() {
  std::vector<std::string> out;
  out.swap(sounds_);
  return out;
}
std::string sampleScript() {
  return R"(# RME AVG 剧本（UTF-8）。完整说明见 docs/AVG.md。
# 没有 bg 时，对话叠在当前 3D 场景上。
# bg 图片          换背景（bg none 清除）
# show 名字 图片 left|center|right    显示立绘；hide 名字 / hide all
# 名字：台词         有说话人的对白；其他行是旁白；\n 换行
# choice 提示 + 若干行“* 选项 -> 标签”，label / jump 跳转
# set 变量 += 1，if 变量 >= 2 -> 标签，wait 秒数，sound 音效，end 结束
# bgm 音乐 [音量] / bgm stop 换背景音乐；ambient 环境音 [音量] / ambient stop

label start
> 这里是 RollingMesh 引擎的 AVG 模式。
向导：你好！点击鼠标、空格或回车继续，按住 Ctrl 快进。
向导：要先看看这里的场景，还是先听我介绍？
choice 你想做什么？
* 看看场景 -> look
* 听介绍 -> intro

label look
set curious += 1
> 你环顾四周，3D 场景就在对话框后面。
jump together

label intro
向导：剧本是纯文本，在 Studio 的「世界 / 游玩」页可以编辑和试玩。
向导：立绘和背景用 show 和 bg 加入，选项用 choice。

label together
if curious >= 1 -> curious_end
向导：故事结束后会回到可以走动的 3D 游玩。
end

label curious_end
向导：喜欢四处看看？那就自由走走吧。
end
)";
}
} // namespace rme::avg
