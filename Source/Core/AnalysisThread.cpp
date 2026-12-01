#include "AnalysisThread.h"
#include <mutex>
#include <vector>
#include <algorithm>

namespace maskmap
{
    namespace
    {
        struct Worker;

        struct State
        {
            std::mutex lock;                      // held for a whole pass
            std::vector<AnalysisClient*> clients;
            std::unique_ptr<Worker> worker;
            bool manual = false;
        };

        State& state() { static State s; return s; }

        void runPassLocked (State& s)
        {
            for (auto* c : s.clients)
                c->runAnalysis();
        }

        struct Worker final : juce::Thread
        {
            Worker() : juce::Thread ("MaskMap analysis") {}

            void run() override
            {
                while (! threadShouldExit())
                {
                    wait (100);
                    if (threadShouldExit()) break;
                    auto& s = state();
                    const std::lock_guard<std::mutex> g (s.lock);
                    runPassLocked (s);
                }
            }
        };
    }

    void SharedAnalysisThread::addClient (AnalysisClient* c)
    {
        auto& s = state();
        const std::lock_guard<std::mutex> g (s.lock);
        if (std::find (s.clients.begin(), s.clients.end(), c) == s.clients.end())
            s.clients.push_back (c);

        if (! s.manual && s.worker == nullptr)
        {
            s.worker = std::make_unique<Worker>();
            s.worker->startThread (juce::Thread::Priority::low);
        }
    }

    void SharedAnalysisThread::removeClient (AnalysisClient* c)
    {
        auto& s = state();
        std::unique_ptr<Worker> toStop;
        {
            const std::lock_guard<std::mutex> g (s.lock); // waits for a running pass
            s.clients.erase (std::remove (s.clients.begin(), s.clients.end(), c), s.clients.end());
            if (s.clients.empty())
                toStop = std::move (s.worker);
        }
        if (toStop != nullptr)
            toStop->stopThread (2000);
    }

    void SharedAnalysisThread::setManualMode (bool manual)
    {
        auto& s = state();
        std::unique_ptr<Worker> toStop;
        {
            const std::lock_guard<std::mutex> g (s.lock);
            s.manual = manual;
            if (manual) toStop = std::move (s.worker);
        }
        if (toStop != nullptr) toStop->stopThread (2000);
    }

    void SharedAnalysisThread::runPassNow()
    {
        auto& s = state();
        const std::lock_guard<std::mutex> g (s.lock);
        runPassLocked (s);
    }

    int SharedAnalysisThread::getNumClients()
    {
        auto& s = state();
        const std::lock_guard<std::mutex> g (s.lock);
        return (int) s.clients.size();
    }
}
