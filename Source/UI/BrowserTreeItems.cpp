#include "BrowserTreeItems.h"
#include "BrowserComponent.h"

namespace castingcouch
{

SampleTreeItem::SampleTreeItem(const SampleRecord& r, BrowserComponent& b, MixerEngine& m)
    : sample(r), browser(b), mixer(m)
{
}

void SampleTreeItem::paintItem(juce::Graphics& g, int width, int height)
{
    if (isSelected())
        g.fillAll(Theme::accentCyan.withAlpha(0.20f));

    auto curPreview = mixer.getPreviewVoice().getCurrentAssetUI();
    bool isPreviewing = (curPreview != nullptr && curPreview->metadata.filePath == sample.filePath);

    if (isPreviewing)
        g.fillAll(Theme::accentGreen.withAlpha(0.25f));

    // Audio file icon (green play triangle if previewing, cyan file icon otherwise)
    if (isPreviewing)
    {
        g.setColour(Theme::accentGreen);
        juce::Path playTriangle;
        playTriangle.addTriangle(5.0f, 7.0f, 16.0f, 13.0f, 5.0f, 19.0f);
        g.fillPath(playTriangle);
    }
    else
    {
        g.setColour(Theme::accentCyan.withAlpha(0.8f));
        juce::Rectangle<float> iconRect(4.0f, 6.0f, 13.0f, 14.0f);
        g.drawRoundedRectangle(iconRect, 2.0f, 1.0f);
        g.drawHorizontalLine(11, 7.0f, 14.0f);
        g.drawHorizontalLine(14, 7.0f, 12.0f);
    }

    // Layout from right:
    const int rightMargin = 6;
    const float slotAreaW = 74.0f;
    const float slotAreaX = static_cast<float>(width - rightMargin) - slotAreaW;
    const int shiftW = 54;
    const int shiftX = static_cast<int>(slotAreaX) - 6 - shiftW;
    const int keyW = 60;
    const int keyX = shiftX - 6 - keyW;
    const int bpmW = 50;
    const int bpmX = keyX - 6 - bpmW;
    const int typeW = 50;
    const int typeX = bpmX - 6 - typeW;
    const int durW = 40;
    const int durX = typeX - 4 - durW;

    // 1. Filename
    g.setColour(Theme::textPrimary);
    g.setFont(juce::FontOptions(12.5f));
    int textMaxW = std::max(50, durX - 26);
    g.drawText(sample.fileName, 22, 0, textMaxW, height, juce::Justification::centredLeft, true);

    // 2. Duration
    g.setColour(Theme::textMuted);
    g.setFont(juce::FontOptions(11.0f));
    g.drawText(juce::String(sample.durationSec, 1) + "s", durX, 0, durW, height, juce::Justification::centredRight, false);

    // 3. Type badge
    auto typeBadge = juce::Rectangle<float>(static_cast<float>(typeX), 4.0f, static_cast<float>(typeW), static_cast<float>(height - 8));
    bool isLoop = (sample.sampleType == SampleType::Loop);
    g.setColour(isLoop ? Theme::accentCyan.withAlpha(0.22f) : Theme::accentOrange.withAlpha(0.22f));
    g.fillRoundedRectangle(typeBadge, 3.0f);
    g.setColour(isLoop ? Theme::accentCyan : Theme::accentOrange);
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.drawText(isLoop ? "LOOP" : "1-SHOT", typeBadge.toNearestInt(), juce::Justification::centred, false);

    // 4. BPM
    g.setColour(sample.bpm.has_value() ? Theme::textPrimary : Theme::textMuted);
    g.setFont(juce::FontOptions(12.0f));
    juce::String bpmStr = "--";
    if (sample.bpm.has_value())
    {
        bpmStr = BpmUtils::toDisplayString(*sample.bpm);
        if (sample.source == MetadataSource::Asd)
            bpmStr += "*";
        else if (sample.source == MetadataSource::Inferred)
            bpmStr += "~";
    }
    g.drawText(bpmStr, bpmX, 0, bpmW, height, juce::Justification::centred, false);

    // 5. Key
    g.setColour(sample.rootPitchClass.has_value() ? Theme::textPrimary : Theme::textMuted);
    g.setFont(juce::FontOptions(12.0f));
    g.drawText(PitchUtils::formatKey(sample.rootPitchClass, sample.mode), keyX, 0, keyW, height, juce::Justification::centred, false);

    // 6. Shift badge
    auto shiftBadge = juce::Rectangle<float>(static_cast<float>(shiftX), 4.0f, static_cast<float>(shiftW), static_cast<float>(height - 8));
    bool hasKey = sample.rootPitchClass.has_value();
    g.setColour(Theme::getShiftBadgeColour(sample.calculatedSemitoneShift, hasKey));
    g.fillRoundedRectangle(shiftBadge, 3.0f);
    g.setColour(hasKey ? Theme::bgDarkest : Theme::textSecondary);
    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    juce::String shiftStr = "0 st";
    if (hasKey && sample.calculatedSemitoneShift != 0)
        shiftStr = (sample.calculatedSemitoneShift > 0 ? "+" : "") + juce::String(sample.calculatedSemitoneShift) + " st";
    g.drawText(shiftStr, shiftBadge.toNearestInt(), juce::Justification::centred, false);

    // 7. Slot button with crisp vector chevron
    juce::Rectangle<float> slotBtnRect(slotAreaX, 3.0f, slotAreaW, static_cast<float>(height - 6));
    g.setColour(Theme::bgSlot);
    g.fillRoundedRectangle(slotBtnRect, 3.0f);
    g.setColour(Theme::borderSubtle);
    g.drawRoundedRectangle(slotBtnRect, 3.0f, 1.0f);
    g.setColour(Theme::accentCyan);
    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    g.drawText("Slot", slotBtnRect.withTrimmedRight(14.0f).toNearestInt(), juce::Justification::centred, false);

    float arrowX = slotBtnRect.getRight() - 15.0f;
    float arrowY = slotBtnRect.getCentreY();
    juce::Path chevron;
    chevron.addTriangle(arrowX - 3.5f, arrowY - 1.5f,
                        arrowX + 3.5f, arrowY - 1.5f,
                        arrowX,        arrowY + 2.5f);
    g.fillPath(chevron);
}

void SampleTreeItem::itemClicked(const juce::MouseEvent& e)
{
    // e is relative to this item's left edge; use the item's own width (matches paintItem)
    // rather than the tree content component width, which includes the indent.
    const int itemW = getItemPosition(false).getWidth();
    const int rightMargin = 6;
    const float slotAreaW = 74.0f;
    const float slotAreaX = static_cast<float>(itemW - rightMargin) - slotAreaW;

    if (e.mods.isPopupMenu())
    {
        juce::PopupMenu menu;
        menu.addSectionHeader(sample.fileName);
        menu.addItem(100, "Load to Next Slot");
        juce::PopupMenu slotSubMenu;
        for (int s = 0; s < MixerEngine::kNumSlots; ++s)
        {
            auto asset = mixer.getSlot(s).getCurrentAssetUI();
            juce::String txt = "Slot " + juce::String(s + 1) + ": ";
            txt += (asset != nullptr) ? asset->metadata.fileName : "<Empty>";
            slotSubMenu.addItem(s + 1, txt);
        }
        menu.addSubMenu("Load to Slot...", slotSubMenu);

        if (StemSeparator::isInstalled())
        {
            juce::PopupMenu stemSub;
            for (int i = 0; i < StemOptions::kCount; ++i)
                stemSub.addItem(200 + i, StemOptions::displayName(StemOptions::all()[static_cast<size_t>(i)]));
            menu.addSubMenu("Separate Stem to Next Slot", stemSub);
        }

        if (sample.bpm.has_value())
        {
            menu.addSeparator();
            menu.addItem(104, "Set Master BPM to " + BpmUtils::toDisplayString(*sample.bpm));
        }
        menu.addSeparator();
        menu.addItem(101, "Open in File Explorer");
        menu.addSeparator();
        menu.addItem(103, "Delete Sample...");

        SampleRecord rec = sample;
        juce::Component::SafePointer<BrowserComponent> safeBrowser(&browser);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(e.eventComponent),
            [safeBrowser, rec](int result)
            {
                if (safeBrowser == nullptr)
                    return;

                if (result == 100)
                {
                    safeBrowser->loadSampleToNextSlot(rec);
                }
                else if (result >= 1 && result <= MixerEngine::kNumSlots)
                {
                    safeBrowser->loadSampleToSlot(result - 1, rec);
                }
                else if (result >= 200 && result < 200 + StemOptions::kCount && safeBrowser->onSeparateStem)
                {
                    auto opt = StemOptions::all()[static_cast<size_t>(result - 200)];
                    safeBrowser->onSeparateStem(rec, opt);
                }
                else if (result == 101)
                {
                    juce::File(rec.filePath).revealToUser();
                }
                else if (result == 104 && rec.bpm.has_value() && safeBrowser->onSetMasterBpm)
                {
                    safeBrowser->onSetMasterBpm(BpmUtils::normalise(*rec.bpm));
                }
                else if (result == 103 && safeBrowser->onDeleteSample)
                {
                    safeBrowser->onDeleteSample(rec);
                }
            });
        return;
    }

    if (e.x >= slotAreaX && e.x < slotAreaX + slotAreaW)
    {
        juce::PopupMenu menu;
        menu.addSectionHeader("Load into Slot");
        for (int s = 0; s < MixerEngine::kNumSlots; ++s)
        {
            auto asset = mixer.getSlot(s).getCurrentAssetUI();
            juce::String txt = "Slot " + juce::String(s + 1) + ": ";
            txt += (asset != nullptr) ? asset->metadata.fileName : "<Empty>";
            menu.addItem(s + 1, txt);
        }

        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(e.eventComponent),
            [this](int result)
            {
                if (result >= 1 && result <= MixerEngine::kNumSlots)
                    browser.loadSampleToSlot(result - 1, sample);
            });
        return;
    }

    // Single click previews warped & harmonized; if already playing, stop!
    auto curAsset = mixer.getPreviewVoice().getCurrentAssetUI();
    if (curAsset != nullptr && curAsset->metadata.filePath == sample.filePath)
    {
        mixer.clearSlot(-1);
    }
    else
    {
        mixer.loadSampleIntoSlot(-1, sample);
    }
    browser.repaint();
}

void SampleTreeItem::itemDoubleClicked(const juce::MouseEvent&)
{
    mixer.clearSlot(-1);
    browser.loadSampleToNextSlot(sample);
}

juce::var SampleTreeItem::getDragSourceDescription()
{
    juce::String dragFilePath = sample.filePath;
    if (juce::File(dragFilePath).existsAsFile())
    {
        juce::StringArray files { dragFilePath };
        juce::DragAndDropContainer::performExternalDragDropOfFiles(files, false, &browser);
    }
    return dragFilePath;
}

} // namespace castingcouch
