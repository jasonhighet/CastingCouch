#pragma once

#include "../Audio/MixerEngine.h"

namespace castingcouch
{

class BounceExporter
{
public:
    // Renders a single slot (warped to targetBpm and pitch-shifted by slot's totalSemitoneShift)
    // to %LOCALAPPDATA%/CastingCouch/Bounces/ and returns the rendered .wav File.
    static juce::File renderSlotToWav(const SlotVoice& slot,
                                      double targetBpm,
                                      int targetRootPitchClass,
                                      ScaleMode targetMode);

    // Renders a SampleRecord directly from disk (warped + pitch-shifted) for browser drag-export
    static juce::File renderSampleRecordToWav(const SampleRecord& record,
                                              double targetBpm,
                                              int semitoneShift,
                                              int targetRootPitchClass,
                                              ScaleMode targetMode);

    static bool renderSlotToFile(const SlotVoice& slot,
                                 double targetBpm,
                                 int targetRootPitchClass,
                                 ScaleMode targetMode,
                                 const juce::File& targetFile);

    // Renders all audible slots in the 8-slot mixer into a single stereo master bounce .wav
    static juce::File renderMasterStackToWav(const MixerEngine& mixer,
                                             int numBars = 4);

    static bool renderMasterStackToFile(const MixerEngine& mixer,
                                        int numBars,
                                        const juce::File& targetFile);

    static juce::File getBounceDirectory();

private:
    static bool writeBufferToWavFile(const juce::AudioBuffer<float>& buffer,
                                     double sampleRate,
                                     const juce::File& targetFile);
};

} // namespace castingcouch
