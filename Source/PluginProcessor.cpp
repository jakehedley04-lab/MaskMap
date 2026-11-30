#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    constexpr int stateVersion = 1;
    const juce::Identifier idMode         { "mode" };
    const juce::Identifier idManualName   { "manualTrackName" };
    const juce::Identifier idStateVersion { "stateVersion" };
    const juce::Identifier idSendW { "sendEditorW" }, idSendH { "sendEditorH" };
    const juce::Identifier idMainW { "mainEditorW" }, idMainH { "mainEditorH" };
}

//==============================================================================
MaskMapProcessor::MaskMapProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, "MaskMapState", createParameterLayout())
{
}

MaskMapProcessor::~MaskMapProcessor() = default;

juce::AudioProcessorValueTreeState::ParameterLayout MaskMapProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // E7: the only parameter shown to the DAW. Individual fix EQ settings are
    // deliberately NOT automatable, to keep the DAW's automation list clean.
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { fixesOnParamID, 1 }, "Fixes on/off", true));

    return layout;
}

//==============================================================================
void MaskMapProcessor::prepareToPlay (double, int)
{
    // All buffers will be allocated here in later milestones (G4).
    // MaskMap always reports zero latency (F2).
    setLatencySamples (0);
}

void MaskMapProcessor::releaseResources() {}

bool MaskMapProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& in  = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();

    // Mono or stereo, same in and out.
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    return in == out;
}

void MaskMapProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    // Silence any output channels that have no matching input (normally none).
    for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    // Milestone 1: pure pass-through in BOTH modes. The samples are never
    // touched, so output is bit-identical to input.
    //  - Main mode will never change the audio (it only listens).
    //  - Send mode will only change audio once fixes are applied (milestone 8).
}

//==============================================================================
juce::AudioProcessorEditor* MaskMapProcessor::createEditor()
{
    return new MaskMapEditor (*this);
}

//==============================================================================
void MaskMapProcessor::setMode (maskmap::Mode newMode)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (mode.load() == newMode)
        return;

    // Later milestones: build Main-only buffers here (on the message thread)
    // BEFORE flipping the flag, and tear them down AFTER, so the audio thread
    // never allocates or waits.
    mode.store (newMode, std::memory_order_release);

    sendChangeMessage(); // tell any open window to update
}

//==============================================================================
void MaskMapProcessor::updateTrackProperties (const TrackProperties& properties)
{
    {
        const juce::ScopedLock sl (trackInfoLock);
        trackInfo.hostName = properties.name.value_or (juce::String());
        trackInfo.colour   = properties.colour;
    }

    sendChangeMessage(); // async: the window updates on the message thread
}

MaskMapProcessor::TrackInfo MaskMapProcessor::getTrackInfo() const
{
    const juce::ScopedLock sl (trackInfoLock);
    return trackInfo;
}

void MaskMapProcessor::setManualTrackName (const juce::String& name)
{
    {
        const juce::ScopedLock sl (trackInfoLock);
        if (trackInfo.manualName == name.trim())
            return;
        trackInfo.manualName = name.trim();
    }
    sendChangeMessage();
}

//==============================================================================
juce::Point<int> MaskMapProcessor::getEditorSize (maskmap::Mode m) const
{
    return m == maskmap::Mode::Main ? juce::Point<int> { mainEditorW.load(), mainEditorH.load() }
                                    : juce::Point<int> { sendEditorW.load(), sendEditorH.load() };
}

void MaskMapProcessor::setEditorSize (maskmap::Mode m, juce::Point<int> size)
{
    if (m == maskmap::Mode::Main) { mainEditorW = size.x; mainEditorH = size.y; }
    else                          { sendEditorW = size.x; sendEditorH = size.y; }
}

//==============================================================================
void MaskMapProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();

    state.setProperty (idStateVersion, stateVersion, nullptr);
    state.setProperty (idMode, maskmap::modeToString (getMode()), nullptr);
    state.setProperty (idManualName, getTrackInfo().manualName, nullptr);
    state.setProperty (idSendW, sendEditorW.load(), nullptr);
    state.setProperty (idSendH, sendEditorH.load(), nullptr);
    state.setProperty (idMainW, mainEditorW.load(), nullptr);
    state.setProperty (idMainH, mainEditorH.load(), nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void MaskMapProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (parameters.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);

    const auto restoredMode = maskmap::modeFromString (state.getProperty (idMode, "send").toString());
    const auto manualName   = state.getProperty (idManualName, "").toString();

    sendEditorW = juce::jlimit (200, 4000, (int) state.getProperty (idSendW, sendEditorW.load()));
    sendEditorH = juce::jlimit (150, 4000, (int) state.getProperty (idSendH, sendEditorH.load()));
    mainEditorW = juce::jlimit (400, 4000, (int) state.getProperty (idMainW, mainEditorW.load()));
    mainEditorH = juce::jlimit (300, 4000, (int) state.getProperty (idMainH, mainEditorH.load()));

    parameters.replaceState (state);

    {
        const juce::ScopedLock sl (trackInfoLock);
        trackInfo.manualName = manualName;
    }

    // Some DAWs restore state from a background thread. The mode flag is
    // atomic, so storing it is safe from any thread; the window is told via an
    // async change message.
    mode.store (restoredMode, std::memory_order_release);
    sendChangeMessage();
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MaskMapProcessor();
}
