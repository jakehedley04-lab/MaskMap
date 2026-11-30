#pragma once

#include "MainView.h"
#include <queue>

namespace mm::ui
{
/** What Tab 1 is currently showing: the whole window/capture or one section. */
struct DisplayedResult
{
    const Curve* mix = nullptr;
    SummaryArray diff {};
    BandArray bandDiff {};
    const EngineOutput* out = nullptr;
    bool valid = false;
};

class OverlayGraph : public juce::Component
{
public:
    explicit OverlayGraph (MainContext& c) : ctx (c) {}
    void setResult (const DisplayedResult& r) { result = r; repaint(); }
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverBand = -1; repaint(); }

private:
    juce::Rectangle<float> plot() const { return getLocalBounds().toFloat().reduced (34, 10).withTrimmedBottom (14); }
    float xForBand (double band) const;
    MainContext& ctx;
    DisplayedResult result;
    int hoverBand = -1;
};

class BandBars : public juce::Component
{
public:
    explicit BandBars (MainContext& c) : ctx (c) {}
    void setResult (const DisplayedResult& r) { result = r; repaint(); }
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }

private:
    MainContext& ctx;
    DisplayedResult result;
    int hover = -1;
};

class VerdictList : public juce::Component
{
public:
    explicit VerdictList (MainContext& c);
    void setVerdicts (const std::vector<Verdict>& v, bool showHint, const juce::String& emptyText);
    void resized() override;
    void paint (juce::Graphics&) override;
    void refreshButtons();

private:
    struct Row : public juce::Component
    {
        Row (MainContext& c, const Verdict& v);
        int heightForWidth (int w) const;
        void paint (juce::Graphics&) override;
        void resized() override;
        void refresh();
        MainContext& ctx;
        Verdict verdict;
        juce::TextButton showButton { "Show in MaskMap" }, recButton { "Recommended" };
    };

    MainContext& ctx;
    juce::Viewport viewport;
    juce::Component content;
    juce::OwnedArray<Row> rows;
    juce::Label hint, empty;
    juce::StringArray lastKeys;
};

class ReferenceTab : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer
{
public:
    explicit ReferenceTab (MainContext&);
    void snapshotChanged();
    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }

private:
    void timerCallback() override;
    void loadFiles (const juce::StringArray& files);
    void refreshReferences();
    void refreshSections();
    DisplayedResult currentResult() const;

    MainContext& ctx;
    MaskMapProcessor& proc;
    juce::TextButton loadButton { "Load reference..." }, liveButton { "Live" }, songButton { "Full song" }, captureButton { "Capture" },
        addMarkerButton { "Add marker here" }, removeMarkerButton { "Remove marker" };
    std::array<juce::TextButton, 3> refRemove;
    std::array<juce::Label, 3> refNames;
    juce::Label refInfo, statusInfo, lufsInfo, sectionLabel { {}, "Results for:" };
    juce::TextEditor markerName;
    juce::ComboBox sectionBox, markerBox;
    double progress = 0.0;
    juce::ProgressBar progressBar { progress };
    std::queue<juce::File> pendingFiles;
    std::unique_ptr<juce::FileChooser> chooser;

    OverlayGraph overlay;
    BandBars bars;
    VerdictList verdicts;
    bool dragOver = false;
    int lastRefCount = -1;
    int lastSectionCount = -1;
};
} // namespace mm::ui
