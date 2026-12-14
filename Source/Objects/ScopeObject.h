/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class ScopeObject final : public ObjectBase {

    HeapArray<float> x_buffer;
    HeapArray<float> y_buffer;

    Value gridColour = SynchronousValue();
    Value triggerMode = SynchronousValue();
    Value triggerValue = SynchronousValue();
    Value samplesPerPoint = SynchronousValue();
    Value bufferSize = SynchronousValue();
    Value delay = SynchronousValue();
    Value signalRange = SynchronousValue();
    Value primaryColour = SynchronousValue();
    Value secondaryColour = SynchronousValue();
    Value receiveSymbol = SynchronousValue();
    Value sizeProperty = SynchronousValue();
    Value useTheme = SynchronousValue();
    Value transparent = SynchronousValue();
    Value lineWidth = SynchronousValue();
    Value autoFitX = SynchronousValue();
    Value autoFitY = SynchronousValue();
    Value xMultiplier = SynchronousValue();
    Value yMultiplier = SynchronousValue();

    int mode = 0;
    double xMid = 0, xSpan = 2, yMid = 0, ySpan = 2;
    float frequency = 0.0f;
    bool freezeScope = false;
    double nextTraceCheckMs = 0.0, lastTraceMs = 0.0;
    VBlankAttachment refresh { this, [this](double seconds) { updateTrace(seconds * 1000.0); } };

public:
    ScopeObject(pd::WeakReference const& ptr, Object* object)
        : ObjectBase(ptr, object)
    {

        objectParameters.addParamSize(&sizeProperty);
        objectParameters.addParamBool("Use theme", cAppearance, &useTheme, { "No", "Yes" }, 0);
        objectParameters.addParamColourFG(&primaryColour);
        objectParameters.addParamColour("Grid", cAppearance, &gridColour, PlugDataColour::guiObjectInternalOutlineColourId);
        objectParameters.addParamBool("Transparent", cAppearance, &transparent, { "No", "Yes" }, 0);
        objectParameters.addParamColourBG(&secondaryColour);
        objectParameters.addParamInt("Line width", cAppearance, &lineWidth, 1, true, 1, 4);
        objectParameters.addParamBool("Auto-fit X", cGeneral, &autoFitX, { "Off", "On" }, 1);
        objectParameters.addParamFloat("X span", cGeneral, &xMultiplier, 1.0f, true, 0.001);
        objectParameters.addParamBool("Auto-fit Y", cGeneral, &autoFitY, { "Off", "On" }, 1);
        objectParameters.addParamFloat("Y span", cGeneral, &yMultiplier, 1.0f, true, 0.001);
        objectParameters.addParamInt("Samples per point", cGeneral, &samplesPerPoint, 8, true, 2, 8192);
        objectParameters.addParamInt("Buffer size", cGeneral, &bufferSize, 64, true, 8, SCOPE_MAXBUFSIZE);
        objectParameters.addParamCombo("Trigger mode", cGeneral, &triggerMode, { "None", "Up", "Down" }, 1);
        objectParameters.addParamFloat("Trigger value", cGeneral, &triggerValue, 0.0f);
        objectParameters.addParamInt("Rate", cGeneral, &delay, 0, true, 0);
        objectParameters.addParamRange("Signal Range", cGeneral, &signalRange, VarArray { var(-1.0f), var(1.0f) });

        objectParameters.addParamReceiveSymbol(&receiveSymbol);
        objectParameters.disableWhen(&primaryColour, &useTheme);
        objectParameters.disableWhen(&gridColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &transparent);
        objectParameters.enableWhen(&xMultiplier, &autoFitX);
        objectParameters.enableWhen(&yMultiplier, &autoFitY);
        objectParameters.disableWhen(&triggerValue, &triggerMode, 1);

        x_buffer.reserve(SCOPE_MAXBUFSIZE);
        y_buffer.reserve(SCOPE_MAXBUFSIZE);
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());

        if (auto scope = ptr.get<t_fake_scope>()) {
            setParameterExcludingListener(sizeProperty, VarArray { var(scope->x_width), var(scope->x_height) });
        }
    }

    void update() override
    {
        if (auto scope = ptr.get<t_fake_scope>()) {
            triggerMode = scope->x_trigmode + 1;
            triggerValue = scope->x_triglevel;
            bufferSize = scope->x_bufsize;
            delay = scope->x_delay;
            samplesPerPoint = scope->x_period;
            secondaryColour = colourToVar(colourFromSymbol(scope->x_bg));
            primaryColour = colourToVar(colourFromSymbol(scope->x_fg));
            gridColour = colourToVar(colourFromSymbol(scope->x_gg));
            sizeProperty = VarArray { var(scope->x_width), var(scope->x_height) };
            useTheme = scope->x_theme;
            transparent = scope->x_transparent;
            lineWidth = scope->x_linewidth;
            autoFitX = scope->x_autox;
            autoFitY = scope->x_autoy;
            xMultiplier = scope->x_xmult;
            yMultiplier = scope->x_ymult;

            auto rcvSym = String::fromUTF8(scope->x_rcv_raw->s_name);
            if (!scope->x_rcv_set && !scope->x_flag) {
                auto* args = scope->x_obj.te_binbuf;
                rcvSym = getBinbufSymbol(binbuf_getnatom(args) > 12 && binbuf_getvec(args)[12].a_type == A_SYMBOL ? 16 : 22);
            }
            receiveSymbol = rcvSym != "empty" ? rcvSym : "";

            VarArray const arr = { scope->x_min, scope->x_max };
            signalRange = var(arr);
        }

        object->updateIolets();
    }

    static Colour colourFromSymbol(t_symbol const* hex)
    {
        return Colour::fromString(String::fromUTF8(hex->s_name).replace("#", "ff"));
    }

    t_symbol* colourToSymbol(Value& colour) const
    {
        return pd->generateSymbol("#" + getValue<Colour>(colour).toString().substring(2));
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto scope = ptr.get<t_fake_scope>()) {
            auto* patch = cnv->patch.getRawPointer();
            if (!patch)
                return { };

            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, scope.cast<t_gobj>(), &x, &y, &w, &h);

            return { x, y, w + 1, h + 1 };
        }

        return { };
    }

    bool hideInlet() override
    {
        auto const rSymbol = receiveSymbol.toString();
        return rSymbol.isNotEmpty() && rSymbol != "empty";
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto scope = ptr.get<t_fake_scope>()) {
            auto* patch = cnv->patch.getRawPointer();
            if (!patch)
                return;

            pd::Interface::moveObject(patch, scope.cast<t_gobj>(), b.getX(), b.getY());

            scope->x_width = getWidth() - 1;
            scope->x_height = getHeight() - 1;
        }
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();

        auto const b = getLocalBounds().toFloat();

        auto const outlineColour = nvgColour(object->isSelected() ? colours.objectSelectedOutlineColour : colours.objectOutlineColour);
        bool const theme = getValue<bool>(useTheme);
        auto const backgroundColour = getValue<bool>(transparent) ? Colours::transparentBlack : theme ? colours.guiObjectBackgroundColour : getValue<Colour>(secondaryColour);

        nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), nvgColour(backgroundColour), outlineColour, getPlugDataLook(*this).getObjectCornerRadius());

        auto const dx = getWidth() * 0.125f;
        auto const dy = getHeight() * 0.25f;

        nanovg::nvgBeginPath(nvg);
        nanovg::nvgStrokeColor(nvg, nvgColour(theme ? colours.guiObjectInternalOutlineColour : getValue<Colour>(gridColour)));
        nanovg::nvgStrokeWidth(nvg, 1.0f);

        auto xx = dx;
        for (int i = 0; i < 7; i++) {
            nanovg::nvgMoveTo(nvg, xx, 1.0f);
            nanovg::nvgLineTo(nvg, xx, getHeight() - 1.0f);
            xx += dx;
        }

        auto yy = dy;
        for (int i = 0; i < 3; i++) {
            nanovg::nvgMoveTo(nvg, 1.0f, yy);
            nanovg::nvgLineTo(nvg, getWidth() - 1.0f, yy);
            yy += dy;
        }

        nanovg::nvgStroke(nvg);

        NVGScopedState scopedState(nvg);
        nanovg::nvgIntersectScissor(nvg, b.getX() + 1.0f, b.getY() + 1.0f, b.getWidth() - 2.0f, b.getHeight() - 2.0f);
        auto const lineColour = theme ? colours.canvasTextColour : getValue<Colour>(primaryColour);
        if (mode && !x_buffer.empty()) {
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgStrokeColor(nvg, nvgColour(lineColour));
            nanovg::nvgStrokeWidth(nvg, getValue<int>(lineWidth));
            nanovg::nvgLineJoin(nvg, NVG_MITER);
            nanovg::nvgLineCap(nvg, NVG_BUTT);

            // Line ends fall outside the scissor, so the trace runs edge to edge
            float const w = getWidth() + 2.0f, h = getHeight() - 2.0f, dt = 1.0f / std::max<size_t>(1, x_buffer.size() - 1);
            auto const normalise = [](float v, double mid, double span) { return static_cast<float>(std::clamp(0.5 + (v - mid) / span, -1e4, 1e4)); };
            for (size_t i = 0; i < x_buffer.size(); i++) {
                float const amplitude = normalise(mode == 1 ? x_buffer[i] : y_buffer[i], yMid, ySpan), t = dt * i;
                auto const p = mode == 1 ? Point(t, amplitude) : mode == 2 ? Point(amplitude, t) : Point(normalise(x_buffer[i], xMid, xSpan), amplitude);
                (i ? nanovg::nvgLineTo : nanovg::nvgMoveTo)(nvg, p.x * w - 1.0f, (1.0f - p.y) * h + 1.0f);
            }
            nanovg::nvgStroke(nvg);
        }

        auto* nvgContext = cnv->editor->getNanoLLGC();
        auto const font = Fonts::getDefaultFont().withHeight(11);
        if (getValue<bool>(autoFitX) && frequency > 0)
            Fonts::drawText(nvgContext, String(frequency, frequency < 1000 ? 1 : 0) + " Hz", b.reduced(4, 2), font, lineColour, Justification::bottomLeft);

        if (getValue<bool>(autoFitY) && (mode == 1 || mode == 3)) {
            auto const label = [](double v) { // two significant digits, like ELSE
                return String(v, v == 0 ? 0 : std::clamp(1 - static_cast<int>(std::floor(std::log10(std::abs(v)))), 0, 6));
            };
            auto const half = ySpan / (2 * getValue<float>(yMultiplier) * SCOPE_HEADROOM); // the trace's own range
            Fonts::drawText(nvgContext, label(yMid + half), b.reduced(4, 2), font, lineColour, Justification::topRight);
            Fonts::drawText(nvgContext, label(yMid - half), b.reduced(4, 2), font, lineColour, Justification::bottomRight);
        }
    }

    void updateTrace(double const nowMs)
    {
        if (nowMs < nextTraceCheckMs || freezeScope || !isShowing())
            return;

        if (object->iolets.size() == 3)
            object->iolets[2]->setVisible(false);

        {
            ScopedTryLock const lock(pd->audioLock);
            if (!lock.isLocked())
                return;
            auto const* scope = ptr.getRaw<t_fake_scope>();
            if (!scope)
                return;

            bool const autoFit = scope->x_autox && (scope->x_xymode == 1 || scope->x_xymode == 2) && scope->x_freq > 0;
            auto const samples = autoFit ? 0 : scope->x_bufsize * scope->x_period;
            auto const captureMs = scope->x_xymode && scope->x_ksr > 0 ? samples / static_cast<double>(scope->x_ksr) + scope->x_delay : 100.0;
            auto const sampleRate = pd->getSampleRate();
            auto const blockMs = sampleRate > 0.0 ? 1000.0 * pd->AudioProcessor::getBlockSize() / sampleRate : 0.0;
            // ELSE limits auto fit to 25 Hz. Recheck even long captures once a second for configuration changes.
            auto const intervalMs = std::min(1000.0, std::max({ captureMs, blockMs, autoFit ? 40.0 : 0.0 }));
            size_t const size = scope->x_lastbufsize;
            if (size == x_buffer.size() && mode == scope->x_xymode && frequency == scope->x_freq
                && xMid == scope->x_xmid && xSpan == scope->x_xspan && yMid == scope->x_ymid && ySpan == scope->x_yspan
                && std::equal(x_buffer.begin(), x_buffer.end(), scope->x_xbuflast) && std::equal(y_buffer.begin(), y_buffer.end(), scope->x_ybuflast)) {
                // A due trace usually lands a block or so late: poll every frame until it does
                nextTraceCheckMs = nowMs < lastTraceMs + intervalMs + blockMs + 20.0 ? 0.0 : nowMs + intervalMs;
                return;
            }
            lastTraceMs = nowMs;
            nextTraceCheckMs = nowMs + intervalMs;

            x_buffer.resize(size);
            y_buffer.resize(size);
            std::copy_n(scope->x_xbuflast, size, x_buffer.data());
            std::copy_n(scope->x_ybuflast, size, y_buffer.data());
            mode = scope->x_xymode;
            xMid = scope->x_xmid;
            xSpan = scope->x_xspan;
            yMid = scope->x_ymid;
            ySpan = scope->x_yspan;
            frequency = scope->x_freq;
        }

        repaint();
    }

    void mouseDown(MouseEvent const& e) override
    {
        freezeScope = true;
    }

    void mouseUp(MouseEvent const& e) override
    {
        freezeScope = false;
    }

    void propertyChanged(Value& v) override
    {

        if (v.refersToSameSourceAs(sizeProperty)) {
            auto const& arr = *sizeProperty.getValue().getArray();
            auto const* constrainer = getConstrainer();
            auto const width = std::max(static_cast<int>(arr[0]), constrainer->getMinimumWidth());
            auto const height = std::max(static_cast<int>(arr[1]), constrainer->getMinimumHeight());

            setParameterExcludingListener(sizeProperty, VarArray { var(width), var(height) });

            if (auto scope = ptr.get<t_fake_scope>()) {
                scope->x_width = width;
                scope->x_height = height;
            }

            object->updateBounds();
        } else if (v.refersToSameSourceAs(primaryColour)) {
            if (auto scope = ptr.get<t_fake_scope>())
                scope->x_fg = colourToSymbol(primaryColour);
            setUseTheme(false);
        } else if (v.refersToSameSourceAs(secondaryColour)) {
            if (auto scope = ptr.get<t_fake_scope>())
                scope->x_bg = colourToSymbol(secondaryColour);
            setUseTheme(false);
        } else if (v.refersToSameSourceAs(gridColour)) {
            if (auto scope = ptr.get<t_fake_scope>())
                scope->x_gg = colourToSymbol(gridColour);
            setUseTheme(false);
        } else if (v.refersToSameSourceAs(useTheme)) {
            setUseTheme(getValue<bool>(useTheme));
        } else if (v.refersToSameSourceAs(transparent)) {
            if (auto scope = ptr.get<t_fake_scope>())
                scope->x_transparent = getValue<bool>(transparent);
        } else if (v.refersToSameSourceAs(lineWidth)) {
            if (auto scope = ptr.get<t_fake_scope>())
                scope->x_linewidth = std::clamp(getValue<int>(lineWidth), 1, 4);
        } else if (v.refersToSameSourceAs(bufferSize)) {
            bufferSize = std::clamp<int>(getValue<int>(bufferSize), 8, SCOPE_MAXBUFSIZE);

            if (auto scope = ptr.get<t_fake_scope>()) {
                scope->x_bufsize = bufferSize.getValue();
                scope->x_bufphase = 0;
            }

        } else if (v.refersToSameSourceAs(samplesPerPoint)) {
            if (auto scope = ptr.get<t_fake_scope>()) {
                scope->x_period = getValue<int>(v);
            }
        } else if (v.refersToSameSourceAs(signalRange)) {
            auto const min = static_cast<float>(signalRange.getValue().getArray()->getReference(0));
            auto const max = static_cast<float>(signalRange.getValue().getArray()->getReference(1));
            sendMessage("range", { min, max });
        } else if (v.refersToSameSourceAs(delay)) {
            if (auto scope = ptr.get<t_fake_scope>())
                scope->x_delay = getValue<int>(delay);
        } else if (v.refersToSameSourceAs(triggerMode)) {
            if (auto scope = ptr.get<t_fake_scope>())
                scope->x_trigmode = getValue<int>(triggerMode) - 1;
        } else if (v.refersToSameSourceAs(triggerValue)) {
            if (auto scope = ptr.get<t_fake_scope>())
                scope->x_triglevel = getValue<int>(triggerValue);
        } else if (v.refersToSameSourceAs(autoFitX)) {
            sendMessage("autox", { getValue<float>(v) });
        } else if (v.refersToSameSourceAs(autoFitY)) {
            sendMessage("autoy", { getValue<float>(v) });
        } else if (v.refersToSameSourceAs(xMultiplier) || v.refersToSameSourceAs(yMultiplier)) {
            sendMessage(v.refersToSameSourceAs(xMultiplier) ? "xmult" : "ymult", { getValue<float>(v) });
        } else if (v.refersToSameSourceAs(receiveSymbol)) {
            auto const symbol = receiveSymbol.toString();
            sendMessage("receive", { pd->generateSymbol(symbol) });
            object->updateIolets();
        }
        repaint();
    }

    void setUseTheme(bool const theme)
    {
        if (auto scope = ptr.get<t_fake_scope>())
            scope->x_theme = theme;
        setParameterExcludingListener(useTheme, theme);
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("receive"):
        case hash("fgcolor"):
        case hash("bgcolor"):
        case hash("gridcolor"):
        case hash("colors"):
        case hash("theme"):
        case hash("transparent"):
        case hash("linewidth"):
        case hash("auto"):
        case hash("autox"):
        case hash("autoy"):
        case hash("xmult"):
        case hash("ymult"):
        case hash("range"):
        case hash("nsamples"):
        case hash("nlines"):
        case hash("rate"):
        case hash("trigger"):
        case hash("triglevel"): {
            nextTraceCheckMs = 0;
            updateProperties();
            repaint();
            break;
        }
        default:
            break;
        }
    }
};
