/*
 // Copyright (c) 2021-2023 Timothy Schoen and Alex Mitchell
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
*/

#include "OfflineObjectRenderer.h"
#include <string_view>
#include <juce_cryptography/juce_cryptography.h>
#include "Constants.h"
#include "PluginEditor.h"

#include "Pd/Interface.h"
#include "Pd/Patch.h"
#include <g_all_guis.h>

#include "Utility/Fonts.h"
#include "Utility/CachedStringWidth.h"
#include "Objects/ObjectBase.h"
#include "PluginProcessor.h"
#include "Objects/IEMHelper.h"
#include "Objects/CanvasObject.h"

ImageWithOffset OfflineObjectRenderer::patchToMaskedImage(PlugDataLook const& look, String const& patch, float const scale, bool const makeInvalidImage)
{
    auto const image = patchToTempImage(patch, scale);
    auto const width = image.image.getWidth();
    auto const height = image.image.getHeight();
    auto const output = Image(Image::ARGB, width, height, true);

    Graphics g(output);
    g.reduceClipRegion(image.image, AffineTransform());
    auto const backgroundColour = look.getColours().objectSelectedOutlineColour.withAlpha(0.3f);
    g.fillAll(backgroundColour);

    if (makeInvalidImage) {
        AffineTransform rotate;
        rotate = rotate.rotated(MathConstants<float>::pi / 4.0f);
        g.addTransform(rotate);
        float const diagonalLength = std::sqrt(width * width + height * height);
        g.setColour(backgroundColour.darker(3.0f));
        constexpr auto stripeWidth = 20.0f;
        for (float x = -diagonalLength; x < diagonalLength; x += stripeWidth * 2) {
            g.fillRect(x, -diagonalLength, stripeWidth, diagonalLength * 2);
        }
        g.addTransform(rotate.inverted());
    }

    return ImageWithOffset(output, image.offset);
}

bool OfflineObjectRenderer::parseGraphSize(String const& objectText, Rectangle<int>& bounds, GraphSizes& sizes)
{
    auto const patchName = objectText.upToFirstOccurrenceOf(" ", false, false).upToFirstOccurrenceOf(";", false, false).upToFirstOccurrenceOf("\\", false, false);
    if (patchName.isEmpty())
        return false;

    auto [entry, inserted] = sizes.try_emplace(patchName);
    if (inserted) {
        auto const patchFile = pd::Library::findPatch(patchName);
        if (patchFile != File()) {
            // Graph dimensions are on the last line. Avoid allocating and
            // tokenizing the rest of the abstraction.
            auto const patch = patchFile.loadFileAsString().trimEnd();
            auto const line = patch.fromLastOccurrenceOf("\n", false, false).fromLastOccurrenceOf("\r", false, false);
            auto const tokens = StringArray::fromTokens(line, true);
            if (tokens.size() >= 8 && tokens[0] == "#X" && tokens[1] == "coords" && tokens[6].containsOnly("-0123456789") && tokens[7].containsOnly("-0123456789"))
                entry->second = Point<int>(tokens[6].getIntValue(), tokens[7].getIntValue());
        }
    }

    if (!entry->second)
        return false;
    bounds = bounds.withSize(entry->second->x, entry->second->y);
    return true;
}

void OfflineObjectRenderer::parsePatch(String const& patch, int limit, int targetDepth, std::function<void(PatchItemType, StringArray&)> callback)
{
    int canvasDepth = patch.startsWith("#N canvas") ? -1 : 0;

    auto isStartingCanvas = [](StringArray const& tokens) {
        return tokens[0] == "#N" && tokens[1] == "canvas" && tokens.size() >= 6 && tokens[2].containsOnly("-0123456789") && tokens[3].containsOnly("-0123456789") && tokens[4].containsOnly("-0123456789") && tokens[5].containsOnly("-0123456789");
    };

    auto isEndingCanvas = [](StringArray const& tokens) {
        return tokens[0] == "#X" && tokens[1] == "restore" && tokens.size() >= 4 && tokens[2].containsOnly("-0123456789") && tokens[3].containsOnly("-0123456789");
    };

    auto isGraphCoords = [](StringArray const& tokens) {
        return tokens[0] == "#X" && tokens[1] == "coords" && tokens.size() >= 7 && tokens[5].containsOnly("-0123456789") && tokens[6].containsOnly("-0123456789");
    };

    Rectangle<int> nextGraphCoords;
    String canvasName;
    bool hasGraphCoords = false;
    int objectCount = 0;
    std::string_view remaining(patch.toRawUTF8());
    while (!remaining.empty() && (limit < 0 || objectCount < limit)) {
        auto const end = remaining.find_first_of("\r\n");
        auto line = remaining.substr(0, end);
        remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end + 1);

        if (!line.starts_with("#X") && !line.starts_with("#N"))
            continue;
        if (line.starts_with("#X connect ")) {
            ++objectCount;
            continue;
        }

        // Ignore nested content, but keep track of canvas boundaries and
        // graph coordinates so the parent still gets a subpatch rectangle.
        if (canvasDepth != targetDepth && line.starts_with("#X ")
            && !line.starts_with("#X restore ") && !line.starts_with("#X coords ")) {
            ++objectCount;
            continue;
        }

        line = line.substr(0, line.rfind(';'));
        auto tokens = StringArray::fromTokens(String::fromUTF8(line.data(), static_cast<int>(line.size())), true);
        if (isStartingCanvas(tokens)) {
            if (tokens.size() > 6)
                canvasName = tokens[6];
            ++canvasDepth;
        } else if (isGraphCoords(tokens)) {
            nextGraphCoords = Rectangle<int>(tokens[6].getIntValue(), tokens[7].getIntValue());
            hasGraphCoords = true;
        } else if (isEndingCanvas(tokens)) {
            --canvasDepth;
            if (canvasDepth == targetDepth) {
                tokens.add(String(hasGraphCoords ? nextGraphCoords.getWidth() : canvasName.length() * 12));
                tokens.add(String(hasGraphCoords ? nextGraphCoords.getHeight() : 24));
                callback(Object, tokens);
            }
            hasGraphCoords = false;
            ++objectCount;
        } else if (tokens.size() >= 4 && tokens[0] == "#X" && tokens[1] != "f" && tokens[1] != "connect"
                   && tokens[2].containsOnly("-0123456789") && tokens[3].containsOnly("-0123456789")) {
            if (canvasDepth == targetDepth)
                callback(tokens[1] == "text" ? Comment : tokens[1] == "msg" ? Message : Object, tokens);
            ++objectCount;
        }
    }
}

SmallArray<Rectangle<int>> OfflineObjectRenderer::getObjectBoundsForPatch(String const& patch, int limit, GraphSizes* sizes)
{
    SmallArray<Rectangle<int>> objectBounds;
    GraphSizes localSizes;
    auto& graphSizes = sizes ? *sizes : localSizes;
    parsePatch(patch, limit, 0, [&](PatchItemType, StringArray& tokens) {
        if ((tokens[1] == "floatatom" || tokens[1] == "symbolatom" || tokens[1] == "listatom") && tokens.size() > 11) {
            auto const height = tokens[11].getIntValue();
            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), tokens[4].getIntValue() * sys_fontwidth(height) + 3, (height == 0 ? 12 : height) + 7));
            return;
        }

        if (tokens[1] == "text") {
            StringArray textString;
            textString.addArray(tokens, 4, tokens.size() - 2 - 4);

            int textAreaWidth = 0;
            int lines = 1;

            // calcuate the length of the text string:
            // if char number is specified, then use that
            // if it's not, then it's auto sizing, which is max of 92 chars, or min of the text length
            if (tokens[tokens.size() - 2] == "f") {
                textAreaWidth = tokens[tokens.size() - 1].getIntValue() * 8;
            } else {
                int autoWidth = 0;
                for (auto const& text : textString) {
                    autoWidth += jmax(7.0f, CachedStringWidth::calculateSingleLineWidth(Fonts::getDefaultFont(15), text + " "));
                }
                textAreaWidth = jmin(92 * 8, autoWidth);
            }

            int wordsInLine = 1;
            int lineWidth = 0;
            int wordIdx = 0;
            while (wordIdx < textString.size()) {
                lineWidth += jmax(7.0f, CachedStringWidth::calculateSingleLineWidth(Fonts::getDefaultFont(15), textString[wordIdx] + " "));
                if (lineWidth > textAreaWidth) {
                    if (wordsInLine == 1) {
                        break;
                    }
                    lines++;
                }
                wordIdx++;
                wordsInLine++;
            }
            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), textAreaWidth, lines * 12));
            return;
        }
        switch (hash(tokens[4])) {
        case hash("restore"): {
            if (tokens.size() < 6)
                break;
            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), tokens[4].getIntValue(), tokens[5].getIntValue()));
            break;
        }
        case hash("bng"):
        case hash("tgl"):
        case hash("knob"): {
            if (tokens.size() < 6)
                break;
            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), tokens[5].getIntValue(), tokens[5].getIntValue()));
            break;
        }
        case hash("vradio"): {
            if (tokens.size() < 9)
                break;
            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), tokens[5].getIntValue(), tokens[5].getIntValue() * tokens[8].getIntValue()));
            break;
        }
        case hash("hradio"): {
            if (tokens.size() < 9)
                break;
            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), tokens[5].getIntValue() * tokens[8].getIntValue(), tokens[5].getIntValue()));
            break;
        }
        case hash("numbox~"):
        case hash("cnv"): {
            if (tokens.size() < 8)
                break;
            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), tokens[6].getIntValue(), tokens[7].getIntValue()));
            break;
        }
        case hash("graph"):
        case hash("vu"):
        case hash("hsl"):
        case hash("vsl"):
        case hash("scope~"):
        case hash("function"):
        case hash("button"):
        case hash("bicoeff"):
        case hash("messbox"):
        case hash("pad"):
        case hash("slider"): {
            if (tokens.size() < 7)
                break;
            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), tokens[5].getIntValue(), tokens[6].getIntValue()));
            break;
        }
        case hash("nbx"): {
            if (tokens.size() < 7)
                break;
            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), tokens[5].getIntValue() * 12, tokens[6].getIntValue()));
            break;
        }
        case hash("keyboard"): {
            if (tokens.size() < 8)
                break;

            objectBounds.add(Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), tokens[5].getIntValue() * (tokens[7].getIntValue() * 7), tokens[6].getIntValue()));
            break;
        }
        case hash("pic"):
        case hash("note"): {
            // TODO: implement these
            break;
        }
        default: {
            if (tokens.size() < 4)
                break;

            auto bounds = Rectangle<int>(tokens[2].getIntValue(), tokens[3].getIntValue(), 0, 23);

            tokens.removeRange(0, 4);
            auto const text = tokens.joinIntoString(" ");
            auto const wasGraph = parseGraphSize(text, bounds, graphSizes);

            if (!wasGraph) {
                if (text.contains(", f")) {
                    bounds = bounds.withWidth(text.fromFirstOccurrenceOf("f", false, false).getIntValue() * 8 + 11);
                } else {
                    bounds = bounds.withWidth(jmax(7.0f, CachedStringWidth::calculateSingleLineWidth(Fonts::getDefaultFont(15), text.substring(0, 60))) + 11);
                }
            }

            objectBounds.add(bounds);
            break;
        }
        }
    });

    return objectBounds;
}

ImageWithOffset OfflineObjectRenderer::patchToTempImage(String const& patch, float const scale)
{
    static UnorderedMap<String, ImageWithOffset> patchImageCache;

    auto const patchSHA256 = SHA256(patch.getCharPointer()).toHexString();
    if (patchImageCache.contains(patchSHA256)) {
        return patchImageCache[patchSHA256];
    }

    auto objectRects = getObjectBoundsForPatch(patch);
    Rectangle<int> totalSize;

    for (auto& rect : objectRects) {
        totalSize = rect.getUnion(totalSize);
    }

    // apply the top left offset to all rects
    for (auto& rect : objectRects) {
        rect.translate(-totalSize.getX(), -totalSize.getY());
    }
    auto const size = Point<int>(totalSize.getWidth(), totalSize.getHeight());
    Image const image(Image::ARGB, totalSize.getWidth() * scale, totalSize.getHeight() * scale, true);
    Graphics g(image);
    g.addTransform(AffineTransform::scale(scale));
    g.setColour(Colours::white);
    for (auto& rect : objectRects) {
        if (ProjectInfo::canUseSemiTransparentWindows()) {
            g.fillRoundedRectangle(rect.toFloat(), 5.0f);
        } else {
            g.fillRect(rect);
        }
    }

    auto output = ImageWithOffset(image, size);
    patchImageCache.emplace(patchSHA256, output);
    return output;
}

bool OfflineObjectRenderer::checkIfPatchIsValid(String const& patch)
{
    // Split the patch into lines
    auto lines = StringArray::fromLines(patch);

    for (auto const& line : lines) {
        if (line.startsWith("#X") || line.startsWith("#N") || line.startsWith("#A") || !line.containsNonWhitespaceChars())
            continue;

        return false;
    }

    return true;
}

std::pair<SmallArray<bool>, SmallArray<bool>> OfflineObjectRenderer::countIolets(String const& patch)
{
    static UnorderedMap<String, std::pair<SmallArray<bool>, SmallArray<bool>>> patchIoletCache;

    auto const patchSHA256 = SHA256(patch.getCharPointer()).toHexString();
    if (patchIoletCache.contains(patchSHA256)) {
        return patchIoletCache[patchSHA256];
    }

    auto const trimmedPatch = patch.trim();
    bool const onlyOneObject = StringArray::fromLines(trimmedPatch).size() == 1;

    SmallArray<bool> inlets, outlets;

    if (onlyOneObject) {
        auto const tokens = StringArray::fromTokens(trimmedPatch, true);
        if (tokens.size() >= 5) {
            auto const objectText = tokens[4].trimCharactersAtEnd(";");
            auto const patchFile = pd::Library::findPatch(objectText);
            if (!patchFile.existsAsFile())
                return { { false }, { false } };

            auto const patchAsString = patchFile.loadFileAsString();
            parsePatch(patchAsString, -1, 0, [&inlets, &outlets](PatchItemType const type, StringArray& tokens) {
                if (type == Object) {
                    if (tokens.size() >= 5) {
                        auto const& name = tokens.getReference(4);
                        if (name.startsWith("inlet~"))
                            inlets.add(true);
                        else if (name.startsWith("inlet"))
                            inlets.add(false);
                        else if (name.startsWith("outlet~"))
                            outlets.add(true);
                        else if (name.startsWith("outlet"))
                            outlets.add(false);
                    }
                }
            });
        }
    } else {
        parsePatch(trimmedPatch, -1, 1, [&inlets, &outlets](PatchItemType const type, StringArray& tokens) {
            if (type == Object) {
                if (tokens.size() >= 5) {
                    auto const& objectText = tokens.getReference(4);
                    if (objectText.startsWith("inlet~"))
                        inlets.add(true);
                    else if (objectText.startsWith("inlet"))
                        inlets.add(false);
                    else if (objectText.startsWith("outlet~"))
                        outlets.add(true);
                    else if (objectText.startsWith("outlet"))
                        outlets.add(false);
                }
            }
        });
    }

    auto result = std::pair<SmallArray<bool>, SmallArray<bool>> { inlets, outlets };
    patchIoletCache.emplace(patchSHA256, result);

    return result;
}
