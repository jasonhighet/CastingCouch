#pragma once

#include "../Audio/MixerEngine.h"

namespace castingcouch
{

class BounceExporter
{
public:
    // Renders a single slot as it plays (tempo, key, speed, gain) to the Bounces folder and
    // returns the .wav, for rendered drag-out. A loop renders as exactly one seamless cycle of the
    // whole sample: the slot's loop region (first/second half) is left out of drags.
    static juce::File renderSlotToWav(const SlotVoice& slot, const MixerEngine& mixer);

    // Renders a library sample as it would play loaded into a slot (master tempo, auto key shift)
    // to the Bounces folder, for rendered drag-out from the browser.
    static juce::File renderSampleRecordToWav(MixerEngine& mixer, const SampleRecord& record);

    // Slot export: as renderSlotToWav, but only the part of the sample the slot's loop region plays
    static bool renderSlotToFile(const SlotVoice& slot,
                                 const MixerEngine& mixer,
                                 const juce::File& targetFile);

    // Renders all audible slots in the 8-slot mixer into a single stereo master bounce .wav,
    // played as the live engine plays them. numBars <= 0 picks a length every loop divides
    // evenly (at least 4 bars), so the file loops seamlessly.
    static juce::File renderMasterStackToWav(const MixerEngine& mixer,
                                             int numBars = 0);

    static bool renderMasterStackToFile(const MixerEngine& mixer,
                                        int numBars,
                                        const juce::File& targetFile);

    static juce::File getBounceDirectory();

    static bool writeBufferToWavFile(const juce::AudioBuffer<float>& buffer,
                                     double sampleRate,
                                     const juce::File& targetFile);
};

} // namespace castingcouch
