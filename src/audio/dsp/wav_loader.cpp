#define DR_WAV_IMPLEMENTATION
#include "audio/dsp/wav_loader.h"

#include <cctype>
#include <cmath>
#include <filesystem>
#include <iostream>

#include "dr_wav.h"

namespace Amplitron {

namespace {

bool is_unc_or_device_path(const std::string& path) {
    if (path.size() < 2) return false;
    // Reject Windows UNC/device paths (\\server\share, \\.\, \\?\) and POSIX //server/share.
    return (path[0] == '\\' && path[1] == '\\') || (path[0] == '/' && path[1] == '/');
}

bool has_drive_prefix(const std::string& path) {
    return path.size() >= 2 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':';
}

bool contains_parent_traversal(const std::string& path) {
    size_t start = 0;
    while (start <= path.size()) {
        size_t sep = path.find_first_of("/\\", start);
        std::string segment = (sep == std::string::npos) ? path.substr(start)
                                                          : path.substr(start, sep - start);
        if (segment == "..") return true;
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    return false;
}

bool is_within_directory(const std::filesystem::path& candidate,
                         const std::filesystem::path& allowed_root) {
    auto cand_it = candidate.begin();
    auto root_it = allowed_root.begin();
    for (; root_it != allowed_root.end(); ++root_it, ++cand_it) {
        if (cand_it == candidate.end() || *cand_it != *root_it) return false;
    }
    return true;
}

}  // namespace

bool is_safe_ir_path(const std::string& filepath, const std::vector<std::string>& allowed_dirs) {
    if (filepath.empty()) return false;
    if (filepath.find('\0') != std::string::npos) return false;
    if (is_unc_or_device_path(filepath)) return false;
    if (contains_parent_traversal(filepath)) return false;

    std::filesystem::path raw_path(filepath);
    if (allowed_dirs.empty()) {
        // Without an explicit allowlist, reject any absolute or drive-qualified path.
        if (raw_path.is_absolute() || filepath[0] == '/' || filepath[0] == '\\' ||
            has_drive_prefix(filepath)) {
            return false;
        }
        return true;
    }

    try {
        std::filesystem::path canonical_path = std::filesystem::weakly_canonical(raw_path);
        for (const auto& dir : allowed_dirs) {
            if (dir.empty()) continue;
            std::filesystem::path canonical_dir =
                std::filesystem::weakly_canonical(std::filesystem::path(dir));
            if (is_within_directory(canonical_path, canonical_dir)) return true;
        }
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    }

    return false;
}

bool is_safe_ir_path(const std::string& filepath, const std::string& allowed_dir) {
    if (allowed_dir.empty()) {
        return is_safe_ir_path(filepath, std::vector<std::string>{});
    }
    return is_safe_ir_path(filepath, std::vector<std::string>{allowed_dir});
}

std::vector<float> resample_linear(const std::vector<float>& input, int from_rate, int to_rate) {
    if (input.empty() || from_rate <= 0 || to_rate <= 0 || from_rate == to_rate) return input;

    double ratio = static_cast<double>(from_rate) / static_cast<double>(to_rate);
    size_t out_len = static_cast<size_t>(std::ceil(static_cast<double>(input.size()) / ratio));
    if (out_len == 0) return {};

    std::vector<float> output(out_len);
    for (size_t i = 0; i < out_len; ++i) {
        double src_idx = static_cast<double>(i) * ratio;
        size_t idx0 = static_cast<size_t>(src_idx);
        double frac = src_idx - static_cast<double>(idx0);

        if (idx0 + 1 < input.size()) {
            output[i] = static_cast<float>(input[idx0] * (1.0 - frac) + input[idx0 + 1] * frac);
        } else if (idx0 < input.size()) {
            output[i] = input[idx0];
        } else {
            output[i] = 0.0f;
        }
    }
    return output;
}

WavData load_wav_file(const std::string& filepath, int target_sample_rate, int max_length_samples) {
    WavData result;

    if (filepath.empty() || filepath.find('\0') != std::string::npos ||
        is_unc_or_device_path(filepath)) {
        std::cerr << "Cabinet IR: rejected unsafe WAV path: " << filepath << std::endl;
        return result;
    }

    drwav wav;
    if (!drwav_init_file(&wav, filepath.c_str(), nullptr)) {
        std::cerr << "Cabinet IR: failed to open WAV file: " << filepath << std::endl;
        return result;
    }

    result.sample_rate = static_cast<int>(wav.sampleRate);
    result.channels = static_cast<int>(wav.channels);

    drwav_uint64 total_frames = wav.totalPCMFrameCount;
    if (total_frames == 0) {
        std::cerr << "Cabinet IR: WAV file is empty: " << filepath << std::endl;
        drwav_uninit(&wav);
        return result;
    }

    // Bound frame count to max_length_samples before allocation
    drwav_uint64 frames_to_read =
        std::min(total_frames, static_cast<drwav_uint64>(max_length_samples));

    // Read bounded frames as interleaved float
    std::vector<float> interleaved(static_cast<size_t>(frames_to_read * wav.channels));
    drwav_uint64 frames_read = drwav_read_pcm_frames_f32(&wav, frames_to_read, interleaved.data());
    drwav_uninit(&wav);

    if (frames_read == 0) {
        std::cerr << "Cabinet IR: failed to read WAV data: " << filepath << std::endl;
        result.sample_rate = 0;
        return result;
    }

    // Mix down to mono
    size_t num_frames = static_cast<size_t>(frames_read);
    result.samples.resize(num_frames);

    if (result.channels == 1) {
        result.samples.assign(interleaved.begin(),
                              interleaved.begin() + static_cast<ptrdiff_t>(num_frames));
    } else {
        int ch = result.channels;
        for (size_t f = 0; f < num_frames; ++f) {
            float sum = 0.0f;
            for (int c = 0; c < ch; ++c)
                sum += interleaved[f * static_cast<size_t>(ch) + static_cast<size_t>(c)];
            result.samples[f] = sum / static_cast<float>(ch);
        }
    }

    // Resample if needed
    if (target_sample_rate > 0 && target_sample_rate != result.sample_rate) {
        result.samples = resample_linear(result.samples, result.sample_rate, target_sample_rate);
        result.sample_rate = target_sample_rate;
    }

    // Cap length
    if (max_length_samples > 0 && static_cast<int>(result.samples.size()) > max_length_samples) {
        std::cerr << "Cabinet IR: IR truncated from " << result.samples.size() << " to "
                  << max_length_samples << " samples" << std::endl;
        result.samples.resize(static_cast<size_t>(max_length_samples));
    }

    return result;
}

}  // namespace Amplitron
