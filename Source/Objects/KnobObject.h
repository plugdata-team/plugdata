/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

#include "TclColours.h"
#include "Components/PropertiesPanel.h"

extern "C" {
void knob_get_snd(void* x);
void knob_get_rcv(void* x);
t_float knob_getfval(void* x);
t_float knob_getpos(void* x, t_floatarg fval);
void knob_mouse_hover(void* x, int h);
}

class Knob final : public Component
    , public NVGComponent {

    Colour fgColour;
    Colour arcColour;

    bool drawArc : 1 = true;
    bool jumpOnClick : 1 = false;
    bool isCircular : 1 = false;
    bool isInfinite : 1 = false;
    bool readOnly : 1 = false;
    int numberOfTicks = 0;
    int loopCount = 0;
    float lastAngle = 0.0f;
    float arcStart = 63.5f;

    float value = 0.0f; // Default knob value
    float mouseDragSensitivity = 200.f;
    float originalValue = 0.0f;
    float arcBegin = 3.927, arcEnd = 8.639;
    float interval = 0.0f;

public:
    std::function<void()> onDragStart, onDragEnd;
    std::function<void()> onValueChange;

    Knob()
        : NVGComponent(this)
    {
    }

    ~Knob() override = default;

    void drawTicks(NVGcontext* nvg, Rectangle<float> const knobBounds, float const startAngle, float const endAngle, float const tickWidth) const
    {
        auto const centre = knobBounds.getCentre();
        auto const radius = knobBounds.getWidth() * 0.5f * 1.05f;

        // Ticks less than half a pixel apart are indistinguishable
        auto const maxTicks = static_cast<int>(std::clamp(radius * std::abs(endAngle - startAngle) * 2.0f, 2.0f, 65536.0f));
        auto const tickCount = std::min(numberOfTicks, maxTicks);

        // Calculate the angle between each tick
        float const angleIncrement = (endAngle - startAngle) / static_cast<float>(jmax(tickCount, 2) - 1);

        // Position each tick around the larger circle
        float const tickRadius = tickWidth * 0.33f;
        for (int i = 0; i < tickCount; ++i) {
            float const angle = startAngle + i * angleIncrement;
            float const x = centre.getX() + radius * std::cos(angle);
            float const y = centre.getY() + radius * std::sin(angle);

            // Draw the tick at this position
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgCircle(nvg, x, y, tickRadius);
            nanovg::nvgFillColor(nvg, nvgColour(fgColour));
            nanovg::nvgFill(nvg);
        }
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown() || readOnly)
            return;

        loopCount = 0;
        float const arcRange = arcEnd - arcBegin;
        float arcMid = std::fmod(arcBegin + arcRange * 0.5f - MathConstants<float>::pi, MathConstants<float>::twoPi);
        if (arcMid < -MathConstants<float>::pi)
            arcMid += MathConstants<float>::twoPi;

        float lastA = arcBegin + std::fmod(getValue(), 1.0f) * arcRange;
        while (lastA < arcMid)
            lastA += MathConstants<float>::twoPi;
        lastAngle = lastA;

        constexpr auto normalSensitivity = 250;
        constexpr auto highSensitivity = normalSensitivity * 10;

        mouseDragSensitivity = ModifierKeys::getCurrentModifiersRealtime().isShiftDown() ? highSensitivity : normalSensitivity;

        originalValue = getValue();
        if (jumpOnClick)
            mouseDrag(e);

        onDragStart();
        onValueChange();
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown() || readOnly)
            return;

        bool const jumpMouseDownEvent = jumpOnClick && !e.mouseWasDraggedSinceMouseDown();
        float newValue;

        if (isCircular || jumpMouseDownEvent) {
            float const dx = e.position.x - getLocalBounds().getCentreX();
            float const dy = e.position.y - getLocalBounds().getCentreY();
            float angle = std::atan2(dx, -dy);

            float const arcRange = arcEnd - arcBegin;

            float arcMid = std::fmod(arcBegin + arcRange * 0.5f - MathConstants<float>::pi, MathConstants<float>::twoPi);
            if (arcMid < -MathConstants<float>::pi)
                arcMid += MathConstants<float>::twoPi;

            angle = std::fmod(angle - arcMid, MathConstants<float>::twoPi);
            if (angle < 0)
                angle += MathConstants<float>::twoPi;
            angle += arcMid;

            newValue = (std::clamp(angle, arcBegin, arcEnd) - arcBegin) / arcRange;

            if (isCircular && isInfinite) {
                // Count the turns when the angle crosses the seam
                float const diff = angle - lastAngle;
                if (diff < -MathConstants<float>::pi) {
                    loopCount++;
                } else if (diff > MathConstants<float>::pi) {
                    loopCount--;
                }
                newValue += loopCount;
            }
            lastAngle = angle;

            if (interval > 0.0f)
                newValue = std::round(newValue / interval) * interval;

            if (jumpMouseDownEvent)
                originalValue = newValue;
        } else {
            float const delta = e.getDistanceFromDragStartY() - e.getDistanceFromDragStartX();
            newValue = originalValue - delta / mouseDragSensitivity;
            newValue = std::round(newValue / interval) * interval;
            newValue = std::clamp(newValue, 0.0f, 1.0f);
        }

        bool const valueChanged = !approximatelyEqual(newValue, value);
        setValue(newValue);
        if (valueChanged)
            onValueChange();
    }

    void mouseUp(MouseEvent const& e) override
    {
        mouseDragSensitivity = 250;
        onDragEnd();
    }

    void showArc(bool const show)
    {
        drawArc = show;
        repaint();
    }

    void setArcStart(float const newArcStart)
    {
        arcStart = newArcStart;
    }

    void render(NVGcontext* nvg) override
    {
        auto const bounds = getLocalBounds().toFloat().reduced(getWidth() * 0.14f);

        auto const lineThickness = std::max(bounds.getWidth() * 0.09f, 1.5f);

        auto sliderPosProportional = getValue();
        if (isInfinite) {
            sliderPosProportional -= std::numeric_limits<float>::epsilon();
            sliderPosProportional = sliderPosProportional - std::floor(sliderPosProportional);
        }

        auto startAngle = arcBegin - MathConstants<float>::pi * 0.5f;
        auto const endAngle = arcEnd - MathConstants<float>::pi * 0.5f;

        auto const angle = jmap<float>(sliderPosProportional, startAngle, endAngle);
        auto const centre = jmap<double>(arcStart, startAngle, endAngle);

        startAngle = std::clamp<float>(startAngle, endAngle - MathConstants<float>::twoPi, endAngle + MathConstants<float>::twoPi);

        if (drawArc) {
            auto const arcBounds = bounds.reduced(lineThickness);
            auto const arcRadius = arcBounds.getWidth() * 0.5;
            auto const arcWidth = (arcRadius - lineThickness) / arcRadius;

            nanovg::nvgBeginPath(nvg);
            nanovg::nvgArc(nvg, bounds.getCentreX(), bounds.getCentreY(), arcRadius, startAngle, endAngle, NVG_HOLE);
            nanovg::nvgStrokeWidth(nvg, arcWidth * lineThickness);
            nanovg::nvgStrokeColor(nvg, nvgColour(arcColour));
            nanovg::nvgStroke(nvg);

            nanovg::nvgBeginPath(nvg);
            if (centre < angle) {
                nanovg::nvgArc(nvg, bounds.getCentreX(), bounds.getCentreY(), arcRadius, centre, angle, NVG_HOLE);
            } else {
                nanovg::nvgArc(nvg, bounds.getCentreX(), bounds.getCentreY(), arcRadius, angle, centre, NVG_HOLE);
            }
            nanovg::nvgStrokeColor(nvg, nvgColour(fgColour));
            nanovg::nvgStrokeWidth(nvg, arcWidth * lineThickness);
            nanovg::nvgStroke(nvg);
        }

        float const wiperX = bounds.getCentreX() + bounds.getWidth() * 0.4f * std::cos(angle);
        float const wiperY = bounds.getCentreY() + bounds.getWidth() * 0.4f * std::sin(angle);

        // draw wiper
        nanovg::nvgBeginPath(nvg);
        nanovg::nvgMoveTo(nvg, bounds.getCentreX(), bounds.getCentreY()); // Adjust parameters as needed
        nanovg::nvgLineTo(nvg, wiperX, wiperY);                           // Adjust parameters as needed
        nanovg::nvgStrokeWidth(nvg, lineThickness);
        nanovg::nvgStrokeColor(nvg, nvgColour(fgColour));
        nanovg::nvgLineCap(nvg, NVG_ROUND);
        nanovg::nvgStroke(nvg);

        drawTicks(nvg, bounds, startAngle, endAngle, lineThickness);
    }

    void setFgColour(Colour const newFgColour)
    {
        fgColour = newFgColour;
        repaint();
    }

    Colour getFgColour() const { return fgColour; }

    void setArcColour(Colour const newOutlineColour)
    {
        arcColour = newOutlineColour;
        repaint();
    }

    void setNumberOfTicks(int const steps)
    {
        numberOfTicks = steps;
        repaint();
    }

    float getValue() const { return value; }

    void setValue(float const newValue)
    {
        value = newValue;
        repaint();
    }

    void setRotaryParameters(float const start, float const end)
    {
        arcBegin = start;
        arcEnd = end;
    }

    void setJumpOnClick(bool const snap)
    {
        jumpOnClick = snap;
    }

    void setInterval(float const newInterval)
    {
        interval = newInterval;
    }

    void setCircular(bool const newCircular)
    {
        isCircular = newCircular;
    }

    void setInfinite(bool const newInfinite)
    {
        isInfinite = newInfinite;
    }

    void setReadOnly(bool const newReadOnly)
    {
        readOnly = newReadOnly;
    }
};

class KnobObject final : public ObjectBase {

    Knob knob;

    Value min = SynchronousValue(0.0f);
    Value max = SynchronousValue(0.0f);

    Value initialValue = SynchronousValue();
    Value defaultValue = SynchronousValue();
    Value saveState = SynchronousValue();
    Value loadbang = SynchronousValue();
    Value circular = SynchronousValue();
    Value showTicks = SynchronousValue();
    Value steps = SynchronousValue();
    Value angularRange = SynchronousValue();
    Value angularOffset = SynchronousValue();
    Value discrete = SynchronousValue();
    Value square = SynchronousValue();
    Value showArc = SynchronousValue();
    Value exponential = SynchronousValue();
    Value logMode = SynchronousValue();
    Value primaryColour = SynchronousValue();
    Value secondaryColour = SynchronousValue();
    Value arcColour = SynchronousValue();
    Value sendSymbol = SynchronousValue();
    Value receiveSymbol = SynchronousValue();
    Value arcStart = SynchronousValue();
    Value readOnly = SynchronousValue();
    Value jumpOnClick = SynchronousValue();
    Value parameterName = SynchronousValue();
    Value variableName = SynchronousValue();

    Value showNumber = SynchronousValue();
    Value numberSize = SynchronousValue();
    Value numberPosition = SynchronousValue();

    Value sizeProperty = SynchronousValue();
    Value transparent = SynchronousValue();
    Value useTheme = SynchronousValue();

    NVGcolor bgCol, arcCol;

    String typeBuffer;

    bool locked;
    int expectedFocus = -1;
    float wheelSteps = 0.0f;

public:
    KnobObject(pd::WeakReference const& obj, Object* object)
        : ObjectBase(obj, object)
    {
        addAndMakeVisible(knob);

        knob.onDragStart = [this] {
            startEdition();
            float const val = knob.getValue();
            setValue(val, false);
        };

        knob.onValueChange = [this] {
            float const val = knob.getValue();
            setValue(val, true);
        };

        knob.onDragEnd = [this] {
            stopEdition();
        };

        knob.addMouseListener(this, false);
        setWantsKeyboardFocus(true);

        locked = ::getValue<bool>(object->locked);

        objectParameters.addParamSize(&sizeProperty, true);
        objectParameters.addParamFloat("Minimum", cGeneral, &min, 0.0f);
        objectParameters.addParamFloat("Maximum", cGeneral, &max, 127.0f);
        objectParameters.addParamFloat("Default value", cGeneral, &defaultValue, 0.0f);
        objectParameters.addParamBool("Save state", cGeneral, &saveState, { "No", "Yes" }, 0);
        objectParameters.addParamFloat("Initial value", cGeneral, &initialValue, 0.0f);
        objectParameters.addParamBool("Loadbang", cGeneral, &loadbang, { "No", "Yes" }, 1);
        objectParameters.addParamInt("Angular range", cGeneral, &angularRange, 320, true, 0, 360);
        objectParameters.addParamInt("Angular offset", cGeneral, &angularOffset, 0, true, 0, 360);
        objectParameters.addParamFloat("Arc start", cGeneral, &arcStart, 0.0f);
        objectParameters.addParamCombo("Log mode", cGeneral, &logMode, { "Linear", "Logarithmic", "Exponential" }, 0);
        objectParameters.addParamFloat("Exp factor", cGeneral, &exponential, 0.0f);
        objectParameters.addParamBool("Discrete", cGeneral, &discrete, { "No", "Yes" }, 0);
        objectParameters.addParamBool("Show ticks", cGeneral, &showTicks, { "No", "Yes" }, 0);
        objectParameters.addParamInt("Steps", cGeneral, &steps, 0, true, 0);
        objectParameters.addParamCombo("Circular drag", cGeneral, &circular, { "No", "Loop", "Infinite" }, 0);
        objectParameters.addParamBool("Read only", cGeneral, &readOnly, { "No", "Yes" }, 0);
        objectParameters.addParamBool("Jump on click", cGeneral, &jumpOnClick, { "No", "Yes" }, 0);

        objectParameters.addParamReceiveSymbol(&receiveSymbol);
        objectParameters.addParamSendSymbol(&sendSymbol);
        objectParameters.addParamString("Variable", cGeneral, &variableName, "");
        objectParameters.addParamString("Parameter", cGeneral, &parameterName, "");

        objectParameters.addParamCombo("Show number", cLabel, &showNumber, { "Never", "Always", "When active", "When typing", "When hovering" }, 0);
        objectParameters.addParamInt("Size", cLabel, &numberSize, 12, true, 8);
        objectParameters.addParamRangeInt("Position", cLabel, &numberPosition, { 0, -15 });

        objectParameters.addParamBool("Use theme", cAppearance, &useTheme, { "No", "Yes" }, 0);
        objectParameters.addParamColourFG(&primaryColour);
        objectParameters.addParamColour("Arc", cAppearance, &arcColour, PlugDataColour::guiObjectInternalOutlineColourId);
        objectParameters.addParamBool("Transparent", cAppearance, &transparent, { "No", "Yes" }, 0);
        objectParameters.addParamColourBG(&secondaryColour);

        objectParameters.addParamBool("Square", cAppearance, &square, { "No", "Yes" }, 1);
        objectParameters.addParamBool("Show arc", cAppearance, &showArc, { "No", "Yes" }, 1);
        objectParameters.disableWhen(&initialValue, &saveState);
        objectParameters.enableWhen(&arcStart, &showArc);
        objectParameters.disableWhen(&numberSize, &showNumber, 1);
        objectParameters.disableWhen(&numberPosition, &showNumber, 1);
        objectParameters.enableWhen(&exponential, &logMode, 3);
        objectParameters.disableWhen(&jumpOnClick, &readOnly);
        objectParameters.disableWhen(&primaryColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &useTheme);
        objectParameters.disableWhen(&arcColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &transparent);
    }

    void onConstrainerCreate() override
    {
        constrainer->setFixedAspectRatio(1.0f);
        constrainer->setMinimumSize(17, 17);
    }

    ResizeDirection getAllowedResizeDirections() const override
    {
        return DiagonalOnly;
    }

    bool canReceiveMouseEvent(int const x, int const y) override
    {
        if (!locked)
            return true;

        if (::getValue<bool>(readOnly))
            return false;

        if (square.getValue())
            return true;

        // If knob is circular limit hit test to circle, and expand more if there are ticks around the knob
        auto const hitPoint = getLocalPoint(object, Point<float>(x, y));
        auto const centre = getLocalBounds().toFloat().getCentre();
        auto const knobRadius = getWidth() * 0.45f;
        auto const knobRadiusWithTicks = knobRadius + getWidth() * 0.06f;
        if (centre.getDistanceFrom(hitPoint) < (steps.getValue() ? knobRadiusWithTicks : knobRadius)) {
            return true;
        }

        return false;
    }

    bool isTransparent() override
    {
        return !::getValue<bool>(square);
    }

    bool keyPressed(KeyPress const& key) override
    {
        if (!locked)
            return false;

        if (key.getKeyCode() == KeyPress::upKey || key.getKeyCode() == KeyPress::rightKey) {
            sendMessage("inc");
            return true;
        }
        if (key.getKeyCode() == KeyPress::downKey || key.getKeyCode() == KeyPress::leftKey) {
            sendMessage("dec");
            return true;
        }
        if (key.getKeyCode() == KeyPress::tabKey) {
            sendToSuffix("-tab");
            return true;
        }
        if (key.getKeyCode() == KeyPress::escapeKey) {
            cnv->grabKeyboardFocus();
            return true;
        }
        if (key.getKeyCode() == KeyPress::backspaceKey) {
            typeBuffer = typeBuffer.substring(0, typeBuffer.length() - 1);
            sendToSuffix("-typing", pd->generateSymbol(typeBuffer));
            updateLabel();
            return true;
        }
        if (key.getKeyCode() == KeyPress::returnKey) {
            auto const value = typeBuffer.isEmpty() ? getScaledValue() : typeBuffer.getFloatValue();
            typeBuffer = "";
            // An "-enter" receiver gets the value instead of the knob
            if (!sendToSuffix("-enter", value))
                sendMessage("float", { value });
            updateLabel();
            return true;
        }
        auto const chr = key.getTextCharacter();
        if ((chr >= '0' && chr <= '9') || chr == '+' || chr == '-' || chr == '.') {
            typeBuffer += chr;
            sendToSuffix("-typing", pd->generateSymbol(typeBuffer));
            updateLabel();
            return true;
        }

        return false;
    }

    // ELSE sends these from the Tk mouse and key handlers that plugdata replaces
    bool sendToSuffix(String const& suffix, std::optional<pd::Atom> const& value = std::nullopt)
    {
        bool sent = false;
        if (auto knb = ptr.get<t_fake_knob>()) {
            for (auto const* name : { knb->x_var, knb->x_snd }) {
                if (!name || name == gensym("empty") || !*name->s_name)
                    continue;
                auto const* receiver = gensym((String::fromUTF8(name->s_name) + suffix).toRawUTF8());
                if (!receiver->s_thing)
                    continue;
                sent = true;
                if (!value) {
                    // ELSE only bangs the first name that has a receiver
                    pd_bang(receiver->s_thing);
                    break;
                }
                if (value->isFloat())
                    pd_float(receiver->s_thing, value->getFloat());
                else
                    pd_symbol(receiver->s_thing, value->getSymbol());
            }
        }
        return sent;
    }

    void updateArcStart()
    {
        float pos = 0.0f;
        if (auto knb = ptr.get<t_fake_knob>())
            pos = knob_getpos(knb.get(), knb->x_arcstart);

        knob.setArcStart(std::isfinite(pos) ? pos : 0.0f);
        knob.repaint();
    }

    void update() override
    {
        knob.setValue(getValue());

        if (auto knb = ptr.get<t_fake_knob>()) {
            initialValue = knb->x_load;
            defaultValue = knb->x_default;
            saveState = knb->x_savestate;
            loadbang = knb->x_lb;
            steps = knb->x_steps;
            showTicks = knb->x_ticks;
            angularRange = knb->x_angle_range;
            angularOffset = knb->x_angle_offset;
            discrete = knb->x_discrete;
            circular = knb->x_circular + 1;
            showArc = knb->x_arc;
            exponential = knb->x_exp;
            logMode = knb->x_expmode + 1;
            primaryColour = colourToVar(getForegroundColour());
            secondaryColour = colourToVar(getBackgroundColour());
            transparent = knb->x_transparent;
            useTheme = knb->x_theme;
            arcColour = colourToVar(getArcColour());
            square = knb->x_square;
            sizeProperty = knb->x_size;
            arcStart = knb->x_arcstart;
            numberSize = knb->n_size;
            readOnly = knb->x_readonly;
            jumpOnClick = knb->x_jump;

            showNumber = knb->x_number_mode + 1;
            numberPosition = VarArray(knb->x_xpos, knb->x_ypos);
            auto varName = knb->x_var_raw ? String::fromUTF8(knb->x_var_raw->s_name) : String("");
            if (varName == "empty")
                varName = "";
            variableName = varName;

            auto paramName = knb->x_param ? String::fromUTF8(knb->x_param->s_name) : String("");
            if (paramName == "empty")
                paramName = "";
            parameterName = paramName;
        }

        min = getMinimum();
        max = getMaximum();
        updateRange();

        sendSymbol = getSendSymbol();
        receiveSymbol = getReceiveSymbol();

        updateRotaryParameters();

        updateArcStart();
        knob.setCircular(::getValue<int>(circular) >= 2);
        knob.setInfinite(::getValue<int>(circular) >= 3);
        knob.showArc(::getValue<bool>(showArc));
        knob.setJumpOnClick(::getValue<bool>(jumpOnClick));
        knob.setReadOnly(::getValue<bool>(readOnly));

        updateColours();
        object->updateIolets();
    }

    bool hideInlet() override
    {
        return hasReceiveSymbol();
    }

    bool hideOutlet() override
    {
        return hasSendSymbol();
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());

        if (auto knob = ptr.get<t_fake_knob>()) {
            setParameterExcludingListener(sizeProperty, var(knob->x_size));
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

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto knb = ptr.get<t_fake_knob>()) {
            knb->x_obj.te_xpix = b.getX();
            knb->x_obj.te_ypix = b.getY();
            knb->x_size = b.getWidth() - 1;
        }
    }
    void updateRange()
    {
        auto const numTicks = std::max(::getValue<int>(steps), 2) - 1;
        auto const interval = ::getValue<bool>(discrete) ? 1.0 / numTicks : std::numeric_limits<double>::epsilon();
        if (::getValue<float>(min) == ::getValue<float>(max)) {
            max = ::getValue<float>(max) + 0.001f;
        }

        knob.setInterval(interval);
        auto clampedValue = std::clamp(knob.getValue(), 0.0f, 1.0f);
        if (!std::isfinite(clampedValue))
            clampedValue = 0.0f;
        if (clampedValue != getValue()) {
            setValue(clampedValue, false);
        }
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("float"):
        case hash("list"):
        case hash("set"):
        case hash("reload"):
        case hash("inc"):
        case hash("dec"):
        case hash("shift"): {
            knob.setValue(getValue());
            updateLabel();
            break;
        }
        case hash("range"): {
            if (atoms.size() >= 2 && atoms[0].isFloat() && atoms[1].isFloat()) {
                setParameterExcludingListener(min, getMinimum());
                setParameterExcludingListener(max, getMaximum());
                if (auto knb = ptr.get<t_fake_knob>()) {
                    setParameterExcludingListener(arcStart, knb->x_arcstart);
                    setParameterExcludingListener(defaultValue, knb->x_default);
                    setParameterExcludingListener(initialValue, knb->x_load);
                }
                updateRange();
                updateArcStart();
                knob.setValue(getValue());
                updateLabel();
            }
            break;
        }
        case hash("angle"):
        case hash("offset"): {
            if (auto knb = ptr.get<t_fake_knob>()) {
                setParameterExcludingListener(angularRange, knb->x_angle_range);
                setParameterExcludingListener(angularOffset, knb->x_angle_offset);
            }
            updateRotaryParameters();
            break;
        }
        case hash("arc"): {
            if (atoms.size() > 0 && atoms[0].isFloat()) {
                setParameterExcludingListener(showArc, atoms[0].getFloat());
                knob.showArc(atoms[0].getFloat());
            }
            break;
        }
        case hash("start"): {
            if (atoms.size() > 0 && atoms[0].isFloat()) {
                setParameterExcludingListener(arcStart, atoms[0].getFloat());
                updateArcStart();
            }
            break;
        }
        case hash("discrete"): {
            if (atoms.size() > 0 && atoms[0].isFloat()) {
                setParameterExcludingListener(discrete, atoms[0].getFloat());
                updateRange();
            }
            break;
        }
        case hash("circular"): {
            if (auto knb = ptr.get<t_fake_knob>())
                setParameterExcludingListener(circular, knb->x_circular + 1);
            knob.setCircular(::getValue<int>(circular) >= 2);
            knob.setInfinite(::getValue<int>(circular) >= 3);
            break;
        }
        case hash("send"): {
            if (atoms.size() >= 1 && !atoms[0].isSymbol())
                break;
            setParameterExcludingListener(sendSymbol, atoms.empty() ? String() : atoms[0].toString());
            object->updateIolets();
            break;
        }
        case hash("receive"): {
            if (atoms.size() >= 1 && !atoms[0].isSymbol())
                break;
            setParameterExcludingListener(receiveSymbol, atoms.empty() ? String() : atoms[0].toString());
            object->updateIolets();
            break;
        }
        case hash("fgcolor"):
        case hash("bgcolor"):
        case hash("arccolor"):
        case hash("colors"):
        case hash("theme"): {
            setParameterExcludingListener(primaryColour, colourToVar(getForegroundColour()));
            setParameterExcludingListener(secondaryColour, colourToVar(getBackgroundColour()));
            setParameterExcludingListener(arcColour, colourToVar(getArcColour()));
            if (auto knb = ptr.get<t_fake_knob>())
                setParameterExcludingListener(useTheme, knb->x_theme);
            updateColours();
            break;
        }
        case hash("init"):
        case hash("load"): {
            if (auto knb = ptr.get<t_fake_knob>()) {
                setParameterExcludingListener(initialValue, knb->x_load);
                knob.setValue(getValue());
            }
            break;
        }
        case hash("default"):
        case hash("savestate"): {
            if (auto knb = ptr.get<t_fake_knob>()) {
                setParameterExcludingListener(defaultValue, knb->x_default);
                setParameterExcludingListener(saveState, knb->x_savestate);
            }
            break;
        }
        case hash("lb"): {
            if (atoms.size() > 0 && atoms[0].isFloat())
                setParameterExcludingListener(loadbang, atoms[0].getFloat());
            break;
        }
        case hash("square"): {
            if (atoms.size() > 0 && atoms[0].isFloat()) {
                setParameterExcludingListener(square, atoms[0].getFloat());
                repaint();
            }
            break;
        }
        case hash("readonly"): {
            if (atoms.size() > 0 && atoms[0].isFloat()) {
                setParameterExcludingListener(readOnly, atoms[0].getFloat());
                knob.setReadOnly(atoms[0].getFloat());
            }
            break;
        }
        case hash("number"): {
            if (auto knb = ptr.get<t_fake_knob>())
                setParameterExcludingListener(showNumber, knb->x_number_mode + 1);
            updateLabel();
            break;
        }
        case hash("numbersize"): {
            if (auto knb = ptr.get<t_fake_knob>())
                setParameterExcludingListener(numberSize, knb->n_size);
            updateLabel();
            break;
        }
        case hash("numberpos"): {
            if (atoms.size() > 1 && atoms[0].isFloat() && atoms[1].isFloat()) {
                setParameterExcludingListener(numberPosition, VarArray { atoms[0].getFloat(), atoms[1].getFloat() });
                updateLabel();
            }
            break;
        }
        case hash("active"): {
            if (atoms.size() >= 1 && atoms[0].isFloat()) {
                // knob_active() sends -active itself, and doesn't deactivate other knobs
                bool const active = atoms[0].getFloat() != 0.0f;
                if (active != hasKeyboardFocus(true))
                    expectedFocus = active;
                if (active)
                    grabKeyboardFocus();
                else if (hasKeyboardFocus(true))
                    cnv->grabKeyboardFocus();
            }
            break;
        }
        case hash("jump"): {
            if (atoms.size() >= 1 && atoms[0].isFloat()) {
                setParameterExcludingListener(jumpOnClick, atoms[0].getFloat());
                knob.setJumpOnClick(atoms[0].getFloat());
            }
            break;
        }
        case hash("arcstart"): {
            if (auto knb = ptr.get<t_fake_knob>())
                setParameterExcludingListener(arcStart, knb->x_arcstart);
            updateArcStart();
            break;
        }
        case hash("var"): {
            if (atoms.empty() || atoms[0].isSymbol()) {
                auto sym = atoms.empty() ? String() : atoms[0].toString();
                if (sym == "empty")
                    sym = "";
                setParameterExcludingListener(variableName, sym);
            }
            break;
        }
        case hash("param"): {
            if (atoms.empty() || atoms[0].isSymbol()) {
                auto sym = atoms.empty() ? String() : atoms[0].toString();
                if (sym == "empty")
                    sym = "";
                setParameterExcludingListener(parameterName, sym);
            }
            break;
        }
        case hash("exp"):
        case hash("log"): {
            if (auto knb = ptr.get<t_fake_knob>()) {
                setParameterExcludingListener(exponential, knb->x_exp);
                setParameterExcludingListener(logMode, knb->x_expmode + 1);
            }
            knob.setValue(getValue());
            updateArcStart();
            break;
        }
        case hash("ticks"):
        case hash("steps"): {
            if (auto knb = ptr.get<t_fake_knob>()) {
                setParameterExcludingListener(showTicks, knb->x_ticks);
                setParameterExcludingListener(steps, knb->x_steps);
            }
            updateRotaryParameters();
            updateRange();
            break;
        }
        case hash("transparent"): {
            if (atoms.size() > 0 && atoms[0].isFloat()) {
                setParameterExcludingListener(transparent, atoms[0].getFloat());
                repaint();
            }
            break;
        }
        default:
            break;
        }
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();

        auto const b = getLocalBounds().toFloat();

        auto const background = ::getValue<bool>(transparent) ? nanovg::nvgRGBA(0, 0, 0, 0) : bgCol;
        bool const active = false; // locked && hasKeyboardFocus(true);
        if (::getValue<bool>(square)) {
            bool const selected = object->isSelected() && !cnv->isGraph;
            auto const outlineColour = nvgColour(selected || active ? colours.objectSelectedOutlineColour : colours.objectOutlineColour);
            auto const lineThickness = std::max(b.getWidth() * 0.03f, 1.0f);

            nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), background, outlineColour, getPlugDataLook(*this).getObjectCornerRadius());

            if (!::getValue<bool>(showArc)) {
                nanovg::nvgBeginPath(nvg);
                nanovg::nvgStrokeWidth(nvg, lineThickness);
                nanovg::nvgStrokeColor(nvg, arcCol);
                nanovg::nvgCircle(nvg, b.getCentreX(), b.getCentreY(), b.getWidth() / 2.7f);
                nanovg::nvgStroke(nvg);
            }

            knob.render(nvg);
        } else {
            auto circleBounds = getLocalBounds().toFloat().reduced(getWidth() * 0.13f);
            auto const lineThickness = std::max(circleBounds.getWidth() * 0.07f, 1.5f);
            circleBounds = circleBounds.reduced(lineThickness - 0.5f);

            NVGScopedState state(nvg);
            float constexpr scaleFactor = 1.3f;
            auto const originalCentre = circleBounds.getCentre();
            float const scaleOffsetX = originalCentre.x * (1.0f - scaleFactor);
            float const scaleOffsetY = originalCentre.y * (1.0f - scaleFactor);

            nanovg::nvgTranslate(nvg, scaleOffsetX, scaleOffsetY);
            nanovg::nvgScale(nvg, scaleFactor, scaleFactor);

            nanovg::nvgFillColor(nvg, background);
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgCircle(nvg, circleBounds.getCentreX(), circleBounds.getCentreY(), circleBounds.getWidth() / 2.0f);
            nanovg::nvgFill(nvg);

            nanovg::nvgStrokeColor(nvg, nvgColour(active ? colours.objectSelectedOutlineColour : colours.objectOutlineColour));
            nanovg::nvgStrokeWidth(nvg, 1.0f);
            nanovg::nvgStroke(nvg);

            knob.render(nvg);
        }
    }

    void resized() override
    {
        knob.setBounds(getLocalBounds());
    }

    bool hasSendSymbol() const
    {
        return !getSendSymbol().isEmpty();
    }

    bool hasReceiveSymbol() const
    {
        return !getReceiveSymbol().isEmpty();
    }

    static String rawName(t_symbol const* raw)
    {
        auto const name = raw && raw->s_name ? String::fromUTF8(raw->s_name) : String();
        return name == "empty" ? String() : name.replace("\\ ", " ");
    }

    String getSendSymbol() const
    {
        if (auto knb = ptr.get<t_fake_knob>()) {
            knob_get_snd(knb.get()); // get unexpanded send symbol from binbuf
            return rawName(knb->x_snd_raw);
        }

        return "";
    }

    String getReceiveSymbol() const
    {
        if (auto knb = ptr.get<t_fake_knob>()) {
            knob_get_rcv(knb.get()); // get unexpanded receive symbol from binbuf
            return rawName(knb->x_rcv_raw);
        }

        return "";
    }

    void updateLabel() override
    {
        ObjectLabel* label = nullptr;
        if (labels.isEmpty()) {
            label = labels.add(new ObjectLabel());
            object->cnv->addChildComponent(label);
        } else {
            label = labels[0];
        }

        auto const* position = numberPosition.getValue().getArray();
        if (!position || position->size() < 2)
            return;

        // ELSE shows fewer decimals for larger numbers
        auto const number = getScaledValue();
        auto const magnitude = std::abs(number);
        auto const numberText = magnitude < 1000 ? String(number, magnitude < 10 ? 3 : magnitude < 100 ? 2 : 1) : String(static_cast<int64>(number));
        auto const text = typeBuffer.isEmpty() ? numberText : typeBuffer + "|";

        auto const height = ::getValue<int>(numberSize) + 2;
        auto const font = Font(FontOptions(height));
        auto const width = CachedFontStringWidth::get()->calculateSingleLineWidth(font, text);
        auto const x = object->getX() + Object::margin + static_cast<int>((*position)[0]);
        auto const y = object->getY() + Object::margin + static_cast<int>((*position)[1]);
        label->setFont(font);
        label->setBounds(x, y, width, height);
        label->setLabelColour(knob.getFgColour());
        label->setText(text, dontSendNotification);

        bool const active = locked && hasKeyboardFocus(true);
        auto const mode = ::getValue<int>(showNumber);
        label->setVisible(mode == 2 || (mode == 3 && active) || (mode == 4 && typeBuffer.isNotEmpty()) || (mode == 5 && locked && isMouseOverOrDragging(true)));
    }

    void mouseEnter(MouseEvent const& e) override
    {
        updateLabel();

        if (locked) {
            if (auto knob = ptr.get<t_fake_knob>()) {
                knob->x_edit = 0;
                knob_mouse_hover(knob.get(), 1);
            }
        }
    }

    void mouseExit(MouseEvent const& e) override
    {
        updateLabel();

        if (locked) {
            if (auto knob = ptr.get<void>()) {
                knob_mouse_hover(knob.get(), 0);
            }
        }
    }

    void mouseWheelMove(MouseEvent const& e, MouseWheelDetails const& wheel) override
    {
        // Like in ELSE, the wheel only moves a knob that has keyboard focus
        if (e.eventComponent != this || !locked || !hasKeyboardFocus(true)) {
            ObjectBase::mouseWheelMove(e, wheel);
            return;
        }

        // Counted in arrow key steps, a discrete knob moves one tick at a time
        auto const delta = std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? -wheel.deltaX : wheel.deltaY;
        wheelSteps += delta * (wheel.isReversed ? -16.0f : 16.0f);
        auto const steps = std::trunc(wheelSteps);
        wheelSteps -= steps;
        if (steps != 0.0f)
            sendMessage("shift", { ::getValue<bool>(discrete) ? std::clamp(steps, -1.0f, 1.0f) : steps });
    }

    void mouseUp(MouseEvent const& e) override
    {
        if (e.mods.isCommandDown()) {
            sendMessage(e.mods.isShiftDown() ? SmallString("forget") : SmallString("learn"));
        }
    }

    Colour getBackgroundColour() const
    {
        if (auto knob = ptr.get<t_fake_knob>()) {
            auto const bg = String::fromUTF8(knob->x_bg->s_name);
            return convertTclColour(bg);
        }

        return Colour();
    }

    Colour getForegroundColour() const
    {
        if (auto knob = ptr.get<t_fake_knob>()) {
            auto const fg = String::fromUTF8(knob->x_fg->s_name);
            return convertTclColour(fg);
        }

        return Colour();
    }

    Colour getArcColour() const
    {
        if (auto knob = ptr.get<t_fake_knob>()) {
            auto const mg = String::fromUTF8(knob->x_mg->s_name);
            return convertTclColour(mg);
        }

        return Colour();
    }

    static Colour convertTclColour(String const& colourStr)
    {
        if (tclColours.count(colourStr)) {
            return tclColours[colourStr];
        }

        return Colour::fromString(colourStr.replace("#", "ff"));
    }

    float getValue() const
    {
        if (auto knb = ptr.get<t_fake_knob>()) {
            return knb->x_pos;
        }

        return 0.0f;
    }

    float getScaledValue() const
    {
        if (auto knb = ptr.get<t_fake_knob>()) {
            return knb->x_fval;
        }

        return 0.0f;
    }

    float getMinimum() const
    {
        if (auto knb = ptr.get<t_fake_knob>()) {
            return knb->x_lower;
        }

        return 0.0f;
    }

    float getMaximum() const
    {
        if (auto knb = ptr.get<t_fake_knob>()) {
            return knb->x_upper;
        }

        return 127.0f;
    }

    void mouseDoubleClick(MouseEvent const& e) override
    {
        sendMessage("reset");
        knob.setValue(getValue());
    }

    void updateRotaryParameters()
    {
        float startRad, endRad;
        int numTicks;
        if (auto knb = ptr.get<t_fake_knob>()) {
            startRad = degreesToRadians<float>(knb->x_arcstart_angle) + MathConstants<float>::twoPi;
            endRad = degreesToRadians<float>(knb->x_end_angle) + MathConstants<float>::twoPi;
            numTicks = knb->x_ticks ? std::max(knb->x_steps, 0) : 0;
        } else {
            return;
        }

        knob.setRotaryParameters(startRad, endRad);
        knob.setNumberOfTicks(numTicks);
        knob.repaint();
    }

    void updateColours()
    {
        auto const& colours = getThemeColours();
        bool const theme = ::getValue<bool>(useTheme);
        auto const arc = theme ? colours.guiObjectInternalOutlineColour : ::getValue<Colour>(arcColour);
        knob.setFgColour(theme ? colours.canvasTextColour : ::getValue<Colour>(primaryColour));
        knob.setArcColour(arc);
        arcCol = nvgColour(arc);
        bgCol = nvgColour(theme ? colours.guiObjectBackgroundColour : ::getValue<Colour>(secondaryColour));
        updateLabel();
        repaint();
    }

    void setUseTheme(bool const theme)
    {
        if (auto knb = ptr.get<t_fake_knob>())
            knb->x_theme = theme;
        setParameterExcludingListener(useTheme, theme);
        updateColours();
    }

    void lookAndFeelChanged() override
    {
        updateColours();
    }

    float clipArcStart(float const newArcStart, float const min, float const max)
    {
        auto const clampedValue = min >= max ? min : std::clamp<float>(newArcStart, min, max);
        setParameterExcludingListener(arcStart, clampedValue);
        return clampedValue;
    }
    void propertyChanged(Value& value) override
    {
        if (value.refersToSameSourceAs(sizeProperty)) {
            auto const* constrainer = getConstrainer();
            auto const size = std::max(::getValue<int>(sizeProperty), constrainer->getMinimumWidth());
            setParameterExcludingListener(sizeProperty, size);
            if (auto knob = ptr.get<t_fake_knob>())
                knob->x_size = size;

            object->updateBounds();
            knob.setValue(getValue());
            updateLabel();
        } else if (value.refersToSameSourceAs(min) || value.refersToSameSourceAs(max)) {
            sendMessage("range", { ::getValue<float>(min), ::getValue<float>(max) });
            knob.setValue(getValue());
            updateRange();
            updateArcStart();
            updateLabel();
        } else if (value.refersToSameSourceAs(initialValue)) {
            updateArcStart();
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_load = ::getValue<float>(initialValue);
        } else if (value.refersToSameSourceAs(defaultValue)) {
            if (auto knb = ptr.get<t_fake_knob>()) {
                auto const [lo, hi] = std::minmax(knb->x_lower, knb->x_upper);
                knb->x_default = std::clamp<double>(::getValue<float>(defaultValue), lo, hi);
                setParameterExcludingListener(defaultValue, knb->x_default);
            }
        } else if (value.refersToSameSourceAs(saveState)) {
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_savestate = ::getValue<bool>(saveState);
        } else if (value.refersToSameSourceAs(loadbang)) {
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_lb = ::getValue<bool>(loadbang);
        } else if (value.refersToSameSourceAs(circular)) {
            auto const mode = ::getValue<int>(circular);
            knob.setCircular(mode >= 2);
            knob.setInfinite(mode >= 3);
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_circular = mode - 1;
        } else if (value.refersToSameSourceAs(showTicks)) {
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_ticks = ::getValue<int>(showTicks);
            updateRotaryParameters();
        } else if (value.refersToSameSourceAs(steps)) {
            steps = jmax(::getValue<int>(steps), 0);
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_steps = ::getValue<int>(steps);
            updateRotaryParameters();
            updateRange();
        } else if (value.refersToSameSourceAs(angularRange)) {
            sendMessage("angle", { pd::Atom(::getValue<int>(angularRange)) });
            updateRotaryParameters();
        } else if (value.refersToSameSourceAs(angularOffset)) {
            sendMessage("offset", { pd::Atom(::getValue<int>(angularOffset)) });
            updateRotaryParameters();
        } else if (value.refersToSameSourceAs(showArc)) {
            bool const arc = ::getValue<bool>(showArc);
            knob.showArc(arc);
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_arc = arc;
        } else if (value.refersToSameSourceAs(discrete)) {
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_discrete = ::getValue<bool>(discrete);
            updateRange();
        } else if (value.refersToSameSourceAs(square)) {
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_square = ::getValue<bool>(square);
            repaint();
        } else if (value.refersToSameSourceAs(exponential) || value.refersToSameSourceAs(logMode)) {
            if (auto knb = ptr.get<t_fake_knob>()) {
                auto const exp = ::getValue<float>(exponential);
                knb->x_expmode = ::getValue<int>(logMode) - 1;
                knb->x_log = knb->x_expmode == 1;
                // Log mode keeps the factor. An exponent of 1 is linear, and would be saved as log mode
                if (!knb->x_log)
                    knb->x_exp = knb->x_expmode == 2 && std::abs(exp) != 1.0f ? exp : 0.0f;
                knb->x_pos = knob_getpos(knb.get(), knb->x_fval);
            }
            knob.setValue(getValue());
            updateArcStart();
        } else if (value.refersToSameSourceAs(sendSymbol)) {
            sendMessage("send", { pd::Atom(pd->generateSymbol(sendSymbol.toString())) });
            object->updateIolets();
        } else if (value.refersToSameSourceAs(receiveSymbol)) {
            sendMessage("receive", { pd::Atom(pd->generateSymbol(receiveSymbol.toString())) });
            object->updateIolets();
        } else if (value.refersToSameSourceAs(primaryColour) || value.refersToSameSourceAs(secondaryColour) || value.refersToSameSourceAs(arcColour)) {
            auto* colour = pd->generateSymbol("#" + ::getValue<Colour>(value).toString().substring(2));
            if (auto knb = ptr.get<t_fake_knob>())
                (value.refersToSameSourceAs(primaryColour) ? knb->x_fg : value.refersToSameSourceAs(secondaryColour) ? knb->x_bg : knb->x_mg) = colour;
            setUseTheme(false);
        } else if (value.refersToSameSourceAs(arcStart)) {
            auto const arcStartLimited = clipArcStart(::getValue<float>(arcStart), ::getValue<float>(min), ::getValue<float>(max));
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_arcstart = arcStartLimited;
            updateArcStart();
            repaint();
        } else if (value.refersToSameSourceAs(useTheme)) {
            setUseTheme(::getValue<bool>(useTheme));
        } else if (value.refersToSameSourceAs(readOnly)) {
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_readonly = ::getValue<bool>(readOnly);
            knob.setReadOnly(::getValue<bool>(readOnly));
        } else if (value.refersToSameSourceAs(jumpOnClick)) {
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_jump = ::getValue<bool>(jumpOnClick);
            knob.setJumpOnClick(::getValue<bool>(jumpOnClick));
        } else if (value.refersToSameSourceAs(parameterName)) {
            if (auto knb = ptr.get<t_fake_knob>()) {
                if (parameterName.toString().isEmpty()) {
                    knb->x_param = pd->generateSymbol("empty");
                } else {
                    knb->x_param = pd->generateSymbol(parameterName.toString());
                }
            }
        } else if (value.refersToSameSourceAs(variableName)) {
            if (auto knb = ptr.get<t_fake_knob>()) {
                auto* s = pd->generateSymbol(variableName.toString());

                if (s == gensym(""))
                    s = gensym("empty");
                t_symbol* var = s == gensym("empty") ? gensym("") : canvas_realizedollar(knb->x_glist, s);
                if (var != knb->x_var) {
                    knb->x_var_set = 1;
                    knb->x_var_raw = s;
                    knb->x_var = var;
                }
            }
        } else if (value.refersToSameSourceAs(showNumber)) {
            if (auto knb = ptr.get<t_fake_knob>())
                knb->x_number_mode = ::getValue<int>(showNumber) - 1;
            updateLabel();
        } else if (value.refersToSameSourceAs(numberSize)) {
            if (auto knb = ptr.get<t_fake_knob>())
                knb->n_size = ::getValue<int>(numberSize);
            updateLabel();
        } else if (value.refersToSameSourceAs(numberPosition)) {
            auto const position = numberPosition.getValue();
            auto const* arr = position.getArray();
            if (auto knb = ptr.get<t_fake_knob>(); knb && arr && arr->size() >= 2) {
                knb->x_xpos = static_cast<int>((*arr)[0]);
                knb->x_ypos = static_cast<int>((*arr)[1]);
            }
            updateLabel();
        } else if (value.refersToSameSourceAs(transparent)) {
            if (auto knb = ptr.get<t_fake_knob>()) {
                knb->x_transparent = ::getValue<bool>(transparent);
            }
            repaint();
        }
    }

    void focusGained(FocusChangeType cause) override
    {
        // Its object still offers a read-only knob the focus on a click, ELSE only activates one by message
        if (cause == focusChangedByMouseClick && ::getValue<bool>(readOnly)) {
            expectedFocus = 0;
            cnv->grabKeyboardFocus();
            return;
        }
        if (locked && std::exchange(expectedFocus, -1) != 1)
            sendToSuffix("-active", 1.0f);
        updateLabel();
        repaint();
    }

    void focusLost(FocusChangeType cause) override
    {
        typeBuffer = "";
        // ELSE moves the knob on every arrow key while this is set
        if (auto knb = ptr.get<t_fake_knob>())
            knb->x_clicked = 0;
        if (locked && std::exchange(expectedFocus, -1) != 0)
            sendToSuffix("-active", 0.0f);
        updateLabel();
        repaint();
    }

    void lock(bool const isLocked) override
    {
        ObjectBase::lock(isLocked);
        locked = isLocked;
        expectedFocus = -1;
        updateLabel();
        repaint();
    }

    void setValue(float const pos, bool const sendNotification)
    {
        float fval = 0.0f;
        if (auto knb = ptr.get<t_fake_knob>()) {
            knb->x_pos = pos;
            fval = knob_getfval(knb.get());
            knb->x_fval = fval;
        }

        if (sendNotification) {
            t_atom atom;
            SETFLOAT(&atom, fval);

            if (auto obj = ptr.get<t_pd>()) {
                pd_typedmess(obj.get(), cnv->patch.instance->generateSymbol("_set"), 1, &atom);
                pd_bang(obj.get());
            }
        }

        updateLabel();
    }
};
