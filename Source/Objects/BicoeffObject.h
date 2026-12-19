/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class BicoeffGraph final : public Component
    , public NVGComponent {

    float a0 = 1, a1 = 0, a2 = 0, b1 = 0, b2 = 0, sampleRate = 44100;

    float filterGain = 0.5f;

    float filterWidth, filterCentre;
    float filterX1, filterX2;
    float lastX1, lastX2, lastGain;

    Object* object;

    Point<int> lastDragPosition;
    Path magnitudePath;
    Path fillPath;

public:
    std::function<void(char const*, float, float, float)> graphChangeCallback = [](char const*, float, float, float) { };

    enum FilterType {
        Allpass,
        Lowpass,
        Highpass,
        Bandpass,
        Resonant,
        Bandstop,
        EQ,
        Lowshelf,
        Highshelf
    };

    StringArray filterTypeNames = { "allpass", "lowpass", "highpass", "bandpass", "resonant", "bandstop", "eq", "lowshelf", "highshelf" };

    FilterType filterType = EQ;
    bool transparent = false;
    bool useTheme = false;
    Colour backgroundColour, gridColour, fillColour;

    explicit BicoeffGraph(Object* parent)
        : NVGComponent(this)
        , object(parent)
    {
        filterWidth = 0.2f;
        filterCentre = 0.5f;
        filterX1 = filterCentre - filterWidth / 2.0f;
        filterX2 = filterCentre + filterWidth / 2.0f;

        setSize(300, 300);
        update(false);
    }

    void setFilter(FilterType const type, float const freq, float const q, float const gain)
    {
        filterType = type;
        filterCentre = (12.0f * std::log2(std::max(freq, 0.1f) / 440.0f) + 69.0f - 16.766f) / 120.0f;
        filterWidth = std::log2(1.0f + std::asinh(1.0f / (2.0f * std::max(q, 0.000001f))) * 2.0f / std::log(2.0f)) / 10.0f;
        filterGain = (25.0f - gain) / 50.0f;

        filterX1 = filterCentre - filterWidth / 2.0f;
        filterX2 = filterCentre + filterWidth / 2.0f;

        update(false);
    }

    void setCoefficients(t_fake_bicoeff const* x)
    {
        a0 = x->x_a0;
        a1 = x->x_a1;
        a2 = x->x_a2;
        b1 = x->x_b1;
        b2 = x->x_b2;
        sampleRate = sys_getsr() > 0 ? sys_getsr() : 44100.0f;
    }

    bool canResizefilterAmplitude() const
    {
        return filterType == Highshelf || filterType == Lowshelf || filterType == EQ;
    }

    auto calcMagnitudePhase(float const f) const
    {
        struct MagnitudeAndPhase {
            float magnitude, phase;
        };

        float const x1 = cos(-1.0 * f);
        float const x2 = cos(-2.0 * f);
        float const y1 = sin(-1.0 * f);
        float const y2 = sin(-2.0 * f);

        float const a = a0 + a1 * x1 + a2 * x2;
        float const b = a1 * y1 + a2 * y2;
        float const c = 1.0f - b1 * x1 - b2 * x2;
        float const d = 0.0f - b1 * y1 - b2 * y2;
        float const numerMag = sqrt(a * a + b * b);
        float const numerArg = atan2(b, a);
        float const denomMag = sqrt(c * c + d * d);
        float const denomArg = atan2(d, c);

        float const magnitude = numerMag / denomMag;
        float phase = numerArg - denomArg;

        // convert magnitude to dB scale
        float logMagnitude = std::clamp<float>(20.0f * std::log(magnitude) / std::log(10.0), -25.f, 25.f);

        // scale to pixel range
        float const halfFrameHeight = getHeight() / 2.0;
        logMagnitude = logMagnitude / 25.0 * halfFrameHeight;
        // invert and offset
        logMagnitude = -1.0 * logMagnitude + halfFrameHeight;

        // wrap phase
        if (phase > MathConstants<float>::pi) {
            phase = phase - MathConstants<float>::pi * 2.0;
        } else if (phase < -MathConstants<float>::pi) {
            phase = phase + MathConstants<float>::pi * 2.0;
        }
        // scale phase values to pixels
        float const scaledPhase = halfFrameHeight * (-phase / MathConstants<float>::pi) + halfFrameHeight;

        return MagnitudeAndPhase { logMagnitude, scaledPhase };
    }

    void update(bool sendChageMessage)
    {
        if(sendChageMessage) {
            auto type = StackArray<const char*, 9>{"allpass", "lowpass", "highpass", "bandpass", "resonant", "bandstop", "eq", "lowshelf", "highshelf"}[static_cast<int>(filterType)];
            auto const q = 1.0f / (2.0f * std::sinh(std::log(2.0f) / 2.0f * (std::exp2(std::max(filterWidth, 0.0001f) * 10.0f) - 1.0f)));
            graphChangeCallback(type, mtof(filterCentre * 120.0f + 16.766f), q, 25.0f - filterGain * 50.0f);
        }

        magnitudePath.clear();

        // Pd puts no limit on the width, so limit the number of points
        constexpr int maxPoints = 4096;
        auto const width = getWidth();
        auto const numPoints = std::min(width, maxPoints);

        for (int i = 0; i <= numPoints; i++) {
            auto const x = numPoints > 0 ? static_cast<float>(i) * width / numPoints : 0.0f;
            auto const nn = x / width * 120.0f + 16.766f;
            auto const freq = mtof(nn);
            auto const [magnitude, phase] = calcMagnitudePhase(MathConstants<float>::pi * 2.0f * freq / sampleRate);
            auto const y = filterType == Allpass ? phase : magnitude;

            if (!std::isfinite(y)) {
                continue;
            }

            if (i == 0) {
                magnitudePath.startNewSubPath(x, y);

            } else {
                magnitudePath.lineTo(x, y);
            }
        }

        fillPath = magnitudePath;
        fillPath.lineTo(width, getHeight());
        fillPath.lineTo(0, getHeight());
        fillPath.closeSubPath();

        repaint();
    }

    static float mtof(float const note)
    {
        return 440.0f * std::pow(2.0f, (note - 69.0f) / 12.0f);
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        lastX1 = filterX1;
        lastX2 = filterX2;
        lastGain = filterGain;
        lastDragPosition = e.getPosition();

        repaint();
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (std::abs(e.mouseDownPosition.x - lastX1 * getWidth()) < 5 || std::abs(e.mouseDownPosition.x - lastX2 * getWidth()) < 5) {
            changeBandWidth(e.x, e.y, e.mouseDownPosition.x, e.mouseDownPosition.y);
        } else {
            moveBand(e.x, e.mouseDownPosition.x);
            if (canResizefilterAmplitude())
                moveGain(e.y, e.mouseDownPosition.y);
        }

        auto newPosition = e.getPosition();
        if(lastDragPosition != newPosition) {
            update(true);
            lastDragPosition = newPosition;
        }
    }

    void mouseMove(MouseEvent const& e) override
    {
        if (std::abs(e.x - filterX1 * getWidth()) < 5 || std::abs(e.x - filterX2 * getWidth()) < 5) {
            setMouseCursor(MouseCursor::LeftRightResizeCursor);
        } else {
            setMouseCursor(MouseCursor::NormalCursor);
        }
    }

    void resized() override
    {
        update(false);
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours(*this);

        auto const b = getLocalBounds();
        auto const background = transparent ? nanovg::nvgRGBA(0, 0, 0, 0) : nvgColour(useTheme ? colours.guiObjectBackgroundColour : backgroundColour);
        auto const selectedOutlineColour = nvgColour(colours.objectSelectedOutlineColour);
        auto const outlineColour = nvgColour(colours.objectOutlineColour);

        nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), background, object->isSelected() ? selectedOutlineColour : outlineColour, getPlugDataLook(*this).getObjectCornerRadius());

        if (!useTheme) {
            setJUCEPath(nvg, fillPath);
            nanovg::nvgFillColor(nvg, nvgColour(fillColour));
            nanovg::nvgFill(nvg);
        }

        nanovg::nvgStrokeColor(nvg, nvgColour(useTheme ? colours.guiObjectInternalOutlineColour : gridColour));
        nanovg::nvgBeginPath(nvg);
        nanovg::nvgMoveTo(nvg, filterX1 * getWidth(), 0.0f);
        nanovg::nvgLineTo(nvg, filterX1 * getWidth(), getHeight());
        nanovg::nvgStroke(nvg);

        nanovg::nvgBeginPath(nvg);
        nanovg::nvgMoveTo(nvg, filterX2 * getWidth(), 0.0f);
        nanovg::nvgLineTo(nvg, filterX2 * getWidth(), getHeight());
        nanovg::nvgStroke(nvg);

        nanovg::nvgBeginPath(nvg);
        nanovg::nvgMoveTo(nvg, 0.0f, getHeight() / 2.0f);
        nanovg::nvgLineTo(nvg, getWidth(), getHeight() / 2.0f);
        nanovg::nvgStroke(nvg);

        nanovg::nvgStrokeWidth(nvg, 1.0f);
        nanovg::nvgLineStyle(nvg, NVG_BUTT);
        setJUCEPath(nvg, magnitudePath);
        nanovg::nvgStrokeColor(nvg, nvgColour(colours.canvasTextColour));
        nanovg::nvgStroke(nvg);
    }

    void changeBandWidth(float const x, float const y, float const previousX, float const previousY)
    {
        auto const dx = (x - previousX) / getWidth();
        auto const halfWidth = std::clamp((lastX2 - lastX1) / 2.0f + (previousX / getWidth() < filterCentre ? -dx : dx), 0.0f, 0.15f);

        filterX1 = filterCentre - halfWidth;
        filterX2 = filterCentre + halfWidth;
        filterWidth = filterX2 - filterX1;

        moveGain(y, previousY);
    }

    void moveBand(float const x, float const previousX)
    {
        float const dx = (x - previousX) / getWidth();

        float const x1 = lastX1 + dx;
        float const x2 = lastX2 + dx;

        if (x1 < 0.0f) {
            filterX1 = 0;
            filterX2 = filterWidth;
        } else if (x2 >= 1.0f) {
            filterX1 = 1.0f - filterWidth;
            filterX2 = 1.0f;
        } else {
            filterX1 = x1;
            filterX2 = x2;
        }

        filterWidth = filterX2 - filterX1;
        filterCentre = filterX1 + filterWidth / 2.0f;
    }

    void moveGain(float const y, float const previousY)
    {
        float const dy = (y - previousY) / getHeight();
        filterGain = std::clamp<float>(lastGain + dy, 0.0f, 1.0f);
    }
};

class BicoeffObject final : public ObjectBase {

    BicoeffGraph graph;
    Value sizeProperty = SynchronousValue();
    Value filterType = SynchronousValue();
    Value saveState = SynchronousValue();
    Value loadbang = SynchronousValue();
    Value transparent = SynchronousValue();
    Value useTheme = SynchronousValue();
    Value primaryColour = SynchronousValue();
    Value secondaryColour = SynchronousValue();
    Value gridColour = SynchronousValue();

public:
    BicoeffObject(pd::WeakReference const& obj, Object* parent)
        : ObjectBase(obj, parent)
        , graph(parent)
    {
        addAndMakeVisible(graph);

        graph.graphChangeCallback = [this](SmallString type, float freq, float q, float gain) {
            if (graph.canResizefilterAmplitude())
                sendMessage(type, { freq, q, gain });
            else
                sendMessage(type, { freq, q });

            if (auto bicoeff = ptr.get<t_fake_bicoeff>())
                graph.setCoefficients(bicoeff.get());
        };

        objectParameters.addParamSize(&sizeProperty);
        objectParameters.addParamCombo("Type", cGeneral, &filterType, { "Allpass", "Lowpass", "Highpass", "Bandpass", "Resonant", "Bandstop", "EQ", "Lowshelf", "Highshelf" }, 7);
        objectParameters.addParamBool("Save state", cGeneral, &saveState, { "No", "Yes" }, 0);
        objectParameters.addParamBool("Loadbang", cGeneral, &loadbang, { "No", "Yes" }, 1);
        objectParameters.addParamBool("Use theme", cAppearance, &useTheme, { "No", "Yes" }, 0);
        objectParameters.addParamColourFG(&primaryColour);
        objectParameters.addParamColour("Grid", cAppearance, &gridColour, PlugDataColour::guiObjectInternalOutlineColourId);
        objectParameters.addParamBool("Transparent", cAppearance, &transparent, { "No", "Yes" }, 0);
        objectParameters.addParamColourBG(&secondaryColour);
        objectParameters.disableWhen(&primaryColour, &useTheme);
        objectParameters.disableWhen(&gridColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &transparent);
    }

    static Colour colourFromSymbol(t_symbol const* hex)
    {
        return Colour::fromString(String::fromUTF8(hex->s_name).replace("#", "ff"));
    }

    t_symbol* colourToSymbol(Value& colour) const
    {
        return pd->generateSymbol("#" + getValue<Colour>(colour).toString().substring(2));
    }

    void updateColours()
    {
        graph.useTheme = getValue<bool>(useTheme);
        graph.fillColour = getValue<Colour>(primaryColour);
        graph.gridColour = getValue<Colour>(gridColour);
        graph.backgroundColour = getValue<Colour>(secondaryColour);
        graph.repaint();
    }

    void setUseTheme(bool const theme)
    {
        if (auto bicoeff = ptr.get<t_fake_bicoeff>())
            bicoeff->x_theme = theme;
        setParameterExcludingListener(useTheme, theme);
        updateColours();
    }

    void resized() override
    {
        graph.setBounds(getLocalBounds());
    }

    void render(NVGcontext* nvg) override
    {
        graph.render(nvg);
    }

    void update() override
    {
        if (auto gobj = ptr.get<t_gobj>()) {

            auto* patch = object->cnv->patch.getRawPointer();

            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, gobj.get(), &x, &y, &w, &h);

            sizeProperty = VarArray { var(w), var(h) };
        }

        if (auto bicoeff = ptr.get<t_fake_bicoeff>()) {
            saveState = bicoeff->x_savestate;
            loadbang = bicoeff->x_lb;
            transparent = bicoeff->x_transparent;
            useTheme = bicoeff->x_theme;
            primaryColour = colourToVar(colourFromSymbol(bicoeff->x_fg));
            gridColour = colourToVar(colourFromSymbol(bicoeff->x_gg));
            secondaryColour = colourToVar(colourFromSymbol(bicoeff->x_bg));
            updateColours();
            graph.transparent = bicoeff->x_transparent;
            auto const type = graph.filterTypeNames.indexOf(bicoeff->x_type->s_name);
            if (type >= 0)
                filterType = type + 1;
            graph.setCoefficients(bicoeff.get());
            graph.setFilter(type >= 0 ? static_cast<BicoeffGraph::FilterType>(type) : graph.filterType, bicoeff->x_cf, bicoeff->x_q_s, bicoeff->x_g);
        }
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());

        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = object->cnv->patch.getRawPointer();

            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, gobj.get(), &x, &y, &w, &h);

            setParameterExcludingListener(sizeProperty, VarArray { var(w), var(h) });
        }
    }

    void propertyChanged(Value& v) override
    {
        if (v.refersToSameSourceAs(sizeProperty)) {
            auto const& arr = *sizeProperty.getValue().getArray();
            auto const* constrainer = getConstrainer();
            auto const width = std::max(static_cast<int>(arr[0]), constrainer->getMinimumWidth());
            auto const height = std::max(static_cast<int>(arr[1]), constrainer->getMinimumHeight());

            setParameterExcludingListener(sizeProperty, VarArray { var(width), var(height) });
            sendMessage("dim", { static_cast<float>(width), static_cast<float>(height) });

            object->updateBounds();
        } else if (v.refersToSameSourceAs(filterType)) {
            auto const type = std::clamp(getValue<int>(filterType) - 1, 0, graph.filterTypeNames.size() - 1);
            sendMessage(graph.filterTypeNames[type].toRawUTF8());
            updateProperties();
        } else if (v.refersToSameSourceAs(saveState)) {
            if (auto bicoeff = ptr.get<t_fake_bicoeff>())
                bicoeff->x_savestate = getValue<bool>(saveState);
        } else if (v.refersToSameSourceAs(loadbang)) {
            if (auto bicoeff = ptr.get<t_fake_bicoeff>())
                bicoeff->x_lb = getValue<bool>(loadbang);
        } else if (v.refersToSameSourceAs(primaryColour)) {
            if (auto bicoeff = ptr.get<t_fake_bicoeff>())
                bicoeff->x_fg = colourToSymbol(primaryColour);
            setUseTheme(false);
        } else if (v.refersToSameSourceAs(gridColour)) {
            if (auto bicoeff = ptr.get<t_fake_bicoeff>())
                bicoeff->x_gg = colourToSymbol(gridColour);
            setUseTheme(false);
        } else if (v.refersToSameSourceAs(secondaryColour)) {
            if (auto bicoeff = ptr.get<t_fake_bicoeff>())
                bicoeff->x_bg = colourToSymbol(secondaryColour);
            setUseTheme(false);
        } else if (v.refersToSameSourceAs(useTheme)) {
            setUseTheme(getValue<bool>(useTheme));
        } else if (v.refersToSameSourceAs(transparent)) {
            if (auto bicoeff = ptr.get<t_fake_bicoeff>())
                bicoeff->x_transparent = getValue<bool>(transparent);
            graph.transparent = getValue<bool>(transparent);
            repaint();
        }
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = object->cnv->patch.getRawPointer();

            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, gobj.get(), &x, &y, &w, &h);
            return { x, y, w + 1, h + 1 };
        }

        return { };
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = object->cnv->patch.getRawPointer();
            pd::Interface::moveObject(patch, gobj.get(), b.getX(), b.getY());
            sendMessage("dim", { static_cast<float>(b.getWidth()) - 1, static_cast<float>(b.getHeight()) - 1 });
        }
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("allpass"):
        case hash("lowpass"):
        case hash("highpass"):
        case hash("bandpass"):
        case hash("bandstop"):
        case hash("resonant"):
        case hash("eq"):
        case hash("lowshelf"):
        case hash("highshelf"):
        case hash("savestate"):
        case hash("fgcolor"):
        case hash("bgcolor"):
        case hash("gridcolor"):
        case hash("colors"):
        case hash("theme"):
        case hash("transparent"): {
            updateProperties();
            break;
        }
        default:
            break;
        }
    }
};
