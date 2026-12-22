#include <algorithm>
#include <set>

#include "check.h"
#include "core/settings_ctl.h"
#include "core/widgets_logic.h"

using namespace javil;

namespace {

const std::vector<int> kFps{24, 30, 60, 120};

SettingsLayout layout_for(uint32_t open) { return settings_layout(kFps, kPickerLabelChars, open); }
uint32_t all_but(int card) { return kAllCardsOpen & ~card_bit(card); }
bool inside(RectI in, RectI out) { return in.l >= out.l && in.t >= out.t && in.r <= out.r && in.b <= out.b; }
bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

// Every kind of rect: all four stepper/list/encoder shapes, so a missing control shows up in at least one.
std::vector<CtlRect> all_rects(const SettingsLayout& l, bool advanced) { return control_rects(l, true, kReplayListRows, advanced, ReplayMode::Games); }

}  // namespace

TEST(ctl_every_stop_belongs_to_a_card_or_is_below_them) {
  for (int c = 0; c <= kCtlSoundLast; ++c) CHECK(ctl_card(c) >= 0 && ctl_card(c) < kCardCount);
  for (int c : {int(kCtlAdvanced), int(kCtlEncoder), int(kCtlClose), -1, 1000}) CHECK_EQ(ctl_card(c), -1);
  int prev = 0;
  for (int c = 0; c <= kCtlSoundLast; ++c) {  // cards run in order, each starting at its legend
    CHECK(ctl_card(c) >= prev);
    prev = ctl_card(c);
  }
  for (int k = 0; k < kCardCount; ++k) {
    CHECK_EQ(fold_card(fold_ctl(k)), k);
    CHECK_EQ(ctl_card(fold_ctl(k)), k);
    if (k) CHECK_EQ(ctl_card(fold_ctl(k) - 1), k - 1);  // the stop before a legend is the card above's
  }
  CHECK_EQ(ctl_card(kCtlReplayCamera), int(kCardReplay));
  CHECK_EQ(ctl_card(kCtlReplayRefresh), int(kCardReplay));
  CHECK_EQ(ctl_card(kCtlSkipIntro), int(kCardGeneral));
  CHECK_EQ(ctl_card(kCtlSeparateTracks), int(kCardAudio));
  CHECK_EQ(ctl_card(kCtlKey0 + kHotkeyActionCount - 1), int(kCardKeybinds));
  CHECK_EQ(ctl_card(kCtlSound0), int(kCardSounds));
  CHECK_EQ(fold_card(kCtlMic), -1);
}

TEST(ctl_noise_and_listen_follow_the_microphone) {
  const auto stops = settings_focus_stops(kAllCardsOpen, false, false, false, ReplayMode::Games);
  const auto at = std::find(stops.begin(), stops.end(), int(kCtlMicDevice));
  CHECK(stops.end() - at > 3 && at[1] == kCtlNoise && at[2] == kCtlListen && at[3] == kCtlAppSound);
}

TEST(ctl_every_control_has_a_click_target) {
  const SettingsLayout l = layout_for(kAllCardsOpen);
  std::set<int> seen;
  for (bool adv : {false, true})
    for (const CtlRect& c : all_rects(l, adv)) seen.insert(c.ref.ctl);
  for (int c = 0; c < kCtlClose; ++c) CHECK(seen.count(c) == 1);  // the close button is in the title strip
}

TEST(ctl_every_control_sits_in_its_own_card) {
  const SettingsLayout l = layout_for(kAllCardsOpen);
  for (bool adv : {false, true})
    for (const CtlRect& c : all_rects(l, adv)) {
      const int card = ctl_card(c.ref.ctl);
      if (card < 0) continue;  // the rows under the cards
      if (fold_card(c.ref.ctl) >= 0) CHECK(c.rect == l.cards[size_t(card)].bar);
      else CHECK(inside(c.rect, l.cards[size_t(card)].frame));
    }
}

TEST(ctl_legend_bar_spans_the_card) {
  const SettingsLayout l = layout_for(kAllCardsOpen);
  for (const SettingsCard& c : l.cards) {
    CHECK_EQ(c.bar.l, c.frame.l);
    CHECK_EQ(c.bar.r, c.frame.r);
    CHECK(inside(c.legend, c.bar));
    CHECK(c.bar.h() >= 20);
  }
  for (const CtlRect& c : all_rects(l, false)) {
    if (fold_card(c.ref.ctl) >= 0) continue;
    for (const SettingsCard& card : l.cards)
      CHECK(!(c.rect.l < card.bar.r && card.bar.l < c.rect.r && c.rect.t < card.bar.b && card.bar.t < c.rect.b));
  }
  // A click at the bar's far ends, outside the title text, folds that card.
  for (int k = 0; k < kCardCount; ++k) {
    const SettingsCard& c = l.cards[size_t(k)];
    const auto rects = all_rects(l, false);
    CHECK_EQ(hit_control(rects, c.bar.l, c.bar.t + 3).ctl, fold_ctl(k));
    CHECK_EQ(hit_control(rects, c.bar.r - 1, c.bar.b - 1).ctl, fold_ctl(k));
  }
}

TEST(ctl_folded_card_leaves_nothing_reachable) {
  const SettingsLayout full = layout_for(kAllCardsOpen);
  for (int k = 0; k < kCardCount; ++k) {
    const SettingsLayout f = layout_for(all_but(k));
    for (bool adv : {false, true}) {
      const auto rects = all_rects(f, adv);
      // No target of the card but its legend.
      for (const CtlRect& c : rects)
        if (ctl_card(c.ref.ctl) == k) CHECK_EQ(c.ref.ctl, fold_ctl(k));
      // Tab stops: the legend stays, nothing else of the card.
      for (bool custom : {false, true})
        for (bool rows : {false, true}) {
          const auto stops = settings_focus_stops(all_but(k), custom, rows, adv, ReplayMode::Games);
          CHECK(has(stops, fold_ctl(k)));
          for (int s : stops)
            if (ctl_card(s) == k) CHECK_EQ(s, fold_ctl(k));
          for (int j = 0; j < kCardCount; ++j) CHECK(has(stops, fold_ctl(j)));
        }
      // A click anywhere in a control's old rect never reaches that card's controls.
      for (const CtlRect& old : all_rects(full, adv)) {
        if (ctl_card(old.ref.ctl) != k || fold_card(old.ref.ctl) >= 0) continue;
        const int xs[3] = {old.rect.l, (old.rect.l + old.rect.r) / 2, old.rect.r - 1};
        const int ys[3] = {old.rect.t, (old.rect.t + old.rect.b) / 2, old.rect.b - 1};
        for (int x : xs)
          for (int y : ys) {
            const CtlRef hit = hit_control(rects, x, y);
            if (hit.ctl >= 0 && ctl_card(hit.ctl) == k) CHECK_EQ(hit.ctl, fold_ctl(k));  // only its own bar, never a control
          }
      }
    }
  }
}

TEST(ctl_every_open_mask_reaches_only_open_cards) {
  for (uint32_t m = 0; m <= kAllCardsOpen; ++m) {
    const SettingsLayout l = layout_for(m);
    for (bool adv : {false, true}) {
      for (const CtlRect& c : all_rects(l, adv)) {
        const int card = ctl_card(c.ref.ctl);
        CHECK(card < 0 || fold_card(c.ref.ctl) >= 0 || (m & card_bit(card)));
      }
      const auto stops = settings_focus_stops(m, true, true, adv, ReplayMode::Games);
      for (int s : stops) {
        const int card = ctl_card(s);
        CHECK(card < 0 || fold_card(s) >= 0 || (m & card_bit(card)));
      }
      CHECK_EQ(stops.back(), adv ? int(kCtlEncoder) : int(kCtlAdvanced));
    }
    // Open cards keep their controls as stops: every non-legend stop of an open card is there (but the [ X ] column).
    const auto stops = settings_focus_stops(m, true, true, false, ReplayMode::Games);
    for (int c = 0; c <= kCtlSoundLast; ++c) {
      const int card = ctl_card(c);
      if (c == kCtlReplayRemove || fold_card(c) >= 0) continue;
      CHECK_EQ(has(stops, c), (m & card_bit(card)) != 0);
    }
  }
}

TEST(ctl_conditional_stops) {
  const auto base = settings_focus_stops(kAllCardsOpen, false, false, false, ReplayMode::Games);
  CHECK(!has(base, kCtlReplayMinus) && !has(base, kCtlReplayPlus) && !has(base, kCtlReplayList));
  const auto more = settings_focus_stops(kAllCardsOpen, true, true, true, ReplayMode::Games);
  CHECK(has(more, kCtlReplayMinus) && has(more, kCtlReplayPlus) && has(more, kCtlReplayList));
  CHECK(!has(more, kCtlReplayRemove));
  CHECK(has(more, kCtlSkipIntro) && has(more, kCtlReplayCamera) && has(more, kCtlReplayRefresh));
  CHECK(has(more, kCtlEncoder) && !has(more, kCtlAdvanced));
  // Tab order: a legend comes before its card's controls.
  CHECK(std::find(more.begin(), more.end(), kCtlFoldAudio) < std::find(more.begin(), more.end(), kCtlMic));
  CHECK(std::find(more.begin(), more.end(), kCtlFoldGeneral) < std::find(more.begin(), more.end(), kCtlTheme));
}

TEST(desktop_mode_greys_the_games_list) {
  const SettingsLayout l = layout_for(kAllCardsOpen);
  const auto games = control_rects(l, true, kReplayListRows, false, ReplayMode::Games);
  const auto desk = control_rects(l, true, kReplayListRows, false, ReplayMode::Desktop);
  auto count = [](const std::vector<CtlRect>& v, int ctl) {
    int n = 0;
    for (const CtlRect& c : v) n += c.ref.ctl == ctl;
    return n;
  };
  CHECK_EQ(count(games, kCtlReplayMode), 3);
  CHECK_EQ(count(desk, kCtlReplayMode), 3);
  for (int ctl : {kCtlReplayRefresh, kCtlReplayAdd, kCtlReplayList, kCtlReplayRemove}) {
    CHECK(count(games, ctl) > 0);
    CHECK_EQ(count(desk, ctl), 0);
  }
  CHECK(count(desk, kCtlReplayMinutes) == 4 && count(desk, kCtlReplayMic) == 1 && count(desk, kCtlReplayCamera) == 1);
  // A click where the list was reaches nothing.
  const RectI row = l.replay_rows[0].row;
  CHECK_EQ(hit_control(desk, (row.l + row.r) / 2, (row.t + row.b) / 2).ctl, -1);
  CHECK_EQ(hit_control(desk, l.replay_add.l + 1, l.replay_add.t + 1).ctl, -1);
}

TEST(desktop_mode_focus_stops_skip_the_games_list) {
  const auto games = settings_focus_stops(kAllCardsOpen, false, true, false, ReplayMode::Games);
  const auto desk = settings_focus_stops(kAllCardsOpen, false, true, false, ReplayMode::Desktop);
  CHECK(has(games, kCtlReplayRefresh) && has(games, kCtlReplayAdd) && has(games, kCtlReplayList));
  CHECK(has(games, kCtlReplayMode) && has(desk, kCtlReplayMode));
  CHECK(!has(desk, kCtlReplayRefresh) && !has(desk, kCtlReplayAdd) && !has(desk, kCtlReplayList));
  CHECK(has(desk, kCtlReplayCamera) && has(desk, kCtlKey0));
}

TEST(auto_mode_keeps_the_games_list_live) {
  const SettingsLayout l = layout_for(kAllCardsOpen);
  const auto autom = control_rects(l, true, kReplayListRows, false, ReplayMode::Auto);
  const auto games = control_rects(l, true, kReplayListRows, false, ReplayMode::Games);
  CHECK_EQ(autom.size(), games.size());
  const auto stops = settings_focus_stops(kAllCardsOpen, false, true, false, ReplayMode::Auto);
  CHECK(has(stops, kCtlReplayRefresh) && has(stops, kCtlReplayAdd) && has(stops, kCtlReplayList));
  CHECK(stops == settings_focus_stops(kAllCardsOpen, false, true, false, ReplayMode::Games));
}

TEST(mode_radios_are_three_stops_of_one_control) {
  const SettingsLayout l = layout_for(kAllCardsOpen);
  const auto rects = control_rects(l, true, kReplayListRows, false, ReplayMode::Auto);
  int subs[3] = {-1, -1, -1}, n = 0;
  for (const CtlRect& c : rects)
    if (c.ref.ctl == kCtlReplayMode && n < 3) subs[n++] = c.ref.sub;
  CHECK(n == 3 && subs[0] == 0 && subs[1] == 1 && subs[2] == 2);
  const auto stops = settings_focus_stops(kAllCardsOpen, false, true, false, ReplayMode::Auto);
  int modes = 0;
  for (int c : stops) modes += c == kCtlReplayMode;
  CHECK_EQ(modes, 1);  // one stop; arrows move across the three
  CHECK_EQ(radio_move(2, 3, 1), 0);
  CHECK_EQ(radio_move(0, 3, -1), 2);
  CHECK_EQ(radio_move(1, 3, 1), 2);
}
