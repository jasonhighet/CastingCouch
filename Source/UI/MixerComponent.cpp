#include "MixerComponent.h"
#include "../Export/BounceExporter.h"
#include <cmath>

namespace castingcouch
{

//==============================================================================
void SlotRowComponent::DragHandleButton::paint(juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(isMouseOverOrDragging() ? Theme::accentCyan.withAlpha(0.30f) : Theme::bgDarkest);
    g.fillRoundedRectangle(r, 4.0f);
    g.setColour(isMouseOverOrDragging() ? Theme::accentCyan : Theme::borderSubtle);
    g.drawRoundedRectangle(r, 4.0f, 1.0f);

    g.setColour(Theme::textPrimary);
    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    g.drawText("[:::] DRAG", getLocalBounds(), juce::Justification::centred, false);
}

void SlotRowComponent::DragHandleButton::mouseDown(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        if (auto* parent = findParentComponentOfClass<SlotRowComponent>())
            parent->mouseDown(e);
        return;
    }
    dragInitiated = false;
}

void SlotRowComponent::DragHandleButton::mouseDrag(const juce::MouseEvent& e)
{
    if (!dragInitiated && e.getDistanceFromDragStart() > 3)
    {
        dragInitiated = true;
        if (onStartDrag)
            onStartDrag(e);
    }
}

//==============================================================================
SlotRowComponent::SlotRowComponent(int slotIdx,
                                   MixerEngine& mixer,
                                   juce::AudioFormatManager& formatMgr,
                                   juce::AudioThumbnailCache& thumbCache)
    : slotIndex(slotIdx),
      mixerEngine(mixer),
      thumbnail(512, formatMgr, thumbCache)
{
    thumbnail.addChangeListener(this);

    semiDownBtn.onClick = [this]()
    {
        auto& slot = mixerEngine.getSlot(slotIndex);
        slot.setManualSemitoneOffset(slot.getManualSemitoneOffset() - 1);
        repaint();
    };
    addAndMakeVisible(semiDownBtn);

    semiUpBtn.onClick = [this]()
    {
        auto& slot = mixerEngine.getSlot(slotIndex);
        slot.setManualSemitoneOffset(slot.getManualSemitoneOffset() + 1);
        repaint();
    };
    addAndMakeVisible(semiUpBtn);

    stemsBtn.setTooltip("Separate a stem into a new WAV file and load into the next free slot");
    stemsBtn.onClick = [this]() { showStemMenu(&stemsBtn); };
    if (StemSeparator::isInstalled())
        addAndMakeVisible(stemsBtn);

    exportBtn.setTooltip("Export pitched, stretched, trimmed loop as WAV");
    exportBtn.onClick = [this]() { exportSlotAudio(); };
    addAndMakeVisible(exportBtn);

    speedBtn.onClick = [this]()
    {
        auto& slot = mixerEngine.getSlot(slotIndex);
        float cur = slot.getSpeedMultiplier();
        float next = 1.0f;
        if (std::abs(cur - 1.0f) < 0.05f) next = 0.5f;
        else if (std::abs(cur - 0.5f) < 0.05f) next = 2.0f;
        else next = 1.0f;

        slot.setSpeedMultiplier(next);
        syncFromEngine();
    };
    addAndMakeVisible(speedBtn);

    regionBtn.setTooltip("Part of the sample to loop: the whole sample, its first half or its second half. "
                         "Exports follow this; dragging out always hands over the whole sample.");
    regionBtn.setColour(juce::TextButton::buttonOnColourId, Theme::accentCyan.withAlpha(0.55f));
    regionBtn.onClick = [this]()
    {
        auto& slot = mixerEngine.getSlot(slotIndex);
        switch (slot.getLoopRegion())
        {
            case LoopRegion::Whole:      slot.setLoopRegion(LoopRegion::FirstHalf); break;
            case LoopRegion::FirstHalf:  slot.setLoopRegion(LoopRegion::SecondHalf); break;
            case LoopRegion::SecondHalf: slot.setLoopRegion(LoopRegion::Whole); break;
        }
        syncFromEngine();
    };
    addAndMakeVisible(regionBtn);

    gainSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    gainSlider.setRange(-36.0, 6.0, 0.1);
    gainSlider.setValue(0.0, juce::dontSendNotification);
    gainSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 20);
    gainSlider.setTextValueSuffix(" dB");
    gainSlider.onValueChange = [this]()
    {
        mixerEngine.getSlot(slotIndex).setGainDb(static_cast<float>(gainSlider.getValue()));
    };
    addAndMakeVisible(gainSlider);

    muteBtn.setClickingTogglesState(true);
    muteBtn.setColour(juce::TextButton::buttonOnColourId, Theme::accentOrange);
    muteBtn.onClick = [this]()
    {
        mixerEngine.getSlot(slotIndex).setMuted(muteBtn.getToggleState());
        repaint();
    };
    addAndMakeVisible(muteBtn);

    soloBtn.setClickingTogglesState(true);
    soloBtn.setColour(juce::TextButton::buttonOnColourId, Theme::accentYellow);
    soloBtn.onClick = [this]()
    {
        mixerEngine.getSlot(slotIndex).setSoloed(soloBtn.getToggleState());
        repaint();
    };
    addAndMakeVisible(soloBtn);

    clearBtn.onClick = [this]()
    {
        mixerEngine.clearSlot(slotIndex);
        syncFromEngine();
        if (onSlotModified)
            onSlotModified();
    };
    addAndMakeVisible(clearBtn);

    dragHandle.onStartDrag = [this](const juce::MouseEvent& e)
    {
        startSlotFileDrag(e);
    };
    addAndMakeVisible(dragHandle);

    syncFromEngine();
}

SlotRowComponent::~SlotRowComponent()
{
    thumbnail.removeChangeListener(this);
}

void SlotRowComponent::changeListenerCallback(juce::ChangeBroadcaster*)
{
    repaint();
}

void SlotRowComponent::syncFromEngine()
{
    auto& slot = mixerEngine.getSlot(slotIndex);
    auto asset = slot.getCurrentAssetUI();

    if (asset != nullptr)
    {
        if (loadedFilePath != asset->metadata.filePath)
        {
            loadedFilePath = asset->metadata.filePath;
            thumbnail.setSource(new juce::FileInputSource(juce::File(loadedFilePath)));
        }
    }
    else if (loadedFilePath.isNotEmpty())
    {
        loadedFilePath.clear();
        thumbnail.clear();
    }

    muteBtn.setToggleState(slot.isMuted(), juce::dontSendNotification);
    soloBtn.setToggleState(slot.isSoloed(), juce::dontSendNotification);
    gainSlider.setValue(slot.getGainDb(), juce::dontSendNotification);
    stemsBtn.setEnabled(asset != nullptr);

    float mult = slot.getSpeedMultiplier();
    if (std::abs(mult - 0.5f) < 0.05f) speedBtn.setButtonText("1/2x");
    else if (std::abs(mult - 2.0f) < 0.05f) speedBtn.setButtonText("2x");
    else speedBtn.setButtonText("1x");

    const auto region = slot.getLoopRegion();
    regionBtn.setButtonText(region == LoopRegion::FirstHalf ? "1st" : region == LoopRegion::SecondHalf ? "2nd" : "Full");
    regionBtn.setToggleState(region != LoopRegion::Whole, juce::dontSendNotification);

    repaint();
}

void SlotRowComponent::showStemMenu(juce::Component* targetComp)
{
    if (!StemSeparator::isInstalled())
        return;

    auto asset = mixerEngine.getSlot(slotIndex).getCurrentAssetUI();
    if (asset == nullptr || asset->metadata.filePath.isEmpty())
        return;

    juce::PopupMenu menu;
    menu.addSectionHeader("Separate Stem -> Next Free Slot");
    int idx = 1;
    for (auto opt : StemOptions::all())
        menu.addItem(idx++, StemOptions::displayName(opt));

    SampleRecord srcRec = asset->metadata;
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(targetComp),
        [this, srcRec](int result)
        {
            if (result >= 1 && result <= StemOptions::kCount && onSeparateStem)
            {
                auto opt = StemOptions::all()[static_cast<size_t>(result - 1)];
                onSeparateStem(srcRec, opt);
            }
        });
}

void SlotRowComponent::mouseDown(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        auto& slot = mixerEngine.getSlot(slotIndex);
        auto asset = slot.getCurrentAssetUI();
        if (asset != nullptr && asset->metadata.filePath.isNotEmpty())
        {
            juce::PopupMenu menu;
            menu.addSectionHeader("Slot " + juce::String(slotIndex + 1) + ": " + asset->metadata.fileName);
            menu.addItem(1, "Open in File Explorer");
            menu.addItem(2, "Show in Tree View");
            menu.addItem(4, "Export as WAV...");

            if (StemSeparator::isInstalled())
            {
                juce::PopupMenu stemSub;
                for (int i = 0; i < StemOptions::kCount; ++i)
                    stemSub.addItem(100 + i, StemOptions::displayName(StemOptions::all()[static_cast<size_t>(i)]));
                menu.addSubMenu("Separate Stem to Next Slot", stemSub);
            }

            menu.addSeparator();
            menu.addItem(3, "Clear Slot");
            menu.addItem(5, "Delete Sample...");

            juce::String filePath = asset->metadata.filePath;
            SampleRecord srcRec = asset->metadata;
            juce::Component::SafePointer<SlotRowComponent> safeThis(this);
            menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
                [safeThis, filePath, srcRec](int result)
                {
                    if (safeThis == nullptr)
                        return;

                    if (result == 1)
                    {
                        juce::File(filePath).revealToUser();
                    }
                    else if (result == 2)
                    {
                        if (safeThis->onShowInTree)
                            safeThis->onShowInTree(filePath);
                    }
                    else if (result == 3)
                    {
                        safeThis->mixerEngine.clearSlot(safeThis->slotIndex);
                        safeThis->syncFromEngine();
                        if (safeThis->onSlotModified)
                            safeThis->onSlotModified();
                    }
                    else if (result == 4)
                    {
                        safeThis->exportSlotAudio();
                    }
                    else if (result == 5)
                    {
                        if (safeThis->onDeleteSample)
                            safeThis->onDeleteSample(srcRec);
                    }
                    else if (result >= 100 && result < 100 + StemOptions::kCount && safeThis->onSeparateStem)
                    {
                        auto opt = StemOptions::all()[static_cast<size_t>(result - 100)];
                        safeThis->onSeparateStem(srcRec, opt);
                    }
                });
        }
    }
}

void SlotRowComponent::startSlotFileDrag(const juce::MouseEvent& e)
{
    juce::ignoreUnused(e);
    auto& slot = mixerEngine.getSlot(slotIndex);
    auto asset = slot.getCurrentAssetUI();
    if (asset == nullptr)
        return;

    // Original file untouched, or a copy rendered as the slot plays (tempo, key, speed, gain)
    juce::File fileToDrag(asset->metadata.filePath);
    if (mixerEngine.isDragOutRendered())
    {
        juce::MouseCursor::showWaitCursor();
        fileToDrag = BounceExporter::renderSlotToWav(slot, mixerEngine);
        juce::MouseCursor::hideWaitCursor();
    }

    if (fileToDrag.existsAsFile())
        juce::DragAndDropContainer::performExternalDragDropOfFiles({ fileToDrag.getFullPathName() }, false, this);
}

void SlotRowComponent::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    auto& slot = mixerEngine.getSlot(slotIndex);
    auto asset = slot.getCurrentAssetUI();

    g.setColour(asset != nullptr ? Theme::bgSlot : Theme::bgDarkest.brighter(0.04f));
    g.fillRoundedRectangle(bounds, 4.0f);
    g.setColour(Theme::borderSubtle);
    g.drawRoundedRectangle(bounds, 4.0f, 1.0f);

    // 1. Slot Number pill (01..08)
    juce::Rectangle<int> slotNumRect(6, 4, 34, getHeight() - 8);
    g.setColour(asset != nullptr ? Theme::accentCyan.withAlpha(0.20f) : Theme::bgDarkest);
    g.fillRoundedRectangle(slotNumRect.toFloat(), 3.0f);
    g.setColour(asset != nullptr ? Theme::accentCyan : Theme::textMuted);
    g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    g.drawText(juce::String::formatted("%02d", slotIndex + 1), slotNumRect, juce::Justification::centred, false);

    // 2. Waveform & File Name area
    g.setColour(Theme::bgDarkest);
    g.fillRoundedRectangle(waveBounds.toFloat(), 3.0f);

    if (asset != nullptr)
    {
        if (thumbnail.getTotalLength() > 0.0)
        {
            g.setColour(slot.isMuted() ? Theme::textMuted.withAlpha(0.35f) : Theme::accentCyan.withAlpha(0.45f));
            thumbnail.drawChannels(g, waveBounds.reduced(2), 0.0, thumbnail.getTotalLength(), 0.9f);
        }

        // Dim the half the slot's loop region leaves out
        const auto region = slot.getLoopRegion();
        if (region != LoopRegion::Whole)
        {
            auto shade = waveBounds;
            auto unplayed = region == LoopRegion::FirstHalf ? shade.removeFromRight(waveBounds.getWidth() / 2)
                                                            : shade.removeFromLeft(waveBounds.getWidth() / 2);
            g.setColour(Theme::bgDarkest.withAlpha(0.65f));
            g.fillRect(unplayed);
        }

        // Playhead line
        float playPos = slot.getNormalizedPlayhead();
        int px = waveBounds.getX() + static_cast<int>(playPos * static_cast<float>(waveBounds.getWidth()));
        g.setColour(Theme::accentOrange);
        g.drawVerticalLine(px, static_cast<float>(waveBounds.getY() + 1), static_cast<float>(waveBounds.getBottom() - 1));

        // Filename overlay
        g.setColour(Theme::textPrimary);
        g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
        juce::String title = asset->metadata.fileName;
        if (asset->metadata.bpm.has_value())
            title += "  [" + juce::String(BpmUtils::normalise(*asset->metadata.bpm), 0) + " BPM]";
        g.drawText(title, waveBounds.reduced(8, 0), juce::Justification::centredLeft, true);
    }
    else
    {
        g.setColour(Theme::textMuted);
        g.setFont(juce::FontOptions(12.0f));
        g.drawText("<Empty Slot - Double-click a sample above or click 1-16 to load>",
                   waveBounds.reduced(8, 0), juce::Justification::centredLeft, true);
    }

    // 3. Source Key badge
    g.setColour(Theme::bgDarkest);
    g.fillRoundedRectangle(srcKeyBounds.toFloat(), 3.0f);
    g.setColour(asset != nullptr ? Theme::textPrimary : Theme::textMuted);
    g.setFont(juce::FontOptions(12.0f));
    juce::String keyText = "--";
    if (asset != nullptr)
        keyText = PitchUtils::formatKey(asset->metadata.rootPitchClass, asset->metadata.mode);
    g.drawText(keyText, srcKeyBounds, juce::Justification::centred, false);

    // 4. Semitone Shift badge
    int totalSt = slot.getTotalSemitoneShift();
    bool hasKey = (asset != nullptr && asset->metadata.rootPitchClass.has_value()) || (totalSt != 0);
    g.setColour(asset != nullptr ? Theme::getShiftBadgeColour(totalSt, hasKey) : Theme::bgDarkest);
    g.fillRoundedRectangle(shiftBounds.toFloat(), 3.0f);
    g.setColour((asset != nullptr && hasKey) ? Theme::bgDarkest : Theme::textMuted);
    g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    juce::String stStr = (asset != nullptr)
                             ? ((totalSt > 0 ? "+" : "") + juce::String(totalSt) + " st")
                             : "--";
    g.drawText(stStr, shiftBounds, juce::Justification::centred, false);

    // 5. Peak meter bar under volume slider
    float peak = slot.getPeakLevel();
    if (peak > 0.005f)
    {
        auto sBounds = gainSlider.getBounds();
        int meterW = static_cast<int>(juce::jlimit(0.0f, 1.0f, peak) * static_cast<float>(sBounds.getWidth() - 50));
        g.setColour(peak > 0.9f ? Theme::accentRed : Theme::accentGreen.withAlpha(0.75f));
        g.fillRect(sBounds.getX(), sBounds.getBottom() - 3, meterW, 2);
    }
}

void SlotRowComponent::exportSlotAudio()
{
    auto& slot = mixerEngine.getSlot(slotIndex);
    auto asset = slot.getCurrentAssetUI();
    if (asset == nullptr)
        return;

    auto baseName = juce::File(asset->metadata.filePath).getFileNameWithoutExtension();
    baseName = juce::File::createLegalFileName(baseName);

    int totalSemi = slot.getTotalSemitoneShift();
    juce::String keyTag = PitchUtils::pitchClassToString(mixerEngine.getTargetRootPitchClass()) +
                          (mixerEngine.getTargetScaleMode() == ScaleMode::Minor ? "m" : "maj");
    juce::String bpmTag = juce::String(static_cast<int>(std::round(mixerEngine.getMasterBpm()))) + "bpm";
    juce::String shiftTag = (totalSemi >= 0 ? "+" : "") + juce::String(totalSemi) + "st";
    juce::String regionTag;
    if (slot.getLoopRegion() == LoopRegion::FirstHalf) regionTag = "_1sthalf";
    else if (slot.getLoopRegion() == LoopRegion::SecondHalf) regionTag = "_2ndhalf";
    juce::String defaultName = baseName + "_" + bpmTag + "_" + keyTag + "_" + shiftTag + regionTag + ".wav";

    fileChooser = std::make_unique<juce::FileChooser>(
        "Export Slot " + juce::String(slotIndex + 1) + " (Pitched + Stretched Loop) as WAV",
        juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile(defaultName),
        "*.wav");

    auto chooserFlags = juce::FileBrowserComponent::saveMode |
                 juce::FileBrowserComponent::canSelectFiles |
                 juce::FileBrowserComponent::warnAboutOverwriting;

    fileChooser->launchAsync(chooserFlags, [this](const juce::FileChooser& fc)
    {
        auto result = fc.getResult();
        if (result == juce::File())
            return;

        if (!result.hasFileExtension(".wav"))
            result = result.withFileExtension(".wav");

        const int sIdx = slotIndex;

        (void) juce::Thread::launch([&engine = mixerEngine, sIdx, result]()
        {
            auto& slotVoice = engine.getSlot(sIdx);
            bool ok = BounceExporter::renderSlotToFile(slotVoice, engine, result);
            if (!ok)
            {
                juce::MessageManager::callAsync([path = result.getFullPathName()]()
                {
                    auto opts = juce::MessageBoxOptions::makeOptionsOk(
                        juce::AlertWindow::WarningIcon,
                        "Export Error",
                        "Failed to render slot audio to:\n" + path);
                    juce::AlertWindow::showAsync(opts, nullptr);
                });
            }
        });
    });
}

void SlotRowComponent::resized()
{
    auto r = getLocalBounds().reduced(6, 4);

    // Left side: Slot number pill space (34px pill + 6px gap)
    r.removeFromLeft(40);

    // Right side: controls laid out from right edge inward so DRAG is always visible next to Export
    dragHandle.setBounds(r.removeFromRight(62));
    r.removeFromRight(6);

    exportBtn.setBounds(r.removeFromRight(54));
    r.removeFromRight(6);

    if (stemsBtn.isVisible())
    {
        stemsBtn.setBounds(r.removeFromRight(48));
        r.removeFromRight(6);
    }

    clearBtn.setBounds(r.removeFromRight(24));
    r.removeFromRight(4);

    soloBtn.setBounds(r.removeFromRight(26));
    r.removeFromRight(3);

    muteBtn.setBounds(r.removeFromRight(26));
    r.removeFromRight(6);

    gainSlider.setBounds(r.removeFromRight(136));
    r.removeFromRight(6);

    regionBtn.setBounds(r.removeFromRight(36));
    r.removeFromRight(4);

    speedBtn.setBounds(r.removeFromRight(36));
    r.removeFromRight(6);

    semiUpBtn.setBounds(r.removeFromRight(22));
    r.removeFromRight(2);

    shiftBounds = r.removeFromRight(52);
    r.removeFromRight(2);

    semiDownBtn.setBounds(r.removeFromRight(22));
    r.removeFromRight(6);

    srcKeyBounds = r.removeFromRight(64);
    r.removeFromRight(8);

    // Remaining area in the middle is the waveform and name
    waveBounds = r;
}



//==============================================================================
MixerComponent::MixerComponent(MixerEngine& mixer)
    : mixerEngine(mixer)
{
    formatManager.registerBasicFormats();

    slotContainer.setOpaque(false);
    for (int i = 0; i < MixerEngine::kNumSlots; ++i)
    {
        slotRows[static_cast<size_t>(i)] = std::make_unique<SlotRowComponent>(
            i, mixerEngine, formatManager, thumbnailCache);
        slotRows[static_cast<size_t>(i)]->onSlotModified = [this]()
        {
            if (onSlotsChanged)
                onSlotsChanged();
        };
        slotRows[static_cast<size_t>(i)]->onShowInTree = [this](const juce::String& p)
        {
            if (onShowInTree)
                onShowInTree(p);
        };
        slotRows[static_cast<size_t>(i)]->onSeparateStem = [this](const SampleRecord& src, StemOption opt)
        {
            if (onSeparateStem)
                onSeparateStem(src, opt);
        };
        slotRows[static_cast<size_t>(i)]->onDeleteSample = [this](const SampleRecord& src)
        {
            if (onDeleteSample)
                onDeleteSample(src);
        };
        slotContainer.addAndMakeVisible(*slotRows[static_cast<size_t>(i)]);
    }

    viewport.setViewedComponent(&slotContainer, false);
    viewport.setScrollBarsShown(true, false, false, true);
    addAndMakeVisible(viewport);

    clearAllBtn.onClick = [this]()
    {
        mixerEngine.clearAllSlots();
        refreshAllSlots();
        if (onSlotsChanged)
            onSlotsChanged();
    };
    addAndMakeVisible(clearAllBtn);

    exportMasterBtn.setColour(juce::TextButton::buttonColourId, Theme::accentOrange);
    exportMasterBtn.setColour(juce::TextButton::textColourOffId, Theme::bgDarkest);
    exportMasterBtn.onClick = [this]()
    {
        exportMasterMix();
    };
    addAndMakeVisible(exportMasterBtn);

    startTimerHz(30);
}

MixerComponent::~MixerComponent()
{
    stopTimer();
}

void MixerComponent::refreshAllSlots()
{
    for (auto& row : slotRows)
        row->syncFromEngine();
}


void MixerComponent::timerCallback()
{
    if (!mixerEngine.isEffectivelyPlaying())
        return;

    for (size_t i = 0; i < slotRows.size(); ++i)
    {
        if (!mixerEngine.getSlot(static_cast<int>(i)).isEmpty())
            slotRows[i]->repaint();
    }
}

void MixerComponent::exportMasterMix()
{
    juce::String keyTag = PitchUtils::pitchClassToString(mixerEngine.getTargetRootPitchClass()) +
                          (mixerEngine.getTargetScaleMode() == ScaleMode::Minor ? "m" : "maj");
    juce::String bpmTag = juce::String(static_cast<int>(std::round(mixerEngine.getMasterBpm()))) + "bpm";
    juce::String defaultName = "CastingCouch_Master_" + bpmTag + "_" + keyTag + ".wav";

    masterChooser = std::make_unique<juce::FileChooser>(
        "Export Master Mix (Unmuted / Soloed Slots) as WAV",
        juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile(defaultName),
        "*.wav");

    auto chooserFlags = juce::FileBrowserComponent::saveMode |
                 juce::FileBrowserComponent::canSelectFiles |
                 juce::FileBrowserComponent::warnAboutOverwriting;

    masterChooser->launchAsync(chooserFlags, [this](const juce::FileChooser& fc)
    {
        auto result = fc.getResult();
        if (result == juce::File())
            return;

        if (!result.hasFileExtension(".wav"))
            result = result.withFileExtension(".wav");

        (void) juce::Thread::launch([&engine = mixerEngine, result]()
        {
            bool ok = BounceExporter::renderMasterStackToFile(engine, 0, result);
            if (!ok)
            {
                juce::MessageManager::callAsync([path = result.getFullPathName()]()
                {
                    auto opts = juce::MessageBoxOptions::makeOptionsOk(
                        juce::AlertWindow::WarningIcon,
                        "Export Error",
                        "Failed to render master mix to:\n" + path);
                    juce::AlertWindow::showAsync(opts, nullptr);
                });
            }
        });
    });
}

void MixerComponent::paint(juce::Graphics& g)
{
    g.fillAll(Theme::bgPanel);
    g.setColour(Theme::borderSubtle);
    g.drawRect(getLocalBounds(), 1);

    auto headerRect = getLocalBounds().removeFromTop(28);
    g.setColour(Theme::bgHeader);
    g.fillRect(headerRect);

    g.setColour(Theme::textSecondary);
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    g.drawText("16-SLOT HARMONIC AUDITION MIXER  (8 shown, scroll for more; right-click slot for Explorer/Tree options; drag [:::] to export)",
               12, 0, getWidth() - 330, 28, juce::Justification::centredLeft, true);
}

void MixerComponent::resized()
{
    auto area = getLocalBounds();
    auto header = area.removeFromTop(28).reduced(6, 3);

    exportMasterBtn.setBounds(header.removeFromRight(140));
    header.removeFromRight(6);
    clearAllBtn.setBounds(header.removeFromRight(80));

    area.reduce(4, 2);
    viewport.setBounds(area);

    const int visibleSlots = 8;
    const int gap = 3;
    const int availableH = area.getHeight();
    const int rowH = std::max(36, (availableH - gap * (visibleSlots - 1)) / visibleSlots);
    const int totalContentH = MixerEngine::kNumSlots * rowH + (MixerEngine::kNumSlots - 1) * gap;

    int containerW = viewport.getMaximumVisibleWidth();
    slotContainer.setBounds(0, 0, containerW, totalContentH);

    int curY = 0;
    for (int i = 0; i < MixerEngine::kNumSlots; ++i)
    {
        slotRows[static_cast<size_t>(i)]->setBounds(0, curY, containerW, rowH);
        curY += rowH + gap;
    }
}

} // namespace castingcouch
