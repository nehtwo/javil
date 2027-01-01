#pragma once
// SCREENSHOTS in the Settings window: looks for them, reads them, plays a GIF, and answers mouse and keys. Painting is
// shots_view.h; which page shows is the window's.
#include <windows.h>

#include <memory>
#include <string>

#include "clips/clip_pictures.h"
#include "settings_app/panel_view.h"

namespace javil {

class ShotsPane {
 public:
  // The window's messages and timers that are the pane's.
  static constexpr UINT kFirstMsg = WM_APP + 35, kLastMsg = WM_APP + 38;
  static constexpr UINT_PTR kFirstTimer = 25, kLastTimer = 26;

  explicit ShotsPane(panel::View& v) : v_(v) {}
  ~ShotsPane();
  ShotsPane(const ShotsPane&) = delete;
  ShotsPane& operator=(const ShotsPane&) = delete;

  void start(HWND hwnd, float scale, const std::wstring& dir);  // dir: the save folder
  void stop();
  void set_dir(const std::wstring& dir);
  void set_scale(float scale);
  void changed();  // the list, its place or the page: lays out and asks for the pictures now on screen
  void look();     // for new ones, while the page shows and it is not still looking
  void leave();    // the page goes

  void on_message(UINT msg);
  void on_timer(UINT_PTR id);

  void press(panel::CtlRef t, bool mouse);
  // True when the key was for the page. `by_mouse`: no keyboard focus was showing. `again`: the key is being held.
  bool on_key(UINT vk, bool by_mouse, bool again);
  void hover(panel::CtlRef t);  // the mouse moved to `t`
  bool scrolls(int x, int y, const panel::Metrics& m) const;
  void scroll(int notches);
  void close();            // the open one, back to the grid
  void mouse_on(int ctl);  // pressed: a question that is not about it goes

 private:
  struct Scan;
  struct Gif;

  bool here() const { return hwnd_ && v_.page == panel::Page::Shots; }
  void redraw() const { InvalidateRect(hwnd_, nullptr, FALSE); }
  Size px(int w, int h) const;
  void on_scan();
  void take_pictures();
  void open(const ClipFile& f);
  void play();  // the open one, if it is a GIF
  void stop_gif();
  void move(int delta);  // the choice; while one is open, that
  void pick_group(int group);
  void ask(bool by_key);
  bool answered() const;  // SURE? has been up long enough that this press is no double click
  void forget_question();
  void say(const wchar_t* text);  // on the top line, for a moment
  void remove(const ClipFile& f);
  const ClipFile* chosen() const { return panel::grid_shot(v_, v_.shots.at.sel - v_.shots.at.top * panel::kGridCols); }

  panel::View& v_;
  HWND hwnd_ = nullptr;
  float scale_ = 1;
  std::wstring dir_;
  std::unique_ptr<ClipPictures> small_, large_;
  std::shared_ptr<Scan> scan_;
  std::shared_ptr<Gif> gif_;
  bool asked_by_key_ = false, deleting_ = false;
  ULONGLONG asked_ = 0;
};

}  // namespace javil
