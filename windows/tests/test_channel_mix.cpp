// Splitting the phone's stream into microphone / phone-audio parts and mixing them back.
#include <vector>

#include "../src/audio/channel_mix.h"
#include "test_framework.h"

using namespace micpick;

TEST(split_stereo_left_mic_right_phone_audio) {
    const int16_t pcm[] = {1, 10, 2, 20, 3, 30};
    std::vector<int16_t> mic, dev;
    SplitPhoneAudio(pcm, 6, 2, 3, mic, dev);
    CHECK((mic == std::vector<int16_t>{1, 2, 3}));
    CHECK((dev == std::vector<int16_t>{10, 20, 30}));
}

TEST(split_mono_goes_to_the_part_named_by_source) {
    const int16_t pcm[] = {5, 6};
    std::vector<int16_t> mic, dev;
    SplitPhoneAudio(pcm, 2, 1, 0, mic, dev);  // microphone
    CHECK(mic.size() == 2 && dev.empty());
    SplitPhoneAudio(pcm, 2, 1, 2, mic, dev);  // phone audio only
    CHECK(mic.empty() && dev.size() == 2);
}

TEST(mix_parts_gain_saturation_and_missing_part) {
    std::vector<int16_t> out;
    MixParts({100, 32000}, {100, 32000}, 0.5f, out);
    CHECK((out == std::vector<int16_t>{150, 32767}));
    MixParts({}, {7, -8}, 1.0f, out);  // only phone audio present
    CHECK((out == std::vector<int16_t>{7, -8}));
}
