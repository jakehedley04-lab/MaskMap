#include "MainView.h"
#include "ReferenceTab.h"
#include "MaskMapTab.h"

namespace mm::ui
{
// ============================================================================ MainContext
const FixItem* MainContext::findFix (const juce::String& key) const
{
    for (auto& f : snap->out.fixes)
        if (f.key == key)
            return &f;
    return nullptr;
}

int MainContext::trackIndex (const juce::String& key) const
{
    for (int i = 0; i < (int) snap->tracks.size(); ++i)
        if (snap->tracks[(size_t) i].key == key)
            return i;
    return -1;
}

juce::StringArray MainContext::trackKeysForFix (const FixItem& f) const
{
    juce::StringArray keys;
    for (auto& m : f.moves)
        if (m.track >= 0 && m.track < (int) snap->tracks.size())
            keys.addIfNotAlreadyThere (snap->tracks[(size_t) m.track].key);
    return keys;
}

juce::String MainContext::previewFor (const juce::StringArray& keys) const
{
    juce::StringArray lines;
    for (auto& k : keys)
    {
        auto p = proc.getPlan (k);
        const auto name = p.trackName.isNotEmpty() ? p.trackName : juce::String ("Track");
        if (p.possible)
            lines.add (name + ": " + p.preview + (p.handEdited ? "  (you've edited this EQ by hand; you'll be asked first)" : ""));
        else
            lines.add (name + ": " + p.reason);
    }
    return lines.joinIntoString ("\n");
}

bool MainContext::canRecommend (const juce::StringArray& keys, juce::String& whyNot) const
{
    juce::StringArray reasons;
    for (auto& k : keys)
    {
        auto p = proc.getPlan (k);
        if (p.possible)
            return true;
        reasons.add (p.reason);
    }
    whyNot = keys.isEmpty() ? juce::String ("There's no track-level fix for this one. Use the mix bus, or connect Sends.")
                            : reasons.joinIntoString ("\n");
    return false;
}

void MainContext::recommend (const juce::StringArray& keys)
{
    for (auto& k : keys)
    {
        auto p = proc.getPlan (k);
        if (! p.possible)
            continue;
        if (! p.handEdited)
        {
            proc.applyRecommended (k, false);
            continue;
        }
        auto options = juce::MessageBoxOptions()
                           .withIconType (juce::MessageBoxIconType::QuestionIcon)
                           .withTitle ("Replace your EQ edits?")
                           .withMessage ("You've edited the EQ on " + p.trackName + " by hand. Replace your edits with the recommended settings?\n\nPlanned: " + p.preview)
                           .withButton ("Replace my edits")
                           .withButton ("Keep my edits")
                           .withAssociatedComponent (dialogParent);
        auto* procPtr = &proc;
        juce::AlertWindow::showAsync (options, [procPtr, k] (int result)
        {
            if (result == 1)
                procPtr->applyRecommended (k, true);
        });
    }
}

// ============================================================================ MainView
MainView::MainView (MaskMapProcessor& p) : proc (p), ctx (p)
{
    ctx.dialogParent = this;
    ctx.showRegion = [this] (const juce::String& key)
    {
        showTab (1);
        maskMapTab->selectRegion (key);
    };
    referenceTab = std::make_unique<ReferenceTab> (ctx);
    maskMapTab = std::make_unique<MaskMapTab> (ctx);
    addAndMakeVisible (*referenceTab);
    addChildComponent (*maskMapTab);

    for (auto* b : { &tab1, &tab2 })
    {
        styleToggleButton (*b, colours::accent);
        addAndMakeVisible (b);
    }
    tab1.onClick = [this] { showTab (0); };
    tab2.onClick = [this] { showTab (1); };
    tab1.setTooltip ("Compare your mix with a reference track, in plain English.");
    tab2.setTooltip ("See which tracks are fighting, where and when, and fix them.");
    showTab (0);
    startTimerHz (10); // the engine publishes at most 4 snapshots a second
}

MainView::~MainView() = default;

void MainView::showTab (int index)
{
    current = index;
    tab1.setToggleState (index == 0, juce::dontSendNotification);
    tab2.setToggleState (index == 1, juce::dontSendNotification);
    referenceTab->setVisible (index == 0);
    maskMapTab->setVisible (index == 1);
}

void MainView::timerCallback()
{
    if (auto* e = proc.getMainEngine())
    {
        auto s = e->getSnapshot();
        if (s != ctx.snap)
        {
            ctx.snap = s;
            referenceTab->snapshotChanged();
            maskMapTab->snapshotChanged();
        }
    }
}

void MainView::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
}

void MainView::resized()
{
    auto r = getLocalBounds();
    auto tabs = r.removeFromTop (34).reduced (10, 3);
    tab1.setBounds (tabs.removeFromLeft (170));
    tabs.removeFromLeft (6);
    tab2.setBounds (tabs.removeFromLeft (170));
    referenceTab->setBounds (r);
    maskMapTab->setBounds (r);
}
} // namespace mm::ui
