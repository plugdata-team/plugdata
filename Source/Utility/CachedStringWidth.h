/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

// Calculating string widths is expensive, so remember them per font. Fonts clears this when the default font or font scale changes
struct CachedStringWidth {

    static float calculateSingleLineWidth(Font const& font, String const& singleLine)
    {
        std::lock_guard lock(cacheMutex);
        auto entry = std::ranges::find_if(cache, [&font](auto const& fontCache) { return fontCache.first == font; });
        if (entry == cache.end())
            entry = cache.insert(cache.end(), { font, {} });

        // Comparing fonts is slow, so keep the ones that are asked for most at the front
        std::rotate(cache.begin(), entry, entry + 1);

        auto const [width, isNew] = cache.front().second.try_emplace(hash(singleLine), 0.0f);
        if (isNew)
            width->second = GlyphArrangement::getStringWidth(font, singleLine);

        return width->second;
    }

    static float calculateStringWidth(Font const& font, String const& string)
    {
        float maximumLineWidth = 7;
        for (auto const& line : StringArray::fromLines(string)) {
            maximumLineWidth = std::max(calculateSingleLineWidth(font, line), maximumLineWidth);
        }

        return maximumLineWidth;
    }

    static void clearCache()
    {
        std::lock_guard lock(cacheMutex);
        cache.clear();
    }

private:
    static inline std::vector<std::pair<Font, UnorderedMap<hash32, float>>> cache;
    static inline std::mutex cacheMutex;
};
