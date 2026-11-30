#include "Heatmap.h"

namespace mm::ui
{
static constexpr int kNameWidth = 130;
static constexpr int kAxisHeight = 18;

Heatmap::Heatmap (MainContext& c) : ctx (c)
{
    setTooltip ("Each lane is a track (low frequencies at the bottom). Glowing boxes are clashes: click one for details.\n"
                "Mouse wheel: zoom time. Shift + wheel: zoom frequency. Drag: scroll. Double-click: reset view.");
    startTimerHz (4);
}

juce::Rectangle<int> Heatmap::laneArea() const
{
    return getLocalBounds().withTrimmedLeft (kNameWidth).withTrimmedBottom (kAxisHeight).reduced (2);
}

float Heatmap::xForTime (double t) const
{
    auto a = laneArea().toFloat();
    return a.getX() + (float) ((t - viewStart) / juce::jmax (1.0e-3, viewEnd - viewStart)) * a.getWidth();
}

float Heatmap::yForBand (const juce::Rectangle<float>& lane, double band) const
{
    const double n = bandHi - bandLo + 1;
    return lane.getBottom() - (float) ((band - bandLo) / n) * lane.getHeight();
}

void Heatmap::snapshotChanged()
{
    const auto& snap = *ctx.snap;
    if (followLive && ! snap.liveMode && snap.windowEnd > snap.windowStart && ! snap.capturing)
    {
        viewStart = snap.windowStart;
        viewEnd = snap.windowEnd;
    }
    if (isShowing())
        rebuildImages();
    else
        imagesDirty = true; // hidden tab: rebuild when it is shown again
}

void Heatmap::timerCallback()
{
    if (! isShowing())
        return;
    const bool scrolling = ctx.snap->liveMode || ctx.snap->capturing;
    // a snapshot usually just triggered a rebuild; don't immediately do it again
    if (imagesDirty || (scrolling && juce::Time::getMillisecondCounterHiRes() - lastRebuildMs > 200.0))
        rebuildImages();
}

void Heatmap::rebuildImages()
{
    auto* engine = ctx.proc.getMainEngine();
    if (engine == nullptr)
        return;
    imagesDirty = false;
    lastRebuildMs = juce::Time::getMillisecondCounterHiRes();
    const auto area = laneArea();
    std::vector<Lane> next;
    double latest = -1e9;
    engine->withHistory ([&] (const std::vector<TrackHistory>& hist)
    {
        for (auto& h : hist)
            if (! h.frames.empty())
                latest = juce::jmax (latest, (double) h.frames.rbegin()->first * MainEngine::kGridSeconds);

        if (followLive && (ctx.snap->liveMode || ctx.snap->capturing) && latest > -1e8)
        {
            const double span = juce::jmax (2.0, viewEnd - viewStart);
            viewEnd = latest + 0.25;
            viewStart = viewEnd - span;
        }
        const auto g0 = (juce::int64) std::floor (viewStart / MainEngine::kGridSeconds);
        const auto g1 = (juce::int64) std::ceil (viewEnd / MainEngine::kGridSeconds);
        const int cols = (int) juce::jlimit ((juce::int64) 1, (juce::int64) juce::jmax (1, area.getWidth()), g1 - g0);
        const int rows = bandHi - bandLo + 1;

        for (auto& h : hist)
        {
            Lane lane;
            lane.key = h.persistentId;
            lane.name = h.name;
            lane.colour = h.colour;
            lane.remote = h.remote;
            lane.image = juce::Image (juce::Image::RGB, cols, rows, true);
            juce::Image::BitmapData bd (lane.image, juce::Image::BitmapData::writeOnly);
            const auto base = juce::Colour (0xff101216);
            for (int x = 0; x < cols; ++x)
            {
                const auto g = g0 + (juce::int64) std::llround ((double) x / cols * (double) (g1 - g0));
                auto it = h.frames.find (g);
                if (it == h.frames.end())
                {
                    // look one cell either side so zoomed-out views stay filled
                    it = h.frames.find (g + 1);
                    if (it == h.frames.end())
                        continue;
                }
                for (int y = 0; y < rows; ++y)
                {
                    const int band = bandHi - y;
                    const float lvl = juce::jlimit (0.0f, 1.0f, (it->second[(size_t) band] + 80.0f) / 70.0f);
                    bd.setPixelColour (x, y, base.interpolatedWith (h.colour, lvl * lvl));
                }
            }
            next.push_back (std::move (lane));
        }
    });
    latestTime = latest;
    lanes = std::move (next);
    repaint();
}

void Heatmap::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    hits.clear();
    const auto& snap = *ctx.snap;
    auto area = laneArea().toFloat();

    if (lanes.empty())
    {
        g.setColour (colours::textDim);
        g.setFont (font (14.0f));
        g.drawFittedText ("No tracks yet. Put MaskMap in Send mode on your tracks and press play.\nEach track gets a lane here, and clashes light up.",
                          getLocalBounds().reduced (30), juce::Justification::centred, 3);
        return;
    }

    const float laneH = area.getHeight() / (float) lanes.size();
    std::map<juce::String, juce::Rectangle<float>> laneRects;
    for (size_t i = 0; i < lanes.size(); ++i)
    {
        auto lane = juce::Rectangle<float> (area.getX(), area.getY() + laneH * (float) i, area.getWidth(), laneH).reduced (0, 1.5f);
        laneRects[lanes[i].key] = lane;
        g.drawImage (lanes[i].image, lane, juce::RectanglePlacement::stretchToFit);
        auto nameBox = juce::Rectangle<float> (4.0f, lane.getY(), kNameWidth - 8.0f, lane.getHeight());
        g.setColour (lanes[i].colour);
        g.fillRoundedRectangle (nameBox.removeFromLeft (5).reduced (0, 2), 2.0f);
        nameBox.removeFromLeft (6);
        g.setColour (colours::text);
        g.setFont (font (juce::jmin (13.0f, laneH * 0.4f), true));
        g.drawFittedText (lanes[i].name + (lanes[i].remote ? "\n(not connected)" : ""), nameBox.toNearestInt(), juce::Justification::centredLeft, 2);
    }

    // frequency guide on the first lane
    if (! lanes.empty())
    {
        auto lane = laneRects[lanes.front().key];
        g.setFont (font (9.5f));
        for (double f : { 50.0, 200.0, 1000.0, 5000.0 })
        {
            const double b = std::log2 (f / 20.0) * 3.0;
            if (b < bandLo || b > bandHi)
                continue;
            const float y = yForBand (lane, b);
            g.setColour (juce::Colours::white.withAlpha (0.45f));
            g.drawText (formatFrequency (f).replace (" ", ""), juce::Rectangle<float> (lane.getRight() - 40, y - 6, 38, 12), juce::Justification::centredRight);
        }
    }

    // section markers
    for (auto& s : snap.sections)
    {
        const float x = xForTime (s.start);
        if (x < area.getX() || x > area.getRight())
            continue;
        g.setColour (colours::text.withAlpha (0.35f));
        g.drawVerticalLine ((int) x, area.getY(), area.getBottom());
        g.setColour (colours::text);
        g.setFont (font (10.5f));
        g.drawText (s.name, juce::Rectangle<float> (x + 3, area.getY(), 120, 12), juce::Justification::centredLeft);
    }

    // clash regions
    double maxScore = 0.01;
    for (auto& r : snap.regions)
        maxScore = juce::jmax (maxScore, r.score);
    for (auto& r : snap.regions)
    {
        const float heat = (float) juce::jlimit (0.0, 1.0, r.score / maxScore);
        const auto glow = juce::Colour (0xffffa726).interpolatedWith (juce::Colour (0xffff1744), juce::jmin (1.0f, heat * 1.4f))
                              .interpolatedWith (juce::Colours::white, juce::jmax (0.0f, heat - 0.75f) * 2.0f);
        const bool sel = r.key == selectedRegion;
        for (int t : { r.trackA, r.trackB })
        {
            if (t < 0 || t >= (int) snap.tracks.size())
                continue;
            auto it = laneRects.find (snap.tracks[(size_t) t].key);
            if (it == laneRects.end())
                continue;
            const auto lane = it->second;
            const float y0 = yForBand (lane, r.bandHi + 1), y1 = yForBand (lane, r.bandLo);
            for (auto& [t0, t1] : r.spans)
            {
                const float x0 = juce::jmax (area.getX(), xForTime (t0)), x1 = juce::jmin (area.getRight(), xForTime (t1));
                if (x1 <= x0)
                    continue;
                auto box = juce::Rectangle<float> (x0, juce::jmax (lane.getY(), y0), juce::jmax (2.0f, x1 - x0), juce::jmax (3.0f, y1 - y0));
                g.setColour (glow.withAlpha (0.25f + 0.35f * heat));
                g.fillRoundedRectangle (box, 2.0f);
                g.setColour (sel ? juce::Colours::white : glow);
                g.drawRoundedRectangle (box, 2.0f, sel ? 2.0f : 1.0f);
                hits.push_back ({ box.expanded (2), r.key });
            }
        }
    }

    // time axis
    auto axis = getLocalBounds().toFloat().removeFromBottom ((float) kAxisHeight).withTrimmedLeft ((float) kNameWidth);
    const double span = viewEnd - viewStart;
    double step = 1.0;
    for (double s : { 1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0 })
        if (span / s <= 10.0) { step = s; break; }
    g.setFont (font (10.0f));
    for (double t = std::ceil (viewStart / step) * step; t <= viewEnd; t += step)
    {
        const float x = xForTime (t);
        g.setColour (colours::outline);
        g.drawVerticalLine ((int) x, axis.getY(), axis.getY() + 4);
        g.setColour (colours::textDim);
        const int secs = (int) std::floor (juce::jmax (0.0, t));
        g.drawText (juce::String (secs / 60) + ":" + juce::String (secs % 60).paddedLeft ('0', 2), juce::Rectangle<float> (x - 20, axis.getY() + 3, 40, 12), juce::Justification::centred);
    }
}

void Heatmap::resized() { rebuildImages(); }

void Heatmap::mouseDown (const juce::MouseEvent& e)
{
    dragStart = e.position;
    dragViewStart = viewStart;
    dragViewEnd = viewEnd;
    for (auto it = hits.rbegin(); it != hits.rend(); ++it)
        if (it->box.contains (e.position))
        {
            selectedRegion = it->key;
            if (onRegionSelected)
                onRegionSelected (selectedRegion);
            repaint();
            return;
        }
}

void Heatmap::mouseDrag (const juce::MouseEvent& e)
{
    const double secsPerPx = (dragViewEnd - dragViewStart) / juce::jmax (1, laneArea().getWidth());
    const double dt = (e.position.x - dragStart.x) * secsPerPx;
    if (std::abs (e.position.x - dragStart.x) > 3)
    {
        followLive = false;
        viewStart = dragViewStart - dt;
        viewEnd = dragViewEnd - dt;
        rebuildImages();
    }
}

void Heatmap::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isShiftDown())
    {
        const int span = bandHi - bandLo;
        const int newSpan = juce::jlimit (5, kNumBands - 1, span + (w.deltaY > 0 ? -2 : 2));
        const double centreFrac = 1.0 - juce::jlimit (0.0, 1.0, (double) (e.position.y - laneArea().getY()) / laneArea().getHeight());
        const int centre = bandLo + (int) std::round (centreFrac * span);
        bandLo = juce::jlimit (0, kNumBands - 1 - newSpan, centre - newSpan / 2);
        bandHi = bandLo + newSpan;
    }
    else
    {
        const double factor = w.deltaY > 0 ? 0.8 : 1.25;
        const double pivot = viewStart + (e.position.x - laneArea().getX()) / juce::jmax (1, laneArea().getWidth()) * (viewEnd - viewStart);
        const double newSpan = juce::jlimit (2.0, 1200.0, (viewEnd - viewStart) * factor);
        const double frac = (pivot - viewStart) / juce::jmax (1.0e-3, viewEnd - viewStart);
        viewStart = pivot - frac * newSpan;
        viewEnd = viewStart + newSpan;
        if (! ctx.snap->liveMode)
            followLive = false;
    }
    rebuildImages();
}

void Heatmap::mouseDoubleClick (const juce::MouseEvent&)
{
    followLive = true;
    bandLo = 0;
    bandHi = kNumBands - 1;
    viewEnd = viewStart + 20.0;
    snapshotChanged();
}

void Heatmap::selectRegion (const juce::String& key)
{
    selectedRegion = key;
    for (auto& r : ctx.snap->regions)
        if (r.key == key && ! r.spans.empty())
        {
            const double t0 = r.spans.front().first, t1 = r.spans.back().second;
            const double span = juce::jlimit (10.0, 600.0, (t1 - t0) * 1.3 + 4.0);
            viewStart = (t0 + t1) * 0.5 - span * 0.5;
            viewEnd = viewStart + span;
            followLive = false;
            bandLo = juce::jmax (0, juce::jmin (r.bandLo - 6, kNumBands - 1 - 12));
            bandHi = juce::jmin (kNumBands - 1, juce::jmax (r.bandHi + 6, bandLo + 12));
        }
    if (onRegionSelected)
        onRegionSelected (key);
    rebuildImages();
}
} // namespace mm::ui
