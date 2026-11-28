#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace castingcouch
{

CastingCouchAudioProcessor::CastingCouchAudioProcessor()
    : AudioProcessor(BusesProperties()
                     .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      libraryScanner(sampleDatabase)
{
    auto appDataDir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                          .getChildFile("CastingCouch");
    appDataDir.createDirectory();

    auto dbFile = appDataDir.getChildFile("CastingCouchLibrary.db");
    sampleDatabase.open(dbFile);

    // Default to the user's configured sample library path
    juce::File defaultFolder("C:\\Users\\jason\\OneDrive\\Music\\Samples");
    if (!defaultFolder.isDirectory())
    {
        defaultFolder = juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                            .getChildFile("Samples");
    }
    sampleLibraryFolder = defaultFolder;

    if (sampleLibraryFolder.isDirectory())
    {
        bool hasExisting = (sampleDatabase.getTotalSampleCount() > 0);
        libraryScanner.startScan(sampleLibraryFolder, false, hasExisting);
    }
    else if (sampleDatabase.getTotalSampleCount() > 0)
    {
        libraryScanner.updateStatusFromDatabase();
    }
}

CastingCouchAudioProcessor::~CastingCouchAudioProcessor()
{
    stemSeparator.shutdown();
    libraryScanner.stopScan();
    sampleDatabase.close();
}

const juce::String CastingCouchAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool CastingCouchAudioProcessor::acceptsMidi() const
{
    return true;
}

bool CastingCouchAudioProcessor::producesMidi() const
{
    return false;
}

bool CastingCouchAudioProcessor::isMidiEffect() const
{
    return false;
}

double CastingCouchAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

int CastingCouchAudioProcessor::getNumPrograms()
{
    return 1;
}

int CastingCouchAudioProcessor::getCurrentProgram()
{
    return 0;
}

void CastingCouchAudioProcessor::setCurrentProgram(int index)
{
    juce::ignoreUnused(index);
}

const juce::String CastingCouchAudioProcessor::getProgramName(int index)
{
    juce::ignoreUnused(index);
    return {};
}

void CastingCouchAudioProcessor::changeProgramName(int index, const juce::String& newName)
{
    juce::ignoreUnused(index, newName);
}

void CastingCouchAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    mixerEngine.prepareToPlay(sampleRate, samplesPerBlock);
}

void CastingCouchAudioProcessor::releaseResources()
{
    mixerEngine.releaseResources();
}

bool CastingCouchAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
    return true;
}

void CastingCouchAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                              juce::MidiBuffer& midiMessages)
{
    mixerEngine.processBlock(buffer, midiMessages, getPlayHead());
}

bool CastingCouchAudioProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessorEditor* CastingCouchAudioProcessor::createEditor()
{
    return new CastingCouchAudioProcessorEditor(*this);
}

void CastingCouchAudioProcessor::setSampleLibraryFolder(const juce::File& folder, bool forceReindex)
{
    if (folder.isDirectory())
    {
        sampleLibraryFolder = folder;
        libraryScanner.startScan(sampleLibraryFolder, forceReindex);
    }
}

void CastingCouchAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    juce::XmlElement xml("CastingCouchState");
    xml.setAttribute("libraryFolder", sampleLibraryFolder.getFullPathName());
    xml.setAttribute("targetRoot", mixerEngine.getTargetRootPitchClass());
    xml.setAttribute("targetMode", static_cast<int>(mixerEngine.getTargetScaleMode()));
    xml.setAttribute("masterBpm", mixerEngine.getMasterBpm());
    xml.setAttribute("masterGainDb", static_cast<double>(mixerEngine.getMasterGainDb()));
    xml.setAttribute("hostSync", mixerEngine.isHostSyncEnabled());
    xml.setAttribute("quantizeGrid", static_cast<int>(mixerEngine.getQuantizeGrid()));

    for (int i = 0; i < MixerEngine::kNumSlots; ++i)
    {
        const auto& slot = mixerEngine.getSlot(i);
        if (auto asset = slot.getCurrentAssetUI())
        {
            auto* slotEl = xml.createNewChildElement("Slot");
            slotEl->setAttribute("index", i);
            slotEl->setAttribute("filePath", asset->metadata.filePath);
            slotEl->setAttribute("gainDb", static_cast<double>(slot.getGainDb()));
            slotEl->setAttribute("pan", static_cast<double>(slot.getPan()));
            slotEl->setAttribute("muted", slot.isMuted());
            slotEl->setAttribute("soloed", slot.isSoloed());
            slotEl->setAttribute("warp", slot.isWarpEnabled());
            slotEl->setAttribute("manualSemi", slot.getManualSemitoneOffset());
            slotEl->setAttribute("speedMult", static_cast<double>(slot.getSpeedMultiplier()));
        }
    }

    copyXmlToBinary(xml, destData);
}

void CastingCouchAudioProcessor::resetState()
{
    mixerEngine.clearAllSlots();
    for (int i = 0; i < MixerEngine::kNumSlots; ++i)
    {
        auto& slot = mixerEngine.getSlot(i);
        slot.setGainDb(0.0f);
        slot.setPan(0.0f);
        slot.setMuted(false);
        slot.setSoloed(false);
        slot.setWarpEnabled(true);
        slot.setManualSemitoneOffset(0);
        slot.setSpeedMultiplier(1.0f);
    }

    mixerEngine.setTargetHarmony(2, ScaleMode::Minor); // D minor
    mixerEngine.setMasterBpm(124.0);
    mixerEngine.setMasterGainDb(0.0f);
    mixerEngine.setHostSyncEnabled(true);
    mixerEngine.setQuantizeGrid(MixerEngine::QuantizeGrid::OneBar);
}

void CastingCouchAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState(getXmlFromBinary(data, sizeInBytes));
    if (xmlState == nullptr || !xmlState->hasTagName("CastingCouchState"))
        return;

    // Start from a clean slate so slots absent from the saved state don't linger
    resetState();

    auto savedFolder = xmlState->getStringAttribute("libraryFolder");
    if (savedFolder.isNotEmpty() && juce::File(savedFolder).isDirectory())
        sampleLibraryFolder = juce::File(savedFolder);

    int tRoot = xmlState->getIntAttribute("targetRoot", 2);
    auto tMode = static_cast<ScaleMode>(xmlState->getIntAttribute("targetMode", static_cast<int>(ScaleMode::Minor)));
    mixerEngine.setTargetHarmony(tRoot, tMode);
    mixerEngine.setMasterBpm(xmlState->getDoubleAttribute("masterBpm", 124.0));
    mixerEngine.setMasterGainDb(static_cast<float>(xmlState->getDoubleAttribute("masterGainDb", 0.0)));
    mixerEngine.setHostSyncEnabled(xmlState->getBoolAttribute("hostSync", true));
    int qg = xmlState->getIntAttribute("quantizeGrid", static_cast<int>(MixerEngine::QuantizeGrid::OneBar));
    mixerEngine.setQuantizeGrid(static_cast<MixerEngine::QuantizeGrid>(qg));

    MetadataParser parser;
    for (auto* slotEl : xmlState->getChildWithTagNameIterator("Slot"))
    {
        int idx = slotEl->getIntAttribute("index", -1);
        juce::File f(slotEl->getStringAttribute("filePath"));
        if (idx >= 0 && idx < MixerEngine::kNumSlots && f.existsAsFile())
        {
            SampleRecord rec;
            if (parser.parseFile(f, sampleLibraryFolder, rec))
            {
                mixerEngine.loadSampleIntoSlot(idx, rec);
                auto& slot = mixerEngine.getSlot(idx);
                slot.setGainDb(static_cast<float>(slotEl->getDoubleAttribute("gainDb", 0.0)));
                slot.setPan(static_cast<float>(slotEl->getDoubleAttribute("pan", 0.0)));
                slot.setMuted(slotEl->getBoolAttribute("muted", false));
                slot.setSoloed(slotEl->getBoolAttribute("soloed", false));
                slot.setWarpEnabled(slotEl->getBoolAttribute("warp", true));
                slot.setManualSemitoneOffset(slotEl->getIntAttribute("manualSemi", 0));
                slot.setSpeedMultiplier(static_cast<float>(slotEl->getDoubleAttribute("speedMult", 1.0)));
            }
        }
    }
}

void CastingCouchAudioProcessor::separateStemToNextSlot(
    const SampleRecord& source,
    StemOption option,
    std::function<void(bool ok, const juce::String& error)> onUiDone)
{
    stemSeparator.separateAsync(source, option, [this, onUiDone](bool ok, const SampleRecord& newRec, const juce::String& err)
    {
        if (ok)
        {
            sampleDatabase.upsertBatch({ newRec });

            int targetSlot = MixerEngine::kNumSlots - 1;
            for (int i = 0; i < MixerEngine::kNumSlots; ++i)
            {
                if (mixerEngine.getSlot(i).getCurrentAssetUI() == nullptr)
                {
                    targetSlot = i;
                    break;
                }
            }

            mixerEngine.loadSampleIntoSlot(targetSlot, newRec);
        }

        if (onUiDone)
            onUiDone(ok, err);
    });
}

} // namespace castingcouch

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new castingcouch::CastingCouchAudioProcessor();
}
