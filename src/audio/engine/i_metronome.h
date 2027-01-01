#pragma once

namespace Amplitron {

enum class MetronomeSubdivision : int {
    Quarter = 1,
    Eighth = 2,
    Triplet = 3,
    Sixteenth = 4,
};

/**
 * @brief Interface for metronome engine.
 * Satisfies the Dependency Inversion Principle (DIP).
 */
class IMetronome {
   public:
    virtual ~IMetronome() = default;

    virtual void set_enabled(bool enabled) = 0;
    virtual bool is_enabled() const = 0;
    virtual void toggle() = 0;

    virtual void set_bpm(int bpm) = 0;
    virtual int get_bpm() const = 0;

    virtual void set_volume(float volume) = 0;
    virtual float get_volume() const = 0;

    virtual void set_beats_per_bar(int beats) { (void)beats; }
    virtual int get_beats_per_bar() const { return 4; }

    virtual void set_beat_unit(int beat_unit) { (void)beat_unit; }
    virtual int get_beat_unit() const { return 4; }

    virtual void set_accent_enabled(bool enabled) { (void)enabled; }
    virtual bool is_accent_enabled() const { return true; }

    virtual void set_subdivision(MetronomeSubdivision subdivision) { (void)subdivision; }
    virtual MetronomeSubdivision get_subdivision() const { return MetronomeSubdivision::Quarter; }

    virtual int get_current_beat() const { return 0; }

    virtual void set_sample_rate(int sample_rate) = 0;
    virtual void reset() = 0;

    // Generate next click sample
    virtual float next_sample() = 0;
};

}  // namespace Amplitron
