#pragma once

#include <cmath>

namespace mm
{
enum class Severity { Balanced = 0, Slightly, Clearly, Way };

/** within +-1.5 dB balanced, 1.5-3 slightly, 3-6 clearly, >6 way over/under. */
inline Severity severityFor (float diffDb)
{
    const float a = std::abs (diffDb);
    if (a <= 1.5f) return Severity::Balanced;
    if (a <= 3.0f) return Severity::Slightly;
    if (a <= 6.0f) return Severity::Clearly;
    return Severity::Way;
}

inline const char* severityWord (Severity s, bool over)
{
    switch (s)
    {
        case Severity::Balanced: return "balanced";
        case Severity::Slightly: return over ? "slightly over" : "slightly under";
        case Severity::Clearly:  return over ? "clearly over" : "clearly under";
        case Severity::Way:      return over ? "way over" : "way under";
    }
    return "";
}
} // namespace mm
