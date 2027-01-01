#pragma once
// The clips in the Settings window: looks for them, reads their pictures, plays them, and answers mouse and keys. Painting
// is clips_view.h; which page shows is the window's.
#include <windows.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "clips/clip_pictures.h"
#include "clips/clip_player.h"
#include "settings_app/panel_view.h"

namespace javil {

class ClipsPane {
 public:
  // The window's messages and timers that are the pane's, for on_message.
  static constexpr UINT kFirstMsg = WM_APP + 30, kLastMsg = WM_APP + 34;
  static constexpr UINT_PTR kFirstTimer = 20, kLastTimer = 23;

  explicit ClipsPane(panel::View& v) : v_(v) {}
  ~ClipsPane();
  ClipsPane(const ClipsPane&) = delete;
  ClipsPane& operator=(const ClipsPane&) = delete;

  // `show_page`: shows a page after the pane has left the one before, remembering it when `chosen` by the user.
  void start(HWND hwnd, float scale, const std::wstring& dir, std::function<void(panel::Page, bool chosen)> show_page);
  void stop();
  void set_dir(const std::wstring& dir);
  void set_scale(float scale);
  void changed();  // the lists, their place or the page: lays out and asks for the pictures now on screen
  void look();   // for new clips, unless it is still looking
  void leave();  // the page goes: nothing plays any more
  void rest();   // the window is minimised: the clip closes

  void on_message(UINT msg, LPARAM lp);
  void on_timer(UINT_PTR id);

  // A control of the clips' was pressed, by the mouse at x (physical px) or a key (-1).
  void press(panel::CtlRef t, int x);
  // True when the key was for the clips. `by_mouse`: no keyboard focus was showing. `again`: the key is being held.
  bool on_key(UINT vk, bool by_mouse, bool again);
  void hover(panel::CtlRef t);  // the mouse moved to `t`
  bool scrolls(int x, int y, const panel::Metrics& m) const;  // the wheel belongs to a list of clips there
  void scroll(int x, int y, const panel::Metrics& m, int notches);
  bool dragging() const { return dragging_; }
  void drag(int x);
  void end_drag();
  void close_clip();       // back to where it was opened
  void forget_question();  // SURE? and a warning go

 private:
  struct Scan;
  struct Quiet;

  void redraw() const;
  void take_pictures();
  void on_scan();
  void on_player();
  void open(const ClipFile& c, panel::Page from);
  void know();  // the open clip's facts have been read
  void note(const wchar_t* text);
  void stop_preview();
  void await_preview();  // plays the clip under the mouse if it is still there in a moment
  void ask(bool by_key);
  bool answered();  // SURE? has been up long enough that this press is no double click
  void remove(const ClipFile& c);
  void pick_group(int group);
  Size px(int w, int h) const;
  void toggle();  // play or pause

  panel::View& v_;
  HWND hwnd_ = nullptr;
  float scale_ = 1.0f;
  std::wstring dir_;
  std::function<void(panel::Page, bool)> show_page_;
  std::shared_ptr<Scan> scan_;    // running; null: none
  std::shared_ptr<Quiet> quiet_;  // looks for silent tracks of the open clip
  std::unique_ptr<ClipPictures> pictures_;
  std::unique_ptr<ClipPlayer> player_, preview_;
  panel::Page from_ = panel::Page::Clips;  // where the open clip was opened
  panel::CtlRef under_;                    // the mouse
  bool dragging_ = false, resume_ = false;
  ULONGLONG asked_ = 0;  // GetTickCount64 when SURE? came up
  bool asked_by_key_ = false;
  std::wstring previewed_;   // the file under the mouse that plays
  bool deleting_ = false;    // Windows may ask something meanwhile
};

}  // namespace javil
