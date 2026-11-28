#include "PluginEditor.h"
#include "OniriqueWindowSize.h"
#include "BinaryData.h"

namespace
{
const juce::String pluginName = SOLO_NAME;
using R = juce::Rectangle<float>;
using ui::fr;

/** une gélule bascule qui n'est pas un paramètre (SIDECHAIN, ADVANCED) */
class PillButton : public juce::Component
{
public:
    explicit PillButton (juce::String t) : label (std::move (t)) { setMouseCursor (juce::MouseCursor::PointingHandCursor); setRepaintsOnMouseActivity (true); }
    std::function<void()> onClick;
    bool on = false;
    float u = 1.0f;
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (1.0f);
        ui::fullPill (g, r, on ? 1.0f : 0.0f, isMouseOver() ? 1.0f : 0.0f, u);
        onirique::da::led (g, { r.getX() + r.getHeight() * 0.55f, r.getCentreY() }, 5.0f * u, on ? 1.0f : 0.0f);
        ui::text (g, label, r.withTrimmedLeft (r.getHeight() * 0.9f), ui::font (ui::Face::body, 10.5f * u, 0.14f), ui::bone);
    }
    void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition()) && onClick) onClick(); }
private:
    juce::String label;
};

/** le bouton du style : la famille, le nom en grand, ce qu'il fait ; un clic ouvre le sélecteur */
class StyleButton : public juce::Component
{
public:
    StyleButton (OneCompProcessor& pr, int s) : p (pr), slot (s) { setMouseCursor (juce::MouseCursor::PointingHandCursor); setRepaintsOnMouseActivity (true); }
    std::function<void()> onClick;
    float u = 1.0f;
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        onirique::da::glass (g, r, 12 * u, u, false);
        onirique::da::seg (g, r, 0.35f, isMouseOver() ? 1.0f : 0.0f, u, 12 * u);
        const auto& st = onecomp::styles()[(size_t) juce::jlimit (0, (int) onecomp::styles().size() - 1, (int) p.value (params::id (slot, "style")))];
        ui::text (g, fr ("STYLE  ·  ") + st.family, R (r.getX() + 16 * u, r.getY() + 6 * u, r.getWidth() - 40 * u, 13 * u),
                  ui::font (ui::Face::body, 9 * u, 0.18f), onirique::look::emberPink, juce::Justification::centredLeft);
        ui::text (g, st.name, R (r.getX() + 16 * u, r.getY() + 19 * u, r.getWidth() - 40 * u, 26 * u), ui::font (ui::Face::display, 17 * u, 0.06f),
                  ui::bone, juce::Justification::centredLeft);
        const auto a = R (10 * u, 10 * u).withCentre ({ r.getRight() - 20 * u, r.getCentreY() });
        juce::Path v; v.startNewSubPath (a.getX(), a.getY() + 2 * u); v.lineTo (a.getCentreX(), a.getBottom() - 1 * u); v.lineTo (a.getRight(), a.getY() + 2 * u);
        g.setColour (onirique::look::emberPink); g.strokePath (v, juce::PathStrokeType (1.6f * u));
    }
    void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition()) && onClick) onClick(); }
private:
    OneCompProcessor& p;
    int slot;
};
} // namespace

//==============================================================================
/** Les commandes du module choisi (niveau 1 et ADVANCED). Refait à chaque changement de module. */
class ModulePanel : public juce::Component, private juce::Timer
{
public:
    ModulePanel (OneCompProcessor& pr, int s, ui::KnobLook& look)
        : p (pr), slot (s), style (pr, s),
          autoRel (pr.param (params::id (s, "autoRel")), "AUTO RELEASE"), autoThr (pr.param (params::id (s, "autoThr")), "AUTO THRESHOLD"),
          autoGain (pr.param (params::id (s, "autoGain")), "AUTO GAIN"),
          thr (pr.param (params::id (s, "thr")), "THRESHOLD", look), ratio (pr.param (params::id (s, "ratio")), "RATIO", look),
          knee (pr.param (params::id (s, "knee")), "KNEE", look), range (pr.param (params::id (s, "range")), "RANGE", look),
          attack (pr.param (params::id (s, "attack")), "ATTACK", look), release (pr.param (params::id (s, "release")), "RELEASE", look),
          mix (pr.param (params::id (s, "mix")), "MIX", look), out (pr.param (params::id (s, "out")), "OUTPUT", look, true),
          charMode (pr.param (params::id (s, "char")), params::charNames),
          drive (pr.param (params::id (s, "drive")), "DRIVE", look), harm (pr.param (params::id (s, "harm")), "HARMONICS", look),
          charPost (pr.param (params::id (s, "charPost")), { "PRE", "POST" }),
          link (pr.param (params::id (s, "link")), fr ("THRESHOLD ↔ DRIVE")),
          hold (pr.param (params::id (s, "hold")), "HOLD", look), lookahead (pr.param (params::id (s, "lookahead")), "LOOKAHEAD", look),
          input (pr.param (params::id (s, "in")), "INPUT", look, true), branch (pr.param (params::id (s, "branch")), "BRANCH", look, true),
          stLink (pr.param (params::id (s, "stLink")), "STEREO LINK", look),
          stMode (pr.param (params::id (s, "stMode")), "STEREO"),
          styleDet (pr.param (params::id (s, "styleDet")), "STYLE FILTER")
    {
        for (juce::Component* c : std::initializer_list<juce::Component*> { &style, &autoRel, &autoThr, &autoGain, &thr, &ratio, &knee, &range, &attack,
                                                                            &release, &mix, &out, &charMode, &drive, &harm, &charPost, &link,
                                                                            &hold, &lookahead, &input, &branch, &stLink, &stMode, &styleDet })
            addAndMakeVisible (c);
        thr.setTip (fr ("THRESHOLD : le niveau à partir duquel la compression commence. Se règle aussi en glissant le trait du seuil "
                        "ou dans la courbe."));
        ratio.setTip (fr ("RATIO : combien la compression serre au-dessus du seuil (oo = limiteur). F76 : boutons 4, 8, 12, 20 et ALL au "
                          "bout ; L2A : de COMPRESS à LIMIT ; UPWARD : de combien le son faible remonte."));
        knee.setTip (fr ("KNEE : la douceur de l'entrée en compression autour du seuil (0 = franc). Les styles F76, L2A et TUBE gardent le "
                         "genou de leur circuit."));
        range.setTip (fr ("RANGE : la réduction (ou la remontée) maximale."));
        attack.setTip (fr ("ATTACK : la vitesse de prise. F76 et L2A : sur la valeur d'origine du style, leurs temps exacts."));
        release.setTip (fr ("RELEASE : la vitesse de relâchement. L2A : la cellule et sa mémoire suivent ensemble."));
        mix.setTip (fr ("MIX : le son direct mêlé au son compressé (compression parallèle), en phase ; au-delà de 100 %, l'effet est accentué."));
        out.setTip (fr ("OUTPUT : le niveau de sortie du module."));
        drive.setTip (fr ("DRIVE : la quantité de saturation du CHARACTER (le niveau reste le même)."));
        harm.setTip (fr ("HARMONICS : la part du son coloré (parallèle)."));
        charPost.setTooltip (fr ("PRE : la saturation avant la compression (le détecteur l'entend). POST : après."));
        link.setTooltip (fr ("THRESHOLD ↔ DRIVE : baisser le seuil diminue la saturation, et inversement : on échange compression contre couleur."));
        autoRel.setTooltip (fr ("AUTO RELEASE : le relâchement suit la musique (plus long quand la compression dure)."));
        autoThr.setTooltip (fr ("AUTO THRESHOLD : la même compression quel que soit le niveau d'entrée."));
        autoGain.setTooltip (fr ("AUTO GAIN : rattrape le volume perdu, sans à-coups."));
        hold.setTip (fr ("HOLD : la réduction est tenue ce temps-là avant de se relâcher."));
        lookahead.setTip (fr ("LOOKAHEAD : le détecteur voit le son en avance (jusqu'au LOOKAHEAD MAX réglé en bas)."));
        input.setTip (fr ("INPUT : le niveau qui entre dans le module (F76 : on pousse dans l'étage, comme l'INPUT de l'appareil)."));
        branch.setTip (fr ("BRANCH : le niveau de ce module dans un groupe parallèle."));
        stLink.setTip (fr ("STEREO LINK : 100 % = les deux canaux compressés ensemble ; 0 % = chacun le sien."));
        stMode.setTooltip (fr ("STEREO : traiter gauche et droite, le milieu seul, les côtés seuls, ou déclencher par l'un pour compresser l'autre."));
        styleDet.setTooltip (fr ("STYLE FILTER : le filtre de détection propre au style (F76 : sans graves ; L2A : sensible à la présence). "
                                 "À couper pour n'écouter que ton EQ de détection."));
        for (auto* k : { &autoRel, &autoThr, &autoGain, &link, &styleDet }) k->setTitle (k->getButtonText());
        lastThr = p.value (params::id (slot, "thr"));
        // THRESHOLD ↔ DRIVE : 1 dB de seuil = 2,5 % de drive dans l'autre sens
        auto base = thr.slider.onValueChange;
        thr.slider.onValueChange = [this, base]
        {
            if (base) base();
            const float t = p.value (params::id (slot, "thr"));
            if (p.value (params::id (slot, "link")) > 0.5f)
                ui::setParam (p.param (params::id (slot, "drive")), juce::jlimit (0.0f, 100.0f, p.value (params::id (slot, "drive")) - 2.5f * (t - lastThr)));
            lastThr = t;
        };
        startTimerHz (10);
    }

    std::function<void()> onStyleClick;
    bool advanced = false;

    void setScale (float s) { u = s; style.u = s; for (auto* k : knobs()) k->setScale (s); for (auto* w : switches()) w->setScale (s); charMode.setScale (s); charPost.setScale (s); stMode.setScale (s); resized(); }

    void resized() override
    {
        style.onClick = [this] { if (onStyleClick) onStyleClick(); };
        auto place = [this] (juce::Component& c, float x, float y, float w, float h) { c.setBounds (R (x * u, y * u, w * u, h * u).toNearestInt()); };
        place (style, 0, 0, 360, 52);
        place (autoRel, 376, 11, 150, 30); place (autoThr, 536, 11, 170, 30); place (autoGain, 716, 11, 140, 30);
        const float ky = 66, kw = 104, kh = 124;
        ui::Knob* row[] { &thr, &ratio, &knee, &range, &attack, &release };
        for (int i = 0; i < 6; ++i) place (*row[i], i * 108.0f, ky, kw, kh);
        place (mix, 664, ky, kw, kh); place (out, 772, ky, kw, kh);
        // CHARACTER
        place (charMode, 912, 92, 324, 28);
        place (drive, 912, 128, kw, kh); place (harm, 1020, 128, kw, kh);
        place (charPost, 1132, 160, 104, 28);
        place (link, 1132, 200, 104 + 0, 28);
        // ADVANCED
        place (hold, 0, 212, kw, kh); place (lookahead, 108, 212, kw, kh); place (input, 216, 212, kw, kh); place (branch, 324, 212, kw, kh);
        place (stLink, 432, 212, kw, kh);
        place (stMode, 556, 222, 170, 46); place (styleDet, 556, 284, 170, 30);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &hold, &lookahead, &input, &branch, &stLink, &stMode, &styleDet })
            c->setVisible (advanced);
        link.setBounds (R (912 * u, 266 * u, 210 * u, 30 * u).toNearestInt());
    }

    void paint (juce::Graphics& g) override
    {
        const auto box = R (900 * u, 60 * u, 348 * u, 296 * u);
        onirique::da::glass (g, box, 12 * u, u);
        ui::text (g, "CHARACTER", R (box.getX() + 14 * u, box.getY() + 8 * u, 200 * u, 18 * u), ui::font (ui::Face::display, 11 * u, 0.16f), ui::bone,
                  juce::Justification::centredLeft);
        // la quantité de saturation
        const auto m = R (box.getX() + 12 * u, box.getBottom() - 22 * u, box.getWidth() - 24 * u, 6 * u);
        g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillRoundedRectangle (m, 3 * u);
        g.setColour (onirique::look::emberPink); g.fillRoundedRectangle (m.withWidth (m.getWidth() * juce::jlimit (0.0f, 1.0f, (satDb + 60.0f) / 50.0f)), 3 * u);
        ui::text (g, "SATURATION", R (m.getX(), m.getY() - 14 * u, 120 * u, 12 * u), ui::font (ui::Face::body, 8.5f * u, 0.16f), ui::dim, juce::Justification::centredLeft);
        if (! advanced)
            ui::text (g, fr ("ADVANCED : HOLD, LOOKAHEAD, INPUT, STÉRÉO, filtre du style"), R (0, 240 * u, 860 * u, 20 * u),
                      ui::font (ui::Face::body, 10 * u, 0.06f), ui::dim, juce::Justification::centredLeft);
    }

private:
    std::vector<ui::Knob*> knobs() { return { &thr, &ratio, &knee, &range, &attack, &release, &mix, &out, &drive, &harm, &hold, &lookahead, &input, &branch, &stLink }; }
    std::vector<ui::Switch*> switches() { return { &autoRel, &autoThr, &autoGain, &link, &styleDet }; }
    void timerCallback() override
    {
        // un réglage sans effet pour ce style s'efface (genou du circuit, ascendant…)
        const auto& st = onecomp::styles()[(size_t) juce::jlimit (0, (int) onecomp::styles().size() - 1, (int) p.value (params::id (slot, "style")))];
        knee.setAlpha (st.usesKnee ? 1.0f : 0.35f);
        knee.setEnabled (st.usesKnee);
        const bool par = p.value (params::id (slot, "parallel")) > 0.5f;
        branch.setAlpha (par ? 1.0f : 0.35f);
        const bool charOn = p.value (params::id (slot, "char")) > 0.5f;
        for (juce::Component* c : std::initializer_list<juce::Component*> { &drive, &harm, &charPost, &link }) c->setAlpha (charOn ? 1.0f : 0.4f);
        satDb = charOn ? p.module (slot).saturationDb() : -120.0f;
        style.repaint();
        repaint (R (900 * u, 320 * u, 348 * u, 40 * u).toNearestInt());
    }
    OneCompProcessor& p;
    int slot;
    StyleButton style;
    ui::Switch autoRel, autoThr, autoGain;
    ui::Knob thr, ratio, knee, range, attack, release, mix, out;
    ui::Segments charMode;
    ui::Knob drive, harm;
    ui::Segments charPost;
    ui::Switch link;
    ui::Knob hold, lookahead, input, branch, stLink;
    ui::ChoiceButton stMode;
    ui::Switch styleDet;
    float u = 1.0f, lastThr = 0.0f, satDb = -120.0f;
};

//==============================================================================
/** Les réglages du SIDECHAIN du module choisi, et la bande de l'EQ de détection choisie dans l'écran. */
class SidechainPanel : public juce::Component, private juce::Timer
{
public:
    SidechainPanel (OneCompProcessor& pr, int s, ui::KnobLook& look)
        : p (pr), slot (s), knobLook (look),
          source (pr.param (params::id (s, "scSrc")), params::sourceNames),
          level (pr.param (params::id (s, "scLevel")), "SC LEVEL", look, true),
          audition (pr.param (params::id (s, "audition")), "AUDITION"),
          styleDet (pr.param (params::id (s, "styleDet")), "STYLE FILTER"),
          stMode (pr.param (params::id (s, "stMode")), "STEREO"),
          stLink (pr.param (params::id (s, "stLink")), "STEREO LINK", look),
          sync (pr.param (params::id (s, "sync")), "SYNC"),
          syncOff (pr.param (params::id (s, "syncOff")), "OFFSET", look), syncLen (pr.param (params::id (s, "syncLen")), "LENGTH", look)
    {
        for (juce::Component* c : std::initializer_list<juce::Component*> { &source, &level, &audition, &styleDet, &stMode, &stLink, &sync, &syncOff, &syncLen })
            addAndMakeVisible (c);
        source.setTooltip (fr ("SOURCE : ce qui déclenche ce module. INTERNAL : son propre son ; EXTERNAL : l'entrée sidechain du DAW ; "
                               "MIDI : une note tenue ; TEMPO : une impulsion calée sur le tempo."));
        level.setTip (fr ("SC LEVEL : le niveau du signal de détection (sans toucher au son)."));
        audition.setTooltip (fr ("AUDITION : écouter exactement ce qu'entend le détecteur (après l'EQ de détection)."));
        sync.setTooltip (fr ("SYNC : la période de l'impulsion (TEMPO)."));
        startTimerHz (8);
    }
    void setScale (float s)
    {
        u = s;
        for (auto* k : { &level, &stLink, &syncOff, &syncLen }) k->setScale (s);
        for (auto* w : { &audition, &styleDet }) w->setScale (s);
        source.setScale (s); stMode.setScale (s); sync.setScale (s);
        if (band != nullptr) band->setScale (s);
        resized();
    }
    void showBand (int b)
    {
        if (b == shownBand) return;
        shownBand = b;
        band.reset();
        if (b >= 0) { band = std::make_unique<BandEditor> (p, slot, b, knobLook); addAndMakeVisible (*band); band->setScale (u); }
        resized(); repaint();
    }
    void resized() override
    {
        auto place = [this] (juce::Component& c, float x, float y, float w, float h) { c.setBounds (R (x * u, y * u, w * u, h * u).toNearestInt()); };
        place (source, 0, 11, 440, 30);
        place (level, 0, 60, 104, 124);
        place (audition, 120, 74, 160, 30); place (styleDet, 120, 116, 160, 30);
        place (stMode, 296, 64, 170, 46); place (stLink, 480, 60, 104, 124);
        place (sync, 610, 64, 120, 46); place (syncOff, 744, 60, 104, 124); place (syncLen, 852, 60, 104, 124);
        if (band != nullptr) place (*band, 0, 200, 1248, 150);
    }
    void paint (juce::Graphics& g) override
    {
        if (band == nullptr)
            ui::text (g, fr ("Clique une bande de l'EQ de détection pour la régler ; double-clic dans le vide pour en ajouter une."),
                      R (0, 230 * u, 900 * u, 20 * u), ui::font (ui::Face::body, 10.5f * u, 0.04f), ui::dim, juce::Justification::centredLeft);
    }

private:
    /** la bande choisie : ON, TYPE, PENTE, PLACE, SOLO, FRÉQUENCE, GAIN, Q */
    class BandEditor : public juce::Component
    {
    public:
        BandEditor (OneCompProcessor& pr, int s, int b, ui::KnobLook& look)
            : num (b), on (pr.param (params::band (s, b, "on")), "ON"), type (pr.param (params::band (s, b, "type")), "TYPE"),
              slope (pr.param (params::band (s, b, "slope")), "SLOPE (dB/oct)"), place (pr.param (params::band (s, b, "place")), params::placeNames),
              solo (pr.param (params::band (s, b, "solo")), "SOLO"),
              freq (pr.param (params::band (s, b, "freq")), "FREQ", look), gain (pr.param (params::band (s, b, "gain")), "GAIN", look, true),
              q (pr.param (params::band (s, b, "q")), "Q", look)
        {
            for (juce::Component* c : std::initializer_list<juce::Component*> { &on, &type, &slope, &place, &solo, &freq, &gain, &q }) addAndMakeVisible (c);
            solo.setTooltip (fr ("SOLO : la clé n'est plus que la zone de cette bande (avec AUDITION, on l'entend)."));
            place.setTooltip (fr ("Où la bande filtre la clé : les deux canaux, le milieu seul, ou les côtés seuls."));
        }
        void setScale (float s) { u = s; for (auto* k : { &freq, &gain, &q }) k->setScale (s); on.setScale (s); solo.setScale (s); type.setScale (s); slope.setScale (s); place.setScale (s); resized(); repaint(); }
        void resized() override
        {
            auto pl = [this] (juce::Component& c, float x, float y, float w, float h) { c.setBounds (R (x * u, y * u, w * u, h * u).toNearestInt()); };
            pl (on, 90, 10, 90, 30); pl (type, 190, 0, 150, 46); pl (slope, 350, 0, 130, 46); pl (place, 490, 12, 240, 28); pl (solo, 740, 10, 100, 30);
            pl (freq, 860, 0, 104, 124); pl (gain, 968, 0, 104, 124); pl (q, 1076, 0, 104, 124);
        }
        void paint (juce::Graphics& g) override
        {
            ui::text (g, "BAND " + juce::String (num + 1), R (0, 10 * u, 84 * u, 30 * u), ui::font (ui::Face::display, 12 * u, 0.12f), onirique::look::emberPink,
                      juce::Justification::centredLeft);
        }
    private:
        int num;
        ui::Switch on;
        ui::ChoiceButton type, slope;
        ui::Segments place;
        ui::Switch solo;
        ui::Knob freq, gain, q;
        float u = 1.0f;
    };

    void timerCallback() override
    {
        const bool tempo = juce::roundToInt (p.value (params::id (slot, "scSrc"))) == 3;
        for (juce::Component* c : std::initializer_list<juce::Component*> { &sync, &syncOff, &syncLen }) c->setVisible (tempo);
    }

    OneCompProcessor& p;
    int slot, shownBand = -2;
    ui::KnobLook& knobLook;
    ui::Segments source;
    ui::Knob level;
    ui::Switch audition, styleDet;
    ui::ChoiceButton stMode;
    ui::Knob stLink;
    ui::ChoiceButton sync;
    ui::Knob syncOff, syncLen;
    std::unique_ptr<BandEditor> band;
    float u = 1.0f;
};

//==============================================================================
namespace
{
namespace layout
{
const R chain { 16, 62, 1248, 76 };
const R display { 16, 146, 1248, 300 };
const R panel { 16, 456, 1248, 360 };
const R pills { 1000, 456, 264, 40 };
const R footer { 16, 824, 1248, 48 };
}
} // namespace

OneCompEditor::OneCompEditor (OneCompProcessor& proc)
    : AudioProcessorEditor (proc), processor (proc),
      bar (proc.presets, proc.apvts, "ONECOMP", {}, baseWidth, baseWidth),
      chain (proc), display (proc), scView (proc), picker (proc),
      oversampling (proc.param (params::oversampling), params::osNames),
      lookaheadMax (proc.param (params::lookaheadMax), params::laNames),
      gIn (proc.param (params::inGain), "INPUT"), gOut (proc.param (params::outGain), "OUTPUT")
{
    onirique::look::load();
    setLookAndFeel (&menuLook);
    bar.onThemeChanged = [this]
    {
        renderBackground();
        std::function<void (juce::Component&)> all = [&all] (juce::Component& k) { k.repaint(); for (auto* ch : k.getChildren()) all (*ch); };
        all (*this);
    };
    addAndMakeVisible (bar);
    bar.setBrand (300, [this] (juce::Graphics& g, juce::Rectangle<float> area) { paintTitle (g, area); });

    for (juce::Component* c : std::initializer_list<juce::Component*> { &chain, &display, &scView, &oversampling, &lookaheadMax, &gIn, &gOut })
        addAndMakeVisible (c);
    scView.setVisible (false);
    addChildComponent (picker);
    oversampling.setTooltip (fr ("OVERSAMPLING : toute la chaîne tourne plus vite (moins de repliement dans les saturations). F76 et L2A "
                                 "sonnent comme les originaux en 2x. La latence est déclarée au DAW."));
    lookaheadMax.setTooltip (fr ("LOOKAHEAD MAX : l'avance maximale du détecteur, pour tous les modules. 0 = aucune latence ajoutée."));
    gIn.setTooltip (fr ("INPUT : le niveau qui entre dans la chaîne (glisser ; double-clic : 0 dB)."));
    gOut.setTooltip (fr ("OUTPUT : le niveau de sortie de la chaîne (glisser ; double-clic : 0 dB)."));

    chain.onSelect = [this] (int s) { select (s); };
    picker.onClose = [this] { picker.setVisible (false); };
    scView.onBandSelected = [this] (int b) { if (scPanel != nullptr) scPanel->showBand (b); };

    {
        auto sc = std::make_unique<PillButton> ("SIDECHAIN"), adv = std::make_unique<PillButton> ("ADVANCED");
        sc->setComponentID ("sc"); adv->setComponentID ("adv");
        sc->onClick = [this] { setSidechain (! sidechain); };
        adv->onClick = [this] { setAdvanced (! advanced); };
        addAndMakeVisible (*sc); addAndMakeVisible (*adv);
        scBtn = std::move (sc); advBtn = std::move (adv);
    }

    select (0);

#if SOLO_LICENCE
    licenseOverlay = std::make_unique<onirique::license::Overlay> (pluginName, processor.license);
    addAndMakeVisible (*licenseOverlay);
   #if ONIRIQUE_UI_TEST
    if (juce::SystemStats::getEnvironmentVariable ("ONIRIQUE_UI_TEST", {}).contains ("nolicense"))
        licenseOverlay->setVisible (false);
   #endif
#endif

    auto heightFor = [] (int w) { return juce::roundToInt ((float) w * (float) baseHeight / (float) baseWidth); };
    const int minW = juce::roundToInt (baseWidth * 0.6f), maxW = baseWidth * 2;
    const auto size = onirique::window::openingSize (processor.apvts.state, pluginName, { 1100, heightFor (1100) },
                                                     { minW, heightFor (minW) }, { maxW, heightFor (maxW) });
    setResizable (true, true);
    setResizeLimits (minW, heightFor (minW), maxW, heightFor (maxW));
    getConstrainer()->setFixedAspectRatio ((double) baseWidth / (double) baseHeight);
    setSize (size.x, heightFor (size.x));
    sizeReady = true;
    onirique::window::remember (processor.apvts.state, getWidth(), getHeight());
    startTimerHz (20);

    if (auto* png = std::getenv ("ONIRIQUE_UI_PNG"))
    {
        const juce::String path (png);
        juce::Component::SafePointer<OneCompEditor> safe (this);
        juce::Timer::callAfterDelay (3500, [safe, path]
        {
            if (safe == nullptr) return;
            juce::Image img (juce::Image::ARGB, safe->getWidth() * 2, safe->getHeight() * 2, true, juce::SoftwareImageType());
            { juce::Graphics g (img); g.addTransform (juce::AffineTransform::scale (2.0f)); safe->paintEntireComponent (g, true); }
            juce::File f (path); f.deleteFile();
            if (auto os = f.createOutputStream()) juce::PNGImageFormat().writeImageToStream (img, *os);
        });
    }
#if ONIRIQUE_UI_TEST
    {
        const auto t = juce::SystemStats::getEnvironmentVariable ("ONIRIQUE_UI_TEST", {});
        if (t.contains ("sidechain")) setSidechain (true);
        if (t.contains ("advanced")) setAdvanced (true);
        if (t.contains ("picker")) { picker.setSlot (slot); picker.setVisible (true); }
    }
#endif
}

OneCompEditor::~OneCompEditor()
{
    stopTimer();
    juce::PopupMenu::dismissAllActiveMenus();
    panel.reset(); scPanel.reset(); scBtn.reset(); advBtn.reset();
    setLookAndFeel (nullptr);
    onirique::window::rememberOnThisComputer (pluginName, getWidth(), getHeight());
}

void OneCompEditor::select (int s)
{
    slot = juce::jlimit (0, processor.moduleCount() - 1, s);
    chain.setSelected (slot);
    display.setSlot (slot);
    scView.setSlot (slot);
    picker.setSlot (slot);
    rebuildPanel();
}

void OneCompEditor::rebuildPanel()
{
    panel = std::make_unique<ModulePanel> (processor, slot, knobLook);
    panel->advanced = advanced;
    panel->onStyleClick = [this] { picker.setSlot (slot); picker.setVisible (true); picker.toFront (false); };
    addChildComponent (*panel);
    scPanel = std::make_unique<SidechainPanel> (processor, slot, knobLook);
    addChildComponent (*scPanel);
    panel->setVisible (! sidechain);
    scPanel->setVisible (sidechain);
    picker.toFront (false);
    resized();
}

void OneCompEditor::setSidechain (bool on)
{
    sidechain = on;
    display.setVisible (! on); scView.setVisible (on);
    if (panel != nullptr) panel->setVisible (! on);
    if (scPanel != nullptr) scPanel->setVisible (on);
    if (auto* c = dynamic_cast<PillButton*> (findChildWithID ("sc"))) { c->on = on; c->repaint(); }
}

void OneCompEditor::setAdvanced (bool on)
{
    advanced = on;
    if (panel != nullptr) { panel->advanced = on; panel->resized(); panel->repaint(); }
    if (auto* c = dynamic_cast<PillButton*> (findChildWithID ("adv"))) { c->on = on; c->repaint(); }
}

void OneCompEditor::timerCallback()
{
    if (onirique::look::changedSince (themeSeen) && bar.onThemeChanged) bar.onThemeChanged();
    const int n = processor.moduleCount();
    if (n != lastCount || slot >= n) { lastCount = n; if (slot >= n) select (n - 1); chain.repaint(); }
    // mètres globaux
    meterInShown = std::max (processor.meterIn.load(), meterInShown - 1.5f);
    meterOutShown = std::max (processor.meterOut.load(), meterOutShown - 1.5f);
    repaint (R (layout::footer.getRight() - 240, layout::footer.getY(), 240, layout::footer.getHeight()).transformedBy (juce::AffineTransform::scale (scale())).toNearestInt());
}

//==============================================================================
void OneCompEditor::paint (juce::Graphics& g)
{
    if (background.isValid()) g.drawImage (background, getLocalBounds().toFloat());
    else g.fillAll (ui::ink);
    const float s = scale();
    g.addTransform (juce::AffineTransform::scale (s));
    // les mètres globaux (crête, dBFS)
    const auto f = layout::footer;
    auto meter = [&] (float x, const char* name, float db)
    {
        const auto r = R (x, f.getY() + 14, 96, 8);
        g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillRoundedRectangle (r, 4);
        g.setColour (db > -0.1f ? onirique::look::emberPink : ui::bone.withAlpha (0.85f));
        g.fillRoundedRectangle (r.withWidth (r.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f)), 4);
        ui::text (g, name, R (x, f.getY() + 26, 40, 12), ui::font (ui::Face::body, 8.5f, 0.16f), ui::dim, juce::Justification::centredLeft);
        ui::text (g, db <= -59.0f ? juce::String ("-inf") : juce::String (db, 1), R (x + 40, f.getY() + 26, 56, 12), ui::font (ui::Face::mono, 9.5f), ui::bone,
                  juce::Justification::centredRight);
    };
    meter (f.getRight() - 216, "IN", meterInShown);
    meter (f.getRight() - 108, "OUT", meterOutShown);
    ui::text (g, "OVERSAMPLING", R (f.getX() + 14, f.getY(), 110, f.getHeight()), ui::font (ui::Face::body, 9, 0.16f), ui::haze, juce::Justification::centredLeft);
    ui::text (g, "LOOKAHEAD MAX", R (f.getX() + 452, f.getY(), 120, f.getHeight()), ui::font (ui::Face::body, 9, 0.16f), ui::haze, juce::Justification::centredLeft);
}

void OneCompEditor::paintTitle (juce::Graphics& g, juce::Rectangle<float> area)
{
    ui::text (g, "ONIRIQUE", area.withHeight (area.getHeight() * 0.42f), ui::font (ui::Face::display, area.getHeight() * 0.26f, 0.22f), ui::bone,
              juce::Justification::bottomLeft);
    ui::text (g, "ONECOMP", area.withTrimmedTop (area.getHeight() * 0.40f), ui::font (ui::Face::display, area.getHeight() * 0.50f, 0.06f),
              onirique::look::ember, juce::Justification::topLeft);
}

void OneCompEditor::renderBackground()
{
    const float k = juce::jmax (1.0f, (float) juce::Component::getApproximateScaleFactorForComponent (this));
    background = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * k)), juce::jmax (1, juce::roundToInt ((float) getHeight() * k)), true);
    juce::Graphics g (background);
    g.drawImageAt (onirique::da::backdrop (background.getWidth(), background.getHeight(), scale() * k), 0, 0);
    g.addTransform (juce::AffineTransform::scale (scale() * k));
    // le bas : la bande des réglages globaux
    onirique::da::glass (g, layout::footer, 12.0f, 1.0f);
}

void OneCompEditor::resized()
{
    const float s = scale();
    auto place = [s] (juce::Component& c, R r) { c.setBounds (R (r.getX() * s, r.getY() * s, r.getWidth() * s, r.getHeight() * s).toNearestInt()); };
    place (chain, layout::chain); chain.setScale (s);
    place (display, layout::display); display.setScale (s);
    place (scView, layout::display); scView.setScale (s);
    place (picker, layout::display.withHeight (layout::display.getHeight() + 60)); picker.setScale (s);
    if (panel != nullptr) { place (*panel, layout::panel); panel->setScale (s); }
    if (scPanel != nullptr) { place (*scPanel, layout::panel); scPanel->setScale (s); }
    if (auto* c = dynamic_cast<PillButton*> (findChildWithID ("sc"))) { c->u = s; place (*c, R (layout::pills.getX(), layout::pills.getY() + 5, 124, 30)); }
    if (auto* c = dynamic_cast<PillButton*> (findChildWithID ("adv"))) { c->u = s; place (*c, R (layout::pills.getX() + 134, layout::pills.getY() + 5, 130, 30)); }
    const auto f = layout::footer;
    place (oversampling, R (f.getX() + 118, f.getY() + 10, 320, 28)); oversampling.setScale (s);
    place (lookaheadMax, R (f.getX() + 566, f.getY() + 10, 270, 28)); lookaheadMax.setScale (s);
    place (gIn, R (f.getX() + 852, f.getY() + 8, 84, 32)); gIn.u = s;
    place (gOut, R (f.getX() + 944, f.getY() + 8, 84, 32)); gOut.u = s;
#if SOLO_LICENCE
    const int pillW = licenseOverlay != nullptr ? licenseOverlay->pillWidth() : 0;
#else
    const int pillW = 0;
#endif
    bar.setPillWidth (pillW);
    bar.place (s, getLocalBounds());
#if SOLO_LICENCE
    if (licenseOverlay != nullptr) licenseOverlay->fit (getLocalBounds(), s, bar.getPillArea(), juce::Justification::centredRight);
#endif
    renderBackground();
    if (sizeReady) onirique::window::remember (processor.apvts.state, getWidth(), getHeight());
}
