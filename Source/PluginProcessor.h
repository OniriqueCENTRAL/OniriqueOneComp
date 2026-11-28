#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Params.h"
#include "Presets.h"
#include "dsp/Chain.h"
#if SOLO_LICENCE
 #include "License/LicenseGuard.h"
#endif

#define SOLO_NAME "ONIRIQUE ONECOMP"
#define SOLO_SLUG "onirique-onecomp"

//==============================================================================
//  ONECOMP : le processeur. Entrée principale mono ou stéréo, entrée SIDECHAIN stéréo (facultative), MIDI en entrée
//  (déclenchement des modules en source MIDI). La latence déclarée : suréchantillonnage + LOOKAHEAD MAX x étages en
//  série ; quand elle change (OVERSAMPLING, LOOKAHEAD MAX, nombre de modules), elle est annoncée au DAW depuis le fil des
//  messages ; OVERSAMPLING et LOOKAHEAD MAX refont la chaîne (audio suspendu le temps du changement).
//==============================================================================
class OneCompProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    OneCompProcessor();
    ~OneCompProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return apvts.getParameter (params::bypass); }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return SOLO_NAME; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- pour l'interface
    juce::RangedAudioParameter& param (const juce::String& id) const { return *apvts.getParameter (id); }
    float value (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }
    void setValue (const juce::String& id, float plain);
    /** choisir un style depuis l'interface : le module prend les réglages d'origine du style */
    void applyStyle (int slot, int style);
    /** la chaîne : ajouter, retirer, dupliquer, déplacer (les réglages changent d'emplacement), copier / coller */
    int moduleCount() const { return juce::jlimit (1, params::kSlots, (int) value (params::count)); }
    void addModule (int style);
    void removeModule (int slot);
    void duplicateModule (int slot);
    void moveModule (int from, int to);
    void copyModule (int slot);
    void pasteModule (int slot);
    bool canPasteModule() const { return clipboard.isValid(); }
    juce::String moduleName (int slot) const;
    void setModuleName (int slot, const juce::String& name);
    onecomp::Module& module (int slot) { return chain.module (slot); }
    double getSampleRateNow() const { return rate; }
    int oversamplingFactor() const { return chain.getFactor(); }

    juce::UndoManager undo { 30000, 60 };
    juce::AudioProcessorValueTreeState apvts;
    onirique::PresetBank presets { apvts, "OneComp", onecomppresets::stockPresets(), onecomppresets::tagNames(), params::notStored() };
#if SOLO_LICENCE
    onirique::license::Guard license { SOLO_SLUG };
#endif

    // mètres globaux (dBFS crête) : entrée, sortie
    std::atomic<float> meterIn { -120.0f }, meterOut { -120.0f };

private:
    void process (juce::AudioBuffer<float>&, juce::MidiBuffer&, bool bypassed);
    void timerCallback() override;
    void configure();
    onecomp::ModuleSettings readModule (int slot) const;
    juce::ValueTree slotValues (int slot) const;
    void writeSlot (int slot, const juce::ValueTree& values);
    static juce::StringArray slotKeys();

    onecomp::Chain chain;
    double rate = 0.0;
    int osOrder = -1, laIdx = -1, latencyNow = -1;
    std::atomic<bool> ready { false };
    std::vector<float> midiGate;
    int heldNotes = 0;
    juce::ValueTree clipboard;
    std::atomic<int> wantedLatency { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OneCompProcessor)
};
