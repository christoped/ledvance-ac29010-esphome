// Copied from ESPHome (components/sm2135) and changed: RGB/CW time-multiplexing from a hardware timer
// interrupt so SM2135E bulbs can show white and colour together (BK72xx / LibreTiny only).
#pragma once

#include <vector>
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"

namespace esphome::sm2135 {

enum SM2135Current : uint8_t {
  SM2135_CURRENT_10MA = 0x00,
  SM2135_CURRENT_15MA = 0x01,
  SM2135_CURRENT_20MA = 0x02,
  SM2135_CURRENT_25MA = 0x03,
  SM2135_CURRENT_30MA = 0x04,
  SM2135_CURRENT_35MA = 0x05,
  SM2135_CURRENT_40MA = 0x06,
  SM2135_CURRENT_45MA = 0x07,  // Max value for RGB
  SM2135_CURRENT_50MA = 0x08,
  SM2135_CURRENT_55MA = 0x09,
  SM2135_CURRENT_60MA = 0x0A,
};

class SM2135 final : public Component {
 public:
  void set_data_pin(GPIOPin *data_pin) { this->data_pin_ = data_pin; }
  void set_clock_pin(GPIOPin *clock_pin) { this->clock_pin_ = clock_pin; }

  void set_rgb_current(SM2135Current rgb_current) {
    this->rgb_current_ = rgb_current;
    this->current_mask_ = (this->rgb_current_ << 4) | this->cw_current_;
  }

  void set_cw_current(SM2135Current cw_current) {
    this->cw_current_ = cw_current;
    this->current_mask_ = (this->rgb_current_ << 4) | this->cw_current_;
  }

  void set_separate_modes(bool separate_modes) { this->separate_modes_ = separate_modes; }

  void setup() override;

  void dump_config() override;

  float get_setup_priority() const override { return setup_priority::HARDWARE; }

  /// Send new values if they were updated.
  void loop() override;
  // Mux timing of the last 5 s (debug, shown as sensors)
  uint32_t stat_frames{0}, stat_late{0}, stat_gap_max{0}, stat_dur_max{0};

  void write_channel(uint8_t channel, float state);

 protected:
  void sm2135_set_low_(GPIOPin *pin);
  void sm2135_set_high_(GPIOPin *pin);

  void sm2135_start_();
  void sm2135_stop_();
  void write_byte_(uint8_t data);
  void write_buffer_(uint8_t *buffer, uint8_t size);

  GPIOPin *data_pin_;
  GPIOPin *clock_pin_;
  uint8_t current_mask_;
  SM2135Current rgb_current_;
  SM2135Current cw_current_;
  bool separate_modes_;
  uint8_t update_channel_{0};
  std::vector<uint8_t> pwm_amounts_;
  volatile bool update_{true};
  // Local change: time-multiplex RGB and CW frames so both groups light together (SM2135E has no 5-channel mode).
  // A hardware timer interrupt (every 500 us) switches between RGB and CW about every 1 ms and keeps their on-times
  // equal, also when WiFi interrupts delay a switch.
  volatile uint32_t *sda_reg_{nullptr};  // GPIO config registers, written directly (fast, ISR-safe)
  volatile uint32_t *scl_reg_{nullptr};
  bool timer_on_{false};
  volatile bool rgb_active_{true};
  volatile int32_t balance_{0};  // us of RGB time minus CW time
  bool clock_on_{false};
  volatile uint32_t isr_count_{0};
  volatile uint32_t isr_last_{0};
  volatile uint32_t st_late_{0}, st_gap_max_{0}, st_dur_max_{0};
  uint32_t d_log_{0};
  static SM2135 *instance_;
  static void timer_isr_(uint8_t arg);
  void write_rgb_frame_();
  void write_cw_frame_(uint32_t gap_us);
  void write_single_();
};

}  // namespace esphome::sm2135
