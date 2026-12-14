#pragma once

#include "../Database/SampleDatabase.h"
#include "../Audio/MixerEngine.h"
#include "../Audio/StemSeparator.h"
#include "Theme.h"
#include "BrowserTreeItems.h"
#include <functional>
#include <memory>

namespace castingcouch
{

// Returns true for keys that move the selection within a list/tree
inline bool isSelectionNavigationKey(const juce::KeyPress& key)
{
    return key == juce::KeyPress::upKey || key == juce::KeyPress::downKey
        || key == juce::KeyPress::pageUpKey || key == juce::KeyPress::pageDownKey
        || key == juce::KeyPress::homeKey || key == juce::KeyPress::endKey;
}

// TreeView that notifies when the selection is moved with the keyboard (to auto-preview)
class PreviewTreeView : public juce::TreeView
{
public:
    std::function<void()> onKeyboardSelectionMoved;

    bool keyPressed(const juce::KeyPress& key) override
    {
        const bool handled = juce::TreeView::keyPressed(key);
        if (handled && isSelectionNavigationKey(key) && onKeyboardSelectionMoved)
            onKeyboardSelectionMoved();
        return handled;
    }
};

// TableListBox that notifies when the selection is moved with the keyboard (to auto-preview)
class PreviewTableListBox : public juce::TableListBox
{
public:
    std::function<void()> onKeyboardSelectionMoved;

    bool keyPressed(const juce::KeyPress& key) override
    {
        const bool handled = juce::TableListBox::keyPressed(key);
        if (handled && isSelectionNavigationKey(key) && onKeyboardSelectionMoved)
            onKeyboardSelectionMoved();
        return handled;
    }
};

class BrowserComponent : public juce::Component,
                         public juce::TableListBoxModel,
                         private juce::Timer
{
public:
    BrowserComponent(SampleDatabase& db, MixerEngine& mixer);
    ~BrowserComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    void refreshGenreList();
    void runQuery();

    void setTargetHarmony(int rootPitchClass, ScaleMode mode);
    void setTargetBpm(double bpm);
    void setResultsViewMode(bool treeMode);
    bool isTreeResultsMode() const { return isTreeMode; }
    void rebuildTree();
    void revealSampleInTree(const juce::String& filePath);
    void setLibraryRootResolver(std::function<juce::File()> resolver) { libraryRootResolver = std::move(resolver); }

    void loadSampleToSlot(int slotIdx, const SampleRecord& rec);
    void loadSampleToNextSlot(const SampleRecord& rec);

    // Drags a sample out of the app: the original file, or a rendered copy if the drag mode says so
    void dragSampleOut(const SampleRecord& rec);
    void previewSample(const SampleRecord& rec);

    int getResultCount() const { return static_cast<int>(results.size()); }

    std::function<void(int slotIdx, const SampleRecord& rec)> onLoadSampleToSlot;
    std::function<void()> onSlotsChanged;
    std::function<void(const SampleRecord& rec, StemOption option)> onSeparateStem;
    std::function<void(const SampleRecord& rec)> onDeleteSample;
    std::function<void(double bpm)> onSetMasterBpm; // listed (folded) BPM of a sample

    void timerCallback() override;

    // TableListBoxModel overrides
    int getNumRows() override;
    void paintRowBackground(juce::Graphics& g, int rowNumber, int width, int height, bool rowIsSelected) override;
    void paintCell(juce::Graphics& g, int rowNumber, int columnId, int width, int height, bool rowIsSelected) override;
    void cellClicked(int rowNumber, int columnId, const juce::MouseEvent& e) override;
    void cellDoubleClicked(int rowNumber, int columnId, const juce::MouseEvent& e) override;
    juce::var getDragSourceDescription(const juce::SparseSet<int>& currentlySelectedRows) override;

private:
    void autoFillEmptySlots();
    void updateScopeLabels();
    void updateViewModeButtons();

    SampleDatabase& database;
    MixerEngine& mixerEngine;
    std::function<juce::File()> libraryRootResolver;

    HarmonicQuery currentQuery;
    std::vector<SampleRecord> results;
    bool isTreeMode = true;
    double queriedBpm = 0.0; // the target BPM the results were last queried with

    juce::TextEditor searchBox;
    juce::ComboBox genreBox;
    juce::ComboBox typeBox;
    juce::ToggleButton keyFilterToggle { "Key Lock" };
    juce::ComboBox toleranceBox;
    juce::ComboBox scopeBox;
    juce::ToggleButton bpmFilterToggle { "BPM Lock" };
    juce::ComboBox bpmToleranceBox;
    juce::TextButton listModeBtn { "List" };
    juce::TextButton treeModeBtn { "Tree" };
    juce::TextButton autoFillButton { "Auto-Stack Empty Slots" };
    juce::TextButton stopPreviewButton { "Stop Preview" };
    juce::Label countLabel;

    PreviewTableListBox table;
    PreviewTreeView treeView;
    std::unique_ptr<juce::TreeViewItem> rootTreeItem;
};

} // namespace castingcouch
