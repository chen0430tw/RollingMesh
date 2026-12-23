#include "TimelineView.hpp"
#include "rme/platform/Localization.hpp"
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>
#include <windowsx.h>

namespace rme::gui {
namespace {
std::wstring wideText(const std::string &s) {
  if (s.empty())
    return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(size_t(std::max(0, n)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}
constexpr COLORREF background = RGB(250, 250, 252), header = RGB(238, 240, 245), grid = RGB(226, 228, 234),
                   fifth = RGB(242, 243, 247), tween = RGB(213, 205, 248), hold = RGB(226, 226, 230),
                   keyColor = RGB(40, 42, 48), accent = RGB(48, 112, 220), playhead = RGB(222, 52, 52),
                   selectedRow = RGB(224, 234, 252), muted = RGB(120, 124, 134), beyond = RGB(232, 233, 237);
const wchar_t *className = L"RME_AnimeTimeline";
void fill(HDC dc, RECT r, COLORREF c) {
  auto b = CreateSolidBrush(c);
  FillRect(dc, &r, b);
  DeleteObject(b);
}
} // namespace

TimelineView::TimelineView(HWND parent, unsigned id, HFONT font, unsigned dpi, Emit emit)
    : font_(font), dpi_(dpi), emit_(std::move(emit)) {
  static bool registered = [] {
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = className;
    wc.style = CS_DBLCLKS;
    return RegisterClassW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  }();
  if (!registered)
    throw std::runtime_error("cannot register the timeline window");
  hwnd_ = CreateWindowExW(0, className, L"时间轴", WS_CHILD | WS_TABSTOP | WS_CLIPSIBLINGS, 0, 0, 10, 10, parent,
                          reinterpret_cast<HMENU>(UINT_PTR(id)), GetModuleHandleW(nullptr), this);
  if (!hwnd_)
    throw std::runtime_error("cannot create the timeline window");
}
TimelineView::~TimelineView() {
  if (hwnd_ && IsWindow(hwnd_)) {
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    DestroyWindow(hwnd_);
  }
}
void TimelineView::timeline(const anime::Timeline &t) {
  timeline_ = t;
  if (!track_.empty() && timeline_.find(track_) < 0) {
    track_.clear();
    key_.reset();
  }
  if (key_ && !keyAt(timeline_.find(track_), *key_))
    key_.reset();
  InvalidateRect(hwnd_, nullptr, FALSE);
}
void TimelineView::cursor(double frame, bool playing) {
  int f = std::clamp(int(std::floor(frame)), 0, std::max(0, timeline_.frames - 1));
  if (f == frame_ && playing == playing_)
    return;
  frame_ = f;
  playing_ = playing;
  scrollToFrame();
  InvalidateRect(hwnd_, nullptr, FALSE);
}
void TimelineView::dpi(unsigned value) {
  dpi_ = std::max(96u, value);
  InvalidateRect(hwnd_, nullptr, FALSE);
}
int TimelineView::column(int x) const {
  int left = px(170);
  return scroll_ + int(std::floor(double(x - left) / px(cell_)));
}
int TimelineView::row(int y) const {
  int top = px(22);
  if (y < top)
    return -1;
  int r = rowScroll_ + (y - top) / px(22);
  return r < int(timeline_.tracks.size()) ? r : -1;
}
const anime::Key *TimelineView::keyAt(int track, int frame) const {
  if (track < 0 || track >= int(timeline_.tracks.size()))
    return nullptr;
  for (auto &k : timeline_.tracks[size_t(track)].keys)
    if (k.frame == frame)
      return &k;
  return nullptr;
}
void TimelineView::seek(int frame) {
  frame = std::clamp(frame, 0, std::max(0, timeline_.frames - 1));
  if (frame != frame_) {
    frame_ = frame;
    typed_.clear();
    emit_({ActionType::AnimeSeek, double(frame)});
  }
  scrollToFrame();
  InvalidateRect(hwnd_, nullptr, FALSE);
}
void TimelineView::select(int track, std::optional<int> key) {
  typed_.clear();
  track_ = track >= 0 && track < int(timeline_.tracks.size()) ? timeline_.tracks[size_t(track)].target : "";
  key_ = key;
  InvalidateRect(hwnd_, nullptr, FALSE);
}
void TimelineView::scrollToFrame() {
  RECT r{};
  GetClientRect(hwnd_, &r);
  int visible = std::max(1, int(r.right - px(170)) / std::max(1, px(cell_)));
  if (frame_ < scroll_)
    scroll_ = frame_;
  else if (frame_ >= scroll_ + visible)
    scroll_ = frame_ - visible + 1;
  scroll_ = std::max(0, scroll_);
}
void TimelineView::menu(POINT screen) {
  int track = timeline_.find(track_);
  auto m = CreatePopupMenu(), ease = CreatePopupMenu(), exposure = CreatePopupMenu();
  auto blend = CreatePopupMenu(), alpha = CreatePopupMenu();
  const auto *key = keyAt(track, frame_);
  AppendMenuW(m, MF_STRING, 1, rme::gui::tr(L"插入关键帧\tF6"));
  AppendMenuW(m, MF_STRING | (key ? 0 : MF_GRAYED), 2, rme::gui::tr(L"删除关键帧\tDelete"));
  const wchar_t *names[]{L"保持（定格到下一关键帧）", L"线性", L"缓入（慢起）", L"缓出（慢停）", L"缓入缓出",
                         L"タメ（蓄势后快出）", L"ツメ（向下一关键帧收紧）"};
  for (UINT i = 0; i < UINT(anime::easeCount); ++i)
    AppendMenuW(ease, MF_STRING | (key && size_t(key->ease) == i ? MF_CHECKED : 0) | (key ? 0 : MF_GRAYED), 10 + i,
                rme::gui::tr(names[i]));
  AppendMenuW(m, MF_POPUP | (key ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(ease), rme::gui::tr(L"补间缓动"));
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  bool has = track >= 0;
  anime::Track t = has ? timeline_.tracks[size_t(track)] : anime::Track{};
  AppendMenuW(m, MF_STRING | (has ? 0 : MF_GRAYED) | (has && t.hidden ? MF_CHECKED : 0), 3, rme::gui::tr(L"隐藏轨道（不播放）"));
  AppendMenuW(m, MF_STRING | (has ? 0 : MF_GRAYED) | (has && t.locked ? MF_CHECKED : 0), 4, rme::gui::tr(L"锁定轨道"));
  const wchar_t *exposures[]{L"跟随时间轴", L"逐帧（一拍一）", L"一拍二", L"一拍三", L"一拍四"};
  for (UINT i = 0; i < 5; ++i)
    AppendMenuW(exposure, MF_STRING | (has && t.onN == int(i) ? MF_CHECKED : 0), 20 + i, rme::gui::tr(exposures[i]));
  AppendMenuW(m, MF_POPUP | (has ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(exposure),
              rme::gui::tr(L"本轨道一拍几"));
  AppendMenuW(m, MF_STRING | (has && !anime::isCel(t.target) && t.keys.size() > 1 ? 0 : MF_GRAYED), 6,
              rme::gui::tr(L"转为作画式定格关键帧（コマ打ち）"));
  // 2D cel layers: how the layer is laid over the ones under it.
  bool cel = has && anime::isCel(t.target);
  const wchar_t *blends[]{L"普通叠加", L"相加（透过光）", L"滤色（柔光）", L"正片叠底（影）"};
  for (UINT i = 0; i < UINT(anime::blendCount); ++i)
    AppendMenuW(blend, MF_STRING | (cel && size_t(t.blend) == i ? MF_CHECKED : 0), 30 + i, rme::gui::tr(blends[i]));
  AppendMenuW(m, MF_POPUP | (cel ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(blend), rme::gui::tr(L"本层合成模式"));
  const int percents[]{100, 80, 60, 40, 20, 10};
  for (UINT i = 0; i < 6; ++i) {
    wchar_t label[16];
    swprintf(label, 16, L"%d%%", percents[i]);
    int now = int(std::lround(std::clamp(t.opacity, 0.f, 1.f) * 100));
    AppendMenuW(alpha, MF_STRING | (cel && now == percents[i] ? MF_CHECKED : 0), 40 + i, label);
  }
  AppendMenuW(m, MF_POPUP | (cel ? 0 : MF_GRAYED), reinterpret_cast<UINT_PTR>(alpha), rme::gui::tr(L"本层不透明度"));
  // 律表 cell editing, as in an X-sheet: open or close one cell of this layer.
  AppendMenuW(m, MF_STRING | (cel ? 0 : MF_GRAYED), 7, rme::gui::tr(L"插入一格（后面顺延）\tInsert"));
  AppendMenuW(m, MF_STRING | (cel ? 0 : MF_GRAYED), 8, rme::gui::tr(L"删掉这一格（后面前移）\tShift+Delete"));
  AppendMenuW(m, MF_STRING | (has ? 0 : MF_GRAYED), 5, rme::gui::tr(L"删除轨道"));
  int chosen = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen.x, screen.y, 0, hwnd_, nullptr);
  DestroyMenu(m);
  if (chosen == 1)
    emit_({ActionType::AnimeKey, double(frame_), 0, track_});
  else if (chosen == 2 && key)
    emit_({ActionType::AnimeDeleteKey, double(frame_), 0, track_});
  else if (chosen >= 10 && chosen < 10 + int(anime::easeCount) && key)
    emit_({ActionType::AnimeEase, double(frame_), double(chosen - 10), track_});
  else if (chosen >= 3 && chosen <= 5 && has) {
    Action a{ActionType::AnimeTrack, 0, 0, track_};
    a.extra = chosen == 3 ? "hide" : chosen == 4 ? "lock" : "delete";
    emit_(std::move(a));
  } else if ((chosen == 6 || (chosen >= 20 && chosen <= 24)) && has) {
    Action a{ActionType::AnimeTrack, 0, 0, track_};
    a.extra = chosen == 6 ? std::string("bake") : "on" + std::to_string(chosen - 20);
    emit_(std::move(a));
  } else if (chosen >= 30 && chosen < 30 + int(anime::blendCount) && cel) {
    Action a{ActionType::AnimeTrack, 0, 0, track_};
    a.extra = "blend" + std::to_string(chosen - 30);
    emit_(std::move(a));
  } else if ((chosen == 7 || chosen == 8) && cel) {
    Action a{ActionType::AnimeTrack, double(frame_), 0, track_};
    a.extra = chosen == 7 ? "insert" : "remove";
    emit_(std::move(a));
  } else if (chosen >= 40 && chosen <= 45 && cel) {
    Action a{ActionType::AnimeTrack, 0, 0, track_};
    a.extra = "alpha" + std::to_string(percents[chosen - 40]);
    emit_(std::move(a));
  }
}

LRESULT CALLBACK TimelineView::proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  auto self = reinterpret_cast<TimelineView *>(GetWindowLongPtrW(h, GWLP_USERDATA));
  if (m == WM_NCCREATE) {
    self = static_cast<TimelineView *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
    SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    self->hwnd_ = h;
  }
  if (self)
    return self->handle(m, w, l);
  return DefWindowProcW(h, m, w, l);
}

LRESULT TimelineView::handle(UINT m, WPARAM w, LPARAM l) {
  switch (m) {
  case WM_PAINT: {
    PAINTSTRUCT ps;
    auto dc = BeginPaint(hwnd_, &ps);
    RECT r{};
    GetClientRect(hwnd_, &r);
    auto memory = CreateCompatibleDC(dc);
    auto bitmap = CreateCompatibleBitmap(dc, std::max(1L, r.right), std::max(1L, r.bottom));
    auto old = SelectObject(memory, bitmap);
    paint(memory, r);
    BitBlt(dc, 0, 0, r.right, r.bottom, memory, 0, 0, SRCCOPY);
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    EndPaint(hwnd_, &ps);
    return 0;
  }
  case WM_ERASEBKGND:
    return 1;
  case WM_GETDLGCODE:
    return DLGC_WANTARROWS | DLGC_WANTCHARS;
  case WM_LBUTTONDOWN:
  case WM_LBUTTONDBLCLK: {
    SetFocus(hwnd_);
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    int f = column(x), r = row(y);
    if (y < px(22) && x >= px(170)) {
      drag_ = Drag::Scrub;
      SetCapture(hwnd_);
      seek(f);
      return 0;
    }
    if (r < 0)
      return 0;
    auto &t = timeline_.tracks[size_t(r)];
    if (x < px(170)) {
      // Name column: the two toggles sit at its right edge.
      if (x >= px(170) - px(44)) {
        Action a{ActionType::AnimeTrack, 0, 0, t.target};
        a.extra = x < px(170) - px(22) ? "hide" : "lock";
        emit_(std::move(a));
      }
      select(r, std::nullopt);
      return 0;
    }
    const auto *key = keyAt(r, f);
    select(r, key ? std::optional<int>(f) : std::nullopt);
    seek(f);
    if (m == WM_LBUTTONDBLCLK && !key && !t.locked && f < timeline_.frames) {
      emit_({ActionType::AnimeKey, double(f), 0, t.target});
      return 0;
    }
    if (key && !t.locked) {
      drag_ = Drag::Key;
      dragFrom_ = dragTo_ = f;
      SetCapture(hwnd_);
    }
    return 0;
  }
  case WM_MOUSEMOVE:
    if (drag_ == Drag::Scrub)
      seek(column(GET_X_LPARAM(l)));
    else if (drag_ == Drag::Key) {
      int to = std::clamp(column(GET_X_LPARAM(l)), 0, timeline_.frames - 1);
      if (to != dragTo_) {
        dragTo_ = to;
        InvalidateRect(hwnd_, nullptr, FALSE);
      }
    }
    return 0;
  case WM_LBUTTONUP:
    if (drag_ == Drag::Key && dragTo_ != dragFrom_) {
      emit_({ActionType::AnimeMoveKey, double(dragFrom_), double(dragTo_), track_});
      key_ = dragTo_;
      seek(dragTo_);
    }
    drag_ = Drag::None;
    if (GetCapture() == hwnd_)
      ReleaseCapture();
    InvalidateRect(hwnd_, nullptr, FALSE);
    return 0;
  case WM_CAPTURECHANGED:
    drag_ = Drag::None;
    InvalidateRect(hwnd_, nullptr, FALSE);
    return 0;
  case WM_RBUTTONDOWN: {
    SetFocus(hwnd_);
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    int r = row(y);
    if (r >= 0) {
      int f = column(x);
      if (x >= px(170)) {
        seek(f);
        select(r, keyAt(r, f) ? std::optional<int>(f) : std::nullopt);
      } else
        select(r, std::nullopt);
    }
    POINT p{x, y};
    ClientToScreen(hwnd_, &p);
    menu(p);
    return 0;
  }
  case WM_MOUSEWHEEL: {
    int steps = GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA;
    if (GET_KEYSTATE_WPARAM(w) & MK_CONTROL)
      cell_ = std::clamp(cell_ + steps * 2, 4, 40);
    else if (GET_KEYSTATE_WPARAM(w) & MK_SHIFT)
      rowScroll_ = std::clamp(rowScroll_ - steps, 0, std::max(0, int(timeline_.tracks.size()) - 1));
    else
      scroll_ = std::clamp(scroll_ - steps * 5, 0, std::max(0, timeline_.frames - 1));
    InvalidateRect(hwnd_, nullptr, FALSE);
    return 0;
  }
  case WM_CHAR: {
    // 律表: type a drawing number into the cell in hand, Enter puts it on the sheet.
    if (!anime::isCel(track_))
      return 0;
    if (w >= L'0' && w <= L'9') {
      if (typed_.size() < 4)
        typed_.push_back(wchar_t(w));
    } else if (w == VK_BACK && !typed_.empty())
      typed_.pop_back();
    else if (w == VK_RETURN && !typed_.empty()) {
      int number = _wtoi(typed_.c_str());
      typed_.clear();
      emit_({ActionType::AnimeExpose, double(frame_), double(number), anime::celLayer(track_)});
    } else if (w == VK_ESCAPE)
      typed_.clear();
    else
      return 0;
    InvalidateRect(hwnd_, nullptr, FALSE);
    return 0;
  }
  case WM_KEYDOWN: {
    int track = timeline_.find(track_);
    if (anime::isCel(track_) && (w == VK_INSERT || (w == VK_DELETE && GetKeyState(VK_SHIFT) < 0))) {
      // Insert / Shift+Delete open and close a cell, the frames after it moving along.
      Action a{ActionType::AnimeTrack, double(frame_), 0, track_};
      a.extra = w == VK_INSERT ? "insert" : "remove";
      emit_(std::move(a));
      return 0;
    }
    switch (w) {
    case VK_LEFT: seek(frame_ - 1); return 0;
    case VK_RIGHT: seek(frame_ + 1); return 0;
    case VK_HOME: seek(0); return 0;
    case VK_END: seek(timeline_.frames - 1); return 0;
    case VK_SPACE: emit_({ActionType::AnimePlay, -1}); return 0;
    case VK_F6:
    case 'K': emit_({ActionType::AnimeKey, double(frame_), 0, track_}); return 0;
    case VK_DELETE:
      if (keyAt(track, frame_))
        emit_({ActionType::AnimeDeleteKey, double(frame_), 0, track_});
      return 0;
    case VK_UP:
      if (track > 0)
        select(track - 1, std::nullopt);
      return 0;
    case VK_DOWN:
      if (track + 1 < int(timeline_.tracks.size()))
        select(track + 1, std::nullopt);
      return 0;
    }
    break;
  }
  case WM_SIZE:
    InvalidateRect(hwnd_, nullptr, FALSE);
    return 0;
  }
  return DefWindowProcW(hwnd_, m, w, l);
}

void TimelineView::paint(HDC dc, RECT r) {
  fill(dc, r, background);
  auto oldFont = SelectObject(dc, font_);
  SetBkMode(dc, TRANSPARENT);
  const int left = px(170), top = px(22), rowH = px(22), cw = std::max(2, px(cell_));
  const int frames = timeline_.frames;
  int visible = std::max(1, int(r.right - left) / cw + 1);
  int last = scroll_ + visible;
  auto xOf = [&](int frame) { return left + (frame - scroll_) * cw; };
  auto pen = [&](COLORREF c, int width = 1) { return CreatePen(PS_SOLID, width, c); };

  // Frame columns: every 5th tinted as in Animate, beyond the end greyed.
  for (int f = scroll_; f <= last; ++f) {
    RECT c{xOf(f), top, xOf(f) + cw, r.bottom};
    if (f >= frames)
      fill(dc, c, beyond);
    else if ((f + 1) % 5 == 0)
      fill(dc, c, fifth);
  }
  // Track rows.
  int rows = int(timeline_.tracks.size());
  for (int i = rowScroll_; i < rows; ++i) {
    int y = top + (i - rowScroll_) * rowH;
    if (y > r.bottom)
      break;
    auto &t = timeline_.tracks[size_t(i)];
    bool chosen = t.target == track_;
    if (chosen)
      fill(dc, {0, y, r.right, y + rowH}, selectedRow);
    // 律表 of a cel layer: the drawing number where its exposure starts, held across the
    // cells after it (× is a blank cel). Too narrow to write in, it falls back to dots.
    bool sheet = anime::isCel(t.target) && cw >= px(11);
    if (sheet) {
      for (size_t k = 0; k < t.keys.size(); ++k) {
        int from = t.keys[k].frame;
        int to = (k + 1 < t.keys.size() ? t.keys[k + 1].frame : frames) - 1;
        if (to < scroll_ || from > last)
          continue;
        int number = t.keys[k].value.empty() ? 0 : int(std::lround(t.keys[k].value[0]));
        RECT run{std::max(left, xOf(from)), y + px(3), std::min(long(r.right), long(xOf(to + 1))), y + rowH - px(3)};
        if (run.right > run.left)
          fill(dc, run, t.hidden ? beyond : number > 0 ? hold : beyond);
        if (to > from) { // held: a line through the cells the drawing stays on
          int my = y + rowH / 2, x0 = std::max(left, xOf(from) + cw / 2), x1 = std::min(long(r.right), long(xOf(to) + cw / 2));
          if (x1 > x0)
            fill(dc, {x0, my, x1, my + 1}, t.hidden ? muted : keyColor);
        }
        if (from >= scroll_ && from <= last) {
          bool hot = chosen && key_ && *key_ == from;
          SetTextColor(dc, t.hidden ? muted : hot ? accent : keyColor);
          RECT cell{xOf(from), y, xOf(from) + cw, y + rowH};
          auto text = number > 0 ? std::to_wstring(number) : std::wstring(L"×");
          DrawTextW(dc, text.c_str(), -1, &cell, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
      }
      // What is being typed into the cell in hand, before Enter puts it on the sheet.
      if (chosen && !typed_.empty() && frame_ >= scroll_ && frame_ <= last) {
        RECT cell{xOf(frame_), y + px(2), xOf(frame_) + cw, y + rowH - px(2)};
        fill(dc, cell, RGB(255, 246, 214));
        SetTextColor(dc, RGB(176, 96, 16));
        DrawTextW(dc, typed_.c_str(), -1, &cell, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
      }
    }
    // Tween spans between keys.
    for (size_t k = 0; !sheet && k + 1 < t.keys.size(); ++k) {
      auto &a = t.keys[k], &b = t.keys[k + 1];
      if (b.frame < scroll_ || a.frame > last)
        continue;
      RECT span{std::max(left, xOf(a.frame)), y + px(3), xOf(b.frame + 1), y + rowH - px(3)};
      fill(dc, span, a.ease == anime::Ease::Hold ? hold : tween);
      if (a.ease != anime::Ease::Hold) {
        // Animate draws a tween as an arrow from key to key.
        auto p = pen(RGB(120, 100, 200));
        auto o = SelectObject(dc, p);
        int my = y + rowH / 2, x0 = xOf(a.frame) + cw, x1 = xOf(b.frame) - px(2);
        if (x1 > x0) {
          MoveToEx(dc, std::max(left, x0), my, nullptr);
          LineTo(dc, x1, my);
          if (x1 - px(4) > left) {
            MoveToEx(dc, x1 - px(4), my - px(3), nullptr);
            LineTo(dc, x1, my);
            LineTo(dc, x1 - px(4), my + px(3) + 1);
          }
        }
        SelectObject(dc, o);
        DeleteObject(p);
      }
    }
    // Keys: filled dots; the highlighted one in the accent colour.
    for (auto &k : t.keys) {
      if (sheet && !(drag_ == Drag::Key && chosen && k.frame == dragFrom_))
        continue; // the sheet shows numbers instead, but a cell being dragged keeps its dot
      int f = k.frame;
      if (drag_ == Drag::Key && chosen && f == dragFrom_)
        f = dragTo_;
      if (f < scroll_ || f > last)
        continue;
      bool hot = chosen && key_ && *key_ == k.frame;
      auto b = CreateSolidBrush(t.hidden ? muted : hot ? accent : keyColor);
      auto p = pen(t.hidden ? muted : hot ? accent : keyColor);
      auto ob = SelectObject(dc, b), op = SelectObject(dc, p);
      int cx = xOf(f) + cw / 2, cy = y + rowH / 2, rad = std::max(2, std::min(cw, rowH) * 3 / 8);
      Ellipse(dc, cx - rad, cy - rad, cx + rad + 1, cy + rad + 1);
      SelectObject(dc, ob);
      SelectObject(dc, op);
      DeleteObject(b);
      DeleteObject(p);
    }
    // Row line and name column.
    fill(dc, {0, y + rowH - 1, r.right, y + rowH}, grid);
    fill(dc, {0, y, left, y + rowH - 1}, chosen ? selectedRow : header);
    SetTextColor(dc, t.hidden ? muted : RGB(40, 42, 48));
    RECT name{px(8), y, left - px(48), y + rowH};
    auto label = wideText(t.name);
    DrawTextW(dc, label.c_str(), -1, &name, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    RECT eye{left - px(44), y, left - px(22), y + rowH}, lock{left - px(22), y, left, y + rowH};
    SetTextColor(dc, t.hidden ? muted : accent);
    DrawTextW(dc, t.hidden ? L"○" : L"◉", -1, &eye, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SetTextColor(dc, t.locked ? RGB(200, 120, 40) : muted);
    DrawTextW(dc, t.locked ? L"■" : L"□", -1, &lock, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  }
  if (rows == 0) {
    SetTextColor(dc, muted);
    RECT hint{left + px(12), top + px(8), r.right - px(8), r.bottom};
    DrawTextW(dc,
              rme::gui::tr(L"还没有关键帧。选中场景对象后按「◆ 关键帧」(F6/K) 记录位置、朝向与缩放；"
              L"「镜头关键帧」记录当前视角；MMD 模型的表情用下方滑杆调好后按「表情关键帧」。"
              L"换到别的帧改动后再记一次，中间的帧会自动补间。"),
              -1, &hint, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
  }
  fill(dc, {left - 1, top, left, r.bottom}, grid);
  // Exposure groups (on 2s / 3s): a faint mark where each held drawing starts.
  if (timeline_.onN > 1)
    for (int f = scroll_; f <= std::min(last, frames - 1); ++f)
      if (f % timeline_.onN == 0)
        fill(dc, {xOf(f), top, xOf(f) + 1, r.bottom}, RGB(200, 204, 216));
  // Ruler.
  fill(dc, {0, 0, r.right, top}, header);
  fill(dc, {0, top - 1, r.right, top}, grid);
  SetTextColor(dc, muted);
  RECT corner{px(8), 0, left, top};
  auto info = std::to_wstring(timeline_.fps) + L" fps · " +
              rme::gui::tr(timeline_.onN > 1 ? std::wstring(L"一拍") + L"一二三四"[timeline_.onN - 1] : std::wstring(L"逐帧"));
  DrawTextW(dc, info.c_str(), -1, &corner, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  int labelEvery = cw >= px(14) ? 5 : cw >= px(7) ? 10 : 20;
  for (int f = scroll_; f <= std::min(last, frames - 1); ++f) {
    int n = f + 1;
    int x = xOf(f);
    if (n == 1 || n % 5 == 0)
      fill(dc, {x, top - px(5), x + 1, top}, muted);
    if (n == 1 || n % labelEvery == 0) {
      RECT t{x - px(2), 0, x + px(40), top - px(4)};
      auto s = std::to_wstring(n);
      DrawTextW(dc, s.c_str(), -1, &t, DT_LEFT | DT_BOTTOM | DT_SINGLELINE);
    }
  }
  // Playhead.
  if (frame_ >= scroll_ && frame_ <= last) {
    int x = xOf(frame_);
    RECT head{x, 0, x + cw, top};
    fill(dc, head, playhead);
    fill(dc, {x + cw / 2, top, x + cw / 2 + std::max(1, px(1)), r.bottom}, playhead);
  }
  SelectObject(dc, oldFont);
}
} // namespace rme::gui
