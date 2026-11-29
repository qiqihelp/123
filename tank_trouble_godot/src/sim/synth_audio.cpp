#include "sim/synth_audio.h"

#include <algorithm>
#include <cmath>

namespace tank_trouble {

SynthAudio::SynthAudio(float sample_rate) : sample_rate_(sample_rate) {
    voices_.reserve(24);
}

float SynthAudio::next_noise() {
    uint32_t x = noise_state_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    noise_state_ = x;
    return (static_cast<float>(x & 0xFFFFu) / 32767.5f) - 1.0f;
}

void SynthAudio::clear() {
    voices_.clear();
}

void SynthAudio::trigger(const SfxTrigger &sfx) {
    if (voices_.size() >= 20) {
        voices_.erase(voices_.begin());
    }

    Voice v;
    v.kind = sfx.event;
    v.volume = clampf(sfx.volume, 0.0f, 1.0f) * 0.35f;
    float p = clampf(sfx.pitch_scale, 0.4f, 2.5f);

    switch (sfx.event) {
        case SfxEvent::kFireStandard:
            v.duration = 0.14f;
            v.freq_start = 290.0f * p;
            v.freq_end = 68.0f * p;
            v.noise_mix = 0.42f;
            break;
        case SfxEvent::kFireHeavy:
            v.duration = 0.24f;
            v.freq_start = 210.0f * p;
            v.freq_end = 42.0f * p;
            v.noise_mix = 0.60f;
            v.volume *= 1.15f;
            break;
        case SfxEvent::kFireLaser:
            v.duration = 0.22f;
            v.freq_start = 1280.0f * p;
            v.freq_end = 210.0f * p;
            v.noise_mix = 0.08f;
            break;
        case SfxEvent::kFireGatling:
            v.duration = 0.075f;
            v.freq_start = 420.0f * p;
            v.freq_end = 120.0f * p;
            v.noise_mix = 0.50f;
            break;
        case SfxEvent::kWallBounce:
            v.duration = 0.055f;
            v.freq_start = 680.0f * p;
            v.freq_end = 980.0f * p;
            v.noise_mix = 0.10f;
            v.volume *= 0.6f;
            break;
        case SfxEvent::kPickup:
            v.duration = 0.22f;
            v.freq_start = 440.0f * p;
            v.freq_end = 880.0f * p;
            v.noise_mix = 0.0f;
            break;
        case SfxEvent::kShieldBreak:
            v.duration = 0.28f;
            v.freq_start = 760.0f * p;
            v.freq_end = 160.0f * p;
            v.noise_mix = 0.35f;
            break;
        case SfxEvent::kMinePlace:
            v.duration = 0.10f;
            v.freq_start = 260.0f * p;
            v.freq_end = 520.0f * p;
            v.noise_mix = 0.05f;
            break;
        case SfxEvent::kTankExplode:
            v.duration = 0.48f;
            v.freq_start = 145.0f * p;
            v.freq_end = 28.0f * p;
            v.noise_mix = 0.78f;
            v.volume *= 1.35f;
            break;
        case SfxEvent::kRoundWin:
            v.duration = 0.42f;
            v.freq_start = 523.25f * p;
            v.freq_end = 1046.5f * p;
            v.noise_mix = 0.0f;
            break;
        case SfxEvent::kUiClick:
            v.duration = 0.065f;
            v.freq_start = 620.0f * p;
            v.freq_end = 780.0f * p;
            v.noise_mix = 0.0f;
            break;
        case SfxEvent::kDeathRayCharge:
            v.duration = 0.48f;
            v.freq_start = 220.0f * p;
            v.freq_end = 1320.0f * p;
            v.noise_mix = 0.06f;
            break;
    }

    voices_.push_back(v);
}

void SynthAudio::mix_frames(float *out_lr, int frame_count) {
    if (frame_count <= 0) return;
    const float inv_sr = 1.0f / sample_rate_;

    for (int i = 0; i < frame_count; ++i) {
        float acc = 0.0f;

        for (Voice &v : voices_) {
            if (!v.active) continue;
            float progress = v.t / v.duration;
            if (progress >= 1.0f) {
                v.active = false;
                continue;
            }

            float env = 1.0f - progress;
            env = env * env;
            if (v.t < 0.004f) {
                env *= (v.t / 0.004f);
            }

            // Arpeggio step for RoundWin / Pickup
            float freq = lerpf(v.freq_start, v.freq_end, progress);
            if (v.kind == SfxEvent::kRoundWin) {
                if (progress < 0.33f) freq = v.freq_start;
                else if (progress < 0.66f) freq = v.freq_start * 1.25f;
                else freq = v.freq_start * 1.5f;
            } else if (v.kind == SfxEvent::kPickup) {
                freq = (progress < 0.45f) ? v.freq_start : (v.freq_start * 1.5f);
            }

            v.phase += freq * inv_sr;
            if (v.phase >= 1.0f) v.phase -= std::floor(v.phase);

            // Rich retro square + sine harmonic blend
            float sine = std::sin(v.phase * kTwoPi);
            float sq = (v.phase < 0.5f) ? 0.65f : -0.65f;
            float tone = (v.kind == SfxEvent::kFireLaser || v.kind == SfxEvent::kDeathRayCharge)
                             ? sq
                             : (sine * 0.7f + sq * 0.3f);
            float sample = lerpf(tone, next_noise(), v.noise_mix) * env * v.volume;
            acc += sample;
            v.t += inv_sr;
        }

        // Soft clip
        float s = std::tanh(acc);
        out_lr[i * 2 + 0] = s;
        out_lr[i * 2 + 1] = s;
    }

    voices_.erase(
        std::remove_if(voices_.begin(), voices_.end(), [](const Voice &v) { return !v.active; }),
        voices_.end());
}

} // namespace tank_trouble
