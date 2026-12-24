#pragma once

#include <string>
#include <vector>

namespace Amplitron {

struct WavData {
    std::vector<float> samples;  // mono, normalized to [-1, 1]
    int sample_rate = 0;
    int channels = 0;
};

// Load a WAV file, mix down to mono, optionally resample to target_sample_rate.
// Returns empty WavData (samples.empty()) on failure.
// Caps IR length at max_length_samples if > 0.
WavData load_wav_file(const std::string& filepath, int target_sample_rate = 0,
                      int max_length_samples = 0);

// Validate that an impulse-response path is safe to load from untrusted sources
// (such as preset JSON). Rejects empty paths, NUL bytes, UNC/device paths,
// parent-directory traversal segments (".."), and paths resolving outside the
// given allowed directory (or any absolute path when allowed_dir is empty).
bool is_safe_ir_path(const std::string& filepath, const std::string& allowed_dir);

// Overload accepting multiple allowed root directories.
bool is_safe_ir_path(const std::string& filepath, const std::vector<std::string>& allowed_dirs);

// Simple linear-interpolation resampler (mono only).
std::vector<float> resample_linear(const std::vector<float>& input, int from_rate, int to_rate);

}  // namespace Amplitron
