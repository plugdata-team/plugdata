#pragma once
#include <BinaryData.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include "Utility/Config.h"
#include "Utility/CachedStringWidth.h"

enum FontStyle {
    Regular,
    Bold,
    Semibold,
    Monospace,
    Tabular
};

struct Fonts {
    Fonts()
    {
        interTypeface = BinaryData::loadFont(BinaryData::InterVariable_ttf);
        monoTypeface = BinaryData::loadFont(BinaryData::RobotoMonoVariable_ttf);
        iconTypeface = BinaryData::loadFont(BinaryData::IconFont_ttf);
        emojiTypeface = BinaryData::loadFont(BinaryData::NotoEmoji_ttf);

        instance = this;

        monoFont = Font(FontOptions(monoTypeface));
        monoBoldFont = getWeightedFont(monoTypeface, 700.0f);
        updateDefaultFonts(interTypeface);
    }

    ~Fonts()
    {
        CachedStringWidth::clearCache();
    }

    // The current theme's font scale applies to all of these, except for icons
    static Font getDefaultFont(float const height = 14.0f) { return getScaledFont(instance->defaultFont, height); }
    static Font getBoldFont(float const height = 14.0f) { return getScaledFont(instance->boldFont, height); }
    static Font getSemiBoldFont(float const height = 14.0f) { return getScaledFont(instance->semiBoldFont, height); }
    static Font getTabularNumbersFont(float const height = 14.0f) { return getScaledFont(instance->tabularFont, height); }
    static Font getMonospaceFont(float const height = 14.0f) { return getScaledFont(instance->monoFont, height); }
    static Font getMonospaceBoldFont(float const height = 14.0f) { return getScaledFont(instance->monoBoldFont, height); }
    static Font getIconFont(float const height = 14.0f) { return Font(FontOptions(instance->iconTypeface).withHeight(height)); }

    // Uses Pd's line height for the patch font size, so that text takes up the same height with any font
    static Font getPatchFont(float const height, float const patchFontScale)
    {
        ScopedLock const lock(instance->fontLock);
        auto const [cached, isNew] = instance->patchFonts.try_emplace({ height, patchFontScale }, FontOptions());
        if (!isNew)
            return cached->second;

        auto const pdLineHeight = [&] {
            switch (roundToInt(patchFontScale * 12)) {
            case 8:
                return 10;
            case 10:
                return 11;
            case 16:
                return 19;
            case 24:
                return 26;
            case 36:
                return 41;
            default:
                return 14;
            }
        }();

        auto font = getDefaultFont(height * patchFontScale);
        auto const points = font.getHeightInPoints();
        auto const ascent = font.getAscentInPoints();
        auto const descent = font.getDescentInPoints();
        auto const extraSpace = (pdLineHeight * std::max(1.0f, instance->fontScale) - ascent - descent) / 2;

        font.setPointHeight(points);
        font.setAscentOverride((ascent + extraSpace) / points);
        font.setDescentOverride((descent + extraSpace) / points);
        return cached->second = font;
    }

    // For caching glyphs per font: ids are never reused, while a new typeface can get the address of a deleted one
    static uint32_t getFontId(Typeface::Ptr const& typeface)
    {
        static uint32_t lastId = 0;

        ScopedLock const lock(instance->fontLock);
        auto& ids = instance->fontIds;
        auto const entry = std::ranges::find(ids, typeface, &std::pair<Typeface::Ptr, uint32_t>::first);
        if (entry != ids.end())
            return entry->second;

        std::erase_if(ids, [](auto const& id) { return id.first->getReferenceCount() == 1; });
        return ids.emplace_back(typeface, ++lastId).second;
    }

    // Find a font that we ship, or one that is installed on the system
    static std::optional<Font> findFont(String const& name, float const height, int const style = Font::plain)
    {
        Font font(FontOptions(name, height, style));
        if (name == "Inter")
            font = Font(FontOptions(instance->interTypeface)).withStyle(style);
#if !JUCE_MAC && !JUCE_IOS
        else if (name == "DejaVu Sans Mono Bold") {
            if (!instance->dejaVuTypeface)
                instance->dejaVuTypeface = BinaryData::loadFont(BinaryData::DejaVuSansMono_Bold_ttf);
            font = Font(FontOptions(instance->dejaVuTypeface));
        }
#endif
        if (font.getTypefacePtr() == nullptr)
            return std::nullopt;

        return getScaledFont(font, height);
    }

    static void setDefaultFont(String const& name, float const scale)
    {
        if (name == instance->defaultFontName && scale == instance->fontScale)
            return;

        // macOS returns a substitute for missing fonts
        auto const font = findFont(name, 14.0f);
        auto const isInstalled = font && name.startsWithIgnoreCase(font->getTypefacePtr()->getName());
        {
            ScopedLock const lock(instance->fontLock);
            instance->defaultFontName = name;
            instance->fontScale = jlimit(0.8f, 1.2f, scale);
            instance->updateDefaultFonts(isInstalled ? font->getTypefacePtr() : instance->interTypeface);
        }
        CachedStringWidth::clearCache();
    }

    static float getStringWidth(String text, Font font)
    {
        return GlyphArrangement().getStringWidth(font, text);
    }

    static float getStringWidth(String text, float fontSize)
    {
        return GlyphArrangement().getStringWidth(getDefaultFont(fontSize), text);
    }

    static float getStringWidth(String text)
    {
        return GlyphArrangement().getStringWidth(getDefaultFont(), text);
    }

    static int getStringWidthInt(String text, Font font)
    {
        return GlyphArrangement().getStringWidth(font, text);
    }

    static int getStringWidthInt(String text, float fontSize)
    {
        return GlyphArrangement().getStringWidth(getDefaultFont(fontSize), text);
    }

    static int getStringWidthInt(String text)
    {
        return GlyphArrangement().getStringWidth(getDefaultFont(), text);
    }

    static Array<File> getFontsInFolder(File const& patchFile)
    {
        return patchFile.findChildFiles(File::findFiles, false, "*.ttf;*.otf;");
    }

    template<typename T>
    static void drawText(T* llgc, String const& text, Rectangle<float> bounds, Font const& font, Colour colour, Justification just = Justification::centredLeft)
    {
        typename T::ScopedAnchoredDraw anchor(*llgc, Rectangle<float>());
        llgc->setFill(colour);
        llgc->setFont(font);
        llgc->drawText(text, bounds, just);
    }

    template<typename T>
    static void drawText(T* llgc, String const& text, Point<float> pos, Font const& font, Colour colour, Justification just = Justification::centredLeft)
    {
        typename T::ScopedAnchoredDraw anchor(*llgc, Rectangle<float>());
        llgc->setFill(colour);
        llgc->setFont(font);
        llgc->drawText(text, pos, just);
    }


    static std::optional<Font> findFont(File const& dirToSearch, String const& typefaceFileName, float const height)
    {
        Array<File> fontFiles = dirToSearch.getParentDirectory().findChildFiles(File::findFiles, false, "*.ttf;*.otf;");
        for (auto font : fontFiles) {
            if (font.getFileNameWithoutExtension() == typefaceFileName) {
                auto it = fontTable.find(font.getFullPathName());
                if (it != fontTable.end()) {
                    return getScaledFont(it->second, height);
                }
                if (font.existsAsFile()) {
                    auto const fileStream = font.createInputStream();
                    if (fileStream == nullptr)
                        break;

                    MemoryBlock fontData;
                    fileStream->readIntoMemoryBlock(fontData);
                    auto typeface = Typeface::createSystemTypefaceFor(fontData.getData(), fontData.getSize());
                    auto cachedFont = fontTable.try_emplace(font.getFullPathName(), FontOptions(typeface));
                    return getScaledFont(cachedFont.first->second, height);
                }
            }
        }

        return std::nullopt;
    }

    // For drawing icons with icon font
    static void drawIcon(Graphics& g, String const& icon, Rectangle<int> const bounds, Colour const colour, int fontHeight = -1, bool const centred = true)
    {
        if (fontHeight < 0)
            fontHeight = bounds.getHeight() / 1.2f;

        auto const justification = centred ? Justification::centred : Justification::centredLeft;
        auto const font = Fonts::getIconFont(fontHeight);
        g.setFont(font);
        g.setColour(colour);
        g.drawText(icon, bounds, justification, false);
    }

    static void drawIcon(Graphics& g, String const& icon, int x, int y, int size, Colour const colour, int const fontHeight = -1, bool const centred = true)
    {
        drawIcon(g, icon, { x, y, size, size }, colour, fontHeight, centred);
    }

    static Font getFontFromStyle(FontStyle const style, float const height)
    {
        switch (style) {
        case Bold:
            return getBoldFont(height);
        case Semibold:
            return getSemiBoldFont(height);
        case Monospace:
            return getMonospaceFont(height);
        case Tabular:
            return getTabularNumbersFont(height);
        default:
            return getDefaultFont(height);
        }
    }

    // For drawing bold, semibold or thin text
    static void drawStyledTextSetup(Graphics& g, Colour const colour, FontStyle const style, int const fontHeight = 15)
    {
        g.setFont(getFontFromStyle(style, fontHeight));
        g.setColour(colour);
    }

    // rectangle float version
    static void drawStyledText(Graphics& g, String const& textToDraw, Rectangle<float> const bounds, Colour const colour, FontStyle const style, int const fontHeight = 15, Justification const justification = Justification::centredLeft)
    {
        drawStyledTextSetup(g, colour, style, fontHeight);
        g.drawText(textToDraw, bounds, justification);
    }

    // rectangle int version
    static void drawStyledText(Graphics& g, String const& textToDraw, Rectangle<int> const bounds, Colour const colour, FontStyle const style, int const fontHeight = 15, Justification const justification = Justification::centredLeft)
    {
        drawStyledTextSetup(g, colour, style, fontHeight);
        g.drawText(textToDraw, bounds, justification);
    }

    // int version
    static void drawStyledText(Graphics& g, String const& textToDraw, int const x, int const y, int const w, int const h, Colour const colour, FontStyle const style, int const fontHeight = 15, Justification const justification = Justification::centredLeft)
    {
        drawStyledTextSetup(g, colour, style, fontHeight);
        g.drawText(textToDraw, Rectangle<int>(x, y, w, h), justification);
    }

    // For drawing regular text
    static void drawText(Graphics& g, String const& textToDraw, Rectangle<float> const bounds, Colour const colour, int const fontHeight = 15, Justification const justification = Justification::centredLeft)
    {
        g.setFont(Fonts::getDefaultFont(fontHeight));
        g.setColour(colour);
        g.drawText(textToDraw, bounds, justification);
    }

    // For drawing regular text
    static void drawText(Graphics& g, String const& textToDraw, Rectangle<int> const bounds, Colour const colour, int const fontHeight = 15, Justification const justification = Justification::centredLeft)
    {
        g.setFont(Fonts::getDefaultFont(fontHeight));
        g.setColour(colour);
        g.drawText(textToDraw, bounds, justification);
    }

    static void drawText(Graphics& g, String const& textToDraw, int const x, int const y, int const w, int const h, Colour const colour, int const fontHeight = 15, Justification const justification = Justification::centredLeft)
    {
        drawText(g, textToDraw, Rectangle<int>(x, y, w, h), colour, fontHeight, justification);
    }

    static void drawFittedText(Graphics& g, String const& textToDraw, Rectangle<int> const bounds, Colour const colour, int const numLines = 1, float const minimumHoriontalScale = 1.0f, float const fontHeight = 15.0f, Justification const justification = Justification::centredLeft, FontStyle const style = FontStyle::Regular)
    {
        g.setFont(getFontFromStyle(style, fontHeight));
        g.setColour(colour);
        g.drawFittedText(textToDraw, bounds, justification, numLines, minimumHoriontalScale);
    }

    static void drawFittedText(Graphics& g, String const& textToDraw, int x, int y, int w, int h, Colour const& colour, int const numLines = 1, float const minimumHoriontalScale = 1.0f, int const fontHeight = 15, Justification const justification = Justification::centredLeft)
    {
        drawFittedText(g, textToDraw, { x, y, w, h }, colour, numLines, minimumHoriontalScale, fontHeight, justification);
    }

private:
    static bool supportsWeightVariable(Typeface::Ptr const& typeface)
    {
        if (typeface == nullptr)
            return false;

        constexpr auto weightTag = FontFeatureTag("wght");

        for (auto variable : typeface->getSupportedVariables()) {
            if (variable == weightTag)
                return true;
        }

        return false;
    }

    static Font getScaledFont(Font const& font, float const height)
    {
        ScopedLock const lock(instance->fontLock);
        return font.withHeight(height * instance->fontScale);
    }

    // Prepare the variants of the default typeface in advance, so we don't have to clone on every request
    void updateDefaultFonts(Typeface::Ptr const& typeface)
    {
        defaultFont = Font(FontOptions(typeface));
        tabularFont = Font(FontOptions(typeface).withFeatureEnabled(FontFeatureTag(1953396077u)));
        boldFont = getWeightedFont(typeface, 700.0f);
        semiBoldFont = getWeightedFont(typeface, 600.0f);
        updateFallbackFonts();
        patchFonts.clear();
    }

    // Families to try before handing over to the OS's own font fallback.
    StringArray getFallbackFamilies() const
    {
        StringArray families { emojiTypeface->getName() };

#if JUCE_MAC
        // macOS resolves Han characters to PingFang, which uses Apple's private 'hvgl' table which breaks JUCE's font fallback
        families.add("Hiragino Sans");    // CFF, Japanese + shared Han
        families.add("Hiragino Sans GB"); // CFF, simplified Chinese
#endif

        return families;
    }

    void updateFallbackFonts()
    {
        auto const families = getFallbackFamilies();
        boldFont.setPreferredFallbackFamilies(families);
        semiBoldFont.setPreferredFallbackFamilies(families);
        defaultFont.setPreferredFallbackFamilies(families);
    }

    static Font getWeightedFont(Typeface::Ptr const& typeface, float const weight)
    {
        if (typeface == nullptr)
            return Font(FontOptions()).boldened();

        Font font { FontOptions(typeface) };

        if (!supportsWeightVariable(typeface))
            return font.boldened();

        FontVariableSetting const settings[] { { "wght", weight } };

        if (auto weightedTypeface = typeface->cloneWithVariableSettings(settings); weightedTypeface != nullptr)
            return { FontOptions(weightedTypeface) };

        return font.boldened();
    }

    // This is effectively a singleton because it's loaded through SharedResourcePointer
    static inline Fonts* instance = nullptr;

    Typeface::Ptr interTypeface;
    Typeface::Ptr iconTypeface;
    Typeface::Ptr monoTypeface;
    Typeface::Ptr emojiTypeface;
#if !JUCE_MAC && !JUCE_IOS
    Typeface::Ptr dejaVuTypeface;
#endif

    // Patch silhouettes get measured on a background thread
    CriticalSection fontLock;
    String defaultFontName = "Inter";
    float fontScale = 1.0f;

    Font defaultFont { FontOptions() };
    Font tabularFont { FontOptions() };
    Font boldFont { FontOptions() };
    Font semiBoldFont { FontOptions() };
    Font monoFont { FontOptions() };
    Font monoBoldFont { FontOptions() };

    // Objects ask for their patch font on every sync
    std::map<std::pair<float, float>, Font> patchFonts;

    std::vector<std::pair<Typeface::Ptr, uint32_t>> fontIds;

    static inline auto fontTable = UnorderedMap<String, Font>();
};
