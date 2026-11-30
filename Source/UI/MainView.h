#pragma once

#include "LookAndFeel.h"
#include "../Plugin/PluginProcessor.h"

namespace mm::ui
{
/** Shared state for the Main-mode tabs. */
struct MainContext
{
    explicit MainContext (MaskMapProcessor& p) : proc (p) {}

    MaskMapProcessor& proc;
    std::shared_ptr<const Snapshot> snap = std::make_shared<Snapshot>();
    std::function<void (const juce::String& regionKey)> showRegion;
    juce::Component* dialogParent = nullptr;

    const FixItem* findFix (const juce::String& key) const;
    juce::StringArray trackKeysForFix (const FixItem&) const;
    /** Plain-words preview of what Recommended would do for these tracks (for tooltips). */
    juce::String previewFor (const juce::StringArray& keys) const;
    bool canRecommend (const juce::StringArray& keys, juce::String& whyNot) const;
    /** Applies Recommended to each track, asking before overwriting hand edits. */
    void recommend (const juce::StringArray& keys);
    int trackIndex (const juce::String& key) const;
};

class ReferenceTab;
class MaskMapTab;

class MainView : public juce::Component, private juce::Timer
{
public:
    explicit MainView (MaskMapProcessor&);
    ~MainView() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void showTab (int index);

private:
    void timerCallback() override;

    MaskMapProcessor& proc;
    MainContext ctx;
    juce::TextButton tab1 { "Reference Check" }, tab2 { "MaskMap" };
    std::unique_ptr<ReferenceTab> referenceTab;
    std::unique_ptr<MaskMapTab> maskMapTab;
    int current = 0;
};
} // namespace mm::ui
