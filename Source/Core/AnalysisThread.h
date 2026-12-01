#pragma once

#include <juce_core/juce_core.h>

namespace maskmap
{
    /** Anything that wants analysis time on the shared background thread. */
    class AnalysisClient
    {
    public:
        virtual ~AnalysisClient() = default;
        virtual void runAnalysis() = 0; // called ~10 times a second on the shared thread
    };

    /** ONE low-priority background thread for every MaskMap instance in the
        process (G2). It wakes about 10 times a second, gives every client a
        turn, then sleeps. Clients must be removed before they're deleted;
        removeClient() waits for a running pass to finish, so it's safe. */
    struct SharedAnalysisThread
    {
        static void addClient (AnalysisClient*);
        static void removeClient (AnalysisClient*);

        /** Tests only: stop the real thread and drive passes by hand. */
        static void setManualMode (bool manual);
        static void runPassNow();

        static int getNumClients();
    };
}
