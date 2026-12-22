/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class SymbolAtomObject final : public ObjectBase
    , public KeyListener {

    bool isDown = false;
    bool isLocked = false;

    Value sizeProperty = SynchronousValue();
    AtomHelper atomHelper;
    Label input;

public:
    SymbolAtomObject(pd::WeakReference const& obj, Object* parent)
        : ObjectBase(obj, parent)
        , atomHelper(obj, parent, this)
    {
        addAndMakeVisible(input);

        input.setText(getSymbol(), dontSendNotification);

        input.addMouseListener(this, false);

        input.onTextChange = [this] {
            startEdition();
            auto inputText = input.getText(true);
            if (getText() != inputText)
                setSymbol(inputText);
            stopEdition();
        };

        input.onEditorShow = [this] {
            auto* editor = input.getCurrentTextEditor();
            editor->setBorder({ 0, 1, 3, 0 });

            editor->setColour(TextEditor::focusedOutlineColourId, Colours::transparentBlack);
            editor->addKeyListener(this);
            editor->onTextChange = [this] {
                // To resize while typing
                if (atomHelper.getWidthInChars() == 0) {
                    object->updateBounds();
                }
            };
            repaint();
        };

        input.setMinimumHorizontalScale(0.9f);

        objectParameters.addParamInt("Width (chars)", cDimensions, &sizeProperty, var(), true, 0);
        atomHelper.addAtomParameters(objectParameters);
        lookAndFeelChanged();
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

    void update() override
    {
        sizeProperty = atomHelper.getWidthInChars();
        atomHelper.update();
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());
        setParameterExcludingListener(sizeProperty, atomHelper.getWidthInChars());
    }

    void lock(bool const locked) override
    {
        isLocked = locked;
        setInterceptsMouseClicks(isLocked, isLocked);
    }

    void resized() override
    {
        input.setFont(Fonts::getDefaultFont(getHeight() - 6));
        input.setBounds(getLocalBounds());
    }

    Rectangle<int> getPdBounds() override
    {
        return atomHelper.getPdBounds(Fonts::getStringWidth(input.getText(true), atomHelper.getAtomHeight() - 6));
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        atomHelper.setPdBounds(b);
    }

    std::unique_ptr<ComponentBoundsConstrainer> createConstrainer() override
    {
        return atomHelper.createConstrainer(object);
    }

    void setSymbol(String const& value)
    {
        sendMessage("symbol", { pd->generateSymbol(value) });
    }

    String getSymbol() const
    {
        if (auto gatom = ptr.get<t_fake_gatom>()) {
            return String::fromUTF8(atom_getsymbol(fake_gatom_getatom(gatom.get()))->s_name);
        }

        return { };
    }

    void mouseUp(MouseEvent const& e) override
    {
        isDown = false;

        // Edit messages when unlocked, edit atoms when locked
        if (isLocked && isShowing()) {
            input.showEditor();
        }

        repaint();
    }

    void lookAndFeelChanged() override
    {
        auto const& colours = getThemeColours();

        input.setColour(Label::textWhenEditingColourId, colours.canvasTextColour);
        input.setColour(Label::textColourId, colours.canvasTextColour);
        input.setColour(TextEditor::textColourId, colours.canvasTextColour);
        input.setFont(Fonts::getDefaultFont(atomHelper.getAtomHeight() - 6));
        repaint();
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();

        auto const b = getLocalBounds().toFloat();
        auto const sb = b.reduced(0.5f); // reduce size of background to stop AA edges from showing through

        // Draw background
        nanovg::nvgDrawObjectWithFlag(nvg, sb.getX(), sb.getY(), sb.getWidth(), sb.getHeight(),
            nvgColour(colours.guiObjectBackgroundColour), nvgColour(colours.guiObjectBackgroundColour), nvgColour(colours.guiObjectBackgroundColour),
            getPlugDataLook(*this).getObjectCornerRadius(), ObjectFlagType::FlagTop, getPlugDataLook(*this).getUseFlagOutline());

        cnv->editor->getNanoLLGC()->renderComponent(input);

        bool const highlighted = hasKeyboardFocus(true) && getValue<bool>(object->locked);
        auto const flagCol = highlighted ? nvgColour(colours.objectSelectedOutlineColour) : nvgColour(colours.guiObjectInternalOutlineColour);
        auto const outlineCol = nvgColour(object->isSelected() || hasKeyboardFocus(true) ? colours.objectSelectedOutlineColour : colours.objectOutlineColour);

        // Fill the internal of the shape with transparent colour, draw outline & flag with shader
        nanovg::nvgDrawObjectWithFlag(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(),
            nanovg::nvgRGBA(0, 0, 0, 0), outlineCol, flagCol,
            getPlugDataLook(*this).getObjectCornerRadius(), ObjectFlagType::FlagTop, getPlugDataLook(*this).getUseFlagOutline());
    }

    bool hideInlet() override
    {
        return atomHelper.hasReceiveSymbol();
    }

    bool hideOutlet() override
    {
        return atomHelper.hasSendSymbol();
    }

    void updateLabel() override
    {
        atomHelper.updateLabel(labels);
    }

    void propertyChanged(Value& v) override
    {
        if (v.refersToSameSourceAs(sizeProperty)) {
            auto const* constrainer = getConstrainer();
            auto const width = std::max(::getValue<int>(sizeProperty), constrainer->getMinimumWidth());

            setParameterExcludingListener(sizeProperty, width);

            atomHelper.setWidthInChars(width);
            object->updateBounds();
        } else {
            atomHelper.valueChanged(v);
        }
    }

    bool keyPressed(KeyPress const& key, Component* originalComponent) override
    {
        if (key == KeyPress::rightKey) {
            if (auto* editor = input.getCurrentTextEditor()) {
                if (editor->getHighlightedRegion().getLength()) {
                    editor->setCaretPosition(editor->getHighlightedRegion().getEnd());
                    return true;
                }
            }
        } else if (key.getKeyCode() == KeyPress::returnKey) {
            setSymbol(input.getText(true));
            cnv->grabKeyboardFocus();
            return true;
        }

        return false;
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {

        case hash("set"):
        case hash("list"):
        case hash("symbol"): {
            // Like gatom_set, which stores a non-symbol as "float"
            if (atoms.empty())
                break;
            input.setText(atoms[0].isSymbol() ? atoms[0].toString() : String("float"), dontSendNotification);
            break;
        }
        case hash("float"): {
            input.setText("float", dontSendNotification);
            break;
        }
        case hash("send"): {
            if (atoms.size() >= 1)
                setParameterExcludingListener(atomHelper.sendSymbol, atoms[0].toString());
            object->updateIolets();
            break;
        }
        case hash("receive"): {
            if (atoms.size() >= 1) {
                setParameterExcludingListener(atomHelper.receiveSymbol, atoms[0].toString());
            }
            object->updateIolets();
            break;
        }
        default:
            break;
        }
    }
};
