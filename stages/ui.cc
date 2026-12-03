// Copyright 2017 Emilie Gillet.
//
// Author: Emilie Gillet (emilie.o.gillet@gmail.com)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
// 
// See http://creativecommons.org/licenses/MIT/ for more information.
//
// -----------------------------------------------------------------------------
//
// User interface

#include "stages/ui.h"

#include <algorithm>

#include "stmlib/system/system_clock.h"

using namespace std;
using namespace stmlib;

const int32_t kLongPressDuration = 1000;

// AJH: holding this button for this long (ms) on a standalone module toggles
// the harmonic oscillator (ouroboros) mode. Button 0 is the leftmost one.
const int kOuroborosToggleSwitch = 0;
const int32_t kOuroborosTogglePressDuration = 5000;

namespace stages {

/* static */
const LedColor Ui::palette_[4] = {
  LED_COLOR_GREEN,
  LED_COLOR_YELLOW,
  LED_COLOR_RED,
  LED_COLOR_OFF
};

// #define DIMMER_LEDS

void Ui::Init(Settings* settings, ChainState* chain_state) {
  leds_.Init();
  switches_.Init();
  
  system_clock.Init();
  fill(&press_time_[0], &press_time_[kNumSwitches], 0);
  ouroboros_toggle_press_time_ = 0;
  ouroboros_toggle_switch_consumed_ = false;
  
  settings_ = settings;
  mode_ = UI_MODE_NORMAL;
  chain_state_ = chain_state;
  
  if (switches_.pressed_immediate(0)) {
    State* state = settings_->mutable_state();
    if (state->color_blind == 1) {
      state->color_blind = 0; 
    } else {
      state->color_blind = 1; 
    }
    settings_->SaveState();
  }
  
  fill(&slider_led_counter_[0], &slider_led_counter_[kNumLEDs], 0);
}

void Ui::Poll() {
  system_clock.Tick();
  UpdateLEDs();
  
  switches_.Debounce();

  if (mode_ == UI_MODE_NORMAL) {
    PollOuroborosToggle();
    chain_state_->set_forced_ouroboros(
        settings_->state().ouroboros_mode == 1 && chain_state_->standalone());
  }
  
  if (chain_state_->ouroboros()) {
    State* s = settings_->mutable_state();
    for (int i = 0; i < kNumSwitches; ++i) {
      // HACK: sanitize segment type in Ouroboros mode to disable alt type.
      s->segment_configuration[i] = \
          (s->segment_configuration[i] & 0x4) | \
          ((s->segment_configuration[i] & 0x3) % 3);
      if (switch_pressed(i)) {
        if (press_time_[i] != -1) {
          ++press_time_[i];
        }
        if (press_time_[i] > kLongPressDuration) {
          uint8_t loop_bit = s->segment_configuration[i] & 0x4;
          uint8_t type_bits = s->segment_configuration[i] & 0x03;
          s->segment_configuration[i] = type_bits | (4 - loop_bit);
          settings_->SaveState();
          press_time_[i] = -1;
        }
      } else {
        if (press_time_[i] > 0) {
          uint8_t loop_bit = s->segment_configuration[i] & 0x4;
          uint8_t type_bits = s->segment_configuration[i] & 0x03;
          s->segment_configuration[i] = ((type_bits + 1) % 3) | loop_bit;
          settings_->SaveState();
        }
        press_time_[i] = 0;
      }
    }
  } else {
    ChainState::ChannelBitmask pressed = 0;
    for (int i = 0; i < kNumSwitches; ++i) {
      if (switch_pressed(i)) {
        pressed |= 1 << i;
      }
    }
    chain_state_->set_local_switch_pressed(pressed);
  }
}

// AJH: once the toggle has fired, the button is hidden from the rest of the
// UI until it is released, so that the release (or keeping it held) does not
// also change a segment.
bool Ui::switch_pressed(int i) const {
  if (i == kOuroborosToggleSwitch && ouroboros_toggle_switch_consumed_) {
    return false;
  }
  return switches_.pressed(i);
}

void Ui::PollOuroborosToggle() {
  if (!switches_.pressed(kOuroborosToggleSwitch)) {
    ouroboros_toggle_press_time_ = 0;
    ouroboros_toggle_switch_consumed_ = false;
    return;
  }
  if (ouroboros_toggle_switch_consumed_ || !chain_state_->standalone()) {
    return;
  }
  State* s = settings_->mutable_state();
  if (ouroboros_toggle_press_time_ == 0) {
    // Holding the button also triggers the normal long press actions (loop
    // after about 1s, alternate segment type after 3s). Remember the segment
    // settings now, so that they can be put back when the toggle fires.
    copy(
        &s->segment_configuration[0],
        &s->segment_configuration[kNumSwitches],
        &saved_segment_configuration_[0]);
  }
  if (++ouroboros_toggle_press_time_ >= kOuroborosTogglePressDuration) {
    copy(
        &saved_segment_configuration_[0],
        &saved_segment_configuration_[kNumSwitches],
        &s->segment_configuration[0]);
    s->ouroboros_mode = s->ouroboros_mode == 1 ? 0 : 1;
    settings_->SaveState();
    ouroboros_toggle_switch_consumed_ = true;
  }
}

inline uint8_t Ui::FadePattern(uint8_t shift, uint8_t phase) const {
  uint8_t x = system_clock.milliseconds() >> shift;
  x += phase;
  x &= 0x1f;
  return x <= 0x10 ? x : 0x1f - x;
}

void Ui::UpdateLEDs() {
  leds_.Clear();

  if (mode_ == UI_MODE_FACTORY_TEST) {
    size_t counter = (system_clock.milliseconds() >> 8) % 3;
    for (size_t i = 0; i < kNumChannels; ++i) {
      if (slider_led_counter_[i] == 0) {
        leds_.set(LED_GROUP_UI + i, palette_[counter]);
        leds_.set(LED_GROUP_SLIDER + i,
                  counter == 0 ? LED_COLOR_GREEN : LED_COLOR_OFF);
      } else if (slider_led_counter_[i] == 1) {
        leds_.set(LED_GROUP_UI + i, LED_COLOR_GREEN);
        leds_.set(LED_GROUP_SLIDER + i, LED_COLOR_OFF);
      } else {
        leds_.set(LED_GROUP_UI + i, LED_COLOR_GREEN);
        leds_.set(LED_GROUP_SLIDER + i, LED_COLOR_GREEN);
      }
    }
  } else if (chain_state_->discovering_neighbors()) {
    size_t counter = system_clock.milliseconds() >> 5;
    size_t n = chain_state_->size() * kNumChannels;
    counter = counter % (2 * n - 2);
    if (counter >= n) {
      counter = 2 * n - 2 - counter;
    }
    if (counter >= chain_state_->index() * kNumChannels) {
      counter -= chain_state_->index() * kNumChannels;
      if (counter < kNumChannels) {
        leds_.set(LED_GROUP_UI + counter, LED_COLOR_YELLOW);
        leds_.set(LED_GROUP_SLIDER + counter, LED_COLOR_GREEN);
      }
    }
  } else {
    uint8_t pwm = system_clock.milliseconds() & 0xf;
    uint8_t fade_patterns[4] = {
      0xf,  // NONE
      FadePattern(4, 0),  // START
      FadePattern(4, 0x0f),  // END
      FadePattern(4, 0x08),  // SELF
    };
    for (size_t i = 0; i < kNumChannels; ++i) {
      uint8_t configuration = settings_->state().segment_configuration[i];
      uint8_t type = configuration & 0x3;
      uint8_t loop_status = chain_state_->loop_status(i);

      // Do not display alternating LEDs in ouroboros mode.
      // AJH: in ouroboros mode, ChainState::Configure() no longer runs, so
      // loop_status_ is stale (e.g. button 0's 1s long press during the
      // 5s toggle hold left channel 0 at LOOP_STATUS_SELF). Derive the LED
      // state purely from the waveform (loop) bit instead.
      if (chain_state_->ouroboros()) {
        loop_status = (configuration & 0x4) ? 3 : 0;
      }
      
      // Brightness is determined by loop_status.
      int brightness = fade_patterns[loop_status];
      
      // HACK to have the rainbow LED pattern in looping alt mode.
      LedColor color = palette_[type % 3];
      if (loop_status == 3 && type == 3) {
        brightness = FadePattern(5, i);
        uint8_t rainbow = FadePattern(9, i * 2);
        uint8_t high = (rainbow >> 2) & 0x3;
        uint8_t low = rainbow & 0x3;
        if ((pwm & 0x3) >= low) {
          color = palette_[high == 3 ? 1 : high];
        } else {
          high = (high + 1) & 0x3;
          color = palette_[high == 3 ? 1 : high];
        }
      }
      if (settings_->state().color_blind == 1) {
        if (type == 0) {
          color = LED_COLOR_GREEN;
          uint8_t modulation = FadePattern(6, 13 - (2 * i)) >> 1;
          brightness = brightness * (7 + modulation) >> 4;
        } else if (type == 1) {
          color = LED_COLOR_YELLOW;
          brightness = brightness >= 0x8 ? 0xf : 0;
        } else if (type == 2) {
          color = LED_COLOR_RED;
          brightness = brightness >= 0xc ? 0x1 : 0;
        }
      }
      leds_.set(
          LED_GROUP_UI + i,
          (brightness >= pwm && brightness != 0) ? color : LED_COLOR_OFF);
#ifdef DIMMER_LEDS
      if (!(pwm & 3)) {
#else 
      if (1) {
#endif  // DIMMER_LEDS
        leds_.set(
            LED_GROUP_SLIDER + i,
            slider_led_counter_[i] ? LED_COLOR_GREEN : LED_COLOR_OFF);
        if (slider_led_counter_[i]) {
          --slider_led_counter_[i];
        }
      }
    }
  }
  leds_.Write();
}

}  // namespace stages
