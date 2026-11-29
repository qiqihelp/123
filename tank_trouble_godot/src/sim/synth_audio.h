#pragma once

#include "sim/types.h"
#include <vector>

namespace tank_trouble {

class SynthAudio {
public:
    explicit SynthAudio(float sample_rate = 44100.0f);

    void set_sample_rate(float sr) { sample_rate_ = (sr > 8000.0f) ? sr : 44100.0f; }
    float sample_rate() const { return sample_rate_; }

    void trigger(const SfxTrigger &sfx);
    void clear();

    // Mixes `frame_count` stereo samples (interleaved L, R in [-1.0, 1.0]) into `out_lr`.
    void mix_frames(float *out_lr, int frame_count);

private:
    struct Voice {
        SfxEvent kind = SfxEvent::kFireStandard;
        float t = 0.0f;
        float duration = 0.2f;
        float phase = 0.0f;
        float freq_start = 440.0f;
        float freq_end = 110.0f;
        float noise_mix = 0.0f;
        float volume = 0.5f;
        bool active = true;
    };

    float sample_rate_ = 44100.0f;
    uint32_t noise_state_ = 0x12345678u;
    std::vector<Voice> voices_;

    float next_noise();
};

} // namespace tank_trouble
