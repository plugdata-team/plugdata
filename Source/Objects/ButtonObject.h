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

    enum Mode {
        Latch,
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
        objectParameters.addParamBool("Transparent", cAppearance, &transparent, { "No", "Yes" });
        objectParameters.addParamColourBG(&secondaryColour);
        objectParameters.addParamBool("Oval", cAppearance, &oval, { "No", "Yes" });
        objectParameters.addParamCombo("Mode", cGeneral, &modeProperty, { "Latch", "Toggle", "Bang", "Click" }, 1);
        objectParameters.addParamBool("Read Only", cGeneral, &readOnly, { "No", "Yes" });
        objectParameters.addParamReceiveSymbol(&receiveSymbol);
        objectParameters.addParamSendSymbol(&sendSymbol);
        objectParameters.disableWhen(&primaryColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &transparent);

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

    bool hideInlet() override
    {
        return receiveSymbol.toString().isNotEmpty();
    }

    bool hideOutlet() override
    {
        return sendSymbol.toString().isNotEmpty();
    }

    void update() override
    {
        if (auto button = ptr.get<t_fake_button>()) {
            primaryColour = colourToVar(Colour::fromString(String::fromUTF8(button->x_fg->s_name).replace("#", "ff")));
            secondaryColour = colourToVar(Colour::fromString(String::fromUTF8(button->x_bg->s_name).replace("#", "ff")));
            transparent = button->x_transparent;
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
        if (!alreadyTriggered) {

            if (mode == Latch) {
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
            if (mode == Latch) {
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

        if (mode == Latch) {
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

    bool canReceiveMouseEvent(int const x, int const y) override
    {
        return !getValue<bool>(readOnly);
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
        } else if (mode == Latch) {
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

        auto fillColour = getValue<bool>(transparent) ? nanovg::nvgRGBA(0, 0, 0, 0) : bgCol;
        nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), fillColour, object->isSelected() ? nvgColour(colours.objectSelectedOutlineColour) : nvgColour(colours.objectOutlineColour), getPlugDataLook(*this).getObjectCornerRadius());

        auto radius = getValue<bool>(oval) ? getWidth() : getPlugDataLook(*this).getObjectCornerRadius();
        if (!getValue<bool>(transparent)) {
            auto const guiBounds = b.reduced(1);
            auto const outerBounds = guiBounds.reduced(5);
            auto const innerRectBounds = outerBounds.reduced(2.5);
            bool spaceToShowRect = false;

            if (b.getWidth() >= 25 && b.getHeight() >= 25) {
                spaceToShowRect = true;
                nanovg::nvgDrawRoundedRect(nvg, outerBounds.getX(), outerBounds.getY(), outerBounds.getWidth(), outerBounds.getHeight(), nvgColour(colours.guiObjectInternalOutlineColour), nvgColour(colours.guiObjectInternalOutlineColour), radius);
                nanovg::nvgDrawRoundedRect(nvg, innerRectBounds.getX(), innerRectBounds.getY(), innerRectBounds.getWidth(), innerRectBounds.getHeight(), bgCol, bgCol, radius - 1.0f);
            }

            // Fill ellipse if bangState is true
            if (state) {
                auto const innerBounds = spaceToShowRect ? innerRectBounds.reduced(1) : guiBounds;
                auto const cornerRadius = spaceToShowRect ? radius - 1.5f : radius - 1;
                nanovg::nvgDrawRoundedRect(nvg, innerBounds.getX(), innerBounds.getY(), innerBounds.getWidth(), innerBounds.getHeight(), fgCol, fgCol, cornerRadius);
            }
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
                button->x_transparent = getValue<bool>(transparent);
            }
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
        case hash("latch"):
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
