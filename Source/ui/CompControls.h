#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Controls.h"

//==============================================================================
//  Les commandes de ONECOMP, disposées comme sur un Pro-C (gros potards posés dans l'écran, petits arcs dessous,
//  bulle « nom / valeur » au survol), dessinées dans la DA ONIRIQUE. Tout se dessine à partir de l'échelle `u`.
//==============================================================================
namespace ui
{
using R = juce::Rectangle<float>;
inline juce::String fr (const char* s) { return juce::String::fromUTF8 (s); }

/** Un menu déroulant dans la DA ONIRIQUE : il prend le look de l'éditeur (MenuLook), même hors de la fenêtre. */
inline void daMenu (juce::PopupMenu& m, juce::Component& from) { m.setLookAndFeel (&from.getLookAndFeel()); }

/** une modification de paramètre complète (geste d'automation compris) */
inline void setParam (juce::RangedAudioParameter& p, float plain)
{
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.convertTo0to1 (plain));
    p.endChangeGesture();
}

/** La bulle du survol : le nom du réglage et sa valeur, sur un verre nuit (centrée en `c`). */
inline void bubble (juce::Graphics& g, juce::Point<float> c, const juce::String& name, const juce::String& value, float u)
{
    const auto nf = font (Face::body, 10.5f * u, 0.06f), vf = font (Face::mono, 10.5f * u);
    const float w = std::max (juce::GlyphArrangement::getStringWidth (nf, name), juce::GlyphArrangement::getStringWidth (vf, value)) + 22 * u;
    const auto r = R (std::max (64 * u, w), 36 * u).withCentre (c);
    onirique::da::softGlowRect (g, r, 7 * u, juce::Colours::black.withAlpha (0.6f), 8 * u, 2 * u);
    g.setColour (onirique::da::deep); g.fillRoundedRectangle (r, 7 * u);
    g.setColour (accent.withAlpha (0.55f)); g.drawRoundedRectangle (r.reduced (0.5f), 7 * u, 1.0f);
    text (g, name, r.withHeight (r.getHeight() * 0.5f).translated (0, 2 * u), nf, bone);
    text (g, value, r.withTrimmedTop (r.getHeight() * 0.5f).translated (0, -2 * u), vf, onirique::look::emberPink);
}

//==============================================================================
/** Un Slider qui signale lui-même survol et appui (la bulle s'appuie là-dessus, pas sur l'état global de la souris). */
class LiveSlider : public juce::Slider
{
public:
    std::function<void()> onLive;
    bool hover = false, held = false;
    bool live() const noexcept { return hover || held; }
    void mouseEnter (const juce::MouseEvent& e) override { hover = true; juce::Slider::mouseEnter (e); if (onLive) onLive(); }
    void mouseExit (const juce::MouseEvent& e) override { hover = false; juce::Slider::mouseExit (e); if (onLive) onLive(); }
    void mouseDown (const juce::MouseEvent& e) override { held = true; juce::Slider::mouseDown (e); if (onLive) onLive(); }
    void mouseUp (const juce::MouseEvent& e) override { held = false; juce::Slider::mouseUp (e); if (onLive) onLive(); }
};

//==============================================================================
/** Un gros (ou petit) potard : le potard à graduations, le nom dessous, précédé de AUTO quand le réglage a son
    automatique (un clic sur AUTO l'allume) ; au survol, la bulle nom / valeur. */
class Dial : public juce::Component, public juce::SettableTooltipClient
{
public:
    Dial (juce::RangedAudioParameter& p, juce::String name, KnobLook& look, bool bipolar = false, juce::RangedAudioParameter* autoP = nullptr)
        : param (p), label (std::move (name)), attachment (p, slider)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setRotaryParameters (juce::degreesToRadians (-135.0f), juce::degreesToRadians (135.0f), true);
        slider.setLookAndFeel (&look);
        slider.getProperties().set ("bipolar", bipolar);
        slider.setDoubleClickReturnValue (true, (double) p.convertFrom0to1 (p.getDefaultValue()));
        slider.setMouseDragSensitivity (240);
        slider.setVelocityModeParameters (0.25, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
        slider.setPopupMenuEnabled (false);
        slider.setTitle (label);
        slider.onValueChange = [this] { repaint(); };
        slider.onDragStart = [this] { repaint(); };
        slider.onDragEnd = [this] { repaint(); };
        slider.onLive = [this] { repaint(); };
        addAndMakeVisible (slider);
        if (autoP != nullptr)
        {
            autoParam = autoP;
            autoAtt = std::make_unique<juce::ParameterAttachment> (*autoP, [this] (float v) { autoOn = v > 0.5f; repaint(); });
            autoAtt->sendInitialUpdate();
        }
    }
    ~Dial() override { slider.setLookAndFeel (nullptr); }

    void setScale (float s) { u = s; resized(); repaint(); }
    void setTip (const juce::String& t) { setTooltip (t); }

    void resized() override
    {
        const auto b = getLocalBounds().toFloat();
        const float d = std::min (b.getWidth(), b.getHeight() - labelH());
        slider.setBounds (R (d, d).withCentre ({ b.getCentreX(), b.getY() + d * 0.5f }).toNearestInt());
    }

    void paint (juce::Graphics& g) override
    {
        const auto row = labelRow();
        const auto lf = font (Face::body, (small() ? 9.5f : 11.0f) * u, 0.14f);
        if (autoParam != nullptr)
        {
            const auto af = font (Face::body, (small() ? 9.5f : 11.0f) * u, 0.14f);
            const float aw = juce::GlyphArrangement::getStringWidth (af, "AUTO "), lw = juce::GlyphArrangement::getStringWidth (lf, label);
            const float x0 = row.getCentreX() - 0.5f * (aw + lw);
            autoRect = R (x0 - 3 * u, row.getY(), aw + 3 * u, row.getHeight());
            const bool over = overAuto;
            text (g, "AUTO", R (x0, row.getY(), aw, row.getHeight()), af, autoOn ? onirique::look::emberPink : (over ? haze.brighter (0.3f) : dim),
                  juce::Justification::centredLeft);
            text (g, label, R (x0 + aw, row.getY(), lw + 2 * u, row.getHeight()), lf, bone.withAlpha (0.9f), juce::Justification::centredLeft);
        }
        else
            text (g, label, row, lf, bone.withAlpha (0.9f));
    }
    void paintOverChildren (juce::Graphics& g) override
    {
        if (slider.live())
        {
            const auto k = slider.getBounds().toFloat();
            bubble (g, { k.getCentreX(), std::min (k.getBottom() + 2 * u, (float) getHeight() - 19 * u) }, label, param.getCurrentValueAsText(), u);
        }
    }
    void mouseExit (const juce::MouseEvent&) override { if (overAuto) { overAuto = false; repaint(); } }
    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool o = autoParam != nullptr && autoRect.contains (e.position);
        if (o != overAuto) { overAuto = o; repaint(); }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (autoAtt != nullptr && autoRect.contains (e.position))
            autoAtt->setValueAsCompleteGesture (autoOn ? 0.0f : 1.0f);
    }

    LiveSlider slider;

private:
    bool small() const { return slider.getWidth() < 80 * u; }
    float labelH() const { return 22.0f * u; }
    R labelRow() const { return R (0, (float) slider.getBottom() + 2 * u, (float) getWidth(), 18 * u); }
    juce::RangedAudioParameter& param;
    juce::String label;
    juce::SliderParameterAttachment attachment;
    juce::RangedAudioParameter* autoParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> autoAtt;
    bool autoOn = false, overAuto = false;
    R autoRect;
    float u = 1.0f;
};

//==============================================================================
/** Un petit réglage en arc (KNEE, RANGE, LOOKAHEAD, HOLD…) : un arc doux, sa part allumée, un curseur braise ; le nom
    dessous ; la bulle au survol. Glisser (Maj : fin), molette, double-clic : valeur d'usine. */
class ArcSlider : public juce::Component, public juce::SettableTooltipClient
{
public:
    ArcSlider (juce::RangedAudioParameter& p, juce::String name, bool bip = false)
        : param (p), label (std::move (name)), bipolar (bip), attachment (p, [this] (float) { repaint(); })
    {
        attachment.sendInitialUpdate();
        setRepaintsOnMouseActivity (true);
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        setTitle (label);
    }
    void setScale (float s) { u = s; repaint(); }

    void paint (juce::Graphics& g) override
    {
        const float pos = param.getValue();
        const auto arc = arcArea();
        juce::Path track; arcPath (track, 0.0f, 1.0f);
        g.setColour (juce::Colours::white.withAlpha (isEnabled() ? 0.13f : 0.06f));
        g.strokePath (track, juce::PathStrokeType (2.0f * u, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        const float from = bipolar ? 0.5f : 0.0f;
        if (std::abs (pos - from) > 0.002f)
        {
            juce::Path lit; arcPath (lit, std::min (from, pos), std::max (from, pos));
            g.setColour (accent.withAlpha (isEnabled() ? 0.95f : 0.35f));
            g.strokePath (lit, juce::PathStrokeType (3.0f * u, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        // le curseur : une gélule braise perpendiculaire à l'arc
        const auto c = pointAt (pos);
        juce::Path cap; cap.addRoundedRectangle (R (4.5f * u, 12 * u).withCentre (c), 2.2f * u);
        cap.applyTransform (juce::AffineTransform::rotation (angleAt (pos), c.x, c.y));
        if (isEnabled()) onirique::da::softGlow (g, cap, onirique::look::ember.withAlpha (0.8f), 6 * u);
        g.setColour (isEnabled() ? onirique::look::emberPink : dim); g.fillPath (cap);
        text (g, label, R (0, arc.getBottom() + 4 * u, (float) getWidth(), 16 * u), font (Face::body, 10.0f * u, 0.14f),
              isEnabled() ? bone.withAlpha (0.85f) : dim);
        if ((hover || held) && isEnabled())
            bubble (g, { (float) getWidth() * 0.5f, (float) getHeight() - 19 * u }, label, param.getCurrentValueAsText(), u);
    }
    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }

    void mouseDown (const juce::MouseEvent& e) override { held = true; start = param.getValue(); last = e.position; acc = start; attachment.beginGesture(); repaint(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto d = e.position - last; last = e.position;
        acc = juce::jlimit (0.0f, 1.0f, acc + (d.x - d.y) / ((e.mods.isShiftDown() ? 900.0f : 220.0f) * u));
        attachment.setValueAsPartOfGesture (param.convertFrom0to1 (acc));
    }
    void mouseUp (const juce::MouseEvent&) override { held = false; attachment.endGesture(); repaint(); }
    void mouseDoubleClick (const juce::MouseEvent&) override { attachment.setValueAsCompleteGesture (param.convertFrom0to1 (param.getDefaultValue())); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        if (! isEnabled()) return;
        attachment.setValueAsCompleteGesture (param.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, param.getValue() + (w.deltaY > 0 ? 0.02f : -0.02f))));
    }

private:
    R arcArea() const { return R (8 * u, 4 * u, (float) getWidth() - 16 * u, 26 * u); }
    // un arc de cercle très ouvert (bosse douce vers le haut), de t = 0 (gauche) à 1 (droite)
    static constexpr float span = 0.62f;   // demi-angle en radians
    float radius() const { return arcArea().getWidth() * 0.5f / std::sin (span); }
    juce::Point<float> centre() const { const auto a = arcArea(); return { a.getCentreX(), a.getY() + 6 * u + radius() }; }
    float angleAt (float t) const { return -span + 2.0f * span * t; }
    juce::Point<float> pointAt (float t) const { const auto c = centre(); const float a = angleAt (t), r = radius(); return { c.x + r * std::sin (a), c.y - r * std::cos (a) }; }
    void arcPath (juce::Path& p, float t0, float t1) const
    {
        const auto c = centre(); const float r = radius();
        p.addCentredArc (c.x, c.y, r, r, 0.0f, angleAt (t0), angleAt (t1), true);
    }
    juce::RangedAudioParameter& param;
    juce::String label;
    bool bipolar;
    juce::ParameterAttachment attachment;
    float u = 1.0f, start = 0.0f, acc = 0.0f;
    bool hover = false, held = false;
    juce::Point<float> last;
};

//==============================================================================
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
        daMenu (m, *this);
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

//==============================================================================
/** Un choix du bas de la fenêtre, en texte comme sur un Pro-C : « Oversampling:  2x » ; un clic ouvre le menu. */
class FooterChoice : public juce::Component, public juce::SettableTooltipClient
{
public:
    FooterChoice (juce::RangedAudioParameter& prm, juce::String caption)
        : p (prm), label (std::move (caption)), attachment (prm, [this] (float) { repaint(); })
    {
        attachment.sendInitialUpdate();
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setRepaintsOnMouseActivity (true);
    }
    float u = 1.0f;
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        const auto lf = font (Face::body, 11 * u, 0.06f), vf = font (Face::body, 11.5f * u, 0.06f);
        const float lw = juce::GlyphArrangement::getStringWidth (lf, label);
        if (isMouseOver()) { g.setColour (juce::Colours::white.withAlpha (0.05f)); g.fillRoundedRectangle (r, 6 * u); }
        text (g, label, r.withTrimmedLeft (8 * u), lf, haze, juce::Justification::centredLeft);
        text (g, p.getCurrentValueAsText(), r.withTrimmedLeft (8 * u + lw + 10 * u), vf, isMouseOver() ? onirique::look::emberPink : bone,
              juce::Justification::centredLeft);
    }
    void mouseDown (const juce::MouseEvent&) override
    {
        auto* choice = dynamic_cast<juce::AudioParameterChoice*> (&p);
        if (choice == nullptr) return;
        juce::PopupMenu m;
        daMenu (m, *this);
        for (int i = 0; i < choice->choices.size(); ++i) m.addItem (i + 1, choice->choices[i], true, i == choice->getIndex());
        juce::Component::SafePointer<FooterChoice> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe] (int r)
        {
            if (safe != nullptr && r > 0) safe->attachment.setValueAsCompleteGesture ((float) (r - 1));
        });
    }
private:
    juce::RangedAudioParameter& p;
    juce::String label;
    juce::ParameterAttachment attachment;
};

//==============================================================================
/** Une valeur à glisser du bas de la fenêtre (« IN  0.0 dB ») : glisser, Maj : fin ; double-clic : valeur d'usine. */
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
        const auto r = getLocalBounds().toFloat();
        if (isMouseOverOrDragging()) { g.setColour (juce::Colours::white.withAlpha (0.05f)); g.fillRoundedRectangle (r, 6 * u); }
        const auto lf = font (Face::body, 10 * u, 0.14f);
        const float lw = juce::GlyphArrangement::getStringWidth (lf, label);
        text (g, label, r.withTrimmedLeft (8 * u), lf, haze, juce::Justification::centredLeft);
        text (g, p.getCurrentValueAsText(), r.withTrimmedLeft (8 * u + lw + 8 * u), font (Face::mono, 11 * u),
              isMouseOverOrDragging() ? onirique::look::emberPink : bone, juce::Justification::centredLeft);
    }
    void mouseDown (const juce::MouseEvent&) override { start = p.getValue(); attachment.beginGesture(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float v = juce::jlimit (0.0f, 1.0f, start + (float) (e.getDistanceFromDragStartX() - e.getDistanceFromDragStartY()) / (e.mods.isShiftDown() ? 800.0f : 200.0f));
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

//==============================================================================
/** Le casque (AUDITION) : écouter ce qu'entend le détecteur. Allumé en braise. */
class HeadphoneToggle : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit HeadphoneToggle (juce::RangedAudioParameter& prm) : attachment (prm, [this] (float v) { on = v > 0.5f; repaint(); })
    {
        attachment.sendInitialUpdate();
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setRepaintsOnMouseActivity (true);
    }
    float u = 1.0f;
    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat().reduced (1.0f);
        const float d = std::min (b.getWidth(), b.getHeight());
        const auto c = R (d, d).withCentre (b.getCentre());
        onirique::da::glass (g, c, d * 0.5f, u, false);
        if (on) onirique::da::seg (g, c, 1.0f, 0.0f, u, d * 0.5f);
        else if (isMouseOver()) { g.setColour (juce::Colours::white.withAlpha (0.06f)); g.fillEllipse (c); }
        // le casque : un arceau et deux écouteurs
        const auto k = c.reduced (d * 0.26f);
        juce::Path band; band.addCentredArc (k.getCentreX(), k.getCentreY() + k.getHeight() * 0.1f, k.getWidth() * 0.5f, k.getHeight() * 0.5f, 0.0f,
                                             -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
        g.setColour (on ? bone : haze.brighter (0.2f));
        g.strokePath (band, juce::PathStrokeType (1.4f * u));
        g.fillRoundedRectangle (R (k.getX() - 1.2f * u, k.getCentreY() + k.getHeight() * 0.08f, k.getWidth() * 0.26f, k.getHeight() * 0.42f), 1.5f * u);
        g.fillRoundedRectangle (R (k.getRight() - k.getWidth() * 0.26f + 1.2f * u, k.getCentreY() + k.getHeight() * 0.08f, k.getWidth() * 0.26f, k.getHeight() * 0.42f), 1.5f * u);
    }
    void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition())) attachment.setValueAsCompleteGesture (on ? 0.0f : 1.0f); }
private:
    juce::ParameterAttachment attachment;
    bool on = false;
};

//==============================================================================
/** Un bouton qui n'est pas un paramètre (SIDE CHAIN, CHARACTER, annuler…) : texte, icône ou gélule. */
class TextButton : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Kind { chevron, pill, undo, redo };
    TextButton (juce::String t, Kind k) : label (std::move (t)), kind (k) { setMouseCursor (juce::MouseCursor::PointingHandCursor); setRepaintsOnMouseActivity (true); }
    std::function<void()> onClick;
    std::function<juce::String()> sub;   // une seconde ligne (gélule), lue à chaque dessin
    bool on = false, enabled = true;
    float u = 1.0f;
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (1.0f);
        const bool over = isMouseOver() && enabled;
        if (kind == Kind::pill)
        {
            fullPill (g, r, on ? 0.8f : 0.0f, over ? 1.0f : 0.0f, u);
            onirique::da::led (g, { r.getX() + r.getHeight() * 0.5f, r.getCentreY() }, 4.5f * u, on ? 1.0f : 0.0f);
            const auto t = r.withTrimmedLeft (r.getHeight() * 0.85f).withTrimmedRight (8 * u);
            const juce::String s = sub ? sub() : juce::String();
            text (g, label + (s.isNotEmpty() ? fr ("  ·  ") + s : juce::String()), t, font (Face::body, 9.5f * u, 0.14f), bone.withAlpha (on ? 1.0f : 0.75f),
                  juce::Justification::centredLeft);
            return;
        }
        if (kind == Kind::chevron)
        {
            const auto lf = font (Face::body, 11 * u, 0.16f);
            const float w = juce::GlyphArrangement::getStringWidth (lf, label) + 20 * u;
            const float x0 = r.getCentreX() - w * 0.5f, cy = r.getCentreY();
            juce::Path v;
            for (int k = 0; k < 2; ++k)
            {
                const float y = cy + (on ? 3.0f - 4.0f * k : -5.0f + 4.0f * k) * u;
                v.startNewSubPath (x0, y); v.lineTo (x0 + 4.5f * u, y + (on ? -4.0f : 4.0f) * u); v.lineTo (x0 + 9 * u, y);
            }
            const auto c = on || over ? onirique::look::emberPink : haze.brighter (0.2f);
            g.setColour (c); g.strokePath (v, juce::PathStrokeType (1.4f * u));
            text (g, label, R (x0 + 18 * u, r.getY(), w, r.getHeight()), lf, on ? bone : (over ? bone : haze.brighter (0.15f)), juce::Justification::centredLeft);
            return;
        }
        // annuler / rétablir : une flèche courbe
        const auto c = R (std::min (r.getWidth(), r.getHeight()), std::min (r.getWidth(), r.getHeight())).withCentre (r.getCentre());
        if (over) { g.setColour (juce::Colours::white.withAlpha (0.06f)); g.fillEllipse (c); }
        const auto k = c.reduced (c.getWidth() * 0.27f);
        const bool undo = kind == Kind::undo;
        juce::Path a;
        a.addCentredArc (k.getCentreX(), k.getCentreY() + k.getHeight() * 0.15f, k.getWidth() * 0.45f, k.getHeight() * 0.38f, 0.0f,
                         undo ? -1.9f : 1.9f, undo ? 1.2f : -1.2f, true);
        const float tx = undo ? k.getCentreX() - k.getWidth() * 0.43f : k.getCentreX() + k.getWidth() * 0.43f, ty = k.getCentreY() + k.getHeight() * 0.03f;
        a.startNewSubPath (tx + (undo ? 0.0f : -0.0f), ty);
        a.lineTo (tx + (undo ? 1.0f : -1.0f) * k.getWidth() * 0.28f, ty - k.getHeight() * 0.05f);
        a.startNewSubPath (tx, ty);
        a.lineTo (tx + (undo ? 0.06f : -0.06f) * k.getWidth(), ty - k.getHeight() * 0.32f);
        g.setColour (! enabled ? dim : (over ? onirique::look::emberPink : bone.withAlpha (0.85f)));
        g.strokePath (a, juce::PathStrokeType (1.5f * u, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    void mouseUp (const juce::MouseEvent& e) override { if (enabled && getLocalBounds().contains (e.getPosition()) && onClick) onClick(); }
private:
    juce::String label;
    Kind kind;
};
} // namespace ui
