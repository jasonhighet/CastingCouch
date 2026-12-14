#include "BrowserComponent.h"
#include "../Export/BounceExporter.h"
#include <random>
#include <algorithm>
#include <unordered_set>

namespace castingcouch
{

enum BrowserColumns
{
    ColName = 1,
    ColGenre,
    ColType,
    ColBpm,
    ColKey,
    ColShift,
    ColDuration,
    ColActions
};

BrowserComponent::BrowserComponent(SampleDatabase& db, MixerEngine& mixer)
    : database(db),
      mixerEngine(mixer)
{
    searchBox.setTextToShowWhenEmpty("Search samples, instruments, folders (FTS5)...", Theme::textMuted);
    searchBox.onTextChange = [this]()
    {
        if (searchBox.getText().trim().isEmpty())
        {
            stopTimer();
            currentQuery.searchText.clear();
            runQuery();
        }
        else
        {
            startTimer(150); // 150ms debounce
        }
    };
    searchBox.onReturnKey = [this]()
    {
        stopTimer();
        currentQuery.searchText = searchBox.getText();
        runQuery();
    };
    searchBox.onEscapeKey = [this]()
    {
        stopTimer();
        searchBox.setText("", juce::dontSendNotification);
        currentQuery.searchText.clear();
        runQuery();
    };
    addAndMakeVisible(searchBox);

    genreBox.addItem("All Genres", 1);
    genreBox.setSelectedId(1, juce::dontSendNotification);
    genreBox.onChange = [this]()
    {
        auto txt = genreBox.getText();
        currentQuery.genreFilter = (txt == "All Genres") ? "All" : txt;
        runQuery();
    };
    addAndMakeVisible(genreBox);

    typeBox.addItem("All Types", 1);
    typeBox.addItem("Loops Only", 2);
    typeBox.addItem("One-Shots Only", 3);
    typeBox.setSelectedId(2, juce::dontSendNotification); // Default: Loops Only
    typeBox.onChange = [this]()
    {
        currentQuery.sampleTypeFilter = typeBox.getSelectedId() - 1;
        runQuery();
    };
    addAndMakeVisible(typeBox);

    keyFilterToggle.setToggleState(true, juce::dontSendNotification);
    keyFilterToggle.onClick = [this]()
    {
        currentQuery.filterByKey = keyFilterToggle.getToggleState();
        scopeBox.setEnabled(currentQuery.filterByKey);
        toleranceBox.setEnabled(currentQuery.filterByKey && currentQuery.keyScope != KeyScope::AtonalOnly);
        runQuery();
    };
    addAndMakeVisible(keyFilterToggle);

    toleranceBox.addItem("0 st (Exact)", 1);
    toleranceBox.addItem("+/- 1 st", 2);
    toleranceBox.addItem("+/- 2 st", 3);
    toleranceBox.addItem("+/- 4 st", 4);
    toleranceBox.addItem("+/- 5 st", 5);
    toleranceBox.addItem("+/- 6 st (All)", 6);
    toleranceBox.setSelectedId(3, juce::dontSendNotification); // Default +/- 2 st
    toleranceBox.onChange = [this]()
    {
        static const int kTols[] = { 0, 1, 2, 3, 4, 6 };
        int id = toleranceBox.getSelectedId();
        if (id < 1 || id > 6)
            return;
        int idx = juce::jlimit(0, 5, id - 1);
        currentQuery.maxSemitoneDistance = kTols[idx];
        runQuery();
    };
    addAndMakeVisible(toleranceBox);

    scopeBox.addItem("D min", 1);
    scopeBox.addItem("D min + D", 2);
    scopeBox.addItem("D min + D + D maj", 3);
    scopeBox.addItem("Atonal only (drums/breaks)", 4);
    scopeBox.setSelectedId(1, juce::dontSendNotification);
    scopeBox.onChange = [this]()
    {
        int id = scopeBox.getSelectedId();
        if (id == 1) currentQuery.keyScope = KeyScope::SameModeOnly;
        else if (id == 2) currentQuery.keyScope = KeyScope::SameModeAndUnflagged;
        else if (id == 3) currentQuery.keyScope = KeyScope::MajorAndMinor;
        else if (id == 4) currentQuery.keyScope = KeyScope::AtonalOnly;
        else return;
        toleranceBox.setEnabled(currentQuery.filterByKey && currentQuery.keyScope != KeyScope::AtonalOnly);
        runQuery();
    };
    addAndMakeVisible(scopeBox);

    bpmFilterToggle.setToggleState(true, juce::dontSendNotification);
    bpmFilterToggle.onClick = [this]()
    {
        currentQuery.filterByBpm = bpmFilterToggle.getToggleState();
        bpmToleranceBox.setEnabled(currentQuery.filterByBpm);
        runQuery();
    };
    addAndMakeVisible(bpmFilterToggle);

    bpmToleranceBox.addItem("+/- 10%", 1);
    bpmToleranceBox.addItem("+/- 20%", 2);
    bpmToleranceBox.addItem("+/- 30%", 3);
    bpmToleranceBox.addItem("+/- 40%", 4);
    bpmToleranceBox.addItem("+/- 50%", 5);
    bpmToleranceBox.setSelectedId(3, juce::dontSendNotification); // Default: +/- 30%
    bpmToleranceBox.onChange = [this]()
    {
        static const double kBpmTols[] = { 10.0, 20.0, 30.0, 40.0, 50.0 };
        int idx = juce::jlimit(0, 4, bpmToleranceBox.getSelectedId() - 1);
        currentQuery.bpmTolerancePercent = kBpmTols[idx];
        runQuery();
    };
    addAndMakeVisible(bpmToleranceBox);

    currentQuery.targetBpm = mixerEngine.getMasterBpm();
    currentQuery.filterByBpm = true;
    currentQuery.bpmTolerancePercent = 30.0;

    updateScopeLabels();

    listModeBtn.onClick = [this]() { setResultsViewMode(false); };
    addAndMakeVisible(listModeBtn);

    treeModeBtn.onClick = [this]() { setResultsViewMode(true); };
    addAndMakeVisible(treeModeBtn);
    updateViewModeButtons();

    autoFillButton.setColour(juce::TextButton::buttonColourId, Theme::accentOrange.withAlpha(0.85f));
    autoFillButton.setColour(juce::TextButton::textColourOffId, Theme::bgDarkest);
    autoFillButton.onClick = [this]() { autoFillEmptySlots(); };
    addAndMakeVisible(autoFillButton);

    stopPreviewButton.onClick = [this]()
    {
        mixerEngine.clearSlot(-1);
        table.repaint();
        treeView.repaint();
    };
    addAndMakeVisible(stopPreviewButton);

    countLabel.setColour(juce::Label::textColourId, Theme::textSecondary);
    countLabel.setFont(juce::FontOptions(12.5f));
    countLabel.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(countLabel);

    // Configure Virtualized TableListBox
    table.setModel(this);
    table.setRowHeight(26);
    table.setOutlineThickness(1);
    auto& header = table.getHeader();
    header.addColumn("SAMPLE FILE",   ColName,     310, 150, 700, juce::TableHeaderComponent::defaultFlags);
    header.addColumn("GENRE / PACK",  ColGenre,    135, 80,  280, juce::TableHeaderComponent::defaultFlags);
    header.addColumn("TYPE",          ColType,     68,  55,  90,  juce::TableHeaderComponent::defaultFlags);
    header.addColumn("SRC BPM",       ColBpm,      78,  60,  100, juce::TableHeaderComponent::defaultFlags);
    header.addColumn("SRC KEY",       ColKey,      82,  65,  110, juce::TableHeaderComponent::defaultFlags);
    header.addColumn("SHIFT",         ColShift,    76,  65,  100, juce::TableHeaderComponent::defaultFlags);
    header.addColumn("LEN",           ColDuration, 62,  50,  85,  juce::TableHeaderComponent::defaultFlags);
    header.addColumn("SLOT (1-16)", ColActions, 84, 74, 110, juce::TableHeaderComponent::notResizableOrSortable);
    header.setStretchToFitActive(true);
    table.setVisible(!isTreeMode);
    addAndMakeVisible(table);

    // Configure TreeView
    treeView.setDefaultOpenness(false);
    treeView.setOpenCloseButtonsVisible(true);
    treeView.setRootItemVisible(false);
    treeView.setIndentSize(18);
    treeView.setVisible(isTreeMode);
    addAndMakeVisible(treeView);

    // Up/Down (etc.) moves to the next sample AND previews it
    table.onKeyboardSelectionMoved = [this]()
    {
        const int row = table.getSelectedRow();
        if (row >= 0 && row < static_cast<int>(results.size()))
            previewSample(results[static_cast<size_t>(row)]);
    };
    treeView.onKeyboardSelectionMoved = [this]()
    {
        if (auto* sampleItem = dynamic_cast<SampleTreeItem*>(treeView.getSelectedItem(0)))
            previewSample(sampleItem->sample);
    };
}

void BrowserComponent::previewSample(const SampleRecord& rec)
{
    auto curAsset = mixerEngine.getPreviewVoice().getCurrentAssetUI();
    if (curAsset == nullptr || curAsset->metadata.filePath != rec.filePath)
        mixerEngine.loadSampleIntoSlot(-1, rec);
    table.repaint();
    treeView.repaint();
}

BrowserComponent::~BrowserComponent()
{
    stopTimer();
    table.setModel(nullptr);
    treeView.setRootItem(nullptr);
    rootTreeItem.reset();
}

void BrowserComponent::timerCallback()
{
    stopTimer();
    currentQuery.searchText = searchBox.getText();
    runQuery();
}

void BrowserComponent::updateViewModeButtons()
{
    listModeBtn.setColour(juce::TextButton::buttonColourId, !isTreeMode ? Theme::accentCyan.withAlpha(0.35f) : Theme::bgSlot);
    listModeBtn.setColour(juce::TextButton::textColourOffId, !isTreeMode ? Theme::accentCyan : Theme::textSecondary);
    treeModeBtn.setColour(juce::TextButton::buttonColourId, isTreeMode ? Theme::accentCyan.withAlpha(0.35f) : Theme::bgSlot);
    treeModeBtn.setColour(juce::TextButton::textColourOffId, isTreeMode ? Theme::accentCyan : Theme::textSecondary);
}

void BrowserComponent::setResultsViewMode(bool treeMode)
{
    if (isTreeMode == treeMode)
        return;

    isTreeMode = treeMode;
    updateViewModeButtons();

    table.setVisible(!isTreeMode);
    treeView.setVisible(isTreeMode);

    if (isTreeMode)
        rebuildTree();
    else
    {
        table.updateContent();
        table.repaint();
    }
}

void BrowserComponent::paint(juce::Graphics& g)
{
    g.fillAll(Theme::bgPanel);
    g.setColour(Theme::borderSubtle);
    g.drawRect(getLocalBounds(), 1);
}

void BrowserComponent::resized()
{
    auto area = getLocalBounds().reduced(8);

    auto topRow = area.removeFromTop(28);
    searchBox.setBounds(topRow.removeFromLeft(240));
    topRow.removeFromLeft(6);
    genreBox.setBounds(topRow.removeFromLeft(125));
    topRow.removeFromLeft(6);
    typeBox.setBounds(topRow.removeFromLeft(95));
    topRow.removeFromLeft(6);
    keyFilterToggle.setBounds(topRow.removeFromLeft(74));
    topRow.removeFromLeft(4);
    toleranceBox.setBounds(topRow.removeFromLeft(92));
    topRow.removeFromLeft(4);
    scopeBox.setBounds(topRow.removeFromLeft(175));
    topRow.removeFromLeft(8);
    bpmFilterToggle.setBounds(topRow.removeFromLeft(78));
    topRow.removeFromLeft(4);
    bpmToleranceBox.setBounds(topRow.removeFromLeft(76));

    auto stopBounds = topRow.removeFromRight(88);
    stopPreviewButton.setBounds(stopBounds);
    topRow.removeFromRight(6);
    auto fillBounds = topRow.removeFromRight(145);
    autoFillButton.setBounds(fillBounds);
    topRow.removeFromRight(8);

    auto treeBtnBounds = topRow.removeFromRight(46);
    treeModeBtn.setBounds(treeBtnBounds);
    topRow.removeFromRight(2);
    auto listBtnBounds = topRow.removeFromRight(46);
    listModeBtn.setBounds(listBtnBounds);
    topRow.removeFromRight(8);

    countLabel.setBounds(topRow);

    area.removeFromTop(6);
    table.setBounds(area);
    treeView.setBounds(area);
}

void BrowserComponent::refreshGenreList()
{
    auto selected = genreBox.getText();
    genreBox.clear(juce::dontSendNotification);
    genreBox.addItem("All Genres", 1);

    auto genres = database.getGenreFolders();
    int id = 2;
    int restoreId = 1;
    for (const auto& g : genres)
    {
        if (g.equalsIgnoreCase("All"))
            continue;
        genreBox.addItem(g, id);
        if (g == selected)
            restoreId = id;
        ++id;
    }
    genreBox.setSelectedId(restoreId, juce::dontSendNotification);
}

void BrowserComponent::runQuery()
{
    results = database.querySamples(currentQuery);
    queriedBpm = currentQuery.targetBpm;
    table.updateContent();
    table.repaint();

    if (isTreeMode)
        rebuildTree();

    int totalDb = database.getTotalSampleCount();
    countLabel.setText(juce::String(results.size()) + " / " + juce::String(totalDb) + " matches",
                       juce::dontSendNotification);
}

void BrowserComponent::rebuildTree()
{
    // Keep where the user was (open folders, scroll position, selected loop) across the rebuild: the results
    // are re-queried whenever a filter or the host's tempo or key changes.
    std::unique_ptr<juce::XmlElement> previousState;
    juce::String previousSelection;
    if (rootTreeItem != nullptr)
    {
        previousState = treeView.getOpennessState(true);
        if (auto* selected = dynamic_cast<SampleTreeItem*>(treeView.getSelectedItem(0)))
            previousSelection = selected->sample.filePath;
    }

    treeView.setRootItem(nullptr);
    rootTreeItem.reset();

    if (results.empty())
        return;

    juce::File libRoot = libraryRootResolver ? libraryRootResolver() : juce::File();
    juce::String libRootPath = libRoot.isDirectory() ? libRoot.getFullPathName() : juce::String();
    if (libRootPath.isNotEmpty() && !libRootPath.endsWithChar('\\') && !libRootPath.endsWithChar('/'))
        libRootPath += "\\";

    FolderTreeNode rootNode;
    rootNode.depth = -1;

    for (const auto& rec : results)
    {
        juce::StringArray segments;

        if (libRootPath.isNotEmpty() && rec.filePath.startsWithIgnoreCase(libRootPath))
        {
            auto rel = rec.filePath.substring(libRootPath.length());
            int lastSep = std::max(rel.lastIndexOfChar('\\'), rel.lastIndexOfChar('/'));
            if (lastSep > 0)
            {
                auto dirPart = rel.substring(0, lastSep).replaceCharacter('\\', '/');
                segments.addTokens(dirPart, "/", "");
            }
        }
        else
        {
            if (rec.genreFolder.isNotEmpty() && rec.parentFolder.isNotEmpty() && rec.genreFolder != rec.parentFolder)
            {
                segments.add(rec.genreFolder);
                segments.add(rec.parentFolder);
            }
            else if (rec.genreFolder.isNotEmpty())
            {
                segments.add(rec.genreFolder);
            }
            else if (rec.parentFolder.isNotEmpty())
            {
                segments.add(rec.parentFolder);
            }
        }

        FolderTreeNode* cur = &rootNode;
        for (const auto& seg : segments)
        {
            FolderTreeNode* next = nullptr;
            for (auto& child : cur->children)
            {
                if (child->name == seg)
                {
                    next = child.get();
                    break;
                }
            }
            if (next == nullptr)
            {
                auto newNode = std::make_unique<FolderTreeNode>();
                newNode->name = seg;
                newNode->depth = cur->depth + 1;
                next = newNode.get();
                cur->children.push_back(std::move(newNode));
            }
            cur = next;
        }

        cur->samples.push_back(&rec);
    }

    std::function<int(FolderTreeNode&)> calcCountsAndSort = [&](FolderTreeNode& node) -> int
    {
        int count = static_cast<int>(node.samples.size());
        for (auto& child : node.children)
            count += calcCountsAndSort(*child);
        node.totalCount = count;

        std::sort(node.children.begin(), node.children.end(), [](const auto& a, const auto& b) {
            return a->name.compareNatural(b->name) < 0;
        });

        return count;
    };
    calcCountsAndSort(rootNode);

    rootTreeItem = std::make_unique<RootTreeItem>();

    std::function<void(const FolderTreeNode&, juce::TreeViewItem*)> populateTree =
        [&](const FolderTreeNode& node, juce::TreeViewItem* parentItem)
    {
        for (const auto& child : node.children)
        {
            auto* folderItem = new FolderTreeItem(child->name, child->totalCount, child->depth);
            populateTree(*child, folderItem);
            parentItem->addSubItem(folderItem);
        }

        for (const auto* s : node.samples)
        {
            parentItem->addSubItem(new SampleTreeItem(*s, *this, mixerEngine));
        }
    };

    populateTree(rootNode, rootTreeItem.get());

    std::function<void(juce::TreeViewItem*)> autoExpandSingles = [&](juce::TreeViewItem* item)
    {
        if (item->isOpen() && item->getNumSubItems() == 1)
        {
            if (auto* childFolder = dynamic_cast<FolderTreeItem*>(item->getSubItem(0)))
            {
                childFolder->setOpen(true);
                autoExpandSingles(childFolder);
            }
        }
    };
    for (int i = 0; i < rootTreeItem->getNumSubItems(); ++i)
        autoExpandSingles(rootTreeItem->getSubItem(i));

    treeView.setRootItem(rootTreeItem.get());
    treeView.setRootItemVisible(false);

    if (previousState != nullptr)
    {
        treeView.restoreOpennessState(*previousState, false);

        if (previousSelection.isNotEmpty())
        {
            std::function<SampleTreeItem*(juce::TreeViewItem*)> findSample = [&](juce::TreeViewItem* item) -> SampleTreeItem*
            {
                if (auto* sampleItem = dynamic_cast<SampleTreeItem*>(item))
                    return sampleItem->sample.filePath == previousSelection ? sampleItem : nullptr;
                for (int i = 0; i < item->getNumSubItems(); ++i)
                    if (auto* found = findSample(item->getSubItem(i)))
                        return found;
                return nullptr;
            };
            if (auto* found = findSample(rootTreeItem.get()))
                found->setSelected(true, true, juce::dontSendNotification);
        }
    }
}

void BrowserComponent::setTargetHarmony(int rootPitchClass, ScaleMode mode)
{
    if (rootPitchClass < 0)
    {
        currentQuery.targetRootPitchClass = -1;
        currentQuery.filterByKey = false;
        keyFilterToggle.setToggleState(false, juce::dontSendNotification);
        keyFilterToggle.setEnabled(false);
        toleranceBox.setEnabled(false);
        scopeBox.setEnabled(false);
    }
    else
    {
        currentQuery.targetRootPitchClass = ((rootPitchClass % 12) + 12) % 12;
        keyFilterToggle.setEnabled(true);
        keyFilterToggle.setToggleState(true, juce::dontSendNotification);
        currentQuery.filterByKey = true;
        scopeBox.setEnabled(true);
        toleranceBox.setEnabled(currentQuery.keyScope != KeyScope::AtonalOnly);
    }

    currentQuery.targetMode = mode;
    updateScopeLabels();
    runQuery();
}

void BrowserComponent::updateScopeLabels()
{
    int currentId = scopeBox.getSelectedId();
    if (currentId < 1 || currentId > 4)
    {
        if (currentQuery.keyScope == KeyScope::SameModeAndUnflagged)
            currentId = 2;
        else if (currentQuery.keyScope == KeyScope::MajorAndMinor)
            currentId = 3;
        else if (currentQuery.keyScope == KeyScope::AtonalOnly)
            currentId = 4;
        else
            currentId = 1;
    }

    scopeBox.clear(juce::dontSendNotification);

    if (currentQuery.targetRootPitchClass < 0)
    {
        scopeBox.addItem("Any Key (All)", 1);
        scopeBox.addItem("Any Key (All)", 2);
        scopeBox.addItem("Any Key (All)", 3);
        scopeBox.addItem("Atonal only (drums/breaks)", 4);
    }
    else
    {
        const auto root = PitchUtils::pitchClassToString(currentQuery.targetRootPitchClass);
        const bool minor = (currentQuery.targetMode != ScaleMode::Major);
        const juce::String same = root + (minor ? " min" : " maj");
        const juce::String other = root + (minor ? " maj" : " min");
        scopeBox.addItem(same, 1);
        scopeBox.addItem(same + " + " + root, 2);
        scopeBox.addItem(same + " + " + root + " + " + other, 3);
        scopeBox.addItem("Atonal only (drums/breaks)", 4);
    }

    scopeBox.setSelectedId(currentId, juce::dontSendNotification);
}

void BrowserComponent::setTargetBpm(double bpm)
{
    currentQuery.targetBpm = bpm;

    // A host's tempo wobbles (a drifting track, beat-matching): only search again when it has really moved, as
    // the tempo window is several percent wide anyway.
    if (currentQuery.filterByBpm && std::abs(bpm - queriedBpm) >= 0.5)
        runQuery();
}

int BrowserComponent::getNumRows()
{
    return static_cast<int>(results.size());
}

void BrowserComponent::paintRowBackground(juce::Graphics& g, int rowNumber, int width, int height, bool rowIsSelected)
{
    juce::ignoreUnused(width, height);
    if (rowNumber >= 0 && rowNumber < static_cast<int>(results.size()))
    {
        auto curPreview = mixerEngine.getPreviewVoice().getCurrentAssetUI();
        if (curPreview != nullptr && curPreview->metadata.filePath == results[static_cast<size_t>(rowNumber)].filePath)
        {
            g.fillAll(Theme::accentGreen.withAlpha(0.22f));
            return;
        }
    }

    if (rowIsSelected)
        g.fillAll(Theme::accentCyan.withAlpha(0.20f));
    else if (rowNumber % 2 == 1)
        g.fillAll(Theme::bgDarkest.withAlpha(0.35f));
    else
        g.fillAll(Theme::bgPanel);
}

void BrowserComponent::paintCell(juce::Graphics& g, int rowNumber, int columnId, int width, int height, bool rowIsSelected)
{
    juce::ignoreUnused(rowIsSelected);
    if (rowNumber < 0 || rowNumber >= static_cast<int>(results.size()))
        return;

    const auto& rec = results[static_cast<size_t>(rowNumber)];
    g.setFont(juce::FontOptions(13.0f));

    switch (columnId)
    {
        case ColName:
        {
            g.setColour(Theme::textPrimary);
            g.drawText(rec.fileName, 8, 0, width - 12, height, juce::Justification::centredLeft, true);
            break;
        }
        case ColGenre:
        {
            g.setColour(Theme::textSecondary);
            juce::String label = rec.genreFolder;
            if (rec.parentFolder.isNotEmpty() && rec.parentFolder != rec.genreFolder)
                label += " / " + rec.parentFolder;
            g.drawText(label, 6, 0, width - 10, height, juce::Justification::centredLeft, true);
            break;
        }
        case ColType:
        {
            auto badge = juce::Rectangle<float>(4.0f, 4.0f, static_cast<float>(width - 8), static_cast<float>(height - 8));
            bool isLoop = (rec.sampleType == SampleType::Loop);
            g.setColour(isLoop ? Theme::accentCyan.withAlpha(0.22f) : Theme::accentOrange.withAlpha(0.22f));
            g.fillRoundedRectangle(badge, 3.0f);
            g.setColour(isLoop ? Theme::accentCyan : Theme::accentOrange);
            g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
            g.drawText(isLoop ? "LOOP" : "1-SHOT", badge.toNearestInt(), juce::Justification::centred, false);
            break;
        }
        case ColBpm:
        {
            if (rec.bpm.has_value())
            {
                g.setColour(Theme::textPrimary);
                juce::String bpmStr = BpmUtils::toDisplayString(*rec.bpm);
                if (rec.source == MetadataSource::Asd)
                    bpmStr += " *";
                else if (rec.source == MetadataSource::Inferred)
                    bpmStr += " ~";
                g.drawText(bpmStr, 6, 0, width - 10, height, juce::Justification::centred, false);
            }
            else
            {
                g.setColour(Theme::textMuted);
                g.drawText("--", 6, 0, width - 10, height, juce::Justification::centred, false);
            }
            break;
        }
        case ColKey:
        {
            if (rec.rootPitchClass.has_value())
            {
                g.setColour(Theme::textPrimary);
                g.drawText(PitchUtils::formatKey(rec.rootPitchClass, rec.mode),
                           6, 0, width - 10, height, juce::Justification::centred, false);
            }
            else
            {
                g.setColour(Theme::textMuted);
                g.drawText("None", 6, 0, width - 10, height, juce::Justification::centred, false);
            }
            break;
        }
        case ColShift:
        {
            auto badge = juce::Rectangle<float>(6.0f, 4.0f, static_cast<float>(width - 12), static_cast<float>(height - 8));
            bool hasKey = rec.rootPitchClass.has_value();
            g.setColour(Theme::getShiftBadgeColour(rec.calculatedSemitoneShift, hasKey));
            g.fillRoundedRectangle(badge, 3.5f);

            g.setColour(hasKey ? Theme::bgDarkest : Theme::textSecondary);
            g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            juce::String shiftStr = "0 st";
            if (hasKey && rec.calculatedSemitoneShift != 0)
                shiftStr = (rec.calculatedSemitoneShift > 0 ? "+" : "") + juce::String(rec.calculatedSemitoneShift) + " st";
            g.drawText(shiftStr, badge.toNearestInt(), juce::Justification::centred, false);
            break;
        }
        case ColDuration:
        {
            g.setColour(Theme::textSecondary);
            g.drawText(juce::String(rec.durationSec, 1) + "s",
                       4, 0, width - 8, height, juce::Justification::centredRight, false);
            break;
        }
        case ColActions:
        {
            auto r = juce::Rectangle<float>(4.0f, 3.0f, static_cast<float>(width - 8), static_cast<float>(height - 6));
            g.setColour(Theme::bgSlot);
            g.fillRoundedRectangle(r, 3.0f);
            g.setColour(Theme::borderSubtle);
            g.drawRoundedRectangle(r, 3.0f, 1.0f);
            g.setColour(Theme::accentCyan);
            g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
            g.drawText("Slot", r.withTrimmedRight(14.0f).toNearestInt(), juce::Justification::centred, false);

            float arrowX = r.getRight() - 15.0f;
            float arrowY = r.getCentreY();
            juce::Path chevron;
            chevron.addTriangle(arrowX - 3.5f, arrowY - 1.5f,
                                arrowX + 3.5f, arrowY - 1.5f,
                                arrowX,        arrowY + 2.5f);
            g.fillPath(chevron);
            break;
        }
        default:
            break;
    }
}

void BrowserComponent::loadSampleToSlot(int slotIdx, const SampleRecord& rec)
{
    if (onLoadSampleToSlot)
        onLoadSampleToSlot(slotIdx, rec);
    else
        mixerEngine.loadSampleIntoSlot(slotIdx, rec);

    if (onSlotsChanged)
        onSlotsChanged();

    table.repaint();
    treeView.repaint();
}

void BrowserComponent::loadSampleToNextSlot(const SampleRecord& rec)
{
    int targetSlot = mixerEngine.getNextAvailableSlotIndex();
    loadSampleToSlot(targetSlot, rec);
}

void BrowserComponent::cellClicked(int rowNumber, int columnId, const juce::MouseEvent& e)
{
    if (rowNumber < 0 || rowNumber >= static_cast<int>(results.size()))
        return;

    const auto& rec = results[static_cast<size_t>(rowNumber)];

    if (e.mods.isPopupMenu())
    {
        juce::PopupMenu menu;
        menu.addSectionHeader(rec.fileName);
        menu.addItem(100, "Load to Next Slot");
        juce::PopupMenu slotSubMenu;
        for (int s = 0; s < MixerEngine::kNumSlots; ++s)
        {
            auto asset = mixerEngine.getSlot(s).getCurrentAssetUI();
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

        if (rec.bpm.has_value())
        {
            menu.addSeparator();
            menu.addItem(104, "Set Master BPM to " + BpmUtils::toDisplayString(*rec.bpm));
        }
        menu.addSeparator();
        menu.addItem(101, "Open in File Explorer");
        menu.addItem(102, "Show in Tree View");
        menu.addSeparator();
        menu.addItem(103, "Delete Sample...");

        juce::Component::SafePointer<BrowserComponent> safeThis(this);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&table),
            [safeThis, rec](int result)
            {
                if (safeThis == nullptr)
                    return;

                if (result == 100)
                {
                    safeThis->loadSampleToNextSlot(rec);
                }
                else if (result >= 1 && result <= MixerEngine::kNumSlots)
                {
                    safeThis->loadSampleToSlot(result - 1, rec);
                }
                else if (result >= 200 && result < 200 + StemOptions::kCount && safeThis->onSeparateStem)
                {
                    auto opt = StemOptions::all()[static_cast<size_t>(result - 200)];
                    safeThis->onSeparateStem(rec, opt);
                }
                else if (result == 101)
                {
                    juce::File(rec.filePath).revealToUser();
                }
                else if (result == 102)
                {
                    safeThis->revealSampleInTree(rec.filePath);
                }
                else if (result == 104 && rec.bpm.has_value() && safeThis->onSetMasterBpm)
                {
                    safeThis->onSetMasterBpm(BpmUtils::normalise(*rec.bpm));
                }
                else if (result == 103 && safeThis->onDeleteSample)
                {
                    safeThis->onDeleteSample(rec);
                }
            });
        return;
    }

    if (columnId == ColActions)
    {
        juce::PopupMenu menu;
        menu.addSectionHeader("Load into Slot");
        for (int s = 0; s < MixerEngine::kNumSlots; ++s)
        {
            auto asset = mixerEngine.getSlot(s).getCurrentAssetUI();
            juce::String txt = "Slot " + juce::String(s + 1) + ": ";
            txt += (asset != nullptr) ? asset->metadata.fileName : "<Empty>";
            menu.addItem(s + 1, txt);
        }

        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&table),
            [this, rec](int result)
            {
                if (result >= 1 && result <= MixerEngine::kNumSlots)
                    loadSampleToSlot(result - 1, rec);
            });
        return;
    }

    // Single-click anywhere else on the row previews the sample warped & harmonized; if already playing, stop!
    auto curAsset = mixerEngine.getPreviewVoice().getCurrentAssetUI();
    if (curAsset != nullptr && curAsset->metadata.filePath == rec.filePath)
    {
        mixerEngine.clearSlot(-1);
    }
    else
    {
        mixerEngine.loadSampleIntoSlot(-1, rec);
    }
    table.repaint();
    treeView.repaint();
}

void BrowserComponent::cellDoubleClicked(int rowNumber, int columnId, const juce::MouseEvent& e)
{
    juce::ignoreUnused(columnId, e);
    if (rowNumber < 0 || rowNumber >= static_cast<int>(results.size()))
        return;

    const auto& rec = results[static_cast<size_t>(rowNumber)];
    mixerEngine.clearSlot(-1);
    loadSampleToNextSlot(rec);
}

juce::var BrowserComponent::getDragSourceDescription(const juce::SparseSet<int>& currentlySelectedRows)
{
    if (currentlySelectedRows.isEmpty())
        return {};

    int row = currentlySelectedRows[0];
    if (row < 0 || row >= static_cast<int>(results.size()))
        return {};

    const auto rec = results[static_cast<size_t>(row)];
    dragSampleOut(rec);
    return rec.filePath;
}

void BrowserComponent::dragSampleOut(const SampleRecord& rec)
{
    juce::File fileToDrag(rec.filePath);
    if (!fileToDrag.existsAsFile())
        return;

    if (mixerEngine.isDragOutRendered())
    {
        juce::MouseCursor::showWaitCursor();
        auto rendered = BounceExporter::renderSampleRecordToWav(mixerEngine, rec);
        juce::MouseCursor::hideWaitCursor();
        if (!rendered.existsAsFile())
            return;
        fileToDrag = rendered;
    }

    juce::DragAndDropContainer::performExternalDragDropOfFiles({ fileToDrag.getFullPathName() }, false, this);
}

void BrowserComponent::autoFillEmptySlots()
{
    if (results.empty())
        return;

    // Collect loop candidates from current filtered results
    std::vector<const SampleRecord*> candidates;
    for (const auto& r : results)
    {
        if (r.sampleType == SampleType::Loop)
            candidates.push_back(&r);
    }
    if (candidates.empty())
    {
        for (const auto& r : results)
            candidates.push_back(&r);
    }

    std::random_device rd;
    std::mt19937 rng(rd());
    std::shuffle(candidates.begin(), candidates.end(), rng);

    size_t candIdx = 0;
    bool anyEmpty = false;
    for (int s = 0; s < MixerEngine::kNumSlots; ++s)
    {
        if (mixerEngine.getSlot(s).isEmpty() && candIdx < candidates.size())
        {
            mixerEngine.loadSampleIntoSlot(s, *candidates[candIdx++]);
            anyEmpty = true;
        }
    }

    // If all 8 slots were already occupied, refresh the first 4 slots with a new stack
    if (!anyEmpty)
    {
        for (int s = 0; s < std::min<int>(4, static_cast<int>(candidates.size())); ++s)
            mixerEngine.loadSampleIntoSlot(s, *candidates[static_cast<size_t>(s)]);
    }

    if (onSlotsChanged)
        onSlotsChanged();
    table.repaint();
    treeView.repaint();
}

void BrowserComponent::revealSampleInTree(const juce::String& filePath)
{
    if (filePath.isEmpty())
        return;

    if (!isTreeMode)
        setResultsViewMode(true);
    else if (rootTreeItem == nullptr)
        rebuildTree();

    std::function<SampleTreeItem*(juce::TreeViewItem*)> findAndExpand =
        [&](juce::TreeViewItem* item) -> SampleTreeItem*
    {
        if (item == nullptr)
            return nullptr;

        if (auto* sampleItem = dynamic_cast<SampleTreeItem*>(item))
        {
            if (sampleItem->sample.filePath == filePath)
                return sampleItem;
            return nullptr;
        }

        int n = item->getNumSubItems();
        for (int i = 0; i < n; ++i)
        {
            auto* sub = item->getSubItem(i);
            if (auto* found = findAndExpand(sub))
            {
                item->setOpen(true);
                return found;
            }
        }
        return nullptr;
    };

    auto* found = (rootTreeItem != nullptr) ? findAndExpand(rootTreeItem.get()) : nullptr;

    // If not found in current tree, clear restricting filters and focus on the sample's pack/genre
    if (found == nullptr)
    {
        auto targetOpt = database.getSampleByFilePath(filePath);
        if (!targetOpt.has_value())
            return;

        const auto& targetRec = *targetOpt;

        // Clear search and harmonizing/tempo filters
        searchBox.setText("", juce::dontSendNotification);
        currentQuery.searchText.clear();

        keyFilterToggle.setToggleState(false, juce::dontSendNotification);
        currentQuery.filterByKey = false;
        toleranceBox.setEnabled(false);
        scopeBox.setEnabled(false);

        bpmFilterToggle.setToggleState(false, juce::dontSendNotification);
        currentQuery.filterByBpm = false;
        bpmToleranceBox.setEnabled(false);

        typeBox.setSelectedId(1, juce::dontSendNotification);
        currentQuery.sampleTypeFilter = 0;

        // Select the sample's genre in the dropdown
        if (targetRec.genreFolder.isNotEmpty())
        {
            int matchId = 1; // 1 = All Genres
            for (int i = 0; i < genreBox.getNumItems(); ++i)
            {
                if (genreBox.getItemText(i).equalsIgnoreCase(targetRec.genreFolder))
                {
                    matchId = genreBox.getItemId(i);
                    break;
                }
            }
            genreBox.setSelectedId(matchId, juce::dontSendNotification);
            currentQuery.genreFilter = targetRec.genreFolder;
        }
        else
        {
            genreBox.setSelectedId(1, juce::dontSendNotification);
            currentQuery.genreFilter = "All";
        }

        runQuery(); // will query the genre and rebuildTree

        // Ensure target sample and its parent pack / folder are definitely present in results
        bool inResults = false;
        for (const auto& r : results)
        {
            if (r.filePath == filePath)
            {
                inResults = true;
                break;
            }
        }

        if (!inResults)
        {
            juce::File targetFile(filePath);
            juce::File parentDir = targetFile.getParentDirectory();
            juce::File packDir = parentDir.getParentDirectory();
            juce::File libRoot = libraryRootResolver ? libraryRootResolver() : juce::File();

            std::vector<SampleRecord> extra;
            if (libRoot.isDirectory() && packDir.isAChildOf(libRoot) && packDir != libRoot)
                extra = database.getSamplesInDirectory(packDir.getFullPathName());

            if (extra.empty())
                extra = database.getSamplesInDirectory(parentDir.getFullPathName());

            std::unordered_set<std::string> seen;
            for (const auto& r : results)
                seen.insert(r.filePath.toStdString());

            for (auto& s : extra)
            {
                if (seen.insert(s.filePath.toStdString()).second)
                    results.push_back(std::move(s));
            }

            if (seen.insert(targetRec.filePath.toStdString()).second)
                results.push_back(targetRec);

            rebuildTree();

            int totalDb = database.getTotalSampleCount();
            countLabel.setText(juce::String(results.size()) + " / " + juce::String(totalDb) + " matches",
                               juce::dontSendNotification);
        }

        if (rootTreeItem != nullptr)
            found = findAndExpand(rootTreeItem.get());
    }

    if (found != nullptr)
    {
        found->setSelected(true, true);
        treeView.scrollToKeepItemVisible(found);
        treeView.repaint();
    }
}

} // namespace castingcouch
