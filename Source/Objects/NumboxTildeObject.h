/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once
#include "Components/DraggableNumber.h"

class NumboxTildeObject final : public ObjectBase
    , public Timer {

    DraggableNumber input;

    int nextInterval = 100;
    int mode = 0;

    Value interval = SynchronousValue();
    Value ramp = SynchronousValue();
    Value init = SynchronousValue();

    Value min = SynchronousValue(0.0f);
    Value max = SynchronousValue(0.0f);

    Value primaryColour = SynchronousValue();
    Value secondaryColour = SynchronousValue();
    Value sizeProperty = SynchronousValue();
    Value useTheme = SynchronousValue();
    Value transparent = SynchronousValue();

public:
    NumboxTildeObject(pd::WeakReference const& obj, Object* parent)
        : ObjectBase(obj, parent)
        , input(false)
    {

        input.onEditorShow = [this]() {
            input.setColour(Label::textWhenEditingColourId, getForegroundColour());
            input.setColour(TextEditor::outlineColourId, Colours::transparentBlack);
        };

        input.onEditorHide = [this] {
            sendFloatValue(input.getText().getFloatValue());
        };

        addAndMakeVisible(input);

        addMouseListener(this, true);

        input.onValueChange = [this](float const value) {
            if (auto obj = ptr.get<t_pd>()) {
                pd_float(obj.get(), value);
                pd_bang(obj.get());
            }
        };
        input.setPrecision(5);

        startTimer(nextInterval);
        repaint();

        objectParameters.addParamSize(&sizeProperty);
        objectParameters.addParamFloat("Minimum", cGeneral, &min, 0.0f);
        objectParameters.addParamFloat("Maximum", cGeneral, &max, 0.0f);
        objectParameters.addParamFloat("Interval (ms)", cGeneral, &interval, 100.0f, true, 1);
        objectParameters.addParamFloat("Ramp time (ms)", cGeneral, &ramp, 10.0f, true, 1);
        objectParameters.addParamFloat("Initial value", cGeneral, &init, 0.0f);
        objectParameters.addParamBool("Use theme", cAppearance, &useTheme, { "No", "Yes" }, 0);
        objectParameters.addParamColourFG(&primaryColour);
        objectParameters.addParamBool("Transparent", cAppearance, &transparent, { "No", "Yes" }, 0);
        objectParameters.addParamColourBG(&secondaryColour);
        objectParameters.disableWhen(&primaryColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &transparent);
    }

    Colour getForegroundColour() const
    {
        return ::getValue<bool>(useTheme) ? getThemeColours().canvasTextColour : ::getValue<Colour>(primaryColour);
    }

    void updateColours()
    {
        input.setColour(Label::textColourId, getForegroundColour());
        repaint();
    }

    void setUseTheme(bool const theme)
    {
        if (auto numbox = ptr.get<t_fake_numbox>())
            numbox->x_theme = theme;
        setParameterExcludingListener(useTheme, theme);
        updateColours();
    }

    void lookAndFeelChanged() override
    {
        updateColours();
    }

    void update() override
    {
        if (input.isBeingEdited())
            return;

        input.setText(input.formatNumber(getValue()), dontSendNotification);
        min = getMinimum();
        max = getMaximum();

        updateDragRange();

        if (auto object = ptr.get<t_fake_numbox>()) {
            interval = object->x_rate;
            ramp = object->x_ramp_ms;
            init = object->x_set_val;
            primaryColour = colourToVar(Colour::fromString(String::fromUTF8(object->x_fg->s_name).replace("#", "ff")));
            secondaryColour = colourToVar(Colour::fromString(String::fromUTF8(object->x_bg->s_name).replace("#", "ff")));
            mode = object->x_outmode;
            sizeProperty = VarArray { var(object->x_width), var(object->x_height) };
            useTheme = object->x_theme;
            transparent = object->x_transparent;
        }

        updateColours();
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = cnv->patch.getRawPointer();

            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, gobj.get(), &x, &y, &w, &h);
            return { x, y, w, h };
        }

        return { };
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());

        if (auto nbx = ptr.get<t_fake_numbox>()) {
            setParameterExcludingListener(sizeProperty, VarArray { var(nbx->x_width), var(nbx->x_height) });
        }
    }

    std::unique_ptr<ComponentBoundsConstrainer> createConstrainer() override
    {
        class NumboxTildeBoundsConstrainer : public ComponentBoundsConstrainer {
        public:
            Object* object;

            explicit NumboxTildeBoundsConstrainer(Object* parent)
                : object(parent)
            {
            }
            /*
             * Custom version of checkBounds that takes into consideration
             * the padding around plugdata node objects when resizing
             * to allow the aspect ratio to be interpreted correctly.
             * Otherwise resizing objects with an aspect ratio will
             * resize the object size **including** margins, and not follow the
             * actual size of the visible object
             */
            void checkBounds(Rectangle<int>& bounds,
                Rectangle<int> const& old,
                Rectangle<int> const& limits,
                bool const isStretchingTop,
                bool const isStretchingLeft,
                bool const isStretchingBottom,
                bool const isStretchingRight) override
            {
                if (auto nbx = object->gui->ptr.get<t_fake_numbox>())
                    nbx->x_fontsize = object->gui->getHeight() - 4;

                BorderSize<int> const border(Object::margin);
                border.subtractFrom(bounds);

                // we also have to remove the margin from the old object, but don't alter the old object
                ComponentBoundsConstrainer::checkBounds(bounds, border.subtractedFrom(old), limits, isStretchingTop,
                    isStretchingLeft,
                    isStretchingBottom,
                    isStretchingRight);

                // put back the margins
                border.addTo(bounds);
            }
        };

        auto constrainer = std::make_unique<NumboxTildeBoundsConstrainer>(object);
        constrainer->setMinimumSize(30, 15);

        return constrainer;
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto nbx = ptr.get<t_fake_numbox>()) {
            auto* patch = cnv->patch.getRawPointer();

            nbx->x_width = b.getWidth();
            nbx->x_height = b.getHeight();
            nbx->x_fontsize = b.getHeight() - 4;
            nbx->x_numwidth = 2.0f * (-6.0f + b.getWidth() - nbx->x_fontsize) / (4.0f + nbx->x_fontsize);

            pd::Interface::moveObject(patch, nbx.cast<t_gobj>(), b.getX(), b.getY());
        }
    }

    void resized() override
    {
        input.setBounds(getLocalBounds());
        input.setFont(input.getFont().withHeight(getHeight() - 6));
    }

    void propertyChanged(Value& value) override
    {
        if (value.refersToSameSourceAs(sizeProperty)) {
            auto const& arr = *sizeProperty.getValue().getArray();
            auto const* constrainer = getConstrainer();
            auto const width = std::max(static_cast<int>(arr[0]), constrainer->getMinimumWidth());
            auto const height = std::max(static_cast<int>(arr[1]), constrainer->getMinimumHeight());

            setParameterExcludingListener(sizeProperty, VarArray { var(width), var(height) });

            if (auto nbx = ptr.get<t_fake_numbox>()) {
                nbx->x_width = width;
                nbx->x_height = height;
            }

            object->updateBounds();
        } else if (value.refersToSameSourceAs(min)) {
            setMinimum(::getValue<float>(min));
        } else if (value.refersToSameSourceAs(max)) {
            setMaximum(::getValue<float>(max));
        } else if (value.refersToSameSourceAs(interval)) {
            if (auto nbx = ptr.get<t_fake_numbox>()) {
                nbx->x_rate = ::getValue<float>(interval);
            }

        } else if (value.refersToSameSourceAs(ramp)) {
            if (auto nbx = ptr.get<t_fake_numbox>()) {
                nbx->x_ramp_ms = ::getValue<float>(ramp);
            }
        } else if (value.refersToSameSourceAs(init)) {
            if (auto nbx = ptr.get<t_fake_numbox>()) {
                nbx->x_set_val = ::getValue<float>(init);
            }
        } else if (value.refersToSameSourceAs(primaryColour)) {
            setForegroundColour(::getValue<Colour>(primaryColour).toString());
            setUseTheme(false);
        } else if (value.refersToSameSourceAs(secondaryColour)) {
            setBackgroundColour(::getValue<Colour>(secondaryColour).toString());
            setUseTheme(false);
        } else if (value.refersToSameSourceAs(useTheme)) {
            setUseTheme(::getValue<bool>(useTheme));
        } else if (value.refersToSameSourceAs(transparent)) {
            if (auto numbox = ptr.get<t_fake_numbox>())
                numbox->x_transparent = ::getValue<bool>(transparent);
            repaint();
        }
    }

    void setForegroundColour(String const& colour)
    {
        // Remove alpha channel and add #
        if (auto numbox = ptr.get<t_fake_numbox>()) {
            numbox->x_fg = pd->generateSymbol("#" + colour.substring(2));
        }
        repaint();
    }

    void setBackgroundColour(String const& colour)
    {
        if (auto numbox = ptr.get<t_fake_numbox>()) {
            numbox->x_bg = pd->generateSymbol("#" + colour.substring(2));
        }

        repaint();
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();

        auto const b = getLocalBounds().toFloat();
        auto const backgroundColour = ::getValue<bool>(transparent) ? Colours::transparentBlack : ::getValue<bool>(useTheme) ? colours.guiObjectBackgroundColour : ::getValue<Colour>(secondaryColour);
        bool const selected = object->isSelected() && !cnv->isGraph;
        auto const outlineColour = selected ? colours.objectSelectedOutlineColour : colours.objectOutlineColour;

        nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), nvgColour(backgroundColour), nvgColour(outlineColour), getPlugDataLook(*this).getObjectCornerRadius());

        {
            NVGScopedState scopedState(nvg);
            nanovg::nvgTranslate(nvg, input.getX(), input.getY());
            input.render(nvg, cnv->editor->getNanoLLGC());
        }
    }

    void timerCallback() override
    {
        auto const val = getValue();

        if (!mode) {
            input.setText(input.formatNumber(val), dontSendNotification);
        }

        startTimer(nextInterval);
    }

    float getValue()
    {
        if (auto nbx = ptr.get<t_fake_numbox>()) {
            mode = nbx->x_outmode;

            nextInterval = nbx->x_rate;

            return mode ? nbx->x_display : nbx->x_in_val;
        }

        return 0.0f;
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("size"):
        case hash("width"):
        case hash("range"):
        case hash("ramp"):
        case hash("rate"):
        case hash("load"):
        case hash("fgcolor"):
        case hash("bgcolor"):
        case hash("colors"):
        case hash("theme"):
        case hash("transparent"):
            updateProperties();
            break;
        default:
            break;
        }
    }

    float getMinimum() const
    {
        if (auto nbx = ptr.get<t_fake_numbox>()) {
            return nbx->x_lower;
        }

        return 0.0f;
    }

    float getMaximum() const
    {
        if (auto nbx = ptr.get<t_fake_numbox>()) {
            return nbx->x_upper;
        }

        return 0.0f;
    }

    void setMinimum(float const minValue)
    {
        if (auto nbx = ptr.get<t_fake_numbox>()) {
            nbx->x_lower = minValue;
        }

        updateDragRange();
    }

    void setMaximum(float const maxValue)
    {
        if (auto nbx = ptr.get<t_fake_numbox>()) {
            nbx->x_upper = maxValue;
        }

        updateDragRange();
    }

    void updateDragRange()
    {
        auto const lower = ::getValue<float>(min);
        auto const upper = ::getValue<float>(max);
        // ELSE's numbox_clip accepts the endpoints in either order.
        input.setRange(std::min(lower, upper), std::max(lower, upper));
    }
};
