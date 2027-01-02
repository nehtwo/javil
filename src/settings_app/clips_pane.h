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
#include "clips/export_watch.h"
#include "core/session_files.h"
#include "settings_app/panel_view.h"

namespace javil {

class ClipsPane {
 public:
  // The window's messages and timers that are the pane's, for on_message.
  static constexpr UINT kFirstMsg = WM_APP + 30, kLastMsg = WM_APP + 34;
  static constexpr UINT_PTR kFirstTimer = 20, kLastTimer = 24;

  explicit ClipsPane(panel::View& v) : v_(v) {}
  ~ClipsPane();
  ClipsPane(const ClipsPane&) = delete;
  ClipsPane& operator=(const ClipsPane&) = delete;

  // `show_page`: shows a page after the pane has left the one before, remembering it when `chosen` by the user.
  // `fit_window`: gives the window the size for View::shown.large, and sets View::room.
  void start(HWND hwnd, float scale, const std::wstring& dir, std::function<void(panel::Page, bool chosen)> show_page,
             std::function<void()> fit_window);
  void stop();
  void set_dir(const std::wstring& dir);
  void set_scale(float scale);
  void changed();  // the lists, their place or the page: lays out and asks for the pictures now on screen
  void look();   // for new clips, unless it is still looking
  void leave();  // the page goes: nothing plays any more
  void rest();   // the window is minimised: the clip closes, unless there are edits to lose
  // False when edits would be lost: it has asked, and the second time with the same `to` is the answer.
  bool may_leave(const std::wstring& to);

  void on_message(UINT msg, LPARAM lp);
  void on_timer(UINT_PTR id);

  // A control of the clips' was pressed, by the mouse at x, y (physical px) or a key (-1).
  void press(panel::CtlRef t, int x, int y);
  // True when the key was for the clips. `by_mouse`: no keyboard focus was showing. `again`: the key is being held.
  bool on_key(UINT vk, bool by_mouse, bool again);
  void hover(panel::CtlRef t);  // the mouse moved to `t`
  bool scrolls(int x, int y, const panel::Metrics& m) const;  // the wheel belongs to a list of clips there
  void scroll(int x, int y, const panel::Metrics& m, int notches);
  bool dragging() const { return drag_ != Drag::None; }
  void drag(int x, int y);
  void end_drag();
  void open_last();        // the newest clip, on the page that is shown
  void close_clip();       // back to where it was opened
  void set_large(bool on);  // the open clip fills the monitor, or its place again
  // The last clip's tools: a row of their lists, or `delta` choices on.
  void pick_shape(CropShape s);
  void pick_size(SaveSize s);
  void step_shape(int delta);
  void step_size(int delta);
  void toggle_track(int row);
  void forget_question();  // SURE? and a warning go
  void mouse_on(int ctl);  // pressed: a question that is not about it goes

 private:
  struct Scan;
  struct Quiet;
  enum class Drag { None, Seek, From, To, Box, Corner, Bytes, Strip };

  void redraw() const;
  void take_pictures();
  void on_scan();
  void on_player();
  void open(const ClipFile& c, panel::Page from);
  void begin(const ClipFile& file);
  void hide();  // the last clip, for the picture and its buttons
  bool on_picture() const { return v_.shown.open && v_.page != panel::Page::Clips; }  // it is the last clip, on another page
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
  bool follows() const { return drag_ != Drag::Seek && drag_ != Drag::From && drag_ != Drag::To; }  // at_ms is the player's
  bool unsaved() const;
  void edited();       // the edits changed: shows them
  void play_range();   // the player keeps to the trim
  void move_handle(bool end, int64_t ms);
  bool on_bar(int x, int y, const panel::Metrics& m) const;  // the wheel zooms there
  void show_bar(BarRange r);
  void follow();  // the bar shows where the clip is, from now on
  void jump(int64_t ms);
  void start_drag(Drag d, int x, int y);
  void save();
  void copy();  // the clip, or what its edits make of it: that is saved first
  void put_on_clipboard(const std::wstring& path, const wchar_t* done);
  void say(const wchar_t* text);  // on the top line, for a moment
  void undo();
  void watch();  // the clip being saved

  panel::View& v_;
  HWND hwnd_ = nullptr;
  float scale_ = 1.0f;
  std::wstring dir_;
  std::function<void(panel::Page, bool)> show_page_;
  std::function<void()> fit_window_;
  bool was_large_ = false;  // what the window was last fitted for
  std::shared_ptr<Scan> scan_;    // running; null: none
  std::shared_ptr<Quiet> quiet_;  // looks for silent tracks of the open clip
  std::unique_ptr<ClipPictures> pictures_;
  std::unique_ptr<ClipPlayer> player_, preview_;
  std::unique_ptr<SessionHold> hold_;  // the open session: not deleted to make room
  panel::Page from_ = panel::Page::Clips;  // where the open clip was opened
  panel::CtlRef under_;                    // the mouse
  Drag drag_ = Drag::None;
  bool resume_ = false;
  bool follow_ = true;  // the bar goes along with what plays
  int64_t held_moment_ = -1;  // the one whose cross was pressed, until the mouse moves off
  std::wstring copy_next_;    // the clip being saved whose new one goes on the clipboard
  int corner_ = 0, grab_x_ = 0, grab_y_ = 0;  // where the box was taken, and the box then
  RectI grabbed_{};
  ExportWatch export_;
  std::wstring leave_to_;  // what the question was about
  ULONGLONG asked_ = 0;  // GetTickCount64 when SURE? came up
  bool asked_by_key_ = false;
  std::wstring previewed_;   // the file under the mouse that plays
  bool deleting_ = false;    // Windows may ask something meanwhile
};

}  // namespace javil
