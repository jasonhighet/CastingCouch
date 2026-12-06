#pragma once

#include <JuceHeader.h>
#include "../Metadata/SampleMetadata.h"
#include "../Audio/MixerEngine.h"
#include "Theme.h"
#include <algorithm>
#include <memory>
#include <vector>

namespace castingcouch
{

class BrowserComponent;

struct FolderTreeNode
{
    juce::String name;
    int depth = 0;
    std::vector<std::unique_ptr<FolderTreeNode>> children;
    std::vector<const SampleRecord*> samples;
    int totalCount = 0;
};

class RootTreeItem : public juce::TreeViewItem
{
public:
    bool mightContainSubItems() override { return true; }
    juce::String getUniqueName() const override { return "root"; }
    int getItemHeight() const override { return 0; }
    void paintItem(juce::Graphics&, int, int) override {}
};

class FolderTreeItem : public juce::TreeViewItem
{
public:
    FolderTreeItem(const juce::String& name, int count, int depth)
        : folderName(name), matchCount(count), folderDepth(depth)
    {
        // Top-level packs (depth 0) expanded by default; deeper subfolders collapsed by default
        setOpen(folderDepth == 0);
    }

    bool mightContainSubItems() override { return true; }
    // folder names are unique among their siblings: lets the tree keep what's open when it's rebuilt
    juce::String getUniqueName() const override { return folderName; }
    int getItemHeight() const override { return 24; }

    void paintItem(juce::Graphics& g, int width, int height) override
    {
        // Folder icon
        juce::Rectangle<float> fIcon(4.0f, 6.0f, 14.0f, 12.0f);
        g.setColour(Theme::accentYellow.withAlpha(0.85f));
        g.drawRoundedRectangle(fIcon, 2.0f, 1.2f);
        g.fillRect(fIcon.getX() + 2.0f, fIcon.getY() + 1.0f, 5.0f, 2.0f);

        // Folder name + (count)
        g.setColour(Theme::textPrimary);
        g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
        juce::String label = folderName;
        int nameW = juce::GlyphArrangement::getStringWidthInt(juce::Font(juce::FontOptions(12.5f, juce::Font::bold)), label);
        g.drawText(label, 24, 0, std::min(nameW, width - 80), height, juce::Justification::centredLeft, true);

        // Match count
        g.setColour(Theme::accentOrange);
        g.setFont(juce::FontOptions(11.5f));
        g.drawText(" (" + juce::String(matchCount) + ")", 24 + nameW + 2, 0, 70, height, juce::Justification::centredLeft, false);
    }

    void itemOpennessChanged(bool isNowOpen) override
    {
        if (isNowOpen)
            autoExpandIfSingleChildFolder();
    }

    void itemClicked(const juce::MouseEvent&) override
    {
        setOpen(!isOpen());
    }

    void autoExpandIfSingleChildFolder()
    {
        if (getNumSubItems() == 1)
        {
            if (auto* childFolder = dynamic_cast<FolderTreeItem*>(getSubItem(0)))
            {
                childFolder->setOpen(true);
            }
        }
    }

    juce::String folderName;
    int matchCount = 0;
    int folderDepth = 0;
};

class SampleTreeItem : public juce::TreeViewItem
{
public:
    SampleTreeItem(const SampleRecord& r, BrowserComponent& b, MixerEngine& m);

    bool mightContainSubItems() override { return false; }
    juce::String getUniqueName() const override { return sample.filePath; }
    int getItemHeight() const override { return 26; }

    void paintItem(juce::Graphics& g, int width, int height) override;
    void itemClicked(const juce::MouseEvent& e) override;
    void itemDoubleClicked(const juce::MouseEvent&) override;
    juce::var getDragSourceDescription() override;

    const SampleRecord& sample;
    BrowserComponent& browser;
    MixerEngine& mixer;
};

} // namespace castingcouch
