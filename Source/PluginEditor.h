#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "ui/Controls.h"
#include "ui/CompControls.h"
#include "ui/OniriqueBar.h"
#include "ui/OneCompViews.h"
#if SOLO_LICENCE
 #include "License/LicenseOverlay.h"
#endif

class ModulePanel;
class SidechainPanel;
class CharacterPop;

//==============================================================================
//  L'interface de ONECOMP, disposée comme un Pro-C 3 dans la DA ONIRIQUE :
//  - en haut, la barre des presets (A/B/C, copier/coller), puis annuler / rétablir et la CHAÎNE en onglets ;
//  - le grand ÉCRAN du module choisi (niveaux, réduction, courbe KNEE, vu-mètres), avec ses commandes posées dedans :
//    THRESHOLD, RATIO, le STYLE au centre (et CHARACTER dessous), ATTACK, RELEASE, GAIN et MIX à droite, INPUT et
//    BRANCH à gauche ; dessous, en arcs, KNEE, RANGE, LOOKAHEAD, HOLD ; au centre, SIDE CHAIN ;
//  - SIDE CHAIN ouvre sous l'écran la source, le niveau, la stéréo et l'EQ de détection sur le spectre de la clé ;
//  - en bas, Oversampling, Lookahead max, IN et OUT de la chaîne.
//==============================================================================
class OneCompEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit OneCompEditor (OneCompProcessor&);
    ~OneCompEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    static constexpr int baseWidth = 1280, baseHeight = 880;

private:
    void timerCallback() override;
    void select (int slot);
    void rebuildPanel();
    void setSidechain (bool on);
    void showCharacter (bool on);
    void showPicker (bool on);
    void layoutAll();
    void raiseOverlays();
    void paintTitle (juce::Graphics&, juce::Rectangle<float>);
    void renderBackground();
    float scale() const { return (float) getWidth() / (float) baseWidth; }
    int heightFor (int width) const;
    void applySizeLimits();
    juce::Rectangle<float> displayArea() const;
    juce::Rectangle<float> controlsArea() const;

    OneCompProcessor& processor;
    ui::FontScope fonts;
    ui::MenuLook menuLook;
    ui::KnobLook knobLook;
    juce::TooltipWindow tips { this, 700 };
    onirique::nuit::Bar bar;
    ui::TextButton undoBtn { "UNDO", ui::TextButton::Kind::undo }, redoBtn { "REDO", ui::TextButton::Kind::redo };
    ui::ChainStrip chain;
    ui::Display display;
    ui::SidechainEqView scView;
    ui::StylePicker picker;
    std::unique_ptr<ModulePanel> panel;
    std::unique_ptr<SidechainPanel> scPanel;
    std::unique_ptr<CharacterPop> charPop;
    struct Scrim : juce::Component
    {
        std::function<void()> onClick;
        void mouseDown (const juce::MouseEvent&) override { if (onClick) onClick(); }
    } scrim;   // derrière une fenêtre posée (style, CHARACTER) : un clic à côté la referme
    ui::FooterChoice oversampling, lookaheadMax;
    ui::ValueBox gIn, gOut;
#if SOLO_LICENCE
    std::unique_ptr<onirique::license::Overlay> licenseOverlay;
#endif
    juce::Image background;
    int slot = 0, lastCount = 1, themeSeen = 0;
    bool sidechain = false, sizeReady = false;

    friend class ModulePanel;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OneCompEditor)
};
