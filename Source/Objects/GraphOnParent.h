/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

// Also used by garray
class GraphTicks final : public ObjectLabel {
    int xTicksPerBig = 0, yTicksPerBig = 0;
    float xTickPoint = 0, yTickPoint = 0;
    float xTickInc = 0, yTickInc = 0;
    float xLabelY = 0, yLabelX = 0;
    float gl_x1 = 0.f, gl_x2 = 1.f, gl_y1 = 100.f, gl_y2 = 0.f;
    int fontSize = 12;
    Rectangle<int> graphBounds;
    StringArray xLabels, yLabels;

public:
    void update(t_glist* glist)
    {
        fontSize = sys_nearestfontsize(glist_getfont(glist));
        xTicksPerBig = glist->gl_xtick.k_lperb;
        yTicksPerBig = glist->gl_ytick.k_lperb;
        xTickPoint = glist->gl_xtick.k_point;
        yTickPoint = glist->gl_ytick.k_point;
        xTickInc = glist->gl_xtick.k_inc;
        yTickInc = glist->gl_ytick.k_inc;
        gl_x1 = glist->gl_x1;
        gl_y1 = glist->gl_y1;
        gl_x2 = glist->gl_x2;
        gl_y2 = glist->gl_y2;

        xLabelY = glist->gl_xlabely;
        yLabelX = glist->gl_ylabelx;
        xLabels.clear();
        yLabels.clear();

        for (int i = 0; i < glist->gl_nxlabels; i++)
            xLabels.add(String::fromUTF8(glist->gl_xlabel[i]->s_name));

        for (int i = 0; i < glist->gl_nylabels; i++)
            yLabels.add(String::fromUTF8(glist->gl_ylabel[i]->s_name));
    }

    Font getLabelFont() const
    {
        return Fonts::getDefaultFont(14.5f * fontSize / 12.0f);
    }

    int getSizeOfTicksAndLabels() const
    {
        int size = (xTicksPerBig || yTicksPerBig) ? 4 : 0;

        if (xLabels.size() > 0)
            size = std::max(size, static_cast<int>(getLabelFont().getHeight()));

        if (yLabels.size() > 0) {
            auto const font = getLabelFont();
            int labelWidth = 0;
            for (auto const& label : yLabels)
                labelWidth = std::max(labelWidth, Fonts::getStringWidthInt(label, font));

            size = std::max(size, labelWidth + 4);
        }

        return size;
    }

    void updateLabel(Object* object)
    {
        graphBounds = object->getBounds().reduced(Object::margin);
        auto bounds = graphBounds.expanded(getSizeOfTicksAndLabels());
        forEachLabel(graphBounds.toFloat(), [&bounds](String const&, Rectangle<float> const area, Justification) {
            bounds = bounds.getUnion(area.getSmallestIntegerContainer());
        });
        setBounds(bounds);
        setVisible(xLabels.size() > 0 || yLabels.size() > 0);
        setLabelColour(getThemeColours(*this).canvasTextColour);
    }

    void renderLabel(NVGGraphicsContext& llgc) override
    {
        if (!isVisible())
            return;

        auto const font = getLabelFont();
        auto const colour = getThemeColours(*this).canvasTextColour;
        forEachLabel((graphBounds - getPosition()).toFloat(), [&](String const& text, Rectangle<float> const area, Justification const align) {
            Fonts::drawText(&llgc, text, area, font, colour, align);
        });
    }

    template<typename Callback>
    void forEachLabel(Rectangle<float> const graph, Callback const& callback) const
    {
        auto const y1 = graph.getY(), y2 = graph.getBottom();
        auto const x1 = graph.getX(), x2 = graph.getRight();
        auto const font = getLabelFont();

        auto anchor = [&font](String const& text, Point<float> const pos, Justification const align) {
            auto const w = Fonts::getStringWidth(text, font) + 2.0f;
            auto const h = font.getHeight();

            auto x = pos.x;
            if (align.testFlags(Justification::horizontallyCentred))
                x -= w * 0.5f;
            else if (align.testFlags(Justification::right))
                x -= w;

            auto y = pos.y;
            if (align.testFlags(Justification::bottom))
                y -= h;
            else if (!align.testFlags(Justification::top))
                y -= h * 0.5f;

            return Rectangle<float>(x, y, w, h);
        };

        for (auto const& text : xLabels) {
            auto const xpos = jmap<float>(text.getFloatValue(), gl_x1, gl_x2, x1, x2);
            auto const ypos = jmap<float>(xLabelY, gl_y1, gl_y2, y1, y2);
            auto const align = xLabelY > 0.5f * (gl_y1 + gl_y2) ? Justification::centredBottom : Justification::centredTop;
            callback(text, anchor(text, { xpos, ypos }, align), align);
        }

        for (auto const& text : yLabels) {
            auto const xpos = jmap<float>(yLabelX, gl_x1, gl_x2, x1, x2);
            auto const ypos = jmap<float>(text.getFloatValue(), gl_y1, gl_y2, y1, y2);
            auto const align = yLabelX > 0.5f * (gl_x1 + gl_x2) ? Justification::centredLeft : Justification::centredRight;
            callback(text, anchor(text, { xpos, ypos }, align), align);
        }
    }

    // Like graph_vis(): a tick at every point + i * inc, a big one where i is a multiple of ticksPerBig
    template<typename DrawTick>
    static void forEachTick(int const ticksPerBig, float const point, float const inc, float const bound1, float const bound2, DrawTick const& drawTick)
    {
        if (!ticksPerBig || !(inc > 0.0f) || bound1 == bound2 || !std::isfinite(inc) || !std::isfinite(point) || !std::isfinite(bound1) || !std::isfinite(bound2))
            return;

        auto const first = std::ceil((std::min(bound1, bound2) - static_cast<double>(point)) / inc - 1e-6);
        auto const count = std::floor((std::max(bound1, bound2) - static_cast<double>(point)) / inc + 1e-6) - first + 1;
        if (!(count > 0))
            return;

        // Ticks denser than pixels only fill the border: draw every step-th one, big if any tick it stands for is
        constexpr double maxTicks = 4096;
        auto const step = std::ceil(count / maxTicks);
        auto const big = std::abs(static_cast<double>(ticksPerBig));

        for (int k = 0; k * step < count; k++) {
            auto const i = first + k * step;
            drawTick(static_cast<float>(point + i * inc), std::ceil(i / big) * big < i + step ? 4 : 2);
        }
    }

    void render(NVGcontext* nvg, Rectangle<float> const b) const
    {
        t_float const y1 = b.getY(), y2 = b.getBottom(), x1 = b.getX(), x2 = b.getRight();
        auto const drawLine = [nvg](float const fromX, float const fromY, float const toX, float const toY) {
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgMoveTo(nvg, fromX, fromY);
            nanovg::nvgLineTo(nvg, toX, toY);
            nanovg::nvgStroke(nvg);
        };

        forEachTick(xTicksPerBig, xTickPoint, xTickInc, gl_x1, gl_x2, [&](float const f, int const tickpix) {
            auto const xpos = jmap<float>(f, gl_x1, gl_x2, x1, x2);
            drawLine(xpos, y2, xpos, y2 - tickpix);
            drawLine(xpos, y1, xpos, y1 + tickpix);
        });

        forEachTick(yTicksPerBig, yTickPoint, yTickInc, gl_y1, gl_y2, [&](float const f, int const tickpix) {
            auto const ypos = jmap<float>(f, gl_y1, gl_y2, y1, y2);
            drawLine(x1, ypos, x1 + tickpix, ypos);
            drawLine(x2, ypos, x2 - tickpix, ypos);
        });
    }
};

class GraphOnParent final : public ObjectBase {

    Value isGraphChild = SynchronousValue(var(false));
    Value hideNameAndArgs = SynchronousValue(var(false));
    Value xRange = SynchronousValue();
    Value yRange = SynchronousValue();
    Value sizeProperty = SynchronousValue();
    Value text = SynchronousValue();

    pd::Patch::Ptr subpatch;
    std::unique_ptr<Canvas> canvas;

    NVGImage openInGopBackground;
    std::unique_ptr<TextEditor> editor;

    bool isLocked : 1 = false;
    bool isOpenedInSplitView : 1 = false;

public:
    // Graph On Parent
    GraphOnParent(pd::WeakReference const& obj, Object* object)
        : ObjectBase(obj, object)
        , subpatch(new pd::Patch(obj, cnv->pd, false))
    {
        resized();

        objectParameters.addParamSize(&sizeProperty);
        objectParameters.addParamString("Object text", cGeneral, &text);
        objectParameters.addParamBool("Is graph", cGeneral, &isGraphChild, { "No", "Yes" });
        objectParameters.addParamBool("Hide name and arguments", cGeneral, &hideNameAndArgs, { "No", "Yes" });
        objectParameters.addParamRange("X range", cGeneral, &xRange, { 0, 100 });
        objectParameters.addParamRange("Y range", cGeneral, &yRange, { -1, 1 });

        // There is a possibility that a donecanvasdialog message is sent inbetween the initialisation in pd and the initialisation of the plugdata object, making it possible to miss this message. This especially tends to happen if the messagebox is connected to a loadbang.
        checkGraphState();
    }

    ~GraphOnParent() override
    {
        if (getValue<bool>(isGraphChild)) {
            closeOpenedSubpatchers();
        }
    }

    void checkGraphState()
    {
        MessageManager::callAsync([_this = SafePointer(this)] {
            if (!_this)
                return;

            bool isGraph = true;
            if (auto glist = _this->ptr.get<t_canvas>()) {
                isGraph = glist->gl_isgraph;
            } else {
                return;
            }

            _this->setParameterExcludingListener(_this->isGraphChild, isGraph); // for destructor check

            for (auto* editor : _this->pd->getEditors()) {
                for (auto* canvas : editor->getCanvases()) {
                    if (canvas->patch == *_this->subpatch && getValue<bool>(canvas->isGraphChild) != isGraph) {
                        canvas->isGraphChild = isGraph;
                    }
                }
            }

            if (!isGraph) {
                auto* object = _this->object;
                _this->canvas->isGraphChild = false;
                if (object->isSelected()) {
                    if (auto* s = object->editor->getSidebarForPanel(Sidebar::InspectorPanel))
                        s->hideParameters();
                }
                _this->cnv->setSelected(object, false);
                object->setType(_this->getText().toString(), _this->ptr);
            }
        });
    }

    bool showParametersWhenSelected() override
    {
        return false;
    }

    void update() override
    {
        if (auto glist = ptr.get<t_canvas>()) {
            isGraphChild = static_cast<bool>(glist->gl_isgraph);
            hideNameAndArgs = static_cast<bool>(glist->gl_hidetext);
            xRange = VarArray { var(glist->gl_x1), var(glist->gl_x2) };
            yRange = VarArray { var(glist->gl_y2), var(glist->gl_y1) };
            sizeProperty = VarArray { var(glist->gl_pixwidth), var(glist->gl_pixheight) };
            getTicks()->update(glist.get());
            text = getText().toString();
        }

        getTicks()->updateLabel(object);
        updateCanvas();
        checkGraphState();
    }

    GraphTicks* getTicks()
    {
        if (labels.isEmpty()) {
            auto* ticks = new GraphTicks();
            labels.add(ticks);
            object->cnv->addChildComponent(ticks);
            return ticks;
        }

        return reinterpret_cast<GraphTicks*>(labels[0]);
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("bounds"): {
            if (auto glist = ptr.get<t_canvas>()) {
                setParameterExcludingListener(xRange, VarArray { var(glist->gl_x1), var(glist->gl_x2) });
                setParameterExcludingListener(yRange, VarArray { var(glist->gl_y2), var(glist->gl_y1) });
            }
            [[fallthrough]];
        }
        case hash("redraw"):
        case hash("yticks"):
        case hash("xticks"):
        case hash("ylabel"):
        case hash("xlabel"): {
            if (auto glist = ptr.get<t_canvas>()) {
                getTicks()->update(glist.get());
            }
            getTicks()->updateLabel(object);
            repaint();
            break;
        }
        case hash("coords"): {
            Rectangle<int> bounds;
            if (auto glist = ptr.get<t_glist>()) {
                auto* patch = cnv->patch.getRawPointer();

                int x = 0, y = 0, w = 0, h = 0;
                pd::Interface::getObjectBounds(patch, glist.cast<t_gobj>(), &x, &y, &w, &h);
                bounds = Rectangle<int>(x, y, glist->gl_pixwidth + 1, glist->gl_pixheight + 1);
            }
            update();
            object->setObjectBounds(bounds);
            break;
        }
        case hash("goprect"): {
            object->updateBounds();
            auto const b = getPatch()->getGraphBounds() + canvas->canvasOrigin;
            canvas->setBounds(-b.getX(), -b.getY(), b.getWidth() + b.getX(), b.getHeight() + b.getY());
            break;
        }
        case hash("donecanvasdialog"): {
            update();
            updateCanvas();
            object->updateBounds();
            break;
        }
        default:
            break;
        }
    }

    void resized() override
    {
        if (editor) {
            editor->setBounds(getLocalBounds().removeFromTop(static_cast<int>(editor->getFont().getHeight()) + 5));
        }

        updateCanvas();
        updateDrawables();

        // Update parent canvas directly (needed if open in splitview)
        canvas->synchroniseAllCanvases();
    }

    void lookAndFeelChanged() override
    {
    }

    void showEditor() override
    {
        if (!getValue<bool>(hideNameAndArgs) && editor == nullptr) {
            editor.reset(TextObjectHelper::createTextEditor(object, Fonts::getDefaultFont(13 * cnv->getPatchFontScale()), getText().toString()));
            editor->setBorder(BorderSize<int>(2, 5, 2, 1));
            editor->setBounds(getLocalBounds().removeFromTop(static_cast<int>(editor->getFont().getHeight()) + 5));
            editor->selectAll();

            addAndMakeVisible(editor.get());
            editor->grabKeyboardFocus();

            editor->onReturnKey = [this] {
                cnv->grabKeyboardFocus();
            };
            editor->onFocusLost = [this] {
                cnv->suggestor->checkEditorFocusLoss(object, editor.get());
            };

            cnv->showSuggestions(object, editor.get());

            object->updateBounds();
            repaint();
        }
    }

    void hideEditor() override
    {
        if (editor != nullptr) {
            std::unique_ptr<TextEditor> outgoingEditor;
            std::swap(outgoingEditor, editor);

            cnv->hideSuggestions();

            auto const oldText = getText();
            auto newText = outgoingEditor->getText();

            newText = TextObjectHelper::fixNewlines(newText);

            outgoingEditor.reset();

            if (oldText != newText) {
                object->setType(newText);
            }
        }
    }

    // Called by object to make sure clicks on empty parts of the graph are passed on
    bool canReceiveMouseEvent(int const x, int const y) override
    {
        if (!canvas)
            return true;

        if (ModifierKeys::getCurrentModifiers().isRightButtonDown())
            return true;

        if (!isLocked)
            return true;

        for (auto const& obj : canvas->objects) {
            if (!obj->gui)
                continue;

            auto const localPoint = obj->getLocalPoint(object, Point<int>(x, y));

            if (obj->hitTest(localPoint.x, localPoint.y)) {
                return true;
            }
        }

        return false;
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto glist = ptr.get<_glist>()) {
            auto* patch = cnv->patch.getRawPointer();

            pd::Interface::moveObject(patch, glist.cast<t_gobj>(), b.getX(), b.getY());
        }
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = cnv->patch.getRawPointer();

            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, gobj.get(), &x, &y, &w, &h);
            return { x, y, w + 1, h + 1 };
        }

        return { };
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());

        if (auto glist = ptr.get<t_glist>()) {
            setParameterExcludingListener(sizeProperty, VarArray { var(glist->gl_pixwidth), var(glist->gl_pixheight) });
        }
    }

    void tabChanged() override
    {
        auto setIsOpenedInSplitView = [this](bool const shouldBeOpen) {
            if (isOpenedInSplitView != shouldBeOpen) {
                isOpenedInSplitView = shouldBeOpen;
                repaint();
            }
        };

        setIsOpenedInSplitView(false);
        for (auto* editor : cnv->pd->getEditors()) {
            for (auto const* visibleCanvas : editor->getTabComponent().getVisibleCanvases()) {
                if (visibleCanvas->patch == *getPatch()) {
                    setIsOpenedInSplitView(true);
                    break;
                }
            }
        }

        updateCanvas();
        repaint();
    }

    void lock(bool const locked) override
    {
        setInterceptsMouseClicks(locked, locked);
        isLocked = locked;
    }

    void updateCanvas()
    {
        if (!canvas) {
            canvas = std::make_unique<Canvas>(cnv->editor, subpatch, this);
            cnv->editor->updateCommandStatus();
        }

        auto const b = getPatch()->getGraphBounds() + canvas->canvasOrigin;
        canvas->setBounds(-b.getX(), -b.getY(), b.getWidth() + b.getX(), b.getHeight() + b.getY());
        canvas->setLookAndFeel(&cnv->editor->getLookAndFeel());
        canvas->locked.referTo(cnv->locked);

        canvas->synchronise();
        canvas->handleUpdateNowIfNeeded();
    }

    void updateDrawables() override
    {
        if (!canvas)
            return;

        canvas->updateDrawables();
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();

        // Strangly, the title goes below the graph content in pd
        if (!getValue<bool>(hideNameAndArgs)) {
            auto& llgc = *cnv->editor->getNanoLLGC();
            if (editor && editor->isVisible()) {
                llgc.renderComponent(*editor);
            } else {
                auto const text = getText().toString();
                if (text != "graph" && text.isNotEmpty()) {
                    Graphics g(llgc);
                    auto const font = Fonts::getDefaultFont(13 * cnv->getPatchFontScale());
                    auto const textBounds = Rectangle<float>(5, 1, getWidth() - 5, font.getHeight() + 3);
                    NVGGraphicsContext::ScopedAnchoredDraw anchor(llgc, textBounds);
                    g.setFont(font);
                    g.setColour(colours.canvasTextColour);
                    g.drawText(text, textBounds, Justification::centredLeft);
                }
            }
        }

        auto const b = getLocalBounds().toFloat();
        if (canvas) {
            NVGScopedState scopedState(nvg);
            nanovg::nvgIntersectRoundedScissor(nvg, b.getX() + 0.75f, b.getY() + 0.75f, b.getWidth() - 1.5f, b.getHeight() - 1.5f, getPlugDataLook(*this).getObjectCornerRadius());
            nanovg::nvgTranslate(nvg, canvas->getX(), canvas->getY());
            canvas->performRender(nvg, getLocalBounds().withPosition(-canvas->getPosition()));
        }

        if (isOpenedInSplitView) {
            auto width = getWidth();
            auto height = getHeight();

            if (openInGopBackground.needsUpdate(width, height)) {
                auto bgColour = colours.guiObjectBackgroundColour;

                openInGopBackground = NVGImage(nvg, width, height, [width, height, bgColour](Graphics& g) {
                    AffineTransform rotate;
                    rotate = rotate.rotated(MathConstants<float>::pi / 4.0f);
                    g.fillAll(bgColour);
                    g.addTransform(rotate);
                    float const diagonalLength = std::sqrt(width * width + height * height);
                    g.setColour(bgColour.contrasting(0.5f).withAlpha(0.12f));
                    auto constexpr stripeWidth = 20.0f;
                    for (float x = -diagonalLength; x < diagonalLength; x += stripeWidth * 2) {
                        g.fillRect(x, -diagonalLength, stripeWidth, diagonalLength * 2);
                    }
                    g.addTransform(rotate.inverted());
                });
            }
            auto const imagePaint = nanovg::nvgImagePattern(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), 0.0f, openInGopBackground.getImageId(), 1.0f);
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), getPlugDataLook(*this).getObjectCornerRadius());
            nanovg::nvgFillPaint(nvg, imagePaint);
            nanovg::nvgFill(nvg);

            auto const errorText = String("Graph open in split view");

            auto const stringLength = Fonts::getStringWidth(errorText, 12);
            if (stringLength < getWidth() - Object::doubleMargin - 20 /* 20 is a hack for now */ && getHeight() > 12) {
                Fonts::drawText(canvas->editor->getNanoLLGC(), errorText, b, Fonts::getDefaultFont(12), colours.commentTextColour, Justification::centred);
            }
        }

        nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), nanovg::nvgRGBA(0, 0, 0, 0), nvgColour(object->isSelected() ? colours.objectSelectedOutlineColour : colours.objectOutlineColour), getPlugDataLook(*this).getObjectCornerRadius());

        nanovg::nvgStrokeColor(nvg, nvgColour(colours.guiObjectInternalOutlineColour));
        getTicks()->render(nvg, b);
    }

    std::unique_ptr<ComponentBoundsConstrainer> createConstrainer() override
    {
        // Custom constrainer because a regular ComponentBoundsConstrainer will mess up the aspect ratio
        class GraphBoundsConstrainer : public ComponentBoundsConstrainer {

        public:
            explicit GraphBoundsConstrainer()
            {
            }

            void checkBounds(Rectangle<int>& bounds,
                Rectangle<int> const& old,
                Rectangle<int> const& limits,
                bool const isStretchingTop,
                bool const isStretchingLeft,
                bool const isStretchingBottom,
                bool const isStretchingRight) override
            {
                bounds = old; // Don't allow resizing graph from the outside
            }
        };

        return std::make_unique<GraphBoundsConstrainer>();
    }

    ResizeDirection getAllowedResizeDirections() const override
    {
        return ResizeDirection::None;
    }

    void onConstrainerCreate() override
    {
        constrainer->setFixedAspectRatio(1);
    }

    pd::Patch::Ptr getPatch() override
    {
        return subpatch;
    }

    void propertyChanged(Value& v) override
    {
        // Graph settings of an abstraction are saved in its own file, not with this patch
        if (auto glist = ptr.get<t_glist>(); glist && canvas_isabstraction(glist.get()) && !glist->gl_dirty && !v.refersToSameSourceAs(text)) {
            canvas_dirty(glist.get(), 1);
            pd->logWarning(String::fromUTF8(glist->gl_name->s_name) + ": changed from its parent, open and save it to keep the change");
        }

        if (v.refersToSameSourceAs(sizeProperty)) {
            auto const& arr = *sizeProperty.getValue().getArray();
            auto const* constrainer = getConstrainer();
            auto const width = std::max(static_cast<int>(arr[0]), constrainer->getMinimumWidth());
            auto const height = std::max(static_cast<int>(arr[1]), constrainer->getMinimumHeight());

            setParameterExcludingListener(sizeProperty, VarArray { var(width), var(height) });

            if (auto glist = ptr.get<t_glist>()) {
                glist->gl_pixwidth = width;
                glist->gl_pixheight = height;
            }

            object->updateBounds();
        } else if (v.refersToSameSourceAs(hideNameAndArgs)) {
            int const hideText = getValue<bool>(hideNameAndArgs);
            if (auto glist = ptr.get<t_glist>()) {
                canvas_setgraph(glist.get(), glist->gl_isgraph + 2 * hideText, 0);
            }
            lookAndFeelChanged();
            repaint();
        } else if (v.refersToSameSourceAs(isGraphChild)) {
            int const isGraph = getValue<bool>(isGraphChild);
            if (auto glist = ptr.get<t_glist>()) {
                canvas_setgraph(glist.get(), isGraph + 2 * (isGraph && glist->gl_hidetext), 0);
            }
            checkGraphState();
        } else if (v.refersToSameSourceAs(xRange)) {
            if (auto glist = ptr.get<t_canvas>()) {
                glist->gl_x1 = static_cast<float>(xRange.getValue().getArray()->getReference(0));
                glist->gl_x2 = static_cast<float>(xRange.getValue().getArray()->getReference(1));
            }
            updateDrawables();
        } else if (v.refersToSameSourceAs(yRange)) {
            if (auto glist = ptr.get<t_canvas>()) {
                glist->gl_y2 = static_cast<float>(yRange.getValue().getArray()->getReference(0));
                glist->gl_y1 = static_cast<float>(yRange.getValue().getArray()->getReference(1));
            }
            updateDrawables();
        } else if (v.refersToSameSourceAs(text)) {
            object->setType(text.toString());
        }
    }

    void getMenuOptions(PopupMenu& menu) override
    {
        menu.addItem("Open", [_this = SafePointer(this)] { if(_this) _this->openSubpatch(); });
    }

    bool checkHvccCompatibility() override
    {
        return recurseHvccCompatibility(getText(), subpatch.get());
    }
};
