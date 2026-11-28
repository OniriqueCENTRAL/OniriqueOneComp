#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "Controls.h"
#include "../PluginProcessor.h"

//==============================================================================
//  Les vues de ONECOMP (dans la DA ONIRIQUE) : la CHAÎNE des modules, l'ÉCRAN (niveaux qui défilent, réduction en
//  rideau, courbe de compression avec le seuil à saisir), le SÉLECTEUR DE STYLE, la vue SIDECHAIN (source, EQ de
//  détection sur le spectre de la clé). Tout se dessine à partir de l'échelle `u` (points × u = pixels).
//==============================================================================
namespace ui
{
using R = juce::Rectangle<float>;
inline juce::String fr (const char* s) { return juce::String::fromUTF8 (s); }

/** une modification de paramètre complète (geste d'automation compris) */
inline void setParam (juce::RangedAudioParameter& p, float plain)
{
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.convertTo0to1 (plain));
    p.endChangeGesture();
}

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
/** La CHAÎNE : une tuile par module (nom, style, ON, réduction en direct), « + » pour ajouter. Clic : choisir ;
    glisser : déplacer ; clic droit : renommer, dupliquer, copier, coller, parallèle, solo, retirer. */
class ChainStrip : public juce::Component, private juce::Timer
{
public:
    explicit ChainStrip (OneCompProcessor& proc) : p (proc) { startTimerHz (30); setRepaintsOnMouseActivity (true); }
    ~ChainStrip() override { stopTimer(); }
    std::function<void (int)> onSelect;
    void setScale (float s) { u = s; repaint(); }
    void setSelected (int s) { selected = s; repaint(); }

    void paint (juce::Graphics& g) override
    {
        const int n = p.moduleCount();
        text (g, "COMPRESSOR CHAIN", R (0, 0, 180 * u, 14 * u), font (Face::body, 9.5f * u, 0.2f), haze, juce::Justification::centredLeft);
        for (int i = 0; i < n; ++i)
        {
            auto r = tile (i);
            if (dragFrom == i && dragging) r = r.withX (dragX - grabDx);
            const bool sel = i == selected, on = p.value (params::id (i, "on")) > 0.5f;
            const bool par = i > 0 && p.value (params::id (i, "parallel")) > 0.5f;
            const int solo = juce::roundToInt (p.value (params::solo)) - 1;
            onirique::da::glass (g, r, 10 * u, u, false);
            if (sel) onirique::da::seg (g, r, 0.55f, 0.0f, u, 10 * u);
            else if (r.contains (getMouseXYRelative().toFloat())) { g.setColour (juce::Colours::white.withAlpha (0.04f)); g.fillRoundedRectangle (r, 10 * u); }
            // ON
            onirique::da::led (g, { r.getX() + 14 * u, r.getY() + 15 * u }, 5.0f * u, on ? 1.0f : 0.0f);
            const auto& st = onecomp::styles()[(size_t) juce::jlimit (0, (int) onecomp::styles().size() - 1, (int) p.value (params::id (i, "style")))];
            const auto name = p.moduleName (i).isNotEmpty() ? p.moduleName (i) : juce::String (st.name);
            text (g, juce::String (i + 1), R (r.getRight() - 22 * u, r.getY() + 6 * u, 16 * u, 14 * u), font (Face::mono, 9.5f * u), dim);
            text (g, name, R (r.getX() + 26 * u, r.getY() + 6 * u, r.getWidth() - 50 * u, 16 * u), font (Face::display, 10.5f * u, 0.06f),
                  on ? bone : haze, juce::Justification::centredLeft);
            text (g, juce::String (st.family) + (solo == i ? fr ("  ·  SOLO") : juce::String()), R (r.getX() + 26 * u, r.getY() + 22 * u, r.getWidth() - 34 * u, 12 * u),
                  font (Face::body, 8.5f * u, 0.16f), solo == i ? onirique::look::emberPink : dim, juce::Justification::centredLeft);
            // la réduction en direct
            const auto bar = R (r.getX() + 10 * u, r.getBottom() - 11 * u, r.getWidth() - 20 * u, 4 * u);
            g.setColour (juce::Colours::black.withAlpha (0.45f)); g.fillRoundedRectangle (bar, 2 * u);
            const float frac = juce::jlimit (0.0f, 1.0f, gr[(size_t) i] / 24.0f);
            g.setColour (accent.withAlpha (on ? 0.95f : 0.3f)); g.fillRoundedRectangle (bar.withWidth (std::max (0.0f, bar.getWidth() * frac)), 2 * u);
            // liaison avec le module précédent : flèche (série) ou crochet (parallèle)
            if (i > 0)
            {
                const auto prev = tile (i - 1);
                const float x0 = prev.getRight() + 2 * u, x1 = r.getX() - 2 * u, y = r.getCentreY();
                g.setColour (par ? onirique::look::emberPink : haze.withAlpha (0.6f));
                if (par)
                {
                    text (g, "||", R (x0, y - 8 * u, x1 - x0, 16 * u), font (Face::mono, 11 * u), onirique::look::emberPink);
                }
                else
                {
                    juce::Path a; a.startNewSubPath (x0 + 2 * u, y); a.lineTo (x1 - 3 * u, y);
                    a.startNewSubPath (x1 - 7 * u, y - 4 * u); a.lineTo (x1 - 3 * u, y); a.lineTo (x1 - 7 * u, y + 4 * u);
                    g.strokePath (a, juce::PathStrokeType (1.3f * u));
                }
            }
        }
        if (n < params::kSlots)
        {
            const auto r = tile (n).withWidth (44 * u);
            onirique::da::glass (g, r, 10 * u, u, false);
            const bool over = r.contains (getMouseXYRelative().toFloat());
            text (g, "+", r, font (Face::display, 18 * u), over ? onirique::look::emberPink : bone);
        }
        if (dragging)
        {
            const int to = dropIndex();
            const auto t = tile (to);
            g.setColour (onirique::look::emberPink);
            g.fillRect (R (t.getX() - 5 * u, t.getY(), 2 * u, t.getHeight()));
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int n = p.moduleCount();
        const int i = hit (e.position);
        if (i == n && n < params::kSlots && tile (n).withWidth (44 * u).contains (e.position)) { addMenu(); return; }
        if (i < 0 || i >= n) return;
        if (e.mods.isPopupMenu()) { moduleMenu (i); return; }
        const auto r = tile (i);
        if (juce::Point<float> (r.getX() + 14 * u, r.getY() + 15 * u).getDistanceFrom (e.position) < 9 * u)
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
    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int i = hit (e.position);
        if (i >= 0 && i < p.moduleCount()) rename (i);
    }

private:
    R tile (int i) const { const float w = 142 * u, gap = 26 * u; return R (i * (w + gap), 18 * u, w, getHeight() - 20 * u); }
    int hit (juce::Point<float> pt) const
    {
        for (int i = 0; i <= p.moduleCount() && i < params::kSlots; ++i) if (tile (i).contains (pt)) return i;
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
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe] (int r)
        {
            if (safe == nullptr || r < 1000) return;
            safe->p.addModule (r - 1000);
            safe->select (safe->p.moduleCount() - 1);
        });
    }

    void moduleMenu (int i)
    {
        juce::PopupMenu m;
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
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe, i, par, solo] (int r)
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

    void rename (int i)
    {
        auto* w = new juce::AlertWindow (fr ("Renommer le module"), {}, juce::MessageBoxIconType::NoIcon, this);
        w->addTextEditor ("name", p.moduleName (i), {});
        w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton (fr ("Annuler"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<ChainStrip> safe (this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, i] (int r)
        {
            if (safe != nullptr && r == 1) { safe->p.setModuleName (i, w->getTextEditorContents ("name")); safe->repaint(); }
        }), true);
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
    float u = 1.0f, dragX = 0.0f, grabDx = 0.0f;
    int selected = 0, dragFrom = -1, lastCount = 0;
    bool dragging = false;
    std::array<float, params::kSlots> gr {};
};

//==============================================================================
/** L'ÉCRAN du module choisi : à gauche, les niveaux qui défilent (entrée en voile, sortie en trait, réduction en rideau
    depuis le haut, seuil) ; à droite, la courbe de compression (seuil et genou), le point du niveau actuel. Glisser dans
    la courbe ou sur le trait de seuil : THRESHOLD. */
class Display : public juce::Component, private juce::Timer
{
public:
    explicit Display (OneCompProcessor& proc) : p (proc) { startTimerHz (60); }
    ~Display() override { stopTimer(); }
    void setScale (float s) { u = s; repaint(); }
    void setSlot (int s) { slot = s; std::fill (hin.begin(), hin.end(), -120.0f); std::fill (hout.begin(), hout.end(), -120.0f); std::fill (hgr.begin(), hgr.end(), 0.0f); repaint(); }

    void paint (juce::Graphics& g) override
    {
        const auto all = getLocalBounds().toFloat();
        const auto hist = histArea(), curve = curveArea();
        onirique::da::glass (g, hist, 12 * u, u);
        onirique::da::glass (g, curve, 12 * u, u);
        const float thr = p.value (params::id (slot, "thr"));
        // ---- l'historique
        {
            const auto r = hist.reduced (12 * u, 10 * u);
            auto yOf = [&] (float db) { return r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f); };
            for (float d : { -6.0f, -12.0f, -18.0f, -24.0f, -36.0f, -48.0f })
            {
                g.setColour (juce::Colours::white.withAlpha (0.05f));
                g.fillRect (R (r.getX(), yOf (d), r.getWidth(), 1.0f));
                text (g, juce::String ((int) d), R (r.getRight() - 30 * u, yOf (d) - 12 * u, 28 * u, 11 * u), font (Face::mono, 8.5f * u), dim, juce::Justification::centredRight);
            }
            const int N = (int) hin.size();
            const float dx = r.getWidth() / (float) (N - 1);
            juce::Path pin, pout, pgr;
            pin.startNewSubPath (r.getX(), r.getBottom());
            for (int k = 0; k < N; ++k) pin.lineTo (r.getX() + dx * k, yOf (hin[(size_t) ((head + k) % N)]));
            pin.lineTo (r.getRight(), r.getBottom()); pin.closeSubPath();
            g.setColour (haze.withAlpha (0.22f)); g.fillPath (pin);
            for (int k = 0; k < N; ++k)
            {
                const float x = r.getX() + dx * k, y = yOf (hout[(size_t) ((head + k) % N)]);
                if (k == 0) pout.startNewSubPath (x, y); else pout.lineTo (x, y);
            }
            g.setColour (bone.withAlpha (0.9f)); g.strokePath (pout, juce::PathStrokeType (1.3f * u));
            // la réduction : un rideau depuis le haut (24 dB = un tiers de la hauteur)
            pgr.startNewSubPath (r.getX(), r.getY());
            for (int k = 0; k < N; ++k) pgr.lineTo (r.getX() + dx * k, r.getY() + r.getHeight() * 0.33f * juce::jlimit (0.0f, 1.0f, hgr[(size_t) ((head + k) % N)] / 24.0f));
            pgr.lineTo (r.getRight(), r.getY()); pgr.closeSubPath();
            g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.75f), 0, r.getY(), accent.withAlpha (0.15f), 0, r.getY() + r.getHeight() * 0.33f, false));
            g.fillPath (pgr);
            // le seuil
            const float ty = yOf (thr);
            g.setColour (onirique::look::emberPink.withAlpha (thrHover || thrDrag ? 0.95f : 0.6f));
            const float dash[] { 6 * u, 4 * u };
            g.drawDashedLine (juce::Line<float> (r.getX(), ty, r.getRight(), ty), dash, 2, 1.2f * u);
            text (g, "THRESHOLD " + p.param (params::id (slot, "thr")).getCurrentValueAsText(), R (r.getX() + 6 * u, ty - 15 * u, 200 * u, 13 * u),
                  font (Face::mono, 9.5f * u), onirique::look::emberPink, juce::Justification::centredLeft);
            // la réduction maximale récente
            float grNow = 0.0f; for (int k = N - 8; k < N; ++k) grNow = std::max (grNow, hgr[(size_t) ((head + k) % N)]);
            text (g, "GR " + juce::String (-grNow, 1) + " dB", R (r.getRight() - 120 * u, r.getY() + 2 * u, 116 * u, 14 * u),
                  font (Face::mono, 11 * u), bone, juce::Justification::centredRight);
        }
        // ---- la courbe
        {
            const auto r = curve.reduced (16 * u);
            auto px = [&] (float db) { return r.getX() + r.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f); };
            auto py = [&] (float db) { return r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f); };
            g.setColour (juce::Colours::white.withAlpha (0.05f));
            for (float d = -48.0f; d < 0.0f; d += 12.0f) { g.fillRect (R (px (d), r.getY(), 1.0f, r.getHeight())); g.fillRect (R (r.getX(), py (d), r.getWidth(), 1.0f)); }
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.drawLine (px (-60), py (-60), px (0), py (0), 1.0f);
            const int st = (int) p.value (params::id (slot, "style"));
            const float ratio = p.value (params::id (slot, "ratio")), knee = p.value (params::id (slot, "knee")), range = p.value (params::id (slot, "range"));
            juce::Path c;
            for (int k = 0; k <= 120; ++k)
            {
                const float in = -60.0f + 0.5f * k, out = curveOut (st, thr, ratio, knee, range, in);
                if (k == 0) c.startNewSubPath (px (in), py (out)); else c.lineTo (px (in), py (out));
            }
            {
                juce::Path halo; juce::PathStrokeType (3.0f * u).createStrokedPath (halo, c);
                onirique::da::softGlow (g, halo, accent.withAlpha (0.7f), 9 * u);
            }
            g.setColour (bone); g.strokePath (c, juce::PathStrokeType (2.0f * u));
            // le seuil (poignée)
            const float tx = px (thr), tyy = py (curveOut (st, thr, ratio, knee, range, thr));
            g.setColour (onirique::look::emberPink.withAlpha (0.35f)); g.fillRect (R (tx, r.getY(), 1.0f, r.getHeight()));
            g.setColour (onirique::look::emberPink); g.fillEllipse (R (10 * u, 10 * u).withCentre ({ tx, tyy }));
            // le niveau actuel
            const float lv = hin[(size_t) ((head + (int) hin.size() - 1) % (int) hin.size())];
            if (lv > -60.0f)
            {
                g.setColour (bone);
                g.fillEllipse (R (7 * u, 7 * u).withCentre ({ px (lv), py (curveOut (st, thr, ratio, knee, range, lv)) }));
            }
            text (g, "IN", R (r.getRight() - 24 * u, r.getBottom() - 14 * u, 22 * u, 12 * u), font (Face::body, 8.5f * u, 0.16f), dim);
            text (g, "OUT", R (r.getX() + 2 * u, r.getY() + 2 * u, 30 * u, 12 * u), font (Face::body, 8.5f * u, 0.16f), dim, juce::Justification::centredLeft);
        }
        (void) all;
    }

    void mouseMove (const juce::MouseEvent& e) override { const bool h = nearThreshold (e.position); if (h != thrHover) { thrHover = h; repaint(); } }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (curveArea().contains (e.position) || nearThreshold (e.position))
        {
            thrDrag = true; p.param (params::id (slot, "thr")).beginChangeGesture(); mouseDrag (e);
        }
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! thrDrag) return;
        float db;
        if (curveArea().contains (e.mouseDownPosition))
        {
            const auto r = curveArea().reduced (16 * u);
            db = -60.0f + 60.0f * (e.position.x - r.getX()) / r.getWidth();
        }
        else
        {
            const auto r = histArea().reduced (12 * u, 10 * u);
            db = -60.0f + 60.0f * (r.getBottom() - e.position.y) / r.getHeight();
        }
        auto& prm = p.param (params::id (slot, "thr"));
        prm.setValueNotifyingHost (prm.convertTo0to1 (juce::jlimit (-60.0f, 0.0f, db)));
        repaint();
    }
    void mouseUp (const juce::MouseEvent&) override { if (thrDrag) { thrDrag = false; p.param (params::id (slot, "thr")).endChangeGesture(); } }

private:
    R histArea() const { return getLocalBounds().toFloat().withTrimmedRight (getHeight() + 12 * u); }
    R curveArea() const { return getLocalBounds().toFloat().removeFromRight ((float) getHeight()); }
    bool nearThreshold (juce::Point<float> pt) const
    {
        const auto r = histArea().reduced (12 * u, 10 * u);
        const float ty = r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (p.value (params::id (slot, "thr")) + 60.0f) / 60.0f);
        return r.contains (pt) && std::abs (pt.y - ty) < 6 * u;
    }
    void timerCallback() override
    {
        auto& m = p.module (slot);
        const int prev = (head + (int) hin.size() - 1) % (int) hin.size();
        const float i = onecomp::Module::take (m.meterIn, -200.0f), o = onecomp::Module::take (m.meterOut, -200.0f), gr = onecomp::Module::take (m.meterGr, -1.0f);
        // une image sans nouveau bloc audio garde la précédente (qui retombe doucement) : pas de faux trous
        hin[(size_t) head] = i > -199.0f ? std::max (i, hin[(size_t) prev] - 2.0f) : hin[(size_t) prev] - 1.0f;
        hout[(size_t) head] = o > -199.0f ? std::max (o, hout[(size_t) prev] - 2.0f) : hout[(size_t) prev] - 1.0f;
        hgr[(size_t) head] = gr >= 0.0f ? std::max (gr, hgr[(size_t) prev] - 0.6f) : std::max (0.0f, hgr[(size_t) prev] - 0.3f);
        head = (head + 1) % (int) hin.size();
        repaint();
    }
    OneCompProcessor& p;
    int slot = 0, head = 0;
    float u = 1.0f;
    bool thrHover = false, thrDrag = false;
    std::array<float, 360> hin {}, hout {}, hgr {};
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
            const bool over = r.contains (getMouseXYRelative().toFloat());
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
        text (g, fr ("EQ DE DÉTECTION  ·  le compresseur écoute cette courbe, le son n'est pas filtré"), R (r.getX(), r.getY(), r.getWidth(), 14 * u),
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
