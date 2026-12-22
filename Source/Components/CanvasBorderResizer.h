/*
 // Copyright (c) 2024 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class BorderResizer final : public Component
    , public NVGComponent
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
    static void strokeLines(NVGcontext* nvg, Point<int> const from, Point<int> const to, Colour const colour, bool const dashed)
    {
        nanovg::nvgStrokeColor(nvg, nvgColour(colour));
        nanovg::nvgStrokeWidth(nvg, dashed ? 1.5f : 8.0f);
        nanovg::nvgDashLength(nvg, 8.0f);
        nanovg::nvgLineStyle(nvg, dashed ? NVG_LINE_DASHED : NVG_LINE_SOLID);
        nanovg::nvgLineCap(nvg, dashed ? NVG_BUTT : NVG_SQUARE);
        for (auto const end : { Point<int>(to.x, from.y), Point<int>(from.x, to.y) }) {
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgMoveTo(nvg, from.x, from.y);
            nanovg::nvgLineTo(nvg, end.x, end.y);
            nanovg::nvgStroke(nvg);
        }
    }

    void renderGrip(NVGcontext* nvg) const
    {
        auto const& colours = getThemeColours(*this);
        auto const corner = getBoundsInParent().getCentre();
        nanovg::nvgBeginPath(nvg);
        nanovg::nvgCircle(nvg, corner.x, corner.y, gripActive ? 4.5f : 2.0f);
        nanovg::nvgFillColor(nvg, nvgColour(gripActive ? colours.objectSelectedOutlineColour : colours.canvasDotsColour));
        nanovg::nvgFill(nvg);
    }

public:
    explicit BorderResizer(Canvas* parentCanvas)
        : NVGComponent(this)
        , cnv(parentCanvas)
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
    void renderBackground(NVGcontext* nvg)
    {
        NVGScopedState state(nvg);
        auto const& colours = getThemeColours(*this);
        auto const origin = cnv->canvasOrigin;
        auto const corner = getBoundsInParent().getCentre();
        auto const background = colours.canvasBackgroundColour;
        // Dashed lines sit on a background coloured band that hides the canvas dots
        auto const dashedLines = [&](Point<int> const from, Point<int> const to) {
            strokeLines(nvg, from, to, background, false);
            strokeLines(nvg, from, to, colours.canvasDotsColour.interpolatedWith(background, 0.2f), true);
        };

        dashedLines(origin, cnv->getLocalBounds().getBottomRight());
        if (isHighlighted()) {
            strokeLines(nvg, origin, corner, background, false);
            strokeLines(nvg, corner, origin, background, false);
        } else {
            // nanovg counts the dash length in stroke widths, so 12 px holds one dash
            dashedLines(corner, corner - Point<int>(12, 12));
            renderGrip(nvg);
        }
    }

    // On top of the objects: the highlighted frame
    void render(NVGcontext* nvg) override
    {
        if (!isHighlighted())
            return;

        NVGScopedState state(nvg);
        auto const colour = getThemeColours(*this).objectSelectedOutlineColour.withAlpha(0.7f);
        auto const origin = cnv->canvasOrigin;
        auto const corner = getBoundsInParent().getCentre();
        strokeLines(nvg, origin, corner, colour, true);
        strokeLines(nvg, corner, origin, colour, true);

        if (isVisible()) // Alt+Shift in Run mode shows the frame without a resize grip.
            renderGrip(nvg);
    }

    void valueChanged(Value&) override
    {
        setCentrePosition(cnv->canvasOrigin.x + getValue<int>(cnv->patchWidth), cnv->canvasOrigin.y + getValue<int>(cnv->patchHeight));
    }
};
