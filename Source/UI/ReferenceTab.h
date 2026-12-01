#pragma once

#include "Graphs.h"

namespace maskmap::ui
{
    /** One of the three reference slots. */
    class RefSlot final : public juce::Component
    {
    public:
        RefSlot();
        void setInfo (const RefInfo&);
        std::function<void()> onLoad, onRemove;
        void paint (juce::Graphics&) override;
        void resized() override;
    private:
        juce::Label name, detail;
        FlatBar bar;
        juce::TextButton load { "Load..." }, remove { "Remove" };
        bool empty = true;
    };

    /** Marker list editor shown in a pop-up callout. */
    class SectionsEditor final : public juce::Component, private juce::Timer
    {
    public:
        struct Callbacks
        {
            std::function<std::shared_ptr<const MainResults>()> getResults;
            std::function<void (const juce::String&)> add;
            std::function<void (int, const juce::String&)> rename;
            std::function<void (int)> remove;
            std::function<void()> suggest;
        };
        explicit SectionsEditor (Callbacks);
        void resized() override;
        void paint (juce::Graphics&) override;
    private:
        void timerCallback() override;
        void rebuild (const std::vector<Marker>&);
        Callbacks cb;
        juce::ComboBox nameBox;
        juce::TextButton addBtn { "Add marker at playhead" }, suggestBtn { "Suggest sections" };
        juce::Label hint;
        juce::OwnedArray<juce::Label> names, times;
        juce::OwnedArray<juce::TextButton> deletes;
        juce::String signature;
    };

    class ReferenceTab final : public juce::Component, public juce::FileDragAndDropTarget
    {
    public:
        ReferenceTab();
        void update (const MainResults&);

        std::function<void (int, const juce::File&)> onLoadReference;
        std::function<void (int)> onRemoveReference;
        std::function<void (bool)> onLiveMode;
        std::function<void (bool)> onCapture;
        std::function<void (int)> onSelectSection;
        std::function<void (int)> onShowInMaskMap;
        SectionsEditor::Callbacks sectionCallbacks;

        void paint (juce::Graphics&) override;
        void resized() override;

        bool isInterestedInFileDrag (const juce::StringArray& files) override;
        void filesDropped (const juce::StringArray& files, int x, int y) override;
        void fileDragEnter (const juce::StringArray&, int, int) override { dragging = true; repaint(); }
        void fileDragExit (const juce::StringArray&) override { dragging = false; repaint(); }

    private:
        void chooseFile (int slot);

        RefSlot slots[3];
        juce::TextButton liveBtn { "Live" }, songBtn { "Full song" }, captureBtn { "Capture" }, sectionsBtn { "Sections..." };
        juce::ComboBox sectionBox;
        juce::Label loudness, verdictsCaption, dropHint;
        OverlayGraph overlay;
        BandBars bars;
        RowList verdicts;
        std::unique_ptr<juce::FileChooser> chooser;
        bool dragging = false, capturing = false;
        std::array<RefInfo, 3> lastRefs {};
        juce::String sectionSig;
    };
}
