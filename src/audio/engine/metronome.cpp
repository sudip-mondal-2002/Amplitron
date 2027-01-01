#include "audio/engine/metronome.h"

#include <algorithm>
#include <cmath>

namespace Amplitron {

static constexpr float kTwoPi = 6.28318530718f;

Metronome::Metronome() { update_timing(); }

void Metronome::set_enabled(bool enabled) { enabled_.store(enabled, std::memory_order_relaxed); }

bool Metronome::is_enabled() const { return enabled_.load(std::memory_order_relaxed); }

void Metronome::toggle() {
    bool current = enabled_.load(std::memory_order_relaxed);
    while (!enabled_.compare_exchange_weak(current, !current, std::memory_order_relaxed,
                                           std::memory_order_relaxed)) {
    }
}

void Metronome::set_bpm(int bpm) {
    bpm_.store(std::max(40, std::min(bpm, 240)), std::memory_order_relaxed);
}

int Metronome::get_bpm() const { return bpm_.load(std::memory_order_relaxed); }

void Metronome::set_volume(float volume) {
    volume_.store(clamp(volume, 0.0f, 1.0f), std::memory_order_relaxed);
}

float Metronome::get_volume() const { return volume_.load(std::memory_order_relaxed); }

void Metronome::set_beats_per_bar(int beats) {
    beats_per_bar_.store(std::max(1, std::min(beats, 12)), std::memory_order_relaxed);
}

int Metronome::get_beats_per_bar() const { return beats_per_bar_.load(std::memory_order_relaxed); }

void Metronome::set_beat_unit(int beat_unit) {
    beat_unit_.store((beat_unit >= 6) ? 8 : 4, std::memory_order_relaxed);
}

int Metronome::get_beat_unit() const { return beat_unit_.load(std::memory_order_relaxed); }

void Metronome::set_accent_enabled(bool enabled) {
    accent_enabled_.store(enabled, std::memory_order_relaxed);
}

bool Metronome::is_accent_enabled() const {
    return accent_enabled_.load(std::memory_order_relaxed);
}

void Metronome::set_subdivision(MetronomeSubdivision subdivision) {
    int clamped = std::max(1, std::min(static_cast<int>(subdivision), 4));
    subdivision_.store(clamped, std::memory_order_relaxed);
}

MetronomeSubdivision Metronome::get_subdivision() const {
    return static_cast<MetronomeSubdivision>(subdivision_.load(std::memory_order_relaxed));
}

int Metronome::get_current_beat() const { return current_beat_.load(std::memory_order_relaxed); }

void Metronome::set_sample_rate(int sample_rate) {
    sample_rate_.store(sample_rate, std::memory_order_relaxed);
    update_timing();
}

void Metronome::reset() {
    metronome_sample_counter_ = 0.0;
    metronome_click_samples_remaining_ = 0;
    metronome_click_env_ = 0.0f;
    metronome_click_phase_ = 0.0f;
    metronome_click_gain_ = 0.75f;
    metronome_beat_index_ = 0;
    metronome_subdivision_index_ = 0;
    current_beat_.store(0, std::memory_order_relaxed);
    update_timing();
}

void Metronome::update_timing() {
    const int bpm = bpm_.load(std::memory_order_relaxed);
    const int sample_rate = sample_rate_.load(std::memory_order_relaxed);
    const int subdiv = std::max(1, subdivision_.load(std::memory_order_relaxed));
    const int beat_unit = beat_unit_.load(std::memory_order_relaxed);
    if (sample_rate <= 0) {
        metronome_samples_per_beat_ = 0.0;
        metronome_samples_per_tick_ = 0.0;
        metronome_downbeat_phase_inc_ = 0.0f;
        metronome_beat_phase_inc_ = 0.0f;
        metronome_subdiv_phase_inc_ = 0.0f;
        metronome_click_samples_total_ = 0;
        metronome_beat_click_samples_ = 0;
        metronome_subdiv_click_samples_ = 0;
        metronome_click_decay_ = 0.0f;
        metronome_beat_click_decay_ = 0.0f;
        metronome_subdiv_click_decay_ = 0.0f;
        return;
    }

    const double beat_scale = (beat_unit == 8) ? 0.5 : 1.0;
    metronome_samples_per_beat_ =
        ((static_cast<double>(sample_rate) * 60.0) / static_cast<double>(bpm)) * beat_scale;
    if (metronome_samples_per_beat_ < 1.0) {
        metronome_samples_per_beat_ = 1.0;
    }
    metronome_samples_per_tick_ =
        std::max(1.0, metronome_samples_per_beat_ / static_cast<double>(subdiv));

    constexpr float kBeatClickLengthSec = 0.01f;
    constexpr float kSubdivClickLengthSec = 0.006f;
    const int beat_samples =
        std::max(1, static_cast<int>(sample_rate * kBeatClickLengthSec + 0.5f));
    const int subdiv_samples =
        std::max(1, static_cast<int>(sample_rate * kSubdivClickLengthSec + 0.5f));
    metronome_beat_click_samples_ = beat_samples;
    metronome_subdiv_click_samples_ = subdiv_samples;
    metronome_click_samples_total_ = beat_samples;

    constexpr float kDownbeatFreq = 1500.0f;
    constexpr float kBeatFreq = 1000.0f;
    constexpr float kSubdivisionFreq = 750.0f;
    metronome_downbeat_phase_inc_ = (kTwoPi * kDownbeatFreq) / static_cast<float>(sample_rate);
    metronome_beat_phase_inc_ = (kTwoPi * kBeatFreq) / static_cast<float>(sample_rate);
    metronome_subdiv_phase_inc_ = (kTwoPi * kSubdivisionFreq) / static_cast<float>(sample_rate);
    if (metronome_click_samples_remaining_ <= 0) {
        metronome_click_phase_inc_ = metronome_beat_phase_inc_;
    }

    const float target = 0.001f;
    metronome_beat_click_decay_ = std::exp(std::log(target) / static_cast<float>(beat_samples));
    metronome_subdiv_click_decay_ = std::exp(std::log(target) / static_cast<float>(subdiv_samples));
    if (metronome_click_samples_remaining_ <= 0) {
        metronome_click_decay_ = metronome_beat_click_decay_;
    }
}

float Metronome::next_sample() {
    const bool metronome_target = enabled_.load(std::memory_order_relaxed);
    const bool just_enabled = (metronome_target != metronome_enabled_) && metronome_target;
    if (metronome_target != metronome_enabled_) {
        metronome_enabled_ = metronome_target;
        metronome_sample_counter_ = 0.0;
        metronome_click_samples_remaining_ = 0;
        metronome_click_env_ = 0.0f;
        metronome_click_phase_ = 0.0f;
        metronome_beat_index_ = 0;
        metronome_subdivision_index_ = 0;
        current_beat_.store(0, std::memory_order_relaxed);
    }

    const int bpm_state = bpm_.load(std::memory_order_relaxed);
    const bool bpm_changed = (bpm_state != metronome_bpm_);
    if (bpm_changed) {
        metronome_bpm_ = bpm_state;
    }

    const float volume_state = volume_.load(std::memory_order_relaxed);
    if (volume_state != metronome_volume_) {
        metronome_volume_ = volume_state;
    }

    const int beats_state = beats_per_bar_.load(std::memory_order_relaxed);
    if (beats_state != metronome_beats_per_bar_) {
        metronome_beats_per_bar_ = beats_state;
        if (metronome_beat_index_ >= metronome_beats_per_bar_) {
            metronome_beat_index_ = 0;
            metronome_subdivision_index_ = 0;
            current_beat_.store(0, std::memory_order_relaxed);
        }
    }

    const int beat_unit_state = beat_unit_.load(std::memory_order_relaxed);
    const bool beat_unit_changed = (beat_unit_state != metronome_beat_unit_);
    if (beat_unit_changed) {
        metronome_beat_unit_ = beat_unit_state;
    }

    metronome_accent_enabled_ = accent_enabled_.load(std::memory_order_relaxed);

    const int subdiv_state = subdivision_.load(std::memory_order_relaxed);
    const bool subdiv_changed = (subdiv_state != metronome_subdivision_);
    if (subdiv_changed) {
        const int prev_subdiv = std::max(1, metronome_subdivision_);
        metronome_subdivision_ = subdiv_state;
        metronome_subdivision_index_ =
            std::min(metronome_subdivision_ - 1,
                     (metronome_subdivision_index_ * metronome_subdivision_) / prev_subdiv);
    }

    const bool timing_dirty = bpm_changed || subdiv_changed || beat_unit_changed;
    if (timing_dirty) {
        update_timing();
        if (metronome_enabled_ && !just_enabled) {
            if (metronome_sample_counter_ <= 0.0 ||
                metronome_sample_counter_ > metronome_samples_per_tick_) {
                metronome_sample_counter_ = metronome_samples_per_tick_;
            }
        }
    }

    metronome_bpm_smoothed_ +=
        metronome_bpm_smooth_alpha_ * (metronome_bpm_ - metronome_bpm_smoothed_);
    metronome_volume_smoothed_ +=
        metronome_volume_smooth_alpha_ * (metronome_volume_ - metronome_volume_smoothed_);

    const int sample_rate = sample_rate_.load(std::memory_order_relaxed);
    if (metronome_bpm_smoothed_ > 0.0f && sample_rate > 0) {
        const double beat_scale = (metronome_beat_unit_ == 8) ? 0.5 : 1.0;
        metronome_samples_per_beat_ =
            std::max(1.0, ((static_cast<double>(sample_rate) * 60.0) / metronome_bpm_smoothed_) *
                              beat_scale);
        metronome_samples_per_tick_ = std::max(
            1.0, metronome_samples_per_beat_ / static_cast<double>(metronome_subdivision_));
    }

    if (!metronome_enabled_ || metronome_samples_per_tick_ <= 0.0) {
        return 0.0f;
    }

    metronome_sample_counter_ -= 1.0;
    if (metronome_sample_counter_ <= 0.0) {
        metronome_sample_counter_ += metronome_samples_per_tick_;
        if (metronome_subdivision_index_ == 0) {
            if (metronome_beat_index_ == 0 && metronome_accent_enabled_) {
                metronome_click_phase_inc_ = metronome_downbeat_phase_inc_;
                metronome_click_gain_ = 1.0f;
            } else {
                metronome_click_phase_inc_ = metronome_beat_phase_inc_;
                metronome_click_gain_ = 0.75f;
            }
            metronome_click_samples_total_ = metronome_beat_click_samples_;
            metronome_click_decay_ = metronome_beat_click_decay_;
        } else {
            metronome_click_phase_inc_ = metronome_subdiv_phase_inc_;
            metronome_click_gain_ = 0.45f;
            metronome_click_samples_total_ = metronome_subdiv_click_samples_;
            metronome_click_decay_ = metronome_subdiv_click_decay_;
        }
        current_beat_.store(metronome_beat_index_, std::memory_order_relaxed);
        metronome_click_samples_remaining_ = metronome_click_samples_total_;
        metronome_click_env_ = 1.0f;
        metronome_click_phase_ = 0.0f;

        ++metronome_subdivision_index_;
        if (metronome_subdivision_index_ >= metronome_subdivision_) {
            metronome_subdivision_index_ = 0;
            metronome_beat_index_ = (metronome_beat_index_ + 1) % metronome_beats_per_bar_;
        }
    }

    if (metronome_click_samples_remaining_ <= 0) {
        return 0.0f;
    }

    float click = std::sin(metronome_click_phase_) * metronome_click_env_ *
                  metronome_volume_smoothed_ * metronome_click_gain_;
    metronome_click_phase_ += metronome_click_phase_inc_;
    if (metronome_click_phase_ >= kTwoPi) {
        metronome_click_phase_ -= kTwoPi;
    }
    metronome_click_env_ *= metronome_click_decay_;
    --metronome_click_samples_remaining_;
    return click;
}

}  // namespace Amplitron
