// Settings page — volume, brightness, minimum brightness, sound, snooze, and time format.
#ifndef UNIT_TEST

#include "ui.h"
#include "ui_theme.h"
#include "alarmclock.h"
#include "lvgl.h"
#include <cstdio>

namespace alarmclock {

// Forward declaration.
const UiCallbacks &ui_get_callbacks();

// ---------------------------------------------------------------------------
// Static widgets.
// ---------------------------------------------------------------------------
static lv_obj_t *volume_slider_ = nullptr;
static lv_obj_t *volume_label_ = nullptr;
static lv_obj_t *brightness_slider_ = nullptr;
static lv_obj_t *brightness_label_ = nullptr;
static lv_obj_t *min_brightness_slider_ = nullptr;
static lv_obj_t *min_brightness_label_ = nullptr;
static lv_obj_t *sound_dropdown_ = nullptr;
static lv_obj_t *snooze_btns_[kSnoozeDurationOptionCount] = {};
static lv_obj_t *pre_alarm_btns_[kPreAlarmOptionCount] = {};
static lv_obj_t *time_format_switch_ = nullptr;
static lv_obj_t *time_format_label_ = nullptr;

// Track currently selected indices for button-row styling.
static uint8_t snooze_selected_ = 1;
static uint8_t pre_alarm_selected_ = 1;

static constexpr int16_t kControlGestureThresholdPx = 10;
static constexpr int16_t kSliderHeight = 32;
// The knob overhangs the slider's right end at 100%, so the label needs more
// room than a plain gap.
static constexpr int16_t kSliderLabelGap = 40;

struct ControlGestureState {
  lv_point_t press_point = {};
  int32_t initial_value = 0;
  bool vertical_scroll = false;
};

static ControlGestureState volume_gesture_;
static ControlGestureState brightness_gesture_;
static ControlGestureState min_brightness_gesture_;

// Height of the fixed header strip at the top of the page.
// Snooze button labels.
static const char *kSnoozeLabels[kSnoozeDurationOptionCount] = {
    "5 min", "9 min", "10 min", "15 min"};

// Pre-alarm button labels.
static const char *kPreAlarmLabels[kPreAlarmOptionCount] = {
    "Off", "5 min", "10 min", "15 min"};

// ---------------------------------------------------------------------------
// Helpers for button-row selection styling.
// ---------------------------------------------------------------------------
static void style_option_btn(lv_obj_t *btn, bool selected) {
  if (selected) {
    lv_obj_set_style_bg_color(btn, lv_color_hex(theme::kColorAccent), 0);
  } else {
    lv_obj_set_style_bg_color(btn, lv_color_hex(theme::kColorMuted), 0);
  }
}

static void update_snooze_btn_styles() {
  for (uint8_t i = 0; i < kSnoozeDurationOptionCount; ++i) {
    if (snooze_btns_[i]) {
      style_option_btn(snooze_btns_[i], i == snooze_selected_);
    }
  }
}

static void update_pre_alarm_btn_styles() {
  for (uint8_t i = 0; i < kPreAlarmOptionCount; ++i) {
    if (pre_alarm_btns_[i]) {
      style_option_btn(pre_alarm_btns_[i], i == pre_alarm_selected_);
    }
  }
}

// ---------------------------------------------------------------------------
// Event handlers.
// ---------------------------------------------------------------------------
static bool point_from_event(lv_event_t *e, lv_point_t *out_point) {
  lv_indev_t *indev = lv_event_get_indev(e);
  if (indev == nullptr || out_point == nullptr) {
    return false;
  }
  lv_indev_get_point(indev, out_point);
  return true;
}

static void update_percentage_label(lv_obj_t *label, int32_t value) {
  if (label == nullptr) {
    return;
  }
  char buf[8];
  snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(value));
  lv_label_set_text(label, buf);
}

static void control_pressed_cb(lv_event_t *e) {
  lv_obj_t *control = static_cast<lv_obj_t *>(lv_event_get_target(e));
  ControlGestureState *state =
      static_cast<ControlGestureState *>(lv_event_get_user_data(e));
  if (state == nullptr || !point_from_event(e, &state->press_point)) {
    return;
  }
  state->vertical_scroll = false;
  if (control == volume_slider_ || control == brightness_slider_ ||
      control == min_brightness_slider_) {
    state->initial_value = lv_slider_get_value(control);
  }
}

static void control_pressing_cb(lv_event_t *e) {
  ControlGestureState *state =
      static_cast<ControlGestureState *>(lv_event_get_user_data(e));
  if (state == nullptr || state->vertical_scroll) {
    return;
  }

  lv_point_t point;
  if (!point_from_event(e, &point)) {
    return;
  }
  int16_t dx = point.x - state->press_point.x;
  int16_t dy = point.y - state->press_point.y;
  if (dx < 0) {
    dx = -dx;
  }
  if (dy < 0) {
    dy = -dy;
  }
  if (dy >= kControlGestureThresholdPx && dy > dx) {
    state->vertical_scroll = true;
  }
}

static void control_released_cb(lv_event_t *e) {
  lv_obj_t *control = static_cast<lv_obj_t *>(lv_event_get_target(e));
  ControlGestureState *state =
      static_cast<ControlGestureState *>(lv_event_get_user_data(e));
  if (state == nullptr) {
    return;
  }
  if (state->vertical_scroll) {
    lv_slider_set_value(control, state->initial_value, LV_ANIM_OFF);
    if (control == volume_slider_) {
      update_percentage_label(volume_label_, state->initial_value);
    } else if (control == brightness_slider_) {
      update_percentage_label(brightness_label_, state->initial_value);
    } else if (control == min_brightness_slider_) {
      update_percentage_label(min_brightness_label_, state->initial_value);
    }
    state->vertical_scroll = false;
    return;
  }

  const float value =
      static_cast<float>(lv_slider_get_value(control)) / 100.0f;
  const auto &cb = ui_get_callbacks();
  if (control == volume_slider_ && cb.on_volume_change) {
    cb.on_volume_change(value);
  } else if (control == brightness_slider_ && cb.on_brightness_change) {
    cb.on_brightness_change(value);
  } else if (control == min_brightness_slider_ &&
             cb.on_min_brightness_change) {
    cb.on_min_brightness_change(value);
  }
  state->vertical_scroll = false;
}

static void volume_slider_cb(lv_event_t *e) {
  if (volume_gesture_.vertical_scroll) {
    return;
  }
  lv_obj_t *slider = static_cast<lv_obj_t *>(lv_event_get_target(e));
  update_percentage_label(volume_label_, lv_slider_get_value(slider));
}

static void brightness_slider_cb(lv_event_t *e) {
  if (brightness_gesture_.vertical_scroll) {
    return;
  }
  lv_obj_t *slider = static_cast<lv_obj_t *>(lv_event_get_target(e));
  update_percentage_label(brightness_label_, lv_slider_get_value(slider));
}

static void min_brightness_slider_cb(lv_event_t *e) {
  if (min_brightness_gesture_.vertical_scroll) {
    return;
  }
  lv_obj_t *slider = static_cast<lv_obj_t *>(lv_event_get_target(e));
  update_percentage_label(min_brightness_label_,
                          lv_slider_get_value(slider));
}

static void sound_selection_cb(lv_event_t *e) {
  lv_obj_t *dropdown = static_cast<lv_obj_t *>(lv_event_get_target(e));
  uint16_t selected = lv_dropdown_get_selected(dropdown);
  const auto &cb = ui_get_callbacks();
  if (cb.on_sound_change) {
    cb.on_sound_change(static_cast<uint8_t>(selected));
  }
  if (cb.on_sound_preview) {
    cb.on_sound_preview(static_cast<uint8_t>(selected));
  }
}

static void snooze_btn_cb(lv_event_t *e) {
  uint8_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
  snooze_selected_ = index;
  update_snooze_btn_styles();
  const auto &cb = ui_get_callbacks();
  if (cb.on_snooze_duration_change) {
    cb.on_snooze_duration_change(index);
  }
}

static void time_format_switch_cb(lv_event_t *e) {
  lv_obj_t *sw = static_cast<lv_obj_t *>(lv_event_get_target(e));
  bool is_24h = lv_obj_has_state(sw, LV_STATE_CHECKED);
  if (time_format_label_) {
    lv_label_set_text(time_format_label_, is_24h ? "24h" : "12h");
  }
  const auto &cb = ui_get_callbacks();
  if (cb.on_time_format_change) {
    cb.on_time_format_change(is_24h);
  }
}

static void pre_alarm_btn_cb(lv_event_t *e) {
  uint8_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
  pre_alarm_selected_ = index;
  update_pre_alarm_btn_styles();
  const auto &cb = ui_get_callbacks();
  if (cb.on_pre_alarm_change) {
    cb.on_pre_alarm_change(index);
  }
}

// ---------------------------------------------------------------------------
// Helper: create a transparent, borderless, non-scrollable row container.
// ---------------------------------------------------------------------------
static lv_obj_t *create_row(lv_obj_t *parent, int16_t width, int16_t height) {
  lv_obj_t *row = lv_obj_create(parent);
  lv_obj_set_size(row, width, height);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);
  lv_obj_set_style_pad_all(row, 0, 0);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
  return row;
}

// ---------------------------------------------------------------------------
// Build the settings page.
// ---------------------------------------------------------------------------
void ui_build_settings_page(lv_obj_t *page) {
  // Layout: page is a flex column with a fixed header plus a scrollable body,
  // mirroring the alarm page so the home button never scrolls out of reach.
  lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(page, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_all(page, 0, 0);
  lv_obj_clear_flag(page, LV_OBJ_FLAG_SCROLLABLE);

  ui_create_page_header(page, "Settings");

  // --- Scrollable body ---
  lv_obj_t *parent = lv_obj_create(page);
  lv_obj_set_size(parent, theme::kScreenWidth,
                  theme::kScreenHeight - theme::kPageHeaderHeight);
  lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_bg_color(parent, lv_color_hex(theme::kColorBackground), 0);
  lv_obj_set_style_border_width(parent, 0, 0);
  lv_obj_set_style_radius(parent, 0, 0);
  lv_obj_set_style_pad_top(parent, 10, 0);
  lv_obj_set_style_pad_bottom(parent, 30, 0);
  lv_obj_set_style_pad_row(parent, 10, 0);
  lv_obj_add_flag(parent, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(parent, LV_DIR_VER);
  // Keep the edge fixed while retaining LVGL's native momentum for flicks.
  lv_obj_clear_flag(parent, LV_OBJ_FLAG_SCROLL_ELASTIC);
  lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_AUTO);

  // --- Volume section ---
  lv_obj_t *vol_title = lv_label_create(parent);
  lv_obj_set_style_text_font(vol_title, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(vol_title, lv_color_hex(theme::kColorSecondary), 0);
  lv_label_set_text(vol_title, "Volume");
  lv_obj_set_width(vol_title, theme::kScreenWidth - 60);

  lv_obj_t *vol_row = create_row(parent, theme::kScreenWidth - 60, 56);
  lv_obj_set_flex_align(vol_row, LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(vol_row, kSliderLabelGap, 0);

  volume_slider_ = lv_slider_create(vol_row);
  lv_obj_set_width(volume_slider_, theme::kScreenWidth - 300);
  lv_obj_set_height(volume_slider_, kSliderHeight);
  lv_slider_set_range(volume_slider_, 0, 100);
  lv_slider_set_value(volume_slider_, 50, LV_ANIM_OFF);
  lv_obj_add_flag(volume_slider_, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
  lv_obj_add_event_cb(volume_slider_, control_pressed_cb, LV_EVENT_PRESSED,
                      &volume_gesture_);
  lv_obj_add_event_cb(volume_slider_, control_pressing_cb, LV_EVENT_PRESSING,
                      &volume_gesture_);
  lv_obj_add_event_cb(volume_slider_, control_released_cb, LV_EVENT_RELEASED,
                      &volume_gesture_);
  lv_obj_set_style_bg_color(volume_slider_, lv_color_hex(theme::kColorMuted), LV_PART_MAIN);
  lv_obj_set_style_bg_color(volume_slider_, lv_color_hex(theme::kColorAccent), LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(volume_slider_, lv_color_hex(theme::kColorPrimary), LV_PART_KNOB);
  lv_obj_set_style_outline_width(volume_slider_, 0, LV_PART_MAIN);
  lv_obj_add_event_cb(volume_slider_, volume_slider_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_set_style_pad_all(volume_slider_, 4, LV_PART_KNOB);

  volume_label_ = lv_label_create(vol_row);
  lv_obj_set_style_text_font(volume_label_, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(volume_label_, lv_color_hex(theme::kColorPrimary), 0);
  lv_label_set_text(volume_label_, "50%");
  lv_obj_set_style_min_width(volume_label_, 80, 0);

  // --- Brightness section ---
  lv_obj_t *bright_title = lv_label_create(parent);
  lv_obj_set_style_text_font(bright_title, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(bright_title, lv_color_hex(theme::kColorSecondary), 0);
  lv_label_set_text(bright_title, "Brightness");
  lv_obj_set_width(bright_title, theme::kScreenWidth - 60);

  lv_obj_t *bright_row = create_row(parent, theme::kScreenWidth - 60, 56);
  lv_obj_set_flex_align(bright_row, LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(bright_row, kSliderLabelGap, 0);

  brightness_slider_ = lv_slider_create(bright_row);
  lv_obj_set_width(brightness_slider_, theme::kScreenWidth - 300);
  lv_obj_set_height(brightness_slider_, kSliderHeight);
  lv_slider_set_range(brightness_slider_, 0, 100);
  lv_slider_set_value(brightness_slider_, 50, LV_ANIM_OFF);
  lv_obj_add_flag(brightness_slider_, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
  lv_obj_add_event_cb(brightness_slider_, control_pressed_cb, LV_EVENT_PRESSED,
                      &brightness_gesture_);
  lv_obj_add_event_cb(brightness_slider_, control_pressing_cb, LV_EVENT_PRESSING,
                      &brightness_gesture_);
  lv_obj_add_event_cb(brightness_slider_, control_released_cb, LV_EVENT_RELEASED,
                      &brightness_gesture_);
  lv_obj_set_style_bg_color(brightness_slider_, lv_color_hex(theme::kColorMuted), LV_PART_MAIN);
  lv_obj_set_style_bg_color(brightness_slider_, lv_color_hex(theme::kColorAccent), LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(brightness_slider_, lv_color_hex(theme::kColorPrimary), LV_PART_KNOB);
  lv_obj_set_style_outline_width(brightness_slider_, 0, LV_PART_MAIN);
  lv_obj_add_event_cb(brightness_slider_, brightness_slider_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_set_style_pad_all(brightness_slider_, 4, LV_PART_KNOB);

  brightness_label_ = lv_label_create(bright_row);
  lv_obj_set_style_text_font(brightness_label_, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(brightness_label_, lv_color_hex(theme::kColorPrimary), 0);
  lv_label_set_text(brightness_label_, "50%");
  lv_obj_set_style_min_width(brightness_label_, 80, 0);

  // --- Minimum brightness section ---
  lv_obj_t *min_title = lv_label_create(parent);
  lv_obj_set_style_text_font(min_title, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(min_title,
                              lv_color_hex(theme::kColorSecondary), 0);
  lv_label_set_text(min_title, "Minimum Brightness");
  lv_obj_set_width(min_title, theme::kScreenWidth - 60);

  lv_obj_t *min_row = create_row(parent, theme::kScreenWidth - 60, 56);
  lv_obj_set_flex_align(min_row, LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(min_row, kSliderLabelGap, 0);

  min_brightness_slider_ = lv_slider_create(min_row);
  lv_obj_set_width(min_brightness_slider_, theme::kScreenWidth - 300);
  lv_obj_set_height(min_brightness_slider_, kSliderHeight);
  lv_slider_set_range(min_brightness_slider_, 0, 100);
  lv_slider_set_value(min_brightness_slider_, 5, LV_ANIM_OFF);
  lv_obj_add_flag(min_brightness_slider_, LV_OBJ_FLAG_SCROLL_CHAIN_VER);
  lv_obj_add_event_cb(min_brightness_slider_, control_pressed_cb,
                      LV_EVENT_PRESSED, &min_brightness_gesture_);
  lv_obj_add_event_cb(min_brightness_slider_, control_pressing_cb,
                      LV_EVENT_PRESSING, &min_brightness_gesture_);
  lv_obj_add_event_cb(min_brightness_slider_, control_released_cb,
                      LV_EVENT_RELEASED, &min_brightness_gesture_);
  lv_obj_set_style_bg_color(min_brightness_slider_,
                            lv_color_hex(theme::kColorMuted), LV_PART_MAIN);
  lv_obj_set_style_bg_color(min_brightness_slider_,
                            lv_color_hex(theme::kColorAccent),
                            LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(min_brightness_slider_,
                            lv_color_hex(theme::kColorPrimary), LV_PART_KNOB);
  lv_obj_set_style_outline_width(min_brightness_slider_, 0, LV_PART_MAIN);
  lv_obj_add_event_cb(min_brightness_slider_, min_brightness_slider_cb,
                      LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_set_style_pad_all(min_brightness_slider_, 4, LV_PART_KNOB);

  min_brightness_label_ = lv_label_create(min_row);
  lv_obj_set_style_text_font(min_brightness_label_, &lv_font_montserrat_28,
                             0);
  lv_obj_set_style_text_color(min_brightness_label_,
                              lv_color_hex(theme::kColorPrimary), 0);
  lv_label_set_text(min_brightness_label_, "5%");
  lv_obj_set_style_min_width(min_brightness_label_, 80, 0);

  // --- Alarm sound section ---
  lv_obj_t *sound_title = lv_label_create(parent);
  lv_obj_set_style_text_font(sound_title, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(sound_title, lv_color_hex(theme::kColorSecondary), 0);
  lv_label_set_text(sound_title, "Alarm Sound");
  lv_obj_set_width(sound_title, theme::kScreenWidth - 60);

  // Build dropdown options string from the YAML-configured sound catalog.
  static char sound_options[256];
  size_t offset = 0;
  for (uint8_t i = 0; i < alarm_sound_count(); ++i) {
    if (i > 0 && offset < sizeof(sound_options) - 1) {
      sound_options[offset++] = '\n';
    }
    const std::string &name = alarm_sound_at(i).name;
    size_t name_len = name.size();
    if (offset + name_len < sizeof(sound_options) - 1) {
      memcpy(&sound_options[offset], name.data(), name_len);
      offset += name_len;
    }
  }
  sound_options[offset] = '\0';

  sound_dropdown_ = lv_dropdown_create(parent);
  lv_dropdown_set_options(sound_dropdown_, sound_options);
  lv_obj_set_width(sound_dropdown_, theme::kScreenWidth - 60);
  lv_obj_set_style_text_font(sound_dropdown_, &lv_font_montserrat_24, 0);
  lv_obj_set_style_outline_width(sound_dropdown_, 0, LV_PART_MAIN);
  lv_obj_clear_flag(sound_dropdown_, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
  lv_obj_add_event_cb(sound_dropdown_, sound_selection_cb,
                      LV_EVENT_VALUE_CHANGED, nullptr);

  // --- Snooze duration section (4 buttons in a row) ---
  lv_obj_t *snooze_title = lv_label_create(parent);
  lv_obj_set_style_text_font(snooze_title, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(snooze_title, lv_color_hex(theme::kColorSecondary), 0);
  lv_label_set_text(snooze_title, "Snooze Duration");
  lv_obj_set_width(snooze_title, theme::kScreenWidth - 60);

  lv_obj_t *snooze_row = create_row(parent, theme::kScreenWidth - 60, 60);
  lv_obj_set_style_pad_column(snooze_row, 10, 0);
  lv_obj_set_flex_align(snooze_row, LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  for (uint8_t i = 0; i < kSnoozeDurationOptionCount; ++i) {
    snooze_btns_[i] = lv_button_create(snooze_row);
    lv_obj_set_size(snooze_btns_[i], 160, 56);
    lv_obj_set_style_radius(snooze_btns_[i], 8, 0);
    // Without this LVGL scrolls the page to "reveal" the pressed button,
    // shifting content out from under the finger.
    lv_obj_clear_flag(snooze_btns_[i], LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_add_event_cb(snooze_btns_[i], snooze_btn_cb, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(static_cast<uintptr_t>(i)));

    lv_obj_t *label = lv_label_create(snooze_btns_[i]);
    lv_obj_center(label);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(theme::kColorPrimary), 0);
    lv_label_set_text(label, kSnoozeLabels[i]);
  }
  update_snooze_btn_styles();

  // --- Pre-alarm notification section (4 buttons in a row) ---
  lv_obj_t *pre_alarm_title = lv_label_create(parent);
  lv_obj_set_style_text_font(pre_alarm_title, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(pre_alarm_title, lv_color_hex(theme::kColorSecondary), 0);
  lv_label_set_text(pre_alarm_title, "Pre-alarm Alert");
  lv_obj_set_width(pre_alarm_title, theme::kScreenWidth - 60);

  lv_obj_t *pre_alarm_row = create_row(parent, theme::kScreenWidth - 60, 60);
  lv_obj_set_style_pad_column(pre_alarm_row, 10, 0);
  lv_obj_set_flex_align(pre_alarm_row, LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  for (uint8_t i = 0; i < kPreAlarmOptionCount; ++i) {
    pre_alarm_btns_[i] = lv_button_create(pre_alarm_row);
    lv_obj_set_size(pre_alarm_btns_[i], 160, 56);
    lv_obj_set_style_radius(pre_alarm_btns_[i], 8, 0);
    lv_obj_clear_flag(pre_alarm_btns_[i], LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_add_event_cb(pre_alarm_btns_[i], pre_alarm_btn_cb, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(static_cast<uintptr_t>(i)));

    lv_obj_t *label = lv_label_create(pre_alarm_btns_[i]);
    lv_obj_center(label);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(theme::kColorPrimary), 0);
    lv_label_set_text(label, kPreAlarmLabels[i]);
  }

  // --- 12/24 hour format toggle ---
  lv_obj_t *format_row = create_row(parent, theme::kScreenWidth - 60, 56);
  lv_obj_set_flex_align(format_row, LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(format_row, 15, 0);

  lv_obj_t *format_title = lv_label_create(format_row);
  lv_obj_set_style_text_font(format_title, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(format_title, lv_color_hex(theme::kColorSecondary), 0);
  lv_label_set_text(format_title, "Time Format");

  time_format_switch_ = lv_switch_create(format_row);
  lv_obj_set_size(time_format_switch_, 70, 40);
  lv_obj_set_style_bg_color(time_format_switch_, lv_color_hex(theme::kColorMuted), LV_PART_MAIN);
  lv_obj_set_style_bg_color(time_format_switch_, lv_color_hex(theme::kColorAccent),
                            static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | LV_STATE_CHECKED);
  lv_obj_add_event_cb(time_format_switch_, time_format_switch_cb, LV_EVENT_VALUE_CHANGED, nullptr);

  time_format_label_ = lv_label_create(format_row);
  lv_obj_set_style_text_font(time_format_label_, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(time_format_label_, lv_color_hex(theme::kColorPrimary), 0);
  lv_label_set_text(time_format_label_, "12h");

  update_pre_alarm_btn_styles();
}

// ---------------------------------------------------------------------------
// Public update functions.
// ---------------------------------------------------------------------------
void ui_update_volume(float volume) {
  if (volume_slider_) {
    lv_slider_set_value(volume_slider_, static_cast<int32_t>(volume * 100), LV_ANIM_OFF);
  }
  if (volume_label_) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(volume * 100));
    lv_label_set_text(volume_label_, buf);
  }
}

void ui_update_brightness(float brightness) {
  if (brightness_slider_) {
    lv_slider_set_value(brightness_slider_, static_cast<int32_t>(brightness * 100), LV_ANIM_OFF);
  }
  if (brightness_label_) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(brightness * 100));
    lv_label_set_text(brightness_label_, buf);
  }
}

void ui_update_min_brightness(float brightness_fraction) {
  if (min_brightness_slider_) {
    lv_slider_set_value(min_brightness_slider_,
                        static_cast<int32_t>(brightness_fraction * 100),
                        LV_ANIM_OFF);
  }
  if (min_brightness_label_) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%d%%",
             static_cast<int>(brightness_fraction * 100));
    lv_label_set_text(min_brightness_label_, buf);
  }
}

void ui_update_sound_selection(uint8_t sound_index) {
  if (sound_dropdown_) {
    if (sound_index >= alarm_sound_count()) {
      sound_index = 0;
    }
    lv_dropdown_set_selected(sound_dropdown_, sound_index);
  }
}

void ui_update_snooze_selection(uint8_t option_index) {
  if (option_index >= kSnoozeDurationOptionCount) {
    option_index = 1;  // default: 9 min
  }
  snooze_selected_ = option_index;
  update_snooze_btn_styles();
}

void ui_update_time_format(bool time_format_24h) {
  if (time_format_switch_) {
    if (time_format_24h) {
      lv_obj_add_state(time_format_switch_, LV_STATE_CHECKED);
    } else {
      lv_obj_clear_state(time_format_switch_, LV_STATE_CHECKED);
    }
  }
  if (time_format_label_) {
    lv_label_set_text(time_format_label_, time_format_24h ? "24h" : "12h");
  }
}

void ui_update_pre_alarm_selection(uint8_t option_index) {
  if (option_index >= kPreAlarmOptionCount) {
    option_index = 1;  // default: 5 min
  }
  pre_alarm_selected_ = option_index;
  update_pre_alarm_btn_styles();
}

}  // namespace alarmclock

#endif  // UNIT_TEST
