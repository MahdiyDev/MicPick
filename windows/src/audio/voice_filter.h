// Voice conditioning applied to received audio before it reaches the virtual microphone,
// the WAV recorder and the level meter:
//   1. 2nd-order Butterworth high-pass (80 Hz): removes DC, rumble, handling noise.
//   2. Make-up gain ("mic boost"): the phone's VOICE_RECOGNITION source is flat but has no AGC,
//      so it is ~17 dB quieter than the vendor-processed MIC source (measured on a Galaxy S25).
//   3. Soft limiter: transparent below -2 dBFS, never hard-clips above.
#pragma once
#include <cstddef>
#include <cstdint>

namespace micpick {

class VoiceFilter {
public:
    void Reset(uint32_t sample_rate, double cutoff_hz = 80.0);
    void SetEnabled(bool on) { enabled_ = on; }  // high-pass on/off
    bool enabled() const { return enabled_; }
    void SetGainDb(double db);
    double gain_db() const { return gain_db_; }
    // In-place on PCM16 mono.
    void Process(int16_t* pcm, size_t n);

    // Soft limiter on a normalised sample (exposed for tests).
    static double SoftLimit(double x);

private:
    bool enabled_ = true;
    double gain_db_ = 0;
    double gain_ = 1.0;
    double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
    double x1_ = 0, x2_ = 0, y1_ = 0, y2_ = 0;
};

}  // namespace micpick
