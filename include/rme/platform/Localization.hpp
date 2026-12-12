#pragma once
// UI language for RME Studio and RollingAnime: Chinese (the text the UI is written in),
// English and Japanese. tr() maps a Chinese UI string to the current language; text not
// in the table (file names, numbers, engine messages) passes through unchanged.
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace rme::gui {
enum class Language { Chinese = 0, English = 1, Japanese = 2 };
Language language();
void language(Language);
const wchar_t *languageCode(Language); // "zh", "en", "ja"
Language languageFromCode(const std::string &);
std::wstring tr(const std::wstring &chinese);
const wchar_t *tr(const wchar_t *chinese);
// Chinese key of text shown in any language ("" when unknown).
std::wstring untranslated(const std::wstring &shown);
// Relabels the window and all its descendants: buttons, labels and drop-down lists whose
// text is in the table switch to the current language.
void translateWindow(HWND root);
} // namespace rme::gui
