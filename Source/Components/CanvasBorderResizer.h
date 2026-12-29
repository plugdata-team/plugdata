/*
 // Copyright (c) 2024 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class BorderResizer final : public Component
    , public Value::Listener {
    Canvas* cnv;
    Point<int> dragOffset;
    bool gripActive = false;

    void setGripActive(bool active)
    {
        gripActive = active;
        cnv->repaint();
    }

    bool isHighlighted() const
    {
        return gripActive || cnv->dimensionsAreBeingEdited || cnv->draggingAcrossBorder || cnv->shouldShowIndex();
    }

    // Strokes the lines from one corner towards the other's x and y. One stroke per line, so its dashes start at `from`
    static void strokeLines(VZGraphics& g, Point<int> const from, Point<int> const to, Colour const colour, bool const dashed)
    {
        g.setColour(colour);
        for (auto const end : { Point<int>(to.x, from.y), Point<int>(from.x, to.y) }) {
            Line<float> const line(from.toFloat(), end.toFloat());
            if (dashed)
                g.drawDashedLine(line, 1.5f, 6.0f);
            else
                g.drawLine(line.withShortenedStart(-4.0f).withShortenedEnd(-4.0f), 8.0f);
        }
    }

    void renderGrip(VZGraphics& g) const
    {
        auto const& colours = getThemeColours(*this);
        auto const size = gripActive ? 9.0f : 4.0f;
        g.setColour(gripActive ? colours.objectSelectedOutlineColour : colours.canvasDotsColour);
        g.fillEllipse(Rectangle<float>(size, size).withCentre(getBoundsInParent().getCentre().toFloat()));
    }

public:
    explicit BorderResizer(Canvas* parentCanvas)
        : cnv(parentCanvas)
    {
        setSize(18, 18);
        setMouseCursor(MouseCursor::BottomRightCornerResizeCursor);
        cnv->patchHeight.addListener(this);
        cnv->patchWidth.addListener(this);
    }

    ~BorderResizer() override
    {
        cnv->patchHeight.removeListener(this);
        cnv->patchWidth.removeListener(this);
    }

    void mouseEnter(MouseEvent const&) override { setGripActive(true); }
    void mouseExit(MouseEvent const&) override { setGripActive(false); }

    void mouseDown(MouseEvent const& e) override
    {
        setGripActive(true);
        dragOffset = e.getPosition() - getLocalBounds().getCentre();
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (!isVisible())
            return;

        auto const size = e.getEventRelativeTo(cnv).getPosition() - cnv->canvasOrigin - dragOffset;
        cnv->patchWidth = std::clamp(size.x, 11, cnv->canvasOrigin.x);
        cnv->patchHeight = std::clamp(size.y, 11, cnv->canvasOrigin.y);
    }

    // Behind the objects: the origin lines, and the idle grip with a dash along each edge
    void renderBackground(VZGraphics& g)
    {
        auto const& colours = getThemeColours(*this);
        auto const origin = cnv->canvasOrigin;
        auto const corner = getBoundsInParent().getCentre();
        auto const background = colours.canvasBackgroundColour;
        // Dashed lines sit on a background coloured band that hides the canvas dots
        auto const dashedLines = [&](Point<int> const from, Point<int> const to) {
            strokeLines(g, from, to, background, false);
            strokeLines(g, from, to, colours.canvasDotsColour.interpolatedWith(background, 0.2f), true);
        };

        dashedLines(origin, cnv->getLocalBounds().getBottomRight());
        if (isHighlighted()) {
            strokeLines(g, origin, corner, background, false);
            strokeLines(g, corner, origin, background, false);
        } else {
            dashedLines(corner, corner - Point<int>(12, 12));
            renderGrip(g);
        }
    }

    // On top of the objects: the highlighted frame
    void render(VZGraphics& g)
    {
        if (!isHighlighted())
            return;

        auto const colour = getThemeColours(*this).objectSelectedOutlineColour.withAlpha(0.7f);
        auto const origin = cnv->canvasOrigin;
        auto const corner = getBoundsInParent().getCentre();
        strokeLines(g, origin, corner, colour, true);
        strokeLines(g, corner, origin, colour, true);

        if (isVisible()) // Alt+Shift in Run mode shows the frame without a resize grip.
            renderGrip(g);
    }

    void valueChanged(Value&) override
    {
        setCentrePosition(cnv->canvasOrigin.x + getValue<int>(cnv->patchWidth), cnv->canvasOrigin.y + getValue<int>(cnv->patchHeight));
    }
};
