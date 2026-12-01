/*
 // Copyright (c) 2026 Timothy Schoen, Wasted Audio
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

#include <regex>
#include <juce_core/juce_core.h>


namespace Validators {
    inline bool isVersion(juce::String const& text)
    {
        static std::regex const pattern(R"(^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)([-+][0-9A-Za-z.]+)?$)");
        return std::regex_match(text.toStdString(), pattern);
    }

    inline bool isEmail(juce::String const& text)
    {
        static std::regex const pattern(R"(^[A-Za-z0-9._%+\-]+@[A-Za-z0-9\-]+(\.[A-Za-z0-9\-]+)+$)");
        return std::regex_match(text.toStdString(), pattern);
    }

    inline bool isHttpUrl(juce::String const& text)
    {
        static std::regex const pattern(
            R"(^https?://([A-Za-z0-9]([A-Za-z0-9\-]*[A-Za-z0-9])?\.)+[A-Za-z]{2,}(:\d{1,5})?(/[^\s]*)?$)");
        return std::regex_match(text.toStdString(), pattern);
    }
}
