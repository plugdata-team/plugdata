/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

#include <juce_animation/juce_animation.h>
#include <m_pd.h>

#include <readerwriterqueue.h>
#include "Constants.h"
#include "Iolet.h"       // Move to impl
#include "Pd/Instance.h" // Move to impl
#include "Pd/MessageListener.h"
#include "Utility/RateReducer.h"
#include "Utility/ModifierKeyListener.h"
#include "Utility/NVGUtils.h"
#include "LookAndFeel.h"

using PathPlan = SmallArray<Point<float>>;

class Canvas;
class Connection final : public Component
    , public ComponentListener
    , public ChangeListener
    , public pd::MessageListener
    , public NVGComponent {
public:
    int inIdx;
    int outIdx;
    int numSignalChannels = 1;

    WeakReference<Iolet> inlet, outlet;
    WeakReference<Object> inobj, outobj;

    Path toDrawLocalSpace;
    String lastId;

    Connection(Canvas* parent, Iolet* start, Iolet* end, pd::WeakReference const& oc);
    ~Connection() override;

    static Path getNonSegmentedPath(Point<float> start, Point<float> end, bool useStraightConnections);

    // Manual path/bounds management (previously provided by DrawablePath/DrawableComponent)
    void setPath(Path const& newPath);
    Path const& getPath() const { return path; }

    bool isSegmented() const;
    void setSegmented(bool segmented);

    bool intersectsRectangle(Rectangle<int> rectToIntersect) const;

    void render(NVGcontext* nvg) override;
    void renderConnectionOrder(NVGcontext* nvg, SmallArray<Point<float>>& positions) const;

    void updatePath();

    void updateReconnectHandle();

    void forceUpdate();

    void lookAndFeelChanged() override;

    void changeListenerCallback(ChangeBroadcaster* source) override;

    bool hitTest(int x, int y) override;
    bool containsPoint(Point<float> position) const;

    void mouseDown(MouseEvent const& e) override;
    void mouseMove(MouseEvent const& e) override;
    void mouseDrag(MouseEvent const& e) override;
    void mouseUp(MouseEvent const& e) override;
    void mouseEnter(MouseEvent const& e) override;
    void mouseExit(MouseEvent const& e) override;

    // The canvas listens to our mouse events, and passes these on itself
    void mouseWheelMove(MouseEvent const&, MouseWheelDetails const&) override { }
    void mouseMagnify(MouseEvent const&, float) override { }

    Point<float> getStartPoint() const;
    Point<float> getEndPoint() const;

    void reconnect(Iolet const* target);

    bool intersects(Rectangle<float> toCheck, int accuracy = 4) const;
    int getClosestLineIdx(Point<float> const& position, PathPlan const& plan) const;

    // Corner editing, positions are in canvas coordinates
    int getNumCorners() const;
    void addCorner(Point<float> const& position);
    void removeCorner(int cornerIdx);

    void setPointer(t_outconnect* ptr);
    void setPointer(pd::WeakReference const& ptr);
    t_outconnect* getPointer() const;

    t_symbol* getPathState() const;
    void pushPathState(bool force = false);

    void popPathState();

    void componentMovedOrResized(Component& component, bool wasMoved, bool wasResized) override;

    // Pathfinding
    void findPath();

    void applyBestPath();

    void receiveMessage(t_symbol* symbol, SmallArray<pd::Atom> const& atoms) override;

    bool isSelected() const;

    bool isMouseHovering() const { return isHovering; }
    bool isOutletHovered() const;
    void updateDebugSettings();

    StringArray getMessageFormated() const;

private:
    enum SegmentDirection { ZeroLength,
        Horizontal,
        Vertical };

    SegmentDirection getSegmentDirection(int idx) const;
    void sanitisePlan();

    PathPlan findRoute(Point<float> start, Point<float> end, SmallArray<Rectangle<float>> const& obstacles) const;
    static PathPlan findSimpleRoute(Point<float> start, Point<float> end, SmallArray<Rectangle<float>> const& obstacles);

    // Pathfinding settings, in canvas pixels
    static constexpr float routeClearance = 10.0f;
    static constexpr float routePreferredClearance = 20.0f;
    static constexpr float routeBendPenalty = 40.0f;
    static constexpr float routeStubLength = 16.0f;
    static constexpr float routeDetourMargin = 160.0f;
    static constexpr float routeBlockedPenalty = 10000.0f;
    static constexpr int routeMaxObstacles = 24;
    static constexpr int routeMaxGridPoints = 16384;

    int getNumSignalChannels() const;

    NVGcolor getConnectionColour() const;

    void setSelected(bool shouldBeSelected);

    // Recomputes the component bounds to enclose the current path, expanded by the
    // stroke thickness. Used for hit detection and drawing the reconnect handles.
    void updateBounds();

    float getPathWidth() const;

    Path path;

    SmallArray<SafePointer<Connection>> reconnecting;
    Rectangle<float> startReconnectHandle, endReconnectHandle;

    PathPlan currentPlan;

    Value locked;
    Value presentationMode;

    NVGcolor handleColour, shadowColour, outlineColour;

    RectangleList<int> clipRegion;

    enum CableType { DataCable,
        GemCable,
        SignalCable };
    CableType cableType;

    Canvas* cnv;

    Point<float> previousPStart = Point<float>();

    int dragIdx = -1;

    float mouseDownPosition = 0;

    NVGCachedPath cachedPath;
    pd::WeakReference ptr;

    SmallArray<pd::Atom> lastValue;
    t_symbol* lastSelector = nullptr;

    float offset = 0.0f;
    float pathLength = 0.0f;

    std::unique_ptr<VBlankAnimatorUpdater> updater;
    Animator activityStateAnimator = ValueAnimatorBuilder { }
                                         .withDurationMs(140)
                                         .withEasing(Easings::createEaseInOut())
                                         .withValueChangedCallback([this](float v) {
                                             offset = v;
                                             repaint();
                                         })
                                         .build();

    PlugDataLook::ConnectionStyle connectionStyle = PlugDataLook::ConnectionStyleDefault;
    bool selectedFlag : 1 = false;
    bool wasSelected : 1 = false;
    bool segmented : 1 = false;
    bool isHovering : 1 = false;
    bool isInStartReconnectHandle : 1 = false;
    bool isInEndReconnectHandle : 1 = false;

    friend class ConnectionPathUpdater;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Connection)
};

class ConnectionBeingCreated final : public Component
    , public NVGComponent {
    Iolet::SafePointer<Iolet> iolet;
    Component* cnv;
    Point<float> lastMousePos;

    Path path;

public:
    ConnectionBeingCreated(Iolet* target, Component* canvas)
        : NVGComponent(this)
        , iolet(target)
        , cnv(canvas)
    {
        // Only listen for mouse-events on canvas and the original iolet
        setPaintingIsUnclipped(true);
        setInterceptsMouseClicks(false, true);
        cnv->addMouseListener(this, true);
        iolet->addMouseListener(this, false);

        cnv->addAndMakeVisible(this);
        cnv->repaint();

        setAlwaysOnTop(true);
        setAccessible(false);
    }

    ~ConnectionBeingCreated() override
    {
        cnv->removeMouseListener(this);
        if (iolet) {
            iolet->removeMouseListener(this);
            iolet->setTargeted(false);
        }
    }

    // Manual path/bounds management (previously provided by DrawablePath/DrawableComponent)
    void setPath(Path const& newPath)
    {
        path = newPath;
        updateBounds();
    }

    Path const& getPath() const { return path; }

    // Resizes the component to enclose the path, expanded by the stroke thickness
    void updateBounds()
    {
        if (path.isEmpty()) {
            setBounds({});
            return;
        }
        setBounds(path.getBounds().expanded(4.0f).getSmallestIntegerContainer());
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (rateReducer.tooFast())
            return;

        updatePosition(e.getEventRelativeTo(cnv).position);
        scrollViewport(cnv, e);
    }

    void mouseMove(MouseEvent const& e) override
    {
        if (rateReducer.tooFast())
            return;

        updatePosition(e.getEventRelativeTo(cnv).position);
        scrollViewport(cnv, e);
    }

    // We only listen to the canvas, which passes these on itself
    void mouseWheelMove(MouseEvent const&, MouseWheelDetails const&) override { }
    void mouseMagnify(MouseEvent const&, float) override { }

    void updatePosition(Point<float> const cursorPoint)
    {
        if (!iolet)
            return;

        auto const ioletPoint = cnv->getLocalPoint(reinterpret_cast<Component*>(iolet->getObject()), iolet->getBounds().toFloat().getCentre());
        auto const& startPoint = iolet->isInlet() ? cursorPoint : ioletPoint;
        auto const& endPoint = iolet->isInlet() ? ioletPoint : cursorPoint;

        lastMousePos = cursorPoint;
        auto const connectionPath = Connection::getNonSegmentedPath(startPoint.toFloat(), endPoint.toFloat(), getPlugDataLook(*cnv).getUseStraightConnections());
        setPath(connectionPath);

        repaint();
        iolet->repaint();
    }

    static void scrollViewport(Component* cnvComp, MouseEvent const& e);

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours(*this);

        auto const shadowColour = colours.canvasBackgroundColour.contrasting(0.06f).withAlpha(0.24f);

        NVGScopedState scopedState(nvg);
        setJUCEPath(nvg, getPath());

        auto const connectionStyle = getPlugDataLook(*this).getConnectionStyle();
        float cableThickness;
        switch (connectionStyle) {
        case PlugDataLook::ConnectionStyleVanilla:
            cableThickness = iolet && iolet->isSignal() ? 4.5f : 2.5f;
            break;
        case PlugDataLook::ConnectionStyleThin:
            cableThickness = 3.0f;
            break;
        default:
            cableThickness = 4.5f;
            break;
        }

        nanovg::nvgStrokeWidth(nvg, cableThickness);

        if (iolet && iolet->isSignal() && connectionStyle != PlugDataLook::ConnectionStyleVanilla) {
            auto const lineColour = colours.signalColour.brighter(0.6f);
            auto dashColor = nvgColour(shadowColour);
            dashColor.a = 255;
            dashColor.r *= 0.4f;
            dashColor.g *= 0.4f;
            dashColor.b *= 0.4f;
            nanovg::nvgStrokePaint(nvg, nanovg::nvgDoubleStroke(nvg, nvgColour(lineColour), nvgColour(shadowColour), dashColor, 2.5f, false, false, 0.0f));
            nanovg::nvgStroke(nvg);
        } else {
            auto const lineColour = colours.dataColour.brighter(0.6f);
            nanovg::nvgStrokePaint(nvg, nanovg::nvgDoubleStroke(nvg, nvgColour(lineColour), nvgColour(shadowColour), nvgColour(Colours::transparentBlack), 0.0f, false, false, 0.0f));
            nanovg::nvgStroke(nvg);
        }

        nanovg::nvgBeginPath(nvg);
        nanovg::nvgFillColor(nvg, nanovg::nvgRGBAf(0.6f, 0.6f, 0.6f, 0.7f));
        nanovg::nvgCircle(nvg, lastMousePos.x, lastMousePos.y, 3.5f);
        nanovg::nvgFill(nvg);
    }

    void toNextIolet()
    {
        if (!iolet)
            return;

        iolet->removeMouseListener(this);
        iolet->setTargeted(false);

        iolet = iolet->getNextIolet();
        iolet->addMouseListener(this, false);
        iolet->setTargeted(true);

        updatePosition(cnv->getMouseXYRelative().toFloat());
    }

    Iolet* getIolet()
    {
        return iolet;
    }

    RateReducer rateReducer = RateReducer(90);
};

// Helper class to group connection path changes together into undoable/redoable actions
class ConnectionPathUpdater final : public Timer {
    Canvas* canvas;

    moodycamel::ReaderWriterQueue<std::pair<Component::SafePointer<Connection>, t_symbol*>> connectionUpdateQueue;

public:
    explicit ConnectionPathUpdater(Canvas* cnv)
        : canvas(cnv)
    {
    }

    void pushPathState(Connection* connection, t_symbol* newPathState)
    {
        connectionUpdateQueue.enqueue({ connection, newPathState });
        startTimer(50);
    }

    void timerCallback() override;
};
