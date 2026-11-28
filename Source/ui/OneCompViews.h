#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "CompControls.h"
#include "../PluginProcessor.h"

//==============================================================================
//  Les vues de ONECOMP (dans la DA ONIRIQUE) : la CHAÎNE des modules, l'ÉCRAN (niveaux qui défilent, réduction en
//  rideau, courbe de compression avec le seuil à saisir), le SÉLECTEUR DE STYLE, la vue SIDECHAIN (source, EQ de
//  détection sur le spectre de la clé). Tout se dessine à partir de l'échelle `u` (points × u = pixels).
//==============================================================================
namespace ui
{
/** la courbe statique d'un module (sortie en fonction de l'entrée, dBFS), d'après ses réglages, pour l'écran */
inline float curveOut (int styleIdx, float thr, float ratio, float knee, float range, float in)
{
    const auto& st = onecomp::styles()[(size_t) juce::jlimit (0, (int) onecomp::styles().size() - 1, styleIdx)];
    float W = knee;
    if (! st.usesKnee)
    {
        if (st.engine == onecomp::Engine::fet) { static constexpr float k[] { 8, 6, 5, 4, 3 }; W = k[onecomp::fetRatioIndex (ratio)]; }
        else if (st.engine == onecomp::Engine::opto) W = ratio >= 9.5f ? 6.0f : 14.0f;
        else if (st.engine == onecomp::Engine::variMu) W = 14.0f;
        else W = 12.0f;   // VOCAL
    }
    const float r = std::max (1.0f, ratio), o = in - thr, s = 1.0f - 1.0f / r;
    auto down = [&] (float ov, float sl)
    {
        if (W <= 0.01f) return ov > 0.0f ? sl * ov : 0.0f;
        if (ov <= -0.5f * W) return 0.0f;
        if (ov < 0.5f * W) return sl * (ov + 0.5f * W) * (ov + 0.5f * W) / (2.0f * W);
        return sl * ov;
    };
    if (st.engine == onecomp::Engine::modern && st.variant == onecomp::DynEngine::upward)
        return in + std::min (range, down (-o, s)) * juce::jlimit (0.0f, 1.0f, (o + 50.0f) / 10.0f);
    if (st.engine == onecomp::Engine::modern && st.variant == onecomp::DynEngine::ttm)
        return in - down (o, s) + std::min (0.5f * range, down (-(o + 12.0f), s)) * juce::jlimit (0.0f, 1.0f, (o + 60.0f) / 10.0f);
    float gr = down (o, s);
    if (st.engine == onecomp::Engine::variMu) gr = down (o, s * juce::jlimit (0.3f, 1.0f, 0.3f + o / 20.0f));
    if (st.engine == onecomp::Engine::fet && onecomp::fetRatioIndex (ratio) == 4) gr += 1.1f * std::max (0.0f, o) * 0.5f;
    return in - std::min (gr, range);
}

//==============================================================================
/** La CHAÎNE, en onglets au-dessus de l'écran : un onglet par compresseur (témoin ON, nom, famille, réduction en
    direct), « + » pour en ajouter un. Clic : le choisir ; glisser : le déplacer ; double-clic : le renommer ;
    clic droit : renommer, dupliquer, copier, coller, parallèle, solo, retirer. */
class ChainStrip : public juce::Component, private juce::Timer
{
public:
    explicit ChainStrip (OneCompProcessor& proc) : p (proc)
    {
        startTimerHz (30);
        setRepaintsOnMouseActivity (true);
        addChildComponent (editor);
        editor.setJustification (juce::Justification::centredLeft);
        editor.setColour (juce::TextEditor::backgroundColourId, onirique::da::deep);
        editor.setColour (juce::TextEditor::textColourId, bone);
        editor.setColour (juce::TextEditor::outlineColourId, accent.withAlpha (0.6f));
        editor.setColour (juce::TextEditor::focusedOutlineColourId, onirique::look::emberPink);
        editor.setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.5f));
        editor.setColour (juce::CaretComponent::caretColourId, onirique::look::emberPink);
        editor.onReturnKey = [this] { commitRename(); };
        editor.onEscapeKey = [this] { editing = -1; editor.setVisible (false); };
        editor.onFocusLost = [this] { commitRename(); };
    }
    ~ChainStrip() override { stopTimer(); }
    std::function<void (int)> onSelect;
    void setScale (float s) { u = s; repaint(); }
    void setSelected (int s) { selected = s; repaint(); }
    void openAddMenu() { addMenu(); }

    void paint (juce::Graphics& g) override
    {
        const int n = p.moduleCount();
        const int solo = juce::roundToInt (p.value (params::solo)) - 1;
        for (int i = 0; i < n; ++i)
        {
            auto r = tile (i);
            if (dragFrom == i && dragging) r = r.withX (dragX - grabDx);
            const bool sel = i == selected, on = p.value (params::id (i, "on")) > 0.5f;
            const bool par = i > 0 && p.value (params::id (i, "parallel")) > 0.5f;
            onirique::da::glass (g, r, 9 * u, u, false);
            if (sel) onirique::da::seg (g, r, 0.6f, 0.0f, u, 9 * u);
            else if (r.contains (getMouseXYRelative().toFloat())) { g.setColour (juce::Colours::white.withAlpha (0.05f)); g.fillRoundedRectangle (r, 9 * u); }
            onirique::da::led (g, ledPos (r), 5.0f * u, on ? 1.0f : 0.0f);
            const auto& st = onecomp::styles()[(size_t) juce::jlimit (0, (int) onecomp::styles().size() - 1, (int) p.value (params::id (i, "style")))];
            const auto name = p.moduleName (i).isNotEmpty() ? p.moduleName (i) : juce::String (st.name);
            text (g, juce::String (i + 1), R (r.getRight() - 20 * u, r.getY() + 5 * u, 14 * u, 13 * u), font (Face::mono, 9 * u), sel ? bone : dim);
            text (g, name, R (r.getX() + 24 * u, r.getY() + 5 * u, r.getWidth() - 46 * u, 15 * u), font (Face::display, 10 * u, 0.05f),
                  on ? bone : haze, juce::Justification::centredLeft);
            text (g, juce::String (st.family) + (solo == i ? fr ("  ·  SOLO") : juce::String()), R (r.getX() + 24 * u, r.getY() + 20 * u, r.getWidth() - 30 * u, 11 * u),
                  font (Face::body, 8 * u, 0.16f), solo == i ? onirique::look::emberPink : (sel ? haze.brighter (0.3f) : dim), juce::Justification::centredLeft);
            // la réduction en direct
            const auto bar = R (r.getX() + 9 * u, r.getBottom() - 7 * u, r.getWidth() - 18 * u, 3 * u);
            g.setColour (juce::Colours::black.withAlpha (0.45f)); g.fillRoundedRectangle (bar, 1.5f * u);
            const float frac = juce::jlimit (0.0f, 1.0f, gr[(size_t) i] / 24.0f);
            g.setColour (onirique::look::emberPink.withAlpha (on ? 0.95f : 0.3f)); g.fillRoundedRectangle (bar.withWidth (std::max (0.0f, bar.getWidth() * frac)), 1.5f * u);
            // la liaison avec le précédent : flèche (série) ou deux traits (parallèle)
            if (i > 0)
            {
                const auto prev = tile (i - 1);
                const float x0 = prev.getRight() + 2 * u, x1 = r.getX() - 2 * u, y = r.getCentreY();
                if (par) text (g, "||", R (x0, y - 8 * u, x1 - x0, 16 * u), font (Face::mono, 10 * u), onirique::look::emberPink);
                else
                {
                    juce::Path a; a.startNewSubPath (x0 + 1 * u, y); a.lineTo (x1 - 2 * u, y);
                    a.startNewSubPath (x1 - 6 * u, y - 3.5f * u); a.lineTo (x1 - 2 * u, y); a.lineTo (x1 - 6 * u, y + 3.5f * u);
                    g.setColour (haze.withAlpha (0.6f)); g.strokePath (a, juce::PathStrokeType (1.2f * u));
                }
            }
        }
        if (n < params::kSlots)
        {
            const auto r = plusTile();
            const bool over = r.contains (getMouseXYRelative().toFloat());
            onirique::da::glass (g, r, 9 * u, u, false);
            if (over) onirique::da::seg (g, r, 0.0f, 1.0f, u, 9 * u);
            text (g, "+", r.translated (0, -1 * u), font (Face::display, 16 * u), over ? onirique::look::emberPink : bone);
        }
        if (dragging)
        {
            const auto t = tile (dropIndex());
            g.setColour (onirique::look::emberPink);
            g.fillRect (R (t.getX() - 10 * u, t.getY(), 2 * u, t.getHeight()));
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int n = p.moduleCount();
        if (n < params::kSlots && plusTile().contains (e.position)) { addMenu(); return; }
        const int i = hit (e.position);
        if (i < 0) return;
        if (e.mods.isPopupMenu()) { select (i); moduleMenu (i); return; }
        const auto r = tile (i);
        if (ledPos (r).getDistanceFrom (e.position) < 9 * u)
        {
            setParam (p.param (params::id (i, "on")), p.value (params::id (i, "on")) > 0.5f ? 0.0f : 1.0f);
            repaint(); return;
        }
        select (i);
        dragFrom = i; grabDx = e.position.x - r.getX(); dragX = e.position.x; dragging = false;
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragFrom < 0) return;
        if (! dragging && e.getDistanceFromDragStart() > 6) dragging = true;
        dragX = e.position.x; repaint();
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging && dragFrom >= 0)
        {
            const int to = juce::jlimit (0, p.moduleCount() - 1, dropIndex() > dragFrom ? dropIndex() - 1 : dropIndex());
            if (to != dragFrom) { p.moveModule (dragFrom, to); select (to); }
        }
        dragging = false; dragFrom = -1; repaint();
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override { const int i = hit (e.position); if (i >= 0) rename (i); }

private:
    R tile (int i) const { const float w = 124 * u, gap = 20 * u; return R (i * (w + gap), 0.0f, w, (float) getHeight()); }
    R plusTile() const { return tile (p.moduleCount()).withWidth (40 * u); }
    juce::Point<float> ledPos (R r) const { return { r.getX() + 13 * u, r.getY() + 13 * u }; }
    int hit (juce::Point<float> pt) const
    {
        for (int i = 0; i < p.moduleCount(); ++i) if (tile (i).contains (pt)) return i;
        return -1;
    }
    int dropIndex() const
    {
        const int n = p.moduleCount();
        for (int i = 0; i < n; ++i) if (dragX < tile (i).getCentreX()) return i;
        return n;
    }
    void select (int i) { selected = i; repaint(); if (onSelect) onSelect (i); }

    void addMenu()
    {
        juce::PopupMenu m;
        daMenu (m, *this);
        m.addSectionHeader (fr ("AJOUTER UN COMPRESSEUR"));
        juce::String fam;
        const auto& list = onecomp::styles();
        juce::PopupMenu sub;
        for (int i = 0; i < (int) list.size(); ++i)
        {
            if (fam != list[(size_t) i].family) { if (fam.isNotEmpty()) m.addSubMenu (fam, sub); sub = {}; fam = list[(size_t) i].family; }
            sub.addItem (1000 + i, list[(size_t) i].name);
        }
        m.addSubMenu (fam, sub);
        juce::Component::SafePointer<ChainStrip> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (plusTile().toNearestInt())),
                         [safe] (int r)
        {
            if (safe == nullptr || r < 1000) return;
            safe->p.addModule (r - 1000);
            safe->select (safe->p.moduleCount() - 1);
        });
    }

    void moduleMenu (int i)
    {
        juce::PopupMenu m;
        daMenu (m, *this);
        const bool par = p.value (params::id (i, "parallel")) > 0.5f;
        const int solo = juce::roundToInt (p.value (params::solo)) - 1;
        m.addItem (1, fr ("Renommer…"));
        m.addItem (2, fr ("Dupliquer"), p.moduleCount() < params::kSlots);
        m.addItem (3, fr ("Copier les réglages"));
        m.addItem (4, fr ("Coller les réglages"), p.canPasteModule());
        m.addSeparator();
        m.addItem (5, fr ("En parallèle avec le module précédent"), i > 0, par);
        m.addItem (6, fr ("Solo (seul ce module traite)"), true, solo == i);
        m.addItem (7, fr ("Allumé"), true, p.value (params::id (i, "on")) > 0.5f);
        m.addSeparator();
        m.addItem (8, fr ("Retirer"), p.moduleCount() > 1);
        juce::Component::SafePointer<ChainStrip> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (tile (i).toNearestInt())),
                         [safe, i, par, solo] (int r)
        {
            if (safe == nullptr) return;
            auto& pr = safe->p;
            switch (r)
            {
                case 1: safe->rename (i); break;
                case 2: pr.duplicateModule (i); safe->select (i + 1); break;
                case 3: pr.copyModule (i); break;
                case 4: pr.pasteModule (i); break;
                case 5: setParam (pr.param (params::id (i, "parallel")), par ? 0.0f : 1.0f); break;
                case 6: setParam (pr.param (params::solo), solo == i ? 0.0f : (float) (i + 1)); break;
                case 7: setParam (pr.param (params::id (i, "on")), pr.value (params::id (i, "on")) > 0.5f ? 0.0f : 1.0f); break;
                case 8: pr.removeModule (i); safe->select (juce::jlimit (0, pr.moduleCount() - 1, i)); break;
                default: break;
            }
            safe->repaint();
        });
    }

    /** renommer sur place : un champ de texte sur l'onglet (Entrée : valider ; Échap : annuler) */
    void rename (int i)
    {
        editing = i;
        editor.setFont (font (Face::body, 12 * u, 0.04f));
        editor.setIndents (juce::roundToInt (8 * u), 0);
        editor.setBounds (tile (i).reduced (3 * u).toNearestInt());
        editor.setText (p.moduleName (i), false);
        editor.setVisible (true);
        editor.grabKeyboardFocus();
        editor.selectAll();
    }
    void commitRename()
    {
        if (editing >= 0 && editing < p.moduleCount()) p.setModuleName (editing, editor.getText().trim().substring (0, 24));
        editing = -1;
        editor.setVisible (false);
        repaint();
    }

    void timerCallback() override
    {
        bool change = false;
        for (int i = 0; i < p.moduleCount(); ++i)
        {
            const float v = onecomp::Module::take (p.module (i).meterGr, 0.0f);
            const float prev = gr[(size_t) i];
            gr[(size_t) i] = v > prev ? v : prev + 0.25f * (v - prev);
            change |= std::abs (gr[(size_t) i] - prev) > 0.01f;
        }
        if (change || p.moduleCount() != lastCount) { lastCount = p.moduleCount(); repaint(); }
    }

    OneCompProcessor& p;
    juce::TextEditor editor;
    float u = 1.0f, dragX = 0.0f, grabDx = 0.0f;
    int selected = 0, dragFrom = -1, lastCount = 0, editing = -1;
    bool dragging = false;
    std::array<float, params::kSlots> gr {};
};

//==============================================================================
/** L'ÉCRAN du module choisi, comme sur un Pro-C : les niveaux défilent sur toute la largeur (entrée en voile gris,
    sortie en trait clair, réduction en trait braise depuis le haut), une seule échelle en dB à droite ; à gauche, la
    courbe de compression (KNEE, repliable) sur la même échelle verticale ; à droite, les vu-mètres IN, OUT et GR.
    Le seuil se règle en glissant dans la courbe ou sur son trait. En bas à droite, l'étendue de l'échelle. */
class Display : public juce::Component, private juce::Timer
{
public:
    static constexpr float meterW = 84.0f;
    explicit Display (OneCompProcessor& proc) : p (proc)
    {
        rangeDb = (int) p.apvts.state.getProperty ("displayRange", 36);
        kneeOpen = (bool) p.apvts.state.getProperty ("kneeOpen", true);
        startTimerHz (60);
    }
    ~Display() override { stopTimer(); }
    void setScale (float s) { u = s; repaint(); }
    /** changer de module garde l'historique (il se renouvelle en quelques secondes) : le graphe ne se vide pas à chaque clic */
    void setSlot (int s) { slot = s; repaint(); }
    /** la hauteur (points) de la bande des commandes, sous le graphe */
    float controlsH = 270.0f;

    void paint (juce::Graphics& g) override
    {
        const auto all = getLocalBounds().toFloat();
        onirique::da::glass (g, all, 12 * u, u);
        const auto pl = plot();
        const float thr = p.value (params::id (slot, "thr"));
        {
            juce::Graphics::ScopedSaveState save (g);
            juce::Path clip; clip.addRoundedRectangle (all.reduced (1.0f), 12 * u);
            g.reduceClipRegion (clip);
            g.reduceClipRegion (pl.toNearestInt());
            // la grille et l'échelle (à droite du tracé)
            const float step = rangeDb <= 12 ? 1.0f : rangeDb <= 24 ? 2.0f : rangeDb <= 36 ? 3.0f : rangeDb <= 48 ? 4.0f : 6.0f;
            for (float d = 0.0f; d >= -(float) rangeDb + 0.01f; d -= step)
            {
                const float y = yOf (d);
                g.setColour (juce::Colours::white.withAlpha (d == 0.0f ? 0.07f : 0.035f));
                g.fillRect (R (pl.getX(), y, pl.getWidth(), 1.0f));
                text (g, juce::String ((int) d), R (pl.getRight() - 36 * u, std::max (y - 7 * u, top() + 1 * u), 30 * u, 14 * u), font (Face::mono, 10 * u),
                      haze.withAlpha (0.8f), juce::Justification::centredRight);
            }
            // l'historique
            const int N = (int) hin.size();
            const float dx = pl.getWidth() / (float) (N - 1);
            auto at = [&] (const std::array<float, 480>& a, int k) { return a[(size_t) ((head + k) % N)]; };
            juce::Path pin, pinL, pout, pgr, pgrF;
            pin.startNewSubPath (pl.getX(), pl.getBottom());
            for (int k = 0; k < N; ++k)
            {
                const float x = pl.getX() + dx * k, y = yOf (at (hin, k));
                pin.lineTo (x, y);
                if (k == 0) pinL.startNewSubPath (x, y); else pinL.lineTo (x, y);
            }
            pin.lineTo (pl.getRight(), pl.getBottom()); pin.closeSubPath();
            g.setGradientFill (juce::ColourGradient (haze.withAlpha (0.26f), 0, pl.getY(), haze.withAlpha (0.08f), 0, pl.getBottom(), false));
            g.fillPath (pin);
            g.setColour (haze.withAlpha (0.45f)); g.strokePath (pinL, juce::PathStrokeType (1.0f * u));
            for (int k = 0; k < N; ++k)
            {
                const float x = pl.getX() + dx * k, y = yOf (at (hout, k));
                if (k == 0) pout.startNewSubPath (x, y); else pout.lineTo (x, y);
            }
            g.setColour (bone.withAlpha (0.8f)); g.strokePath (pout, juce::PathStrokeType (1.2f * u));
            // la réduction : depuis 0 dB vers le bas, en braise (trait et voile)
            pgrF.startNewSubPath (pl.getX(), yOf (0));
            for (int k = 0; k < N; ++k)
            {
                const float x = pl.getX() + dx * k, y = yOf (-at (hgr, k));
                pgrF.lineTo (x, y);
                if (k == 0) pgr.startNewSubPath (x, y); else pgr.lineTo (x, y);
            }
            pgrF.lineTo (pl.getRight(), yOf (0)); pgrF.closeSubPath();
            g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.35f), 0, yOf (0), accent.withAlpha (0.0f), 0, yOf (-18.0f), false));
            g.fillPath (pgrF);
            {
                juce::Path halo; juce::PathStrokeType (2.5f * u).createStrokedPath (halo, pgr);
                onirique::da::softGlow (g, halo, accent.withAlpha (0.6f), 6 * u);
            }
            g.setColour (onirique::look::emberPink); g.strokePath (pgr, juce::PathStrokeType (2.0f * u, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            // le seuil
            {
                const float ty = yOf (thr);
                g.setColour (onirique::look::emberPink.withAlpha (thrHover || thrDrag ? 0.9f : 0.45f));
                const float dash[] { 7 * u, 5 * u };
                g.drawDashedLine (juce::Line<float> (pl.getX(), ty, pl.getRight(), ty), dash, 2, 1.1f * u);
            }
            // la courbe (KNEE) : entrée en abscisse, la même échelle en ordonnée
            if (kneeOpen)
            {
                const auto k = kneeArea();
                g.setGradientFill (juce::ColourGradient (onirique::da::night.withAlpha (0.55f), k.getX(), 0, onirique::da::night.withAlpha (0.35f), k.getRight(), 0, false));
                g.fillRect (k);
                g.setColour (juce::Colours::white.withAlpha (0.08f)); g.fillRect (R (k.getRight() - 1.0f, k.getY(), 1.0f, k.getHeight()));
                auto px = [&] (float db) { return k.getX() + k.getWidth() * juce::jlimit (0.0f, 1.0f, (db + (float) rangeDb) / (float) rangeDb); };
                const int st = (int) p.value (params::id (slot, "style"));
                const float ratio = p.value (params::id (slot, "ratio")), knee = p.value (params::id (slot, "knee")), range = p.value (params::id (slot, "range"));
                g.setColour (juce::Colours::white.withAlpha (0.10f));
                g.drawLine (px (-(float) rangeDb), yOf (-(float) rangeDb), px (0), yOf (0), 1.0f);
                // le seuil (vertical, pointillé)
                const float dash[] { 4 * u, 4 * u };
                g.setColour (onirique::look::emberPink.withAlpha (0.35f));
                g.drawDashedLine (juce::Line<float> (px (thr), k.getY(), px (thr), k.getBottom()), dash, 2, 1.0f * u);
                juce::Path c;
                const int steps = 160;
                for (int s = 0; s <= steps; ++s)
                {
                    const float in = -(float) rangeDb - 6.0f + ((float) rangeDb + 6.0f) * (float) s / (float) steps;
                    const float out = curveOut (st, thr, ratio, knee, range, in);
                    if (s == 0) c.startNewSubPath (px (in), yOf (out)); else c.lineTo (px (in), yOf (out));
                }
                {
                    juce::Path halo; juce::PathStrokeType (3.0f * u).createStrokedPath (halo, c);
                    onirique::da::softGlow (g, halo, accent.withAlpha (0.7f), 9 * u);
                }
                g.setColour (bone); g.strokePath (c, juce::PathStrokeType (2.0f * u));
                g.setColour (onirique::look::emberPink); g.fillEllipse (R (9 * u, 9 * u).withCentre ({ px (thr), yOf (curveOut (st, thr, ratio, knee, range, thr)) }));
                const float lv = hin[(size_t) ((head + (int) hin.size() - 1) % (int) hin.size())];
                if (lv > -(float) rangeDb)
                {
                    g.setColour (bone);
                    g.fillEllipse (R (7 * u, 7 * u).withCentre ({ px (lv), yOf (curveOut (st, thr, ratio, knee, range, lv)) }));
                }
            }
        }
        // la bande des commandes, sous le graphe : un fond calme, séparé par un filet (rien ne passe derrière les potards)
        {
            const auto strip = R (all.getX(), pl.getBottom(), pl.getRight() - all.getX(), all.getBottom() - pl.getBottom());
            juce::Graphics::ScopedSaveState save (g);
            juce::Path clip; clip.addRoundedRectangle (all.reduced (1.0f), 12 * u);
            g.reduceClipRegion (clip);
            g.setGradientFill (juce::ColourGradient (onirique::da::night.withAlpha (0.55f), 0, strip.getY(), onirique::da::night.withAlpha (0.30f), 0, strip.getBottom(), false));
            g.fillRect (strip);
            g.setColour (juce::Colours::white.withAlpha (0.08f)); g.fillRect (R (strip.getX(), strip.getY(), strip.getWidth(), 1.0f));
        }
        // l'onglet KNEE (replier / déplier la courbe)
        {
            const auto t = kneeTab();
            const bool over = t.contains (getMouseXYRelative().toFloat());
            onirique::da::glass (g, t, 7 * u, u, false);
            if (over) onirique::da::seg (g, t, 0.0f, 1.0f, u, 7 * u);
            juce::Graphics::ScopedSaveState s (g);
            g.addTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::halfPi, t.getCentreX(), t.getCentreY()));
            const auto tr = R (t.getHeight(), t.getWidth()).withCentre (t.getCentre());
            text (g, kneeOpen ? fr ("‹‹  KNEE") : fr ("››  KNEE"), tr, font (Face::body, 9.5f * u, 0.2f), over ? onirique::look::emberPink : bone.withAlpha (0.8f));
        }
        // l'étendue de l'échelle
        {
            const auto b = rangeButton();
            const bool over = b.contains (getMouseXYRelative().toFloat());
            onirique::da::glass (g, b, 6 * u, u, false);
            if (over) onirique::da::seg (g, b, 0.0f, 1.0f, u, 6 * u);
            text (g, juce::String (rangeDb) + " dB", b, font (Face::mono, 10.5f * u), over ? onirique::look::emberPink : bone);
        }
        paintMeters (g);
    }

    void mouseMove (const juce::MouseEvent& e) override { const bool h = nearThreshold (e.position); if (h != thrHover) { thrHover = h; } repaint(); }
    void mouseExit (const juce::MouseEvent&) override { thrHover = false; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (kneeTab().contains (e.position)) { kneeOpen = ! kneeOpen; p.apvts.state.setProperty ("kneeOpen", kneeOpen, nullptr); repaint(); return; }
        if (rangeButton().contains (e.position)) { rangeMenu(); return; }
        if ((kneeOpen && kneeArea().contains (e.position)) || nearThreshold (e.position))
        {
            thrDrag = true; fromKnee = kneeOpen && kneeArea().contains (e.position) && ! nearThreshold (e.position);
            p.param (params::id (slot, "thr")).beginChangeGesture(); mouseDrag (e);
        }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! thrDrag) return;
        float db;
        if (fromKnee) { const auto k = kneeArea(); db = -(float) rangeDb + (float) rangeDb * (e.position.x - k.getX()) / k.getWidth(); }
        else db = dbOf (e.position.y);
        auto& prm = p.param (params::id (slot, "thr"));
        prm.setValueNotifyingHost (prm.convertTo0to1 (juce::jlimit (-60.0f, 0.0f, db)));
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override { if (thrDrag) { thrDrag = false; p.param (params::id (slot, "thr")).endChangeGesture(); } }

private:
    /** le graphe : tout l'écran sauf les vu-mètres à droite et la bande des commandes en bas */
    R plot() const { return getLocalBounds().toFloat().withTrimmedRight (meterW * u).withTrimmedBottom (controlsH * u); }
    /** la courbe : un carré à gauche du graphe (entrée et sortie sur la même échelle) */
    R kneeArea() const { const auto pl = plot(); return pl.withWidth (std::min (pl.getBottom() - top(), pl.getWidth() * 0.4f)); }
    R kneeTab() const
    {
        const float x = kneeOpen ? kneeArea().getRight() : plot().getX();
        return R (x - 1 * u, plot().getCentreY() - 38 * u, 20 * u, 76 * u);
    }
    R rangeButton() const { const auto pl = plot(); return R (pl.getRight() - 60 * u, pl.getBottom() - 32 * u, 52 * u, 24 * u); }
    float top() const { return 3 * u; }   // le 0 dB tout en haut : le graphe prend toute la hauteur
    float yOf (float db) const { const auto pl = plot(); return top() + (pl.getBottom() - top()) * juce::jlimit (0.0f, 1.02f, -db / (float) rangeDb); }
    float dbOf (float y) const { const auto pl = plot(); return -(float) rangeDb * (y - top()) / (pl.getBottom() - top()); }
    bool nearThreshold (juce::Point<float> pt) const
    {
        return plot().contains (pt) && std::abs (pt.y - yOf (p.value (params::id (slot, "thr")))) < 6 * u;
    }

    void rangeMenu()
    {
        juce::PopupMenu m;
        daMenu (m, *this);
        m.addSectionHeader (fr ("ÉCHELLE"));
        for (int r : { 12, 24, 36, 48, 60 }) m.addItem (r, juce::String (r) + " dB", true, r == rangeDb);
        juce::Component::SafePointer<Display> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (rangeButton().toNearestInt())), [safe] (int r)
        {
            if (safe == nullptr || r <= 0) return;
            safe->rangeDb = r; safe->p.apvts.state.setProperty ("displayRange", r, nullptr); safe->repaint();
        });
    }

    void paintMeters (juce::Graphics& g)
    {
        const auto col = getLocalBounds().toFloat().removeFromRight (meterW * u).reduced (6 * u, 0);
        const float bw = 12 * u, gap = 9 * u;
        const float x0 = col.getCentreX() - (3 * bw + 2 * gap) * 0.5f;
        const float y0 = 18 * u, y1 = (float) getHeight() - 12 * u;
        auto yM = [&] (float db) { return y0 + (y1 - y0) * juce::jlimit (0.0f, 1.0f, -db / 60.0f); };
        auto bar = [&] (int k, float db, juce::Colour c, bool fromTop, float peak, const char* name)
        {
            const auto r = R (x0 + k * (bw + gap), y0, bw, y1 - y0);
            g.setColour (juce::Colours::black.withAlpha (0.45f)); g.fillRoundedRectangle (r, 3 * u);
            if (fromTop) { const float y = yM (-db); if (db > 0.05f) { g.setColour (c); g.fillRoundedRectangle (R (r.getX(), y0, bw, y - y0), 3 * u); } }
            else if (db > -60.0f)
            {
                const float y = yM (db);
                g.setGradientFill (juce::ColourGradient (bone.withAlpha (0.9f), 0, y0, haze.withAlpha (0.55f), 0, y1, false));
                g.fillRoundedRectangle (R (r.getX(), y, bw, y1 - y), 3 * u);
                if (db > -0.1f) { g.setColour (onirique::look::emberPink); g.fillRoundedRectangle (R (r.getX(), y0, bw, 4 * u), 2 * u); }
            }
            const float py = fromTop ? yM (-peak) : yM (peak);
            if ((fromTop && peak > 0.05f) || (! fromTop && peak > -60.0f)) { g.setColour (fromTop ? bone : c); g.fillRect (R (r.getX(), py - 0.75f * u, bw, 1.5f * u)); }
            text (g, name, R (r.getCentreX() - 12 * u, y1, 24 * u, 12 * u), font (Face::body, 7.5f * u, 0.12f), dim);
        };
        bar (0, mIn, bone, false, pIn, "IN");
        bar (1, mOut, bone, false, pOut, "OUT");
        bar (2, mGr, onirique::look::emberPink, true, pGr, "GR");
        // les crêtes au-dessus de chaque barre (entières au-delà de 10 dB, pour tenir dans la colonne)
        auto num = [] (float v) { return v <= -59.0f ? juce::String ("-inf") : std::abs (v) >= 9.95f ? juce::String (juce::roundToInt (v)) : juce::String (v, 1); };
        auto at = [&] (int k, const juce::String& t, juce::Colour c)
        { text (g, t, R (x0 + k * (bw + gap) + bw * 0.5f - 11 * u, 3 * u, 22 * u, 12 * u), font (Face::mono, 7.5f * u), c); };
        at (0, num (pIn), haze); at (1, num (pOut), haze); at (2, num (-pGr), onirique::look::emberPink);
    }

    void timerCallback() override
    {
        auto& m = p.module (slot);
        const int N = (int) hin.size();
        const int prev = (head + N - 1) % N;
        const float i = onecomp::Module::take (m.meterIn, -200.0f), o = onecomp::Module::take (m.meterOut, -200.0f), gr = onecomp::Module::take (m.meterGr, -1.0f);
        // une image sans nouveau bloc audio garde la précédente (qui retombe doucement) : pas de faux trous
        hin[(size_t) head] = i > -199.0f ? std::max (i, hin[(size_t) prev] - 2.0f) : hin[(size_t) prev] - 1.0f;
        hout[(size_t) head] = o > -199.0f ? std::max (o, hout[(size_t) prev] - 2.0f) : hout[(size_t) prev] - 1.0f;
        hgr[(size_t) head] = gr >= 0.0f ? std::max (gr, hgr[(size_t) prev] - 0.6f) : std::max (0.0f, hgr[(size_t) prev] - 0.3f);
        head = (head + 1) % N;
        // les vu-mètres : la chaîne (IN, OUT) et la réduction du module choisi ; crêtes tenues 1,5 s
        mIn = std::max (p.meterIn.load(), mIn - 1.2f);
        mOut = std::max (p.meterOut.load(), mOut - 1.2f);
        mGr = std::max (hgr[(size_t) prev], mGr - 0.5f);
        auto holdPeak = [] (float v, float& pk, int& age, bool up) { if (up ? v >= pk : v <= pk) { pk = v; age = 0; } else if (++age > 90) pk += up ? -0.4f : 0.2f; };
        holdPeak (mIn, pIn, aIn, true); holdPeak (mOut, pOut, aOut, true); holdPeak (mGr, pGr, aGr, true);
        repaint();
    }
    OneCompProcessor& p;
    int slot = 0, head = 0, rangeDb = 36, aIn = 0, aOut = 0, aGr = 0;
    float u = 1.0f, mIn = -60.0f, mOut = -60.0f, mGr = 0.0f, pIn = -60.0f, pOut = -60.0f, pGr = 0.0f;
    bool thrHover = false, thrDrag = false, fromKnee = false, kneeOpen = true;
    std::array<float, 480> hin {}, hout {}, hgr {};
};
//==============================================================================
/** Le SÉLECTEUR DE STYLE : les cinq familles en colonnes ; survoler un style dit ce qu'il fait ; cliquer le choisit
    (le module prend les réglages d'origine du style). */
class StylePicker : public juce::Component
{
public:
    explicit StylePicker (OneCompProcessor& proc) : p (proc) { setRepaintsOnMouseActivity (true); }
    void setScale (float s) { u = s; repaint(); }
    void setSlot (int s) { slot = s; }
    std::function<void()> onClose;

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat();
        g.setColour (ink); g.fillRoundedRectangle (b, 14 * u);
        g.setGradientFill (juce::ColourGradient (onirique::look::emberDeep.withAlpha (0.25f), 0, 0, ink.withAlpha (0.0f), 0, b.getHeight() * 0.7f, false));
        g.fillRoundedRectangle (b, 14 * u);
        g.setColour (accent.withAlpha (0.5f)); g.drawRoundedRectangle (b.reduced (0.5f), 14 * u, 1.0f);
        const auto& list = onecomp::styles();
        const int cur = (int) p.value (params::id (slot, "style"));
        hoverIdx = -1;
        for (int c = 0; c < 5; ++c)
        {
            const auto col = column (c);
            text (g, families[c], col.withHeight (22 * u), font (Face::display, 11 * u, 0.14f), onirique::look::emberPink, juce::Justification::centredLeft);
        }
        for (int i = 0; i < (int) list.size(); ++i)
        {
            const auto r = item (i);
            const bool over = r.contains (mousePos);
            if (over) hoverIdx = i;
            if (i == cur) onirique::da::seg (g, r, 0.8f, 0.0f, u, 8 * u);
            else if (over) { g.setColour (juce::Colours::white.withAlpha (0.06f)); g.fillRoundedRectangle (r, 8 * u); }
            text (g, list[(size_t) i].name, r.withTrimmedLeft (10 * u), font (Face::body, 11.5f * u, 0.06f), i == cur || over ? bone : haze.brighter (0.2f),
                  juce::Justification::centredLeft);
        }
        const auto foot = b.withTrimmedTop (b.getHeight() - 40 * u).reduced (18 * u, 6 * u);
        const int show = hoverIdx >= 0 ? hoverIdx : cur;
        text (g, juce::String (list[(size_t) show].name) + "  —  " + fr (list[(size_t) show].blurb), foot, font (Face::body, 12 * u, 0.02f), bone,
              juce::Justification::centredLeft);
    }
    void mouseMove (const juce::MouseEvent& e) override { mousePos = e.position; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { mousePos = { -1.0f, -1.0f }; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < (int) onecomp::styles().size(); ++i)
            if (item (i).contains (e.position)) { p.applyStyle (slot, i); if (onClose) onClose(); return; }
        if (onClose) onClose();
    }

private:
    static constexpr const char* families[5] { "FET", "OPTICAL", "VCA", "TUBE", "MODERN" };
    R column (int c) const
    {
        const auto b = getLocalBounds().toFloat().reduced (18 * u, 14 * u).withTrimmedBottom (34 * u);
        const float w = b.getWidth() / 5.0f;
        return R (b.getX() + w * c, b.getY(), w - 10 * u, b.getHeight());
    }
    R item (int i) const
    {
        const auto& list = onecomp::styles();
        int c = 0, row = 0;
        for (int k = 0; k < 5; ++k) if (juce::String (list[(size_t) i].family) == families[k]) c = k;
        for (int k = 0; k < i; ++k) if (juce::String (list[(size_t) k].family) == families[c]) ++row;
        const auto col = column (c);
        return R (col.getX(), col.getY() + 26 * u + row * 30 * u, col.getWidth(), 26 * u);
    }
    OneCompProcessor& p;
    int slot = 0;
    mutable int hoverIdx = -1;
    juce::Point<float> mousePos { -1.0f, -1.0f };
    float u = 1.0f;
};

//==============================================================================
/** La vue SIDECHAIN : l'EQ de détection (6 bandes) sur le spectre de la clé ; glisser une bande : fréquence et gain ;
    molette : Q (pente pour les coupe-bas / coupe-haut) ; double-clic dans le vide : une nouvelle bande. Sous la courbe,
    la bande choisie : ON, type, pente, place (STEREO / MID / SIDE), SOLO. */
class SidechainEqView : public juce::Component, private juce::Timer
{
public:
    explicit SidechainEqView (OneCompProcessor& proc) : p (proc), fft (11), window (2048, juce::dsp::WindowingFunction<float>::hann)
    {
        startTimerHz (30);
        spec.fill (-120.0f);
    }
    ~SidechainEqView() override { stopTimer(); }
    void setScale (float s) { u = s; repaint(); }
    void setSlot (int s) { slot = s; selBand = -1; repaint(); }
    std::function<void (int)> onBandSelected;
    int selectedBand() const { return selBand; }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat();
        onirique::da::glass (g, b, 12 * u, u);
        const auto r = b.reduced (14 * u, 12 * u);
        auto xOf = [&] (float hz) { return r.getX() + r.getWidth() * (float) (std::log (hz / 20.0) / std::log (1000.0)); };
        auto yOf = [&] (float db) { return r.getCentreY() - r.getHeight() * 0.5f * juce::jlimit (-1.0f, 1.0f, db / 30.0f); };
        for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
        {
            g.setColour (juce::Colours::white.withAlpha (0.05f));
            g.fillRect (R (xOf (f), r.getY(), 1.0f, r.getHeight()));
            text (g, f >= 1000 ? juce::String (f / 1000, 0) + "k" : juce::String ((int) f), R (xOf (f) - 20 * u, r.getBottom() - 12 * u, 40 * u, 11 * u), font (Face::mono, 8.5f * u), dim);
        }
        g.setColour (juce::Colours::white.withAlpha (0.10f));
        g.fillRect (R (r.getX(), yOf (0), r.getWidth(), 1.0f));
        // le spectre de la clé (incliné de 4,5 dB/oct pour qu'un son « normal » paraisse plat)
        {
            juce::Path sp; bool started = false;
            for (int k = 1; k < 1024; ++k)
            {
                const double hz = k * rate / 2048.0;
                if (hz < 20.0 || hz > 20000.0) continue;
                const float tilt = 4.5f * (float) std::log2 (hz / 1000.0);
                const float db = spec[(size_t) k] + tilt;
                const float y = r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 90.0f) / 90.0f);
                if (! started) { sp.startNewSubPath (xOf ((float) hz), r.getBottom()); started = true; }
                sp.lineTo (xOf ((float) hz), y);
            }
            sp.lineTo (r.getRight(), r.getBottom()); sp.closeSubPath();
            g.setColour (haze.withAlpha (0.18f)); g.fillPath (sp);
        }
        // la courbe de l'EQ de détection
        syncEq();
        juce::Path c;
        for (int k = 0; k <= 300; ++k)
        {
            const float hz = 20.0f * std::pow (1000.0f, k / 300.0f);
            const float y = yOf (eq.responseDb (hz));
            if (k == 0) c.startNewSubPath (xOf (hz), y); else c.lineTo (xOf (hz), y);
        }
        {
            juce::Path halo; juce::PathStrokeType (3.0f * u).createStrokedPath (halo, c);
            onirique::da::softGlow (g, halo, accent.withAlpha (0.7f), 9 * u);
        }
        g.setColour (bone); g.strokePath (c, juce::PathStrokeType (2.0f * u));
        // les bandes
        for (int i = 0; i < onecomp::DetectorEq::kBands; ++i)
        {
            const auto np = node (i);
            const bool on = bv (i, "on") > 0.5f;
            const float d = (i == selBand ? 15.0f : 12.0f) * u;
            g.setColour (on ? (i == selBand ? onirique::look::emberPink : accent) : dim.withAlpha (0.6f));
            g.fillEllipse (R (d, d).withCentre (np));
            text (g, juce::String (i + 1), R (d, d).withCentre (np), font (Face::mono, 8.5f * u), on ? bone : ink);
        }
        text (g, fr ("EQ DE DÉTECTION  ·  ce que le compresseur écoute (le son n'est pas filtré)  ·  double-clic : une bande"), R (r.getX(), r.getY(), r.getWidth(), 14 * u),
              font (Face::body, 9.5f * u, 0.1f), haze, juce::Justification::centredLeft);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        selBand = -1;
        for (int i = onecomp::DetectorEq::kBands - 1; i >= 0; --i)
            if (node (i).getDistanceFrom (e.position) < 10 * u) { selBand = i; break; }
        if (selBand >= 0)
        {
            dragging = true;
            p.param (params::band (slot, selBand, "freq")).beginChangeGesture();
            p.param (params::band (slot, selBand, "gain")).beginChangeGesture();
        }
        if (onBandSelected) onBandSelected (selBand);
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging || selBand < 0) return;
        const auto r = getLocalBounds().toFloat().reduced (14 * u, 12 * u);
        const float hz = 20.0f * std::pow (1000.0f, juce::jlimit (0.0f, 1.0f, (e.position.x - r.getX()) / r.getWidth()));
        const float db = juce::jlimit (-30.0f, 30.0f, 30.0f * (r.getCentreY() - e.position.y) / (r.getHeight() * 0.5f));
        auto& f = p.param (params::band (slot, selBand, "freq")); f.setValueNotifyingHost (f.convertTo0to1 (hz));
        if (usesGain (selBand)) { auto& gg = p.param (params::band (slot, selBand, "gain")); gg.setValueNotifyingHost (gg.convertTo0to1 (db)); }
        if (bv (selBand, "on") < 0.5f) setParam (p.param (params::band (slot, selBand, "on")), 1.0f);
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging && selBand >= 0)
        {
            p.param (params::band (slot, selBand, "freq")).endChangeGesture();
            p.param (params::band (slot, selBand, "gain")).endChangeGesture();
        }
        dragging = false;
    }
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < onecomp::DetectorEq::kBands; ++i)
            if (node (i).getDistanceFrom (e.position) < 10 * u)
            {
                setParam (p.param (params::band (slot, i, "on")), bv (i, "on") > 0.5f ? 0.0f : 1.0f);
                return;
            }
        // une nouvelle bande, là où on a cliqué
        for (int i = 0; i < onecomp::DetectorEq::kBands; ++i)
            if (bv (i, "on") < 0.5f)
            {
                const auto r = getLocalBounds().toFloat().reduced (14 * u, 12 * u);
                const float hz = 20.0f * std::pow (1000.0f, juce::jlimit (0.0f, 1.0f, (e.position.x - r.getX()) / r.getWidth()));
                setParam (p.param (params::band (slot, i, "type")), hz < 60.0f ? 0.0f : (hz > 12000.0f ? 1.0f : 2.0f));
                setParam (p.param (params::band (slot, i, "freq")), hz);
                setParam (p.param (params::band (slot, i, "gain")), 0.0f);
                setParam (p.param (params::band (slot, i, "on")), 1.0f);
                selBand = i; if (onBandSelected) onBandSelected (i);
                return;
            }
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        int b = selBand;
        for (int i = 0; i < onecomp::DetectorEq::kBands; ++i) if (node (i).getDistanceFrom (e.position) < 12 * u) b = i;
        if (b < 0) return;
        const int type = (int) bv (b, "type");
        if (type == 0 || type == 1)
        {
            const int sl = juce::jlimit (0, 7, (int) bv (b, "slope") + (w.deltaY > 0 ? 1 : -1));
            setParam (p.param (params::band (slot, b, "slope")), (float) sl);
        }
        else setParam (p.param (params::band (slot, b, "q")), juce::jlimit (0.1f, 30.0f, bv (b, "q") * (w.deltaY > 0 ? 1.15f : 1.0f / 1.15f)));
        repaint();
    }

private:
    float bv (int b, const char* k) const { return p.value (params::band (slot, b, k)); }
    bool usesGain (int b) const { const int t = (int) bv (b, "type"); return t == 2 || t == 3 || t == 4; }
    juce::Point<float> node (int b) const
    {
        const auto r = getLocalBounds().toFloat().reduced (14 * u, 12 * u);
        const float hz = bv (b, "freq");
        const float x = r.getX() + r.getWidth() * (float) (std::log (hz / 20.0) / std::log (1000.0));
        const float db = usesGain (b) ? bv (b, "gain") : 0.0f;
        return { x, r.getCentreY() - r.getHeight() * 0.5f * juce::jlimit (-1.0f, 1.0f, db / 30.0f) };
    }
    void syncEq()
    {
        if (std::abs (eqRate - rate) > 1.0) { eq.prepare (rate); eqRate = rate; }
        for (int b = 0; b < onecomp::DetectorEq::kBands; ++b)
        {
            onecomp::DetectorEq::Band d;
            d.on = bv (b, "on") > 0.5f; d.type = (int) bv (b, "type"); d.hz = bv (b, "freq"); d.gainDb = bv (b, "gain"); d.q = bv (b, "q");
            d.slope = params::slopeDb ((int) bv (b, "slope")); d.place = (int) bv (b, "place");
            eq.setBand (b, d);
        }
        eq.updateDesign();
    }
    void timerCallback() override
    {
        rate = std::max (8000.0, p.getSampleRateNow());
        p.module (slot).readTap (buf.data(), 2048);
        std::fill (buf.begin() + 2048, buf.end(), 0.0f);
        window.multiplyWithWindowingTable (buf.data(), 2048);
        fft.performFrequencyOnlyForwardTransform (buf.data());
        for (int k = 0; k < 1024; ++k)
        {
            const float db = juce::Decibels::gainToDecibels (buf[(size_t) k] / 512.0f, -120.0f);
            spec[(size_t) k] += (db > spec[(size_t) k] ? 0.6f : 0.15f) * (db - spec[(size_t) k]);
        }
        repaint();
    }
    OneCompProcessor& p;
    juce::dsp::FFT fft;
    juce::dsp::WindowingFunction<float> window;
    std::array<float, 4096> buf {};
    std::array<float, 1024> spec {};
    onecomp::DetectorEq eq;
    double rate = 48000.0, eqRate = 0.0;
    int slot = 0, selBand = -1;
    bool dragging = false;
    float u = 1.0f;
};
} // namespace ui
