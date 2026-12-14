#pragma once

#include "../Audio/MixerEngine.h"
#include "../Audio/StemSeparator.h"
#include "Theme.h"
#include <array>
#include <functional>
#include <memory>

namespace castingcouch
{

class SlotRowComponent : public juce::Component,
                         public juce::ChangeListener
{
public:
    SlotRowComponent(int slotIdx,
                     MixerEngine& mixer,
                     juce::AudioFormatManager& formatMgr,
                     juce::AudioThumbnailCache& thumbCache);
    ~SlotRowComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;

    void syncFromEngine();

    void mouseDown(const juce::MouseEvent& e) override;

    std::function<void()> onSlotModified;
    std::function<void(const juce::String& filePath)> onShowInTree;
    std::function<void(const SampleRecord& source, StemOption option)> onSeparateStem;
    std::function<void(const SampleRecord& source)> onDeleteSample;

private:
    class DragHandleButton : public juce::Component
    {
    public:
        std::function<void(const juce::MouseEvent&)> onStartDrag;
        void paint(juce::Graphics& g) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseDown(const juce::MouseEvent& e) override;
    private:
        bool dragInitiated = false;
    };

    void startSlotFileDrag(const juce::MouseEvent& e);

    int slotIndex = 0;
    MixerEngine& mixerEngine;
    juce::AudioThumbnail thumbnail;
    juce::String loadedFilePath;
    juce::Rectangle<int> waveBounds;
    juce::Rectangle<int> srcKeyBounds;
    juce::Rectangle<int> shiftBounds;

    void exportSlotAudio();
    void showStemMenu(juce::Component* targetComp);

    juce::TextButton semiDownBtn { "-" };
    juce::TextButton semiUpBtn { "+" };
    juce::TextButton speedBtn { "1x" };
    juce::TextButton regionBtn { "Full" };
    juce::Slider gainSlider;
    juce::TextButton muteBtn { "M" };
    juce::TextButton soloBtn { "S" };
    juce::TextButton clearBtn { "X" };
    juce::TextButton stemsBtn { "Stems" };
    juce::TextButton exportBtn { "Export" };
    DragHandleButton dragHandle;
    std::unique_ptr<juce::FileChooser> fileChooser;
};

class MixerComponent : public juce::Component,
                       private juce::Timer
{
public:
    MixerComponent(MixerEngine& mixer);
    ~MixerComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void refreshAllSlots();

    std::function<void()> onSlotsChanged;
    std::function<void(const juce::String& filePath)> onShowInTree;
    std::function<void(const SampleRecord& source, StemOption option)> onSeparateStem;
    std::function<void(const SampleRecord& source)> onDeleteSample;

private:
    void timerCallback() override;
    void exportMasterMix();

    MixerEngine& mixerEngine;
    juce::AudioFormatManager formatManager;
    juce::AudioThumbnailCache thumbnailCache { 32 };

    juce::Viewport viewport;
    juce::Component slotContainer;
    std::array<std::unique_ptr<SlotRowComponent>, MixerEngine::kNumSlots> slotRows;
    juce::TextButton clearAllBtn { "Clear All" };
    juce::TextButton exportMasterBtn { "Export Master..." };
    std::unique_ptr<juce::FileChooser> masterChooser;
};

} // namespace castingcouch
