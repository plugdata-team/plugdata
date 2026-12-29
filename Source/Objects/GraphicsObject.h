/*
 // Copyright (c) 2021-2026 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

extern "C" {
#include <plugdata_graphics.h>

#define NANOSVG_IMPLEMENTATION
#include <pd-lua/svg/nanosvg.h>
}

// Shows any Pd object that draws itself with plugdata_graphics.h
class GraphicsObject : public ObjectBase
    , private Value::Listener {

    enum class DrawType {
        SetColour,
        FillAll,
        FillEllipse,
        StrokeEllipse,
        FillRect,
        StrokeRect,
        FillRoundedRect,
        StrokeRoundedRect,
        Line,
        Text,
        SVG,
        Image,
        FillPath,
        StrokePath,
        Translate,
        Scale,
        ResetTransform
    };

    struct DrawCommand {
        DrawType type;
        std::array<float, 6> args;
        size_t textStart, pointsStart; // Positions in the text and points of the buffer
        int numPoints;
    };

    struct DrawBuffer {
        HeapArray<DrawCommand> commands;
        HeapArray<char> text;
        HeapArray<float> points;

        void clear()
        {
            commands.clear();
            text.clear();
            points.clear();
        }
    };

    struct Layer {
        std::unique_ptr<DrawBuffer> ready = std::make_unique<DrawBuffer>();
        std::unique_ptr<DrawBuffer> reading = std::make_unique<DrawBuffer>();
        bool hasNewFrame = false;
    };

    static constexpr int noLayer = -1;
    static constexpr int allLayers = 0; // the layers themselves start at 1
    static constexpr int maxLayers = 64;

    CriticalSection frameLock;
    OwnedArray<Layer> layers;
    int missedRepaint = noLayer; // The layer that the object wanted to repaint before we had drawn its last frame

    // Drawing lets the object paint the next frame, so don't draw faster than the screen refreshes
    std::atomic<bool> needsRepaint = false;
    VBlankAttachment refresh { this, [this] { if (needsRepaint.exchange(false)) repaint(); } };

    // Only used with the Pd lock held
    std::unique_ptr<DrawBuffer> writing = std::make_unique<DrawBuffer>();
    bool isPainting = false;
    GraphicsObject* nextView = nullptr;

    // The first view of each object, for every Pd instance
    static inline UnorderedMap<void*, GraphicsObject*> firstViews;
    static inline CriticalSection firstViewsLock;

    static inline thread_local GraphicsObject* paintingViews = nullptr;

    Colour currentColour;
    Value zoomScale;
    int currentTouchIndex = -1;
    UnorderedSegmentedMap<hash32, VZTexture::Ptr> images;

public:
    GraphicsObject(pd::WeakReference const& ptr, Object* parent)
        : ObjectBase(ptr, parent)
    {
        {
            auto const pdLock = ptr.get<void>();
            ScopedLock const lock(firstViewsLock);
            nextView = std::exchange(firstViews[ptr.getRawUnchecked<void>()], this);
        }

        parentHierarchyChanged();
    }

    ~GraphicsObject() override
    {
        {
            auto const pdLock = ptr.get<void>(); // Also locks if the object is already deleted
            ScopedLock const lock(firstViewsLock);
            auto const views = firstViews.find(ptr.getRawUnchecked<void>());
            auto** view = &views->second;
            while (*view != this)
                view = &(*view)->nextView;
            *view = nextView;
            if (!views->second)
                firstViews.erase(views);
        }

        zoomScale.removeListener(this);
    }

    // We can only attach the zoomscale to canvas after the canvas has been added to its own parent
    // When initialising, this isn't always the case
    void parentHierarchyChanged() override
    {
        // We need to get the actual zoom from the top level canvas, not of the graph this happens to be inside of
        auto const* topLevelCanvas = cnv;
        while (auto const* nextCanvas = topLevelCanvas->findParentComponentOfClass<Canvas>()) {
            topLevelCanvas = nextCanvas;
        }

        zoomScale.referTo(topLevelCanvas->zoomScale);
        zoomScale.addListener(this);
        sendRepaintMessage();
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            int x, y, w, h;
            pd::Interface::getObjectBounds(cnv->patch.getRawPointer(), gobj.get(), &x, &y, &w, &h);
            return { x, y, w + 1, h + 1 };
        }

        return { };
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            pd::Interface::moveObject(cnv->patch.getRawPointer(), gobj.get(), b.getX(), b.getY());
            sendEvent(gobj.cast<t_pd>(), { .type = PLUGDATA_RESIZE, .x = b.getWidth() - 1.0f, .y = b.getHeight() - 1.0f });
            updateObjectBounds(gobj.get()); // The object decides what its new size is
        }

        sendRepaintMessage();
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (currentTouchIndex > 0)
            return; // already has a touch
        currentTouchIndex = e.source.getIndex();
        sendMouseEvent(PLUGDATA_MOUSE_DOWN, e);
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (e.source.getIndex() == currentTouchIndex)
            sendMouseEvent(PLUGDATA_MOUSE_DRAG, e);
    }

    void mouseMove(MouseEvent const& e) override
    {
        sendMouseEvent(PLUGDATA_MOUSE_MOVE, e);
    }

    void mouseUp(MouseEvent const& e) override
    {
        currentTouchIndex = -1;
        sendMouseEvent(PLUGDATA_MOUSE_UP, e);
    }

    void mouseEnter(MouseEvent const& e) override
    {
        sendMouseEvent(PLUGDATA_MOUSE_ENTER, e);
    }

    void mouseExit(MouseEvent const& e) override
    {
        sendMouseEvent(PLUGDATA_MOUSE_EXIT, e);
    }

    void mouseWheelMove(MouseEvent const& e, MouseWheelDetails const& wheel) override
    {
        if (auto obj = ptr.get<t_pd>()) {
            if (sendEvent(obj.get(), { .type = PLUGDATA_MOUSE_WHEEL, .modifiers = e.mods.getRawFlags(), .x = wheel.deltaX, .y = wheel.deltaY }))
                return;
        }

        ObjectBase::mouseWheelMove(e, wheel);
    }

    bool keyPressed(KeyPress const& key) override
    {
        if (!getValue<bool>(object->locked))
            return false;

        if (auto obj = ptr.get<t_pd>()) {
            t_plugdata_event event = { .type = PLUGDATA_KEY, .modifiers = key.getModifiers().getRawFlags() };
            pd->keyHandler.convertJUCEKeyToPd(key, event.key, event.keyname);
            return sendEvent(obj.get(), event);
        }

        return false;
    }

    void selectionChanged(bool const selected) override
    {
        sendEventAsync({ .type = selected ? PLUGDATA_SELECT : PLUGDATA_DESELECT });
    }

    void resized() override
    {
        sendRepaintMessage();
    }

    void lookAndFeelChanged() override
    {
        sendRepaintMessage();
    }

    void render(VZGraphics& g) override
    {
        VZGraphics::ScopedSaveState const state(g);

        SmallArray<DrawBuffer*> frames;
        bool missedAny;
        {
            ScopedLock const lock(frameLock);
            for (auto* layer : layers) {
                if (layer->hasNewFrame) {
                    std::swap(layer->ready, layer->reading);
                    layer->hasNewFrame = false;
                }
                frames.add(layer->reading.get());
            }
            missedAny = missedRepaint != noLayer;
        }

        if (missedAny)
            pd->enqueueFunctionAsync<t_pd>(ptr, &repaintMissed);

        g.reduceClipRegion(getLocalBounds().toFloat(), getPlugDataLook(*this).getObjectCornerRadius());

        for (auto* frame : frames) {
            VZGraphics::ScopedSaveState const layerState(g);
            for (auto const& command : frame->commands)
                draw(g, command, frame->text.data() + command.textStart, frame->points.data() + command.pointsStart);
        }
    }

    // Returns true if the object used the event
    static bool sendEvent(t_pd* object, t_plugdata_event const& event)
    {
        auto const receiveEvent = reinterpret_cast<t_plugdata_eventfn>(zgetfn(object, gensym("__event__")));
        return receiveEvent && receiveEvent(object, &event);
    }

    static t_plugdata_graphics const graphics;

private:
    void sendEventAsync(t_plugdata_event const& event)
    {
        pd->enqueueFunctionAsync<t_pd>(ptr, [event](t_pd* object) {
            sendEvent(object, event);
        });
    }

    void sendMouseEvent(t_plugdata_event_type const type, MouseEvent const& e)
    {
        static_assert(PLUGDATA_SHIFT == ModifierKeys::shiftModifier && PLUGDATA_CTRL == ModifierKeys::ctrlModifier && PLUGDATA_ALT == ModifierKeys::altModifier
            && PLUGDATA_LEFT_BUTTON == ModifierKeys::leftButtonModifier && PLUGDATA_RIGHT_BUTTON == ModifierKeys::rightButtonModifier && PLUGDATA_MIDDLE_BUTTON == ModifierKeys::middleButtonModifier);
        sendEventAsync({ .type = type, .modifiers = e.mods.getRawFlags(), .x = static_cast<float>(e.x), .y = static_cast<float>(e.y), .clicks = e.getNumberOfClicks() });
    }

    void sendRepaintMessage()
    {
        pd->enqueueFunctionAsync<t_pd>(ptr, [](t_pd* object) {
            repaintObject(object, allLayers);
        });
    }

    void valueChanged(Value& v) override
    {
        sendRepaintMessage();
    }

    static GraphicsObject* getFirstView(void* object)
    {
        ScopedLock const lock(firstViewsLock);
        auto const views = firstViews.find(object);
        return views != firstViews.end() ? views->second : nullptr;
    }

    static int combineLayers(int const first, int const second)
    {
        if (first == noLayer || first == second)
            return second;
        return allLayers;
    }

    static void repaintMissed(t_pd* object)
    {
        int missed = noLayer;
        for (auto* view = getFirstView(object); view; view = view->nextView) {
            if (view->missedRepaint != noLayer)
                missed = combineLayers(missed, view->missedRepaint);
        }
        if (missed != noLayer)
            repaintObject(object, missed);
    }

    // Skips the paint if no view has drawn the last frame yet, or if the object is already painting.
    // The first view that draws then asks for the missed repaint
    static void repaintObject(void* object, int layer)
    {
        auto* views = getFirstView(object);
        auto const paint = reinterpret_cast<t_plugdata_paintfn>(zgetfn(static_cast<t_pd*>(object), gensym("__paint__")));
        if (!views || !paint || layer > maxLayers)
            return;

        layer = std::max<int>(layer, allLayers);
        int const firstLayer = std::max(layer, 1);
        int const lastLayer = layer == allLayers ? maxLayers : layer;

        bool shouldPaint = false;
        for (auto* view = views; view; view = view->nextView) {
            ScopedLock const lock(view->frameLock);
            auto const* painted = view->layers[firstLayer - 1];
            if (views->isPainting || (painted && painted->hasNewFrame))
                view->missedRepaint = combineLayers(view->missedRepaint, layer);
            else
                shouldPaint = true;
        }
        if (!shouldPaint)
            return;

        for (auto* view = views; view; view = view->nextView) {
            ScopedLock const lock(view->frameLock);
            if (layer == allLayers || layer == view->missedRepaint)
                view->missedRepaint = noLayer;
        }

        ScopedValueSetter<bool> const paintingGuard(views->isPainting, true);
        ScopedValueSetter<GraphicsObject*> const viewsSetter(paintingViews, views);
        for (int i = firstLayer; i <= lastLayer; i++) {
            for (auto* view = views; view; view = view->nextView)
                view->writing->clear();

            if (!paint(object, &graphics, i))
                break;

            for (auto* view = views; view; view = view->nextView)
                view->showFrame(i);
        }
    }

    static void updateObjectBounds(void* object)
    {
        for (auto* view = getFirstView(object); view; view = view->nextView) {
            MessageManager::callAsync([_object = SafePointer(view->object)] {
                if (_object)
                    _object->updateBounds();
            });
        }
    }

    static void record(DrawType const type, std::array<float, 6> const& args, char const* text = nullptr, float const* points = nullptr, int const numPoints = 0)
    {
        for (auto* view = paintingViews; view; view = view->nextView) {
            auto& buffer = *view->writing;
            buffer.commands.add({ type, args, buffer.text.size(), buffer.points.size(), numPoints });
            if (text)
                buffer.text.vector().insert(buffer.text.end(), text, text + strlen(text) + 1);
            buffer.points.vector().insert(buffer.points.end(), points, points + numPoints * 2);
        }
    }

    template<DrawType type, typename... Args>
    static void recordShape(Args... args)
    {
        record(type, { args... });
    }

    template<DrawType type, typename... Args>
    static void recordText(char const* text, Args... args)
    {
        if (text)
            record(type, { static_cast<float>(args)... }, text);
    }

    template<DrawType type, typename... Args>
    static void recordPath(char const* segments, t_float const* points, int const numPoints, Args... args)
    {
        if (points && numPoints > 0)
            record(type, { args... }, segments ? segments : "", points, numPoints);
    }

    static void getTextSize(char const* text, t_float const fontHeight, t_float* w, t_float* h)
    {
        auto const font = Fonts::getDefaultFont(fontHeight * 1.21f);
        auto const lines = StringArray::fromLines(String::fromUTF8(text));
        *w = 0;
        for (auto const& line : lines)
            *w = std::max(*w, Fonts::getStringWidth(line, font));
        *h = font.getHeight() * std::max(1, lines.size());
    }

    void showFrame(int const layer)
    {
        ScopedLock const lock(frameLock);
        while (layers.size() < layer)
            layers.add(new Layer());

        auto* painted = layers[layer - 1];
        std::swap(writing, painted->ready);
        painted->hasNewFrame = true;
        needsRepaint = true;
    }

    static void drawSVG(VZGraphics& g, char const* svgText)
    {
        std::string svgCopy(svgText);
        auto* svg = nsvgParse(svgCopy.data(), "px", 96);
        if (!svg)
            return;

        auto const setFill = [&g](NSVGpaint const& paint, float const opacity) {
            auto const getColour = [opacity](uint32_t const colour) {
                return Colour(static_cast<uint8>(colour), static_cast<uint8>(colour >> 8), static_cast<uint8>(colour >> 16), static_cast<uint8>(colour >> 24)).withMultipliedAlpha(opacity);
            };

            if (paint.type == NSVG_PAINT_COLOR) {
                g.setColour(getColour(paint.color));
                return;
            }

            auto const& gradient = *paint.gradient;
            auto const* t = gradient.xform;
            auto const inverse = AffineTransform(t[0], t[2], t[4], t[1], t[3], t[5]).inverted();
            auto const start = Point<float>().transformedBy(inverse);
            bool const isRadial = paint.type == NSVG_PAINT_RADIAL_GRADIENT;
            auto const end = isRadial ? start.translated(160.0f, 0.0f) : Point<float>(0.0f, 1.0f).transformedBy(inverse);
            g.setGradientFill(ColourGradient(getColour(gradient.stops[0].color), start, getColour(gradient.stops[gradient.nstops - 1].color), end, isRadial));
        };

        for (auto const* shape = svg->shapes; shape; shape = shape->next) {
            if (!(shape->flags & NSVG_FLAGS_VISIBLE))
                continue;

            Path path;
            for (auto const* subPath = shape->paths; subPath; subPath = subPath->next) {
                path.startNewSubPath(subPath->pts[0], subPath->pts[1]);
                for (int i = 1; i < subPath->npts; i += 3) {
                    auto const* p = &subPath->pts[2 * i];
                    path.cubicTo(p[0], p[1], p[2], p[3], p[4], p[5]);
                }
                if (subPath->closed)
                    path.closeSubPath();
            }

            if (shape->fill.type) {
                setFill(shape->fill, shape->opacity);
                g.fillPath(path);
            }

            if (shape->stroke.type) {
                auto const joint = shape->strokeLineJoin == NSVG_JOIN_ROUND ? PathStrokeType::curved : shape->strokeLineJoin == NSVG_JOIN_BEVEL ? PathStrokeType::beveled : PathStrokeType::mitered;
                auto const cap = shape->strokeLineCap == NSVG_CAP_ROUND ? PathStrokeType::rounded : shape->strokeLineCap == NSVG_CAP_SQUARE ? PathStrokeType::square : PathStrokeType::butt;
                setFill(shape->stroke, shape->opacity);
                g.strokePath(path, PathStrokeType(shape->strokeWidth, joint, cap));
            }
        }

        nsvgDelete(svg);
    }

    static Path createPath(char const* segments, float const* points, int const numPoints)
    {
        Path path;
        auto const* const end = points + numPoints * 2;

        if (!*segments) {
            path.startNewSubPath(points[0], points[1]);
            for (auto const* p = points + 2; p != end; p += 2)
                path.lineTo(p[0], p[1]);
        }

        for (auto const* p = points; *segments; segments++) {
            int const size = *segments == 'C' ? 6 : *segments == 'Q' ? 4 : *segments == 'Z' ? 0 : 2;
            if (end - p < size)
                break;

            switch (*segments) {
            case 'M':
                path.startNewSubPath(p[0], p[1]);
                break;
            case 'L':
                path.lineTo(p[0], p[1]);
                break;
            case 'Q':
                path.quadraticTo(p[0], p[1], p[2], p[3]);
                break;
            case 'C':
                path.cubicTo(p[0], p[1], p[2], p[3], p[4], p[5]);
                break;
            case 'Z':
                path.closeSubPath();
                break;
            default:
                return path;
            }
            p += size;
        }
        return path;
    }

    void draw(VZGraphics& g, DrawCommand const& command, char const* text, float const* points)
    {
        auto const& a = command.args;
        auto const area = Rectangle<float>(a[0], a[1], a[2], a[3]);

        switch (command.type) {
        case DrawType::SetColour: {
            // NaN becomes 0
            auto const clamped = [&a](int const i, float const max) { return a[i] > 0.0f ? std::min(a[i], max) : 0.0f; };
            currentColour = Colour(static_cast<uint8>(clamped(0, 255.0f)),
                static_cast<uint8>(clamped(1, 255.0f)),
                static_cast<uint8>(clamped(2, 255.0f)))
                                .withAlpha(clamped(3, 1.0f));
            g.setColour(currentColour);
            break;
        }
        case DrawType::FillAll: {
            auto const& colours = getThemeColours();
            auto const bounds = getLocalBounds().toFloat();
            auto const outlineColour = object->isSelected() ? colours.objectSelectedOutlineColour : colours.objectOutlineColour;

            g.fillRoundedRectangle(bounds, getPlugDataLook(*this).getObjectCornerRadius(), currentColour, outlineColour);

            // Make sure subsequent draw calls cannot render over the outline
            g.reduceClipRegion(bounds.reduced(0.75f), getPlugDataLook(*this).getObjectCornerRadius());
            break;
        }
        case DrawType::FillEllipse:
            g.fillEllipse(area);
            break;
        case DrawType::StrokeEllipse:
            g.drawEllipse(area, a[4]);
            break;
        case DrawType::FillRect:
            g.fillRect(area);
            break;
        case DrawType::StrokeRect:
            // Rectangles are one device pixel thicker than the requested width
            g.drawRect(area, a[4] + 1.0f / g.getPhysicalPixelScaleFactor());
            break;
        case DrawType::FillRoundedRect:
            g.fillRoundedRectangle(area, a[4]);
            break;
        case DrawType::StrokeRoundedRect:
            g.drawRoundedRectangle(area, a[4], a[5]);
            break;
        case DrawType::Line:
            g.drawLine(a[0], a[1], a[2], a[3], a[4]);
            break;
        case DrawType::Text: {
            float const x = a[0], y = a[1], w = a[2], fontHeight = a[3], align = a[4];
            int const alignment = align >= 0.0f && align < 9.0f ? static_cast<int>(align) : 0;

            AttributedString txt;
            txt.append(String::fromUTF8(text), Fonts::getDefaultFont(fontHeight * 1.21f), currentColour);

            TextLayout layout;
            layout.createLayout(txt, w);

            // 0, 1 and 2 are left, centre and right at the top, the next three are in the middle, and the last three at the bottom
            auto const left = x - layout.getWidth() * (alignment % 3) * 0.5f, top = y - layout.getHeight() * (alignment / 3) * 0.5f;
            g.drawTextLayout(layout, Rectangle<float>(left, top, w, layout.getHeight()), false);
            break;
        }
        case DrawType::SVG: {
            VZGraphics::ScopedSaveState const state(g);
            g.addTransform(AffineTransform::translation(a[0], a[1]));
            drawSVG(g, text);
            break;
        }
        case DrawType::Image: {
            auto findFile = [this](String const& name) {
                if (auto patch = cnv->patch.getPointer()) {
                    if ((name.startsWith("/") || name.startsWith("./") || name.startsWith("../")) && File(name).existsAsFile()) {
                        return File(name);
                    }

                    char dir[MAXPDSTRING];
                    char* file;

                    int const fd = canvas_open(patch.get(), name.toRawUTF8(), "", dir, &file, MAXPDSTRING, 0);
                    if (fd >= 0) {
                        sys_close(fd);
                        return File(String::fromUTF8(dir)).getChildFile(String::fromUTF8(file));
                    }
                }
                return File(name);
            };

            g.drawTexture(images[hash(text)], { a[0], a[1] }, [&] {
                return ImageFileFormat::loadFrom(findFile(String::fromUTF8(text)));
            });
            break;
        }
        case DrawType::FillPath: {
            auto path = createPath(text, points, command.numPoints);
            path.closeSubPath();
            g.fillPath(path);
            break;
        }
        case DrawType::StrokePath:
            g.strokePath(createPath(text, points, command.numPoints), PathStrokeType(a[0]));
            break;
        case DrawType::Translate:
            g.addTransform(AffineTransform::translation(a[0], a[1]));
            break;
        case DrawType::Scale:
            g.addTransform(AffineTransform::scale(a[0], a[1]));
            break;
        case DrawType::ResetTransform:
            g.restoreState();
            g.saveState();
            break;
        }
    }
};

inline t_plugdata_graphics const GraphicsObject::graphics = {
    .version = 1,
    .set_color = recordShape<DrawType::SetColour>,
    .fill_all = recordShape<DrawType::FillAll>,
    .fill_ellipse = recordShape<DrawType::FillEllipse>,
    .stroke_ellipse = recordShape<DrawType::StrokeEllipse>,
    .fill_rect = recordShape<DrawType::FillRect>,
    .stroke_rect = recordShape<DrawType::StrokeRect>,
    .fill_rounded_rect = recordShape<DrawType::FillRoundedRect>,
    .stroke_rounded_rect = recordShape<DrawType::StrokeRoundedRect>,
    .draw_line = recordShape<DrawType::Line>,
    .draw_text = recordText<DrawType::Text>,
    .draw_svg = recordText<DrawType::SVG>,
    .draw_image = recordText<DrawType::Image>,
    .fill_path = recordPath<DrawType::FillPath>,
    .stroke_path = recordPath<DrawType::StrokePath>,
    .translate = recordShape<DrawType::Translate>,
    .scale = recordShape<DrawType::Scale>,
    .reset_transform = recordShape<DrawType::ResetTransform>,
    .text_size = getTextSize,
    .repaint = repaintObject,
    .resized = updateObjectBounds
};
