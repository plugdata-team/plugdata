/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class ButtonObject final : public ObjectBase {

    bool state = false;
    bool alreadyTriggered = false;

    Value primaryColour = SynchronousValue();
    Value secondaryColour = SynchronousValue();
    Value transparent = SynchronousValue();
    Value sizeProperty = SynchronousValue();
    Value readOnly = SynchronousValue();
    Value oval = SynchronousValue();
    Value useTheme = SynchronousValue();
    Value modeProperty = SynchronousValue();
    Value sendSymbol = SynchronousValue();
    Value receiveSymbol = SynchronousValue();

    NVGcolor fgCol;
    NVGcolor bgCol;
    bool locked = false;

    enum Mode {
        Gate,
        Toggle,
        Bang,
        Click
    };

    Mode mode;

public:
    ButtonObject(pd::WeakReference const& obj, Object* parent)
        : ObjectBase(obj, parent)
    {
        objectParameters.addParamSize(&sizeProperty);
        objectParameters.addParamBool("Use theme", cAppearance, &useTheme, { "No", "Yes" }, 0);
        objectParameters.addParamColourFG(&primaryColour);
        objectParameters.addParamCombo("Transparency", cAppearance, &transparent, { "None", "Background", "Background and foreground", "Everything, outline and iolets when locked" }, 1);
        objectParameters.addParamColourBG(&secondaryColour);
        objectParameters.addParamBool("Oval", cAppearance, &oval, { "No", "Yes" });
        objectParameters.addParamCombo("Mode", cGeneral, &modeProperty, { "Gate", "Toggle", "Bang", "Click" }, 1);
        objectParameters.addParamBool("Read Only", cGeneral, &readOnly, { "No", "Yes" });
        objectParameters.addParamReceiveSymbol(&receiveSymbol);
        objectParameters.addParamSendSymbol(&sendSymbol);
        objectParameters.disableWhen(&primaryColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &useTheme);
        for (int i = 2; i <= 4; i++)
            objectParameters.disableWhen(&secondaryColour, &transparent, i);
        for (int i = 3; i <= 4; i++)
            objectParameters.disableWhen(&primaryColour, &transparent, i);

        updateColours();
    }

    void onConstrainerCreate() override
    {
        constrainer->setMinimumHeight(9);
        constrainer->setMinimumWidth(9);
    }

    void updateColours()
    {
        auto const& colours = getThemeColours();
        bool const theme = getValue<bool>(useTheme);
        bgCol = nvgColour(theme ? colours.guiObjectBackgroundColour : getValue<Colour>(secondaryColour));
        fgCol = nvgColour(theme ? colours.canvasTextColour : getValue<Colour>(primaryColour));
        repaint();
    }

    void setUseTheme(bool const theme)
    {
        if (auto button = ptr.get<t_fake_button>())
            button->x_theme = theme;
        setParameterExcludingListener(useTheme, theme);
        updateColours();
    }

    void lookAndFeelChanged() override
    {
        updateColours();
    }

    bool hidesIolets() const
    {
        return locked && getValue<int>(transparent) == 4;
    }

    bool hideInlet() override
    {
        return hidesIolets() || receiveSymbol.toString().isNotEmpty();
    }

    bool hideOutlet() override
    {
        return hidesIolets() || sendSymbol.toString().isNotEmpty();
    }

    void lock(bool const isLocked) override
    {
        ObjectBase::lock(isLocked);
        locked = isLocked;
        if (getValue<int>(transparent) == 4)
            object->updateIolets();
        repaint();
    }

    void update() override
    {
        if (auto button = ptr.get<t_fake_button>()) {
            primaryColour = colourToVar(Colour::fromString(String::fromUTF8(button->x_fg->s_name).replace("#", "ff")));
            secondaryColour = colourToVar(Colour::fromString(String::fromUTF8(button->x_bg->s_name).replace("#", "ff")));
            transparent = std::clamp(button->x_transparent, 0, 3) + 1;
            sizeProperty = VarArray(button->x_w, button->x_h);
            readOnly = button->x_readonly;
            oval = button->x_oval;
            useTheme = button->x_theme;
            mode = static_cast<Mode>(std::clamp(button->x_mode, 0, 3));
            modeProperty = mode + 1;

            auto const symbol = [this, &button](bool const set, t_symbol const* raw, int const argIndex) {
                auto const sym = set ? String::fromUTF8(raw->s_name) : button->x_flag ? String() : getBinbufSymbol(argIndex);
                return sym == "empty" ? String() : sym;
            };
            sendSymbol = symbol(button->x_snd_set, button->x_snd_raw, 10);
            receiveSymbol = symbol(button->x_rcv_set, button->x_rcv_raw, 11);
        }

        updateColours();
        object->updateIolets();
    }

    void toggleObject(Point<int> position) override
    {
        if (getValue<bool>(readOnly) || !isInsideShape(position.toFloat()))
            return;

        if (!alreadyTriggered) {

            if (mode == Gate) {
                state = true;
            } else if (mode == Toggle) {
                state = !state;
            }

            if (mode == Bang) {
                state = true;
                if (auto button = ptr.get<t_fake_button>()) {
                    outlet_bang(button->x_obj.ob_outlet);
                }
                Timer::callAfterDelay(250,
                    [_this = SafePointer(this)]() mutable {
                        // First check if this object still exists
                        if (!_this)
                            return;

                        if (_this->state) {
                            _this->state = false;
                            _this->repaint();
                        }
                    });
            } else if (mode != Click) {
                if (auto button = ptr.get<t_fake_button>()) {
                    outlet_float(button->x_obj.ob_outlet, state);
                }
            }
            repaint();
            alreadyTriggered = true;
        }
    }
    void untoggleObject() override
    {
        if (alreadyTriggered) {
            if (mode == Gate) {
                state = false;
                if (auto button = ptr.get<t_fake_button>()) {
                    outlet_float(button->x_obj.ob_outlet, 0);
                }
            }
            repaint();
            alreadyTriggered = false;
        }
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = cnv->patch.getRawPointer();
            int x = 0, y = 0, w = 0, h = 0;
            pd::Interface::getObjectBounds(patch, gobj.get(), &x, &y, &w, &h);

            return Rectangle<int>(x, y, w + 1, h + 1);
        }

        return { };
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto button = ptr.get<t_fake_button>()) {
            auto* patch = cnv->patch.getRawPointer();
            pd::Interface::moveObject(patch, button.cast<t_gobj>(), b.getX(), b.getY());
            button->x_w = b.getWidth() - 1;
            button->x_h = b.getHeight() - 1;
        }
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());

        if (auto button = ptr.get<t_fake_button>()) {
            setParameterExcludingListener(sizeProperty, VarArray(var(button->x_w), var(button->x_h)));
        }
    }

    void mouseEnter(MouseEvent const& e) override
    {
        if (::getValue<bool>(cnv->locked)) {
            if (auto button = ptr.get<t_fake_button>()) {
                if (button->x_snd_hover->s_thing && button->x_snd_hover != gensym("empty") && button->x_snd_hover != pd->generateSymbol(""))
                    pd_float(button->x_snd_hover->s_thing, 1.0f);
            }
        }
    }

    void mouseExit(MouseEvent const& e) override
    {
        if (::getValue<bool>(cnv->locked)) {
            if (auto button = ptr.get<t_fake_button>()) {
                if (button->x_snd_hover->s_thing && button->x_snd_hover != gensym("empty") && button->x_snd_hover != pd->generateSymbol(""))
                    pd_float(button->x_snd_hover->s_thing, 0.0f);
            }
        }
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        if (mode == Gate) {
            state = true;
        } else if (mode == Toggle) {
            state = !state;
        }

        if (mode == Click) {
            state = true;
            if (auto button = ptr.get<t_fake_button>()) {
                t_atom list[4];
                SETFLOAT(list, state);
                SETFLOAT(list + 1, e.getNumberOfClicks() > 1);
                SETFLOAT(list + 2, e.mods.isShiftDown());
                SETFLOAT(list + 3, e.mods.isCommandDown() || e.mods.isAltDown());
                outlet_list(button->x_obj.ob_outlet, pd->generateSymbol("list"), 4, list);
            }
        } else if (mode == Bang) {
            state = true;
            if (auto button = ptr.get<t_fake_button>()) {
                outlet_bang(button->x_obj.ob_outlet);
                // The outlet may have deleted the button
                if (button.get() && button->x_snd->s_thing && !button->x_edit && button->x_snd != gensym("empty") && button->x_snd != pd->generateSymbol(""))
                    pd_bang(button->x_snd->s_thing);
            }
            Timer::callAfterDelay(250,
                [_this = SafePointer(this)]() mutable {
                    // First check if this object still exists
                    if (!_this)
                        return;

                    if (_this->state) {
                        _this->state = false;
                        _this->repaint();
                    }
                });
        } else {
            if (auto button = ptr.get<t_fake_button>()) {
                outlet_float(button->x_obj.ob_outlet, state);
                if (button.get() && button->x_snd->s_thing && !button->x_edit && button->x_snd != gensym("empty") && button->x_snd != pd->generateSymbol(""))
                    pd_float(button->x_snd->s_thing, state);
            }
        }

        // Make sure we don't re-click with an accidental drag
        alreadyTriggered = true;

        repaint();
    }

    bool isInsideShape(Point<float> const p) const
    {
        if (!getValue<bool>(oval))
            return true;

        auto const centre = getLocalBounds().toFloat().getCentre();
        auto const dx = (p.x - centre.x) / (getWidth() * 0.5f);
        auto const dy = (p.y - centre.y) / (getHeight() * 0.5f);
        return dx * dx + dy * dy <= 1.0f;
    }

    bool canReceiveMouseEvent(int const x, int const y) override
    {
        if (!locked)
            return true;

        return !getValue<bool>(readOnly) && isInsideShape(getLocalPoint(object, Point<float>(x, y)));
    }

    void mouseUp(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        alreadyTriggered = false;
        if (mode == Click) {
            state = false;
            if (auto button = ptr.get<t_fake_button>()) {
                t_atom list[4];
                SETFLOAT(list, 0);
                SETFLOAT(list + 1, e.getNumberOfClicks() > 1);
                SETFLOAT(list + 2, e.mods.isShiftDown());
                SETFLOAT(list + 3, e.mods.isCommandDown() || e.mods.isAltDown());
                outlet_list(button->x_obj.ob_outlet, pd->generateSymbol("list"), 4, list);
            }
        } else if (mode == Gate) {
            state = false;
            if (auto button = ptr.get<t_fake_button>()) {
                outlet_float(button->x_obj.ob_outlet, 0);
                if (button.get() && button->x_snd->s_thing && !button->x_edit && button->x_snd != gensym("empty") && button->x_snd != pd->generateSymbol(""))
                    pd_float(button->x_snd->s_thing, 0);
            }
        }

        repaint();
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();
        auto const b = getLocalBounds().toFloat();

        auto const transparency = getValue<int>(transparent);
        auto const clear = nanovg::nvgRGBA(0, 0, 0, 0);
        auto const fillColour = state ? (transparency > 2 ? clear : fgCol) : (transparency > 1 ? clear : bgCol);
        auto const outlineColour = transparency == 4 && locked ? clear : nvgColour(object->isSelected() ? colours.objectSelectedOutlineColour : colours.objectOutlineColour);

        if (getValue<bool>(oval)) {
            auto const e = b.reduced(0.5f);
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgEllipse(nvg, e.getCentreX(), e.getCentreY(), e.getWidth() * 0.5f, e.getHeight() * 0.5f);
            nanovg::nvgFillColor(nvg, fillColour);
            nanovg::nvgFill(nvg);
            nanovg::nvgStrokeColor(nvg, outlineColour);
            nanovg::nvgStrokeWidth(nvg, 1.0f);
            nanovg::nvgStroke(nvg);
        } else {
            nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), fillColour, outlineColour, getPlugDataLook(*this).getObjectCornerRadius());
        }
    }

    bool canEdgeOverrideAspectRatio() override
    {
        return true;
    }

    void propertyChanged(Value& value) override
    {
        if (value.refersToSameSourceAs(sizeProperty)) {
            auto* constrainer = getConstrainer();

            auto const& arr = *sizeProperty.getValue().getArray();
            auto const width = std::max(static_cast<int>(arr[0]), constrainer->getMinimumWidth());
            auto height = std::max(static_cast<int>(arr[1]), constrainer->getMinimumHeight());

            setParameterExcludingListener(sizeProperty, VarArray(width, height));
            if (auto button = ptr.get<t_fake_button>()) {
                button->x_w = width;
                button->x_h = height;
            }
            object->updateBounds();
        } else if (value.refersToSameSourceAs(primaryColour)) {
            if (auto button = ptr.get<t_fake_button>()) {
                button->x_fg = pd->generateSymbol("#" + getValue<Colour>(primaryColour).toString().substring(2));
            }
            setUseTheme(false);
        } else if (value.refersToSameSourceAs(secondaryColour)) {
            if (auto button = ptr.get<t_fake_button>()) {
                button->x_bg = pd->generateSymbol("#" + getValue<Colour>(secondaryColour).toString().substring(2));
            }
            setUseTheme(false);
        } else if (value.refersToSameSourceAs(useTheme)) {
            setUseTheme(getValue<bool>(useTheme));
        } else if (value.refersToSameSourceAs(modeProperty)) {
            mode = static_cast<Mode>(std::clamp(getValue<int>(modeProperty) - 1, 0, 3));
            if (auto button = ptr.get<t_fake_button>())
                button->x_mode = mode;
        } else if (value.refersToSameSourceAs(sendSymbol)) {
            sendMessage("send", { pd->generateSymbol(sendSymbol.toString()) });
            object->updateIolets();
        } else if (value.refersToSameSourceAs(receiveSymbol)) {
            sendMessage("receive", { pd->generateSymbol(receiveSymbol.toString()) });
            object->updateIolets();
        }
        if (value.refersToSameSourceAs(transparent)) {
            if (auto button = ptr.get<t_fake_button>()) {
                button->x_transparent = std::clamp(getValue<int>(transparent) - 1, 0, 3);
            }
            object->updateIolets();
            repaint();
        }
        if (value.refersToSameSourceAs(oval)) {
            if (auto button = ptr.get<t_fake_button>()) {
                button->x_oval = getValue<bool>(oval);
            }
            repaint();
        }
        if (value.refersToSameSourceAs(readOnly)) {
            if (auto button = ptr.get<t_fake_button>()) {
                button->x_readonly = getValue<bool>(readOnly);
            }
        }
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("bgcolor"):
        case hash("fgcolor"):
        case hash("colors"):
        case hash("theme"):
        case hash("readonly"):
        case hash("transparent"):
        case hash("oval"): {
            updateProperties();
            repaint();
            break;
        }
        case hash("float"): {
            if (atoms.size()) {
                state = !approximatelyEqual(atoms[0].getFloat(), 0.0f);
            }
            repaint();
            break;
        }
        case hash("click"):
        case hash("gate"):
        case hash("bang"):
        case hash("toggle"):
        case hash("bng"):
        case hash("tgl"):
        case hash("send"):
        case hash("receive"): {
            updateProperties();
            break;
        }
        default:
            break;
        }
    }
};
