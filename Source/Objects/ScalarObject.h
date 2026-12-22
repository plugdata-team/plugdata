/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

#include "Utility/GlobalMouseListener.h"

#define CLOSED 1 // polygon
#define BEZ 2    // bezier shape
#define A_ARRAY 55

#define DRAWNUMBER_BUFSIZE 1024

// Global mouse listener class:
// If you attach a normal global mouse listener to a component on canvas, you run the risk of
// accidentally passing on mouse scroll events to the viewport.
// This prevents that with a separation layer.

class DrawableTemplate : public pd::MessageListener
    , public AsyncUpdater
    , public NVGComponent {

public:
    pd::Instance* pd;
    Canvas* canvas;
    t_float baseX, baseY;
    t_word* data;
    t_template* templ;
    t_template* parentTempl;
    pd::WeakReference scalar;
    bool mouseWasDown = false;

    DrawableTemplate(t_scalar* object, t_word* scalarData, t_template* scalarTemplate, t_template* parentTemplate, Canvas* cnv, t_float const x, t_float const y)
        : NVGComponent(cnv)
        , pd(cnv->pd)
        , canvas(cnv)
        , baseX(x)
        , baseY(y)
        , data(scalarData)
        , templ(scalarTemplate)
        , parentTempl(parentTemplate ? parentTemplate : scalarTemplate)
        , scalar(object, cnv->pd)
    {
        pd->registerMessageListener(scalar.getRawUnchecked<void>(), this);
        triggerAsyncUpdate();
    }

    ~DrawableTemplate() override
    {
        pd->unregisterMessageListener(this);
    }

    void receiveMessage(t_symbol* symbol, SmallArray<pd::Atom> const& atoms) override
    {
        if (hash(symbol->s_name) == hash("redraw")) {
            triggerAsyncUpdate();
        }
    }

    void handleAsyncUpdate() override
    {
        update();
    }

    virtual void update() = 0;

    t_float xToPixels(t_float const xval) const
    {
        if (auto x = canvas->patch.getPointer()) {
            if (!getValue<bool>(canvas->isGraphChild))
                return (xval - x->gl_x1) / (x->gl_x2 - x->gl_x1);
            if (getValue<bool>(canvas->isGraphChild) && !canvas->isGraph)
                return (x->gl_screenx2 - x->gl_screenx1) * (xval - x->gl_x1) / (x->gl_x2 - x->gl_x1);
            return x->gl_pixwidth * (xval - x->gl_x1) / (x->gl_x2 - x->gl_x1) + x->gl_xmargin;
        }

        return xval;
    }

    t_float yToPixels(t_float const yval) const
    {
        if (auto x = canvas->patch.getPointer()) {
            if (!getValue<bool>(canvas->isGraphChild))
                return (yval - x->gl_y1) / (x->gl_y2 - x->gl_y1);
            if (getValue<bool>(canvas->isGraphChild) && !canvas->isGraph)
                return (x->gl_screeny2 - x->gl_screeny1) * (yval - x->gl_y1) / (x->gl_y2 - x->gl_y1);

            return x->gl_pixheight * (yval - x->gl_y1) / (x->gl_y2 - x->gl_y1) + x->gl_ymargin;
        }

        return yval;
    }

    t_glist* getEditorCanvas() const
    {
        auto* x = canvas->patch.getRawPointer();
        while (!x->gl_editor && x->gl_owner) {
            x = x->gl_owner;
        }
        canvas_create_editor(x);
        return x;
    }

    /* getting and setting values via fielddescs -- note confusing names;
     the above are setting up the fielddesc itself. */
    static t_float fielddesc_getfloat(t_fake_fielddesc const* f, t_template* templ, t_word* wp, int const loud)
    {
        if (f->fd_type == A_FLOAT) {
            if (f->fd_var)
                return template_getfloat(templ, f->fd_un.fd_varsym, wp, loud);

            return f->fd_un.fd_float;
        }
        return 0;
    }

    static int rangecolor(int const n) /* 0 to 9 in 5 steps */
    {
        int const n2 = n == 9 ? 8 : n; /* 0 to 8 */
        int ret = n2 << 5;             /* 0 to 256 in 9 steps */
        if (ret > 255)
            ret = 255;
        return ret;
    }

    static Colour numberToColour(int n)
    {
        auto rangecolor = [](int const n) /* 0 to 9 in 5 steps */
        {
            int const n2 = n == 9 ? 8 : n; /* 0 to 8 */
            int ret = n2 << 5;             /* 0 to 256 in 9 steps */
            if (ret > 255)
                ret = 255;
            return ret;
        };

        if (n < 0)
            n = 0;

        int const red = rangecolor(n / 100);
        int const green = rangecolor(n / 10 % 10);
        int const blue = rangecolor(n % 10);

        return Colour(red, green, blue);
    }
};

class DrawableCurve final : public DrawableTemplate, public DrawablePath
    , public DrawableComponent {

    t_fake_curve* object;
    GlobalMouseListener globalMouseListener;
    bool closed;

public:
    DrawableCurve(t_scalar* s, t_gobj* obj, t_word* data, t_template* templ, Canvas* cnv, int const x, int const y, t_template* parent = nullptr)
        : DrawableTemplate(s, data, templ, parent, cnv, x, y)
        , DrawableComponent(static_cast<DrawablePath&>(*this))
        , object(reinterpret_cast<t_fake_curve*>(obj))
        , globalMouseListener(cnv)
    {

        globalMouseListener.globalMouseDown = [this, cnv](MouseEvent const& e) {
            auto const localPos = e.getEventRelativeTo(this).getMouseDownPosition();
            if (!getLocalBounds().contains(localPos) || !getValue<bool>(canvas->locked) || !canvas->isShowing())
                return;

            if (auto gobj = scalar.get<t_gobj>()) {
                auto* glist = getEditorCanvas();
                auto const pos = e.getPosition() - cnv->canvasOrigin;
                gobj_click(gobj.get(), glist, pos.x, pos.y, e.mods.isShiftDown(), e.mods.isAltDown(), e.getNumberOfClicks() > 1, 1);
                glist->gl_editor->e_xwas = pos.x;
                glist->gl_editor->e_ywas = pos.y;
                mouseWasDown = true;
            }
        };
        globalMouseListener.globalMouseUp = [this, cnv](MouseEvent const& e) {
            mouseWasDown = false;

            auto const localPos = e.getEventRelativeTo(this).getMouseDownPosition();
            if (!getLocalBounds().contains(localPos) || !getValue<bool>(canvas->locked) || !canvas->isShowing())
                return;

            if (auto gobj = scalar.get<t_gobj>()) {
                auto* glist = getEditorCanvas();
                auto const pos = e.getPosition() - cnv->canvasOrigin;
                gobj_click(gobj.get(), glist, pos.x, pos.y, e.mods.isShiftDown(), e.mods.isAltDown(), 0, 0);
                glist->gl_editor->e_xwas = pos.x;
                glist->gl_editor->e_ywas = pos.y;
                mouseWasDown = false;
            }
        };
        globalMouseListener.globalMouseDrag = [this, cnv](MouseEvent const& e) {
            if (!mouseWasDown || !getValue<bool>(canvas->locked) || !canvas->isShowing())
                return;
            if (auto gobj = scalar.get<t_gobj>()) {
                auto* glist = getEditorCanvas();
                auto const pos = e.getPosition() - cnv->canvasOrigin;

                if (glist->gl_editor->e_motionfn) {
                    glist->gl_editor->e_motionfn(&glist->gl_editor->e_grab->g_pd, pos.x - glist->gl_editor->e_xwas, pos.y - glist->gl_editor->e_ywas, 0);
                }

                glist->gl_editor->e_xwas = pos.x;
                glist->gl_editor->e_ywas = pos.y;
            }
        };
        globalMouseListener.globalMouseMove = [this, cnv](MouseEvent const& e) {
            auto const localPos = e.getEventRelativeTo(this).getMouseDownPosition();
            if (!getLocalBounds().contains(localPos) || !getValue<bool>(canvas->locked) || !canvas->isShowing())
                return;

            if (auto gobj = scalar.get<t_gobj>()) {
                auto* glist = getEditorCanvas();
                auto const pos = e.getPosition() - cnv->canvasOrigin;
                gobj_click(gobj.get(), glist, pos.x, pos.y, e.mods.isShiftDown(), e.mods.isAltDown(), 0, 0);
                glist->gl_editor->e_xwas = pos.x;
                glist->gl_editor->e_ywas = pos.y;
            }
        };
    }

    void render(NVGcontext* nvg) override
    {
        Path const p = getPath();
        setJUCEPath(nvg, p);

        if (closed) {
            nanovg::nvgClosePath(nvg);

            nanovg::nvgFillColor(nvg, nvgColour(getFill().colour));
            nanovg::nvgFill(nvg);
            nanovg::nvgStrokeWidth(nvg, getStrokeType().getStrokeThickness());
            nanovg::nvgStrokeColor(nvg, nvgColour(getStrokeFill().colour));
            nanovg::nvgStroke(nvg);
        } else {
            nanovg::nvgStrokeWidth(nvg, getStrokeType().getStrokeThickness());
            nanovg::nvgStrokeColor(nvg, nvgColour(getStrokeFill().colour));
            nanovg::nvgStroke(nvg);
        }
    }

    void update() override
    {
        if (auto s = scalar.get<t_scalar>()) {
            if (!s->sc_template)
                return;

            auto* glist = canvas->patch.getRawPointer();

            int n = object->x_npoints;

            if (parentTempl == templ) {
                scalar_getbasexy(s.get(), &baseX, &baseY);
            }

            if (!fielddesc_getfloat(&object->x_vis, templ, data, 0)) {
                setPath(Path());
                return;
            }

            if (n > 1) {
                int const flags = object->x_flags;
                closed = flags & CLOSED;

                StackArray<int, 200> pix;
                if (n > 100)
                    n = 100;

                t_float width = fielddesc_getfloat(&object->x_width, templ, data, 1);

                for (int i = 0; i < n; i++) {
                    auto* f = object->x_vec + i * 2;

                    float const xCoord = xToPixels(baseX + fielddesc_getcoord(reinterpret_cast<t_fielddesc*>(f), templ, data, 1));
                    float const yCoord = yToPixels(baseY + fielddesc_getcoord(reinterpret_cast<t_fielddesc*>(f + 1), templ, data, 1));

                    pix[2 * i] = xCoord + canvas->canvasOrigin.x;
                    pix[2 * i + 1] = yCoord + canvas->canvasOrigin.y;
                }

                if (width < 1)
                    width = 1;
                if (glist->gl_isgraph)
                    width *= glist_getzoom(glist);

                auto const strokeColour = numberToColour(fielddesc_getfloat(&object->x_outlinecolor, templ, data, 1));

                setStrokeFill(strokeColour);
                setStrokeThickness(width);

                if (closed) {
                    auto const fillColour = numberToColour(fielddesc_getfloat(&object->x_fillcolor, templ, data, 1));
                    setFill(fillColour);
                } else {
                    setFill(Colours::transparentBlack);
                }

                Path toDraw;
                if (flags & BEZ) {
                    for (int i = 0; i < n; i++) {
                        int const wrapped1 = i % (n - closed);
                        int const wrapped2 = (i + 1) % (n - closed);
                        float const x0 = pix[2 * wrapped1];
                        float const y0 = pix[2 * wrapped1 + 1];
                        float x1 = pix[2 * wrapped2];
                        float y1 = pix[2 * wrapped2 + 1];

                        if (!closed && i == n - 1) {
                            x1 = x0;
                            y1 = y0;
                        }

                        if (i == 0) {
                            toDraw.startNewSubPath(closed ? (x0 + x1) / 2 : x0, closed ? (y0 + y1) / 2 : y0);
                        } else {
                            toDraw.quadraticTo(x0, y0, (x0 + x1) / 2, (y0 + y1) / 2);
                        }
                    }
                } else {
                    toDraw.startNewSubPath(pix[0], pix[1]);
                    for (int i = 1; i < n; i++) {
                        toDraw.lineTo(pix[2 * i], pix[2 * i + 1]);
                    }
                    if (closed) {
                        toDraw.lineTo(pix[0], pix[1]);
                    }
                }

                auto const drawBounds = toDraw.getBounds();

                // tcl/tk will show a dot for a 0px polygon
                // JUCE doesn't do this, so we have to fake it
                if (closed && drawBounds.isEmpty()) {
                    toDraw.clear();
                    toDraw.addEllipse(drawBounds.withSizeKeepingCentre(5, 5));
                    setStrokeThickness(2);
                    setFill(getStrokeFill());
                }

                setPath(toDraw);
            } else {
                post("warning: curves need at least two points to be graphed");
            }
        }
    }
};

class DrawableSymbol final : public DrawableTemplate, public DrawableText
    , public DrawableComponent {

    t_fake_drawnumber* object;
    GlobalMouseListener mouseListener;

    String typeBuffer;
    float mouseDownValue;
    int mouseDownY;
    float fontScale = 1.0f;

public:
    DrawableSymbol(t_scalar* s, t_gobj* obj, t_word* data, t_template* templ, Canvas* cnv, int const x, int const y, t_template* parent = nullptr)
        : DrawableTemplate(s, data, templ, parent, cnv, x, y)
        , DrawableComponent(static_cast<DrawableText&>(*this))
        , object(reinterpret_cast<t_fake_drawnumber*>(obj))
    {
        mouseListener.globalMouseDown = [this](MouseEvent const& e) {
            handleMouseDown(e.getEventRelativeTo(this));
        };
        mouseListener.globalMouseDrag = [this](MouseEvent const& e) {
            handleMouseDrag(e.getEventRelativeTo(this));
        };

        setWantsKeyboardFocus(true);
    }

    bool keyPressed(KeyPress const& key) override
    {
        auto updateValueFromText = [this]() {
            auto newValue = typeBuffer.getFloatValue();
            if (auto s = scalar.get<t_scalar>()) {
                int type, onset;
                t_symbol* arraytype;

                if (!s->sc_template || !template_find_field(templ, object->x_fieldname, &onset, &type, &arraytype) || type != DT_FLOAT) {
                    return;
                }

                ((t_word*)((char*)data + onset))->w_float = newValue;
            }
            canvas->updateDrawables();
        };

        auto const chr = key.getTextCharacter();
        if (key.getKeyCode() == KeyPress::returnKey) {
            typeBuffer = "";
            return true;
        }
        if (key.getKeyCode() == KeyPress::backspaceKey) {
            typeBuffer = typeBuffer.substring(0, typeBuffer.length() - 1);
            updateValueFromText();
            return true;
        }
        if ((chr >= '0' && chr <= '9') || chr == '+' || chr == '-' || chr == '.') {
            typeBuffer += chr;
            updateValueFromText();
            return true;
        }
        return false;
    }

    void focusLost(FocusChangeType cause) override
    {
        typeBuffer = "";
    }

    void render(NVGcontext* nvg) override
    {
        auto const bounds = getBoundingBox().getBoundingBox().toNearestInt();
        NVGScopedState scopedState(nvg);
        nanovg::nvgTranslate(nvg, bounds.getX(), bounds.getY());

        auto& llgc = *canvas->editor->getNanoLLGC();
        Graphics g(llgc);
        auto const textBounds = bounds.withZeroOrigin().toFloat();
        NVGGraphicsContext::ScopedAnchoredDraw anchor(llgc, textBounds);
        g.setFont(Fonts::getDefaultFont(15 * fontScale));
        g.setColour(getColour());
        g.drawText(getText(), textBounds, Justification::centredLeft);
    }

    void handleMouseDown(MouseEvent const& e)
    {
        if (!getLocalBounds().contains(e.getMouseDownPosition()) || !getValue<bool>(canvas->locked) || !canvas->isShowing())
            return;

        grabKeyboardFocus();

        if (auto s = scalar.get<t_scalar>()) {
            int type, onset;
            t_symbol* arraytype;

            if (!s->sc_template || !template_find_field(templ, object->x_fieldname, &onset, &type, &arraytype) || type != DT_FLOAT) {
                return;
            }

            mouseDownY = e.position.y;
            mouseDownValue = ((t_word*)((char*)data + onset))->w_float;
        }
    }

    void handleMouseDrag(MouseEvent const& e)
    {
        if (!getLocalBounds().contains(e.getMouseDownPosition()) || !getValue<bool>(canvas->locked) || !canvas->isShowing())
            return;

        if (auto s = scalar.get<t_scalar>()) {
            int type, onset;
            t_symbol* arraytype;

            if (!s->sc_template || !template_find_field(templ, object->x_fieldname, &onset, &type, &arraytype) || type != DT_FLOAT) {
                return;
            }

            ((t_word*)((char*)data + onset))->w_float = mouseDownValue - (e.position.y - mouseDownY);
        }

        canvas->updateDrawables();
    }

    void update() override
    {
        if (auto s = scalar.get<t_scalar>()) {
            if (!s->sc_template)
                return;

            if (!fielddesc_getfloat(&object->x_vis, templ, data, 0)) {
                setText("");
                return;
            }

            int xloc = 0, yloc = 0;
            if (auto glist = canvas->patch.getPointer()) {
                xloc = xToPixels(baseX + fielddesc_getcoord(reinterpret_cast<t_fielddesc*>(&object->x_xloc), templ, data, 0)) + canvas->canvasOrigin.x;
                yloc = yToPixels(baseY + fielddesc_getcoord(reinterpret_cast<t_fielddesc*>(&object->x_yloc), templ, data, 0)) + canvas->canvasOrigin.y;
            }

            char buf[DRAWNUMBER_BUFSIZE];
            int type, onset;
            t_symbol* arraytype;

            if (!template_find_field(templ, object->x_fieldname, &onset, &type, &arraytype) || type == DT_ARRAY) {
                type = -1;
            }

            if (type < 0)
                buf[0] = 0;
            else {
                strncpy(buf, object->x_label->s_name, DRAWNUMBER_BUFSIZE - 1);
                buf[DRAWNUMBER_BUFSIZE - 1] = 0;
                int const nchars = static_cast<int>(strlen(buf));
                if (type == DT_TEXT) {
                    char* buf2;
                    int size2;
                    binbuf_gettext(((t_word*)((char*)data + onset))->w_binbuf,
                        &buf2, &size2);
                    int const ncopy = size2 > DRAWNUMBER_BUFSIZE - 1 - nchars ? DRAWNUMBER_BUFSIZE - 1 - nchars : size2;
                    memcpy(buf + nchars, buf2, ncopy);
                    buf[nchars + ncopy] = 0;
                    if (nchars + ncopy == DRAWNUMBER_BUFSIZE - 1)
                        strcpy(buf + (DRAWNUMBER_BUFSIZE - 4), "...");
                    t_freebytes(buf2, size2);
                } else {
                    t_atom at;
                    if (type == DT_FLOAT)
                        SETFLOAT(&at, ((t_word*)((char*)data + onset))->w_float);
                    else
                        SETSYMBOL(&at, ((t_word*)((char*)data + onset))->w_symbol);
                    atom_string(&at, buf + nchars, DRAWNUMBER_BUFSIZE - nchars);
                }
            }

            auto const symbolColour = numberToColour(fielddesc_getfloat(&object->x_color, templ, data, 1));
            DrawableText::setColour(symbolColour);
            auto const text = String::fromUTF8(buf);
            fontScale = canvas->getPatchFontScale();
            auto const font = Fonts::getDefaultFont(15 * fontScale);

            setBoundingBox(Parallelogram<float>(Rectangle<float>(xloc, yloc, Fonts::getStringWidth(text, font) + 4.0f, font.getHeight() + 4.0f)));
            if (auto glist = canvas->patch.getPointer()) {
                setFontHeight(sys_hostfontsize(glist_getfont(glist.get()), glist_getzoom(glist.get())));
            }
            setJustification(Justification::topLeft);
            setText(text);
        }
    }
};

class DrawablePlot final : public DrawableTemplate, public DrawablePath
    , public DrawableComponent {

    t_fake_curve* object;
    GlobalMouseListener globalMouseListener;
    OwnedArray<Component> subplots;

public:
    DrawablePlot(t_scalar* s, t_gobj* obj, t_word* data, t_template* templ, Canvas* cnv, int const x, int const y, t_template* parent = nullptr)
        : DrawableTemplate(s, data, templ, parent, cnv, x, y)
        , DrawableComponent(static_cast<DrawablePath&>(*this))
        , object(reinterpret_cast<t_fake_curve*>(obj))
        , globalMouseListener(cnv)
    {

        globalMouseListener.globalMouseDown = [this, cnv](MouseEvent const& e) {
            auto const localPos = e.getEventRelativeTo(this).getMouseDownPosition();
            if (!getLocalBounds().contains(localPos) || !getValue<bool>(canvas->locked) || !canvas->isShowing())
                return;

            if (auto gobj = scalar.get<t_gobj>()) {
                auto* glist = getEditorCanvas();
                auto const pos = e.getPosition() - cnv->canvasOrigin;
                gobj_click(gobj.get(), glist, pos.x, pos.y, e.mods.isShiftDown(), e.mods.isAltDown(), e.getNumberOfClicks() > 1, 1);
                glist->gl_editor->e_xwas = pos.x;
                glist->gl_editor->e_ywas = pos.y;
                mouseWasDown = true;
            }
        };
        globalMouseListener.globalMouseUp = [this, cnv](MouseEvent const& e) {
            mouseWasDown = false;

            auto const localPos = e.getEventRelativeTo(this).getMouseDownPosition();
            if (!getLocalBounds().contains(localPos) || !getValue<bool>(canvas->locked) || !canvas->isShowing())
                return;

            if (auto gobj = scalar.get<t_gobj>()) {
                auto* glist = getEditorCanvas();
                auto const pos = e.getPosition() - cnv->canvasOrigin;
                gobj_click(gobj.get(), glist, pos.x, pos.y, e.mods.isShiftDown(), e.mods.isAltDown(), 0, 0);
                glist->gl_editor->e_xwas = pos.x;
                glist->gl_editor->e_ywas = pos.y;
            }
        };
        globalMouseListener.globalMouseDrag = [this, cnv](MouseEvent const& e) {
            if (!mouseWasDown || !getValue<bool>(canvas->locked) || !canvas->isShowing())
                return;
            if (auto gobj = scalar.get<t_gobj>()) {
                auto* glist = getEditorCanvas();
                auto const pos = e.getPosition() - cnv->canvasOrigin;

                if (glist->gl_editor->e_motionfn) {
                    glist->gl_editor->e_motionfn(&glist->gl_editor->e_grab->g_pd, pos.x - glist->gl_editor->e_xwas, pos.y - glist->gl_editor->e_ywas, 0);
                }

                glist->gl_editor->e_xwas = pos.x;
                glist->gl_editor->e_ywas = pos.y;
            }
        };
        globalMouseListener.globalMouseMove = [this, cnv](MouseEvent const& e) {
            auto const localPos = e.getEventRelativeTo(this).getMouseDownPosition();
            if (!getLocalBounds().contains(localPos) || !getValue<bool>(canvas->locked) || !canvas->isShowing())
                return;

            if (auto gobj = scalar.get<t_gobj>()) {
                auto* glist = getEditorCanvas();
                auto const pos = e.getPosition() - cnv->canvasOrigin;
                gobj_click(gobj.get(), glist, pos.x, pos.y, e.mods.isShiftDown(), e.mods.isAltDown(), 0, 0);
                glist->gl_editor->e_xwas = pos.x;
                glist->gl_editor->e_ywas = pos.y;
            }
        };
    }

    ~DrawablePlot() override
    {
        for (auto* subplot : subplots) {
            canvas->drawables.remove_one(dynamic_cast<NVGComponent*>(subplot));
            canvas->removeChildComponent(subplot);
        }
    }

    void render(NVGcontext* nvg) override
    {
        Path const p = getPath();
        setJUCEPath(nvg, p);

        nanovg::nvgFillColor(nvg, nvgColour(getFill().colour));
        nanovg::nvgFill(nvg);
        nanovg::nvgStrokeWidth(nvg, getStrokeType().getStrokeThickness());
        nanovg::nvgStrokeColor(nvg, nvgColour(getStrokeFill().colour));
        nanovg::nvgStroke(nvg);
    }

    static int readOwnerTemplate(t_fake_plot* x,
        t_word* data, t_template* ownertemplate,
        t_symbol** elemtemplatesymp, t_array** arrayp,
        t_float* linewidthp, t_float* xlocp, t_float* xincp, t_float* ylocp,
        t_float* stylep, t_float* visp, t_float* scalarvisp, t_float* editp,
        t_fake_fielddesc** xfield, t_fake_fielddesc** yfield, t_fake_fielddesc** wfield)
    {
        int arrayonset, type;
        t_symbol* elemtemplatesym;

        /* find the data and verify it's an array */
        if (x->x_data.fd_type != A_ARRAY || !x->x_data.fd_var) {
            pd_error(nullptr, "plot: needs an array field");
            return -1;
        }
        if (!template_find_field(ownertemplate, x->x_data.fd_un.fd_varsym,
                &arrayonset, &type, &elemtemplatesym)) {
            pd_error(nullptr, "plot: %s: no such field", x->x_data.fd_un.fd_varsym->s_name);
            return -1;
        }
        if (type != DT_ARRAY) {
            pd_error(nullptr, "plot: %s: not an array", x->x_data.fd_un.fd_varsym->s_name);
            return -1;
        }
        t_array* array = *(t_array**)((char*)data + arrayonset);
        *linewidthp = fielddesc_getfloat(&x->x_width, ownertemplate, data, 1);
        *xlocp = fielddesc_getfloat(&x->x_xloc, ownertemplate, data, 1);
        *xincp = fielddesc_getfloat(&x->x_xinc, ownertemplate, data, 1);
        *ylocp = fielddesc_getfloat(&x->x_yloc, ownertemplate, data, 1);
        *stylep = fielddesc_getfloat(&x->x_style, ownertemplate, data, 1);
        *visp = fielddesc_getfloat(&x->x_vis, ownertemplate, data, 1);
        *scalarvisp = fielddesc_getfloat(&x->x_scalarvis, ownertemplate, data, 1);
        *editp = fielddesc_getfloat(&x->x_edit, ownertemplate, data, 1);
        *elemtemplatesymp = elemtemplatesym;
        *arrayp = array;
        *xfield = &x->x_xpoints;
        *yfield = &x->x_ypoints;
        *wfield = &x->x_wpoints;
        return 0;
    }

    void update() override
    {
        Path toDraw;
        if (auto s = scalar.get<t_scalar>()) {

            if (!s->sc_template)
                return;

            auto* glist = canvas->patch.getPointer().get();

            auto* x = reinterpret_cast<t_fake_plot*>(object);
            int elemsize, yonset, wonset, xonset, i;
            t_canvas* elemtemplatecanvas;
            t_template* elemtemplate;
            t_symbol* elemtemplatesym;
            t_float linewidth, xloc, xinc, yloc, style,
                vis, scalarvis, edit;
            double xsum;
            t_array* array;
            int nelem;
            char* elem;
            t_fake_fielddesc *xfielddesc, *yfielddesc, *wfielddesc;

            if (!fielddesc_getfloat(&x->x_vis, templ, data, 0)) {
                setPath(Path());
                return;
            }

            /* even if the array is "invisible", if its visibility is
             set by an instance variable you have to explicitly erase it,
             because the flag could earlier have been on when we were getting
             drawn.  Rather than look to try to find out whether we're
             visible we just do the erasure.  At the TK level this should
             cause no action because the tag matches nobody.  LATER we
             might want to optimize this somehow.  Ditto the "vis()" routines
             for other drawing instructions. */

            if (readOwnerTemplate(x, data, templ,
                    &elemtemplatesym, &array, &linewidth, &xloc, &xinc, &yloc, &style,
                    &vis, &scalarvis, &edit, &xfielddesc, &yfielddesc, &wfielddesc)
                || array_getfields(elemtemplatesym, &elemtemplatecanvas,
                    &elemtemplate, &elemsize, reinterpret_cast<t_fielddesc*>(xfielddesc), reinterpret_cast<t_fielddesc*>(yfielddesc), reinterpret_cast<t_fielddesc*>(wfielddesc),
                    &xonset, &yonset, &wonset))
                return;

            nelem = array->a_n;
            elem = array->a_vec;

            if (glist->gl_isgraph)
                linewidth *= glist_getzoom(glist);

            setStrokeThickness(linewidth);

            if (static_cast<int>(style) == PLOTSTYLE_POINTS) {
                t_float minyval = 1e20, maxyval = -1e20;
                int ndrawn = 0;
                Colour colour = numberToColour(fielddesc_getfloat(&x->x_outlinecolor, templ, data, 1));

                setStrokeFill(Colours::transparentBlack);
                setFill(colour);

                for (xsum = baseX + xloc, i = 0; i < nelem; i++) {
                    t_float yval, usexloc;
                    int ixpix, inextx;

                    if (xonset >= 0) {
                        usexloc = baseX + xloc + *(t_float*)(elem + elemsize * i + xonset);
                        ixpix = xToPixels(fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(xfielddesc), usexloc));
                        inextx = ixpix + 2;
                    } else {
                        usexloc = xsum;
                        xsum += xinc;
                        ixpix = xToPixels(fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(xfielddesc), usexloc));
                        inextx = xToPixels(fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(xfielddesc), xsum));
                    }

                    if (yonset >= 0)
                        yval = yloc + *(t_float*)(elem + elemsize * i + yonset);
                    else
                        yval = 0;
                    yval = std::clamp<float>(yval, -1e20, 1e20);
                    if (yval < minyval)
                        minyval = yval;
                    if (yval > maxyval)
                        maxyval = yval;
                    if (i == nelem - 1 || inextx != ixpix) {

                        toDraw.addRectangle(ixpix, yToPixels(baseY + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(yfielddesc), minyval)), inextx, yToPixels(baseY + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(yfielddesc), maxyval)) + linewidth);

                        ndrawn++;
                        minyval = 1e20;
                        maxyval = -1e20;
                    }
                    if (ndrawn > 2000)
                        break;
                }
            } else {
                t_float coordinates[1024 * 2];
                Colour outline = numberToColour(
                    fielddesc_getfloat(&x->x_outlinecolor, templ, data, 1));

                setStrokeFill(outline);
                setFill(Colours::transparentBlack);

                int lastpixel = -1, ndrawn = 0;
                t_float yval = 0, wval = 0, xpix;
                int ixpix = 0;
                // draw the trace

                if (wonset >= 0) {
                    // found "w" field which controls linewidth.  The trace is
                    // a filled polygon with 2n points.

                    setFill(outline);
                    for (i = 0, xsum = xloc; i < nelem; i++) {
                        t_float usexloc;
                        if (xonset >= 0)
                            usexloc = xloc + *(t_float*)(elem + elemsize * i + xonset);
                        else
                            usexloc = xsum, xsum += xinc;
                        if (yonset >= 0)
                            yval = *(t_float*)(elem + elemsize * i + yonset);
                        else
                            yval = 0;
                        yval = std::clamp<float>(yval, -1e20, 1e20);
                        wval = *(t_float*)(elem + elemsize * i + wonset);
                        wval = std::clamp<float>(wval, -1e20, 1e20);
                        xpix = xToPixels(baseX + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(xfielddesc), usexloc));
                        ixpix = xpix + 0.5;
                        if (xonset >= 0 || ixpix != lastpixel) {
                            coordinates[ndrawn * 2 + 0] = ixpix;
                            coordinates[ndrawn * 2 + 1] = yToPixels(baseY + yloc + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(yfielddesc), yval) - fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(wfielddesc), wval));
                            ndrawn++;
                        }
                        lastpixel = ixpix;
                        if (ndrawn * 2 >= std::size(coordinates))
                            goto ouch;
                    }
                    lastpixel = -1;
                    for (i = nelem - 1; i >= 0; i--) {
                        t_float usexloc;
                        if (xonset >= 0)
                            usexloc = xloc + *(t_float*)(elem + elemsize * i + xonset);
                        else
                            xsum -= xinc, usexloc = xsum;
                        if (yonset >= 0)
                            yval = *(t_float*)(elem + elemsize * i + yonset);
                        else
                            yval = 0;
                        yval = std::clamp<float>(yval, -1e20, 1e20);
                        wval = *(t_float*)(elem + elemsize * i + wonset);
                        wval = std::clamp<float>(wval, -1e20, 1e20);
                        xpix = xToPixels(baseX + fielddesc_cvttocoord((t_fielddesc*)xfielddesc, usexloc));
                        ixpix = xpix + 0.5;
                        if (xonset >= 0 || ixpix != lastpixel) {
                            coordinates[ndrawn * 2 + 0] = ixpix;
                            coordinates[ndrawn * 2 + 1] = yToPixels(baseY + yloc + fielddesc_cvttocoord((t_fielddesc*)yfielddesc, yval) + fielddesc_cvttocoord((t_fielddesc*)wfielddesc, wval));
                            ndrawn++;
                        }
                        lastpixel = ixpix;
                        if (ndrawn * 2 >= std::size(coordinates))
                            goto ouch;
                    }

                    // TK will complain if there aren't at least 3 points.
                    // There should be at least two already.
                    if (ndrawn < 4) {
                        coordinates[ndrawn * 2 + 0] = ixpix + 10;
                        coordinates[ndrawn * 2 + 1] = yToPixels(baseY + yloc + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(yfielddesc), yval) - fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(wfielddesc), wval));
                        ndrawn++;

                        coordinates[ndrawn * 2 + 0] = ixpix + 10;
                        coordinates[ndrawn * 2 + 1] = yToPixels(baseY + yloc + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(yfielddesc), yval) + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(wfielddesc), wval));
                        ndrawn++;
                    }
                ouch:

                    if (style == PLOTSTYLE_BEZ) {
                        float startX = coordinates[0] + canvas->canvasOrigin.x;
                        float startY = coordinates[1] + canvas->canvasOrigin.y;

                        toDraw.startNewSubPath(startX, startY);

                        for (int i = 0; i < ndrawn; i++) {
                            float x0 = coordinates[2 * i] + canvas->canvasOrigin.x;
                            float y0 = coordinates[2 * i + 1] + canvas->canvasOrigin.y;

                            float x1, y1;
                            if (i == ndrawn - 1) {
                                x1 = startX;
                                y1 = startY;
                            } else {
                                x1 = coordinates[2 * (i + 1)] + canvas->canvasOrigin.x;
                                y1 = coordinates[2 * (i + 1) + 1] + canvas->canvasOrigin.y;
                            }

                            toDraw.quadraticTo(x0, y0, (x0 + x1) / 2, (y0 + y1) / 2);

                            if (i == ndrawn - 1) {
                                toDraw.quadraticTo((x0 + x1) / 2, (y0 + y1) / 2, x1, y1);
                            }
                        }

                        toDraw.closeSubPath();
                        toDraw = toDraw.createPathWithRoundedCorners(6.0f);
                    } else {
                        toDraw.startNewSubPath(coordinates[0] + canvas->canvasOrigin.x, coordinates[1] + canvas->canvasOrigin.y);
                        for (int i = 1; i < ndrawn; i++) {
                            toDraw.lineTo(coordinates[2 * i] + canvas->canvasOrigin.x, coordinates[2 * i + 1] + canvas->canvasOrigin.y);
                        }
                        toDraw.lineTo(coordinates[0] + canvas->canvasOrigin.x, coordinates[1] + canvas->canvasOrigin.y);
                    }
                } else if (linewidth > 0) {
                    // no "w" field.  If the linewidth is positive, draw a
                    // segmented line with the requested width; otherwise don't
                    // draw the trace at all.
                    for (i = 0, xsum = xloc; i < nelem; i++) {
                        t_float usexloc;
                        if (xonset >= 0)
                            usexloc = xloc + *(t_float*)(elem + elemsize * i + xonset);
                        else
                            usexloc = xsum, xsum += xinc;
                        if (yonset >= 0)
                            yval = *(t_float*)(elem + elemsize * i + yonset);
                        else
                            yval = 0;
                        yval = std::clamp<float>(yval, -1e20, 1e20);

                        xpix = xToPixels(baseX + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(xfielddesc), usexloc));
                        ixpix = xpix + 0.5;
                        if (xonset >= 0 || ixpix != lastpixel) {
                            coordinates[ndrawn * 2 + 0] = ixpix;
                            coordinates[ndrawn * 2 + 1] = yToPixels(baseY + yloc + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(yfielddesc), yval));
                            ndrawn++;
                        }
                        lastpixel = ixpix;
                        if (ndrawn * 2 >= std::size(coordinates))
                            break;
                    }

                    // TK will complain if there aren't at least 2 points...
                    //   Don't know about JUCE though...
                    if (ndrawn == 1) {
                        coordinates[2] = ixpix + 10;
                        coordinates[3] = yToPixels(baseY + yloc + fielddesc_cvttocoord(reinterpret_cast<t_fielddesc*>(yfielddesc), yval));
                        ndrawn = 2;
                    }

                    if (ndrawn) {
                        /*
                         toDraw.startNewSubPath(coordinates[0] + canvas->canvasOrigin.x, coordinates[1] + canvas->canvasOrigin.y);
                         for (int i = 1; i < ndrawn; i++) {
                         toDraw.lineTo(coordinates[2 * i] + canvas->canvasOrigin.x, coordinates[2 * i + 1] + canvas->canvasOrigin.y);
                         } */
                        if (style == PLOTSTYLE_BEZ) {
                            float startX = coordinates[0] + canvas->canvasOrigin.x;
                            float startY = coordinates[1] + canvas->canvasOrigin.y;

                            toDraw.startNewSubPath(startX, startY);

                            for (int i = 0; i < ndrawn; i++) {
                                float x0 = coordinates[2 * i] + canvas->canvasOrigin.x;
                                float y0 = coordinates[2 * i + 1] + canvas->canvasOrigin.y;

                                float x1, y1;
                                if (i == ndrawn - 1) {
                                    x1 = x0;
                                    y1 = y0;
                                } else {
                                    x1 = coordinates[2 * (i + 1)] + canvas->canvasOrigin.x;
                                    y1 = coordinates[2 * (i + 1) + 1] + canvas->canvasOrigin.y;
                                }

                                toDraw.quadraticTo(x0, y0, (x0 + x1) / 2, (y0 + y1) / 2);

                                if (i == ndrawn - 1) {
                                    toDraw.quadraticTo((x0 + x1) / 2, (y0 + y1) / 2, x1, y1);
                                }
                            }

                            toDraw = toDraw.createPathWithRoundedCorners(6.0f);
                        } else {
                            toDraw.startNewSubPath(coordinates[0] + canvas->canvasOrigin.x, coordinates[1] + canvas->canvasOrigin.y);
                            for (int i = 1; i < ndrawn; i++) {
                                toDraw.lineTo(coordinates[2 * i] + canvas->canvasOrigin.x, coordinates[2 * i + 1] + canvas->canvasOrigin.y);
                            }
                        }
                    }
                }
            }
        }

        setPath(toDraw);
        updateSubplots();
    }

    void updateSubplots()
    {
        auto scalarLock = scalar.get<t_scalar>();
        auto* s = scalarLock.get();

        if (!s || !s->sc_template)
            return;

        auto* x = reinterpret_cast<t_fake_plot*>(object);
        int elemsize, yonset, wonset, xonset, i;
        t_canvas* elemtemplatecanvas;
        t_template* elemtemplate;
        t_symbol* elemtemplatesym;
        t_float linewidth, xloc, xinc, yloc, style, yval,
            vis, scalarvis, edit;
        double xsum;
        t_array* array;
        t_fake_fielddesc *xfielddesc, *yfielddesc, *wfielddesc;

        if (readOwnerTemplate(x, data, templ,
                &elemtemplatesym, &array, &linewidth, &xloc, &xinc, &yloc, &style,
                &vis, &scalarvis, &edit, &xfielddesc, &yfielddesc, &wfielddesc)
            || array_getfields(elemtemplatesym, &elemtemplatecanvas,
                &elemtemplate, &elemsize, reinterpret_cast<t_fielddesc*>(xfielddesc), reinterpret_cast<t_fielddesc*>(yfielddesc), reinterpret_cast<t_fielddesc*>(wfielddesc),
                &xonset, &yonset, &wonset))
            return;

        int const nelem = array->a_n;
        auto* elem = array->a_vec;

        SmallArray<Component*> oldDrawables;
        oldDrawables.add_array(subplots);

        auto addOrUpdateSubplot = [this, s, elemtemplate, &oldDrawables](t_gobj* y, t_word* subdata, int const xloc, int const yloc) mutable {
            for (auto* existingPlot : subplots) {
                if (auto* plot = dynamic_cast<DrawableTemplate*>(existingPlot)) {
                    if (plot->data == subdata) {
                        plot->baseX = xloc;
                        plot->baseY = yloc;
                        plot->update();
                        oldDrawables.remove_one(existingPlot);
                        return;
                    }
                }
            }

            auto const name = String::fromUTF8(y->g_pd->c_name->s_name);
            if (name == "drawtext" || name == "drawnumber" || name == "drawsymbol") {
                auto* symbol = new DrawableSymbol(s, y, subdata, elemtemplate, canvas, xloc, yloc, templ);
                subplots.add(symbol);
                canvas->addAndMakeVisible(subplots.getLast());
                canvas->drawables.add(symbol);
            } else if (name == "drawpolygon" || name == "drawcurve" || name == "filledpolygon" || name == "filledcurve") {
                auto* curve = new DrawableCurve(s, y, subdata, elemtemplate, canvas, xloc, yloc, templ);
                subplots.add(curve);
                canvas->addAndMakeVisible(subplots.getLast());
                canvas->drawables.add(curve);
            } else if (name == "plot") {
                auto* plot = new DrawablePlot(s, y, subdata, elemtemplate, canvas, xloc, yloc, templ);
                subplots.add(plot);
                canvas->addAndMakeVisible(subplots.getLast());
                canvas->drawables.add(plot);
            }
        };

        // TODO: do these new subplots need to be re-ordered?
        for (xsum = xloc, i = 0; i < nelem; i++) {
            t_float usexloc;

            if (xonset >= 0)
                usexloc = baseX + xloc + *(t_float*)(elem + elemsize * i + xonset);
            else
                usexloc = baseX + xsum, xsum += xinc;
            if (yonset >= 0)
                yval = *(t_float*)(elem + elemsize * i + yonset);
            else
                yval = 0;
            t_float const useyloc = baseY + yloc + fielddesc_cvttocoord((t_fielddesc*)yfielddesc, yval);
            auto* subdata = (t_word*)(elem + elemsize * i);

            for (auto* y = elemtemplatecanvas->gl_list; y; y = y->g_next) {
                t_parentwidgetbehavior const* wb = pd_getparentwidget(&y->g_pd);
                if (!wb)
                    continue;

                addOrUpdateSubplot(y, subdata, usexloc, useyloc);
            }
        }

        for (auto const* drawable : oldDrawables) {
            subplots.removeObject(drawable);
        }
    }
};

struct ScalarObject final : public ObjectBase {
    OwnedArray<Component> templates;
    SmallArray<void*> drawObjects;

    ScalarObject(pd::WeakReference const& obj, Object* object)
        : ObjectBase(obj, object)
    {
        setInterceptsMouseClicks(false, false);
        updateDrawables();
    }

    // Collects the drawing instructions of a template and of its array element templates
    static void getDrawObjects(t_symbol* templateName, SmallArray<void*>& result)
    {
        auto* templ = template_findbyname(templateName);
        if (!templ)
            return;
        if (auto const* templatecanvas = template_findcanvas(templ)) {
            for (auto* y = templatecanvas->gl_list; y; y = y->g_next) {
                if (pd_getparentwidget(&y->g_pd)) {
                    result.add(y);
                    result.add(y->g_pd);
                }
            }
        }
        for (int i = 0; i < templ->t_n; i++) {
            if (templ->t_vec[i].ds_type == DT_ARRAY)
                getDrawObjects(templ->t_vec[i].ds_arraytemplate, result);
        }
    }

    // The drawables point at the template's drawing instructions, so recreate them when those were replaced
    void createDrawables()
    {
        if (auto scalar = ptr.get<t_scalar>()) {
            SmallArray<void*> current;
            getDrawObjects(scalar->sc_template, current);
            if (current == drawObjects)
                return;
            drawObjects = current;

            int const drawIndex = templates.isEmpty() ? 0 : cnv->drawables.index_of(dynamic_cast<NVGComponent*>(templates.getFirst()));
            for (auto* drawable : templates)
                cnv->drawables.remove_one(dynamic_cast<NVGComponent*>(drawable));
            templates.clear();

            auto* templ = template_findbyname(scalar->sc_template);
            if (!templ)
                return;
            auto const* templatecanvas = template_findcanvas(templ);
            // Saved scalar data may outlive the canvas containing its struct.
            if (!templatecanvas)
                return;
            t_float baseX, baseY;
            scalar_getbasexy(scalar.get(), &baseX, &baseY);
            auto* data = scalar->sc_vec;
            for (auto* y = templatecanvas->gl_list; y; y = y->g_next) {
                t_parentwidgetbehavior const* wb = pd_getparentwidget(&y->g_pd);
                if (!wb)
                    continue;

                auto name = String::fromUTF8(y->g_pd->c_name->s_name);

                if (name == "drawtext" || name == "drawnumber" || name == "drawsymbol") {
                    auto* symbol = templates.add(new DrawableSymbol(scalar.get(), y, data, templ, cnv, static_cast<int>(baseX), static_cast<int>(baseY)));
                    cnv->addAndMakeVisible(symbol);
                    cnv->drawables.add(dynamic_cast<NVGComponent*>(symbol));
                } else if (name == "drawpolygon" || name == "drawcurve" || name == "filledpolygon" || name == "filledcurve") {
                    auto* curve = templates.add(new DrawableCurve(scalar.get(), y, data, templ, cnv, static_cast<int>(baseX), static_cast<int>(baseY)));
                    cnv->addAndMakeVisible(curve);
                    cnv->drawables.add(dynamic_cast<NVGComponent*>(curve));
                } else if (name == "plot") {
                    auto* plot = new DrawablePlot(scalar.get(), y, data, templ, cnv, static_cast<int>(baseX), static_cast<int>(baseY));
                    cnv->addAndMakeVisible(templates.add(plot));
                    cnv->drawables.add(plot);
                }
            }

            // TODO: this is very inefficient!
            for (int i = templates.size() - 1; i >= 0; i--) {
                cnv->drawables.move(cnv->drawables.index_of(dynamic_cast<NVGComponent*>(templates[i])), drawIndex);
            }
        }
    }

    void onConstrainerCreate() override
    {
        int w = 0, h = 0;
        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = cnv->patch.getRawPointer();
            if (!patch)
                return;
            int x, y;
            pd::Interface::getObjectBounds(patch, gobj.get(), &x, &y, &w, &h);
        }
        if (w > 0 && h > 0) {
            constrainer->setSizeLimits(w + 1, h + 1, w + 1, h + 1);
        }
    }

    ~ScalarObject() override
    {
        for (auto* drawable : templates) {
            cnv->drawables.remove_one(dynamic_cast<NVGComponent*>(drawable));
            cnv->removeChildComponent(drawable);
        }
    }

    void updateDrawables() override
    {
        pd->setThis();
        createDrawables();

        for (auto* drawable : templates) {
            dynamic_cast<DrawableTemplate*>(drawable)->triggerAsyncUpdate();
        }
    }

    void render(NVGcontext* nvg) override
    {
    }

    void moved() override
    {
        updateDrawables();
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto scalar = ptr.get<t_scalar>()) {
            auto* patch = cnv->patch.getRawPointer();
            if (!patch)
                return;

            pd::Interface::moveObject(patch, scalar.cast<t_gobj>(), b.getX(), b.getY());
        }
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = cnv->patch.getRawPointer();
            if (!patch)
                return { };

            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, gobj.get(), &x, &y, &w, &h);
            return { x, y, w + 1, h + 1 };
        }

        return { };
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        if (symbol == hash("redraw")) {
            updateDrawables();
        }
    }
};
