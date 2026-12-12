#include "rme/platform/Localization.hpp"
#include <unordered_map>
#include <vector>

namespace rme::gui {
namespace {
struct Entry {
  const wchar_t *text[3];
};
const Entry table[] = {
#include "Translations.inc"
};
Language current = Language::Chinese;
// File-dialog filters hold "\0" inside: they are keyed by their first part (the text up to
// the first NUL), and tr(const wchar_t *) hands back the whole translated literal.
struct Index {
  std::unordered_map<std::wstring, size_t> byChinese, byShown;
  Index() {
    for (size_t i = 0; i < std::size(table); ++i) {
      byChinese.emplace(table[i].text[0], i);
      for (auto t : table[i].text)
        byShown.emplace(t, i);
    }
  }
};
const Index &index() {
  static Index i;
  return i;
}
std::wstring windowText(HWND h) {
  std::wstring s(size_t(GetWindowTextLengthW(h)) + 1, L'\0');
  s.resize(size_t(GetWindowTextW(h, s.data(), int(s.size()))));
  return s;
}
bool ofClass(HWND h, const wchar_t *name) {
  wchar_t cls[64]{};
  GetClassNameW(h, cls, 64);
  return _wcsicmp(cls, name) == 0;
}
void relabel(HWND h) {
  if (ofClass(h, L"Button") || ofClass(h, L"Static") || ofClass(h, L"RME_EditorSuite") || ofClass(h, L"RME_Gui")) {
    auto shown = windowText(h);
    auto key = untranslated(shown);
    if (!key.empty()) {
      auto next = tr(key);
      if (next != shown)
        SetWindowTextW(h, next.c_str());
    }
    return;
  }
  if (!ofClass(h, L"ComboBox") || (GetWindowLongW(h, GWL_STYLE) & 3) != CBS_DROPDOWNLIST)
    return;
  // A fixed choice list (every item in the table): rebuilt in the new language.
  auto count = SendMessageW(h, CB_GETCOUNT, 0, 0);
  if (count <= 0)
    return;
  std::vector<std::wstring> keys;
  for (LRESULT i = 0; i < count; ++i) {
    std::wstring item(size_t(SendMessageW(h, CB_GETLBTEXTLEN, i, 0)) + 1, L'\0');
    item.resize(size_t(SendMessageW(h, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(item.data()))));
    auto key = untranslated(item);
    if (key.empty())
      return;
    keys.push_back(key);
  }
  auto selected = SendMessageW(h, CB_GETCURSEL, 0, 0);
  SendMessageW(h, WM_SETREDRAW, FALSE, 0);
  SendMessageW(h, CB_RESETCONTENT, 0, 0);
  for (auto &k : keys) {
    auto t = tr(k);
    SendMessageW(h, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.c_str()));
  }
  SendMessageW(h, CB_SETCURSEL, selected, 0);
  SendMessageW(h, WM_SETREDRAW, TRUE, 0);
}
BOOL CALLBACK visit(HWND h, LPARAM) {
  relabel(h);
  return TRUE;
}
} // namespace

Language language() { return current; }
void language(Language l) { current = l; }
const wchar_t *languageCode(Language l) {
  return l == Language::English ? L"en" : l == Language::Japanese ? L"ja" : L"zh";
}
Language languageFromCode(const std::string &code) {
  return code == "en" ? Language::English : code == "ja" ? Language::Japanese : Language::Chinese;
}
std::wstring tr(const std::wstring &chinese) {
  if (current == Language::Chinese)
    return chinese;
  auto &i = index();
  auto it = i.byChinese.find(chinese);
  return it == i.byChinese.end() ? chinese : std::wstring(table[it->second].text[int(current)]);
}
const wchar_t *tr(const wchar_t *chinese) {
  if (current == Language::Chinese || !chinese)
    return chinese;
  auto &i = index();
  auto it = i.byChinese.find(chinese);
  return it == i.byChinese.end() ? chinese : table[it->second].text[int(current)];
}
std::wstring untranslated(const std::wstring &shown) {
  auto &i = index();
  auto it = i.byShown.find(shown);
  return it == i.byShown.end() ? std::wstring() : std::wstring(table[it->second].text[0]);
}
void translateWindow(HWND root) {
  if (!root)
    return;
  relabel(root);
  EnumChildWindows(root, visit, 0);
}
} // namespace rme::gui
