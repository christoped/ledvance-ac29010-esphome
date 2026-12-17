// Copied from ESPHome (components/sm2135) and changed: RGB/CW time-multiplexing from a hardware timer
// interrupt so SM2135E bulbs can show white and colour together (BK72xx / LibreTiny only).
#include "sm2135.h"
#include "esphome/core/log.h"

// Beken BDK timer driver (timers 1/2 run at 26 MHz; timer 0 is the FreeRTOS tick)
extern "C" {
int bk_timer_initialize_us(uint8_t timer_id, uint32_t time_us, void *callback);
int bk_timer_stop(uint8_t timer_id);
int portDISABLE_FIQ(void);  // FreeRTOS ARM968 port: returns 1 if FIQ was already off
void portENABLE_FIQ(void);
}

// Tnx to the work of https://github.com/arendst (Tasmota) for making the initial version of the driver

namespace esphome::sm2135 {

static const uint8_t MUX_TIMER = 1;
static const uint32_t GPIO_CFG_BASE = 0x00802800;  // BK7231 GPIO n config register = base + 4 * n
static const uint32_t GPIO_OUT_BIT = 1 << 1;
SM2135 *SM2135::instance_ = nullptr;

// Clock for the mux: BK timer 2 runs free at 26 MHz (26 ticks/us) and wraps every 100 s.
static const uint8_t CLOCK_TIMER = 2;
static const uint32_t CLOCK_SPAN = 100000000UL * 26;
static void clock_noop(uint8_t) {}
static inline uint32_t clock_ticks() {
  volatile uint32_t *ctl = reinterpret_cast<volatile uint32_t *>(0x00802A00 + 4 * 4);  // TIMER0_2_READ_CTL
  volatile uint32_t *val = reinterpret_cast<volatile uint32_t *>(0x00802A00 + 5 * 4);  // TIMER0_2_READ_VALUE
  *ctl = (CLOCK_TIMER << 2) | 1;
  while (*ctl & 1) {
  }
  return *val;
}
// The timer read registers are shared with micros()/delayMicroseconds() of the main task (timer 0). If this ISR
// interrupted such a read, leave a fresh timer-0 value behind so the main task never gets our timer-2 value.
static inline void restore_timer0_read() {
  volatile uint32_t *ctl = reinterpret_cast<volatile uint32_t *>(0x00802A00 + 4 * 4);
  *ctl = (0 << 2) | 1;
  while (*ctl & 1) {
  }
}
static inline uint32_t clock_us(uint32_t from, uint32_t to) {
  return (to >= from ? to - from : to + (CLOCK_SPAN - from)) / 26;
}

ESPHOME_LOG_TAG(TAG, "sm2135");

static const uint8_t SM2135_ADDR_MC = 0xC0;  // Max current register
static const uint8_t SM2135_ADDR_CH = 0xC1;  // RGB or CW channel select register
static const uint8_t SM2135_ADDR_R = 0xC2;   // Red color
static const uint8_t SM2135_ADDR_G = 0xC3;   // Green color
static const uint8_t SM2135_ADDR_B = 0xC4;   // Blue color
static const uint8_t SM2135_ADDR_C = 0xC5;   // Cold
static const uint8_t SM2135_ADDR_W = 0xC6;   // Warm

static const uint8_t SM2135_RGB = 0x00;  // RGB channel
static const uint8_t SM2135_CW = 0x80;   // CW channel (Chip default)

void SM2135::setup() {
  this->data_pin_->setup();
  this->data_pin_->digital_write(false);
  this->data_pin_->pin_mode(gpio::FLAG_OUTPUT);
  this->clock_pin_->setup();
  this->clock_pin_->digital_write(false);
  this->clock_pin_->pin_mode(gpio::FLAG_OUTPUT);

  // Pins stay push-pull outputs: pin_mode() per bit made a frame take 2-3 ms. Idle bus = both high.
  this->data_pin_->digital_write(true);
  this->clock_pin_->digital_write(true);

  this->sda_reg_ = reinterpret_cast<volatile uint32_t *>(
      GPIO_CFG_BASE + 4 * static_cast<InternalGPIOPin *>(this->data_pin_)->get_pin());
  this->scl_reg_ = reinterpret_cast<volatile uint32_t *>(
      GPIO_CFG_BASE + 4 * static_cast<InternalGPIOPin *>(this->clock_pin_)->get_pin());
  this->pwm_amounts_.resize(5, 0);
}

void SM2135::dump_config() {
  ESP_LOGCONFIG(TAG,
                "SM2135:\n"
                "  CW Current: %dmA\n"
                "  RGB Current: %dmA",
                10 + (this->cw_current_ * 5), 10 + (this->rgb_current_ * 5));
  LOG_PIN("  Data Pin: ", this->data_pin_);
  LOG_PIN("  Clock Pin: ", this->clock_pin_);
}

void SM2135::write_byte_(uint8_t data) {
  for (uint8_t mask = 0x80; mask; mask >>= 1) {
    if (mask & data) {
      this->sm2135_set_high_(this->data_pin_);
    } else {
      this->sm2135_set_low_(this->data_pin_);
    }

    delayMicroseconds(1);
    this->sm2135_set_high_(this->clock_pin_);
    delayMicroseconds(2);
    this->sm2135_set_low_(clock_pin_);
  }

  // ACK clock: hold data low (the chip pulls it low too), so the push-pull pin never fights it
  this->sm2135_set_low_(this->data_pin_);
  delayMicroseconds(1);
  this->sm2135_set_high_(this->clock_pin_);
  delayMicroseconds(2);
  this->sm2135_set_low_(this->clock_pin_);
  delayMicroseconds(1);
}

void SM2135::sm2135_start_() {
  this->sm2135_set_low_(this->data_pin_);
  delayMicroseconds(4);
  this->sm2135_set_low_(this->clock_pin_);
}

void SM2135::sm2135_stop_() {
  this->sm2135_set_low_(this->data_pin_);
  delayMicroseconds(4);
  this->sm2135_set_high_(this->clock_pin_);
  delayMicroseconds(4);
  this->sm2135_set_high_(this->data_pin_);
  delayMicroseconds(4);
}

void SM2135::write_buffer_(uint8_t *buffer, uint8_t size) {
  this->sm2135_start_();

  this->data_pin_->digital_write(false);
  for (uint32_t i = 0; i < size; i++) {
    this->write_byte_(buffer[i]);
  }

  this->sm2135_stop_();
}

void SM2135::write_rgb_frame_() {
  this->sm2135_start_();
  this->write_byte_(SM2135_ADDR_MC);
  this->write_byte_(current_mask_);
  this->write_byte_(SM2135_RGB);
  this->write_byte_(this->pwm_amounts_[0]);
  this->write_byte_(this->pwm_amounts_[1]);
  this->write_byte_(this->pwm_amounts_[2]);
  this->sm2135_stop_();
}

void SM2135::write_cw_frame_(uint32_t gap_us) {
  this->sm2135_start_();
  this->write_byte_(SM2135_ADDR_MC);
  this->write_byte_(current_mask_);
  this->write_byte_(SM2135_CW);
  this->sm2135_stop_();
  delayMicroseconds(gap_us);
  this->sm2135_start_();
  this->write_byte_(SM2135_ADDR_C);
  this->write_byte_(this->pwm_amounts_[3]);
  this->write_byte_(this->pwm_amounts_[4]);
  this->sm2135_stop_();
}

// Runs every 500 us. Keeps RGB time : CW time at 3 : 2: when an interrupt (WiFi) holds the CPU and one
// group stays on too long, the other group gets the same extra time right after, so no visible blink.
void SM2135::timer_isr_(uint8_t arg) {
  (void) arg;
  SM2135 *self = instance_;
  if (self == nullptr)
    return;
  // FIQ (WiFi) off too: a frame cut in half by a 1-2 ms WiFi interrupt leaves the chip half switched (blink).
  const int fiq_was_off = portDISABLE_FIQ();
  const uint32_t now = clock_ticks();
  const uint32_t el = clock_us(self->isr_last_, now);
  self->isr_last_ = now;
  if (el > self->st_gap_max_)
    self->st_gap_max_ = el;
  if (el > 700)
    self->st_late_++;
  // RGB gets 60 % of the time, CW 40 % (weights 2 and 3): the colour LEDs are much weaker than the white ones.
  int32_t bal = self->balance_ + (self->rgb_active_ ? 2 * (int32_t) el : -3 * (int32_t) el);
  if (bal > 40000)
    bal = 40000;
  if (bal < -40000)
    bal = -40000;
  if (self->rgb_active_ && bal >= 1000) {
    self->write_cw_frame_(20);
    self->rgb_active_ = false;
    self->isr_count_++;
  } else if (!self->rgb_active_ && bal <= -1000) {
    self->write_rgb_frame_();
    self->rgb_active_ = true;
    self->isr_count_++;
  }
  self->balance_ = bal;
  const uint32_t dur = clock_us(now, clock_ticks());
  if (dur > self->st_dur_max_)
    self->st_dur_max_ = dur;
  restore_timer0_read();
  if (!fiq_was_off)
    portENABLE_FIQ();
}

void SM2135::write_single_() {
  const bool color_on = this->pwm_amounts_[0] || this->pwm_amounts_[1] || this->pwm_amounts_[2];
  if (!color_on && this->separate_modes_) {
    this->write_cw_frame_(1000);
  } else if (this->separate_modes_) {
    this->write_rgb_frame_();
  } else {
    this->sm2135_start_();
    this->write_byte_(SM2135_ADDR_MC);
    this->write_byte_(current_mask_);
    this->write_byte_(SM2135_RGB);
    for (int k = 0; k < 5; k++)
      this->write_byte_(this->pwm_amounts_[k]);
    this->sm2135_stop_();
  }
}

void SM2135::loop() {
  const bool color_on = this->pwm_amounts_[0] || this->pwm_amounts_[1] || this->pwm_amounts_[2];
  const bool white_on = this->pwm_amounts_[3] || this->pwm_amounts_[4];
  // Not in the first 20 s after boot, so WiFi joins first.
  const bool mix = this->separate_modes_ && color_on && white_on && millis() > 20000;
  if (mix && !this->timer_on_) {
    instance_ = this;
    if (!this->clock_on_) {
      bk_timer_initialize_us(CLOCK_TIMER, 100000000UL, (void *) &clock_noop);
      this->clock_on_ = true;
    }
    this->write_rgb_frame_();
    this->rgb_active_ = true;
    this->balance_ = 0;
    this->isr_last_ = clock_ticks();
    bk_timer_initialize_us(MUX_TIMER, 500, (void *) &SM2135::timer_isr_);
    this->timer_on_ = true;
    ESP_LOGD(TAG, "mux on");
  } else if (!mix && this->timer_on_) {
    bk_timer_stop(MUX_TIMER);  // the ISR never runs half-way: it finishes before we continue here
    this->timer_on_ = false;
    this->update_ = true;
    ESP_LOGD(TAG, "mux off");
  }
  if (!this->timer_on_ && this->update_) {
    this->update_ = false;
    this->write_single_();
  }
  if (millis() - this->d_log_ >= 5000) {
    this->d_log_ = millis();
    this->stat_frames = this->isr_count_;
    this->stat_late = this->st_late_;
    this->stat_gap_max = this->st_gap_max_;
    this->stat_dur_max = this->st_dur_max_;
    if (this->timer_on_)
      ESP_LOGI(TAG, "mux: %u frames, %u off-time, max gap %u us, max write %u us", (unsigned) this->stat_frames,
               (unsigned) this->stat_late, (unsigned) this->stat_gap_max, (unsigned) this->stat_dur_max);
    this->isr_count_ = 0;
    this->st_late_ = 0;
    this->st_gap_max_ = 0;
    this->st_dur_max_ = 0;
  }
}

void SM2135::write_channel(uint8_t channel, float state) {
  auto value = static_cast<uint8_t>(state * 0xff);
  if (this->pwm_amounts_[channel] != value) {
    this->update_ = true;
    this->update_channel_ = channel;
  }
  this->pwm_amounts_[channel] = value;
}

void SM2135::sm2135_set_low_(GPIOPin *pin) {
  volatile uint32_t *reg = pin == this->data_pin_ ? this->sda_reg_ : this->scl_reg_;
  *reg = *reg & ~GPIO_OUT_BIT;
}

void SM2135::sm2135_set_high_(GPIOPin *pin) {
  volatile uint32_t *reg = pin == this->data_pin_ ? this->sda_reg_ : this->scl_reg_;
  *reg = *reg | GPIO_OUT_BIT;
}

}  // namespace esphome::sm2135
