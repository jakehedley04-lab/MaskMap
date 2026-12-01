#pragma once

#include "Widgets.h"

namespace maskmap { class MainEngine; }

namespace maskmap::ui
{
    /** One lane per track, time across, frequency up. Drawn into a cached
        image; only new columns are added as data arrives (D2). */
    class Heatmap final : public juce::Component, private juce::ScrollBar::Listener
    {
    public:
        Heatmap();
        std::function<MainEngine*()> getEngine;
        std::function<void (int clashIndex)> onSelect;

        void update (const MainResults& r, uint32_t historyCounter);
        void selectClash (int index);
        void zoom (int delta);
        void setFollow (bool f) { follow = f; }
        bool isFollowing() const { return follow; }

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    private:
        void scrollBarMoved (juce::ScrollBar*, double) override;
        void renderColumns (int64_t fromSlot, int64_t toSlot);
        void fullRedraw();
        juce::Rectangle<int> plotArea() const;
        float pxPerSlot() const { return zoomLevels[(size_t) zoomIndex]; }
        int laneHeight() const { return 16 + kNumBands * 2; }
        void updateScrollbars();

        struct LaneView { int lane; juce::String name; juce::Colour colour; BandArray regionScore {}; };
        std::vector<LaneView> shown;
        std::vector<ClashRegion> clashes;
        std::vector<Marker> markers;
        std::array<float, 4> zoomLevels { 0.5f, 1.0f, 2.0f, 4.0f };
        int zoomIndex = 2;
        double viewStart = 0;
        int laneScroll = 0;
        bool follow = true;
        int selected = -1;
        int64_t drawnNewest = -1, newest = -1;
        uint32_t lastCounter = 0;
        juce::String laneSig;
        juce::Image image;
        juce::ScrollBar hbar { false }, vbar { true };
        bool updatingBars = false;
    };

    class MaskMapTab final : public juce::Component
    {
    public:
        MaskMapTab();
        void update (const MainResults& r, uint32_t historyCounter);
        void showClash (int index);
        Heatmap& getHeatmap() { return heatmap; }

        void paint (juce::Graphics&) override;
        void resized() override;

    private:
        void describeSelection();
        Heatmap heatmap;
        juce::TextButton zoomIn { "+" }, zoomOut { "-" }, followBtn { "Follow playback" };
        juce::Label caption, info, balanceCaption, planCaption, optionalNote;
        RowList balance, plan;
        std::shared_ptr<const MainResults> last;
        int selectedClash = -1;
    };
}
