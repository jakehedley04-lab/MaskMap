#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace maskmap;

std::atomic<int64_t> MaskMapProcessor::repaintCount { 0 };

namespace
{
    constexpr int stateVersion = 2;
    const juce::Identifier idMode { "mode" }, idManualName { "manualTrackName" }, idStateVersion { "stateVersion" };
    const juce::Identifier idUuid { "sendUuid" };
    const juce::Identifier idSendW { "sendEditorW" }, idSendH { "sendEditorH" }, idMainW { "mainEditorW" }, idMainH { "mainEditorH" };
}

//==============================================================================
MaskMapProcessor::MaskMapProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, "MaskMapState", createParameterLayout()),
      send (SendEngine::Host {
          [this] { return getTrackInfo().nameForMain(); },
          [this] { return getTrackInfo().colour; },
          [this]
          {
              sendChangeMessage();
              juce::WeakReference<MaskMapProcessor> weak (this);
              juce::MessageManager::callAsync ([weak]
              {
                  if (auto* p = weak.get())
                      p->updateHostDisplay (juce::AudioProcessor::ChangeDetails().withNonParameterStateChanged (true));
              });
          } })
{
    fixesOnParam = parameters.getRawParameterValue (fixesOnParamID);

    // Test hook (pluginval in CI): start in Main mode / with demo fixes.
    const auto testMode = juce::SystemStats::getEnvironmentVariable ("MASKMAP_TEST_MODE", {});

    send.prepare (currentRate, currentBlock);
    if (testMode == "main") setMode (Mode::Main, true);
    else send.activate();

    if (juce::SystemStats::getEnvironmentVariable ("MASKMAP_TEST_FIXES", {}) == "1")
    {
        FixSettings fx;
        fx.numBands = 2;
        fx.bands[0].type = (int32_t) FixType::Bell; fx.bands[0].freq = 300; fx.bands[0].gainDb = -3; fx.bands[0].q = 0.9f; fx.bands[0].setKey ("t2c");
        fx.bands[1].type = (int32_t) FixType::LowShelf; fx.bands[1].freq = 70; fx.bands[1].gainDb = -2; fx.bands[1].q = 0.7f; fx.bands[1].setKey ("t0c");
        fx.volumeDb = -1.0f;
        send.restoreFixes (fx);
    }
}

MaskMapProcessor::~MaskMapProcessor()
{
    send.deactivate();
    if (mainOwner != nullptr)
    {
        mainOwner->deactivate();
        mainPtr.store (nullptr);
        while (audioBusy.load()) juce::Thread::yield();
        mainOwner.reset();
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout MaskMapProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    // E7: the only parameter shown to the DAW.
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { fixesOnParamID, 1 }, "Fixes on/off", true));
    return layout;
}

//==============================================================================
void MaskMapProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentRate = sampleRate > 0 ? sampleRate : 48000.0;
    currentBlock = juce::jmax (1, samplesPerBlock);
    setLatencySamples (0); // F2: always zero latency

    // All buffers are allocated here (G4), never during playback.
    send.prepare (currentRate, currentBlock);
    if (mainOwner != nullptr) mainOwner->prepare (currentRate, currentBlock);
}

void MaskMapProcessor::releaseResources() {}

bool MaskMapProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& in  = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return in == out;
}

PlayInfo MaskMapProcessor::readPlayhead (int numSamples) noexcept
{
    PlayInfo info;
    info.timeSec = (double) sampleCounter / currentRate;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            info.playing = pos->getIsPlaying();
            if (auto t = pos->getTimeInSeconds()) info.timeSec = *t;
        }
    sampleCounter += numSamples;
    return info;
}

void MaskMapProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
   #if MASKMAP_DEBUG_READOUT
    const auto t0 = juce::Time::getHighResolutionTicks();
   #endif

    for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    const auto play = readPlayhead (buffer.getNumSamples());
    const int numChannels = getTotalNumInputChannels();

    if (getMode() == Mode::Send)
    {
        const bool fixesOn = fixesOnParam == nullptr || fixesOnParam->load (std::memory_order_relaxed) > 0.5f;
        send.processAudio (buffer, numChannels, play, fixesOn);
    }
    else
    {
        // Main mode only listens: the master-bus audio is never changed.
        audioBusy.store (true);
        if (auto* m = mainPtr.load())
        {
            m->processAudio (buffer, numChannels, play);
            Registry::get().setFixesEnabled (fixesOnParam == nullptr || fixesOnParam->load (std::memory_order_relaxed) > 0.5f);
        }
        audioBusy.store (false);
    }

   #if MASKMAP_DEBUG_READOUT
    const auto dt = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
    const float pct = (float) (dt / (buffer.getNumSamples() / currentRate) * 100.0);
    cpuPercent.store (cpuPercent.load() * 0.98f + pct * 0.02f);
   #endif
}

void MaskMapProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    if (getMode() == Mode::Send) send.noteBypassed();
    AudioProcessor::processBlockBypassed (buffer, midi);
}

//==============================================================================
juce::AudioProcessorEditor* MaskMapProcessor::createEditor() { return new MaskMapEditor (*this); }

//==============================================================================
bool MaskMapProcessor::anotherMainExists() const
{
    return Registry::get().anotherMainAlive (mainToken);
}

bool MaskMapProcessor::setMode (Mode newMode, bool takeOver)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (newMode == Mode::Main)
    {
        if (getMode() == Mode::Main && mainOwner != nullptr)
        {
            if (takeOver) Registry::get().forceMain (mainToken);
            return true;
        }
        if (anotherMainExists() && ! takeOver)
            return false;

        // Build everything Main needs here, on the message thread, BEFORE the
        // audio thread can see it.
        send.deactivate();
        auto engine = std::make_unique<MainEngine> (MainEngine::Host {
            [this]
            {
                juce::WeakReference<MaskMapProcessor> weak (this);
                juce::MessageManager::callAsync ([weak] { if (auto* p = weak.get()) p->handleLostMainRole(); });
            },
            {} }, mainToken);
        engine->prepare (currentRate, currentBlock);
        if (savedMainState.isValid()) engine->setState (savedMainState);
        if (takeOver) Registry::get().forceMain (mainToken);
        engine->activate();

        mainOwner = std::move (engine);
        mainPtr.store (mainOwner.get());
        mode.store (Mode::Main, std::memory_order_release);
    }
    else
    {
        if (getMode() == Mode::Send && mainOwner == nullptr)
            return true;

        mode.store (Mode::Send, std::memory_order_release);
        if (mainOwner != nullptr)
        {
            savedMainState = mainOwner->getState();   // keep references + markers for switching back
            mainOwner->deactivate();
            mainPtr.store (nullptr);
            while (audioBusy.load()) juce::Thread::yield();   // the audio thread is done with it
            mainOwner.reset();
        }
        send.activate();
    }

    sendChangeMessage();
    return true;
}

void MaskMapProcessor::handleLostMainRole()
{
    if (getMode() != Mode::Main) return;
    if (! anotherMainExists()) return;     // false alarm
    lostMainRole.store (true);
    setMode (Mode::Send);
}

//==============================================================================
void MaskMapProcessor::updateTrackProperties (const TrackProperties& properties)
{
    {
        const juce::ScopedLock sl (trackInfoLock);
        trackInfo.hostName = properties.name.value_or (juce::String());
        trackInfo.colour   = properties.colour;
    }
    sendChangeMessage();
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
        if (trackInfo.manualName == name.trim()) return;
        trackInfo.manualName = name.trim();
    }
    sendChangeMessage();
}

//==============================================================================
juce::Point<int> MaskMapProcessor::getEditorSize (Mode m) const
{
    return m == Mode::Main ? juce::Point<int> { mainEditorW.load(), mainEditorH.load() }
                           : juce::Point<int> { sendEditorW.load(), sendEditorH.load() };
}

void MaskMapProcessor::setEditorSize (Mode m, juce::Point<int> size)
{
    if (m == Mode::Main) { mainEditorW = size.x; mainEditorH = size.y; }
    else                 { sendEditorW = size.x; sendEditorH = size.y; }
}

//==============================================================================
void MaskMapProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();

    state.setProperty (idStateVersion, stateVersion, nullptr);
    state.setProperty (idMode, modeToString (getMode()), nullptr);
    state.setProperty (idManualName, getTrackInfo().manualName, nullptr);
    state.setProperty (idUuid, send.getUuid(), nullptr);
    state.setProperty (idSendW, sendEditorW.load(), nullptr);
    state.setProperty (idSendH, sendEditorH.load(), nullptr);
    state.setProperty (idMainW, mainEditorW.load(), nullptr);
    state.setProperty (idMainH, mainEditorH.load(), nullptr);

    // Fixes live in each Send's own state, so the session sounds the same
    // even without the Main loaded.
    state.appendChild (send.getFixes().toValueTree(), nullptr);

    // Main: only the results needed to restore it (curves, markers, settings).
    const auto mainState = mainOwner != nullptr ? mainOwner->getState() : savedMainState;
    if (mainState.isValid()) state.appendChild (mainState.createCopy(), nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void MaskMapProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (parameters.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    const auto restoredMode = modeFromString (state.getProperty (idMode, "send").toString());
    const auto manualName   = state.getProperty (idManualName, "").toString();
    const auto uuid         = state.getProperty (idUuid, "").toString();
    const auto fixes        = FixSettings::fromValueTree (state.getChildWithName ("Fixes"));
    const auto mainState    = state.getChildWithName ("Main").createCopy();

    sendEditorW = juce::jlimit (200, 4000, (int) state.getProperty (idSendW, sendEditorW.load()));
    sendEditorH = juce::jlimit (150, 4000, (int) state.getProperty (idSendH, sendEditorH.load()));
    mainEditorW = juce::jlimit (400, 4000, (int) state.getProperty (idMainW, mainEditorW.load()));
    mainEditorH = juce::jlimit (300, 4000, (int) state.getProperty (idMainH, mainEditorH.load()));

    auto paramState = state.createCopy();
    paramState.removeChild (paramState.getChildWithName ("Fixes"), nullptr);
    paramState.removeChild (paramState.getChildWithName ("Main"), nullptr);
    parameters.replaceState (paramState);

    {
        const juce::ScopedLock sl (trackInfoLock);
        trackInfo.manualName = manualName;
    }

    auto apply = [this, restoredMode, uuid, fixes, mainState]
    {
        if (uuid.isNotEmpty())
        {
            const bool wasActive = send.isActive();
            if (wasActive) send.deactivate();
            send.setUuid (uuid);
            if (wasActive) send.activate();
        }
        send.restoreFixes (fixes);
        savedMainState = mainState;
        if (restoredMode == Mode::Main)
        {
            if (getMode() == Mode::Main && mainOwner != nullptr) mainOwner->setState (mainState);
            else if (! setMode (Mode::Main, false)) lostMainRole.store (true);   // another Main already exists: stay a Send
        }
        else
        {
            setMode (Mode::Send);
        }
        sendChangeMessage();
    };

    if (juce::MessageManager::getInstance()->isThisTheMessageThread()) apply();
    else
    {
        juce::WeakReference<MaskMapProcessor> weak (this);
        juce::MessageManager::callAsync ([weak, apply] { if (weak.get() != nullptr) apply(); });
    }
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MaskMapProcessor();
}
