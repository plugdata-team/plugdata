/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#include <juce_gui_basics/juce_gui_basics.h>
#include "Utility/Config.h"
#include "Utility/Fonts.h"

#include "Sidebar/Sidebar.h"
#include "Statusbar.h"
#include "Canvas.h"
#include "Object.h"
#include "Connection.h"
#include "DetectiveMode.h"
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "LookAndFeel.h"
#include "Components/SuggestionComponent.h"
#include "CanvasViewport.h"

#include "Objects/ObjectBase.h"

#include "Dialogs/Dialogs.h"
#include "Components/GraphArea.h"
#include "Components/CanvasBorderResizer.h"
#include "Components/ConnectionMessageDisplay.h"

#include "Components/CanvasSearchHighlight.h"

extern "C" {
void canvas_setgraph(t_glist* x, int flag, int nogoprect);
}

class ObjectsResizer final : public Component
    , NVGComponent
    , Value::Listener {
public:
    enum class ResizerMode { Horizontal,
        Vertical };

    ObjectsResizer(Canvas* parentCanvas, std::function<float(Rectangle<int> bounds)> onResize, std::function<void(Point<int> pos)> onMove, ResizerMode const mode = ResizerMode::Horizontal)
        : NVGComponent(this)
        , border(this, &constrainer)
        , cnv(parentCanvas)
        , mode(mode)
        , onResize(std::move(onResize))
        , onMove(std::move(onMove))
    {
        cnv->addAndMakeVisible(this);
        setAlwaysOnTop(true);

        cnv->zoomScale.addListener(this);

        auto selectedObjectBounds = Rectangle<int>();

        auto smallestObjectWidthOrHeight = std::numeric_limits<int>::max();
        auto largestObjectWidthOrHeight = 0;

        // work out the bounds for all objects, and also the bounds for the largest object (used for min size of constrainer)
        for (auto* obj : cnv->getSelectionOfType<Object>()) {
            obj->hideHandles(true);

            selectedObjectBounds = selectedObjectBounds.getUnion(obj->getBounds().reduced(Object::margin, Object::margin));

            // Find the smallest object to make the min constrainer size
            if (mode == ResizerMode::Horizontal) {
                auto const objWidth = obj->getObjectBounds().getWidth();
                if (objWidth < smallestObjectWidthOrHeight) {
                    smallestObjectWidthOrHeight = objWidth;
                }
                if (objWidth > largestObjectWidthOrHeight) {
                    largestObjectWidthOrHeight = objWidth;
                }
            } else {
                auto const objHeight = obj->getObjectBounds().getHeight();
                if (objHeight < smallestObjectWidthOrHeight) {
                    smallestObjectWidthOrHeight = objHeight;
                }
                if (objHeight > largestObjectWidthOrHeight) {
                    largestObjectWidthOrHeight = objHeight;
                }
            }
        }

        setBorderScale(cnv->zoomScale);

        if (mode == ResizerMode::Horizontal) {
            constrainer.setMinimumWidth(largestObjectWidthOrHeight + tabMargin * 2);
        } else {
            constrainer.setMinimumHeight(largestObjectWidthOrHeight + tabMargin * 2);
        }

        addAndMakeVisible(border);

        setBounds(selectedObjectBounds.expanded(tabMargin));
    }

    ~ObjectsResizer() override
    {
        for (auto* obj : cnv->getSelectionOfType<Object>()) {
            obj->hideHandles(false);
        }

        if (cnv) {
            cnv->zoomScale.removeListener(this);
        }
    }

    void setBorderScale(Value const& canvasScale)
    {
        auto const scale = getValue<float>(canvasScale);
        auto const borderSize = std::max(12.0f, 12 / scale);
        if (mode == ResizerMode::Horizontal) {
            border.setBorderThickness(BorderSize<int>(0, borderSize, 0, borderSize));
        } else {
            border.setBorderThickness(BorderSize<int>(borderSize, 0, borderSize, 0));
        }
    }

    void valueChanged(Value& v) override
    {
        if (v.refersToSameSourceAs(cnv->zoomScale)) {
            setBorderScale(cnv->zoomScale);
        }
    }

    bool hitTest(int x, int y) override
    {
        if (cnv->panningModifierDown() || (cnv->viewport && cnv->viewport->isPerformingGesture()) || ModifierKeys::getCurrentModifiers().isAnyModifierKeyDown())
            return false;

        return true;
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (e.mods.isLeftButtonDown())
            originalPos = getPosition();

        // We can allow launching the right-click menu, however we would need to turn off alignment etc...
        // if (e.mods.isRightButtonDown()){
        //    cnv->objectLayer.getComponentAt(e.getEventRelativeTo(cnv).getPosition())->mouseDown(e);
        //}
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (e.originalComponent == &border)
            return;
        if (e.mods.isLeftButtonDown()) {
            auto const delta = e.getPosition() - e.getMouseDownPosition();
            auto const newPos = originalPos + delta;
            setTopLeftPosition(newPos);
        }
    }

    void moved() override
    {
        onMove(getPosition());
    }

    void resized() override
    {
        border.setBounds(getLocalBounds().expanded(tabMargin));
        spacer = onResize(getBounds().reduced(tabMargin));
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours(*this);

        // draw background and outline
        auto const b = getBounds().reduced(tabMargin);
        auto iCol = nvgColour(colours.objectSelectedOutlineColour);

        iCol.a = 5; // Make the inner colour semi-transparent
        nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), iCol, nvgColour(colours.objectSelectedOutlineColour), getPlugDataLook(*this).getObjectCornerRadius());

        // Draw handles at edge
        cnv->renderResizeHandles(nvg, nvgColour(colours.objectSelectedOutlineColour), b.toFloat().expanded(2.5f));
    }

private:
    ResizableBorderComponent border;
    ComponentBoundsConstrainer constrainer;
    Canvas* cnv;
    int tabMargin = Object::margin;

    Point<int> originalPos;
    float spacer = 0;

    ResizerMode mode;

    std::function<float(Rectangle<int>)> onResize;
    std::function<void(Point<int>)> onMove;
};

static StackArray<int, 6> const pdFontSizes = { 8, 10, 12, 16, 24, 36 };

Canvas::Canvas(PluginEditor* parent, pd::Patch::Ptr p, Component* parentGraph)
    : NVGComponent(this)
    , editor(parent)
    , pd(parent->pd)
    , refCountedPatch(p)
    , patch(*p)
    , presentationMode(false)
    , canvasOrigin(Point<int>(infiniteCanvasSize / 2, infiniteCanvasSize / 2))
    , graphArea(nullptr)
    , parameters(this)
{
    selectedComponents.addChangeListener(this);

    addAndMakeVisible(objectLayer);
    addAndMakeVisible(connectionLayer);

    objectLayer.setInterceptsMouseClicks(false, true);
    connectionLayer.setInterceptsMouseClicks(false, true);

    Rectangle<int> patchBounds;
    if (auto patchPtr = patch.getPointer()) {
        patchBounds = patch.getBounds();
        isGraphChild = glist_isgraph(patchPtr.get());
        hideNameAndArgs = static_cast<bool>(patchPtr->gl_hidetext);

        patchWidth = patchBounds.getWidth();
        patchHeight = patchBounds.getHeight();
        updateGraphBounds();
        updateGraphRange();
    }
    updatePatchFontSize();

    pd->registerMessageListener(patch.getUncheckedPointer(), this);

    isGraphChild.addListener(this);
    hideNameAndArgs.addListener(this);
    xRange.addListener(this);
    yRange.addListener(this);
    patchWidth.addListener(this);
    patchHeight.addListener(this);
    patchFontSize.addListener(this);
    graphSize.addListener(this);
    graphPosition.addListener(this);

    // initialize to default zoom
    auto const defaultZoom = SettingsFile::getInstance()->getPropertyAsValue("default_zoom");
    zoomScale.setValue(getValue<float>(defaultZoom) / 100.0f);
    zoomScale.addListener(this);

    setSize(infiniteCanvasSize, infiniteCanvasSize);

    // Check if canvas belongs to a graph
    if (parentGraph) {
        setLookAndFeel(&editor->getLookAndFeel());
        parentGraph->addAndMakeVisible(this);
        setInterceptsMouseClicks(false, true);
        isGraph = true;
    } else {
        isGraph = false;
    }
    if (!isGraph) {
        pathUpdater = std::make_unique<ConnectionPathUpdater>(this);
        canvasBorderResizer = std::make_unique<BorderResizer>(this);
        canvasBorderResizer->setCentrePosition(canvasOrigin.x + patchBounds.getWidth(), canvasOrigin.y + patchBounds.getHeight());
        addAndMakeVisible(canvasBorderResizer.get());

        auto* canvasViewport = new CanvasViewport(editor, this);
        canvasViewport->onScroll = [this] {
            if (suggestor) {
                suggestor->updateBounds();
            }
            if (graphArea) {
                graphArea->updateBounds();
            }
        };
        viewport.reset(canvasViewport); // Owned by the tabbar, but doesn't exist for graph!
        restoreViewportState();
    }

    commandLocked.referTo(pd->commandLocked);
    commandLocked.addListener(this);

    // pd->commandLocked doesn't get updated when a canvas isn't active
    // So we set it to false here when a canvas is remade
    // Otherwise the last canvas could have set it true, and it would still be
    // in that state without command actually being locked
    if (!isGraph)
        commandLocked.setValue(false);

    // Add draggable border for setting graph position
    if (getValue<bool>(isGraphChild) && !isGraph) {
        graphArea = std::make_unique<GraphArea>(this);
        addAndMakeVisible(*graphArea);
        graphArea->setAlwaysOnTop(true);
    }

    // Add lasso component
    addAndMakeVisible(&lasso);
    lasso.setAlwaysOnTop(true);

    setWantsKeyboardFocus(true);

    if (!isGraph) {
        presentationMode = patch.presentationMode;
        connectionLayer.setVisible(!patch.presentationMode);
        presentationMode.addListener(this);
    }

    synchronise();
    handleUpdateNowIfNeeded();

    // Start in unlocked mode if the patch is empty
    if (objects.empty()) {
        locked = false;
        if (auto patchPtr = patch.getPointer())
            patchPtr->gl_edit = false;
    } else {
        if (auto patchPtr = patch.getPointer())
            locked = !patchPtr->gl_edit;
    }

    locked.addListener(this);

    editor->addModifierKeyListener(this);

    orderConnections();

    parameters.addParamBool("Is graph", cGeneral, &isGraphChild, { "No", "Yes" }, 0);
    parameters.addParamBool("Hide name and arguments", cGeneral, &hideNameAndArgs, { "No", "Yes" }, 0);
    parameters.enableWhen(&hideNameAndArgs, &isGraphChild);
    parameters.addParamRange("X range", cGeneral, &xRange, { 0.0f, 1.0f });
    parameters.addParamRange("Y range", cGeneral, &yRange, { 1.0f, 0.0f });

    auto onInteractionFn = [this](bool const state) {
        dimensionsAreBeingEdited = state;
        repaint();
    };

    parameters.addParamInt("Width", cDimensions, &patchWidth, 527, true, 0, 1 << 30, onInteractionFn);
    parameters.addParamInt("Height", cDimensions, &patchHeight, 327, true, 0, 1 << 30, onInteractionFn);
    parameters.addParamCombo("Font size", cDimensions, &patchFontSize, { "8", "10", "12", "16", "24", "36" }, 3);

    parameters.addParamRangeInt("Graph position", cGeneral, &graphPosition, { 0, 0 });
    parameters.addParamRangeInt("Graph size", cGeneral, &graphSize, { 200, 140 });

    lookAndFeelChanged();
}

Canvas::~Canvas()
{
    for (auto* object : objects) {
        object->hideEditor();
    }

    saveViewportState();
    zoomScale.removeListener(this);
    editor->removeModifierKeyListener(this);
    pd->unregisterMessageListener(this);

    // The plugin mode canvas also counts as a graph, but its toplevel patch stays open
    if (isGraph && getValue<bool>(isGraphChild)) {
        if (auto p = patch.getPointer(); p && p->gl_owner)
            patch.setVisible(false);
    }

    selectedComponents.removeChangeListener(this);
}

void Canvas::changeListenerCallback(ChangeBroadcaster* c)
{
    if (c == &selectedComponents) {
        auto isSelectedDifferent = [](SelectedItemSet<WeakReference<Component>> const& set1, SelectedItemSet<WeakReference<Component>> const& set2) -> bool {
            if (set1.getNumSelected() != set2.getNumSelected())
                return true;
            for (int i = 0; i < set1.getNumSelected(); i++) {
                if (!set2.isSelected(set1.getSelectedItem(i)))
                    return true;
            }
            return false; // identical
        };

        if (isSelectedDifferent(selectedComponents, previousSelectedComponents)) {
            previousSelectedComponents = selectedComponents;
            editor->updateSelection(this);
        }
    }
}

void Canvas::lookAndFeelChanged()
{
    dotsLargeImage.setDirty();
    resizeHandleImage.setDirty();
}

void Canvas::parentHierarchyChanged()
{
    // If the canvas has been added back into the editor, update the look and feel
    // We need to do this because canvases are removed from the parent hierarchy when not visible
    // TODO: consider setting a flag when look and feel actually changes, and read that here
    if (getParentComponent()) {
        sendLookAndFeelChange();
    }
}

void Canvas::updateCanvasDots(NVGcontext* nvg)
{
    auto const pixelScale = editor->getRenderScale();
    auto zoom = getValue<float>(zoomScale);

    auto gridLogicalSize = objectGrid.gridSize ? objectGrid.gridSize : 25;
    auto constexpr gridSizeCommon = 300;
    auto const gridBufferSize = gridSizeCommon * pixelScale * zoom;

    if (dotsLargeImage.needsUpdate(gridBufferSize, gridBufferSize) || lastObjectGridSize != gridLogicalSize) {
        lastObjectGridSize = gridLogicalSize;

        dotsLargeImage.renderToFramebuffer(nvg, gridBufferSize, gridBufferSize, [this, gridBufferSize, gridLogicalSize, zoom, pixelScale](NVGcontext* nvg){
            auto const& colours = getThemeColours(*this);


            nanovg::viewport(nvg, 0, 0, gridBufferSize, gridBufferSize);
            nanovg::clear(nvg);
            nanovg::nvgBeginFrame(nvg, gridSizeCommon * zoom, gridSizeCommon * zoom, pixelScale);
            nanovg::nvgScale(nvg, zoom, zoom);

            nanovg::nvgFillColor(nvg, nvgColour(colours.canvasBackgroundColour));
            nanovg::nvgFillRect(nvg, 0, 0, gridSizeCommon, gridSizeCommon);

            float const ellipseRadius = zoom < 1.0f ? jmap(zoom, 0.25f, 1.0f, 3.0f, 1.0f) : 1.0f;

            int decim = 0;
            switch (gridLogicalSize) {
            case 5:
            case 10:
                if (zoom < 1.0f)
                    decim = 4;
                if (zoom < 0.5f)
                    decim = 6;
                break;
            case 15:
                if (zoom < 1.0f)
                    decim = 4;
                if (zoom < 0.5f)
                    decim = 8;
                break;
            case 20:
            case 25:
                if (zoom < 1.0f)
                    decim = 3;
                if (zoom < 0.5f)
                    decim = 6;
                break;
            case 30:
                if (zoom < 1.0f)
                    decim = 12;
                if (zoom < 0.5f)
                    decim = 12;
                break;
            default: break;
            }

            auto markingColour = colours.canvasDotsColour.interpolatedWith(colours.canvasBackgroundColour, 0.2f);
            auto const majorDotColour = markingColour.withAlpha(std::min(zoom * 0.8f, 1.0f));

            nanovg::nvgFillColor(nvg, nvgColour(majorDotColour));

            // Draw ellipses on the grid
            for (int x = 0; x <= gridSizeCommon; x += gridLogicalSize)
            {
                for (int y = 0; y <= gridSizeCommon; y += gridLogicalSize)
                {
                    NVGcolor c = nvgColour(majorDotColour);
                    if (decim != 0) {
                        if (x % decim && y % decim)
                            continue;
                        if (x % decim == 0 && y % decim == 0)
                            c = nvgColour(markingColour);
                    }
                    // Add half smallest dot offset so the dot isn't at the edge of the texture
                    // We remove this when we position the texture on the canvas
                    float const centerX = static_cast<float>(x) + 2.5f;
                    float const centerY = static_cast<float>(y) + 2.5f;
                    float const ellipseSize = ellipseRadius * 2.0f;
                    nanovg::nvgDrawRoundedRect(nvg, centerX - ellipseRadius, centerY - ellipseRadius, ellipseSize, ellipseSize, c, c, ellipseRadius);
                }
            }

            nanovg::nvgGlobalScissor(nvg, 0, 0, gridBufferSize, gridBufferSize);
            nanovg::nvgEndFrameWithoutPublishing(nvg);
        }, NVG_IMAGE_REPEATX | NVG_IMAGE_REPEATY);
    }
}

void Canvas::renderResizeHandles(NVGcontext* nvg, NVGcolor const colour, Rectangle<float> const bounds)
{
    auto constexpr resizeHandleSize = 9.0f;
    auto constexpr resizeHandleMargin = 1.0f;
    auto constexpr resizeHandleImageSize = resizeHandleSize + resizeHandleMargin * 2.0f;

    auto const scale = getValue<float>(zoomScale) * editor->getRenderScale();
    auto const pixelSize = jlimit(8, 256, nextPowerOfTwo(static_cast<int>(std::ceil(resizeHandleImageSize * scale))));

    if (resizeHandleImage.needsUpdate(pixelSize, pixelSize)) {
        constexpr float kappa = 0.5522847498307936f;
        auto const innerOffset = static_cast<float>(Object::margin) / 2.0f;
        auto const outerRadius = jlimit(0.0f, resizeHandleSize * 0.5f, Corners::resizeHanleCornerRadius);
        auto const innerRadius = jlimit(0.0f, resizeHandleSize - innerOffset, getPlugDataLook(*this).getObjectCornerRadius());
        auto const outerControl = outerRadius * (1.0f - kappa);
        auto const innerControl = innerRadius * (1.0f - kappa);

        Path handleShape;
        handleShape.startNewSubPath(outerRadius, 0.0f);
        handleShape.lineTo(resizeHandleSize - outerRadius, 0.0f);
        handleShape.cubicTo(resizeHandleSize - outerControl, 0.0f, resizeHandleSize, outerControl, resizeHandleSize, outerRadius);
        handleShape.lineTo(resizeHandleSize, innerOffset);
        handleShape.lineTo(innerOffset + innerRadius, innerOffset);
        if (innerRadius > 0.0f) {
            handleShape.cubicTo(innerOffset + innerControl, innerOffset, innerOffset, innerOffset + innerControl, innerOffset, innerOffset + innerRadius);
        } else {
            handleShape.lineTo(innerOffset, innerOffset);
        }
        handleShape.lineTo(innerOffset, resizeHandleSize);
        handleShape.lineTo(outerRadius, resizeHandleSize);
        handleShape.cubicTo(outerControl, resizeHandleSize, 0.0f, resizeHandleSize - outerControl, 0.0f, resizeHandleSize - outerRadius);
        handleShape.lineTo(0.0f, outerRadius);
        handleShape.cubicTo(0.0f, outerControl, outerControl, 0.0f, outerRadius, 0.0f);
        handleShape.closeSubPath();

        resizeHandleImage = NVGImage(nvg, pixelSize, pixelSize, [handleShape, pixelSize](Graphics& g) {
            g.setColour(Colours::white);
            g.fillPath(handleShape, AffineTransform::translation(resizeHandleMargin, resizeHandleMargin).scaled(pixelSize / resizeHandleImageSize));
        }, NVGImage::AlphaImage);
    }

    if (!resizeHandleImage.isValid())
        return;
    
    auto const imageId = resizeHandleImage.getImageId();
    NVGScopedState scopedState(nvg);
    for (int i = 0; i < 4; i++) {
        bool const isRight = i == 1 || i == 2;
        bool const isBottom = i >= 2;
        auto const x = isRight ? bounds.getRight() + resizeHandleMargin : bounds.getX() - resizeHandleMargin;
        auto const y = isBottom ? bounds.getBottom() + resizeHandleMargin : bounds.getY() - resizeHandleMargin;

        nanovg::nvgFillPaint(nvg, nanovg::nvgImageAlphaPattern(nvg, x, y, resizeHandleImageSize, resizeHandleImageSize, i * MathConstants<float>::halfPi, imageId, colour));
        nanovg::nvgFillRect(nvg, isRight ? x - resizeHandleImageSize : x, isBottom ? y - resizeHandleImageSize : y, resizeHandleImageSize, resizeHandleImageSize);
    }
}

// Callback from canvasViewport to perform actual rendering
void Canvas::performRender(NVGcontext* nvg, Rectangle<int> invalidRegion)
{
    auto const& colours = getThemeColours(*this);

    constexpr auto halfSize = infiniteCanvasSize / 2;
    auto const zoom = getValue<float>(zoomScale);
    bool const isLocked = getValue<bool>(locked);
    nanovg::nvgSave(nvg);

    if (viewport) {
        nanovg::nvgTranslate(nvg, -viewport->getViewPositionX(), -viewport->getViewPositionY());
        nanovg::nvgScale(nvg, zoom, zoom);
        invalidRegion = invalidRegion.translated(viewport->getViewPositionX(), viewport->getViewPositionY());
        invalidRegion /= zoom;

        if (isLocked) {
            nanovg::nvgFillColor(nvg, nvgColour(colours.canvasBackgroundColour));
            nanovg::nvgFillRect(nvg, invalidRegion.getX(), invalidRegion.getY(), invalidRegion.getWidth(), invalidRegion.getHeight());
        } else {
            // Use least common multiple of grid sizes: 5,10,15,20,25,30 for texture size for now
            // We repeat the texture on GPU, this is so the texture does not become too small for GPU processing
            // There will be a best fit depending on CPU/GPU calcuations.
            // But currently 300 works well on GPU.
            {
                constexpr auto gridSizeCommon = 300;
                updateCanvasDots(nvg);

                NVGScopedState scopedState(nvg);
                // offset image texture by 2.5f so no dots are on the edge of the texture
                nanovg::nvgTranslate(nvg, canvasOrigin.x - 2.5f, canvasOrigin.x - 2.5f);

                nanovg::nvgFillPaint(nvg, nanovg::nvgImagePattern(nvg, 0, 0, gridSizeCommon, gridSizeCommon, 0, dotsLargeImage.getImage(), 1));
                auto startPos = infiniteCanvasSize / 2;
                nanovg::nvgFillRect(nvg, -startPos, -startPos, infiniteCanvasSize, infiniteCanvasSize);
            }
        }
    }

    if (canvasBorderResizer && canvasBorderResizer->isVisible())
        canvasBorderResizer->renderBackground(nvg);

    // Render objects like [drawcurve], [fillcurve] etc. at the back
    for (auto drawable : drawables) {
        if (drawable) {
            auto const* component = dynamic_cast<Component*>(drawable.get());
            if (invalidRegion.intersects(component->getBounds())) {
                drawable->render(nvg);
            }
        }
    }

    if (::getValue<bool>(presentationMode) || isGraph) {
        renderAllObjects(nvg, invalidRegion);
        // render presentation mode as clipped 'virtual' plugin view
        if (::getValue<bool>(presentationMode)) {
            auto const borderWidth = getValue<float>(patchWidth);
            auto const borderHeight = getValue<float>(patchHeight);
            constexpr auto pos = Point<int>(halfSize, halfSize);
            auto const scale = getValue<float>(zoomScale);
            auto const windowCorner = Corners::windowCornerRadius / scale;

            NVGScopedState scopedState(nvg);

            // background colour to crop outside of border area
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgRect(nvg, 0, 0, infiniteCanvasSize, infiniteCanvasSize);
            nanovg::nvgPathWinding(nvg, NVG_HOLE);
            nanovg::nvgRoundedRect(nvg, pos.getX(), pos.getY(), borderWidth, borderHeight, windowCorner);
            nanovg::nvgFillColor(nvg, nvgColour(colours.presentationBackgroundColour));
            nanovg::nvgFill(nvg);

            // background drop shadow to simulate a virtual plugin
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgRect(nvg, 0, 0, infiniteCanvasSize, infiniteCanvasSize);
            nanovg::nvgPathWinding(nvg, NVG_HOLE);
            nanovg::nvgRoundedRect(nvg, pos.getX(), pos.getY(), borderWidth, borderHeight, windowCorner);

            int const shadowSize = 24 / scale;
            auto borderArea = Rectangle<int>(0, 0, borderWidth, borderHeight).expanded(shadowSize);
            if (presentationShadowImage.needsUpdate(borderArea.getWidth(), borderArea.getHeight())) {
                // The image is in canvas units: draw the shadow in screen units, so it keeps its size at any zoom
                presentationShadowImage = NVGImage(nvg, borderArea.getWidth(), borderArea.getHeight(), [borderArea, shadowSize, scale](Graphics& g) {
                    g.addTransform(AffineTransform::scale(1.0f / scale));
                    auto const window = (borderArea.reduced(shadowSize).withPosition(shadowSize, shadowSize).toFloat() * scale).toNearestInt();
                    StackShadow::drawShadowForRect(g, window, Corners::windowCornerRadius, StackShadow::Window);
                },
                    NVGImage::AlphaImage);
            }
            auto const shadowImage = nanovg::nvgImageAlphaPattern(nvg, pos.getX() - shadowSize, pos.getY() - shadowSize, borderArea.getWidth(), borderArea.getHeight(), 0, presentationShadowImage.getImageId(), nvgColour(Colours::black));

            nanovg::nvgStrokeColor(nvg, nvgColour(colours.presentationBackgroundColour.contrasting(0.3f)));
            nanovg::nvgStrokeWidth(nvg, 0.5f / scale);
            nanovg::nvgFillPaint(nvg, shadowImage);
            nanovg::nvgFill(nvg);
            nanovg::nvgStroke(nvg);
        }
    } else {
        renderObjectsAndConnections(nvg, invalidRegion);
        if (pd->detectiveMode->isEnabled())
            pd->detectiveMode->render(this, nvg, invalidRegion);
    }

    for (auto* connection : connectionsBeingCreated) {
        NVGScopedState scopedState(nvg);
        connection->render(nvg);
    }

    if (graphArea) {
        NVGScopedState scopedState(nvg);
        nanovg::nvgTranslate(nvg, graphArea->getX(), graphArea->getY());
        graphArea->render(nvg);
    }

    objectGrid.render(nvg);

    if (viewport && lasso.isVisible() && !lasso.getBounds().isEmpty()) {
        auto lassoBounds = lasso.getBounds();
        lassoBounds = lassoBounds.withSize(jmax(lasso.getWidth(), 2), jmax(lasso.getHeight(), 2));
        nanovg::nvgDrawRoundedRect(nvg, lassoBounds.getX(), lassoBounds.getY(), lassoBounds.getWidth(), lassoBounds.getHeight(), nvgColour(colours.objectSelectedOutlineColour.withAlpha(0.075f)), nvgColour(colours.canvasBackgroundColour.interpolatedWith(colours.objectSelectedOutlineColour, 0.65f)), 0.0f);
    }

    if (suggestor)
        suggestor->renderAutocompletion(nvg);

    // Draw the search panel's selected object over all other objects
    // Because objects can be underneath others
    if (canvasSearchHighlight)
        canvasSearchHighlight->render(nvg);

    if (canvasBorderResizer && (canvasBorderResizer->isVisible() || shouldShowIndex()))
        canvasBorderResizer->render(nvg);

    if (objectsDistributeResizer)
        objectsDistributeResizer->render(nvg);

    nanovg::nvgRestore(nvg);

    // Draw scrollbars
    if (viewport) {
        viewport->render(nvg, viewport->getLocalArea(this, invalidRegion));
    }
}

void Canvas::renderAllObjects(NVGcontext* nvg, Rectangle<int> const area)
{
    for (auto* obj : objects) {
        {
            auto b = obj->getBounds();
            if (b.intersects(area) && obj->isVisible()) {
                NVGScopedState scopedState(nvg);
                nanovg::nvgTranslate(nvg, b.getX(), b.getY());
                obj->render(nvg);
            }
        }

        // Draw label in canvas coordinates
        obj->renderLabel(nvg);
    }
}

void Canvas::renderObjectsAndConnections(NVGcontext* nvg, Rectangle<int> const area)
{
    if (!connectionsBehind || !connectionLayer.isVisible())
        renderAllObjects(nvg, area);
    if (!connectionLayer.isVisible())
        return;

    auto const showOrder = shouldShowIndex();
    SmallArray<Iolet*> orderOutlets;
    SmallArray<Connection*> connectionsToDrawSelected;
    Connection* hovered = nullptr;

    for (auto* connection : connections) {
        NVGScopedState scopedState(nvg);
        auto const drawOrder = showOrder || connection->isOutletHovered();
        if (connection->isVisible() && connection->intersectsRectangle(drawOrder ? area.expanded(8) : area)) {
            if (connection->isMouseHovering())
                hovered = connection;
            else if (!connection->isSelected())
                connection->render(nvg);
            else
                connectionsToDrawSelected.add(connection);
            if (drawOrder && connection->outlet)
                orderOutlets.add_unique(connection->outlet.get());
        }
    }
    if (connectionsBehind)
        renderAllObjects(nvg, area);

    // Draw all selected connections in front
    if (connectionsToDrawSelected.not_empty()) {
        for (auto* connection : connectionsToDrawSelected) {
            NVGScopedState scopedState(nvg);
            connection->render(nvg);
        }
    }

    if (hovered) {
        NVGScopedState scopedState(nvg);
        hovered->render(nvg);
    }

    for (auto const* outlet : orderOutlets) {
        if (outlet->isSignal() || outlet->isGemState())
            continue;
        auto const cables = outlet->getConnections();
        if (cables.size() < 2)
            continue;

        // Include all branches so a partial repaint doesn't change the order or label positions.
        SmallArray<Point<float>> positions;
        for (auto const* connection : cables) {
            NVGScopedState scopedState(nvg);
            connection->renderConnectionOrder(nvg, positions);
        }
    }
}

void Canvas::settingsChanged(String const& name, var const& value)
{
    switch (hash(name)) {
    case hash("debug_enabled"):
    case hash("debug_connections"):
    case hash("connection_activity"):
        if (!plugdata_debugging_enabled())
            inspectedConnection = nullptr;
        for (auto* connection : connections)
            connection->updateDebugSettings();
        repaint();
        break;
    case hash("grid_size"):
        repaint();
        break;
    case hash("connections_behind"):
        orderConnections();
        break;
    default:
        break;
    }
}

bool Canvas::shouldShowObjectActivity() const
{
    return pd->showObjectActivity && !presentationMode.getValue() && !isGraph;
}

bool Canvas::shouldShowIndex() const
{
    return altDown && shiftDown && !isGraph && !presentationMode.getValue();
}

bool Canvas::shouldShowConnectionActivity() const
{
    return pd->showConnectionActivity;
}

void Canvas::repaintIndices()
{
    if (isGraph)
        return;

    // Indices are part of each object's cached drawing commands.
    for (auto* object : objects)
        object->repaint();
    repaint();
}

void Canvas::updateDragBorder(SmallArray<Object*> const& draggedObjects)
{
    auto const frame = Rectangle<int>(getValue<int>(patchWidth), getValue<int>(patchHeight));
    auto const crossing = std::any_of(draggedObjects.begin(), draggedObjects.end(), [frame](auto const* object) {
        auto const bounds = object->getObjectBounds();
        return frame.intersects(bounds) && !frame.contains(bounds);
    });
    if (draggingAcrossBorder != crossing) {
        draggingAcrossBorder = crossing;
        repaint();
    }
}

void Canvas::jumpToOrigin()
{
    if (viewport)
        viewport->setViewPositionAnimated((canvasOrigin.toFloat() + Point<float>(1, 1)) * getValue<float>(zoomScale));
}

void Canvas::restoreViewportState()
{
    if (viewport) {
        zoomScale.setValue(patch.lastViewportScale);
        viewport->resetLogicalScale();
        viewport->setViewPosition((patch.lastViewportPosition + canvasOrigin.toFloat()) * patch.lastViewportScale);
    }
}

void Canvas::saveViewportState()
{
    if (viewport) {
        patch.lastViewportScale = getValue<float>(zoomScale);
        patch.lastViewportPosition = ((viewport->getViewPosition() / patch.lastViewportScale) - canvasOrigin.toFloat());
    }
}

void Canvas::zoomToFitAll()
{
    if (objects.empty() || !viewport)
        return;

    auto regionOfInterest = Rectangle<float>(canvasOrigin.x, canvasOrigin.y, 20, 20);
    if (!presentationMode.getValue()) {
        for (auto const* object : objects) {
            regionOfInterest = regionOfInterest.getUnion(object->getBounds().toFloat());
        }
    }
    regionOfInterest = regionOfInterest.expanded(24); // Nice margin

    auto const viewportW = static_cast<float>(viewport->getWidth());
    auto const viewportH = static_cast<float>(viewport->getHeight());

    auto const scaleX = viewportW / regionOfInterest.getWidth();
    auto const scaleY = viewportH / regionOfInterest.getHeight();

    auto targetScale = std::clamp(jmin(scaleX, scaleY), 0.25f, 3.0f);

    // zoomScale = targetScale;

    auto const roiCentreScaled = regionOfInterest.getCentre() * targetScale;
    auto const screenCentre = Point<float>(viewportW * 0.5f, viewportH * 0.5f);

    auto const targetViewPos = roiCentreScaled - screenCentre;
    viewport->setViewPositionAnimated(targetViewPos, targetScale);
}

void Canvas::zoomToFitPatchBounds()
{
    if (!viewport || viewport->getBounds().isEmpty())
        return;

    auto const patchSize = Point<float>(getValue<float>(patchWidth), getValue<float>(patchHeight));
    auto const viewSize = viewport->getLocalBounds().getBottomRight().toFloat();

    patch.lastViewportScale = std::clamp(jmin(viewSize.x / patchSize.x, viewSize.y / patchSize.y), 0.25f, 3.0f);
    patch.lastViewportPosition = (patchSize - viewSize / patch.lastViewportScale) * 0.5f;
    restoreViewportState();
}

void Canvas::tabChanged()
{
    synchronise();
    updateDrawables();

    for (auto const* obj : objects) {
        if (!obj->gui)
            continue;

        obj->gui->tabChanged();
    }

    editor->statusbar->updateZoomLevel();
    editor->repaint(); // Make sure everything it up to date
}

pd::Patch::Ptr Canvas::getPatchToSave() const
{
    // Subpatches get saved as part of the patch that contains them, which may be open in another window
    if (patch.isSubpatch()) {
        auto const* root = patch.getRoot();
        for (auto const& openedPatch : pd->patches) {
            if (openedPatch->getRawPointer() == root)
                return openedPatch;
        }
        // The abstraction around it isn't open, like when the subpatch was opened from search
        if (auto p = patch.getPointer()) {
            if (auto* abstraction = canvas_getrootfor(p.get()); canvas_isabstraction(abstraction)) {
                pd::Patch::Ptr abstractionPatch = new pd::Patch(pd::WeakReference(abstraction, pd), pd, false);
                abstractionPatch->setCurrentFile(URL(abstractionPatch->getPatchFile()));
                return abstractionPatch;
            }
        }
    }

    return refCountedPatch;
}

void Canvas::save(std::function<void()> const& nestedCallback)
{
    auto const patchToSave = getPatchToSave();
    if (patchToSave->getCurrentFile().existsAsFile()) {
        patchToSave->savePatch();
        SettingsFile::getInstance()->addToRecentlyOpened(patchToSave->getCurrentURL());
        pd->titleChanged();
        nestedCallback();
    } else {
        saveAs(nestedCallback);
    }
}

void Canvas::saveAs(std::function<void()> const& nestedCallback)
{
    // The dialog stays attached to this canvas, even when saving a parent patch:
    // on iOS, the file picker is shown inside it, and the parent patch's tab might not be visible
    auto const patchToSave = getPatchToSave();
    Dialogs::showSaveDialog([this, patchToSave, nestedCallback](URL const& resultURL) mutable {
        auto result = resultURL.getLocalFile();
        if (result.getFullPathName().isNotEmpty()) {
            if (result.exists())
                result.deleteFile();

            patchToSave->savePatch(resultURL);
            SettingsFile::getInstance()->addToRecentlyOpened(patchToSave->getCurrentURL());
            pd->titleChanged();
        }

        nestedCallback();
    },
        "*.pd", "Patch", this, false, patchToSave->getPatchFile().getFileNameWithoutExtension());
}

void Canvas::handleAsyncUpdate()
{
    performSynchronise();
}

void Canvas::synchronise()
{
    triggerAsyncUpdate();
}

void Canvas::synchroniseAllCanvases()
{
    for (auto* editorWindow : pd->getEditors()) {
        for (auto* canvas : editorWindow->getTabComponent().getVisibleCanvases()) {
            canvas->synchronise();
        }
    }
}

void Canvas::synchroniseSplitCanvas()
{
    for (auto* e : pd->getEditors()) {
        for (auto* canvas : e->getTabComponent().getVisibleCanvases()) {
            canvas->synchronise();
        }
    }
}

float Canvas::getPatchFontScale() const
{
    return pdFontSizes[getValue<int>(patchFontSize) - 1] / 12.0f;
}

void Canvas::updatePatchFontSize()
{
    int fontSize = 12;
    if (auto glist = patch.getPointer())
        fontSize = sys_nearestfontsize(glist_getfont(glist.get()));

    if (int const index = pdFontSizes.index_of(fontSize) + 1; index != getValue<int>(patchFontSize)) {
        setValueExcludingListener(patchFontSize, index, this);
        updateDrawables();
    }
}

// Synchronise state with pure-data
// Used for loading and for complicated actions like undo/redo
void Canvas::performSynchronise()
{
    // Write pending connection paths first, or popPathState() below reverts them to Pd's old path
    if (pathUpdater && pathUpdater->isTimerRunning())
        pathUpdater->timerCallback();

    static bool alreadyFlushed = false;
    bool const needsFlush = !alreadyFlushed;
    ScopedValueSetter<bool> flushGuard(alreadyFlushed, true);
    // Dequeue every message Pd sent before this point
    if (needsFlush && !isGraph)
        pd->flushMessageQueue();

    // Remove deleted connections
    for (int n = connections.size() - 1; n >= 0; n--) {
        if (!connections[n]->getPointer()) {
            connections.remove_at(n);
        }
    }

    // Remove deleted objects
    for (int n = objects.size() - 1; n >= 0; n--) {
        // If the object is showing it's initial editor, meaning no object was assigned yet, allow it to exist without pointing to an object
        if (auto* object = objects[n]; !object->getPointer() && !object->isInitialEditorShown()) {
            setSelected(object, false, false);
            objects.remove_at(n);
        }
    }

    // Check for connections that need to be remade because of invalid iolets
    for (int n = connections.size() - 1; n >= 0; n--) {
        if (!connections[n]->inlet || !connections[n]->outlet) {
            connections.remove_at(n);
        }
    }

    // Undo and font changes in a parent patch don't send this canvas a message
    updatePatchFontSize();
    updateGraphRange();

    auto pdObjects = patch.getObjects();
    objects.reserve(pdObjects.size());

    // Matched objects are moved to the front in Pd order, so the search usually hits on the first element
    size_t numSorted = 0;
    for (auto const& object : pdObjects) {
        if (!object.isValid())
            continue;

        auto it = std::find_if(objects.begin() + numSorted, objects.end(), [ptr = object.getRawUnchecked<void>()](Object const* b) { return b->getPointer() == ptr; });
        if (it == objects.end()) {
            auto* newObject = objects.add(object, this);

            // Check if the object was deleted in the meantime (we're not holding the lock!)
            if (!newObject->gui) {
                objects.remove_one(newObject);
                continue;
            }
            std::rotate(objects.begin() + numSorted++, objects.end() - 1, objects.end());

            newObject->toFront(false);

            if (newObject->gui->getLabel())
                newObject->gui->getLabel()->toFront(false);
        } else {
            auto* object = *it;
            std::rotate(objects.begin() + numSorted++, it, it + 1);

            // Check if number of inlets/outlets is correct
            object->updateIolets();
            object->updateBounds();

            object->toFront(false);
            if (object->gui && object->gui->getLabel())
                object->gui->getLabel()->toFront(false);

            if (object->gui)
                object->gui->updateProperties();
        }
    }

    // Objects without a Pd counterpart (e.g. an unfinished new object) go in front
    std::rotate(objects.begin(), objects.begin() + numSorted, objects.end());

    auto pdConnections = isGraph ? pd::Connections() : patch.getConnections();
    connections.reserve(pdConnections.size());

    UnorderedMap<t_gobj*, Object*> objectsByPtr;
    for (auto* obj : objects)
        if (auto* ptr = obj->getPointer())
            objectsByPtr[ptr] = obj;

    UnorderedMap<t_outconnect*, Connection*> connectionsByPtr;
    for (auto* c : connections)
        if (auto* ptr = c->getPointer())
            connectionsByPtr.emplace(ptr, c);

    auto findObject = [&objectsByPtr](t_object* ptr) -> Object* {
        auto const it = ptr ? objectsByPtr.find(&ptr->te_g) : objectsByPtr.end();
        return it != objectsByPtr.end() ? it->second : nullptr;
    };

    for (auto& connection : pdConnections) {
        auto& [ptr, inno, inobj, outno, outobj] = connection;

        // Skip connections that Pd deleted since we collected them (we're not holding the lock!)
        if (!ptr.isValid())
            continue;

        Iolet *inlet = nullptr, *outlet = nullptr;

        // Find the iolets this connection is connected to, checking that they exist (should never fail)
        if (auto* obj = findObject(outobj); obj && isPositiveAndBelow(obj->numInputs + outno, obj->iolets.size()))
            outlet = obj->iolets[obj->numInputs + outno];
        if (auto* obj = findObject(inobj); obj && isPositiveAndBelow(inno, obj->iolets.size()))
            inlet = obj->iolets[inno];

        if (!inlet || !outlet)
            continue;

        auto const it = connectionsByPtr.find(ptr.getRawUnchecked<t_outconnect>());
        if (it == connectionsByPtr.end()) {
            auto* newConnection = connections.add(this, inlet, outlet, ptr);

            // Check if the connection was deleted in the meantime
            if (!newConnection->getPointer())
                connections.remove_one(newConnection);
        } else {
            // This is necessary to make resorting a subpatchers iolets work
            // And it can't hurt to check if the connection is valid anyway
            if (auto& c = *it->second; c.inlet != inlet || c.outlet != outlet) {
                int const idx = connections.index_of(&c);
                connections.remove_one(&c);
                connections.insert(idx, this, inlet, outlet, ptr);
                if (!connections[idx]->getPointer())
                    connections.remove_at(idx);
            } else {
                c.popPathState();
            }
        }
    }

    if (!isGraph) {
        viewport->updateCanvasTransform();
    }

    if (graphArea)
        graphArea->updateBounds();

    editor->updateCommandStatus();
    repaint();

    needsSearchUpdate = true;

    pd->updateObjectImplementations();
    cancelPendingUpdate(); // if an update got retriggered, cancel it
}

void Canvas::updateDrawables()
{
    for (auto const* object : objects) {
        if (object->gui) {
            object->gui->updateDrawables();
        }
    }
}

void Canvas::shiftKeyChanged(bool const isHeld)
{
    shiftDown = isHeld;

    if (altDown)
        repaintIndices();

    if (!isHeld)
        return;

    if (connectionsBeingCreated.size() == 1) {
        for (auto const& object : objects) {
            for (auto const& iolet : object->iolets) {
                if (iolet->isTargeted() && iolet != connectionsBeingCreated[0]->getIolet()) {
                    shiftConnect(iolet);
                    return;
                }
            }
        }
    }
}

// Lets Pd connect the selection like a shift-connect in vanilla, returns false if Pd can't
bool Canvas::shiftConnect(Iolet* target)
{
    Iolet* connectingOutlet = connectionsBeingCreated[0]->getIolet();
    bool const inverted = connectingOutlet->isInlet();
    if (inverted)
        std::swap(connectingOutlet, target);

    auto x = patch.getPointer();
    if (!x)
        return false;

    SmallArray<t_gobj*> selectedObjects;
    for (auto const* object : getSelectionOfType<Object>()) {
        if (auto* ptr = object->getPointer()) {
            selectedObjects.add(ptr);
        }
    }

    // If we autopatch from inlet to outlet with multiple selection, pure-data can't handle it
    if (inverted && selectedObjects.size() > 1)
        return false;

    t_outconnect const* connection = nullptr;
    if (auto selectedConnections = getSelectionOfType<Connection>(); selectedConnections.size() == 1) {
        connection = selectedConnections[0]->getPointer();
    }

    pd::Interface::shiftAutopatch(x.get(), target->getObject()->getPointer(), target->getIndex(), connectingOutlet->getObject()->getPointer(), connectingOutlet->getIndex(), selectedObjects, connection);
    synchronise();
    return true;
}

void Canvas::commandKeyChanged(bool const isHeld)
{
    commandLocked = isHeld;
}

void Canvas::middleMouseChanged(bool isHeld)
{
    checkPanDragMode();
}

void Canvas::altKeyChanged(bool const isHeld)
{
    altDown = isHeld;

    if (shiftDown)
        repaintIndices();
}

void Canvas::mouseMove(MouseEvent const& e)
{
    // Run-mode cables must stay click-through, so inspect them from the canvas.
    if (e.originalComponent != this || !plugdata_debugging_enabled() || isGraph || !connectionLayer.isVisible()
        || !(getValue<bool>(locked) || getValue<bool>(commandLocked)))
        return;

    Connection* hovered = nullptr;
    for (auto* cable : connections) {
        if (cable->isVisible() && cable->getBounds().contains(e.getPosition()) && cable->containsPoint(e.position)) {
            hovered = cable;
            break;
        }
    }
    if (inspectedConnection != hovered) {
        clearInspectedConnection();
        inspectedConnection = hovered;
        if (hovered)
            editor->connectionMessageDisplay->setConnection(hovered, e.getScreenPosition().translated(20, 15));
    }
}

void Canvas::mouseExit(MouseEvent const&)
{
    clearInspectedConnection();
}

void Canvas::clearInspectedConnection()
{
    if (inspectedConnection) {
        inspectedConnection = nullptr;
        editor->connectionMessageDisplay->setConnection(nullptr);
    }
}

void Canvas::mouseDown(MouseEvent const& e)
{
    if (isGraph)
        return;

    PopupMenu::dismissAllActiveMenus();

    if (checkPanDragMode())
        return;

    if (objectsDistributeResizer) {
        objectsDistributeResizer.reset();
    }

    auto* source = e.originalComponent;

    // Left-click
    if (!e.mods.isRightButtonDown()) {
        if (source == this) {
            dragState.duplicateOffset = { 0, 0 };
            dragState.lastDuplicateOffset = { 0, 0 };
            dragState.wasDuplicated = false;
            cancelConnectionCreation();

            if (SettingsFile::getInstance()->getProperty<bool>("cmd_click_switches_mode")) {
                if (e.mods.isCommandDown()) {
                    // Lock if cmd + click on canvas
                    deselectAll();

                    presentationMode.setValue(false);

                    // when command + click on canvas, swap between locked / edit mode
                    locked.setValue(!locked.getValue());
                    locked.getValueSource().sendChangeMessage(true);
                }
            }

            if (!e.mods.isShiftDown()) {
                deselectAll();
            }

            if (!(e.source.isTouch() && e.source.getIndex() != 0) && !getValue<bool>(locked)) {
                lasso.beginLasso(e.getEventRelativeTo(this), this);
                isDraggingLasso = true;
            }
        }

        // Update selected object in sidebar when we click a object
        if (source && source->findParentComponentOfClass<Object>()) {
            updateSidebarSelection();
        }

        editor->updateCommandStatus();
    }
    // Right click
    else {
        Dialogs::showCanvasRightClickMenu(this, source, e.getScreenPosition());
    }
}

bool Canvas::hitTest(int const x, int const y)
{
    // allow panning to happen anywhere, even when in presentation mode
    if (panningModifierDown() || (viewport && viewport->isPerformingGesture()))
        return true;

    // disregard mouse drag if outside of patch
    if (::getValue<bool>(presentationMode)) {
        if (isPointOutsidePluginArea(Point<int>(x, y)))
            return false;
    }
    return true;
}

void Canvas::mouseDrag(MouseEvent const& e)
{
    if (canvasRateReducer.tooFast())
        return;

    if (panningModifierDown() || (viewport && viewport->isPerformingGesture())) {
        if (isDraggingLasso) {
            lasso.endLasso();
            isDraggingLasso = false;
        }
        return;
    }

    if (connectingWithDrag) {
        for (auto* obj : objects) {
            for (auto const& iolet : obj->iolets) {
                iolet->mouseDrag(e.getEventRelativeTo(iolet));
            }
        }
    }

    // Ignore on graphs or when locked
    if ((isGraph || locked == var(true) || commandLocked == var(true)) && !ObjectBase::isBeingEdited()) {
        bool hasToggled = false;

        // Behaviour for dragging over toggles, bang and radiogroup to toggle them
        for (auto const* object : objects) {
            if (!object->getBounds().contains(e.getEventRelativeTo(this).getPosition()) || !object->gui)
                continue;

            if (auto* obj = object->gui.get()) {
                obj->toggleObject(e.getEventRelativeTo(obj).getPosition());
                hasToggled = true;
                break;
            }
        }

        if (!hasToggled) {
            for (auto const* object : objects) {
                if (auto* obj = object->gui.get()) {
                    obj->untoggleObject();
                }
            }
        }

        return;
    }

    auto const viewportEvent = e.getEventRelativeTo(viewport.get());
    if (viewport && !ObjectBase::isBeingEdited() && autoscroll(viewportEvent)) {
        beginDragAutoRepeat(25);
    }

    // Drag lasso
    if (!(e.source.isTouch() && e.source.getIndex() != 0)) {
        lasso.dragLasso(e);
        lasso.setBounds(lasso.getBounds().withWidth(jmax(2, lasso.getWidth())).withHeight(jmax(2, lasso.getHeight())));
    }
}

bool Canvas::autoscroll(MouseEvent const& e)
{
    if (!viewport)
        return false;

    auto x = viewport->getViewPositionX();
    auto y = viewport->getViewPositionY();
    auto const oldY = y;
    auto const oldX = x;

    auto const pos = e.getPosition();

    if (pos.x > viewport->getWidth()) {
        x += std::clamp((pos.x - viewport->getWidth()) / 6, 1, 14);
    } else if (pos.x < 0) {
        x -= std::clamp(-pos.x / 6, 1, 14);
    }
    if (pos.y > viewport->getHeight()) {
        y += std::clamp((pos.y - viewport->getHeight()) / 6, 1, 14);
    } else if (pos.y < 0) {
        y -= std::clamp(-pos.y / 6, 1, 14);
    }

    if (x != oldX || y != oldY) {
        viewport->setViewPosition(Point<float>(x, y));
        return true;
    }

    return false;
}

void Canvas::mouseUp(MouseEvent const& e)
{
    setPanDragMode(false);
    setMouseCursor(MouseCursor::NormalCursor);

    connectionCancelled = false;

    // Double-click canvas to create new object
    if (e.mods.isLeftButtonDown() && e.getNumberOfClicks() == 2 && e.originalComponent == this && !isGraph && !getValue<bool>(locked)) {
        auto* newObject = objects.add(this, "", e.getPosition());
        deselectAll();
        setSelected(newObject, true); // Select newly created object
    }

    // Make sure the drag-over toggle action is ended
    if (!isDraggingLasso) {
        for (auto const* object : objects) {
            if (auto* obj = object->gui.get()) {
                obj->untoggleObject();
            }
        }
    }

    updateSidebarSelection();

    editor->updateCommandStatus();

    lasso.endLasso();
    isDraggingLasso = false;
    for (auto* object : objects)
        object->originalBounds = Rectangle<int>(0, 0, 0, 0);

    if (connectingWithDrag) {
        for (auto* obj : objects) {
            for (auto const& iolet : obj->iolets) {
                auto relativeEvent = e.getEventRelativeTo(this);
                if (iolet->getCanvasBounds().expanded(20).contains(relativeEvent.getPosition())) {
                    iolet->mouseUp(relativeEvent);
                }
            }
        }
    }
}

void Canvas::updateSidebarSelection()
{
    // Post to message queue so that sidebar parameters are updated AFTER objects resize is run
    // Otherwise position XY is not populated

    MessageManager::callAsync([_this = SafePointer(this), this] {
        if (!_this)
            return;

        auto lassoSelection = getSelectionOfType<Object>();
        SmallArray<ObjectParameters, 6> allParameters;
        auto toShow = SmallArray<Component*>();

        bool showOnSelect = false;

        for (auto* object : lassoSelection) {
            if (!object->gui)
                continue;
            auto parameters = object->gui ? object->gui->getParameters() : ObjectParameters(nullptr);
            showOnSelect = object->gui && object->gui->showParametersWhenSelected();
            allParameters.add(parameters);
            toShow.add(object);
        }

        if (auto* s = editor->getSidebarForPanel(Sidebar::InspectorPanel))
            s->showParameters(toShow, allParameters, showOnSelect);

        if (auto* s = editor->getSidebarForPanel(Sidebar::ObjectReferencePanel))
            s->updateReference(lassoSelection.size() == 1 ? lassoSelection[0]->getType().toString() : String());
    });
}

bool Canvas::keyPressed(KeyPress const& key)
{
    if (editor->getCurrentCanvas() != this || isGraph)
        return false;

    pd->keyHandler.sendKeyPress(key); // Send keypress for listers to #key, #keyup and #keyname

    int const keycode = key.getKeyCode();

    auto moveSelection = [this](Point<int> move, bool autorepeat) {
        auto objects = getSelectionOfType<Object>();
        if (objects.empty())
            return false;

        auto const step = std::abs(move.x + move.y);
        auto const direction = move / step;

        Object* leadingObject = nullptr;
        Rectangle<int> selectionBounds;
        SmallArray<t_gobj*> pdObjects;
        for (auto* object : objects) {
            selectionBounds = selectionBounds.getUnion(object->getBounds());
            if (auto* ptr = object->getPointer()) {
                pdObjects.add(ptr);
                if (!leadingObject || object->getPosition().getDotProduct(direction) > leadingObject->getPosition().getDotProduct(direction))
                    leadingObject = object;
            }
        }

        // After stopping at an alignment, the next move returns to the original step grid
        auto const gridSize = objectGrid.gridSize;
        if (selectionBounds != arrowMoveBounds || step < gridSize)
            arrowMoveOffset = { };
        auto const offset = roundToInt(arrowMoveOffset.getDotProduct(direction));
        move -= direction * (((offset % gridSize) + gridSize) % gridSize);

        if (!autorepeat && leadingObject)
            move = objectGrid.performKeyMove(leadingObject, move);

        arrowMoveOffset += move;
        patch.moveObjects(pdObjects, move.x, move.y);

        if (dragState.wasDuplicated)
            dragState.duplicateOffset = (dragState.duplicateOffset == dragState.lastDuplicateOffset ? Point<int>() : dragState.duplicateOffset) + move;

        // Update object bounds and store the total bounds of the selection
        auto totalBounds = Rectangle<int>();
        for (auto* object : objects) {
            object->updateBounds();
            totalBounds = totalBounds.getUnion(object->getBounds());
        }
        arrowMoveBounds = totalBounds;

        auto const scale = ::getValue<float>(zoomScale);
        constexpr auto viewportPadding = 10;

        auto viewX = viewport->getViewPositionX() / scale;
        auto viewY = viewport->getViewPositionY() / scale;
        auto const viewWidth = (viewport->getWidth() - viewportPadding) / scale;
        auto const viewHeight = (viewport->getHeight() - viewportPadding) / scale;
        if (move.x < 0 && totalBounds.getX() < viewX) {
            viewX = totalBounds.getX();
        } else if (totalBounds.getRight() > viewX + viewWidth) {
            viewX = totalBounds.getRight() - viewWidth;
        }
        if (move.y < 0 && totalBounds.getY() < viewY) {
            viewY = totalBounds.getY();
        } else if (totalBounds.getBottom() > viewY + viewHeight) {
            viewY = totalBounds.getBottom() - viewHeight;
        }
        viewport->setViewPosition(Point<float>(viewX * scale, viewY * scale));
        return true;
    };

    // Cancel connections being created by ESC key
    if (keycode == KeyPress::escapeKey && !connectionsBeingCreated.empty()) {
        cancelConnectionCreation();
        return true;
    }

    // Move objects with arrow keys
    int moveDistance = objectGrid.gridSize;
    if (key.getModifiers().isShiftDown()) {
        moveDistance = 1;
    } else if (key.getModifiers().isCommandDown()) {
        moveDistance *= 4;
    }

    if (keycode == KeyPress::leftKey) {
        moveSelection({ -moveDistance, 0 }, key.isAutoRepeat());
        return false;
    }
    if (keycode == KeyPress::rightKey) {
        moveSelection({ moveDistance, 0 }, key.isAutoRepeat());
        return false;
    }
    if (keycode == KeyPress::upKey) {
        moveSelection({ 0, -moveDistance }, key.isAutoRepeat());
        return false;
    }
    if (keycode == KeyPress::downKey) {
        moveSelection({ 0, moveDistance }, key.isAutoRepeat());
        return false;
    }
    if (keycode == KeyPress::tabKey) {
        cycleSelection();
        return false;
    }

    return false;
}

void Canvas::deselectAll(bool const broadcastChange)
{
    if (!broadcastChange)
        selectedComponents.removeChangeListener(this);

    selectedComponents.deselectAll();
    if (!isGraph) {
        if (auto* s = editor->getSidebarForPanel(Sidebar::InspectorPanel))
            s->hideParameters();
    }

    if (!broadcastChange) {
        MessageManager::callAsync([_this = SafePointer(this)] {
            if (_this)
                _this->selectedComponents.addChangeListener(_this);
        });
    }
}

void Canvas::hideAllActiveEditors()
{
    for (auto* object : objects) {
        object->hideEditor();
    }
}

void Canvas::copySelection()
{
    // Tell pd to select all objects that are currently selected
    SmallArray<t_gobj*> objects;
    for (auto const* object : getSelectionOfType<Object>()) {
        if (auto* ptr = object->getPointer()) {
            objects.add(ptr);
        }
    }

    // Tell pd to copy
    patch.copy(objects);
    patch.deselectAll();
}

void Canvas::focusGained(FocusChangeType cause)
{
    pd->openedEditors.move(pd->openedEditors.indexOf(editor), 0);

    pd->enqueueFunctionAsync([pd = this->pd, patchPtr = patch.getUncheckedPointer(), hasFocus = static_cast<float>(hasKeyboardFocus(true))] {
        auto* activeGui = pd->generateSymbol("#active_gui")->s_thing;
        auto* hammarGui = pd->generateSymbol("#hammergui")->s_thing;
        if (activeGui || hammarGui) {
            // canvas.active listener
            char buf[MAXPDSTRING];
            snprintf(buf, MAXPDSTRING - 1, ".x%lx.c", reinterpret_cast<unsigned long>(patchPtr));
            pd->sendTypedMessage(activeGui, "_focus", { pd->generateSymbol(buf), hasFocus });
            pd->sendTypedMessage(hammarGui, "_focus", { pd->generateSymbol(buf), hasFocus });
        }
    });
}

void Canvas::focusLost(FocusChangeType cause)
{
    pd->enqueueFunctionAsync([pd = this->pd, patchPtr = patch.getUncheckedPointer(), hasFocus = static_cast<float>(hasKeyboardFocus(true))] {
        auto* activeGui = pd->generateSymbol("#active_gui")->s_thing;
        auto* hammarGui = pd->generateSymbol("#hammergui")->s_thing;
        if (activeGui || hammarGui) {
            // canvas.active listener
            char buf[MAXPDSTRING];
            snprintf(buf, MAXPDSTRING - 1, ".x%lx.c", reinterpret_cast<unsigned long>(patchPtr));
            pd->sendTypedMessage(activeGui, "_focus", { pd->generateSymbol(buf), hasFocus });
            pd->sendTypedMessage(hammarGui, "_focus", { pd->generateSymbol(buf), hasFocus });
        }
    });
}

void Canvas::dragAndDropPaste(String const& patchString, Point<int> const mousePos, int const patchWidth, int const patchHeight)
{
    locked = false;
    presentationMode = false;

    // force the valueChanged to run, and wait for them to return
    locked.getValueSource().sendChangeMessage(true);
    presentationMode.getValueSource().sendChangeMessage(true);

    MessageManager::callAsync([_this = SafePointer(this)] {
        if (_this)
            _this->grabKeyboardFocus();
    });

    auto args = StringArray::fromTokens(patchString, false);
    auto undoText = args.size() > 4 ? String("Add " + args[4]) : String("Add object");
    patch.startUndoSequence(undoText);

    auto const patchSize = Point<int>(patchWidth, patchHeight);
    String const translatedObjects = pd::Patch::translatePatchAsString(patchString, mousePos - patchSize / 2.0f);

    if (auto patchPtr = patch.getPointer()) {
        pd::Interface::paste(patchPtr.get(), translatedObjects.toRawUTF8());
    }

    deselectAll();

    // Load state from pd
    synchronise();
    handleUpdateNowIfNeeded();

    SmallArray<t_gobj*> pastedObjects;
    if (auto patchPtr = patch.getPointer()) {
        for (auto* object : objects) {
            auto* objectPtr = object->getPointer();
            if (objectPtr && glist_isselected(patchPtr.get(), objectPtr)) {
                setSelected(object, true);
                pastedObjects.emplace_back(objectPtr);
            }
        }
    }

    patch.deselectAll();
    pastedObjects.clear();
    patch.endUndoSequence(undoText);

    updateSidebarSelection();
}

void Canvas::pasteSelection()
{
    patch.startUndoSequence("Paste object/s");

    // Paste at mousePos, adds padding if pasted the same place
    auto const mousePosition = getMouseXYRelative() - canvasOrigin;
    if (mousePosition == pastedPosition) {
        pastedPadding.addXY(10, 10);
    } else {
        pastedPadding.setXY(-10, -10);
    }
    pastedPosition = mousePosition;

    // Tell pd to paste with offset applied to the clipboard string
    patch.paste(Point<int>(pastedPosition.x + pastedPadding.x, pastedPosition.y + pastedPadding.y));

    deselectAll();

    // Load state from pd
    synchronise();
    handleUpdateNowIfNeeded();

    SmallArray<t_gobj*> pastedObjects;

    if (auto patchPtr = patch.getPointer()) {
        for (auto* object : objects) {
            auto* objectPtr = object->getPointer();
            if (objectPtr && glist_isselected(patchPtr.get(), objectPtr)) {
                setSelected(object, true);
                pastedObjects.emplace_back(objectPtr);
            }
        }
    }

    patch.deselectAll();
    pastedObjects.clear();
    patch.endUndoSequence("Paste object/s");

    updateSidebarSelection();
}

void Canvas::duplicateSelection()
{
    auto selection = getSelectionOfType<Object>();

    patch.startUndoSequence("Duplicate object/s");

    SmallArray<t_gobj*> objectsToDuplicate;
    for (auto const* object : selection) {
        if (auto* ptr = object->getPointer()) {
            objectsToDuplicate.add(ptr);
        }
    }

    // If absolute grid is enabled, snap duplication to grid
    if (dragState.duplicateOffset.isOrigin() && SettingsFile::getInstance()->getProperty<bool>("grid_enabled") && SettingsFile::getInstance()->getProperty<int>("grid_type") & 1) {
        dragState.duplicateOffset = { objectGrid.gridSize - 10, objectGrid.gridSize - 10 };
    }

    // If we previously duplicated and dragged before, and then drag again, the new offset should be relative
    // to the offset we already applied with the previous drag
    if (dragState.lastDuplicateOffset != dragState.duplicateOffset) {
        dragState.duplicateOffset += dragState.lastDuplicateOffset;
    }

    dragState.lastDuplicateOffset = dragState.duplicateOffset;

    t_outconnect* connection = nullptr;
    auto selectedConnections = getSelectionOfType<Connection>();
    SafePointer<Connection> connectionSelectedOriginally = nullptr;
    if (selectedConnections.size() == 1) {
        connectionSelectedOriginally = selectedConnections[0];
        connection = selectedConnections[0]->getPointer();
    }

    // Tell pd to duplicate
    patch.duplicate(objectsToDuplicate, connection);

    deselectAll();

    // Load state from pd immediately
    synchronise();
    handleUpdateNowIfNeeded();

    auto* patchPtr = patch.getRawPointer();
    if (!patchPtr)
        return;

    // Store the duplicated objects for later selection
    SmallArray<Object*> duplicated;
    for (auto* object : objects) {
        auto* objectPtr = object->getPointer();
        if (objectPtr && glist_isselected(patchPtr, objectPtr)) {
            duplicated.add(object);
        }
    }

    // Move duplicated objects if they overlap exisisting objects
    SmallArray<t_gobj*> moveObjects;
    for (auto const* dup : duplicated) {
        moveObjects.add(dup->getPointer());
    }

    patch.moveObjects(moveObjects, dragState.duplicateOffset.x, dragState.duplicateOffset.y);

    for (auto* object : objects) {
        object->updateBounds();
    }

    // Select the newly duplicated objects, and calculate new viewport position
    Rectangle<int> selectionBounds;
    for (auto* obj : duplicated) {
        setSelected(obj, true);
        selectionBounds = selectionBounds.getUnion(obj->getBounds());
    }

    selectionBounds = selectionBounds * getValue<float>(zoomScale);

    // Adjust the viewport position to ensure the duplicated objects are visible
    auto const viewportPos = viewport->getViewPosition();
    auto const viewWidth = viewport->getWidth();
    auto const viewHeight = viewport->getHeight();
    if (!selectionBounds.isEmpty()) {
        int deltaX = 0, deltaY = 0;

        if (selectionBounds.getRight() > viewportPos.getX() + viewWidth) {
            deltaX = selectionBounds.getRight() - (viewportPos.getX() + viewWidth);
        } else if (selectionBounds.getX() < viewportPos.getX()) {
            deltaX = selectionBounds.getX() - viewportPos.getX();
        }

        if (selectionBounds.getBottom() > viewportPos.getY() + viewHeight) {
            deltaY = selectionBounds.getBottom() - (viewportPos.getY() + viewHeight);
        } else if (selectionBounds.getY() < viewportPos.getY()) {
            deltaY = selectionBounds.getY() - viewportPos.getY();
        }

        // Set the new viewport position
        viewport->setViewPosition(viewportPos + Point<float>(deltaX, deltaY));
    }

    dragState.wasDuplicated = true;

    patch.endUndoSequence("Duplicate object/s");
    patch.deselectAll();

    if (connectionSelectedOriginally) {
        setSelected(connectionSelectedOriginally.getComponent(), true);
    }
}

void Canvas::removeSelection()
{
    patch.startUndoSequence("Remove object/s");
    // Make sure object isn't selected and stop updating gui
    if (auto* s = editor->getSidebarForPanel(Sidebar::InspectorPanel))
        s->hideParameters();

    // Find selected objects and make them selected in pd
    SmallArray<t_gobj*> objects;
    for (auto const* object : getSelectionOfType<Object>()) {
        if (auto* ptr = object->getPointer()) {
            objects.add(ptr);
        }
    }

    auto wasDeleted = [&objects](t_gobj* ptr) {
        return objects.contains(ptr);
    };

    // remove selection
    patch.removeObjects(objects);

    // Remove connection afterwards and make sure they aren't already deleted
    for (auto const* con : connections) {
        if (con->isSelected()) {
            auto* outPtr = con->outobj->getPointer();
            auto* inPtr = con->inobj->getPointer();
            auto* checkedOutPtr = pd::Interface::checkObject(outPtr);
            auto* checkedInPtr = pd::Interface::checkObject(inPtr);
            if (checkedOutPtr && checkedInPtr && !(wasDeleted(outPtr) || wasDeleted(inPtr))) {
                patch.removeConnection(checkedOutPtr, con->outIdx, checkedInPtr, con->inIdx, con->getPathState());
            }
        }
    }

    patch.finishRemove(); // Makes sure that the extra removed connections will be grouped in the same undo action

    deselectAll();

    // Load state from pd
    synchronise();
    handleUpdateNowIfNeeded();

    patch.endUndoSequence("Remove object/s");

    patch.deselectAll();

    synchroniseSplitCanvas();
}

void Canvas::removeSelectedConnections()
{
    patch.startUndoSequence("Remove connection/s");

    for (auto const* con : connections) {
        if (con->isSelected()) {
            auto* checkedOutPtr = pd::Interface::checkObject(con->outobj->getPointer());
            auto* checkedInPtr = pd::Interface::checkObject(con->inobj->getPointer());
            if (!checkedInPtr || !checkedOutPtr)
                continue;

            patch.removeConnection(checkedOutPtr, con->outIdx, checkedInPtr, con->inIdx, con->getPathState());
        }
    }

    patch.endUndoSequence("Remove connection/s");

    // Load state from pd
    synchronise();
    handleUpdateNowIfNeeded();

    synchroniseSplitCanvas();
}

void Canvas::cycleSelection()
{
    if (connectionsBeingCreated.size() == 1) {
        connectionsBeingCreated[0]->toNextIolet();
        return;
    }
    // Get the selected objects
    if (auto selectedObjects = getSelectionOfType<Object>(); selectedObjects.size() == 1) {
        // Find the index of the currently selected object
        auto const currentIdx = objects.index_of(selectedObjects[0]);
        setSelected(selectedObjects[0], false);

        // Calculate the next index (wrap around if at the end)
        auto const nextIdx = (currentIdx + 1) % objects.size();
        setSelected(objects[nextIdx], true);

        return;
    }

    // Get the selected connections if no objects are selected
    if (auto selectedConnections = getSelectionOfType<Connection>(); selectedConnections.size() == 1) {
        // Find the index of the currently selected connection
        auto const currentIdx = connections.index_of(selectedConnections[0]);
        setSelected(selectedConnections[0], false);

        // Calculate the next index (wrap around if at the end)
        auto const nextIdx = (currentIdx + 1) % connections.size();
        setSelected(connections[nextIdx], true);
    }
}

void Canvas::tidySelection()
{
    SmallArray<t_gobj*> selectedObjects;
    for (auto const* object : getSelectionOfType<Object>()) {
        if (auto* ptr = object->getPointer()) {
            selectedObjects.add(ptr);
        }
    }

    if (auto patchPtr = patch.getPointer()) {
        pd::Interface::tidy(patchPtr.get(), selectedObjects);
    }

    synchronise();
}

void Canvas::triggerizeSelection()
{
    SmallArray<t_gobj*> selectedObjects;
    for (auto const* object : getSelectionOfType<Object>()) {
        if (auto* ptr = object->getPointer()) {
            selectedObjects.add(ptr);
        }
    }

    t_outconnect const* connection = nullptr;
    auto selectedConnections = getSelectionOfType<Connection>();
    if (selectedConnections.size() == 1) {
        connection = selectedConnections[0]->getPointer();
    }

    t_gobj const* triggerizedObject = nullptr;
    if (auto patchPtr = patch.getPointer()) {
        triggerizedObject = pd::Interface::triggerize(patchPtr.get(), selectedObjects, connection);
    }

    synchronise();
    handleUpdateNowIfNeeded();

    if (triggerizedObject) {
        for (auto* object : objects) {
            if (object->getPointer() == triggerizedObject) {
                setSelected(object, true);
                object->showEditor();
                hideSuggestions();
            }
        }
    }
}

void Canvas::encapsulateSelection()
{
    auto selectedObjects = getSelectionOfType<Object>();

    if(auto* sidebar = editor->getSidebarForPanel(Sidebar::SidePanel::InspectorPanel))
        sidebar->clearInspector();

    // Sort by index in pd patch
    selectedObjects.sort([this](auto const* a, auto const* b) -> bool {
        return objects.index_of(a) < objects.index_of(b);
    });

    // Objects without a valid pointer can't be copied, so they can't be part of the subpatch
    auto encapsulatedObjects = SmallArray<Object*>();
    auto encapsulatedPointers = SmallArray<t_gobj*>();
    auto selectionBounds = Rectangle<int>();
    for (auto* object : selectedObjects) {
        if (auto* ptr = object->getPointer()) {
            encapsulatedObjects.add(object);
            encapsulatedPointers.add(ptr);
            selectionBounds = selectionBounds.getUnion(object->getObjectBounds());
        }
    }

    if (encapsulatedObjects.empty())
        return;

    struct IoletGroup {
        bool isInlet;
        bool isSignal;
        SmallArray<Iolet*> internalIolets; // iolets on the objects that move into the subpatch
        SmallArray<Iolet*> externalIolets; // iolets on the objects that stay behind
    };

    auto internalIolets = SmallArray<Iolet*>();
    auto externalIoletsFor = UnorderedMap<Iolet*, SmallArray<Iolet*>>();

    for (auto* connection : connections) {
        bool const inletInside = encapsulatedObjects.contains(connection->inobj.get());
        bool const outletInside = encapsulatedObjects.contains(connection->outobj.get());

        // Connections that are entirely inside or entirely outside the selection stay as they are
        if (inletInside == outletInside)
            continue;

        auto* internalIolet = inletInside ? connection->inlet.get() : connection->outlet.get();
        auto* externalIolet = inletInside ? connection->outlet.get() : connection->inlet.get();
        if (!internalIolet || !externalIolet)
            continue;

        internalIolets.add_unique(internalIolet);
        externalIoletsFor[internalIolet].add_unique(externalIolet);
    }

    // Inlets before outlets, then left to right. Pd numbers a subpatch's iolets by the horizontal
    // position of the [inlet]/[outlet] objects, so this is also the order we lay them out in below
    internalIolets.sort([](auto* a, auto* b) -> bool {
        if (a->isInlet() != b->isInlet())
            return a->isInlet();

        auto const apos = a->getCanvasBounds().getPosition();
        auto const bpos = b->getCanvasBounds().getPosition();

        if (apos.x == bpos.x) {
            return apos.y < bpos.y;
        }

        return apos.x < bpos.x;
    });

    auto ioletGroups = SmallArray<IoletGroup>();
    for (auto* iolet : internalIolets) {
        auto const& externalIolets = externalIoletsFor[iolet];

        IoletGroup* group = nullptr;
        for (auto& candidate : ioletGroups) {
            // A signal and a data iolet can never share an object, even if they connect to the same things
            if (candidate.isInlet != iolet->isInlet() || candidate.isSignal != iolet->isSignal())
                continue;
            if (candidate.externalIolets.size() != externalIolets.size())
                continue;

            if (std::all_of(externalIolets.begin(), externalIolets.end(), [&candidate](auto* target) { return candidate.externalIolets.contains(target); })) {
                group = &candidate;
                break;
            }
        }

        if (!group) {
            ioletGroups.add(IoletGroup { iolet->isInlet(), iolet->isSignal(), {}, externalIolets });
            group = &ioletGroups.back();
        }

        group->internalIolets.add(iolet);
    }

    constexpr int ioletObjectSpacing = 45;

    auto newIoletObjects = String();
    auto newInternalConnections = String();

    int numInlets = 0;
    int lastX[2] = {};
    bool hasPlaced[2] = {};

    for (int i = 0; i < static_cast<int>(ioletGroups.size()); i++) {
        auto const& group = ioletGroups[i];
        int const row = group.isInlet ? 0 : 1;

        // Put the object above (or below) the iolet it feeds, but never to the left of the previous one:
        // pd derives the iolet index from the horizontal position, and the connections below rely on it
        int x = group.internalIolets[0]->getCanvasBounds().getCentreX() - canvasOrigin.x;
        if (hasPlaced[row])
            x = jmax(x, lastX[row] + ioletObjectSpacing);
        lastX[row] = x;
        hasPlaced[row] = true;

        int const y = group.isInlet ? selectionBounds.getY() - ioletObjectSpacing : selectionBounds.getBottom() + ioletObjectSpacing;
        auto const type = String(group.isInlet ? "inlet" : "outlet") + String(group.isSignal ? "~" : "");
        newIoletObjects += "#X obj " + String(x) + " " + String(y) + " " + type + ";\n";

        int const ioletObjectIdx = static_cast<int>(encapsulatedObjects.size()) + i;
        for (auto* internalIolet : group.internalIolets) {
            int const objIdx = encapsulatedObjects.index_of(internalIolet->getObject());
            if (objIdx < 0)
                continue;

            if (group.isInlet) {
                newInternalConnections += "#X connect " + String(ioletObjectIdx) + " 0 " + String(objIdx) + " " + String(internalIolet->getIndex()) + ";\n";
            } else {
                newInternalConnections += "#X connect " + String(objIdx) + " " + String(internalIolet->getIndex()) + " " + String(ioletObjectIdx) + " 0;\n";
            }
        }

        numInlets += group.isInlet;
    }

    patch.deselectAll();

    auto const centre = selectionBounds.getCentre();
    auto copypasta = String("#N canvas 733 172 450 300 0 1;\n") + "$$_COPY_HERE_$$" + newIoletObjects + newInternalConnections + "#X restore " + String(centre.x) + " " + String(centre.y) + " pd;\n";

    // Apply the changed on Pd's thread
    if (auto patchPtr = patch.getPointer()) {
        int size;
        char const* text = pd::Interface::copy(patchPtr.get(), &size, encapsulatedPointers);
        auto copied = String::fromUTF8(text, size);

        // Wrap it in an undo sequence, to allow undoing everything in 1 step
        patch.startUndoSequence("Encapsulate");

        pd::Interface::removeObjects(patchPtr.get(), encapsulatedPointers);
        pd::Interface::finishRemove(patchPtr.get());

        auto replacement = copypasta.replace("$$_COPY_HERE_$$", copied);

        pd::Interface::paste(patchPtr.get(), replacement.toRawUTF8());

        auto patchObjects = patch.getObjects();
        t_object* newObject = nullptr;
        if (!patchObjects.empty() && patchObjects.back().isValid())
            newObject = pd::Interface::checkObject(patchObjects.back().getRaw<t_pd>());

        if (newObject) {
            for (int i = 0; i < static_cast<int>(ioletGroups.size()); i++) {
                auto const& group = ioletGroups[i];

                // Inlets and outlets are numbered separately, and all the inlet groups come first
                int const subpatchIoletIdx = group.isInlet ? i : i - numInlets;

                for (auto* externalIolet : group.externalIolets) {
                    auto* externalObject = reinterpret_cast<t_object*>(externalIolet->getObject()->getPointer());
                    if (!externalObject)
                        continue;

                    if (group.isInlet) {
                        pd::Interface::createConnection(patchPtr.get(), externalObject, externalIolet->getIndex(), newObject, subpatchIoletIdx);
                    } else {
                        pd::Interface::createConnection(patchPtr.get(), newObject, subpatchIoletIdx, externalObject, externalIolet->getIndex());
                    }
                }
            }
        }

        patch.endUndoSequence("Encapsulate");
    }

    synchronise();
    handleUpdateNowIfNeeded();

    patch.deselectAll();
}

void Canvas::connectSelection()
{
    SmallArray<t_gobj*> selectedObjects;
    for (auto const* object : getSelectionOfType<Object>()) {
        if (auto* ptr = object->getPointer()) {
            selectedObjects.add(ptr);
        }
    }

    t_outconnect const* connection = nullptr;
    if (auto selectedConnections = getSelectionOfType<Connection>(); selectedConnections.size() == 1) {
        connection = selectedConnections[0]->getPointer();
    }

    if (auto patchPtr = patch.getPointer()) {
        pd::Interface::connectSelection(patchPtr.get(), selectedObjects, connection);
    }

    synchronise();
}

void Canvas::cancelConnectionCreation()
{
    connectionsBeingCreated.clear();
    if (connectingWithDrag) {
        connectingWithDrag = false;
        connectionCancelled = true;
        if (nearestIolet) {
            nearestIolet->setTargeted(false);
            nearestIolet = nullptr;
        }
    }
}

void Canvas::alignObjects(Align const alignment)
{
    auto selectedObjects = getSelectionOfType<Object>();

    if (selectedObjects.size() < 2)
        return;

    auto sortByXPos = [](SmallArray<Object*>& objects) {
        objects.sort([](auto const& a, auto const& b) {
            auto aX = a->getBounds().getX();
            auto bX = b->getBounds().getX();
            if (aX == bX) {
                return a->getBounds().getY() < b->getBounds().getY();
            }
            return aX < bX;
        });
    };

    auto sortByYPos = [](SmallArray<Object*>& objects) {
        objects.sort([](auto const& a, auto const& b) {
            auto aY = a->getBounds().getY();
            auto bY = b->getBounds().getY();
            if (aY == bY)
                return a->getBounds().getX() < b->getBounds().getX();

            return aY < bY;
        });
    };

    auto getBoundingBox = [](SmallArray<Object*>& objects) -> Rectangle<int> {
        auto totalBounds = Rectangle<int>();
        for (auto const* object : objects) {
            if (object->getPointer()) {
                totalBounds = totalBounds.getUnion(object->getBounds());
            }
        }
        return totalBounds;
    };

    patch.startUndoSequence("Align objects");

    // mark canvas as dirty, and set undo for all positions
    if (auto patchPtr = patch.getPointer()) {
        canvas_dirty(patchPtr.get(), 1);
        for (auto const object : objects) {
            if (auto* ptr = object->getPointer())
                pd::Interface::undoApply(patchPtr.get(), ptr);
        }
    }

    // get the bounding box of all selected objects
    auto const selectedBounds = getBoundingBox(selectedObjects);

    auto onMove = [this, selectedObjects](Point<int> const position) {
        // Calculate the bounding box of all selected objects
        Rectangle<int> totalSize;

        for (auto const obj : selectedObjects) {
            totalSize = totalSize.getUnion(obj->getBounds());
        }

        // Determine the offset for each object from the top-left of the total bounding box
        Array<Point<int>> offsets;
        for (auto const obj : selectedObjects) {
            offsets.add(obj->getPosition() - totalSize.getPosition());
        }

        // Move each object to the new position, maintaining its relative offset
        for (int i = 0; i < selectedObjects.size(); i++) {
            auto const* obj = selectedObjects[i];
            patch.moveObjectTo(obj->getPointer(), position.x + offsets[i].x, position.y + offsets[i].y);
        }

        synchronise();
    };

    switch (alignment) {
    case Align::Left: {
        auto const leftPos = selectedBounds.getTopLeft().getX();
        for (auto const* object : selectedObjects) {
            patch.moveObjectTo(object->getPointer(), leftPos, object->getBounds().getY());
        }
        break;
    }
    case Align::Right: {
        auto const rightPos = selectedBounds.getRight();
        for (auto const* object : selectedObjects) {
            auto objectBounds = object->getBounds();
            patch.moveObjectTo(object->getPointer(), rightPos - objectBounds.getWidth(), objectBounds.getY());
        }
        break;
    }
    case Align::VCentre: {
        auto const centrePos = selectedBounds.getCentreX();
        for (auto const* object : selectedObjects) {
            auto objectBounds = object->getBounds();
            patch.moveObjectTo(object->getPointer(), centrePos - objectBounds.withZeroOrigin().getCentreX(), objectBounds.getY());
        }
        break;
    }
    case Align::Top: {
        auto const topPos = selectedBounds.getTopLeft().y;
        for (auto const* object : selectedObjects) {
            patch.moveObjectTo(object->getPointer(), object->getX(), topPos);
        }
        break;
    }
    case Align::Bottom: {
        auto const bottomPos = selectedBounds.getBottom();
        for (auto const* object : selectedObjects) {
            auto objectBounds = object->getBounds();
            patch.moveObjectTo(object->getPointer(), objectBounds.getX(), bottomPos - objectBounds.getHeight());
        }
        break;
    }
    case Align::HCentre: {
        auto const centerPos = selectedBounds.getCentreY();
        for (auto const* object : selectedObjects) {
            auto objectBounds = object->getBounds();
            patch.moveObjectTo(object->getPointer(), objectBounds.getX(), centerPos - objectBounds.withZeroOrigin().getCentreY());
        }
        break;
    }
    case Align::HDistribute: {
        sortByXPos(selectedObjects);

        auto onResize = [this, selectedObjects](Rectangle<int> const newBounds) {
            int totalObjectsWidth = 0;
            for (auto const* obj : selectedObjects) {
                totalObjectsWidth += obj->getBounds().getWidth() - Object::doubleMargin;
            }

            int const totalSpacing = newBounds.getWidth() - totalObjectsWidth;
            float const spacer = selectedObjects.size() > 1 ? static_cast<float>(totalSpacing) / (selectedObjects.size() - 1) : 0;

            float offsetX = newBounds.getX() - Object::margin;
            for (int i = 0; i < selectedObjects.size(); i++) {
                auto const* obj = selectedObjects[i];

                // Set the object position
                if (i == selectedObjects.size() - 1) {
                    patch.moveObjectTo(obj->getPointer(), newBounds.getRight() - obj->getWidth() + Object::margin, obj->getBounds().getY());
                } else {
                    patch.moveObjectTo(obj->getPointer(), std::max(newBounds.toFloat().getX() - Object::margin, offsetX), obj->getBounds().getY());
                    offsetX += obj->getBounds().getWidth() + spacer - Object::doubleMargin;
                }
            }
            synchronise();
            return spacer;
        };
        objectsDistributeResizer.reset(std::make_unique<ObjectsResizer>(this, onResize, onMove).release());
        break;
    }
    case Align::VDistribute: {
        sortByYPos(selectedObjects);

        auto onResize = [this, selectedObjects](Rectangle<int> const newBounds) {
            int totalObjectsHeight = 0;
            for (auto const* obj : selectedObjects) {
                totalObjectsHeight += obj->getBounds().getHeight() - Object::doubleMargin;
            }

            int const totalSpacing = newBounds.getHeight() - totalObjectsHeight;
            float const spacer = selectedObjects.size() > 1 ? static_cast<float>(totalSpacing) / (selectedObjects.size() - 1) : 0;

            float offsetY = newBounds.getY() - Object::margin;
            for (int i = 0; i < selectedObjects.size(); i++) {
                auto const* obj = selectedObjects[i];

                // Set the object position
                if (i == selectedObjects.size() - 1) {
                    patch.moveObjectTo(obj->getPointer(), obj->getBounds().getX(), newBounds.getBottom() - obj->getHeight() + Object::margin);
                } else {
                    patch.moveObjectTo(obj->getPointer(), obj->getBounds().getX(), std::max(newBounds.toFloat().getY() - Object::margin, offsetY));
                    offsetY += obj->getBounds().getHeight() + spacer - Object::doubleMargin;
                }
            }
            synchronise();
            return spacer;
        };
        objectsDistributeResizer.reset(std::make_unique<ObjectsResizer>(this, onResize, onMove, ObjectsResizer::ResizerMode::Vertical).release());
        break;
    }
    default:
        break;
    }

    synchronise();
    handleUpdateNowIfNeeded();

    for (auto* connection : connections) {
        connection->forceUpdate();
    }

    patch.endUndoSequence("Align objects");
}

void Canvas::arrangeObjects(SmallArray<Object*> const& selection, Arrange const arrangement)
{
    static constexpr char const* undoNames[] = { "ToFront", "MoveForward", "MoveBackward", "ToBack" };
    auto const undoName = undoNames[static_cast<int>(arrangement)];

    // Move the objects nearest to their destination first, so they keep their order. One-step moves
    // leave selected objects that are already bunched at the front or back where they are.
    bool const backToFront = arrangement == Arrange::ToFront || arrangement == Arrange::Backward;
    auto pdObjects = patch.getObjects();
    int const numObjects = pdObjects.size();
    bool atEdge = true;

    patch.startUndoSequence(undoName);
    for (int n = 0; n < numObjects; n++) {
        auto const& ptr = pdObjects[backToFront ? n : numObjects - 1 - n];
        Object* obj = nullptr;
        for (auto* selected : selection) {
            if (ptr == selected->getPointer())
                obj = selected;
        }
        atEdge = atEdge && obj;
        if (!obj || !obj->gui)
            continue;

        switch (arrangement) {
        case Arrange::ToFront:
            obj->gui->moveToFront();
            break;
        case Arrange::Forward:
            if (!atEdge)
                obj->gui->moveForward();
            break;
        case Arrange::Backward:
            if (!atEdge)
                obj->gui->moveBackward();
            break;
        case Arrange::ToBack:
            obj->gui->moveToBack();
            break;
        }
    }
    patch.endUndoSequence(undoName);
    synchronise();
}

void Canvas::undo()
{

    // If there is an object with an active editor, we interpret undo as wanting to undo the creation of that object editor
    // This is because the initial object editor is not communicated with Pd, so we can't rely on patch undo to do that
    // If we don't do this, it will undo the old last action before creating this editor, which would be confusing
    for (auto const object : objects) {
        if (object->isInitialEditorShown()) {
            object->hideEditor();
        }
    }

    // Tell pd to undo the last action
    patch.undo();

    // Load state from pd
    synchronise();
    handleUpdateNowIfNeeded();

    patch.deselectAll();

    synchroniseSplitCanvas();
    updateSidebarSelection();
}

void Canvas::redo()
{
    // Tell pd to undo the last action
    patch.redo();

    // Load state from pd
    synchronise();
    handleUpdateNowIfNeeded();

    patch.deselectAll();

    synchroniseSplitCanvas();
    updateSidebarSelection();
}


void Canvas::updateGraphBounds()
{
    if (auto glist = patch.getPointer()) {
        graphSize = VarArray { var(glist->gl_pixwidth), var(glist->gl_pixheight) };
        graphPosition = VarArray { var(glist->gl_xmargin), var(glist->gl_ymargin) };
    }
}

void Canvas::updateGraphRange()
{
    if (auto glist = patch.getPointer()) {
        setValueExcludingListener(xRange, VarArray { var(glist->gl_x1), var(glist->gl_x2) }, this);
        setValueExcludingListener(yRange, VarArray { var(glist->gl_y2), var(glist->gl_y1) }, this);
    }
}

void Canvas::valueChanged(Value& v)
{
    // Update zoom
    if (v.refersToSameSourceAs(zoomScale)) {
        editor->statusbar->updateZoomLevel();
        patch.lastViewportScale = getValue<float>(zoomScale);
        hideSuggestions();
    } else if (v.refersToSameSourceAs(patchWidth)) {
        // limit canvas width to smallest object (11px)
        patchWidth = jmax(11, getValue<int>(patchWidth));
        if (auto cnv = patch.getPointer()) {
            auto x1 = static_cast<float>(cnv->gl_screenx1);
            auto y1 = static_cast<float>(cnv->gl_screeny1);
            auto x2 = static_cast<float>(getValue<int>(patchWidth) + x1);
            auto y2 = static_cast<float>(cnv->gl_screeny2);

            char buf[MAXPDSTRING];
            snprintf(buf, MAXPDSTRING - 1, ".x%lx", reinterpret_cast<unsigned long>(cnv.get()));
            pd->sendMessage(buf, "setbounds", { x1, y1, x2, y2 });
        }
        repaint();
    } else if (v.refersToSameSourceAs(patchHeight)) {
        patchHeight = jmax(11, getValue<int>(patchHeight));
        if (auto cnv = patch.getPointer()) {
            auto x1 = static_cast<float>(cnv->gl_screenx1);
            auto y1 = static_cast<float>(cnv->gl_screeny1);
            auto x2 = static_cast<float>(cnv->gl_screenx2);
            auto y2 = static_cast<float>(getValue<int>(patchHeight) + y1);

            char buf[MAXPDSTRING];
            snprintf(buf, MAXPDSTRING - 1, ".x%lx", reinterpret_cast<unsigned long>(cnv.get()));
            pd->sendMessage(buf, "setbounds", { x1, y1, x2, y2 });
        }
        repaint();
    } else if (v.refersToSameSourceAs(patchFontSize)) {
        if (auto cnv = patch.getPointer()) {
            auto const size = static_cast<float>(pdFontSizes[getValue<int>(patchFontSize) - 1]);
            pd->sendDirectMessage(cnv.get(), "font", { size, 0.0f, 0.0f }); // size, stretch, stretch direction
            canvas_dirty(cnv.get(), 1);
        }
    }
    // When lock changes
    else if (v.refersToSameSourceAs(locked)) {
        bool const editMode = !getValue<bool>(v);

        if (auto ptr = patch.getPointer()) {
            if (ptr->gl_edit != editMode) {
                pd->sendDirectMessage(ptr.get(), "editmode", { static_cast<float>(editMode) });
            }
        }

        for(auto* object : objects)
            object->repaint();

        cancelConnectionCreation();
        deselectAll();

        // Makes sure no objects keep keyboard focus after locking/unlocking
        if (isShowing() && isVisible())
            grabKeyboardFocus();

        editor->updateCommandStatus();
        orderConnections();
    } else if (v.refersToSameSourceAs(commandLocked)) {
        orderConnections();
    }
    // Should only get called when the canvas isn't a real graph
    else if (v.refersToSameSourceAs(presentationMode)) {
        patch.presentationMode = getValue<bool>(presentationMode);
        connectionLayer.setVisible(!patch.presentationMode);
        orderConnections();
        deselectAll();
    } else if (v.refersToSameSourceAs(hideNameAndArgs)) {
        if (!patch.getPointer())
            return;

        int hideText = getValue<bool>(hideNameAndArgs);
        if (auto glist = patch.getPointer()) {
            hideText = glist->gl_isgraph && hideText;
            canvas_setgraph(glist.get(), glist->gl_isgraph + 2 * hideText, 0);
        }

        hideNameAndArgs = hideText;
    } else if (v.refersToSameSourceAs(isGraphChild)) {
        if (!patch.getPointer())
            return;

        int const graphChild = getValue<bool>(isGraphChild);

        if (auto glist = patch.getPointer()) {
            canvas_setgraph(glist.get(), graphChild + 2 * (graphChild && glist->gl_hidetext), 0);
            updateGraphBounds();
        }

        if (!graphChild) {
            hideNameAndArgs = false;
        }

        if (graphChild && !isGraph) {
            graphArea = std::make_unique<GraphArea>(this);
            addAndMakeVisible(*graphArea);
            graphArea->setAlwaysOnTop(true);
            graphArea->updateBounds();
        } else {
            graphArea.reset(nullptr);
        }

        for (auto* editorWindow : pd->getEditors()) {
            for (auto* canvas : editorWindow->getTabComponent().getCanvases())
                canvas->synchronise();
        }

        repaint();
    } else if (v.refersToSameSourceAs(xRange)) {
        if (auto glist = patch.getPointer()) {
            glist->gl_x1 = static_cast<float>(xRange.getValue().getArray()->getReference(0));
            glist->gl_x2 = static_cast<float>(xRange.getValue().getArray()->getReference(1));
        }
        updateDrawables();
    } else if (v.refersToSameSourceAs(yRange)) {
        if (auto glist = patch.getPointer()) {
            glist->gl_y2 = static_cast<float>(yRange.getValue().getArray()->getReference(0));
            glist->gl_y1 = static_cast<float>(yRange.getValue().getArray()->getReference(1));
        }
        updateDrawables();
    }
    else if (v.refersToSameSourceAs(graphSize)) {
        if (auto glist = patch.getPointer()) {
            glist->gl_pixwidth = static_cast<float>(graphSize.getValue().getArray()->getReference(0));
            glist->gl_pixheight = static_cast<float>(graphSize.getValue().getArray()->getReference(1));
            if(graphArea) graphArea->updateBounds();
            updateGraphBounds();
            updateDrawables();
        }
    }
    else if (v.refersToSameSourceAs(graphPosition)) {
        if (auto glist = patch.getPointer()) {
            glist->gl_xmargin = static_cast<float>(graphPosition.getValue().getArray()->getReference(0));
            glist->gl_ymargin = static_cast<float>(graphPosition.getValue().getArray()->getReference(1));
            if(graphArea) graphArea->updateBounds();
            updateDrawables();
        }
    }
}

void Canvas::orderConnections()
{
    clearInspectedConnection();

    auto const runMode = getValue<bool>(locked) || getValue<bool>(commandLocked);
    connectionsBehind = runMode && SettingsFile::getInstance()->getProperty<bool>("connections_behind");
    if (connectionsBehind) {
        connectionLayer.toBack();
    } else
        objectLayer.toBack();

    // The grip stays behind objects and cables, so they get the clicks
    if (canvasBorderResizer) {
        canvasBorderResizer->setVisible(!runMode && !getValue<bool>(presentationMode));
        canvasBorderResizer->toBack();
    }

    repaint();
}

void Canvas::showSuggestions(Object* object, TextEditor* textEditor)
{
    if (!suggestor)
        suggestor = std::make_unique<SuggestionComponent>();
    suggestor->createCalloutBox(object, textEditor);
}
void Canvas::hideSuggestions()
{
    if (suggestor)
        suggestor->removeCalloutBox();
}

// Makes component selected
void Canvas::setSelected(Component* component, bool const shouldNowBeSelected, bool const updateCommandStatus, bool const broadcastChange)
{
    if (!broadcastChange) {
        selectedComponents.removeChangeListener(this);
    }

    if (!shouldNowBeSelected) {
        selectedComponents.deselect(component);
    } else {
        selectedComponents.addToSelection(component);
    }

    if (updateCommandStatus) {
        editor->updateCommandStatus();
    }

    if (!broadcastChange) {
        MessageManager::callAsync([_this = SafePointer(this)] {
            if (_this)
                _this->selectedComponents.addChangeListener(_this);
        });
    }
}

SelectedItemSet<WeakReference<Component>>& Canvas::getLassoSelection()
{
    return selectedComponents;
}

bool Canvas::checkPanDragMode()
{
    auto const panDragEnabled = panningModifierDown();
    setPanDragMode(panDragEnabled);

    return panDragEnabled;
}

bool Canvas::setPanDragMode(bool const shouldPan)
{
    if (auto* v = viewport.get()) {
        v->enableMousePanning(shouldPan);
        return true;
    }
    return false;
}

bool Canvas::isPointOutsidePluginArea(Point<int> const point) const
{
    auto const borderWidth = getValue<float>(patchWidth);
    auto const borderHeight = getValue<float>(patchHeight);
    constexpr auto halfSize = infiniteCanvasSize / 2;
    constexpr auto pos = Point<int>(halfSize, halfSize);

    auto const pluginBounds = Rectangle<int>(pos.x, pos.y, borderWidth, borderHeight);

    return !pluginBounds.contains(point);
}

void Canvas::findLassoItemsInArea(Array<WeakReference<Component>>& itemsFound, Rectangle<int> const& area)
{
    auto const lassoBounds = area.withWidth(jmax(2, area.getWidth())).withHeight(jmax(2, area.getHeight()));

    if (!altDown) { // Alt enable connection only mode
        for (auto* object : objects) {
            if (lassoBounds.intersects(object->getSelectableBounds())) {
                itemsFound.add(object);
            } else if (!ModifierKeys::getCurrentModifiers().isAnyModifierKeyDown()) {
                setSelected(object, false, false);
            }
        }
    }

    auto const anyModifiersDown = ModifierKeys::getCurrentModifiers().isAnyModifierKeyDown();
    auto const canSelectConnections = itemsFound.isEmpty() || anyModifiersDown;

    for (auto const& connection : connections) {
        // If total bounds don't intersect, there can't be an intersection with the line
        // This is cheaper than checking the path intersection, so do this first
        if (!connection->getBounds().intersects(lassoBounds)) {
            setSelected(connection, false, false);
            continue;
        }

        // Check if path intersects with lasso
        if (canSelectConnections && connection->intersects(lassoBounds.toFloat())) {
            itemsFound.add(connection);
        } else if (!anyModifiersDown) {
            setSelected(connection, false, false);
        }
    }
}

ObjectParameters& Canvas::getInspectorParameters()
{
    return parameters;
}

bool Canvas::panningModifierDown() const
{
    if (isGraph)
        return false;

    if (viewport->isPerformingGesture())
        return true;

    auto const& commandManager = editor->commandManager;
    // check the command manager for the keycode that is assigned to pan drag key
    auto const panDragKeycode = commandManager.getKeyMappings()->getKeyPressesAssignedToCommand(CommandIDs::PanDragKey).getFirst().getKeyCode();

    // get the current modifier keys, removing the left mouse button modifier (as that is what is needed to activate a pan drag with key down)
    auto const currentMods = ModifierKeys(ModifierKeys::getCurrentModifiers().getRawFlags() & ~ModifierKeys::leftButtonModifier);

    bool isPanDragKeysActive = false;

    if (KeyPress::isKeyCurrentlyDown(panDragKeycode)) {
        // construct a fake keypress with the current pan drag keycode key, with current modifiers, to test if it matches the command id's code & mods
        auto const keyWithMod = KeyPress(panDragKeycode, currentMods, 0);
        isPanDragKeysActive = commandManager.getKeyMappings()->containsMapping(CommandIDs::PanDragKey, keyWithMod);
    }

    return isPanDragKeysActive || ModifierKeys::getCurrentModifiers().isMiddleButtonDown();
}

void Canvas::receiveMessage(t_symbol* symbol, SmallArray<pd::Atom> const& atoms)
{
    switch (hash(symbol->s_name)) {
    case hash("sync"):
    case hash("obj"):
    case hash("msg"):
    case hash("floatatom"):
    case hash("listbox"):
    case hash("symbolatom"):
    case hash("text"):
    case hash("graph"):
    case hash("scalar"):
    case hash("bng"):
    case hash("toggle"):
    case hash("vslider"):
    case hash("hslider"):
    case hash("hdial"):
    case hash("vdial"):
    case hash("hradio"):
    case hash("vradio"):
    case hash("vumeter"):
    case hash("mycnv"):
    case hash("numbox"):
    case hash("connect"):
    case hash("clear"):
    case hash("cut"):
    case hash("disconnect"): {
        // This will trigger an asyncupdater, so it's thread-safe to do this here
        synchronise();
        break;
    }
    case hash("array"): {
        if (isGraph) {
            // Async because this will destroy the current canvas, which the caller might be in the middle of using
            MessageManager::callAsync([_this = SafePointer<Canvas>(this)]() {
                if (!_this)
                    return;
                if (auto* object = _this->findParentComponentOfClass<Object>()) {
                    _this->setSelected(object, false);
                    if (auto* s = _this->editor->getSidebarForPanel(Sidebar::InspectorPanel))
                        s->hideParameters();
                    object->setType(object->gui->getText().toString(), object->gui->ptr);
                }
            });
        }
        break;
    }
    case hash("editmode"): {
        if (::getValue<bool>(commandLocked))
            return;

        if (atoms.size() >= 1) {
            if (int const flag = atoms[0].getFloat(); flag % 2 == 0) {
                locked = true;
            } else {
                locked = false;
                presentationMode = false;
            }
        }
        break;
    }
    case hash("setbounds"): {
        if (atoms.size() >= 4) {
            auto const width = atoms[2].getFloat() - atoms[0].getFloat();
            auto const height = atoms[3].getFloat() - atoms[1].getFloat();
            setValueExcludingListener(patchWidth, static_cast<int>(width), this);
            setValueExcludingListener(patchHeight, static_cast<int>(height), this);
            updateGraphRange(); // Pd moves the Y range along if the Y axis points up
            repaint();
        }

        break;
    }
    case hash("font"): {
        updatePatchFontSize();
        synchroniseAllCanvases();
        updateDrawables();
        break;
    }
    case hash("goprect"): {
        if (graphArea)
            graphArea->updateBounds();
        break;
    }
    case hash("coords"):
    case hash("bounds"): {
        updateGraphRange();
        updateDrawables();
        break;
    }
    case hash("donecanvasdialog"): {
        updateGraphRange();
        updateDrawables();
        synchroniseSplitCanvas();
        break;
    }
    default:
        break;
    }
}

void Canvas::resized()
{
    connectionLayer.setBounds(getLocalBounds());
    objectLayer.setBounds(getLocalBounds());
}

void Canvas::activateCanvasSearchHighlight(Point<float> viewPos, Object* obj)
{
    canvasSearchHighlight = std::make_unique<CanvasSearchHighlight>(this, obj);
    if (viewport)
        canvasSearchHighlight->chainAnimation(viewport->getMoveAnimation(viewPos));
}

void Canvas::removeCanvasSearchHighlight()
{
    if (canvasSearchHighlight)
        canvasSearchHighlight.reset(nullptr);
}
