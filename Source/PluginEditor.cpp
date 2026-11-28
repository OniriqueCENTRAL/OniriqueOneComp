#include "PluginEditor.h"
#include "OniriqueWindowSize.h"
#include "BinaryData.h"

namespace
{
const juce::String pluginName = SOLO_NAME;
using R = juce::Rectangle<float>;
using ui::fr;

/** placer un composant en points (× u) */
void put (juce::Component& c, float u, float x, float y, float w, float h) { c.setBounds (R (x * u, y * u, w * u, h * u).toNearestInt()); }

namespace layout
{
const R undo { 16, 60, 34, 34 }, redo { 52, 60, 34, 34 };
const R chain { 100, 56, 1164, 42 };
constexpr float displayX = 16, displayY = 106, displayW = 1248, displayBottom = 814;
constexpr float controlsH = 262;
/** SIDE CHAIN ouvert : la fenêtre grandit vers le bas (comme un Pro-C), l'écran garde sa taille */
constexpr float scExtra = 258;
const R sidechain { 16, 822, 1248, 248 };
inline R footer (bool open) { return { 16, 824 + (open ? scExtra : 0.0f), 1248, 44 }; }
}

/** le STYLE, au centre comme sur un Pro-C : la famille en petit, le nom en grand ; un clic ouvre le sélecteur */
class StyleButton : public juce::Component, public juce::SettableTooltipClient
{
public:
    StyleButton (OneCompProcessor& pr, int s) : p (pr), slot (s) { setMouseCursor (juce::MouseCursor::PointingHandCursor); setRepaintsOnMouseActivity (true); }
    std::function<void()> onClick;
    float u = 1.0f;
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (1.0f);
        onirique::da::glass (g, r, r.getHeight() * 0.5f, u, false);
        onirique::da::seg (g, r, 0.3f, isMouseOver() ? 1.0f : 0.0f, u, r.getHeight() * 0.5f);
        const auto& st = onecomp::styles()[(size_t) juce::jlimit (0, (int) onecomp::styles().size() - 1, (int) p.value (params::id (slot, "style")))];
        ui::text (g, st.family, R (r.getX(), r.getY() + 5 * u, r.getWidth(), 11 * u), ui::font (ui::Face::body, 8 * u, 0.22f), onirique::look::emberPink);
        ui::text (g, st.name, R (r.getX() + 10 * u, r.getY() + 16 * u, r.getWidth() - 20 * u, r.getHeight() - 20 * u), ui::font (ui::Face::display, 13 * u, 0.05f), ui::bone);
    }
    void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition()) && onClick) onClick(); }
private:
    OneCompProcessor& p;
    int slot;
};
} // namespace

//==============================================================================
/** Les commandes du module choisi, posées en bas de l'écran (transparentes : l'écran reste cliquable entre elles). */
class ModulePanel : public juce::Component, private juce::Timer
{
public:
    ModulePanel (OneCompProcessor& pr, int s, ui::KnobLook& look)
        : p (pr), slot (s), style (pr, s),
          thr (pr.param (params::id (s, "thr")), "THRESHOLD", look, false, &pr.param (params::id (s, "autoThr"))),
          ratio (pr.param (params::id (s, "ratio")), "RATIO", look),
          attack (pr.param (params::id (s, "attack")), "ATTACK", look),
          release (pr.param (params::id (s, "release")), "RELEASE", look, false, &pr.param (params::id (s, "autoRel"))),
          out (pr.param (params::id (s, "out")), "GAIN", look, true, &pr.param (params::id (s, "autoGain"))),
          mix (pr.param (params::id (s, "mix")), "MIX", look),
          input (pr.param (params::id (s, "in")), "INPUT", look, true),
          branch (pr.param (params::id (s, "branch")), "BRANCH", look, true),
          knee (pr.param (params::id (s, "knee")), "KNEE"), range (pr.param (params::id (s, "range")), "RANGE"),
          lookahead (pr.param (params::id (s, "lookahead")), "LOOKAHEAD"), hold (pr.param (params::id (s, "hold")), "HOLD"),
          audition (pr.param (params::id (s, "audition"))),
          character ("CHARACTER", ui::TextButton::Kind::pill), scToggle ("SIDE CHAIN", ui::TextButton::Kind::chevron)
    {
        setInterceptsMouseClicks (false, true);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &style, &thr, &ratio, &attack, &release, &out, &mix, &input, &branch,
                                                                            &knee, &range, &lookahead, &hold, &audition, &character, &scToggle })
            addAndMakeVisible (c);
        style.setTooltip (fr ("STYLE : le circuit de compression (FET, OPTICAL, VCA, TUBE, MODERN). Un clic ouvre la liste ; chaque style "
                              "prend ses réglages d'origine."));
        thr.setTip (fr ("THRESHOLD : le niveau à partir duquel la compression commence (aussi en glissant le trait du seuil ou dans la "
                        "courbe). AUTO : la même compression quel que soit le niveau d'entrée."));
        ratio.setTip (fr ("RATIO : combien la compression serre au-dessus du seuil (oo = limiteur). F76 : 4, 8, 12, 20 et ALL au bout ; "
                          "L2A : de COMPRESS à LIMIT ; UPWARD : de combien le son faible remonte."));
        attack.setTip (fr ("ATTACK : la vitesse de prise. F76 et L2A : sur la valeur d'origine du style, leurs temps exacts."));
        release.setTip (fr ("RELEASE : la vitesse de relâchement (L2A : la cellule et sa mémoire suivent ensemble). AUTO : le relâchement "
                            "suit la musique."));
        out.setTip (fr ("GAIN : le niveau de sortie du module. AUTO : rattrape le volume perdu, sans à-coups."));
        mix.setTip (fr ("MIX : le son direct mêlé au son compressé (compression parallèle), en phase ; au-delà de 100 %, l'effet est accentué."));
        input.setTip (fr ("INPUT : le niveau qui entre dans le module (F76 : on pousse dans l'étage, comme l'INPUT de l'appareil)."));
        branch.setTip (fr ("BRANCH : le niveau de ce module dans un groupe parallèle (clic droit sur l'onglet : en parallèle)."));
        knee.setTooltip (fr ("KNEE : la douceur de l'entrée en compression (0 = franc). F76, L2A et TUBE gardent le genou de leur circuit."));
        range.setTooltip (fr ("RANGE : la réduction (ou la remontée) maximale."));
        lookahead.setTooltip (fr ("LOOKAHEAD : le détecteur voit le son en avance (jusqu'au Lookahead max réglé en bas)."));
        hold.setTooltip (fr ("HOLD : la réduction est tenue ce temps-là avant de se relâcher."));
        audition.setTooltip (fr ("AUDITION : écouter ce qu'entend le détecteur (la clé, après l'EQ de détection)."));
        character.setTooltip (fr ("CHARACTER : une saturation (TUBE, DIODE, BRIGHT, VINTAGE) avant ou après la compression."));
        scToggle.setTooltip (fr ("SIDE CHAIN : la source qui déclenche ce module, son niveau, la stéréo et l'EQ de détection."));
        character.sub = [this] { const int c = juce::roundToInt (p.value (params::id (slot, "char"))); return c > 0 ? params::charNames[c] : juce::String ("OFF"); };
        style.onClick = [this] { if (onStyleClick) onStyleClick(); };
        character.onClick = [this] { if (onCharacterClick) onCharacterClick(); };
        scToggle.onClick = [this] { if (onSidechainClick) onSidechainClick(); };
        // THRESHOLD ↔ DRIVE : 1 dB de seuil = 2,5 % de drive dans l'autre sens
        lastThr = p.value (params::id (slot, "thr"));
        auto base = thr.slider.onValueChange;
        thr.slider.onValueChange = [this, base]
        {
            if (base) base();
            const float t = p.value (params::id (slot, "thr"));
            if (p.value (params::id (slot, "link")) > 0.5f && p.value (params::id (slot, "char")) > 0.5f)
                ui::setParam (p.param (params::id (slot, "drive")), juce::jlimit (0.0f, 100.0f, p.value (params::id (slot, "drive")) - 2.5f * (t - lastThr)));
            lastThr = t;
        };
        startTimerHz (10);
    }

    std::function<void()> onStyleClick, onCharacterClick, onSidechainClick;
    void setSidechainOpen (bool on) { scToggle.on = on; scToggle.repaint(); }
    void setCharacterOpen (bool on) { charOpen = on; }
    /** le centre du bouton CHARACTER (points, dans ce panneau) */
    static constexpr float charX = 502, charY = 86, charW = 160;

    void setScale (float s)
    {
        u = s;
        for (auto* d : { &thr, &ratio, &attack, &release, &out, &mix, &input, &branch }) d->setScale (s);
        for (auto* a : { &knee, &range, &lookahead, &hold }) a->setScale (s);
        style.u = s; audition.u = s; character.u = s; scToggle.u = s;
        resized();
    }

    void resized() override
    {
        auto bigAt = [this] (ui::Dial& d, float cx) { put (d, u, cx - 70, 4, 140, 140); };
        // symétrique autour du STYLE (centre 582 de la bande de 1164 points) : INPUT / GAIN, THRESHOLD / RELEASE, RATIO / ATTACK
        bigAt (thr, 240); bigAt (ratio, 410); bigAt (attack, 754); bigAt (release, 924);
        put (input, u, 82 - 52, 10, 104, 94); put (branch, u, 82 - 52, 138, 104, 94);
        put (out, u, 1082 - 55, 10, 110, 94); put (mix, u, 1082 - 55, 138, 110, 94);
        auto arcAt = [this] (ui::ArcSlider& a, float cx) { put (a, u, cx - 72, 160, 144, 56); };
        arcAt (knee, 240); arcAt (range, 410); arcAt (lookahead, 754); arcAt (hold, 924);
        put (audition, u, 240 - 74, 2, 26, 26);
        put (style, u, 502, 26, 160, 50);
        put (character, u, charX, charY, charW, 26);
        put (scToggle, u, 482, 226, 200, 28);
    }

private:
    void timerCallback() override
    {
        // un réglage sans effet pour ce style ou cette place s'efface (genou du circuit, module en série…)
        const auto& st = onecomp::styles()[(size_t) juce::jlimit (0, (int) onecomp::styles().size() - 1, (int) p.value (params::id (slot, "style")))];
        knee.setEnabled (st.usesKnee);
        const bool par = slot > 0 && p.value (params::id (slot, "parallel")) > 0.5f;
        branch.setAlpha (par ? 1.0f : 0.4f);
        const bool charOn = p.value (params::id (slot, "char")) > 0.5f;
        if (character.on != (charOn || charOpen)) { character.on = charOn || charOpen; }
        character.repaint();
        style.repaint();
    }
    OneCompProcessor& p;
    int slot;
    StyleButton style;
    ui::Dial thr, ratio, attack, release, out, mix, input, branch;
    ui::ArcSlider knee, range, lookahead, hold;
    ui::HeadphoneToggle audition;
    ui::TextButton character, scToggle;
    float u = 1.0f, lastThr = 0.0f;
    bool charOpen = false;
};

//==============================================================================
/** La fenêtre CHARACTER, posée au-dessus de son bouton : le circuit, DRIVE, HARMONICS, PRE / POST, le lien avec le
    seuil, et la saturation en direct. */
class CharacterPop : public juce::Component, private juce::Timer
{
public:
    static constexpr float W = 400, H = 252;
    CharacterPop (OneCompProcessor& pr, int s, ui::KnobLook& look)
        : p (pr), slot (s),
          mode (pr.param (params::id (s, "char")), params::charNames),
          drive (pr.param (params::id (s, "drive")), "DRIVE", look), harm (pr.param (params::id (s, "harm")), "HARMONICS", look),
          post (pr.param (params::id (s, "charPost")), { "PRE", "POST" }),
          link (pr.param (params::id (s, "link")), fr ("THR ↔ DRIVE"))
    {
        for (juce::Component* c : std::initializer_list<juce::Component*> { &mode, &drive, &harm, &post, &link }) addAndMakeVisible (c);
        mode.setTooltip (fr ("Le circuit qui colore le son : TUBE (triode), DIODE (écrêtage dur), BRIGHT (brillance), VINTAGE (transfo et étage)."));
        drive.setTip (fr ("DRIVE : la quantité de saturation (le niveau reste le même)."));
        harm.setTip (fr ("HARMONICS : la part du son coloré (parallèle)."));
        post.setTooltip (fr ("PRE : la saturation avant la compression (le détecteur l'entend). POST : après."));
        link.setTooltip (fr ("THR ↔ DRIVE : baisser le seuil diminue la saturation, et inversement : on échange compression contre couleur."));
        startTimerHz (20);
    }
    void setScale (float s) { u = s; mode.setScale (s); drive.setScale (s); harm.setScale (s); post.setScale (s); link.setScale (s); resized(); repaint(); }
    void resized() override
    {
        put (mode, u, 16, 40, 368, 28);
        put (drive, u, 26, 80, 112, 124); put (harm, u, 146, 80, 112, 124);
        put (post, u, 268, 96, 116, 28); put (link, u, 268, 138, 116, 28);
    }
    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat();
        onirique::da::softGlowRect (g, b.reduced (4 * u), 12 * u, juce::Colours::black.withAlpha (0.7f), 18 * u, 6 * u);
        g.setColour (onirique::da::night); g.fillRoundedRectangle (b, 12 * u);
        g.setGradientFill (juce::ColourGradient (onirique::look::emberDeep.withAlpha (0.3f), 0, 0, onirique::da::night.withAlpha (0.0f), 0, b.getHeight() * 0.7f, false));
        g.fillRoundedRectangle (b, 12 * u);
        g.setColour (ui::accent.withAlpha (0.5f)); g.drawRoundedRectangle (b.reduced (0.5f), 12 * u, 1.0f);
        ui::text (g, "CHARACTER", R (16 * u, 10 * u, 200 * u, 22 * u), ui::font (ui::Face::display, 11 * u, 0.16f), ui::bone, juce::Justification::centredLeft);
        const bool on = p.value (params::id (slot, "char")) > 0.5f;
        const auto m = R (16 * u, 228 * u, 368 * u, 6 * u);
        ui::text (g, "SATURATION", R (m.getX(), m.getY() - 15 * u, 120 * u, 12 * u), ui::font (ui::Face::body, 8.5f * u, 0.16f), ui::dim, juce::Justification::centredLeft);
        g.setColour (juce::Colours::black.withAlpha (0.5f)); g.fillRoundedRectangle (m, 3 * u);
        g.setColour (onirique::look::emberPink); g.fillRoundedRectangle (m.withWidth (m.getWidth() * juce::jlimit (0.0f, 1.0f, (satDb + 60.0f) / 50.0f)), 3 * u);
        (void) on;
    }
private:
    void timerCallback() override
    {
        const bool on = p.value (params::id (slot, "char")) > 0.5f;
        for (juce::Component* c : std::initializer_list<juce::Component*> { &drive, &harm, &post, &link }) c->setAlpha (on ? 1.0f : 0.4f);
        satDb = on ? p.module (slot).saturationDb() : -120.0f;
        repaint (R (0, 200 * u, W * u, 52 * u).toNearestInt());
    }
    OneCompProcessor& p;
    int slot;
    ui::Segments mode;
    ui::Dial drive, harm;
    ui::Segments post;
    ui::Switch link;
    float u = 1.0f, satDb = -120.0f;
};

//==============================================================================
/** Le SIDE CHAIN du module choisi : à gauche, la source, le niveau, la stéréo ; à droite (vue à part, dessous),
    l'EQ de détection sur le spectre de la clé, et la bande choisie, posée en bas de l'EQ. */
class SidechainPanel : public juce::Component, private juce::Timer
{
public:
    SidechainPanel (OneCompProcessor& pr, int s, ui::KnobLook& look)
        : p (pr), slot (s),
          source (pr.param (params::id (s, "scSrc")), params::sourceNames),
          level (pr.param (params::id (s, "scLevel")), "LEVEL", look, true),
          stLink (pr.param (params::id (s, "stLink")), "STEREO LINK", look),
          stMode (pr.param (params::id (s, "stMode")), "STEREO"),
          audition (pr.param (params::id (s, "audition")), "AUDITION"),
          styleDet (pr.param (params::id (s, "styleDet")), "STYLE FILTER"),
          sync (pr.param (params::id (s, "sync")), "SYNC"),
          syncOff (pr.param (params::id (s, "syncOff")), "OFFSET"), syncLen (pr.param (params::id (s, "syncLen")), "LENGTH")
    {
        setInterceptsMouseClicks (false, true);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &source, &level, &stLink, &stMode, &audition, &styleDet, &sync, &syncOff, &syncLen })
            addAndMakeVisible (c);
        source.setTooltip (fr ("SOURCE : ce qui déclenche ce module. INTERNAL : son propre son ; EXTERNAL : l'entrée sidechain du DAW ; "
                               "MIDI : une note tenue ; TEMPO : une impulsion calée sur le tempo."));
        level.setTip (fr ("LEVEL : le niveau du signal de détection (sans toucher au son)."));
        stLink.setTip (fr ("STEREO LINK : 100 % = les deux canaux compressés ensemble ; 0 % = chacun le sien."));
        stMode.setTooltip (fr ("STEREO : traiter gauche et droite, le milieu seul, les côtés seuls, ou déclencher par l'un pour compresser l'autre."));
        audition.setTooltip (fr ("AUDITION : écouter exactement ce qu'entend le détecteur (après l'EQ de détection)."));
        styleDet.setTooltip (fr ("STYLE FILTER : le filtre de détection propre au style (F76 : sans graves ; L2A : sensible à la présence). "
                                 "À couper pour n'écouter que ton EQ de détection."));
        sync.setTooltip (fr ("SYNC : la période de l'impulsion (TEMPO)."));
        syncOff.setTooltip (fr ("OFFSET : le décalage de l'impulsion dans la période."));
        syncLen.setTooltip (fr ("LENGTH : la durée de l'impulsion, en part de la période."));
        startTimerHz (8);
    }
    static constexpr float leftW = 384;
    void setScale (float s)
    {
        u = s;
        level.setScale (s); stLink.setScale (s);
        source.setScale (s); stMode.setScale (s); audition.setScale (s); styleDet.setScale (s);
        sync.u = s; syncOff.u = s; syncLen.u = s;
        if (band != nullptr) band->setScale (s);
        resized();
    }
    void showBand (int b)
    {
        if (b == shownBand) return;
        shownBand = b;
        band.reset();
        if (b >= 0) { band = std::make_unique<BandEditor> (p, slot, b); addAndMakeVisible (*band); band->setScale (u); }
        resized(); repaint();
    }
    void resized() override
    {
        put (source, u, 16, 34, 352, 26);
        put (level, u, 16, 68, 100, 102); put (stLink, u, 124, 68, 100, 102);
        put (stMode, u, 236, 86, 132, 46);
        put (audition, u, 16, 178, 172, 26); put (styleDet, u, 196, 178, 172, 26);
        put (sync, u, 10, 212, 120, 28); put (syncOff, u, 132, 212, 118, 28); put (syncLen, u, 252, 212, 124, 28);
        if (band != nullptr) put (*band, u, leftW + 20, 248 - 58, 1248 - leftW - 32, 48);
    }
    void paint (juce::Graphics& g) override
    {
        const auto box = R (0, 0, leftW * u, (float) getHeight());
        onirique::da::glass (g, box, 12 * u, u);
        ui::text (g, "SIDE CHAIN", R (16 * u, 8 * u, 200 * u, 22 * u), ui::font (ui::Face::display, 11 * u, 0.16f), ui::bone, juce::Justification::centredLeft);
        if (! tempo)
            ui::text (g, fr ("TEMPO : une impulsion calée sur le morceau"), R (16 * u, 212 * u, 352 * u, 28 * u), ui::font (ui::Face::body, 9.5f * u, 0.06f),
                      ui::dim, juce::Justification::centredLeft);
    }

private:
    /** la bande choisie : ON, TYPE, PENTE, PLACE, SOLO, FRÉQUENCE, GAIN, Q */
    class BandEditor : public juce::Component
    {
    public:
        BandEditor (OneCompProcessor& pr, int s, int b)
            : num (b), on (pr.param (params::band (s, b, "on")), "ON"), type (pr.param (params::band (s, b, "type")), {}),
              slope (pr.param (params::band (s, b, "slope")), "SLOPE"), place (pr.param (params::band (s, b, "place")), params::placeNames),
              solo (pr.param (params::band (s, b, "solo")), "SOLO"),
              freq (pr.param (params::band (s, b, "freq")), "FREQ"), gain (pr.param (params::band (s, b, "gain")), "GAIN"),
              q (pr.param (params::band (s, b, "q")), "Q")
        {
            for (juce::Component* c : std::initializer_list<juce::Component*> { &on, &type, &slope, &place, &solo, &freq, &gain, &q }) addAndMakeVisible (c);
            solo.setTooltip (fr ("SOLO : la clé n'est plus que la zone de cette bande (avec AUDITION, on l'entend)."));
            place.setTooltip (fr ("Où la bande filtre la clé : les deux canaux, le milieu seul, ou les côtés seuls."));
            slope.setTooltip (fr ("SLOPE : la pente des coupe-bas et coupe-haut, en dB par octave."));
        }
        void setScale (float s) { u = s; on.setScale (s); solo.setScale (s); type.setScale (s); place.setScale (s); slope.u = s; freq.u = s; gain.u = s; q.u = s; resized(); repaint(); }
        void resized() override
        {
            put (on, u, 62, 11, 54, 26); put (type, u, 122, 11, 112, 26); put (slope, u, 238, 10, 100, 28);
            put (place, u, 344, 11, 168, 26); put (solo, u, 518, 11, 60, 26);
            put (freq, u, 584, 10, 96, 28); put (gain, u, 682, 10, 96, 28); put (q, u, 780, 10, 56, 28);
        }
        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            g.setColour (onirique::da::night.withAlpha (0.88f)); g.fillRoundedRectangle (b, 10 * u);
            g.setColour (ui::accent.withAlpha (0.45f)); g.drawRoundedRectangle (b.reduced (0.5f), 10 * u, 1.0f);
            ui::text (g, "BAND " + juce::String (num + 1), R (10 * u, 0, 52 * u, b.getHeight()), ui::font (ui::Face::display, 10 * u, 0.1f), onirique::look::emberPink,
                      juce::Justification::centredLeft);
        }
    private:
        int num;
        ui::Switch on;
        ui::ChoiceButton type;
        ui::FooterChoice slope;
        ui::Segments place;
        ui::Switch solo;
        ui::ValueBox freq, gain, q;
        float u = 1.0f;
    };

    void timerCallback() override
    {
        const bool t = juce::roundToInt (p.value (params::id (slot, "scSrc"))) == 3;
        if (t != tempo) { tempo = t; for (juce::Component* c : std::initializer_list<juce::Component*> { &sync, &syncOff, &syncLen }) c->setVisible (tempo); repaint(); }
    }

    OneCompProcessor& p;
    int slot, shownBand = -2;
    ui::Segments source;
    ui::Dial level, stLink;
    ui::ChoiceButton stMode;
    ui::Switch audition, styleDet;
    ui::FooterChoice sync;
    ui::ValueBox syncOff, syncLen;
    std::unique_ptr<BandEditor> band;
    bool tempo = true;
    float u = 1.0f;
};

//==============================================================================
OneCompEditor::OneCompEditor (OneCompProcessor& proc)
    : AudioProcessorEditor (proc), processor (proc),
      bar (proc.presets, proc.apvts, "ONECOMP", {}, baseWidth, baseWidth),
      chain (proc), display (proc), scView (proc), picker (proc),
      oversampling (proc.param (params::oversampling), "Oversampling"),
      lookaheadMax (proc.param (params::lookaheadMax), "Lookahead max"),
      gIn (proc.param (params::inGain), "IN"), gOut (proc.param (params::outGain), "OUT")
{
    onirique::look::load();
    setLookAndFeel (&menuLook);
    bar.onThemeChanged = [this]
    {
        renderBackground();
        std::function<void (juce::Component&)> all = [&all] (juce::Component& k) { k.repaint(); for (auto* ch : k.getChildren()) all (*ch); };
        all (*this);
    };
    bar.setBrand (300, [this] (juce::Graphics& g, juce::Rectangle<float> area) { paintTitle (g, area); });

    for (juce::Component* c : std::initializer_list<juce::Component*> { &undoBtn, &redoBtn, &chain, &display, &scView, &oversampling, &lookaheadMax, &gIn, &gOut })
        addAndMakeVisible (c);
    scView.setVisible (false);
    addChildComponent (scrim);
    addChildComponent (picker);
    undoBtn.setTooltip (fr ("Annuler le dernier réglage."));
    redoBtn.setTooltip (fr ("Rétablir le réglage annulé."));
    undoBtn.onClick = [this] { processor.undo.undo(); };
    redoBtn.onClick = [this] { processor.undo.redo(); };
    oversampling.setTooltip (fr ("OVERSAMPLING : toute la chaîne tourne plus vite (moins de repliement dans les saturations). F76 et L2A "
                                 "sonnent comme les originaux en 2x. La latence est déclarée au DAW."));
    lookaheadMax.setTooltip (fr ("LOOKAHEAD MAX : l'avance maximale du détecteur, pour tous les modules. 0 = aucune latence ajoutée."));
    gIn.setTooltip (fr ("IN : le niveau qui entre dans la chaîne (glisser ; double-clic : 0 dB)."));
    gOut.setTooltip (fr ("OUT : le niveau de sortie de la chaîne (glisser ; double-clic : 0 dB)."));

    chain.onSelect = [this] (int s) { select (s); };
    picker.onClose = [this] { showPicker (false); };
    scrim.onClick = [this] { showPicker (false); showCharacter (false); };
    scView.onBandSelected = [this] (int b) { if (scPanel != nullptr) scPanel->showBand (b); };

    // la barre en dernier : la feuille de ses panneaux (navigateur, menu ⋯) passe au-dessus de toute la façade
    addAndMakeVisible (bar);
    select (0);

#if SOLO_LICENCE
    licenseOverlay = std::make_unique<onirique::license::Overlay> (pluginName, processor.license);
    addAndMakeVisible (*licenseOverlay);
   #if ONIRIQUE_UI_TEST
    if (juce::SystemStats::getEnvironmentVariable ("ONIRIQUE_UI_TEST", {}).contains ("nolicense"))
        licenseOverlay->setVisible (false);
   #endif
#endif

    const int minW = juce::roundToInt (baseWidth * 0.6f), maxW = baseWidth * 2;
    const auto size = onirique::window::openingSize (processor.apvts.state, pluginName, { 1100, heightFor (1100) },
                                                     { minW, heightFor (minW) }, { maxW, heightFor (maxW) });
    setResizable (true, true);
    applySizeLimits();
    setSize (size.x, heightFor (size.x));
    sizeReady = true;
    onirique::window::remember (processor.apvts.state, getWidth(), getHeight());
    addMouseListener (this, true);   // chaque clic ouvre une nouvelle étape d'annulation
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
        if (t.contains ("sidechain")) { setSidechain (true); if (t.contains ("band")) { scView.setSlot (slot); if (scPanel != nullptr) scPanel->showBand (0); } }
        if (t.contains ("picker")) showPicker (true);
        if (t.contains ("character")) showCharacter (true);
        if (t.contains ("addmenu"))
            juce::Timer::callAfterDelay (1500, [safe = juce::Component::SafePointer<OneCompEditor> (this)] { if (safe != nullptr) safe->chain.openAddMenu(); });
        else if (t.contains ("menu"))
            juce::Timer::callAfterDelay (1500, [safe = juce::Component::SafePointer<OneCompEditor> (this)] { if (safe != nullptr) safe->bar.openMenu(); });
    }
#endif
}

OneCompEditor::~OneCompEditor()
{
    stopTimer();
    removeMouseListener (this);
    juce::PopupMenu::dismissAllActiveMenus();
    panel.reset(); scPanel.reset(); charPop.reset();
    setLookAndFeel (nullptr);
    onirique::window::rememberOnThisComputer (pluginName, getWidth(), getHeight());
}

void OneCompEditor::mouseDown (const juce::MouseEvent&) { processor.undo.beginNewTransaction(); }

juce::Rectangle<float> OneCompEditor::displayArea() const
{
    return { layout::displayX, layout::displayY, layout::displayW, layout::displayBottom - layout::displayY };
}

juce::Rectangle<float> OneCompEditor::controlsArea() const
{
    const auto d = displayArea();
    return { d.getX(), d.getBottom() - layout::controlsH - 4, d.getWidth() - ui::Display::meterW, layout::controlsH };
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
    const bool charWasOpen = charPop != nullptr && charPop->isVisible();
    panel = std::make_unique<ModulePanel> (processor, slot, knobLook);
    panel->onStyleClick = [this] { showPicker (! picker.isVisible()); };
    panel->onCharacterClick = [this] { showCharacter (charPop == nullptr || ! charPop->isVisible()); };
    panel->onSidechainClick = [this] { setSidechain (! sidechain); };
    panel->setSidechainOpen (sidechain);
    addAndMakeVisible (*panel);
    scPanel = std::make_unique<SidechainPanel> (processor, slot, knobLook);
    addChildComponent (*scPanel);
    scPanel->setVisible (sidechain);
    charPop = std::make_unique<CharacterPop> (processor, slot, knobLook);
    addChildComponent (*charPop);
    charPop->setVisible (charWasOpen);
    panel->setCharacterOpen (charWasOpen);
    layoutAll();
    raiseOverlays();
}

void OneCompEditor::raiseOverlays()
{
    // l'ordre de bas en haut : la façade, le voile, le sélecteur de style et CHARACTER, la barre (et ses panneaux), la licence
    if (scrim.isVisible()) scrim.toFront (false);
    if (picker.isVisible()) picker.toFront (false);
    if (charPop != nullptr && charPop->isVisible()) charPop->toFront (false);
    bar.toFront (false);
#if SOLO_LICENCE
    if (licenseOverlay != nullptr) licenseOverlay->toFront (false);
#endif
}

int OneCompEditor::heightFor (int w) const
{
    return juce::roundToInt ((float) w * ((float) baseHeight + (sidechain ? layout::scExtra : 0.0f)) / (float) baseWidth);
}

void OneCompEditor::applySizeLimits()
{
    const int minW = juce::roundToInt (baseWidth * 0.6f), maxW = baseWidth * 2;
    setResizeLimits (minW, heightFor (minW), maxW, heightFor (maxW));
    getConstrainer()->setFixedAspectRatio ((double) baseWidth / ((double) baseHeight + (sidechain ? layout::scExtra : 0.0)));
}

void OneCompEditor::setSidechain (bool on)
{
    if (sidechain != on && sizeReady)
    {
        sidechain = on;
        applySizeLimits();
        setSize (getWidth(), heightFor (getWidth()));   // la fenêtre grandit (ou rapetisse) vers le bas
    }
    sidechain = on;
    scView.setVisible (on);
    if (scPanel != nullptr) scPanel->setVisible (on);
    if (panel != nullptr) panel->setSidechainOpen (on);
    showCharacter (false);
    layoutAll();
}

void OneCompEditor::showCharacter (bool on)
{
    if (charPop == nullptr) return;
    if (on) showPicker (false);
    charPop->setVisible (on);
    if (panel != nullptr) panel->setCharacterOpen (on);
    scrim.setVisible (on || picker.isVisible());
    raiseOverlays();
}

void OneCompEditor::showPicker (bool on)
{
    if (on && charPop != nullptr) { charPop->setVisible (false); if (panel != nullptr) panel->setCharacterOpen (false); }
    picker.setSlot (slot);
    picker.setVisible (on);
    scrim.setVisible (on || (charPop != nullptr && charPop->isVisible()));
    raiseOverlays();
}

void OneCompEditor::timerCallback()
{
    if (onirique::look::changedSince (themeSeen) && bar.onThemeChanged) bar.onThemeChanged();
    const int n = processor.moduleCount();
    if (n != lastCount || slot >= n) { lastCount = n; if (slot >= n) select (n - 1); chain.repaint(); }
    const bool cu = processor.undo.canUndo(), cr = processor.undo.canRedo();
    if (undoBtn.enabled != cu) { undoBtn.enabled = cu; undoBtn.repaint(); }
    if (redoBtn.enabled != cr) { redoBtn.enabled = cr; redoBtn.repaint(); }
}

//==============================================================================
void OneCompEditor::paint (juce::Graphics& g)
{
    if (background.isValid()) g.drawImage (background, getLocalBounds().toFloat());
    else g.fillAll (ui::ink);
    const float s = scale();
    g.addTransform (juce::AffineTransform::scale (s));
    const auto f = layout::footer (sidechain);
    const int solo = juce::roundToInt (processor.value (params::solo)) - 1;
    if (solo >= 0)
        ui::text (g, "SOLO  ·  " + juce::String (solo + 1), R (f.getCentreX() - 100, f.getY(), 200, f.getHeight()), ui::font (ui::Face::body, 10, 0.18f),
                  onirique::look::emberPink);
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
    onirique::da::glass (g, layout::footer (sidechain), 10.0f, 1.0f);
}

void OneCompEditor::layoutAll()
{
    const float s = scale();
    auto place = [s] (juce::Component& c, R r) { c.setBounds (R (r.getX() * s, r.getY() * s, r.getWidth() * s, r.getHeight() * s).toNearestInt()); };
    place (undoBtn, layout::undo); undoBtn.u = s;
    place (redoBtn, layout::redo); redoBtn.u = s;
    place (chain, layout::chain); chain.setScale (s);
    const auto d = displayArea();
    place (display, d); display.setScale (s);
    const auto sc = layout::sidechain;
    place (scView, R (sc.getX() + SidechainPanel::leftW + 12, sc.getY(), sc.getWidth() - SidechainPanel::leftW - 12, sc.getHeight())); scView.setScale (s);
    if (scPanel != nullptr) { place (*scPanel, sc); scPanel->setScale (s); }
    const auto ctl = controlsArea();
    if (panel != nullptr) { place (*panel, ctl); panel->setScale (s); }
    if (charPop != nullptr)
    {
        const float x = ctl.getX() + ModulePanel::charX + ModulePanel::charW * 0.5f - CharacterPop::W * 0.5f;
        const float y = std::max (d.getY() + 8, ctl.getY() + ModulePanel::charY - CharacterPop::H - 8);
        place (*charPop, R (x, y, CharacterPop::W, CharacterPop::H)); charPop->setScale (s);
    }
    place (picker, R (d.getX() + 10, d.getY() + 10, d.getWidth() - ui::Display::meterW - 20, std::min (d.getHeight() - 20, 400.0f))); picker.setScale (s);
    scrim.setBounds (getLocalBounds());
    const auto f = layout::footer (sidechain);
    place (oversampling, R (f.getX() + 10, f.getY() + 8, 220, 28)); oversampling.u = s;
    place (lookaheadMax, R (f.getX() + 240, f.getY() + 8, 240, 28)); lookaheadMax.u = s;
    place (gIn, R (f.getRight() - 236, f.getY() + 8, 110, 28)); gIn.u = s;
    place (gOut, R (f.getRight() - 120, f.getY() + 8, 110, 28)); gOut.u = s;
    repaint();
}

void OneCompEditor::resized()
{
    const float s = scale();
    layoutAll();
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
