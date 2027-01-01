#include <cmath>
#include <vector>

#include "audio/engine/audio_engine.h"
#include "audio/engine/metronome.h"
#include "test_fixtures.h"
#include "test_framework.h"

using namespace Amplitron;

namespace {

struct ClickEvent {
    int onset_sample = 0;
    float peak_amplitude = 0.0f;
    float dominant_freq_hz = 0.0f;
    int beat_index = 0;
};

float tone_magnitude(const std::vector<float>& buf, int start, int len, int sample_rate,
                     float freq_hz) {
    double re = 0.0;
    double im = 0.0;
    const double omega = 2.0 * 3.14159265358979323846 * freq_hz / static_cast<double>(sample_rate);
    const int end = std::min(static_cast<int>(buf.size()), start + len);
    for (int i = start; i < end; ++i) {
        const double angle = omega * static_cast<double>(i - start);
        re += static_cast<double>(buf[i]) * std::cos(angle);
        im += static_cast<double>(buf[i]) * std::sin(angle);
    }
    return static_cast<float>(std::sqrt(re * re + im * im));
}

std::vector<ClickEvent> capture_clicks(Metronome& met, int total_samples, int sample_rate,
                                       int cooldown_samples = 600) {
    std::vector<float> samples(static_cast<size_t>(total_samples), 0.0f);
    std::vector<int> beats(static_cast<size_t>(total_samples), 0);
    for (int i = 0; i < total_samples; ++i) {
        samples[i] = met.next_sample();
        beats[i] = met.get_current_beat();
    }

    std::vector<ClickEvent> events;
    const int window = std::max(1, static_cast<int>(sample_rate * 0.01f));
    int i = 0;
    while (i < total_samples) {
        if (std::abs(samples[i]) > 1e-4f) {
            // Note: sample[0] of a click is sin(0) == 0, so the first non-zero sample is onset + 1.
            const int onset = (i > 0 && std::abs(samples[i - 1]) <= 1e-6f) ? (i - 1) : i;
            float peak = 0.0f;
            const int win_end = std::min(total_samples, onset + window);
            for (int j = onset; j < win_end; ++j) {
                peak = std::max(peak, std::abs(samples[j]));
            }

            const float candidates[] = {750.0f, 1000.0f, 1500.0f};
            float best_freq = candidates[0];
            float best_mag = -1.0f;
            for (float f : candidates) {
                float mag = tone_magnitude(samples, onset, window, sample_rate, f);
                if (mag > best_mag) {
                    best_mag = mag;
                    best_freq = f;
                }
            }
            events.push_back({onset, peak, best_freq, beats[i]});
            i = onset + cooldown_samples;
        } else {
            ++i;
        }
    }
    return events;
}

}  // namespace

// 1. Test basic initialization and defaults
TEST_F(AudioEngineTest, metronome_initial_state) {
    ASSERT_FALSE(engine.get_metronome_enabled());
    ASSERT_EQ(engine.get_metronome_bpm(), 120);
    ASSERT_EQ(engine.get_metronome_volume(), 0.5f);
    ASSERT_EQ(engine.get_metronome_beats_per_bar(), 4);
    ASSERT_TRUE(engine.get_metronome_accent_enabled());
    ASSERT_EQ(static_cast<int>(engine.get_metronome_subdivision()),
              static_cast<int>(MetronomeSubdivision::Quarter));
    ASSERT_EQ(engine.get_metronome_current_beat(), 0);
}

// 2. Test toggle functionality
TEST_F(AudioEngineTest, metronome_toggle_state) {
    engine.toggle_metronome();
    ASSERT_TRUE(engine.get_metronome_enabled());

    engine.toggle_metronome();
    ASSERT_FALSE(engine.get_metronome_enabled());
}

// 3. Test BPM boundaries and targets (40 to 240)
TEST_F(AudioEngineTest, metronome_bpm_boundaries) {
    // Test lower boundary
    engine.set_metronome_bpm(40);
    ASSERT_EQ(engine.get_metronome_bpm(), 40);

    // Test standard target
    engine.set_metronome_bpm(120);
    ASSERT_EQ(engine.get_metronome_bpm(), 120);

    // Test upper boundary
    engine.set_metronome_bpm(240);
    ASSERT_EQ(engine.get_metronome_bpm(), 240);
}

// 4. Test sample rate sync (core timing fix)
TEST_F(AudioEngineTest, metronome_sample_rate_sync) {
    engine.set_sample_rate(48000);
    engine.start();
    ASSERT_EQ(engine.get_sample_rate(), 48000);
}

// 5. Test volume parameter targeting
TEST_F(AudioEngineTest, metronome_volume_targeting) {
    engine.set_metronome_volume(0.9f);
    ASSERT_EQ(engine.get_metronome_volume(), 0.9f);

    engine.set_metronome_volume(0.0f);
    ASSERT_EQ(engine.get_metronome_volume(), 0.0f);
}

TEST(Metronome_DirectUnitTests) {
    Metronome met;

    // 1. Initial State
    ASSERT_FALSE(met.is_enabled());
    ASSERT_EQ(met.get_bpm(), 120);
    ASSERT_NEAR(met.get_volume(), 0.5f, 1e-6f);

    // 2. Toggle and Setters
    met.toggle();
    ASSERT_TRUE(met.is_enabled());
    met.set_bpm(10);  // clamps to 40
    ASSERT_EQ(met.get_bpm(), 40);
    met.set_bpm(300);  // clamps to 240
    ASSERT_EQ(met.get_bpm(), 240);
    met.set_volume(-0.5f);  // clamps to 0.0
    ASSERT_NEAR(met.get_volume(), 0.0f, 1e-6f);
    met.set_volume(1.5f);  // clamps to 1.0
    ASSERT_NEAR(met.get_volume(), 1.0f, 1e-6f);

    // 3. Sample Rate edge case <= 0
    met.set_sample_rate(0);
    met.test_samples_per_beat() = 0.0;
    ASSERT_NEAR(met.test_samples_per_beat(), 0.0, 1e-6f);

    // Restore sample rate
    met.set_sample_rate(48000);

    // 4. Reset
    met.reset();
    ASSERT_NEAR(met.test_sample_counter(), 0.0, 1e-6f);
    ASSERT_EQ(met.test_click_samples_remaining(), 0);

    // 5. samples_per_beat < 1.0 (Low sample rate + High BPM)
    met.set_sample_rate(1);
    met.set_bpm(240);
    ASSERT_NEAR(met.test_samples_per_beat(), 1.0, 1e-6f);

    // 6. next_sample edge cases
    met.set_sample_rate(48000);
    met.set_bpm(120);
    met.set_volume(1.0f);
    met.set_enabled(true);

    // Call next_sample() once to process state changes
    met.next_sample();

    // Phase wrap-around
    bool generated_click = false;
    for (int i = 0; i < 100; ++i) {
        float sample = met.next_sample();
        if (std::abs(sample) > 0.0f) {
            generated_click = true;
        }
    }
    ASSERT_TRUE(generated_click);

    // 7. timing_dirty with counter out of bounds
    met.set_bpm(60);
    met.test_sample_counter() = -5.0;  // out of bounds (<= 0)
    met.next_sample();                 // timing_dirty reset counter to samples_per_beat
    ASSERT_GT(met.test_sample_counter(), 0.0);

    // 8. timing_dirty with counter > samples_per_beat
    met.set_bpm(40);
    met.next_sample();
    met.test_sample_counter() = 50000.0;
    met.set_bpm(240);
    met.next_sample();  // timing_dirty should trigger: sample_counter > samples_per_beat (12000.0)
    ASSERT_NEAR(met.test_sample_counter(), 11999.0, 1e-6f);
}

TEST(Metronome_BeatsPerBarAndSubdivisionClamping) {
    Metronome met;
    ASSERT_EQ(met.get_beats_per_bar(), 4);
    ASSERT_TRUE(met.is_accent_enabled());
    ASSERT_EQ(static_cast<int>(met.get_subdivision()),
              static_cast<int>(MetronomeSubdivision::Quarter));
    ASSERT_EQ(met.get_current_beat(), 0);

    met.set_beats_per_bar(0);
    ASSERT_EQ(met.get_beats_per_bar(), 1);
    met.set_beats_per_bar(24);
    ASSERT_EQ(met.get_beats_per_bar(), 12);

    met.set_subdivision(static_cast<MetronomeSubdivision>(0));
    ASSERT_EQ(static_cast<int>(met.get_subdivision()),
              static_cast<int>(MetronomeSubdivision::Quarter));
    met.set_subdivision(static_cast<MetronomeSubdivision>(99));
    ASSERT_EQ(static_cast<int>(met.get_subdivision()),
              static_cast<int>(MetronomeSubdivision::Sixteenth));
}

TEST(Metronome_DownbeatAccentTiming3_4) {
    Metronome met;
    constexpr int sr = 48000;
    constexpr int bpm = 120;
    constexpr int samples_per_beat = sr * 60 / bpm;  // 24000
    met.set_sample_rate(sr);
    met.set_bpm(bpm);
    met.set_volume(1.0f);
    met.set_beats_per_bar(3);
    met.set_accent_enabled(true);
    met.set_subdivision(MetronomeSubdivision::Quarter);
    met.set_enabled(true);

    // Capture 6 beats (2 full bars of 3/4)
    auto clicks = capture_clicks(met, samples_per_beat * 5 + 1000, sr);
    ASSERT_EQ(clicks.size(), 6u);

    for (size_t idx = 0; idx < clicks.size(); ++idx) {
        ASSERT_NEAR(static_cast<float>(clicks[idx].onset_sample),
                    static_cast<float>(idx * samples_per_beat), 1.0f);
        ASSERT_EQ(clicks[idx].beat_index, static_cast<int>(idx % 3));
        const float expected_freq = (idx % 3 == 0) ? 1500.0f : 1000.0f;
        ASSERT_NEAR(clicks[idx].dominant_freq_hz, expected_freq, 1.0f);
    }

    // Steady-state downbeat (bar 2, beat 0) must be louder than non-accented beat (bar 1, beat 1).
    ASSERT_GT(clicks[3].peak_amplitude, clicks[1].peak_amplitude * 1.15f);
}

TEST(Metronome_DownbeatAccentTiming6_8) {
    Metronome met;
    constexpr int sr = 48000;
    constexpr int bpm = 120;
    // In 6/8 (beat_unit = 8), each beat is an eighth note = half a quarter-note interval.
    constexpr int samples_per_eighth_beat = (sr * 60 / bpm) / 2;  // 12000
    met.set_sample_rate(sr);
    met.set_bpm(bpm);
    met.set_volume(1.0f);
    met.set_beats_per_bar(6);
    met.set_beat_unit(8);
    met.set_accent_enabled(true);
    met.set_subdivision(MetronomeSubdivision::Quarter);
    met.set_enabled(true);

    // Capture 7 beats (1 full 6/8 bar + next bar's downbeat)
    auto clicks = capture_clicks(met, samples_per_eighth_beat * 6 + 1000, sr);
    ASSERT_EQ(clicks.size(), 7u);
    ASSERT_NEAR(clicks[0].dominant_freq_hz, 1500.0f, 1.0f);
    for (int i = 1; i <= 5; ++i) {
        ASSERT_NEAR(clicks[i].dominant_freq_hz, 1000.0f, 1.0f);
        ASSERT_EQ(clicks[i].beat_index, i);
        ASSERT_NEAR(static_cast<float>(clicks[i].onset_sample),
                    static_cast<float>(i * samples_per_eighth_beat), 1.0f);
    }
    ASSERT_NEAR(clicks[6].dominant_freq_hz, 1500.0f, 1.0f);
    ASSERT_EQ(clicks[6].beat_index, 0);
    ASSERT_NEAR(static_cast<float>(clicks[6].onset_sample),
                static_cast<float>(6 * samples_per_eighth_beat), 1.0f);
}

TEST(Metronome_AccentDisabledUniformClicks) {
    Metronome met;
    constexpr int sr = 48000;
    constexpr int bpm = 120;
    constexpr int samples_per_beat = sr * 60 / bpm;
    met.set_sample_rate(sr);
    met.set_bpm(bpm);
    met.set_volume(1.0f);
    met.set_beats_per_bar(4);
    met.set_accent_enabled(false);
    met.set_enabled(true);

    auto clicks = capture_clicks(met, samples_per_beat * 4 + 1000, sr);
    ASSERT_EQ(clicks.size(), 5u);
    for (const auto& c : clicks) {
        ASSERT_NEAR(c.dominant_freq_hz, 1000.0f, 1.0f);
    }
    // Steady-state beat 2 and bar-2 beat 1 should have identical peak amplitude.
    ASSERT_NEAR(clicks[4].peak_amplitude, clicks[1].peak_amplitude, 0.02f);
}

TEST(Metronome_SubdivisionEighthTimingAndPitch) {
    Metronome met;
    constexpr int sr = 48000;
    constexpr int bpm = 120;
    constexpr int samples_per_beat = sr * 60 / bpm;           // 24000
    constexpr int samples_per_eighth = samples_per_beat / 2;  // 12000
    met.set_sample_rate(sr);
    met.set_bpm(bpm);
    met.set_volume(1.0f);
    met.set_beats_per_bar(4);
    met.set_accent_enabled(true);
    met.set_subdivision(MetronomeSubdivision::Eighth);
    met.set_enabled(true);

    // 1 bar of 4/4 eighth notes = 8 ticks + next downbeat = 9 ticks
    auto clicks = capture_clicks(met, samples_per_beat * 4 + 1000, sr);
    ASSERT_EQ(clicks.size(), 9u);

    for (size_t idx = 0; idx < clicks.size(); ++idx) {
        ASSERT_NEAR(static_cast<float>(clicks[idx].onset_sample),
                    static_cast<float>(idx * samples_per_eighth), 1.0f);
        if (idx == 0 || idx == 8) {
            ASSERT_NEAR(clicks[idx].dominant_freq_hz, 1500.0f, 1.0f);
        } else if (idx % 2 == 0) {
            ASSERT_NEAR(clicks[idx].dominant_freq_hz, 1000.0f, 1.0f);
        } else {
            ASSERT_NEAR(clicks[idx].dominant_freq_hz, 750.0f, 1.0f);
        }
    }
    // Main beat (steady state) must be louder than subdivision click.
    ASSERT_GT(clicks[2].peak_amplitude, clicks[1].peak_amplitude * 1.3f);
}

TEST(Metronome_SubdivisionTripletTimingAndPitch) {
    Metronome met;
    constexpr int sr = 48000;
    constexpr int bpm = 120;
    constexpr int samples_per_beat = sr * 60 / bpm;            // 24000
    constexpr int samples_per_triplet = samples_per_beat / 3;  // 8000
    met.set_sample_rate(sr);
    met.set_bpm(bpm);
    met.set_volume(1.0f);
    met.set_beats_per_bar(2);
    met.set_accent_enabled(true);
    met.set_subdivision(MetronomeSubdivision::Triplet);
    met.set_enabled(true);

    // 2/4 triplets: 6 ticks for bar 1 + downbeat of bar 2 = 7 ticks
    auto clicks = capture_clicks(met, samples_per_beat * 2 + 1000, sr);
    ASSERT_EQ(clicks.size(), 7u);

    for (size_t idx = 0; idx < clicks.size(); ++idx) {
        ASSERT_NEAR(static_cast<float>(clicks[idx].onset_sample),
                    static_cast<float>(idx * samples_per_triplet), 1.0f);
        if (idx == 0 || idx == 6) {
            ASSERT_NEAR(clicks[idx].dominant_freq_hz, 1500.0f, 1.0f);
        } else if (idx % 3 == 0) {
            ASSERT_NEAR(clicks[idx].dominant_freq_hz, 1000.0f, 1.0f);
        } else {
            ASSERT_NEAR(clicks[idx].dominant_freq_hz, 750.0f, 1.0f);
        }
    }
}

TEST(Metronome_SubdivisionSixteenthTimingAndPitch) {
    Metronome met;
    constexpr int sr = 48000;
    constexpr int bpm = 120;
    constexpr int samples_per_beat = sr * 60 / bpm;         // 24000
    constexpr int samples_per_16th = samples_per_beat / 4;  // 6000
    met.set_sample_rate(sr);
    met.set_bpm(bpm);
    met.set_volume(1.0f);
    met.set_beats_per_bar(4);
    met.set_accent_enabled(true);
    met.set_subdivision(MetronomeSubdivision::Sixteenth);
    met.set_enabled(true);

    // 1 beat of 16ths (4 ticks) + beat 2 onset = 5 ticks
    auto clicks = capture_clicks(met, samples_per_beat + 1000, sr);
    ASSERT_EQ(clicks.size(), 5u);

    for (size_t idx = 0; idx < clicks.size(); ++idx) {
        ASSERT_NEAR(static_cast<float>(clicks[idx].onset_sample),
                    static_cast<float>(idx * samples_per_16th), 1.0f);
    }
    ASSERT_NEAR(clicks[0].dominant_freq_hz, 1500.0f, 1.0f);
    ASSERT_NEAR(clicks[1].dominant_freq_hz, 750.0f, 1.0f);
    ASSERT_NEAR(clicks[2].dominant_freq_hz, 750.0f, 1.0f);
    ASSERT_NEAR(clicks[3].dominant_freq_hz, 750.0f, 1.0f);
    ASSERT_NEAR(clicks[4].dominant_freq_hz, 1000.0f, 1.0f);
}

TEST(Metronome_SubdivisionClickIsShorterAndTempoChangePreservesActiveClick) {
    Metronome met;
    constexpr int sr = 48000;
    met.set_sample_rate(sr);
    met.set_bpm(120);
    met.set_volume(1.0f);
    met.set_beats_per_bar(4);
    met.set_accent_enabled(true);
    met.set_subdivision(MetronomeSubdivision::Eighth);
    met.set_enabled(true);

    // Beat 1 downbeat starts at sample 0 (10 ms = 480 samples).
    // Change BPM mid-click after 100 samples: remaining click must stay 1500 Hz, not flip to 1000.
    std::vector<float> downbeat_tail(480, 0.0f);
    for (int i = 0; i < 100; ++i) {
        downbeat_tail[i] = met.next_sample();
    }
    met.set_bpm(140);
    for (int i = 100; i < 480; ++i) {
        downbeat_tail[i] = met.next_sample();
    }
    float mag_1500 = tone_magnitude(downbeat_tail, 100, 380, sr, 1500.0f);
    float mag_1000 = tone_magnitude(downbeat_tail, 100, 380, sr, 1000.0f);
    ASSERT_GT(mag_1500, mag_1000 * 3.0f);

    // Advance to the subdivision tick (at 140 BPM: ~10286 samples after sample 0), verify it stops
    // after ~6 ms (288 samples) while main beats last ~10 ms (480 samples).
    met.set_bpm(120);
    met.reset();
    std::vector<float> bar_buf(25000, 0.0f);
    for (int i = 0; i < 25000; ++i) {
        bar_buf[i] = met.next_sample();
    }
    // Main beat at sample 0 is still active at sample 350, whereas subdivision at 12000 ends by
    // 350.
    ASSERT_GT(std::abs(bar_buf[350]), 1e-4f);
    ASSERT_NEAR(bar_buf[12000 + 350], 0.0f, 1e-6f);
}

TEST(Metronome_DynamicChangesAndReset) {
    Metronome met;
    met.set_sample_rate(48000);
    met.set_bpm(120);
    met.set_beats_per_bar(6);
    met.set_subdivision(MetronomeSubdivision::Sixteenth);
    met.set_enabled(true);

    // Advance past beat 4 and past the first subdivision click tail (480 samples)
    for (int i = 0; i < 4 * 24000 + 7000; ++i) {
        met.next_sample();
    }
    ASSERT_GE(met.get_current_beat(), 4);

    // Shrinking beats_per_bar below current beat wraps both beat and subdivision index to the
    // new downbeat so the very next tick still receives the downbeat accent.
    met.set_beats_per_bar(3);
    met.next_sample();
    ASSERT_EQ(met.get_current_beat(), 0);
    auto wrapped_clicks = capture_clicks(met, 6500, 48000);
    ASSERT_EQ(wrapped_clicks.size(), 1u);
    ASSERT_NEAR(wrapped_clicks[0].dominant_freq_hz, 1500.0f, 1.0f);
    ASSERT_EQ(wrapped_clicks[0].beat_index, 0);

    // Switching subdivision clamps sample_counter to the new tick period
    met.test_sample_counter() = 30000.0;
    met.set_subdivision(MetronomeSubdivision::Eighth);
    met.next_sample();
    ASSERT_LE(met.test_sample_counter(), met.test_samples_per_tick());

    // Reset restores beat 0 and restarts on the downbeat
    met.reset();
    ASSERT_EQ(met.get_current_beat(), 0);
    auto clicks = capture_clicks(met, 1000, 48000);
    ASSERT_EQ(clicks.size(), 1u);
    ASSERT_NEAR(clicks[0].dominant_freq_hz, 1500.0f, 1.0f);

    // Beat unit clamps to 4 or 8
    met.set_beat_unit(4);
    ASSERT_EQ(met.get_beat_unit(), 4);
    met.set_beat_unit(8);
    ASSERT_EQ(met.get_beat_unit(), 8);
    met.set_beat_unit(2);
    ASSERT_EQ(met.get_beat_unit(), 4);
}
