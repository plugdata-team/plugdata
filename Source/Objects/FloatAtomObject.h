/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

#include "Components/DraggableNumber.h"

class FloatAtomObject final : public ObjectBase {

    AtomHelper atomHelper;
    DraggableNumber input;

    Value min = SynchronousValue(0.0f);
    Value max = SynchronousValue(0.0f);
    Value sizeProperty = SynchronousValue();

    float value = 0.0f;

public:
    FloatAtomObject(pd::WeakReference const& obj, Object* parent)
        : ObjectBase(obj, parent)
        , atomHelper(obj, parent, this)
        , input(false)
    {
        input.onEditorShow = [this] {
            auto* editor = input.getCurrentTextEditor();

            startEdition();

            editor->setBorder({ 0, -2, 3, 0 });
            editor->setColour(TextEditor::focusedOutlineColourId, Colours::transparentBlack);
        };

        input.onEditorHide = [this] {
            stopEdition();
        };

        addAndMakeVisible(input);

        addMouseListener(this, true);

        input.setEditableOnClick(false, true, true);
        input.dragStart = [this] {
            startEdition();
        };

        input.onTextChange = [this] {
            // To resize while typing
            if (atomHelper.getWidthInChars() == 0) {
                object->updateBounds();
            }
        };

        input.onValueChange = [this](float const newValue) {
            sendFloatValue(newValue);

            if (atomHelper.getWidthInChars() == 0) {
                object->updateBounds();
            }
        };

        input.onReturnKey = [this](double const newValue) {
            sendFloatValue(newValue);
        };

        input.dragEnd = [this] {
            stopEdition();
        };

        objectParameters.addParamInt("Width (chars)", cDimensions, &sizeProperty, 0, true, 0);
        objectParameters.addParamFloat("Minimum", cGeneral, &min);
        objectParameters.addParamFloat("Maximum", cGeneral, &max);
        atomHelper.addAtomParameters(objectParameters);

        input.setBorderSize(BorderSize<int>(1, 2, 1, 0));

        input.setResetValue(0.0f);
        input.setShowEllipsesIfTooLong(false);

        lookAndFeelChanged();
    }

    void update() override
    {
        if (input.isShowing())
            return;

        value = getValue();

        min = atomHelper.getMinimum();
        max = atomHelper.getMaximum();

        sizeProperty = atomHelper.getWidthInChars();

        input.setRange(::getValue<float>(min), ::getValue<float>(max));

        input.setValue(value, dontSendNotification);

        atomHelper.update();
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());
        setParameterExcludingListener(sizeProperty, atomHelper.getWidthInChars());
    }

    bool keyPressed(KeyPress const& key) override
    {
        if (key.getKeyCode() == KeyPress::returnKey) {
            auto const inputValue = input.getText().getFloatValue();
            sendFloatValue(inputValue);
            return true;
        }

        return false;
    }

    void focusGained(FocusChangeType cause) override
    {
        repaint();
    }

    void focusLost(FocusChangeType cause) override
    {
        repaint();
    }

    void focusOfChildComponentChanged(FocusChangeType cause) override
    {
        repaint();
    }

    bool hideInlet() override
    {
        return atomHelper.hasReceiveSymbol();
    }

    bool hideOutlet() override
    {
        return atomHelper.hasSendSymbol();
    }

    void lookAndFeelChanged() override
    {
        auto const& colours = getThemeColours();

        input.setColour(Label::textWhenEditingColourId, colours.canvasTextColour);
        input.setColour(Label::textColourId, colours.canvasTextColour);
        repaint();
    }

    void render(VZGraphics& g) override
    {
        auto const& colours = getThemeColours();

        auto const b = getLocalBounds().toFloat();
        auto const sb = b.reduced(0.5f);

        // Draw background
        PlugDataShaders::fillObjectWithFlag(g, sb, getPlugDataLook(*this).getObjectCornerRadius(), colours.guiObjectBackgroundColour, colours.guiObjectBackgroundColour, colours.guiObjectBackgroundColour, PlugDataShaders::FlagTop, getPlugDataLook(*this).getUseFlagOutline());

        input.render(g);

        // draw flag
        bool const highlighted = hasKeyboardFocus(true) && ::getValue<bool>(object->locked);
        auto const flagCol = highlighted ? colours.objectSelectedOutlineColour : colours.guiObjectInternalOutlineColour;
        auto const outlineCol = (object->isSelected() || hasKeyboardFocus(true)) ? colours.objectSelectedOutlineColour : colours.objectOutlineColour;

        // Fill the internal of the shape with transparent colour, draw outline & flag with shader
        PlugDataShaders::fillObjectWithFlag(g, b, getPlugDataLook(*this).getObjectCornerRadius(), Colours::transparentBlack, outlineCol, flagCol, PlugDataShaders::FlagTop, getPlugDataLook(*this).getUseFlagOutline());
    }

    void updateLabel() override
    {
        atomHelper.updateLabel(labels);
    }

    Rectangle<int> getPdBounds() override
    {
        return atomHelper.getPdBounds(Fonts::getStringWidth(input.formatNumber(input.getText().getDoubleValue()), Fonts::getTabularNumbersFont(atomHelper.getAtomHeight() - 6)));
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        atomHelper.setPdBounds(b);
    }

    std::unique_ptr<ComponentBoundsConstrainer> createConstrainer() override
    {
        return atomHelper.createConstrainer(object);
    }

    void resized() override
    {
        input.setBounds(getLocalBounds());
        input.setFontHeight(getHeight() - 6);
    }

    void lock(bool const isLocked) override
    {
        setInterceptsMouseClicks(isLocked, isLocked);
        input.setResetEnabled(::getValue<bool>(cnv->locked));
    }

    void propertyChanged(Value& value) override
    {
        if (value.refersToSameSourceAs(sizeProperty)) {
            auto const width = ::getValue<int>(sizeProperty);

            setParameterExcludingListener(sizeProperty, width);

            atomHelper.setWidthInChars(width);
            object->updateBounds();
        } else if (value.refersToSameSourceAs(min)) {
            auto const v = ::getValue<float>(min);
            input.setRange(v, ::getValue<float>(max));
            atomHelper.setMinimum(v);
        } else if (value.refersToSameSourceAs(max)) {
            auto const v = ::getValue<float>(max);
            input.setRange(::getValue<float>(min), v);
            atomHelper.setMaximum(v);
        } else {
            atomHelper.valueChanged(value);
        }
    }

    float getValue() const
    {
        if (auto gatom = ptr.get<t_fake_gatom>()) {
            return atom_getfloat(fake_gatom_getatom(gatom.get()));
        }

        return 0.0f;
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {

        case hash("set"):
        case hash("float"):
        case hash("symbol"):
        case hash("list"): {
            if (atoms.empty())
                break;
            value = atoms[0].getFloat();
            input.setValue(value, dontSendNotification, false);
            break;
        }
        case hash("send"): {
            if (atoms.size() >= 1)
                setParameterExcludingListener(atomHelper.sendSymbol, atoms[0].toString());
            object->updateIolets();
            break;
        }
        case hash("receive"): {
            if (atoms.size() >= 1)
                setParameterExcludingListener(atomHelper.receiveSymbol, atoms[0].toString());
            object->updateIolets();
            break;
        }
        default:
            break;
        }
    }
};
