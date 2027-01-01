#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <vector>

#include "audio/effects/distortion/distortion.h"
#include "audio/effects/distortion/overdrive.h"
#include "audio/engine/analyzer_capture.h"
#include "audio/engine/audio_engine.h"
#include "test_fixtures.h"
#include "test_framework.h"
#include "test_mocks.h"

using namespace Amplitron;

// ---------------------------------------------------------
// audio_engine_process.cpp & audio_engine_api.cpp Tests
// ---------------------------------------------------------

TEST_F(AudioEngineTest, ProcessSilenceGivesZeroOutput) {
    std::vector<float> in(64, 0.0f), out(128, 0.0f);
    engine.process_audio(in.data(), out.data(), 64);
    for (auto s : out) ASSERT_NEAR(s, 0.0f, 1e-6f);
}

TEST_F(AudioEngineTest, InputGainScalesOutput) {
    auto bypass = std::make_shared<Distortion>();
    bypass->set_enabled(false);
    engine.add_effect(bypass);
    engine.set_input_gain(0.5f);
    engine.set_output_gain(1.0f);
    std::vector<float> in(64, 1.0f), out(128, 0.0f);
    engine.process_audio(in.data(), out.data(), 64);
    ASSERT_NEAR(out[0], 0.5f, 0.01f);
}

TEST_F(AudioEngineTest, OutputGainScalesOutput) {
    auto bypass = std::make_shared<Distortion>();
    bypass->set_enabled(false);
    engine.add_effect(bypass);
    engine.set_input_gain(1.0f);
    engine.set_output_gain(0.25f);
    std::vector<float> in(64, 1.0f), out(128, 0.0f);
    engine.process_audio(in.data(), out.data(), 64);
    ASSERT_NEAR(out[0], 0.25f, 0.01f);
    ASSERT_NEAR(out[1], 0.25f, 0.01f);
}

TEST_F(AudioEngineTest, OutputIsClampedToSafetyLimit) {
    auto bypass = std::make_shared<Distortion>();
    bypass->set_enabled(false);
    engine.add_effect(bypass);
    engine.set_input_gain(10.0f);  // Massive gain to exceed +/- 1.0
    engine.set_output_gain(1.0f);
    std::vector<float> in(64, 1.0f), out(128, 0.0f);
    engine.process_audio(in.data(), out.data(), 64);
    // Should be clamped to 1.0
    ASSERT_NEAR(out[0], 1.0f, 1e-6f);

    std::vector<float> in_neg(64, -1.0f);
    engine.process_audio(in_neg.data(), out.data(), 64);
    // Should be clamped to -1.0
    ASSERT_NEAR(out[0], -1.0f, 1e-6f);
}

TEST_F(AudioEngineTest, RMSCalculationSilenceVsTone) {
    auto bypass = std::make_shared<Distortion>();
    bypass->set_enabled(false);
    engine.add_effect(bypass);
    engine.set_analyzer_enabled(true);

    // Silence
    std::vector<float> in_silence(64, 0.0f), out(128, 0.0f);
    engine.process_audio(in_silence.data(), out.data(), 64);
    ASSERT_NEAR(engine.get_input_rms(), 0.0f, 1e-6f);
    ASSERT_NEAR(engine.get_output_rms(), 0.0f, 1e-6f);

    // DC Tone (1.0)
    std::vector<float> in_tone(64, 1.0f);
    engine.process_audio(in_tone.data(), out.data(), 64);

    // RMS is smoothed, so it won't be exactly 1.0 immediately, but should be > 0
    ASSERT_TRUE(engine.get_input_rms() > 0.0f);
    ASSERT_TRUE(engine.get_output_rms() > 0.0f);
}

// ---------------------------------------------------------
// audio_engine_chain.cpp Tests
// ---------------------------------------------------------

TEST_F(AudioEngineTest, AddAndRemoveEffect) {
    ASSERT_EQ(engine.effects().size(), 0u);

    auto dist = std::make_shared<Distortion>();
    engine.add_effect(dist);
    ASSERT_EQ(engine.effects().size(), 1u);

    engine.remove_effect(0);
    ASSERT_EQ(engine.effects().size(), 0u);
}

TEST_F(AudioEngineTest, InsertEffect) {
    auto dist = std::make_shared<Distortion>();
    auto od = std::make_shared<Overdrive>();

    engine.add_effect(dist);
    engine.insert_effect(0, od);  // Insert Overdrive at the beginning

    ASSERT_EQ(engine.effects().size(), 2u);
    ASSERT_EQ(engine.effects()[0], od);
    ASSERT_EQ(engine.effects()[1], dist);
}

TEST_F(AudioEngineTest, ClearEffects) {
    engine.add_effect(std::make_shared<Distortion>());
    engine.add_effect(std::make_shared<Overdrive>());
    ASSERT_EQ(engine.effects().size(), 2u);

    engine.clear_effects();
    ASSERT_EQ(engine.effects().size(), 0u);
}

TEST_F(AudioEngineTest, MoveEffect) {
    auto dist = std::make_shared<Distortion>();
    auto od = std::make_shared<Overdrive>();

    engine.add_effect(dist);
    engine.add_effect(od);

    ASSERT_EQ(engine.effects()[0], dist);
    ASSERT_EQ(engine.effects()[1], od);

    engine.move_effect(0, 1);

    ASSERT_EQ(engine.effects()[0], od);
    ASSERT_EQ(engine.effects()[1], dist);

    // Invalid moves and self-moves to hit branch coverage
    auto snap_count = engine.effects().size();
    auto snap_0 = engine.effects()[0];
    auto snap_1 = engine.effects()[1];

    engine.move_effect(-1, 0);
    ASSERT_EQ(engine.effects().size(), snap_count);
    ASSERT_EQ(engine.effects()[0], snap_0);
    ASSERT_EQ(engine.effects()[1], snap_1);

    engine.move_effect(0, 5);
    ASSERT_EQ(engine.effects().size(), snap_count);
    ASSERT_EQ(engine.effects()[0], snap_0);
    ASSERT_EQ(engine.effects()[1], snap_1);

    engine.move_effect(0, 0);  // Self-move
    ASSERT_EQ(engine.effects().size(), snap_count);
    ASSERT_EQ(engine.effects()[0], snap_0);
    ASSERT_EQ(engine.effects()[1], snap_1);
}

TEST_F(AudioEngineTest, MetronomeState) {
    ASSERT_EQ(engine.get_metronome_enabled(), false);
    engine.toggle_metronome();
    ASSERT_EQ(engine.get_metronome_enabled(), true);

    engine.set_metronome_bpm(150);
    ASSERT_EQ(engine.get_metronome_bpm(), 150);

    // Bounds check
    engine.set_metronome_bpm(10);  // min 40
    ASSERT_EQ(engine.get_metronome_bpm(), 40);

    engine.set_metronome_volume(0.8f);
    ASSERT_NEAR(engine.get_metronome_volume(), 0.8f, 1e-6f);

    engine.set_metronome_beats_per_bar(3);
    ASSERT_EQ(engine.get_metronome_beats_per_bar(), 3);

    engine.set_metronome_beat_unit(8);
    ASSERT_EQ(engine.get_metronome_beat_unit(), 8);

    engine.set_metronome_accent_enabled(false);
    ASSERT_FALSE(engine.get_metronome_accent_enabled());

    engine.set_metronome_subdivision(MetronomeSubdivision::Eighth);
    ASSERT_EQ(static_cast<int>(engine.get_metronome_subdivision()),
              static_cast<int>(MetronomeSubdivision::Eighth));

    // Process audio to cover the metronome click generation in audio_engine_process.cpp
    std::vector<float> in(64, 0.0f), out(128, 0.0f);

    // Compute deterministic number of process_audio calls
    double sampleRate = 48000.0;
    double bpm = 40.0;  // The bounded BPM from above
    int samplesPerClick = static_cast<int>(sampleRate * 60.0 / bpm);
    int bufferSize = 64;
    int processCalls = (samplesPerClick / bufferSize) + 1;

    bool clickDetected = false;
    for (int i = 0; i < processCalls; ++i) {
        std::fill(out.begin(), out.end(), 0.0f);
        engine.process_audio(in.data(), out.data(), 64);
        for (float s : out) {
            if (std::abs(s) > 1e-6f) {
                clickDetected = true;
                break;
            }
        }
    }
    ASSERT_TRUE(clickDetected);
}

TEST_F(AudioEngineTest, SuggestedBufferSize) {
    engine.set_buffer_size(512);  // load is 0, so it should suggest half
    int suggested = engine.get_suggested_buffer_size();
    ASSERT_EQ(suggested, 256);
}

TEST_F(AudioEngineTest, CopyAnalyzerSnapshot) {
    engine.set_buffer_size(1024);
    engine.set_analyzer_enabled(true);
    std::vector<float> in(1024, 0.5f), out(2048, 0.0f);
    // Process twice to fill the 2048-sample analyzer ring buffer completely
    engine.process_audio(in.data(), out.data(), 1024);
    engine.process_audio(in.data(), out.data(), 1024);

    std::vector<float> snap_in(2048, 0.0f), snap_out(2048, 0.0f);
    bool success = engine.copy_analyzer_snapshot(snap_in.data(), snap_out.data(), 1024);
    ASSERT_EQ(success, true);
    ASSERT_NEAR(snap_in[0], 0.5f, 0.01f);

    // Test analyzer copy error conditions for branch coverage
    ASSERT_EQ(engine.copy_analyzer_snapshot(nullptr, snap_out.data(), 1024), false);
    ASSERT_EQ(engine.copy_analyzer_snapshot(snap_in.data(), nullptr, 1024), false);
    ASSERT_EQ(engine.copy_analyzer_snapshot(snap_in.data(), snap_out.data(), -1), false);

    AudioEngine new_engine;
    ASSERT_EQ(new_engine.copy_analyzer_snapshot(snap_in.data(), snap_out.data(), 1024),
              false);  // seq == 0
}

TEST_F(AudioEngineTest, TunerTap) {
    ASSERT_EQ(engine.has_tuner_tap(), false);

    auto tap = std::make_shared<MockTunerEffect>();
    engine.set_tuner_tap(tap);
    ASSERT_EQ(engine.has_tuner_tap(), true);

    // Process audio to cover the tuner tap execution branch in audio_engine_process.cpp
    std::vector<float> in(64, 0.5f), out(128, 0.0f);
    engine.process_audio(in.data(), out.data(), 64);

    ASSERT_TRUE(tap->processed);

    engine.clear_tuner_tap();
    ASSERT_EQ(engine.has_tuner_tap(), false);
}

TEST_F(AudioEngineTest, RestoreEffectsState) {
    auto dist = std::make_shared<Distortion>();
    auto od = std::make_shared<Overdrive>();

    std::vector<std::shared_ptr<Effect>> state = {dist, od};
    engine.restore_effects_state(state);

    ASSERT_EQ(engine.effects().size(), 2u);
    ASSERT_EQ(engine.effects()[0], dist);
}

TEST_F(AudioEngineTest, CommandQueuePushes) {
    auto dist = std::make_shared<Distortion>();
    engine.add_effect(dist);

    // Interleave gain commands and effect commands to trigger both drain loops
    engine.set_input_gain(1.0f);
    engine.push_effect_enabled(0, 0.0f);  // disable
    engine.push_effect_mix(0, 0.25f);
    engine.set_input_gain(
        0.5f);  // this gets stuck behind effect commands and handled by drain_commands
    engine.push_param_change(0, 0, 0.8f);  // Param 0 is probably Gain or Drive

    // Process audio to drain commands
    std::vector<float> in(64, 0.0f), out(128, 0.0f);
    engine.process_audio(in.data(), out.data(), 64);

    // Check if dist state changed
    ASSERT_EQ(dist->is_enabled(), false);
    ASSERT_NEAR(dist->get_mix(), 0.25f, 1e-6f);
    ASSERT_NEAR(dist->params()[0].value, 0.8f, 1e-6f);
    ASSERT_NEAR(engine.get_input_gain(), 0.5f, 1e-6f);
}

TEST_F(AudioEngineTest, RecorderBranch) {
    auto now = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    std::string temp_file =
        (std::filesystem::temp_directory_path() / ("test_record_" + std::to_string(now) + ".wav"))
            .string();

    // Start recorder
    engine.recorder().start(temp_file, 48000, 1);
    ASSERT_EQ(engine.recorder().is_recording(), true);

    std::vector<float> in(64, 0.5f), out(128, 0.0f);
    // Process audio to trigger the recorder_.write_samples() branch
    engine.process_audio(in.data(), out.data(), 64);

    // Check if samples were passed into the recorder
    engine.recorder().stop();
    ASSERT_EQ(engine.recorder().is_recording(), false);

    ASSERT_TRUE(std::filesystem::exists(temp_file));
    ASSERT_GT(std::filesystem::file_size(temp_file), 0u);
    std::filesystem::remove(temp_file);
}

TEST_F(AudioEngineTest, FullCoverageSweep) {
    auto bypass = std::make_shared<Distortion>();
    bypass->set_enabled(false);
    engine.add_effect(bypass);
    // 1. Zero/Negative sample rate
    engine.set_sample_rate(0);
    std::vector<float> in(64, 1.5f), out(128, 0.0f);
    engine.process_audio(in.data(), out.data(), 64);

    // 2. Restore sample rate, turn on analyzer, trigger clipping
    engine.set_sample_rate(48000);
    engine.set_analyzer_enabled(true);
    engine.set_input_gain(2.0f);   // Make it clip input
    engine.set_output_gain(2.0f);  // Make it clip output

    // 3. Process to hit clipping
    engine.process_audio(in.data(), out.data(), 64);
    ASSERT_TRUE(engine.consume_input_clipped());
    ASSERT_TRUE(engine.consume_output_clipped());

    // 4. Invalid effect index in command queue
    engine.push_effect_enabled(999, 1.0f);
    engine.push_effect_mix(999, 0.5f);
    engine.push_param_change(999, 0, 1.0f);
    engine.process_audio(in.data(), out.data(), 64);

    // 5. Test metronome with invalid counter logic coverage
    engine.toggle_metronome();
    engine.set_metronome_bpm(200);  // Trigger BPM change
    engine.set_metronome_volume(0.1f);
    engine.process_audio(in.data(), out.data(), 64);

    // 6. Test metronome disable mid-click
    engine.toggle_metronome();
    engine.process_audio(in.data(), out.data(), 64);
}

TEST_F(AudioEngineTest, commit_graph_changes_stability) {
    for (int i = 0; i < 50; ++i) {
        engine.commit_graph_changes();
    }
    ASSERT_TRUE(true);
}

TEST_F(AudioEngineTest, multiple_commit_graph_changes) {
    engine.commit_graph_changes();
    engine.commit_graph_changes();
    engine.commit_graph_changes();
    ASSERT_TRUE(true);
}

TEST_F(AudioEngineTest, set_buffer_size_clamps_values) {
    engine.set_buffer_size(-1);
    ASSERT_TRUE(engine.get_buffer_size() > 0);

    engine.set_buffer_size(999999);
    ASSERT_TRUE(engine.get_buffer_size() <= 8192);
}

TEST_F(AudioEngineTest, set_sample_rate_updates_state) {
    engine.set_sample_rate(44100);
    ASSERT_TRUE(engine.get_sample_rate() == 44100);

    engine.set_sample_rate(48000);
    ASSERT_TRUE(engine.get_sample_rate() == 48000);

    engine.set_sample_rate(96000);
    ASSERT_TRUE(engine.get_sample_rate() == 96000);
}

TEST_F(AudioEngineTest, commit_graph_changes_with_empty_graph) {
    engine.commit_graph_changes();
    ASSERT_TRUE(true);
}

TEST_F(AudioEngineTest, repeated_graph_commits) {
    for (int i = 0; i < 100; ++i) {
        engine.commit_graph_changes();
    }
    ASSERT_TRUE(true);
}

TEST_F(AudioEngineTest, graph_commit_after_node_removal) {
    auto& graph = engine.graph();

    graph.add_node("A", NodeRoutingType::StandardEffect);
    int n2 = graph.add_node("B", NodeRoutingType::StandardEffect);

    auto nodes = graph.get_nodes();
    graph.add_link(nodes[0].output_pin_ids[0], nodes[1].input_pin_ids[0]);

    ASSERT_TRUE(graph.remove_node(n2));
    engine.commit_graph_changes();

    ASSERT_TRUE(true);
}

TEST_F(AudioEngineTest, serialize_deserialize_roundtrip) {
    auto serialized = engine.serialize();
    AudioEngine loaded;
    loaded.deserialize(serialized);
    auto reserialized = loaded.serialize();

    ASSERT_FALSE(serialized.empty());
    ASSERT_FALSE(reserialized.empty());
    ASSERT_TRUE(reserialized.contains("effects"));
}

TEST_F(AudioEngineTest, multiple_sample_rate_changes) {
    std::vector<int> rates = {22050, 44100, 48000, 88200, 96000};
    for (int rate : rates) {
        engine.set_sample_rate(rate);
    }
    ASSERT_TRUE(true);
}

TEST_F(AudioEngineTest, multiple_buffer_size_changes) {
    std::vector<int> sizes = {16, 32, 64, 128, 256, 512, 1024};
    for (int size : sizes) {
        engine.set_buffer_size(size);
    }
    ASSERT_TRUE(true);
}

TEST_F(AudioEngineTest, SuggestedBufferSizeLoadBranches) {
    // 1. High CPU load, should double buffer size
    engine.set_buffer_size(256);
    engine.test_cpu_load().store(0.85f);
    ASSERT_EQ(engine.get_suggested_buffer_size(), 512);

    // 2. High CPU load, but already at MAX_BUFFER_SIZE (512)
    engine.set_buffer_size(512);
    engine.test_cpu_load().store(0.85f);
    ASSERT_EQ(engine.get_suggested_buffer_size(), 512);

    // 3. Low CPU load, should half buffer size
    engine.set_buffer_size(512);
    engine.test_cpu_load().store(0.15f);
    ASSERT_EQ(engine.get_suggested_buffer_size(), 256);

    // 4. Low CPU load, but already at MIN_BUFFER_SIZE (32)
    engine.set_buffer_size(32);
    engine.test_cpu_load().store(0.15f);
    ASSERT_EQ(engine.get_suggested_buffer_size(), 32);

    // 5. Moderate CPU load, should suggest current buffer size
    engine.set_buffer_size(256);
    engine.test_cpu_load().store(0.5f);
    ASSERT_EQ(engine.get_suggested_buffer_size(), 256);
}

TEST_F(AudioEngineTest, PushMixerGainChangeDrainsSuccessfully) {
    int n1 = engine.graph().add_node("SourceNode", NodeRoutingType::StandardEffect, nullptr);
    int mixer_id = engine.graph().add_node("MixerNode", NodeRoutingType::Mixer, nullptr);

    // Link SourceNode to MixerNode so that MixerNode has an input source in executor step
    int src_out = engine.graph().find_node(n1)->output_pin_ids[0];
    int mix_in = engine.graph().find_node(mixer_id)->input_pin_ids[0];
    engine.graph().add_link(src_out, mix_in);

    engine.graph().set_node_as_input(n1, true);
    engine.graph().set_node_as_output(mixer_id, true);

    engine.commit_graph_changes();

    std::vector<float> in(64, 0.0f), out(128, 0.0f);
    // Process audio once to execute the pending topology/executor swap
    engine.process_audio(in.data(), out.data(), 64);

    // Push gain change now that the new executor is active
    engine.push_mixer_gain_change(mixer_id, 0, 1.5f);

    // Process audio again to drain the gain change command
    engine.process_audio(in.data(), out.data(), 64);

    // Check that Mixer gain changed in executor
    bool gain_updated = false;
    for (const auto& step : engine.test_audio_shadow_executor()->test_execution_plan()) {
        if (step.node_id == mixer_id) {
            for (const auto& src : step.input_sources) {
                if (src.pin_index == 0) {
                    ASSERT_NEAR(src.gain, 1.5f, 1e-6f);
                    gain_updated = true;
                    break;
                }
            }
            break;
        }
    }
    ASSERT_TRUE(gain_updated);

    // Test push_mixer_gain_change with invalid node to hit safety branch
    engine.push_mixer_gain_change(9999, 0, 1.0f);
    engine.process_audio(in.data(), out.data(), 64);
}

class ResetTrackingMockTunerEffect : public Effect {
   public:
    bool reset_called = false;
    int sample_rate_received = 0;

    void process(float*, int) override {}
    void reset() override { reset_called = true; }
    void set_sample_rate(int sr) override {
        Effect::set_sample_rate(sr);
        sample_rate_received = sr;
    }
    const char* name() const override { return "ResetTuner"; }
    std::vector<EffectParam>& params() override {
        static std::vector<EffectParam> p;
        return p;
    }
    const std::vector<EffectParam>& params() const override {
        static const std::vector<EffectParam> p;
        return p;
    }
};

TEST_F(AudioEngineTest, TunerTapSampleRateAndReset) {
    auto tap = std::make_shared<ResetTrackingMockTunerEffect>();
    engine.set_tuner_tap(tap);

    // Changing sample rate on engine should update tap's sample rate
    engine.set_sample_rate(44100);
    ASSERT_EQ(tap->sample_rate_received, 44100);

    // Check that tap was reset
    ASSERT_TRUE(tap->reset_called);

    engine.clear_tuner_tap();
}

TEST_F(AudioEngineTest, ProcessAudioResizesInternalBuffersWhenFrameCountExceedsCapacity) {
    // Default internal buffer capacity is 16384. Request a size larger than this.
    const int large_frame_count = 17000;
    std::vector<float> in(large_frame_count, 0.5f);
    std::vector<float> out(large_frame_count * 2, 0.0f);

    engine.process_audio(in.data(), out.data(), large_frame_count);

    // Check that the internal buffers resized accordingly
    ASSERT_GE(engine.test_process_buffer().size(), static_cast<size_t>(large_frame_count));
    ASSERT_GE(engine.test_process_buffer_right().size(), static_cast<size_t>(large_frame_count));
}

TEST_F(AudioEngineTest, GetterTestCoverage) {
    ASSERT_EQ(engine.test_process_buffer().size(), 16384u);
    ASSERT_EQ(engine.test_process_buffer_right().size(), 16384u);
    ASSERT_NEAR(engine.test_process_buffer()[0], 0.0f, 1e-6f);
    ASSERT_NEAR(engine.test_process_buffer_right()[0], 0.0f, 1e-6f);
    ASSERT_NE(engine.test_audio_shadow_executor(), nullptr);
    ASSERT_TRUE(engine.test_audio_shadow_executor()->test_execution_plan().empty());
}

TEST(AnalyzerCapturePedalRegistration) {
    AnalyzerCapture capture;
    // Enabled by default is false
    ASSERT_FALSE(capture.is_analyzer_enabled());

    // Register first 4 slots successfully
    ASSERT_TRUE(capture.register_pedal_analyzer(10));
    ASSERT_TRUE(capture.register_pedal_analyzer(20));
    ASSERT_TRUE(capture.register_pedal_analyzer(30));
    ASSERT_TRUE(capture.register_pedal_analyzer(40));

    // 5th should fail
    ASSERT_FALSE(capture.register_pedal_analyzer(50));

    // Duplicate registrations should return true/succeed immediately
    ASSERT_TRUE(capture.register_pedal_analyzer(10));
    ASSERT_TRUE(capture.register_pedal_analyzer(30));

    // Register with negative node ID should fail
    ASSERT_FALSE(capture.register_pedal_analyzer(-1));
    ASSERT_FALSE(capture.register_pedal_analyzer(-99));

    // Unregister invalid or unregistered ID has no effect/safe
    capture.unregister_pedal_analyzer(-5);
    capture.unregister_pedal_analyzer(999);

    // Unregister active pedal analyzer
    capture.unregister_pedal_analyzer(20);
    // Slot 20 is now free, registration should succeed
    ASSERT_TRUE(capture.register_pedal_analyzer(50));
}

TEST(AnalyzerCapturePedalPublishAndSnapshot) {
    AnalyzerCapture capture;
    // Enable capture
    capture.set_analyzer_enabled(true);
    ASSERT_TRUE(capture.is_analyzer_enabled());

    int node_id = 15;
    ASSERT_TRUE(capture.register_pedal_analyzer(node_id));

    // Initial sequence is 0
    ASSERT_EQ(capture.get_pedal_analyzer_sequence(node_id), 0u);

    // Attempting snapshot copy when sequence is 0 should fail
    std::vector<float> input_snap(2048, 0.0f);
    std::vector<float> output_snap(2048, 0.0f);
    ASSERT_FALSE(
        capture.copy_pedal_analyzer_snapshot(node_id, input_snap.data(), output_snap.data(), 1024));
    ASSERT_FALSE(capture.copy_pedal_analyzer_snapshot(node_id, nullptr, output_snap.data(), 1024));
    ASSERT_FALSE(capture.copy_pedal_analyzer_snapshot(node_id, input_snap.data(), nullptr, 1024));
    ASSERT_FALSE(
        capture.copy_pedal_analyzer_snapshot(node_id, input_snap.data(), output_snap.data(), -5));
    ASSERT_FALSE(capture.copy_pedal_analyzer_snapshot(999, input_snap.data(), output_snap.data(),
                                                      1024));  // unregistered

    // Sequence for unregistered node
    ASSERT_EQ(capture.get_pedal_analyzer_sequence(999), 0u);

    // Feed pedal capture with samples < HOP_SIZE (1024). Should not publish snapshot yet.
    std::vector<float> input_samples(512, 0.25f);
    std::vector<float> output_samples(512, 0.75f);
    capture.capture_pedal(node_id, input_samples.data(), output_samples.data(), 512);
    ASSERT_EQ(capture.get_pedal_analyzer_sequence(node_id), 0u);

    // Feed another 512 samples. Total is 1024 (>= HOP_SIZE), so it should publish.
    capture.capture_pedal(node_id, input_samples.data(), output_samples.data(), 512);
    ASSERT_GT(capture.get_pedal_analyzer_sequence(node_id), 0u);

    // Now copy snapshot should succeed
    bool success =
        capture.copy_pedal_analyzer_snapshot(node_id, input_snap.data(), output_snap.data(), 2048);
    ASSERT_TRUE(success);
    ASSERT_NEAR(input_snap[1024], 0.25f, 1e-6f);
    ASSERT_NEAR(output_snap[1024], 0.75f, 1e-6f);

    // Test capture_pedal for unregistered node (no-op)
    capture.capture_pedal(999, input_samples.data(), output_samples.data(), 512);
}

TEST_F(AudioEngineTest, AudioEnginePedalAnalyzerWrappers) {
    engine.set_analyzer_enabled(true);
    ASSERT_TRUE(engine.is_analyzer_enabled());

    int node_id = 88;
    ASSERT_TRUE(engine.register_pedal_analyzer(node_id));
    ASSERT_EQ(engine.get_pedal_analyzer_sequence(node_id), 0u);

    std::vector<float> input_snap(2048, 0.0f);
    std::vector<float> output_snap(2048, 0.0f);
    ASSERT_FALSE(
        engine.copy_pedal_analyzer_snapshot(node_id, input_snap.data(), output_snap.data(), 1024));

    engine.unregister_pedal_analyzer(node_id);
    // Registration should fail / be cleaned up
    ASSERT_FALSE(
        engine.copy_pedal_analyzer_snapshot(node_id, input_snap.data(), output_snap.data(), 1024));
}
