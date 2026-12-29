/*
 // Copyright (c) 2021-2026 Timothy Schoen and Alex Mitchell
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

#include <vezel/vezel.h>
#include "Utility/Config.h"

// GLSL and Metal are similar enough that one source works for both
struct PlugDataShaders {
    struct ConnectionCord {
        float thickness = 1.0f;
        Colour colour, outlineColour, dashColour;
        float dashLength = 0.0f; // of a dash and the space behind it, relative to the thickness
        bool hasGradient = false;
    };

    enum ObjectFlagType {
        FlagTopBottom = 1,
        FlagTop,
        FlagMessage
    };

    static void drawConnectionCord(VZGraphics& g, std::shared_ptr<Path const> path, ConnectionCord const& cord)
    {
        g.strokeWithShader(connectionCord, std::move(path), cord.thickness, { { cord.colour, cord.outlineColour, cord.dashColour }, { cord.dashLength, cord.hasGradient ? 1.0f : 0.0f } });
    }

    // A rounded rectangle, with the flags that messages and atoms have in their corners
    static void fillObjectWithFlag(VZGraphics& g, Rectangle<float> const area, float const cornerSize, Colour const fill, Colour const outline, Colour const flag, ObjectFlagType const type, bool const flagOutline)
    {
        g.fillWithShader(objectWithFlag, area.expanded(margin), { { fill, outline, flag }, { cornerSize, static_cast<float>(type), flagOutline ? 1.0f : 0.0f } });
    }

    // An L-shaped handle in every corner
    static void drawCornerHandles(VZGraphics& g, Rectangle<float> const area, float const cornerSize, Colour const colour)
    {
        g.fillWithShader(cornerHandles, area.expanded(margin), { { colour }, { cornerSize } }, area.reduced(10.0f));
    }

    static void drawGlow(VZGraphics& g, Rectangle<float> const area, float const cornerSize, float const feather, Colour const colour)
    {
        g.fillWithShader(smoothGlow, area, { { colour }, { cornerSize, feather } }, area.reduced(7.0f + cornerSize));
    }

private:
    static constexpr float margin = 1.5f; // space for the antialiasing, also in the shaders

    static constexpr auto cordSource = R"(
vec4 connectionCord()
{
    float dashLength = getValue(0), lineLength = getLineLength(), thickness = getLineThickness();
    vec2 pos = getLinePosition();

    // When zooming out, the cable covers its outline
    float lineScale = mix(1.0f, 2.0f, smoothstep(1.0f, 0.5f, getScale()));
    float innerSize = 0.22f * lineScale;

    float d = sdSegment(pos, vec2(0.0f), vec2(0.0f, lineLength));
    float outerShape = getCoverage(d - 0.49f * lineScale, 2.0f);
    float innerShape = getCoverage(d - innerSize, 2.0f);
    float pattern = dashLength > 0.0f ? getDashes(pos, dashLength, innerSize) : 0.0f;

    // The inside becomes transparent if it's thinner than a pixel
    float innerAlpha = min(thickness * 0.4f, 1.0f);
    vec4 cable = mix(mix(getColour(1), getColour(0) * innerAlpha * innerAlpha, smoothstep(0.0f, 1.0f, innerShape)), getColour(2), pattern * innerShape);
    cable *= outerShape * min(1.0f, (1.0f - abs(pos.x * 2.0f)) * (thickness * 0.11f + 0.5f));
    if (getValue(1) == 0.0f)
        return cable;

    // Fades out towards the middle, but short connections stay solid and it never becomes fully transparent
    float fadeRange = max(0.3f * lineLength, 30.0f);
    float fade = smoothstep(0.2f, fadeRange, pos.y) * smoothstep(0.2f, fadeRange, lineLength - pos.y);
    return cable * (1.0f - min(fade, 0.7f));
}
)";

    static constexpr auto flagSource = R"(
vec4 objectWithFlag()
{
    // The flags are squares in the corners, rotated by 45 degrees. They have a colour, or the outline goes around them
    vec2 position = getPosition(), extent = getExtent() - 1.5f;
    float radius = min(getValue(0), min(extent.x, extent.y));
    bool isTop = getValue(1) == 2.0f, isMessage = getValue(1) == 3.0f, outlineOnly = getValue(2) != 0.0f;
    vec2 size = vec2(isMessage ? 3.5f : 5.0f);
    vec2 pos = vec2(position.x, isTop ? position.y : -abs(position.y)) - vec2(extent.x + (outlineOnly ? 0.2f : -0.5f), -extent.y);
    if (isMessage)
        pos.y -= length(size);
    float flag = sdRoundedRect(vec2(pos.x + pos.y, pos.y - pos.x) * 0.70710678f, size, 0.0f);
    if (isMessage) { // also has a rectangle in between them
        float middle = (extent.y - size.x) * 0.5f;
        flag = min(flag, sdRoundedRect(pos - vec2(0.0f, middle), vec2(length(size), middle), 0.0f));
    }

    float d = sdRoundedRect(position, extent, radius) - 0.04f;
    vec4 fill = getColour(0);
    if (outlineOnly)
        d = max(d, -flag);
    else
        fill = mix(fill, getColour(2), getCoverage(flag));
    return mix(getColour(1), fill, getCoverage(d + 1.0f)) * getCoverage(d);
}
)";

    static constexpr auto handlesSource = R"(
vec4 cornerHandles()
{
    // An L in every corner, 9 long and 3 wide: a square without the part that is inside of a smaller rectangle
    vec2 extent = getExtent() - 1.5f, pos = extent - abs(getPosition());
    float radius = min(getValue(0), min(extent.x, extent.y));
    return getColour(0) * getCoverage(max(sdRoundedRect(pos - 4.5f, vec2(4.5f), radius), -sdRoundedRect(getPosition(), extent - 3.0f, radius)));
}
)";

    static constexpr auto glowSource = R"(
vec4 smoothGlow()
{
    vec2 pos = getPosition(), extent = getExtent() - 1.5f;
    float radius = min(getValue(0), min(extent.x, extent.y)), feather = getValue(1);
    float blurRadius = clamp(radius, 2.0f, 20.0f) + feather;
    float shadow = 1.0f / (1.0f + exp(-sdRoundedRect(pos, extent - vec2(blurRadius), blurRadius) / feather));
    float outside = clamp(sdRoundedRect(pos, extent - vec2(5.5f), radius), 0.0f, 1.0f);
    return getColour(0) * (1.0f - shadow) * outside;
}
)";

    static float smoothstep(float const start, float const end, float const value)
    {
        auto const t = jlimit(0.0f, 1.0f, (value - start) / (end - start));
        return t * t * (3.0f - 2.0f * t);
    }

    static void drawCordFallback(VZGraphics& g, VZShader::Shape const& shape, VZShader::Parameters const& parameters)
    {
        auto const& path = *shape.path;
        auto const dashLength = parameters.values[0];
        auto const pixelScale = shape.scale * g.getPhysicalPixelScaleFactor();
        auto const zoom = 1.0f + smoothstep(1.0f, 0.5f, pixelScale);
        auto const innerWidth = shape.thickness * 0.44f * zoom;

        auto const setColour = [&](Colour const colour) {
            if (parameters.values[1] == 0.0f) {
                g.setColour(colour);
                return;
            }

            ColourGradient gradient;
            gradient.point1 = path.getPointAlongPath(0.0f);
            gradient.point2 = path.getCurrentPosition();
            auto const length = path.getLength() / shape.thickness;
            auto const fadeLength = jmax(length * 0.3f, 30.0f);
            for (int i = 0; i <= 10; i++) {
                auto const position = static_cast<float>(i) * 0.1f;
                auto const fade = smoothstep(0.2f, fadeLength, length * position) * smoothstep(0.2f, fadeLength, length * (1.0f - position));
                gradient.addColour(position, colour.withMultipliedAlpha(1.0f - jmin(fade, 0.7f)));
            }
            g.setGradientFill(gradient);
        };

        auto const getStroke = [](float const width) { return PathStrokeType(width, PathStrokeType::curved, PathStrokeType::rounded); };
        setColour(parameters.colours[1]);
        g.strokePath(path, getStroke(shape.thickness * jmin(1.0f, 0.98f * zoom)));
        setColour(parameters.colours[0]);
        g.strokePath(path, getStroke(innerWidth));

        if (dashLength > 0.0f) {
            // The dashes take up the middle half of every period, including their round ends
            auto const period = dashLength * shape.thickness;
            auto const dash = jmax(0.01f, period * 0.5f - innerWidth);
            float const lengths[] = { dash, period - dash };
            Path dashes;
            getStroke(innerWidth).createDashedStroke(dashes, path, lengths, 2, {}, pixelScale, (period + dash) * 0.5f);
            setColour(parameters.colours[2]);
            g.fillPath(dashes);
        }
    }

    // The outline of an object without its flags, made smaller by the inset
    static Path getObjectWithoutFlags(Rectangle<float> const area, float const cornerSize, ObjectFlagType const type, float const inset)
    {
        auto const flagSize = (type == FlagMessage ? 3.5f : 5.0f) * MathConstants<float>::sqrt2;
        auto const flagX = area.getRight() + 0.2f;
        auto const slope = inset * MathConstants<float>::sqrt2; // how far the inset moves a diagonal line
        auto const inside = area.reduced(inset);
        auto const left = inside.getX(), right = inside.getRight(), top = inside.getY(), bottom = inside.getBottom();
        auto const radius = jmax(0.0f, cornerSize - inset), control = radius * 0.45f;

        Path path;
        path.startNewSubPath(left, bottom - radius);
        path.lineTo(left, top + radius);
        path.cubicTo(left, top + control, left + control, top, left + radius, top);
        if (type == FlagMessage) {
            auto const x = flagX - flagSize - inset, y = flagSize + inset - slope;
            path.lineTo(flagX - slope - inset, top);
            path.lineTo(x, area.getY() + y);
            path.lineTo(x, area.getBottom() - y);
            path.lineTo(flagX - slope - inset, bottom);
        } else {
            auto const x = flagX - flagSize - slope + inset, y = right - (flagX - flagSize - slope);
            path.lineTo(x, top);
            path.lineTo(right, area.getY() + y);
            if (type == FlagTopBottom) {
                path.lineTo(right, area.getBottom() - y);
                path.lineTo(x, bottom);
            } else {
                path.lineTo(right, bottom - radius);
                path.cubicTo(right, bottom - control, right - control, bottom, right - radius, bottom);
            }
        }
        path.lineTo(left + radius, bottom);
        path.cubicTo(left + control, bottom, left, bottom - control, left, bottom - radius);
        path.closeSubPath();
        return path;
    }

    static void drawFlagFallback(VZGraphics& g, VZShader::Shape const& shape, VZShader::Parameters const& parameters)
    {
        auto const area = shape.area.reduced(margin);
        auto const [fill, outline, flag, unused] = parameters.colours;
        auto const cornerSize = parameters.values[0];
        auto const type = static_cast<ObjectFlagType>(static_cast<int>(parameters.values[1]));

        if (parameters.values[2] != 0.0f) {
            g.reduceClipRegion(area, cornerSize);
            g.setColour(fill);
            g.fillPath(getObjectWithoutFlags(area, cornerSize, type, outline.isOpaque() ? 0.5f : 1.0f));
            g.setColour(outline);
            g.strokePath(getObjectWithoutFlags(area, cornerSize, type, 0.5f), PathStrokeType(1.0f));
            return;
        }

        auto const size = (type == FlagMessage ? 3.5f : 5.0f) * MathConstants<float>::sqrt2;
        auto const x = area.getRight() - 0.5f, top = area.getY(), bottom = area.getBottom();
        Path flags;
        if (type == FlagMessage) {
            flags.startNewSubPath(x, top);
            flags.lineTo(x - size, top + size);
            flags.lineTo(x - size, bottom - size);
            flags.lineTo(x, bottom);
            flags.closeSubPath();
        } else {
            flags.addTriangle(x - size, top, x, top, x, top + size);
            if (type == FlagTopBottom)
                flags.addTriangle(x - size, bottom, x, bottom, x, bottom - size);
        }

        auto const inset = outline.isOpaque() ? 0.5f : 1.0f;
        g.fillRoundedRectangle(area, cornerSize, fill, Colours::transparentBlack);
        {
            VZGraphics::ScopedSaveState const state(g);
            g.reduceClipRegion(area.reduced(inset), cornerSize - inset);
            g.setColour(flag);
            g.fillPath(flags);
        }
        g.fillRoundedRectangle(area, cornerSize, Colours::transparentBlack, outline);
    }

    static void drawHandlesFallback(VZGraphics& g, VZShader::Shape const& shape, VZShader::Parameters const& parameters)
    {
        // Rounded squares in the corners, without the part that is inside of a smaller rectangle
        auto const area = shape.area.reduced(margin);
        auto const radius = parameters.values[0];
        Path edge;
        edge.addRectangle(area);
        edge.addRoundedRectangle(area.reduced(3.0f), radius);
        edge.setUsingNonZeroWinding(false);

        g.setColour(parameters.colours[0]);
        for (auto const x : { area.getX(), area.getRight() - 9.0f }) {
            for (auto const y : { area.getY(), area.getBottom() - 9.0f }) {
                VZGraphics::ScopedSaveState const state(g);
                g.reduceClipRegion(Rectangle<float>(x, y, 9.0f, 9.0f), radius);
                g.fillPath(edge);
            }
        }
    }

    static void drawGlowFallback(VZGraphics& g, VZShader::Shape const& shape, VZShader::Parameters const& parameters)
    {
        // Rings around each other that become more transparent
        constexpr auto width = 5.5f;
        constexpr int numRings = 11;
        auto const area = shape.area.reduced(1.5f);
        auto const radius = parameters.values[0], feather = parameters.values[1];
        auto const blurRadius = jlimit(2.0f, 20.0f, radius) + feather;
        for (int i = 0; i < numRings; i++) {
            auto const inset = (static_cast<float>(i) + 0.5f) * width / numRings;
            g.setColour(parameters.colours[0].withMultipliedAlpha(1.0f / (1.0f + std::exp((blurRadius - inset) / feather))));
            g.drawRoundedRectangle(area.reduced(inset), radius + width - inset, width / numRings);
        }
    }

    static inline VZShader const connectionCord { "connectionCord", cordSource, cordSource, drawCordFallback };
    static inline VZShader const objectWithFlag { "objectWithFlag", flagSource, flagSource, drawFlagFallback };
    static inline VZShader const cornerHandles { "cornerHandles", handlesSource, handlesSource, drawHandlesFallback };
    static inline VZShader const smoothGlow { "smoothGlow", glowSource, glowSource, drawGlowFallback };
};
