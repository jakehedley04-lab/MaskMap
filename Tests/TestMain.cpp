#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include "Comms/Registry.h"

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    mm::Registry::setManualMode (true);

    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);
    if (argc > 1)
        runner.runTestsInCategory (argv[1]);
    else
        runner.runAllTests();

    int failures = 0, passes = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
    {
        auto* r = runner.getResult (i);
        failures += r->failures;
        passes += r->passes;
    }
    std::cout << "\n==== " << passes << " checks passed, " << failures << " failed ====" << std::endl;
    return failures == 0 ? 0 : 1;
}
