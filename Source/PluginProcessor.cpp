#include "PluginProcessor.h"
#include "PluginEditor.h"

OneCompProcessor::OneCompProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                       .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, &undo, "ONECOMP", params::layout())
{
    apvts.state.setProperty ("preset", "INIT", nullptr);
    startTimerHz (20);
}

OneCompProcessor::~OneCompProcessor() { stopTimer(); }

bool OneCompProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    if (in != out || ! (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo())) return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! (sc.isDisabled() || sc == juce::AudioChannelSet::mono() || sc == juce::AudioChannelSet::stereo())) return false;
    }
    return true;
}

void OneCompProcessor::configure()
{
    osOrder = juce::roundToInt (value (params::oversampling));
    laIdx = juce::roundToInt (value (params::lookaheadMax));
    chain.prepare (rate, osOrder, params::laMaxMs (laIdx), std::max (1, getMainBusNumOutputChannels()));
    onecomp::Chain::Routing r; r.count = moduleCount();
    latencyNow = chain.latencyFor (r);
    setLatencySamples (latencyNow);
}

void OneCompProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
#if SOLO_LICENCE
    license.refresh();
#endif
    rate = sampleRate;
    midiGate.assign ((size_t) std::max (1, samplesPerBlock) * 2 + 8192, 0.0f);
    heldNotes = 0;
    configure();
    ready.store (true);
}

// sur le fil des messages : la chaîne refaite si OVERSAMPLING ou LOOKAHEAD MAX changent ; la latence annoncée si le
// nombre d'étages a changé
void OneCompProcessor::timerCallback()
{
    if (! ready.load()) return;
    if (juce::roundToInt (value (params::oversampling)) != osOrder || juce::roundToInt (value (params::lookaheadMax)) != laIdx)
    {
        suspendProcessing (true);
        configure();
        suspendProcessing (false);
        return;
    }
    onecomp::Chain::Routing r; r.count = moduleCount();
    for (int s = 0; s < params::kSlots; ++s) r.parallel[(size_t) s] = value (params::id (s, "parallel")) > 0.5f;
    const int lat = chain.latencyFor (r);
    if (lat != latencyNow) { latencyNow = lat; setLatencySamples (lat); }
}

onecomp::ModuleSettings OneCompProcessor::readModule (int s) const
{
    onecomp::ModuleSettings m;
    auto v = [this, s] (const char* k) { return apvts.getRawParameterValue (params::id (s, k))->load(); };
    m.on = v ("on") > 0.5f;
    m.style = juce::jlimit (0, (int) onecomp::styles().size() - 1, juce::roundToInt (v ("style")));
    m.thr = v ("thr"); m.ratio = v ("ratio"); m.knee = v ("knee"); m.range = v ("range");
    m.attackMs = v ("attack"); m.releaseMs = v ("release"); m.holdMs = v ("hold"); m.lookaheadMs = v ("lookahead");
    m.autoRelease = v ("autoRel") > 0.5f; m.autoThreshold = v ("autoThr") > 0.5f; m.autoGain = v ("autoGain") > 0.5f;
    m.inDb = v ("in"); m.outDb = v ("out"); m.mix = v ("mix") / 100.0f;
    m.charMode = juce::roundToInt (v ("char")); m.drive = v ("drive") / 100.0f; m.harmonics = v ("harm") / 100.0f; m.charPost = v ("charPost") > 0.5f;
    m.scSource = juce::roundToInt (v ("scSrc")); m.scLevelDb = v ("scLevel"); m.audition = v ("audition") > 0.5f;
    m.link = v ("stLink") / 100.0f; m.stereoMode = juce::roundToInt (v ("stMode")); m.styleDetector = v ("styleDet") > 0.5f;
    m.syncBeats = params::syncBeats (juce::roundToInt (v ("sync"))); m.syncOffset = v ("syncOff") / 100.0f; m.syncLength = v ("syncLen") / 100.0f;
    for (int b = 0; b < onecomp::DetectorEq::kBands; ++b)
    {
        auto bv = [this, s, b] (const char* k) { return apvts.getRawParameterValue (params::band (s, b, k))->load(); };
        auto& d = m.bands[(size_t) b];
        d.on = bv ("on") > 0.5f; d.type = juce::roundToInt (bv ("type")); d.hz = bv ("freq"); d.gainDb = bv ("gain"); d.q = bv ("q");
        d.slope = params::slopeDb (juce::roundToInt (bv ("slope"))); d.place = juce::roundToInt (bv ("place")); d.solo = bv ("solo") > 0.5f;
    }
    return m;
}

void OneCompProcessor::process (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi, bool bypassed)
{
    juce::ScopedNoDenormals noDenormals;
    auto main = getBusBuffer (buffer, true, 0);
    const int n = main.getNumSamples(), ch = std::min (2, main.getNumChannels());
    for (int c = 0; c < ch; ++c)
    {
        auto* s = main.getWritePointer (c);
        for (int i = 0; i < n; ++i) if (! std::isfinite (s[i])) s[i] = 0.0f;
    }
    float pin = 0.0f; for (int c = 0; c < ch; ++c) pin = std::max (pin, main.getMagnitude (c, 0, n));

    // la chaîne
    onecomp::Chain::Routing r;
    r.count = moduleCount();
    for (int s = 0; s < params::kSlots; ++s)
    {
        r.parallel[(size_t) s] = value (params::id (s, "parallel")) > 0.5f;
        r.branchDb[(size_t) s] = value (params::id (s, "branch"));
        if (s < r.count) chain.module (s).setSettings (readModule (s));
    }
    const int solo = juce::roundToInt (value (params::solo)) - 1;
    r.solo = solo >= 0 && solo < r.count ? solo : -1;
    r.inDb = value (params::inGain); r.outDb = value (params::outGain);
    r.bypass = bypassed || value (params::bypass) > 0.5f;

    // MIDI : une note tenue (n'importe laquelle) = le détecteur voit 0 dBFS
    {
        int pos = 0;
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            const int at = juce::jlimit (0, std::min (n, (int) midiGate.size()), meta.samplePosition);
            std::fill (midiGate.begin() + pos, midiGate.begin() + at, heldNotes > 0 ? 1.0f : 0.0f);
            pos = at;
            if (m.isNoteOn()) ++heldNotes;
            else if (m.isNoteOff()) heldNotes = std::max (0, heldNotes - 1);
            else if (m.isAllNotesOff() || m.isAllSoundOff()) heldNotes = 0;
        }
        std::fill (midiGate.begin() + pos, midiGate.begin() + std::min (n, (int) midiGate.size()), heldNotes > 0 ? 1.0f : 0.0f);
    }
    // le tempo (synchronisation des modules en source TEMPO)
    onecomp::TempoInfo tempo;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            tempo.playing = pos->getIsPlaying();
            const double bpm = pos->getBpm().orFallback (120.0);
            tempo.ppq = pos->getPpqPosition().orFallback (0.0);
            tempo.ppqPerSample = bpm / 60.0 / std::max (1.0, rate);
        }
    // la clé externe (des pointeurs vers le tampon de l'hôte : aucune allocation)
    float* scPtr[2] { nullptr, nullptr };
    int scCh = 0;
    if (getBusCount (true) > 1 && getBus (true, 1)->isEnabled())
    {
        scCh = std::min (2, getBus (true, 1)->getNumberOfChannels());
        for (int c = 0; c < scCh; ++c) scPtr[c] = buffer.getWritePointer (getChannelIndexInProcessBlockBuffer (true, 1, c));
        if (scCh == 1) scPtr[1] = scPtr[0];
    }
    juce::AudioBuffer<float> sideRef (scPtr, 2, scCh > 0 ? n : 0);
    juce::AudioBuffer<float> io (main.getArrayOfWritePointers(), ch, n);
    chain.process (io, scCh > 0 ? &sideRef : nullptr, midiGate.data(), tempo, r);
#if SOLO_LICENCE
    license.process (io, getSampleRate(), isNonRealtime());
#endif
    float pout = 0.0f; for (int c = 0; c < ch; ++c) pout = std::max (pout, io.getMagnitude (c, 0, n));
    meterIn.store (pin > 0 ? juce::Decibels::gainToDecibels (pin) : -120.0f, std::memory_order_relaxed);
    meterOut.store (pout > 0 ? juce::Decibels::gainToDecibels (pout) : -120.0f, std::memory_order_relaxed);
}

void OneCompProcessor::processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer& m) { process (b, m, false); }
void OneCompProcessor::processBlockBypassed (juce::AudioBuffer<float>& b, juce::MidiBuffer& m) { process (b, m, true); }

//==============================================================================
void OneCompProcessor::setValue (const juce::String& id, float plain)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (plain));
        p->endChangeGesture();
    }
}

void OneCompProcessor::applyStyle (int s, int style)
{
    const auto& d = onecomp::styles()[(size_t) juce::jlimit (0, (int) onecomp::styles().size() - 1, style)];
    setValue (params::id (s, "style"), (float) style);
    setValue (params::id (s, "thr"), d.thr);
    setValue (params::id (s, "ratio"), d.ratio);
    setValue (params::id (s, "knee"), d.knee);
    setValue (params::id (s, "attack"), d.attackMs);
    setValue (params::id (s, "release"), d.releaseMs);
    setValue (params::id (s, "autoRel"), d.autoRelease ? 1.0f : 0.0f);
    setValue (params::id (s, "range"), d.range);
}

juce::StringArray OneCompProcessor::slotKeys()
{
    // tous les réglages d'un emplacement (sans le préfixe « mN_ »)
    static const juce::StringArray keys = []
    {
        juce::StringArray k { "on", "style", "thr", "ratio", "knee", "range", "attack", "release", "autoRel", "hold", "lookahead", "autoThr",
                              "autoGain", "in", "out", "mix", "char", "drive", "harm", "charPost", "link", "scSrc", "scLevel", "audition",
                              "stLink", "stMode", "styleDet", "sync", "syncOff", "syncLen", "parallel", "branch" };
        for (int b = 0; b < onecomp::DetectorEq::kBands; ++b)
            for (auto* f : { "on", "type", "freq", "gain", "q", "slope", "place", "solo" })
                k.add ("b" + juce::String (b + 1) + "_" + f);
        return k;
    }();
    return keys;
}

juce::ValueTree OneCompProcessor::slotValues (int s) const
{
    juce::ValueTree v ("MODULE");
    for (auto& k : slotKeys()) v.setProperty (juce::Identifier (k), value ("m" + juce::String (s + 1) + "_" + k), nullptr);
    v.setProperty ("name", moduleName (s), nullptr);
    return v;
}

void OneCompProcessor::writeSlot (int s, const juce::ValueTree& v)
{
    for (auto& k : slotKeys())
        if (v.hasProperty (juce::Identifier (k))) setValue ("m" + juce::String (s + 1) + "_" + k, (float) v[juce::Identifier (k)]);
    setModuleName (s, v.getProperty ("name").toString());
}

void OneCompProcessor::addModule (int style)
{
    const int n = moduleCount();
    if (n >= params::kSlots) return;
    // l'emplacement libre repart de zéro (réglages par défaut), puis prend le style choisi
    for (auto& k : slotKeys())
        if (auto* p = apvts.getParameter ("m" + juce::String (n + 1) + "_" + k)) { p->beginChangeGesture(); p->setValueNotifyingHost (p->getDefaultValue()); p->endChangeGesture(); }
    setModuleName (n, {});
    applyStyle (n, style);
    setValue (params::count, (float) (n + 1));
}

void OneCompProcessor::removeModule (int slot)
{
    const int n = moduleCount();
    if (n <= 1 || slot < 0 || slot >= n) return;
    for (int s = slot; s < n - 1; ++s) writeSlot (s, slotValues (s + 1));
    setValue (params::count, (float) (n - 1));
}

void OneCompProcessor::duplicateModule (int slot)
{
    const int n = moduleCount();
    if (n >= params::kSlots || slot < 0 || slot >= n) return;
    const auto v = slotValues (slot);
    for (int s = n; s > slot + 1; --s) writeSlot (s, slotValues (s - 1));
    writeSlot (slot + 1, v);
    setValue (params::id (slot + 1, "parallel"), 0.0f);
    setValue (params::count, (float) (n + 1));
}

void OneCompProcessor::moveModule (int from, int to)
{
    const int n = moduleCount();
    if (from == to || from < 0 || to < 0 || from >= n || to >= n) return;
    const auto v = slotValues (from);
    if (from < to) for (int s = from; s < to; ++s) writeSlot (s, slotValues (s + 1));
    else for (int s = from; s > to; --s) writeSlot (s, slotValues (s - 1));
    writeSlot (to, v);
}

void OneCompProcessor::copyModule (int slot) { clipboard = slotValues (slot); }
void OneCompProcessor::pasteModule (int slot)
{
    if (! clipboard.isValid()) return;
    auto v = clipboard.createCopy();
    v.setProperty ("parallel", value (params::id (slot, "parallel")), nullptr);   // la place dans la chaîne ne change pas
    writeSlot (slot, v);
}

juce::String OneCompProcessor::moduleName (int s) const { return apvts.state.getProperty ("name" + juce::String (s + 1)).toString(); }
void OneCompProcessor::setModuleName (int s, const juce::String& name) { apvts.state.setProperty ("name" + juce::String (s + 1), name.trim().substring (0, 24), nullptr); }

void OneCompProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    presets.writeState (state);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void OneCompProcessor::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto state = juce::ValueTree::fromXml (*xml);
    presets.readState (state);
    apvts.replaceState (state);
    undo.clearUndoHistory();
}

juce::AudioProcessorEditor* OneCompProcessor::createEditor() { return new OneCompEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new OneCompProcessor(); }
