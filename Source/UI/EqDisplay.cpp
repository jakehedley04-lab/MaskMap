#include "EqDisplay.h"
#include "../Eq/EqDesign.h"

namespace mm::ui
{
EqDisplay::EqDisplay (MaskMapProcessor& p) : proc (p)
{
    spectrum.fill (kSilenceDb);
    cached = proc.getEqSettings();
    startTimerHz (30);
}

bool EqDisplay::sameBands (const EqSettings& a, const EqSettings& b)
{
    for (int i = 0; i < kNumEqBands; ++i)
    {
        const auto& x = a.bands[(size_t) i];
        const auto& y = b.bands[(size_t) i];
        if (x.on != y.on || x.type != y.type || x.freq != y.freq || x.gain != y.gain || x.q != y.q
            || x.threshold != y.threshold || x.recommended != y.recommended)
            return false;
    }
    return true;
}

void EqDisplay::timerCallback()
{
    if (! isShowing())
        return; // editor minimised / covered by another tab: no work at all

    bool dirty = false;
    const auto settings = proc.getEqSettings();
    if (! sameBands (settings, cached))
        dirty = true;
    cached = settings;

    const bool pass = proc.getPassthrough();
    dirty |= pass != lastPass;
    lastPass = pass;

    for (int i = 0; i < kNumEqBands; ++i)
        if (cached.bands[(size_t) i].isActive() && cached.bands[(size_t) i].type == BandType::DynamicBell)
        {
            const float g = proc.getDynamicGainDb (i);
            dirty |= std::abs (g - lastDynGain[(size_t) i]) > 0.05f;
            lastDynGain[(size_t) i] = g;
        }

    auto s = proc.getLiveSpectrum();
    for (int b = 0; b < kNumBands; ++b)
    {
        auto& v = spectrum[(size_t) b];
        const float target = s[(size_t) b];
        const float next = target > v ? target : v + (target - v) * 0.28f; // same decay speed as before at half the frame rate
        // only repaint for changes that are visible on the -90..-6 dB display
        if (std::abs (next - v) > 0.1f && (next > -91.0f || v > -91.0f))
            dirty = true;
        v = next;
    }

    if (dirty)
        repaint();
}

void EqDisplay::rebuildStaticCurve (juce::Rectangle<float> r, double sr)
{
    staticDb.clear();
    for (int x = (int) r.getX(); x <= (int) r.getRight(); x += 2)
    {
        const double f = freqForX ((float) x);
        double db = 0;
        for (int i = 0; i < kNumEqBands; ++i)
        {
            const auto& b = cached.bands[(size_t) i];
            if (b.isActive() && b.type != BandType::DynamicBell)
                db += bandResponseDb (b, f, sr);
        }
        staticDb.push_back ((float) db);
    }
    staticFor = cached;
    staticRect = r;
    staticRate = sr;
    staticValid = true;
}

juce::Rectangle<float> EqDisplay::plotArea() const { return getLocalBounds().toFloat().reduced (8.0f, 6.0f).withTrimmedBottom (14.0f); }

float EqDisplay::xForFreq (double f) const
{
    auto r = plotArea();
    return r.getX() + (float) (std::log (juce::jlimit (20.0, 20000.0, f) / 20.0) / std::log (1000.0)) * r.getWidth();
}

double EqDisplay::freqForX (float x) const
{
    auto r = plotArea();
    return 20.0 * std::pow (1000.0, juce::jlimit (0.0, 1.0, (double) ((x - r.getX()) / r.getWidth())));
}

float EqDisplay::yForDb (double db) const
{
    auto r = plotArea();
    return r.getCentreY() - (float) (db / kDbRange) * r.getHeight() * 0.5f;
}

double EqDisplay::dbForY (float y) const
{
    auto r = plotArea();
    return (r.getCentreY() - y) / (r.getHeight() * 0.5f) * kDbRange;
}

juce::Point<float> EqDisplay::handlePos (const EqBand& b) const
{
    const float g = isCutType (b.type) ? 0.0f : b.gain;
    return { xForFreq (b.freq), yForDb (g) };
}

int EqDisplay::hitTest (juce::Point<float> p) const
{
    for (int i = 0; i < kNumEqBands; ++i)
        if (cached.bands[(size_t) i].on && handlePos (cached.bands[(size_t) i]).getDistanceFrom (p) < 10.0f)
            return i;
    return -1;
}

void EqDisplay::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    auto r = plotArea();
    const double sr = juce::jmax (44100.0, proc.getCurrentSampleRate());

    // grid
    g.setFont (font (10.0f));
    for (double f : { 30.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
    {
        const float x = xForFreq (f);
        g.setColour (colours::outline.withAlpha (0.5f));
        g.drawVerticalLine ((int) x, r.getY(), r.getBottom());
        g.setColour (colours::textDim);
        g.drawText (formatFrequency (f).replace (" ", ""), juce::Rectangle<float> (x - 22, r.getBottom() + 1, 44, 12), juce::Justification::centred);
    }
    for (double db : { -12.0, -6.0, 0.0, 6.0, 12.0 })
    {
        const float y = yForDb (db);
        g.setColour (colours::outline.withAlpha (db == 0.0 ? 0.9f : 0.4f));
        g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
        g.setColour (colours::textDim);
        g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), juce::Rectangle<float> (r.getX() + 2, y - 7, 26, 14), juce::Justification::left);
    }

    // live spectrum (bottom-anchored, -90..-6 dBFS)
    {
        juce::Path p;
        p.startNewSubPath (r.getX(), r.getBottom());
        for (int b = 0; b < kNumBands; ++b)
        {
            const float lvl = juce::jlimit (0.0f, 1.0f, (spectrum[(size_t) b] + 90.0f) / 84.0f);
            p.lineTo (xForFreq (bandCentres()[(size_t) b]), r.getBottom() - lvl * r.getHeight());
        }
        p.lineTo (r.getRight(), r.getBottom());
        p.closeSubPath();
        g.setColour (proc.getTrackColour().withAlpha (0.22f));
        g.fillPath (p);
        g.setColour (proc.getTrackColour().withAlpha (0.5f));
        g.strokePath (p, juce::PathStrokeType (1.0f));
    }

    // EQ curve
    const bool pass = proc.getPassthrough();
    if (! staticValid || staticRect != r || staticRate != sr || ! sameBands (staticFor, cached))
        rebuildStaticCurve (r, sr);

    bool anyDynamic = false;
    for (auto& b : cached.bands)
        anyDynamic |= b.isActive() && b.type == BandType::DynamicBell;

    juce::Path curve;
    size_t step = 0;
    for (int x = (int) r.getX(); x <= (int) r.getRight(); x += 2, ++step)
    {
        double db = step < staticDb.size() ? staticDb[step] : 0.0;
        if (anyDynamic)
        {
            const double f = freqForX ((float) x);
            for (int i = 0; i < kNumEqBands; ++i)
            {
                const auto& b = cached.bands[(size_t) i];
                if (b.isActive() && b.type == BandType::DynamicBell)
                    db += bandResponseDb (b, f, sr, proc.getDynamicGainDb (i));
            }
        }
        const float y = juce::jlimit (r.getY(), r.getBottom(), yForDb (db));
        if (x == (int) r.getX()) curve.startNewSubPath ((float) x, y);
        else curve.lineTo ((float) x, y);
    }
    g.setColour ((pass ? colours::textDim : colours::text).withAlpha (pass ? 0.5f : 0.95f));
    g.strokePath (curve, juce::PathStrokeType (2.0f));

    // dynamic bells: also show the full amount as a dashed curve
    for (int i = 0; i < kNumEqBands; ++i)
    {
        const auto& b = cached.bands[(size_t) i];
        if (! b.isActive() || b.type != BandType::DynamicBell)
            continue;
        juce::Path dp;
        for (int x = (int) r.getX(); x <= (int) r.getRight(); x += 3)
        {
            const float y = yForDb (bandResponseDb (b, freqForX ((float) x), sr));
            if (x == (int) r.getX()) dp.startNewSubPath ((float) x, y);
            else dp.lineTo ((float) x, y);
        }
        juce::Path dashed;
        const float dashes[] = { 4.0f, 4.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, dp, dashes, 2);
        g.setColour ((b.recommended ? colours::recommended : colours::user).withAlpha (0.6f));
        g.fillPath (dashed);
    }

    // handles
    for (int i = 0; i < kNumEqBands; ++i)
    {
        const auto& b = cached.bands[(size_t) i];
        if (! b.on)
            continue;
        const auto p = handlePos (b);
        const auto c = b.recommended ? colours::recommended : colours::user;
        g.setColour (c.withAlpha (i == hover || i == selected ? 1.0f : 0.85f));
        g.fillEllipse (juce::Rectangle<float> (16, 16).withCentre (p));
        if (i == selected)
        {
            g.setColour (juce::Colours::white);
            g.drawEllipse (juce::Rectangle<float> (21, 21).withCentre (p), 1.5f);
        }
        g.setColour (juce::Colours::black);
        g.setFont (font (11.0f, true));
        g.drawText (juce::String (i + 1), juce::Rectangle<float> (16, 16).withCentre (p), juce::Justification::centred);
    }

    // legend
    g.setFont (font (11.0f));
    auto legend = r.removeFromTop (16).removeFromRight (290);
    g.setColour (colours::recommended);
    g.fillEllipse (legend.removeFromLeft (10).withSizeKeepingCentre (8, 8));
    g.setColour (colours::textDim);
    g.drawText ("From Recommended", legend.removeFromLeft (115), juce::Justification::centredLeft);
    g.setColour (colours::user);
    g.fillEllipse (legend.removeFromLeft (10).withSizeKeepingCentre (8, 8));
    g.setColour (colours::textDim);
    g.drawText ("Added or edited by you", legend, juce::Justification::centredLeft);

    if (pass)
    {
        g.setColour (colours::warn);
        g.setFont (font (13.0f, true));
        g.drawText ("Pass-through: you're hearing the original track", plotArea().removeFromTop (22), juce::Justification::centred);
    }
    else if (cached.isFlat())
    {
        g.setColour (colours::textDim);
        g.setFont (font (13.0f));
        g.drawText ("EQ is flat and switched off. Double-click to add a band, or press Recommended in the Main.",
                    plotArea().withSizeKeepingCentre (plotArea().getWidth(), 24), juce::Justification::centred);
    }
}

void EqDisplay::mouseDown (const juce::MouseEvent& e)
{
    dragging = hitTest (e.position);
    if (dragging >= 0)
    {
        selected = dragging;
        if (onSelectBand)
            onSelectBand (selected);
        repaint();
    }
}

void EqDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0)
        return;
    auto b = cached.bands[(size_t) dragging];
    b.freq = (float) freqForX (e.position.x);
    if (! isCutType (b.type))
        b.gain = (float) juce::jlimit (-18.0, 18.0, std::round (dbForY (e.position.y) * 10.0) / 10.0);
    b.recommended = false;
    cached.bands[(size_t) dragging] = b;
    proc.setBandFromUser (dragging, b);
    repaint(); // the timer only repaints on changes it sees, and cached already holds this one
}

void EqDisplay::mouseUp (const juce::MouseEvent&) { dragging = -1; }

void EqDisplay::mouseMove (const juce::MouseEvent& e)
{
    const int h = hitTest (e.position);
    if (h != hover)
    {
        hover = h;
        setMouseCursor (h >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void EqDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int h = hitTest (e.position);
    if (h >= 0)
    {
        auto b = cached.bands[(size_t) h];
        b.on = false;
        proc.setBandFromUser (h, b);
        return;
    }
    for (int i = 0; i < kNumEqBands; ++i)
        if (! cached.bands[(size_t) i].on)
        {
            EqBand b;
            b.on = true;
            b.type = BandType::Bell;
            b.freq = (float) freqForX (e.position.x);
            b.gain = (float) juce::jlimit (-18.0, 18.0, std::round (dbForY (e.position.y) * 10.0) / 10.0);
            b.q = 0.9f;
            proc.setBandFromUser (i, b);
            selected = i;
            if (onSelectBand)
                onSelectBand (i);
            return;
        }
}

void EqDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    int target = hitTest (e.position);
    if (target < 0)
        target = selected;
    if (target < 0 || ! cached.bands[(size_t) target].on)
        return;
    auto b = cached.bands[(size_t) target];
    b.q = juce::jlimit (0.1f, 10.0f, b.q * (1.0f + w.deltaY * 0.6f));
    proc.setBandFromUser (target, b);
}
} // namespace mm::ui
