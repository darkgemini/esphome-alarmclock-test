// Alarm clock component implementation.
// This file is only compiled as part of the ESPHome build (not host-side tests).

#include "alarmclock.h"

#include <algorithm>
#include <cstring>

#ifndef UNIT_TEST

#include "esphome/core/log.h"
#include "esphome/core/application.h"
#include "esphome/components/rtttl/rtttl.h"
#include "esphome/components/speaker/speaker.h"
#include "esphome/components/api/api_server.h"

namespace alarmclock {

static const char *const TAG = "alarmclock";

// Pointer to the singleton component (used by UI callbacks).
static AlarmClockComponent *instance_ = nullptr;

// Clamps value into [lo, hi]; a NaN becomes lo and hi below lo is raised to lo.
static float clamp_to_limits(float value, float lo, float hi) {
  if (hi < lo) {
    hi = lo;
  }
  if (!(value > lo)) {
    return lo;
  }
  return value > hi ? hi : value;
}

// ---------------------------------------------------------------------------
// UI callback handlers (bridge UI events → component methods).
// ---------------------------------------------------------------------------
static void on_dismiss() {
  if (instance_) {
    instance_->dismiss_alarm();
  }
}

static void on_snooze() {
  if (instance_) {
    instance_->snooze_alarm();
  }
}

static void on_volume_change(float volume) {
  if (instance_) {
    instance_->set_volume(volume);
  }
}

static void on_brightness_change(float brightness) {
  if (instance_) {
    instance_->set_brightness(brightness);
  }
}

static void on_min_brightness_change(float brightness) {
  if (instance_) {
    instance_->set_min_brightness(brightness);
  }
}

static void on_alarm_add() {
  if (instance_) {
    instance_->add_alarm();
  }
}

static void on_alarm_toggle(uint8_t index, bool enabled) {
  if (instance_) {
    instance_->enable_alarm(index, enabled);
  }
}

static void on_alarm_save(uint8_t index, uint8_t hour, uint8_t minute,
                          uint8_t days_mask, const char *label) {
  if (instance_) {
    instance_->update_alarm(index, hour, minute, days_mask, label);
  }
}

static void on_sound_change(uint8_t sound_index) {
  if (instance_) {
    instance_->set_sound_index(sound_index);
  }
}

static void on_sound_preview(uint8_t sound_index) {
  if (instance_) {
    instance_->preview_sound(sound_index);
  }
}

static void on_sound_preview_cancel() {
  if (instance_) {
    instance_->cancel_sound_preview();
  }
}

static void on_snooze_duration_change(uint8_t option_index) {
  if (instance_) {
    instance_->set_snooze_duration_option(option_index);
  }
}

static void on_time_format_change(bool time_format_24h) {
  if (instance_) {
    instance_->set_time_format_24h(time_format_24h);
  }
}

static void on_pre_alarm_change(uint8_t option_index) {
  if (instance_) {
    instance_->set_pre_alarm_option(option_index);
  }
}

static void on_alarm_edit(uint8_t index) {
  if (instance_) {
    instance_->edit_alarm(index);
  }
}

static void on_alarm_delete(uint8_t index) {
  if (instance_) {
    instance_->delete_alarm(index);
  }
}

static void on_alarm_skip_toggle(uint8_t index, bool skip) {
  if (instance_) {
    instance_->set_alarm_skip_next(index, skip);
  }
}

static void on_control_press(uint8_t index) {
  if (instance_) {
    instance_->press_control_(index);
  }
}

static void on_control_brightness_change(uint8_t index, float brightness) {
  if (instance_) {
    instance_->set_control_brightness_(index, brightness);
  }
}

static void on_minisplit_power() {
  if (instance_) {
    instance_->toggle_minisplit_power_();
  }
}

static void on_minisplit_temperature_change(float delta) {
  if (instance_) {
    instance_->change_minisplit_temperature_(delta);
  }
}

static void on_minisplit_hvac_mode(const char *mode) {
  if (instance_) {
    instance_->set_minisplit_hvac_mode_(mode);
  }
}

static void on_minisplit_fan_mode(const char *mode) {
  if (instance_) {
    instance_->set_minisplit_fan_mode_(mode);
  }
}

static void on_minisplit_vane_step(bool horizontal, bool next) {
  if (instance_) {
    instance_->step_minisplit_vane_(horizontal, next);
  }
}

// ---------------------------------------------------------------------------
// Component lifecycle.
// ---------------------------------------------------------------------------

void AlarmClockComponent::setup() {
  ESP_LOGI(TAG, "AlarmClock component initializing...");
  instance_ = this;

  if (speaker_amp_mode_ == SpeakerAmpMode::kStc8Register) {
    this->write_byte(kStc8AudioShutdownRegister, 0);
  } else {
    const uint8_t speaker_enable = 248;
    this->write(&speaker_enable, 1);
  }

  if (backlight_mode_ == BacklightMode::kStc8Register) {
    this->write_byte(kStc8BacklightPowerRegister, 1);
  }

  if (!write_backlight_(1.0f)) {
    ESP_LOGW(TAG, "Failed to set backlight via I2C (address 0x%02X)",
             this->address_);
  } else {
    ESP_LOGI(TAG, "Backlight set to maximum brightness");
  }

  // Register UI callbacks.
  UiCallbacks cb = {};
  cb.on_alarm_dismiss = on_dismiss;
  cb.on_alarm_snooze = on_snooze;
  cb.on_volume_change = on_volume_change;
  cb.on_brightness_change = on_brightness_change;
  cb.on_min_brightness_change = on_min_brightness_change;
  cb.on_alarm_add = on_alarm_add;
  cb.on_alarm_toggle = on_alarm_toggle;
  cb.on_alarm_save = on_alarm_save;
  cb.on_alarm_edit = on_alarm_edit;
  cb.on_alarm_delete = on_alarm_delete;
  cb.on_alarm_skip_toggle = on_alarm_skip_toggle;
  cb.on_sound_change = on_sound_change;
  cb.on_sound_preview = on_sound_preview;
  cb.on_sound_preview_cancel = on_sound_preview_cancel;
  cb.on_snooze_duration_change = on_snooze_duration_change;
  cb.on_time_format_change = on_time_format_change;
  cb.on_pre_alarm_change = on_pre_alarm_change;
  cb.on_control_press = on_control_press;
  cb.on_control_brightness_change = on_control_brightness_change;
  cb.on_minisplit_power = on_minisplit_power;
  cb.on_minisplit_temperature_change = on_minisplit_temperature_change;
  cb.on_minisplit_hvac_mode = on_minisplit_hvac_mode;
  cb.on_minisplit_fan_mode = on_minisplit_fan_mode;
  cb.on_minisplit_vane_step = on_minisplit_vane_step;
  ui_set_callbacks(cb);

  ui_configure_optional_pages(controls_page_enabled_,
                              minisplit_page_enabled_);
  for (uint8_t i = 0; i < control_count_; ++i) {
    ui_add_control(i, controls_[i].type, controls_[i].name.c_str(),
                   controls_[i].entity_id.c_str());
  }
  const char *hvac_modes[theme::kMaxClimateOptions] = {};
  const char *fan_modes[theme::kMaxClimateOptions] = {};
  for (uint8_t i = 0; i < hvac_mode_count_; ++i) {
    hvac_modes[i] = hvac_modes_[i].c_str();
  }
  for (uint8_t i = 0; i < fan_mode_count_; ++i) {
    fan_modes[i] = fan_modes_[i].c_str();
  }
  ui_set_minisplit_options(
      hvac_modes, hvac_mode_count_, fan_modes, fan_mode_count_,
      min_temperature_, max_temperature_, temperature_step_,
      temperature_unit_.c_str());

  // Build the UI (LVGL must already be initialized by the lvgl: component).
  ui_init();
  setup_home_assistant_subscriptions_();

  // Initialize NVS and load persisted alarms + settings.
  storage_init();
  load_from_storage_();

  ESP_LOGI(TAG, "AlarmClock ready");
}

void AlarmClockComponent::add_control(uint8_t type, const std::string &name,
                                      const std::string &entity_id) {
  if (control_count_ >= theme::kMaxControls) {
    ESP_LOGE(TAG, "Ignoring control '%s': maximum is %u", name.c_str(),
             theme::kMaxControls);
    return;
  }
  auto &control = controls_[control_count_++];
  control.type = static_cast<UiControlType>(type);
  control.name = name;
  control.entity_id = entity_id;
}

void AlarmClockComponent::add_hvac_mode(const std::string &mode) {
  if (hvac_mode_count_ < theme::kMaxClimateOptions) {
    hvac_modes_[hvac_mode_count_++] = mode;
  }
}

void AlarmClockComponent::add_fan_mode(const std::string &mode) {
  if (fan_mode_count_ < theme::kMaxClimateOptions) {
    fan_modes_[fan_mode_count_++] = mode;
  }
}

static bool ha_state_available(::esphome::StringRef state) {
  return !state.empty() && state != "unknown" && state != "unavailable";
}

static float parse_ha_float(::esphome::StringRef state) {
  if (!ha_state_available(state)) {
    return NAN;
  }
  char *end = nullptr;
  float value = std::strtof(state.c_str(), &end);
  if (end == state.c_str() || *end != '\0' || !std::isfinite(value)) {
    return NAN;
  }
  return value;
}

void AlarmClockComponent::setup_home_assistant_subscriptions_() {
  if (controls_page_enabled_) {
    for (uint8_t i = 0; i < control_count_; ++i) {
      auto &control = controls_[i];
      if (control.type == UiControlType::kAction ||
          control.entity_id.empty()) {
        continue;
      }
      ::esphome::api::global_api_server->subscribe_home_assistant_state(
          control.entity_id, {},
          [this, i](::esphome::StringRef state) {
            this->on_control_state_(i, state);
          });
      if (control.type == UiControlType::kDimmer) {
        ::esphome::api::global_api_server->subscribe_home_assistant_state(
            control.entity_id, std::string("brightness"),
            [this, i](::esphome::StringRef state) {
              this->on_control_brightness_(i, state);
            });
      }
    }
  }

  if (!minisplit_page_enabled_) {
    return;
  }
  auto subscribe_climate_string =
      [this](const char *attribute, std::string *target) {
        ::esphome::api::global_api_server->subscribe_home_assistant_state(
            climate_entity_id_, std::string(attribute),
            [this, target](::esphome::StringRef state) {
              this->on_climate_string_state_(target, state);
            });
      };
  auto subscribe_climate_number = [this](const char *attribute,
                                         float *target) {
    ::esphome::api::global_api_server->subscribe_home_assistant_state(
        climate_entity_id_, std::string(attribute),
        [this, target](::esphome::StringRef state) {
          this->on_climate_number_state_(target, state);
        });
  };

  ::esphome::api::global_api_server->subscribe_home_assistant_state(
      climate_entity_id_, {},
      [this](::esphome::StringRef state) {
        climate_available_ = ha_state_available(state);
        climate_mode_ = climate_available_ ? state.str() : "";
        refresh_minisplit_ui_();
      });
  subscribe_climate_string("hvac_action", &climate_action_);
  subscribe_climate_string("fan_mode", &climate_fan_mode_);
  subscribe_climate_number("current_temperature",
                           &climate_current_temperature_);
  subscribe_climate_number("temperature", &climate_target_temperature_);

  ::esphome::api::global_api_server->subscribe_home_assistant_state(
      horizontal_vane_entity_id_, {},
      [this](::esphome::StringRef state) {
        horizontal_vane_state_ =
            ha_state_available(state) ? state.str() : "";
        refresh_minisplit_ui_();
      });
  ::esphome::api::global_api_server->subscribe_home_assistant_state(
      vertical_vane_entity_id_, {},
      [this](::esphome::StringRef state) {
        vertical_vane_state_ =
            ha_state_available(state) ? state.str() : "";
        refresh_minisplit_ui_();
      });
}

void AlarmClockComponent::on_control_state_(uint8_t index,
                                            ::esphome::StringRef state) {
  if (index >= control_count_) {
    return;
  }
  auto &control = controls_[index];
  control.available = ha_state_available(state);
  control.state = control.available ? state.str() : "";
  ui_update_control_state(index, control.state.c_str(), control.available);
}

void AlarmClockComponent::on_control_brightness_(
    uint8_t index, ::esphome::StringRef state) {
  if (index >= control_count_) {
    return;
  }
  auto &control = controls_[index];
  const float raw = parse_ha_float(state);
  control.brightness = std::isfinite(raw) ? raw / 255.0f : NAN;
  ui_update_control_brightness(index, control.brightness);
}

void AlarmClockComponent::on_climate_string_state_(
    std::string *target, ::esphome::StringRef state) {
  if (target == nullptr) {
    return;
  }
  *target = ha_state_available(state) ? state.str() : "";
  refresh_minisplit_ui_();
}

void AlarmClockComponent::on_climate_number_state_(
    float *target, ::esphome::StringRef state) {
  if (target == nullptr) {
    return;
  }
  *target = parse_ha_float(state);
  refresh_minisplit_ui_();
}

void AlarmClockComponent::refresh_minisplit_ui_() {
  ui_update_minisplit_state(
      climate_mode_.c_str(), climate_action_.c_str(),
      climate_current_temperature_, climate_target_temperature_,
      climate_fan_mode_.c_str(), horizontal_vane_state_.c_str(),
      vertical_vane_state_.c_str(), climate_available_);
}

void AlarmClockComponent::call_ha_action_(
    const std::string &action,
    const std::map<std::string, std::string> &data) {
  if (!this->is_connected()) {
    ESP_LOGW(TAG, "Cannot call %s: Home Assistant API is disconnected",
             action.c_str());
    return;
  }
  const auto entity = data.find("entity_id");
  // Home Assistant rejects these (raising a repair issue) unless the device
  // may perform actions (ESPHome integration > Configure), so log each call.
  ESP_LOGI(TAG, "Calling Home Assistant action %s on %s", action.c_str(),
           entity == data.end() ? "(no entity)" : entity->second.c_str());
  this->call_homeassistant_service(action, data);
}

void AlarmClockComponent::press_control_(uint8_t index) {
  if (index >= control_count_) {
    return;
  }
  auto &control = controls_[index];
  if (control.type == UiControlType::kAction) {
    control_action_triggers_[index].trigger();
    return;
  }
  if (!control.available) {
    ESP_LOGW(TAG, "Cannot toggle unavailable entity %s",
             control.entity_id.c_str());
    return;
  }
  call_ha_action_("homeassistant.toggle",
                  {{"entity_id", control.entity_id}});
}

void AlarmClockComponent::set_control_brightness_(uint8_t index,
                                                  float brightness) {
  if (index >= control_count_ ||
      controls_[index].type != UiControlType::kDimmer ||
      !controls_[index].available) {
    return;
  }
  brightness = std::max(0.0f, std::min(1.0f, brightness));
  char value[8];
  snprintf(value, sizeof(value), "%.0f", brightness * 100.0f);
  call_ha_action_("light.turn_on",
                  {{"entity_id", controls_[index].entity_id},
                   {"brightness_pct", value}});
}

void AlarmClockComponent::toggle_minisplit_power_() {
  if (!climate_available_) {
    ESP_LOGW(TAG, "Cannot toggle unavailable climate entity %s",
             climate_entity_id_.c_str());
    return;
  }
  call_ha_action_("climate.toggle", {{"entity_id", climate_entity_id_}});
}

void AlarmClockComponent::change_minisplit_temperature_(float delta) {
  if (!climate_available_ || !std::isfinite(climate_target_temperature_)) {
    ESP_LOGW(TAG, "Cannot adjust target temperature without a valid target");
    return;
  }
  float target = climate_target_temperature_ + delta * temperature_step_;
  target = std::max(min_temperature_, std::min(max_temperature_, target));
  char value[16];
  snprintf(value, sizeof(value), "%.1f", target);
  call_ha_action_("climate.set_temperature",
                  {{"entity_id", climate_entity_id_},
                   {"temperature", value}});
}

void AlarmClockComponent::set_minisplit_hvac_mode_(const char *mode) {
  if (!climate_available_ || mode == nullptr || mode[0] == '\0') {
    return;
  }
  call_ha_action_("climate.set_hvac_mode",
                  {{"entity_id", climate_entity_id_}, {"hvac_mode", mode}});
}

void AlarmClockComponent::set_minisplit_fan_mode_(const char *mode) {
  if (!climate_available_ || mode == nullptr || mode[0] == '\0') {
    return;
  }
  call_ha_action_("climate.set_fan_mode",
                  {{"entity_id", climate_entity_id_}, {"fan_mode", mode}});
}

void AlarmClockComponent::step_minisplit_vane_(bool horizontal, bool next) {
  const std::string &entity =
      horizontal ? horizontal_vane_entity_id_ : vertical_vane_entity_id_;
  if (entity.empty()) {
    return;
  }
  call_ha_action_(next ? "select.select_next" : "select.select_previous",
                  {{"entity_id", entity}, {"cycle", "true"}});
}

void AlarmClockComponent::loop() {
  // Flush deferred NVS writes after settings interactions settle.
  if (settings_dirty_) {
    uint32_t now_ms = ::esphome::millis();
    if (deferred_action_ready(now_ms, settings_dirty_ms_,
                              kSettingsDebouncePeriodMs)) {
      settings_dirty_ = false;
      save_settings_to_storage_();
    }
  }

  if (sound_preview_pending_) {
    uint32_t now_ms = ::esphome::millis();
    if (deferred_action_ready(now_ms, sound_preview_pending_ms_,
                              kSoundPreviewDebouncePeriodMs)) {
      sound_preview_pending_ = false;
      if (state_machine_.state() == AlarmState::kIdle) {
        play_sound_preview_(pending_sound_preview_index_);
      }
    }
  }

  if (audio_stop_pending_) {
    uint32_t now_ms = ::esphome::millis();
    if (deferred_action_ready(now_ms, audio_stop_pending_ms_,
                              kAudioMuteBeforeStopMs)) {
      audio_stop_pending_ = false;
      if (rtttl_ != nullptr) {
        rtttl_->stop();
      }
      if (speaker_ != nullptr) {
        speaker_->stop();
      }
    }
  }

  // Check screen sleep/wake state based on LVGL inactivity.
  check_screen_sleep_();

  tick_ambient_brightness_();

  // Refresh home-page next-alarm summary after deferred alarm edits.
  if (next_alarm_dirty_ && ui_current_page() == theme::kPageClock) {
    update_next_alarm_display_(last_known_hour_, last_known_minute_,
                               last_known_day_of_week_);
    next_alarm_dirty_ = false;
  }

  // Handle alarm sound pause between RTTTL loops.
  if (alarm_sound_active_ && alarm_pause_active_) {
    uint32_t now_ms = ::esphome::millis();
    if (now_ms - alarm_pause_start_ms_ >= kAlarmPauseDurationMs) {
      alarm_pause_active_ = false;
      play_alarm_melody_();
    }
  }

  if (sample_playback_.active()) {
    uint32_t now_ms = ::esphome::millis();
    if (sample_playback_.ready(now_ms)) {
      play_sample_chunk_();
    }
  }
}

// ---------------------------------------------------------------------------
// Alarm management.
// ---------------------------------------------------------------------------

void AlarmClockComponent::set_alarm(uint8_t index, uint8_t hour, uint8_t minute,
                                    uint8_t days_mask, bool enabled) {
  set_alarm(index, hour, minute, days_mask, enabled, nullptr);
}

void AlarmClockComponent::set_alarm(uint8_t index, uint8_t hour, uint8_t minute,
                                    uint8_t days_mask, bool enabled,
                                    const char *label) {
  if (index >= kMaxAlarms) {
    return;
  }
  alarms_[index].hour = hour;
  alarms_[index].minute = minute;
  alarms_[index].days_of_week = days_mask;
  alarms_[index].enabled = enabled;
  alarm_set_label(alarms_[index], label);

  // Persist to NVS.
  storage_save_alarm(index, alarms_[index]);

  // Update the UI alarm list.
  ui_update_alarm_row(index, hour, minute, days_mask, enabled,
                      time_format_24h_, alarms_[index].label,
                      alarms_[index].skip_next, last_known_hour_,
                      last_known_minute_);
  sync_alarm_slots_ui_();
  mark_next_alarm_dirty_();

  ESP_LOGI(TAG, "Alarm %d set: %02d:%02d days=0x%02X enabled=%d label='%s'",
           index, hour, minute, days_mask, enabled, alarms_[index].label);
}

void AlarmClockComponent::enable_alarm(uint8_t index, bool enabled) {
  if (index >= kMaxAlarms) {
    return;
  }
  alarms_[index].enabled = enabled;
  storage_save_alarm(index, alarms_[index]);
  ui_update_alarm_row(index, alarms_[index].hour, alarms_[index].minute,
                      alarms_[index].days_of_week, enabled,
                      time_format_24h_, alarms_[index].label,
                      alarms_[index].skip_next, last_known_hour_,
                      last_known_minute_);
  mark_next_alarm_dirty_();
}

void AlarmClockComponent::update_alarm_time(uint8_t index, uint8_t hour,
                                            uint8_t minute) {
  if (index >= kMaxAlarms) {
    return;
  }
  alarms_[index].hour = hour;
  alarms_[index].minute = minute;
  storage_save_alarm(index, alarms_[index]);
  ui_update_alarm_row(index, hour, minute, alarms_[index].days_of_week,
                      alarms_[index].enabled, time_format_24h_,
                      alarms_[index].label, alarms_[index].skip_next,
                      last_known_hour_, last_known_minute_);
  sync_alarm_slots_ui_();
  mark_next_alarm_dirty_();
  ESP_LOGI(TAG, "Alarm %d time updated: %02d:%02d", index, hour, minute);
}

void AlarmClockComponent::update_alarm_days(uint8_t index, uint8_t days_mask) {
  if (index >= kMaxAlarms) {
    return;
  }
  alarms_[index].days_of_week = days_mask;
  storage_save_alarm(index, alarms_[index]);
  ui_update_alarm_row(index, alarms_[index].hour, alarms_[index].minute,
                      days_mask, alarms_[index].enabled, time_format_24h_,
                      alarms_[index].label, alarms_[index].skip_next,
                      last_known_hour_, last_known_minute_);
  sync_alarm_slots_ui_();
  mark_next_alarm_dirty_();
  ESP_LOGI(TAG, "Alarm %d days updated: 0x%02X", index, days_mask);
}

void AlarmClockComponent::update_alarm_label(uint8_t index, const char *label) {
  if (index >= kMaxAlarms) {
    return;
  }
  alarm_set_label(alarms_[index], label);
  storage_save_alarm(index, alarms_[index]);
  ui_update_alarm_row(index, alarms_[index].hour, alarms_[index].minute,
                      alarms_[index].days_of_week, alarms_[index].enabled,
                      time_format_24h_, alarms_[index].label,
                      alarms_[index].skip_next, last_known_hour_,
                      last_known_minute_);
  sync_alarm_slots_ui_();
  mark_next_alarm_dirty_();
  ESP_LOGI(TAG, "Alarm %d label updated: '%s'", index, alarms_[index].label);
}

void AlarmClockComponent::update_alarm(uint8_t index, uint8_t hour,
                                       uint8_t minute, uint8_t days_mask,
                                       const char *label) {
  if (index >= kMaxAlarms) {
    return;
  }

  alarms_[index].hour = hour;
  alarms_[index].minute = minute;
  alarms_[index].days_of_week = days_mask;
  alarm_set_label(alarms_[index], label);
  // update_alarm() only runs when the user taps Save in the time picker
  // (not Cancel/Delete), so saving an edit always (re-)enables the alarm.
  alarms_[index].enabled = true;

  storage_save_alarm(index, alarms_[index]);
  ui_update_alarm_row(index, alarms_[index].hour, alarms_[index].minute,
                      alarms_[index].days_of_week, alarms_[index].enabled,
                      time_format_24h_, alarms_[index].label,
                      alarms_[index].skip_next, last_known_hour_,
                      last_known_minute_);
  sync_alarm_slots_ui_();
  mark_next_alarm_dirty_();
  ESP_LOGI(TAG, "Alarm %d saved: %02d:%02d days=0x%02X label='%s'", index,
           alarms_[index].hour, alarms_[index].minute,
           alarms_[index].days_of_week, alarms_[index].label);
}

void AlarmClockComponent::add_alarm() {
  for (uint8_t i = 0; i < kMaxAlarms; ++i) {
    if (!is_alarm_configured_(alarms_[i])) {
      edit_alarm(i);
      return;
    }
  }
  ESP_LOGI(TAG, "All alarm slots are in use");
}

void AlarmClockComponent::edit_alarm(uint8_t index) {
  if (index >= kMaxAlarms) {
    return;
  }
  ui_show_time_picker(index, alarms_[index].hour, alarms_[index].minute,
                      alarms_[index].days_of_week, alarms_[index].label,
                      time_format_24h_);
  ESP_LOGI(TAG, "Editing alarm %d", index);
}

void AlarmClockComponent::set_alarm_skip_next(uint8_t index, bool skip) {
  if (index >= kMaxAlarms) {
    return;
  }
  alarms_[index].skip_next = skip;
  storage_save_alarm(index, alarms_[index]);
  ui_update_alarm_row(index, alarms_[index].hour, alarms_[index].minute,
                      alarms_[index].days_of_week, alarms_[index].enabled,
                      time_format_24h_, alarms_[index].label, skip,
                      last_known_hour_, last_known_minute_);
  mark_next_alarm_dirty_();
  ESP_LOGI(TAG, "Alarm %d skip-next %s", index, skip ? "armed" : "cleared");
}

void AlarmClockComponent::delete_alarm(uint8_t index) {
  if (index >= kMaxAlarms) {
    return;
  }
  alarms_[index] = AlarmTime{};  // Reset to defaults.
  storage_save_alarm(index, alarms_[index]);
  ui_hide_alarm_row(index);
  sync_alarm_slots_ui_();
  mark_next_alarm_dirty_();
  ESP_LOGI(TAG, "Alarm %d deleted", index);
}

void AlarmClockComponent::dismiss_alarm() {
  ESP_LOGI(TAG, "Alarm dismissed");
  state_machine_.dismiss();
  finish_active_alarm_();
  fire_ha_event_("esphome.alarm_dismissed");
}

void AlarmClockComponent::snooze_alarm() {
  if (state_machine_.state() != AlarmState::kFiring) {
    return;
  }

  if (state_machine_.snooze()) {
    ESP_LOGI(TAG, "Alarm snoozed (%d min)",
             state_machine_.snooze_duration_minutes());
    stop_alarm_sound_();
    ui_hide_firing_overlay();
    ui_firing_stop_animation();
    // Show snooze indication on the clock page.
    char buf[48];
    snprintf(buf, sizeof(buf), "Snoozed - resumes in %u min",
             state_machine_.snooze_remaining_minutes());
    ui_update_pre_alarm_banner(buf);
    fire_ha_event_("esphome.alarm_snoozed");
  } else {
    // Max snoozes reached — auto-dismissed.
    ESP_LOGI(TAG, "Max snoozes reached, dismissed");
    finish_active_alarm_();
    fire_ha_event_("esphome.alarm_dismissed");
  }
}

// ---------------------------------------------------------------------------
// Settings.
// ---------------------------------------------------------------------------

void AlarmClockComponent::set_volume(float volume) {
  if (volume < 0.0f) { volume = 0.0f; }
  if (volume > 1.0f) { volume = 1.0f; }
  volume_ = volume;
  mark_settings_dirty_();
  ui_update_volume(volume);
  ESP_LOGI(TAG, "Volume set to %.0f%%", volume_ * 100.0f);
  // TODO: Apply to speaker/RTTTL gain.
}

void AlarmClockComponent::set_brightness(float brightness) {
  const float clamped =
      clamp_to_limits(brightness, min_brightness_, max_brightness_);
  // A manual change teaches the adaptive curve at the current light level;
  // without a light reading it is plain manual control.
  brightness_ = permille_to_brightness(
      ambient_.teach(brightness_to_permille(clamped)));
  mark_settings_dirty_();
  update_backlight_();
  ui_update_brightness(brightness_);
  ESP_LOGI(TAG, "Brightness set to %.0f%% (%s)", brightness_ * 100.0f,
           ambient_.taught() ? "learned" : "manual");
}

void AlarmClockComponent::set_min_brightness(float brightness) {
  min_brightness_ = clamp_to_limits(brightness, 0.0f, 1.0f);
  mark_settings_dirty_();
  apply_ambient_limits_();
  update_backlight_();
  ui_update_brightness(brightness_);
  ui_update_min_brightness(min_brightness_);
  ESP_LOGI(TAG, "Minimum brightness set to %.0f%%", min_brightness_ * 100.0f);
}

void AlarmClockComponent::set_max_brightness(float brightness) {
  max_brightness_ = clamp_to_limits(brightness, 0.0f, 1.0f);
  mark_settings_dirty_();
  apply_ambient_limits_();
  update_backlight_();
  ui_update_brightness(brightness_);
  ESP_LOGI(TAG, "Maximum brightness set to %.0f%%", max_brightness_ * 100.0f);
}

void AlarmClockComponent::set_ambient_full_lux(float lux) {
  if (!(lux > 0.0f && lux <= kMaxAmbientFullLux)) {
    return;
  }
  ambient_full_lux_ = lux;
  mark_settings_dirty_();
  apply_ambient_limits_();
  ESP_LOGI(TAG, "Full-brightness ambient light set to %.2f lx", lux);
}

void AlarmClockComponent::reset_learned_brightness() {
  ambient_.reset_learning();
  mark_settings_dirty_();
  ESP_LOGI(TAG, "Learned brightness reset; the curve re-seeds on the next light reading");
}

// Pushes the limits into the controller. With no light reading there is no
// ramp to apply them, so the shown level is moved inside them directly.
void AlarmClockComponent::apply_ambient_limits_() {
  ambient_.set_limits(brightness_to_permille(min_brightness_),
                      brightness_to_permille(max_brightness_),
                      ambient_full_lux_);
  if (!ambient_.has_lux()) {
    brightness_ = permille_to_brightness(ambient_.teach(brightness_to_permille(
        clamp_to_limits(brightness_, min_brightness_, max_brightness_))));
  }
}

bool AlarmClockComponent::ambient_shadowed_() const {
  // The user's hand is over the sensor while they use the screen.
  return lv_disp_get_inactive_time(nullptr) < adaptive_brightness::kTouchHoldMs;
}

void AlarmClockComponent::on_ambient_lux(float lux) {
  ambient_.on_lux(lux, ambient_shadowed_());
  // About every 10 s at the 2 s sample interval.
  if (ambient_sample_count_++ % 5 == 0) {
    ESP_LOGI(TAG,
             "Ambient raw %.2f lx, median %.2f lx (%.2f stops): level %.1f%% -> "
             "%.1f%%%s, state %s, PWM %u, speaker %s, rtttl %s, alarm sound %s",
             static_cast<double>(lux),
             static_cast<double>(ambient_.median_lux()),
             static_cast<double>(ambient_.stops()),
             static_cast<double>(ambient_.level() / 10.0f),
             static_cast<double>(ambient_.target() / 10.0f),
             ambient_.taught() ? " (learned)" : "",
             screen_asleep_ ? "idle" : "awake",
             static_cast<unsigned>(resolve_backlight_pwm(
                 compute_screen_brightness(brightness_, screen_asleep_),
                 backlight_mode_)),
             (speaker_ != nullptr && !speaker_->is_stopped()) ? "ACTIVE" : "stopped",
             (rtttl_ != nullptr && rtttl_->is_playing()) ? "PLAYING" : "idle",
             alarm_sound_active_ ? "ON" : "off");
  }
}

void AlarmClockComponent::tick_ambient_brightness_() {
  const uint32_t now_ms = ::esphome::millis();
  const uint32_t elapsed_ms = now_ms - last_ambient_tick_ms_;
  if (elapsed_ms < kAmbientRampTickMs) {
    return;
  }
  last_ambient_tick_ms_ = now_ms;
  if (!ambient_.tick(elapsed_ms, kAmbientRatePermillePerS,
                     ambient_shadowed_())) {
    return;
  }
  brightness_ = permille_to_brightness(ambient_.level());
  update_backlight_();
  ui_update_brightness(brightness_);
}

void AlarmClockComponent::set_sound_index(uint8_t index) {
  if (index >= alarm_sound_count()) {
    index = 0;
  }
  selected_sound_index_ = index;
  mark_settings_dirty_();
  ui_update_sound_selection(index);
  ESP_LOGI(TAG, "Alarm sound set to: %s", get_alarm_sound_name(index));
}

void AlarmClockComponent::preview_sound(uint8_t sound_index) {
  if (sound_index >= alarm_sound_count()) {
    sound_index = 0;
  }
  pending_sound_preview_index_ = sound_index;
  sound_preview_pending_ms_ = ::esphome::millis();
  sound_preview_pending_ = true;
}

void AlarmClockComponent::cancel_sound_preview() {
  sound_preview_pending_ = false;
  if (!alarm_sound_active_ &&
      ((rtttl_ != nullptr && rtttl_->is_playing()) ||
       sample_playback_.active())) {
    silence_and_stop_audio_();
  }
}

void AlarmClockComponent::play_sound_preview_(uint8_t sound_index) {
  audio_stop_pending_ = false;
  const AlarmSound &sound = alarm_sound_at(sound_index);
  if (sound.kind == SoundKind::kSample) {
    if (speaker_ == nullptr) {
      return;
    }
    if (rtttl_ != nullptr) {
      rtttl_->stop();
    }
    speaker_->stop();
    speaker_->set_volume(volume_);
    sample_sound_index_ = sound_index;
    sample_playback_.start(sound.sample_size, false, ::esphome::millis());
    play_sample_chunk_();
    ESP_LOGI(TAG, "Previewing alarm sound: %s", sound.name.c_str());
    return;
  }
  if (rtttl_ == nullptr) {
    return;
  }
  sample_playback_.stop();
  if (rtttl_->is_playing()) {
    rtttl_->stop();
  }
  rtttl_->set_gain(volume_);
  const char *melody = get_alarm_sound_rtttl(sound_index);
  rtttl_->play(melody);
  ESP_LOGI(TAG, "Previewing alarm sound: %s", get_alarm_sound_name(sound_index));
}

void AlarmClockComponent::set_snooze_duration_option(uint8_t option_index) {
  uint8_t minutes = snooze_option_to_minutes(option_index);
  state_machine_.set_snooze_duration(minutes);
  mark_settings_dirty_();
  ui_update_snooze_selection(option_index);
  ESP_LOGI(TAG, "Snooze duration set to %d minutes", minutes);
}

void AlarmClockComponent::set_time_format_24h(bool time_format_24h) {
  time_format_24h_ = time_format_24h;
  mark_settings_dirty_();
  ui_update_time_format(time_format_24h);
  ui_refresh_clock(time_format_24h);
  // Re-sync alarm rows and firing overlay with new format.
  sync_ui_();
  ESP_LOGI(TAG, "Time format set to %s", time_format_24h ? "24h" : "12h");
}

void AlarmClockComponent::set_pre_alarm_option(uint8_t option_index) {
  pre_alarm_minutes_ = pre_alarm_option_to_minutes(option_index);
  mark_settings_dirty_();
  ui_update_pre_alarm_selection(option_index);
  ESP_LOGI(TAG, "Pre-alarm set to %d minutes", pre_alarm_minutes_);
}

// ---------------------------------------------------------------------------
// Internal helpers.
// ---------------------------------------------------------------------------

bool AlarmClockComponent::is_alarm_configured_(const AlarmTime &alarm) const {
  return alarm.enabled || alarm.days_of_week != 0 || alarm.hour != 0 ||
         alarm.minute != 0 || alarm.label[0] != '\0';
}

uint8_t AlarmClockComponent::configured_alarm_count_() const {
  uint8_t count = 0;
  for (uint8_t i = 0; i < kMaxAlarms; ++i) {
    if (is_alarm_configured_(alarms_[i])) {
      ++count;
    }
  }
  return count;
}

void AlarmClockComponent::sync_alarm_slots_ui_() {
  ui_set_alarm_slots_used(configured_alarm_count_(), kMaxAlarms);
}

void AlarmClockComponent::mark_next_alarm_dirty_() {
  next_alarm_dirty_ = true;
}

// Consumes a pending skip on |index| if armed. Returns true if the alarm's
// current match should be suppressed (already-consumed skip).
bool AlarmClockComponent::consume_alarm_skip_(uint8_t index) {
  if (index >= kMaxAlarms || !alarms_[index].skip_next) {
    return false;
  }
  alarms_[index].skip_next = false;
  storage_save_alarm(index, alarms_[index]);
  ui_update_alarm_row(index, alarms_[index].hour, alarms_[index].minute,
                      alarms_[index].days_of_week, alarms_[index].enabled,
                      time_format_24h_, alarms_[index].label, false,
                      last_known_hour_, last_known_minute_);
  mark_next_alarm_dirty_();
  ESP_LOGI(TAG, "Alarm %d occurrence skipped", index);
  return true;
}

void AlarmClockComponent::check_alarms_(uint8_t hour, uint8_t minute,
                                        uint8_t day_of_week) {
  // Store the latest time for use in loop() (e.g., snooze re-fire overlay).
  last_known_hour_ = hour;
  last_known_minute_ = minute;
  last_known_day_of_week_ = day_of_week;

  // Update the firing overlay time every second while visible.
  if (ui_is_firing_overlay_visible()) {
    ui_firing_update_time(hour, minute, time_format_24h_);
  }

  // Called every second from the YAML interval; skip if minute hasn't changed.
  if (minute == last_checked_minute_) {
    return;
  }
  last_checked_minute_ = minute;

  // Tick timers once per real-time minute (synchronized with clock source).
  // Auto-dismiss after 30 minutes of continuous firing.
  if (state_machine_.tick_firing()) {
    ESP_LOGI(TAG, "Alarm auto-dismissed after %d minutes",
             kAutoDismissMinutes);
    finish_active_alarm_();
    fire_ha_event_("esphome.alarm_dismissed");
    return;
  }

  if (state_machine_.tick_snooze()) {
    // Snooze expired — alarm fires again.
    ui_update_pre_alarm_banner("");
    start_alarm_sound_();
    ui_show_firing_overlay();
    ui_firing_start_animation();
    ui_firing_update_time(hour, minute, time_format_24h_);
    if (fired_alarm_index_ < kMaxAlarms) {
      ui_firing_update_label(alarms_[fired_alarm_index_].label);
    }
    fire_ha_event_("esphome.alarm_fired");
    return;
  }

  // Only refresh home-page summary while the clock page is visible.
  if (ui_current_page() == theme::kPageClock) {
    update_next_alarm_display_(hour, minute, day_of_week);
    next_alarm_dirty_ = false;
  }

  if (state_machine_.state() != AlarmState::kIdle) {
    // Already firing or snoozed — queue any matching alarms for later.
    for (uint8_t i = 0; i < kMaxAlarms; i++) {
      if (i == fired_alarm_index_) {
        continue;  // Don't re-queue the currently firing alarm.
      }
      if (alarm_matches(alarms_[i], hour, minute, day_of_week)) {
        if (consume_alarm_skip_(i)) {
          continue;
        }
        pending_alarm_mask_ |= (1 << i);
        ESP_LOGI(TAG, "Alarm %d queued (another alarm is active)", i);
      }
    }
    return;
  }

  // Check for pending queued alarm first.
  if (pending_alarm_mask_ != 0) {
    // Find the first set bit in the pending mask.
    uint8_t pending = 0xFF;
    for (uint8_t i = 0; i < kMaxAlarms; i++) {
      if (pending_alarm_mask_ & (1 << i)) {
        pending = i;
        pending_alarm_mask_ &= ~(1 << i);
        break;
      }
    }
    // Fire the pending alarm if it's still enabled and within a
    // reasonable grace period (same hour as scheduled, i.e., at most
    // 59 minutes late).  Stale pending alarms are discarded.
    if (pending < kMaxAlarms && alarms_[pending].enabled) {
      int32_t mins_until = minutes_until_alarm(
          alarms_[pending], hour, minute, day_of_week);
      // mins_until == 0 means it matches now; a large value means it
      // wrapped around (>= 23*60 means it just passed within the hour).
      bool is_stale = (mins_until > 60 && mins_until < 23 * 60);
      if (is_stale) {
        ESP_LOGW(TAG, "Discarding stale pending alarm %d (next in %d min)",
                 pending, static_cast<int>(mins_until));
      } else {
        ESP_LOGW(TAG, "Firing queued alarm %d!", pending);
        fired_alarm_index_ = pending;
        state_machine_.trigger();
        start_alarm_sound_();
        ui_show_firing_overlay();
        ui_firing_start_animation();
        ui_firing_update_time(hour, minute, time_format_24h_);
        ui_firing_update_label(alarms_[pending].label);
        ui_set_alarm_row_firing(pending);
        fire_ha_event_("esphome.alarm_fired");
        return;
      }
    }
  }

  for (uint8_t i = 0; i < kMaxAlarms; i++) {
    if (alarm_matches(alarms_[i], hour, minute, day_of_week)) {
      if (consume_alarm_skip_(i)) {
        continue;
      }
      ESP_LOGW(TAG, "Alarm %d triggered!", i);
      fired_alarm_index_ = i;
      state_machine_.trigger();
      start_alarm_sound_();
      ui_show_firing_overlay();
      ui_firing_start_animation();
      ui_firing_update_time(hour, minute, time_format_24h_);
      ui_firing_update_label(alarms_[i].label);
      ui_set_alarm_row_firing(i);
      fire_ha_event_("esphome.alarm_fired");
      break;
    }
  }
}

bool AlarmClockComponent::write_backlight_(float brightness) {
  return write_backlight_pwm_(resolve_backlight_pwm(brightness, backlight_mode_));
}

bool AlarmClockComponent::write_backlight_pwm_(uint8_t pwm) {
  if (pwm == last_backlight_pwm_) {
    return true;
  }

  ::esphome::i2c::ErrorCode result;
  if (backlight_mode_ == BacklightMode::kStc8Register) {
    result = this->write_register(kStc8BacklightPwmRegister, &pwm, 1);
  } else {
    result = this->write(&pwm, 1);
  }
  if (result != ::esphome::i2c::ERROR_OK) {
    return false;
  }

  last_backlight_pwm_ = pwm;
  return true;
}

void AlarmClockComponent::update_backlight_() {
  const float brightness =
      compute_screen_brightness(brightness_, screen_asleep_);
  ui_set_content_brightness(brightness);
  write_backlight_(brightness);
}

void AlarmClockComponent::check_screen_sleep_() {
  // Don't sleep while the alarm is firing — keep screen bright.
  if (alarm_should_keep_screen_awake(state_machine_.state())) {
    if (screen_asleep_) {
      screen_asleep_ = false;
      update_backlight_();
    }
    return;
  }

  uint32_t idle_ms = lv_disp_get_inactive_time(nullptr);
  bool should_sleep = (idle_ms >= kScreenIdleTimeoutMs);

  if (should_sleep && !screen_asleep_) {
    // Transition to sleep — dim to sensor-based minimum.
    screen_asleep_ = true;
    update_backlight_();
  } else if (!should_sleep && screen_asleep_) {
    // Wake on tap — boost back to user-configured brightness.
    screen_asleep_ = false;
    update_backlight_();
  }
}

void AlarmClockComponent::start_alarm_sound_() {
  ESP_LOGI(TAG, "Starting alarm sound (volume=%.0f%%)", volume_ * 100);
  sound_preview_pending_ = false;
  audio_stop_pending_ = false;
  if (rtttl_ != nullptr && rtttl_->is_playing()) {
    rtttl_->stop();
  }
  if (speaker_ != nullptr) {
    speaker_->stop();
  }
  alarm_sound_active_ = true;
  alarm_pause_active_ = false;
  // On snooze re-fire, skip the volume ramp — user is already aware.
  if (state_machine_.snooze_count() > 0) {
    alarm_sound_start_ms_ = ::esphome::millis() - kVolumeRampDurationMs;
  } else {
    alarm_sound_start_ms_ = ::esphome::millis();
  }
  if (get_alarm_sound_kind(selected_sound_index_) == SoundKind::kSample) {
    const AlarmSound &sound = alarm_sound_at(selected_sound_index_);
    sample_sound_index_ = selected_sound_index_;
    sample_playback_.start(sound.sample_size, true, ::esphome::millis());
    play_sample_chunk_();
  } else {
    play_alarm_melody_();
  }
}

void AlarmClockComponent::stop_alarm_sound_() {
  ESP_LOGI(TAG, "Stopping alarm sound");
  alarm_sound_active_ = false;
  alarm_pause_active_ = false;
  silence_and_stop_audio_();
}

// A hard speaker stop cuts the I2S clocks mid-waveform; the amp may hold the
// last level, so mute first and stop once the stream is silent.
void AlarmClockComponent::silence_and_stop_audio_() {
  sample_playback_.stop();
  if (speaker_ != nullptr && !speaker_->is_stopped()) {
    speaker_->set_volume(0.0f);
    audio_stop_pending_ = true;
    audio_stop_pending_ms_ = ::esphome::millis();
    return;
  }
  audio_stop_pending_ = false;
  if (rtttl_ != nullptr) {
    rtttl_->stop();
  }
  if (speaker_ != nullptr) {
    speaker_->stop();
  }
}

void AlarmClockComponent::finish_active_alarm_() {
  stop_alarm_sound_();
  ui_hide_firing_overlay();
  ui_firing_stop_animation();
  ui_update_pre_alarm_banner("");
  if (fired_alarm_index_ < kMaxAlarms) {
    ui_clear_alarm_row_firing(fired_alarm_index_);
  }
  auto_disable_one_shot_alarm_();
  fired_alarm_index_ = 0xFF;
}

void AlarmClockComponent::play_alarm_melody_() {
  if (rtttl_ == nullptr) {
    return;
  }
  uint32_t elapsed = ::esphome::millis() - alarm_sound_start_ms_;
  // The speaker backend applies gain when each RTTTL playback initializes, so
  // the 30-second ramp advances in deliberate steps between melody loops.
  float gain = compute_ramp_volume(volume_, elapsed);
  rtttl_->set_gain(gain);
  const char *melody = get_alarm_sound_rtttl(selected_sound_index_);
  rtttl_->play(melody);
  ESP_LOGD(TAG, "Playing alarm melody '%s' (gain=%.2f, elapsed=%ums)",
           get_alarm_sound_name(selected_sound_index_), gain, elapsed);
}

size_t AlarmClockComponent::read_embedded_sample_(void *context, uint32_t offset,
                                                   uint8_t *buffer,
                                                   size_t buffer_size) {
  const AlarmSound *sound = static_cast<const AlarmSound *>(context);
  if (sound == nullptr || buffer == nullptr || offset >= sound->sample_size) {
    return 0;
  }
  size_t available = sound->sample_size - offset;
  if (available > buffer_size) {
    available = buffer_size;
  }
  std::memcpy(buffer, sound->sample_data + offset, available);
  return available;
}

void AlarmClockComponent::play_sample_chunk_() {
  if (speaker_ == nullptr || !sample_playback_.active()) {
    return;
  }
  if (alarm_sound_active_) {
    // Ramp volume up gradually, same as the RTTTL path, so WAV/sample alarm
    // sounds also escalate instead of playing at whatever level the speaker
    // was last left at.
    uint32_t elapsed = ::esphome::millis() - alarm_sound_start_ms_;
    speaker_->set_volume(compute_ramp_volume(volume_, elapsed));
  }
  const AlarmSound &sound = alarm_sound_at(sample_sound_index_);
  size_t chunk_size = sample_playback_.read_next(
      read_embedded_sample_, const_cast<AlarmSound *>(&sound),
      sample_chunk_buffer_, sizeof(sample_chunk_buffer_));
  if (chunk_size == 0) {
    return;
  }
  size_t accepted = speaker_->play(sample_chunk_buffer_, chunk_size);
  sample_playback_.accept(accepted, ::esphome::millis());
  // The speaker is configured with timeout: never, so without this a finished
  // one-shot preview leaves the I2S clocks running (amp live) indefinitely.
  if (!sample_playback_.active()) {
    speaker_->finish();
  }
}

void AlarmClockComponent::on_rtttl_finished() {
  if (!alarm_sound_active_) {
    return;
  }
  // Start a pause before the next melody loop.
  alarm_pause_active_ = true;
  alarm_pause_start_ms_ = ::esphome::millis();
  ESP_LOGD(TAG, "RTTTL finished, pausing %ums before next loop",
           kAlarmPauseDurationMs);
}

void AlarmClockComponent::sync_ui_() {
  // Sync UI state with component state (e.g., after loading from NVS).
  for (uint8_t i = 0; i < kMaxAlarms; i++) {
    if (is_alarm_configured_(alarms_[i])) {
      ui_update_alarm_row(i, alarms_[i].hour, alarms_[i].minute,
                          alarms_[i].days_of_week, alarms_[i].enabled,
                          time_format_24h_, alarms_[i].label,
                          alarms_[i].skip_next, last_known_hour_,
                          last_known_minute_);
    } else {
      ui_hide_alarm_row(i);
    }
  }
  sync_alarm_slots_ui_();
  ui_update_volume(volume_);
  ui_update_brightness(brightness_);
  ui_update_min_brightness(min_brightness_);
  ui_update_sound_selection(selected_sound_index_);
  ui_update_snooze_selection(
      snooze_minutes_to_option(state_machine_.snooze_duration_minutes()));
  ui_update_time_format(time_format_24h_);
  ui_update_pre_alarm_selection(pre_alarm_minutes_to_option(pre_alarm_minutes_));
}

void AlarmClockComponent::fire_ha_event_(const char *event_type) {
#ifdef USE_API_HOMEASSISTANT_SERVICES
  auto *api = ::esphome::api::global_api_server;
  if (api == nullptr) {
    return;
  }
  ::esphome::api::HomeassistantActionRequest req;
  req.service = ::esphome::ProgmemStringRef(::esphome::StringRef(event_type));
  req.is_event = true;
  api->send_homeassistant_action(req);
  ESP_LOGD(TAG, "Fired HA event: %s", event_type);
#else
  ESP_LOGW(TAG, "HA services not enabled, cannot fire event: %s", event_type);
#endif
}

void AlarmClockComponent::auto_disable_one_shot_alarm_() {
  if (fired_alarm_index_ >= kMaxAlarms) {
    return;
  }
  if (!is_one_shot(alarms_[fired_alarm_index_])) {
    return;
  }
  ESP_LOGI(TAG, "One-shot alarm %d auto-disabled after firing",
           fired_alarm_index_);
  alarms_[fired_alarm_index_].enabled = false;
  storage_save_alarm(fired_alarm_index_, alarms_[fired_alarm_index_]);
  ui_update_alarm_row(fired_alarm_index_,
                      alarms_[fired_alarm_index_].hour,
                      alarms_[fired_alarm_index_].minute,
                      alarms_[fired_alarm_index_].days_of_week,
                      false,
                      time_format_24h_,
                      alarms_[fired_alarm_index_].label,
                      alarms_[fired_alarm_index_].skip_next,
                      last_known_hour_, last_known_minute_);
  mark_next_alarm_dirty_();
}

std::string AlarmClockComponent::next_alarm_iso8601(
    int64_t now_epoch, uint8_t hour, uint8_t minute, uint8_t second,
    uint8_t day_of_week) const {
  int64_t epoch = 0;
  if (!next_alarm_epoch(alarms_, kMaxAlarms, now_epoch, hour, minute, second,
                        day_of_week, &epoch)) {
    return std::string();
  }
  char buf[24];
  const size_t length = format_iso8601_utc(epoch, buf, sizeof(buf));
  return std::string(buf, length);
}

void AlarmClockComponent::update_next_alarm_display_(uint8_t hour,
                                                     uint8_t minute,
                                                     uint8_t day_of_week) {
  int32_t minutes_until = 0;
  int8_t idx = find_next_alarm_index(alarms_, kMaxAlarms, hour, minute,
                                     day_of_week, &minutes_until);

  // Update next alarm text.
  if (idx >= 0 && minutes_until > 0) {
    char buf[64];
    format_next_alarm_text(alarms_[idx], minutes_until, time_format_24h_,
                           buf, sizeof(buf), alarms_[idx].skip_next);
    ui_update_next_alarm(buf);
  } else {
    ui_update_next_alarm("");
  }

  // Update pre-alarm banner (show when within pre_alarm_minutes_).
  // Also show snooze countdown when in snoozed state.
  if (state_machine_.state() == AlarmState::kSnoozed) {
    char buf[48];
    snprintf(buf, sizeof(buf), "Snoozed - resumes in %u min",
             state_machine_.snooze_remaining_minutes());
    ui_update_pre_alarm_banner(buf);
  } else if (idx >= 0 && minutes_until > 0 && minutes_until <= pre_alarm_minutes_ &&
      state_machine_.state() == AlarmState::kIdle) {
    char buf[48];
    format_pre_alarm_text(static_cast<uint16_t>(minutes_until),
                          alarms_[idx].label, buf, sizeof(buf));
    ui_update_pre_alarm_banner(buf);
  } else {
    ui_update_pre_alarm_banner("");
  }
}

void AlarmClockComponent::save_alarms_to_storage_() {
  for (uint8_t i = 0; i < kMaxAlarms; ++i) {
    storage_save_alarm(i, alarms_[i]);
  }
}

void AlarmClockComponent::save_settings_to_storage_() {
  StorageSettings settings;
  settings.volume = volume_;
  settings.brightness = brightness_;
  settings.min_brightness = min_brightness_;
  settings.max_brightness = max_brightness_;
  settings.ambient_full_lux = ambient_full_lux_;
  settings.curve_taught = ambient_.taught();
  for (size_t i = 0; i < kStorageCurveKnots; ++i) {
    settings.curve[i] = ambient_.curve().level[i];
  }
  settings.snooze_duration_minutes = state_machine_.snooze_duration_minutes();
  settings.time_format_24h = time_format_24h_;
  settings.selected_sound_index = selected_sound_index_;
  settings.pre_alarm_minutes = pre_alarm_minutes_;
  storage_save_settings(settings);
}

void AlarmClockComponent::mark_settings_dirty_() {
  settings_dirty_ = true;
  settings_dirty_ms_ = ::esphome::millis();
}

void AlarmClockComponent::load_from_storage_() {
  // Load alarms.
  bool any_loaded = false;
  for (uint8_t i = 0; i < kMaxAlarms; ++i) {
    if (storage_load_alarm(i, &alarms_[i])) {
      any_loaded = true;
      ESP_LOGI(TAG, "Loaded alarm %u from NVS: %02u:%02u days=0x%02X en=%d",
               i, alarms_[i].hour, alarms_[i].minute,
               alarms_[i].days_of_week, alarms_[i].enabled);
    }
  }

  if (!any_loaded) {
    // First boot — set a default alarm and persist it.
    ESP_LOGI(TAG, "No alarms in NVS, setting default");
    alarms_[0].hour = 7;
    alarms_[0].minute = 0;
    alarms_[0].days_of_week = kWeekdays;
    alarms_[0].enabled = true;
    alarm_set_label(alarms_[0], nullptr);
    storage_save_alarm(0, alarms_[0]);
  }

  // Load settings.
  StorageSettings settings;
  if (storage_load_settings(&settings)) {
    volume_ = settings.volume;
    brightness_ = settings.brightness;
    min_brightness_ = settings.min_brightness;
    max_brightness_ = settings.max_brightness;
    ambient_full_lux_ = settings.ambient_full_lux;
    adaptive_brightness::Curve curve;
    if (settings.curve_taught &&
        curve_from_storage(settings.curve, kStorageCurveKnots, &curve)) {
      ambient_.restore(curve);
    }
    state_machine_.set_snooze_duration(settings.snooze_duration_minutes);
    // deserialize_settings() only bounds-checks against the fixed-width
    // storage format (kMaxStoredSoundIndex); also clamp against the actual
    // YAML-configured catalog, which may be smaller (or empty).
    selected_sound_index_ = settings.selected_sound_index;
    if (selected_sound_index_ >= alarm_sound_count()) {
      selected_sound_index_ = 0;
    }
    time_format_24h_ = settings.time_format_24h;
    pre_alarm_minutes_ = settings.pre_alarm_minutes;
    ESP_LOGI(TAG, "Loaded settings from NVS");
  }

  // Also starts the ambient ramp from the stored level instead of a jump.
  apply_ambient_limits_();
  update_backlight_();

  // Sync UI with loaded data.
  sync_ui_();
}

}  // namespace alarmclock

#endif  // UNIT_TEST
