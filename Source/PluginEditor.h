#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "ui/Controls.h"
#include "ui/OniriqueBar.h"
#include "ui/OneCompViews.h"
#if SOLO_LICENCE
 #include "License/LicenseOverlay.h"
#endif

namespace ui
{
/** Un choix (paramètre à liste) affiché comme une gélule avec sa valeur ; un clic ouvre le menu des choix. */
class ChoiceButton : public juce::Component, public juce::SettableTooltipClient
{
public:
    ChoiceButton (juce::RangedAudioParameter& prm, const juce::String& caption)
        : p (prm), label (caption), attachment (prm, [this] (float) { repaint(); })
    {
        attachment.sendInitialUpdate();
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setRepaintsOnMouseActivity (true);
    }
    void setScale (float s) { u = s; repaint(); }
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        if (label.isNotEmpty()) { text (g, label, r.removeFromTop (14 * u), font (Face::body, 9 * u, 0.16f), haze, juce::Justification::centredLeft); r.removeFromTop (3 * u); }
        onirique::da::glass (g, r, r.getHeight() * 0.5f, u, false);
        onirique::da::seg (g, r, 0.0f, isMouseOver() ? 1.0f : 0.0f, u, r.getHeight() * 0.5f);
        text (g, p.getCurrentValueAsText(), r.reduced (12 * u, 0), font (Face::body, 10.5f * u, 0.1f), bone, juce::Justification::centredLeft);
        const auto a = R (8 * u, 8 * u).withCentre ({ r.getRight() - 14 * u, r.getCentreY() });
        juce::Path v; v.startNewSubPath (a.getX(), a.getY() + 2 * u); v.lineTo (a.getCentreX(), a.getBottom() - 1 * u); v.lineTo (a.getRight(), a.getY() + 2 * u);
        g.setColour (onirique::look::emberPink); g.strokePath (v, juce::PathStrokeType (1.4f * u));
    }
    void mouseDown (const juce::MouseEvent&) override
    {
        auto* choice = dynamic_cast<juce::AudioParameterChoice*> (&p);
        if (choice == nullptr) return;
        juce::PopupMenu m;
        for (int i = 0; i < choice->choices.size(); ++i) m.addItem (i + 1, choice->choices[i], true, i == choice->getIndex());
        juce::Component::SafePointer<ChoiceButton> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe] (int r)
        {
            if (safe != nullptr && r > 0) safe->attachment.setValueAsCompleteGesture ((float) (r - 1));
        });
    }
private:
    juce::RangedAudioParameter& p;
    juce::String label;
    juce::ParameterAttachment attachment;
    float u = 1.0f;
};
} // namespace ui

namespace ui
{
/** Une valeur à glisser (petit cadre en verre : nom, valeur) : INPUT et OUTPUT de la chaîne. Double-clic : valeur d'usine. */
class ValueBox : public juce::Component, public juce::SettableTooltipClient
{
public:
    ValueBox (juce::RangedAudioParameter& prm, juce::String caption) : p (prm), label (std::move (caption)), attachment (prm, [this] (float) { repaint(); })
    {
        attachment.sendInitialUpdate();
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        setRepaintsOnMouseActivity (true);
    }
    float u = 1.0f;
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (1.0f);
        onirique::da::glass (g, r, 8 * u, u, false);
        if (isMouseOverOrDragging()) onirique::da::seg (g, r, 0.0f, 1.0f, u, 8 * u);
        text (g, label, r.withHeight (r.getHeight() * 0.42f).translated (0, 2 * u), font (Face::body, 8 * u, 0.16f), haze);
        text (g, p.getCurrentValueAsText(), r.withTrimmedTop (r.getHeight() * 0.40f), font (Face::mono, 10.5f * u), bone);
    }
    void mouseDown (const juce::MouseEvent&) override { start = p.getValue(); attachment.beginGesture(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float v = juce::jlimit (0.0f, 1.0f, start - (float) e.getDistanceFromDragStartY() / (e.mods.isShiftDown() ? 800.0f : 200.0f));
        attachment.setValueAsPartOfGesture (p.convertFrom0to1 (v));
    }
    void mouseUp (const juce::MouseEvent&) override { attachment.endGesture(); }
    void mouseDoubleClick (const juce::MouseEvent&) override { attachment.setValueAsCompleteGesture (p.convertFrom0to1 (p.getDefaultValue())); }
private:
    juce::RangedAudioParameter& p;
    juce::String label;
    juce::ParameterAttachment attachment;
    float start = 0.0f;
};
} // namespace ui

class ModulePanel;
class SidechainPanel;

//==============================================================================
//  L'interface de ONECOMP. Niveau 1 : la chaîne, l'écran du module choisi, ses commandes essentielles, CHARACTER et MIX.
//  Niveau 2 (ADVANCED) : HOLD, LOOKAHEAD, INPUT, stéréo, filtre du détecteur. Niveau 3 (SIDECHAIN) : l'écran devient
//  l'EQ de détection sur le spectre de la clé, avec la source, le niveau, AUDITION, et la bande choisie.
//==============================================================================
class OneCompEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit OneCompEditor (OneCompProcessor&);
    ~OneCompEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int baseWidth = 1280, baseHeight = 880;

private:
    void timerCallback() override;
    void select (int slot);
    void rebuildPanel();
    void setSidechain (bool on);
    void setAdvanced (bool on);
    void paintTitle (juce::Graphics&, juce::Rectangle<float>);
    void renderBackground();
    float scale() const { return (float) getWidth() / (float) baseWidth; }

    OneCompProcessor& processor;
    ui::FontScope fonts;
    ui::MenuLook menuLook;
    ui::KnobLook knobLook;
    juce::TooltipWindow tips { this, 700 };
    onirique::nuit::Bar bar;
    ui::ChainStrip chain;
    ui::Display display;
    ui::SidechainEqView scView;
    ui::StylePicker picker;
    std::unique_ptr<ModulePanel> panel;
    std::unique_ptr<SidechainPanel> scPanel;
    std::unique_ptr<juce::Component> scBtn, advBtn;
    ui::Segments oversampling, lookaheadMax;
    ui::ValueBox gIn, gOut;
#if SOLO_LICENCE
    std::unique_ptr<onirique::license::Overlay> licenseOverlay;
#endif
    juce::Image background;
    int slot = 0, lastCount = 1, themeSeen = 0;
    bool sidechain = false, advanced = false, sizeReady = false;
    float meterInShown = -60.0f, meterOutShown = -60.0f;

    friend class ModulePanel;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OneCompEditor)
};
