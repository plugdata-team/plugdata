/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

// ELSE keyboard
class KeyboardObject final : public ObjectBase
    , public Timer {

    Value lowC = SynchronousValue();
    Value octaves = SynchronousValue();
    Value keyWidth = SynchronousValue();

    Value sendSymbol = SynchronousValue();
    Value receiveSymbol = SynchronousValue();
    Value toggleMode = SynchronousValue();
    Value fixedVelocity = SynchronousValue();
    Value velocity = SynchronousValue(127);
    Value sizeProperty = SynchronousValue();

    UnorderedMap<int, int> lastKeys;
    UnorderedMap<int, int> clickedKeys;
    UnorderedSet<int> heldKeys;
    UnorderedSet<int> toggledKeys;

    static constexpr uint8 whiteNotes[] = { 0, 2, 4, 5, 7, 9, 11 };
    static constexpr uint8 blackNotes[] = { 1, 3, 6, 8, 10 };

public:
    KeyboardObject(pd::WeakReference const& ptr, Object* object)
        : ObjectBase(ptr, object)
    {
        objectParameters.addParamInt("Height", cDimensions, &sizeProperty, var(), true, 10);
        objectParameters.addParamInt("Start octave", cGeneral, &lowC, 2, true, 0, 8);
        objectParameters.addParamInt("Num. octaves", cGeneral, &octaves, 4, true, 1, 10);
        objectParameters.addParamInt("Key width", cGeneral, &keyWidth, 17, true, 7);
        objectParameters.addParamBool("Toggle Mode", cGeneral, &toggleMode, { "Off", "On" }, 0);
        objectParameters.addParamBool("Fixed velocity", cGeneral, &fixedVelocity, { "Off", "On" }, 0);
        objectParameters.addParamInt("Velocity", cGeneral, &velocity, 127, true, 1, 127);
        objectParameters.addParamReceiveSymbol(&receiveSymbol);
        objectParameters.addParamSendSymbol(&sendSymbol);
        objectParameters.enableWhen(&velocity, &fixedVelocity);

        startTimer(50);
    }

    void onConstrainerCreate() override
    {
        updateMinimumSize();
    }

    void update() override
    {
        if (auto obj = ptr.get<t_fake_keyboard>()) {
            lowC.setValue(std::clamp(obj->x_low_c, 0, 8));
            octaves.setValue(std::clamp(obj->x_octaves, 1, 10));
            keyWidth.setValue(obj->x_space);
            toggleMode.setValue(obj->x_toggle_mode);
            fixedVelocity.setValue(obj->x_norm > 0);
            if (obj->x_norm > 0)
                velocity.setValue(obj->x_norm);
            sizeProperty.setValue(obj->x_height);

            auto sndSym = obj->x_snd_set ? String::fromUTF8(obj->x_snd_raw->s_name) : getBinbufSymbol(7);
            auto rcvSym = obj->x_rcv_set ? String::fromUTF8(obj->x_rcv_raw->s_name) : getBinbufSymbol(8);

            sendSymbol = sndSym != "empty" ? sndSym : "";
            receiveSymbol = rcvSym != "empty" ? rcvSym : "";

            updateMinimumSize();

            MessageManager::callAsync([_this = SafePointer(this)] {
                if (_this) {
                    // Call async to make sure pd obj has updated
                    _this->object->updateBounds();
                }
            });
        }
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();

        auto const b = getLocalBounds();

        bool const selected = object->isSelected() && !cnv->isGraph;
        auto const outlineColour = nvgColour(selected ? colours.objectSelectedOutlineColour : colours.objectOutlineColour);

        auto const strokeColour = nvgColour(colours.guiObjectInternalOutlineColour);
        auto const whiteKeyColour = nanovg::nvgRGB(225, 225, 225);
        auto const blackKeyColour = nanovg::nvgRGB(90, 90, 90);
        auto const activeKeyColour = colours.dataColour;

        nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), whiteKeyColour, outlineColour, getPlugDataLook(*this).getObjectCornerRadius());

        nanovg::nvgStrokeColor(nvg, strokeColour);

        auto const whiteNoteWidth = getWhiteKeyWidth();
        auto const blackNoteWidth = whiteNoteWidth * 0.7f;
        auto const blackKeyHeight = (getHeight() - 2) * 0.66f;
        auto const numWhiteNotes = getNumWhiteKeys();
        auto const numBlackNotes = getNumBlackKeys();
        auto const startOctave = getValue<int>(lowC);
        auto const lowest = startOctave * 12;
        auto const highest = lowest + getValue<int>(octaves) * 12;

        // Fill held white notes
        if (!heldKeys.empty()) {
            nanovg::nvgBeginPath(nvg);
            for (auto& key : heldKeys) {
                if (key < lowest || key >= highest)
                    continue;
                auto pos = getKeyPosition(key - lowest, true);
                if (!MidiMessage::isMidiNoteBlack(key)) {
                    nanovg::nvgRect(nvg, pos.getStart(), 1.0f, whiteNoteWidth, getHeight() - 2.0f);
                }
            }
            nanovg::nvgFillColor(nvg, nvgColour(activeKeyColour));
            nanovg::nvgFill(nvg);
        }

        // Draw outlines for white notes
        nanovg::nvgBeginPath(nvg);
        for (int i = 1; i < numWhiteNotes; i++) {
            nanovg::nvgMoveTo(nvg, i * whiteNoteWidth, 1.0f);
            nanovg::nvgLineTo(nvg, i * whiteNoteWidth, getHeight() - 1.0f);
        }
        nanovg::nvgStroke(nvg);

        // Fill black notes
        nanovg::nvgBeginPath(nvg);
        for (int i = 0; i < numBlackNotes; i++) {
            auto const octave = i / 5 * 12;
            auto pos = getKeyPosition(blackNotes[i % 5] + octave, true);
            nanovg::nvgRect(nvg, pos.getStart(), 1.0f, blackNoteWidth, blackKeyHeight);
        }

        nanovg::nvgFillColor(nvg, blackKeyColour);
        nanovg::nvgFill(nvg);

        // Fill held black notes
        if (!heldKeys.empty()) {
            nanovg::nvgBeginPath(nvg);
            for (auto& key : heldKeys) {
                if (key < lowest || key >= highest)
                    continue;
                auto pos = getKeyPosition(key - lowest, true);
                if (MidiMessage::isMidiNoteBlack(key)) {
                    nanovg::nvgRect(nvg, pos.getStart(), 1.0f, blackNoteWidth, blackKeyHeight);
                }
            }
            nanovg::nvgFillColor(nvg, nvgColour(activeKeyColour.darker(0.5f)));
            nanovg::nvgFill(nvg);
        }

        // Draw octave numbers
        if (!cnv->locked.getValue() && !cnv->editor->isInPluginMode()) {
            auto const fontSizeScaled = b.getHeight() - 2 < 60 ? 13.0f * (b.getHeight() - 2) / 60.0f : 13;
            auto const octaveNumHeight = whiteNoteWidth * 1.2f;
            auto const scaledHeight = jmin(13.0f, b.getHeight() - 2 < 60 ? octaveNumHeight * (b.getHeight() - 2.0f) / 60.0f : octaveNumHeight);
            for (int i = 0; i < getValue<int>(octaves); i++) {
                auto const position = i * 7 * whiteNoteWidth;
                auto text = String(i + startOctave);
                auto rectangle = Rectangle<int>(position, b.getHeight() - scaledHeight, whiteNoteWidth, scaledHeight);
                Fonts::drawText(cnv->editor->getNanoLLGC(), text, rectangle.toFloat(), Fonts::getDefaultFont().withHeight(jmax(4.0f, fontSizeScaled)), Colour(90, 90, 90), Justification::centred);
            }
        }
    }

    void updateSizeProperty() override
    {
        if (auto keyboard = ptr.get<t_fake_keyboard>()) {
            setParameterExcludingListener(sizeProperty, object->getObjectBounds().getHeight());
        }
    }

    Rectangle<int> getPdBounds() override
    {
        if (auto obj = ptr.get<t_fake_keyboard>()) {
            auto* patch = cnv->patch.getRawPointer();

            int x, y, w, h;
            pd::Interface::getObjectBounds(patch, obj.cast<t_gobj>(), &x, &y, &w, &h);

            return Rectangle<int>(x, y, obj->x_space * getNumWhiteKeys(), obj->x_height);
        }

        return { };
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto gobj = ptr.get<t_fake_keyboard>()) {
            auto* patch = cnv->patch.getRawPointer();

            pd::Interface::moveObject(patch, gobj.cast<t_gobj>(), b.getX(), b.getY());
            gobj->x_height = b.getHeight();
        }
    }

    void resized() override
    {
        auto const numWhiteKeys = getNumWhiteKeys();
        auto const newKeyWidth = static_cast<int>(getWidth() / numWhiteKeys);
        if (newKeyWidth > 7) {
            object->setSize(static_cast<int>(numWhiteKeys * getWhiteKeyWidth()) + Object::doubleMargin, object->getHeight());
        }
    }

    void propertyChanged(Value& value) override
    {
        if (value.refersToSameSourceAs(sizeProperty)) {
            auto const* constrainer = getConstrainer();
            auto const height = std::max(getValue<int>(sizeProperty), constrainer->getMinimumHeight());
            setParameterExcludingListener(sizeProperty, height);
            if (auto keyboard = ptr.get<t_fake_keyboard>()) {
                keyboard->x_height = height;
            }
            object->updateBounds();
        } else if (value.refersToSameSourceAs(lowC)) {
            if (auto obj = ptr.get<t_fake_keyboard>())
                obj->x_low_c = getValue<int>(lowC);
            repaint();
        } else if (value.refersToSameSourceAs(keyWidth)) {
            if (auto obj = ptr.get<t_fake_keyboard>())
                obj->x_space = getValue<int>(keyWidth);
            object->updateBounds();
        } else if (value.refersToSameSourceAs(octaves)) {
            if (auto obj = ptr.get<t_fake_keyboard>())
                obj->x_octaves = getValue<int>(octaves);
            updateMinimumSize();
            object->updateBounds();
        } else if (value.refersToSameSourceAs(sendSymbol)) {
            auto const symbol = sendSymbol.toString();
            sendMessage("send", { pd->generateSymbol(symbol) });
        } else if (value.refersToSameSourceAs(receiveSymbol)) {
            auto const symbol = receiveSymbol.toString();
            sendMessage("receive", { pd->generateSymbol(symbol) });
        } else if (value.refersToSameSourceAs(toggleMode)) {
            auto const toggle = getValue<int>(toggleMode);
            sendMessage("toggle", { static_cast<float>(toggle) });
        } else if (value.refersToSameSourceAs(fixedVelocity) || value.refersToSameSourceAs(velocity)) {
            if (auto obj = ptr.get<t_fake_keyboard>())
                obj->x_norm = getValue<bool>(fixedVelocity) ? std::clamp(getValue<int>(velocity), 1, 127) : 0;
        }
    }

    void updateValue()
    {
        StackArray<int, 256> notes = { };
        if (auto obj = ptr.get<t_fake_keyboard>()) {
            memcpy(notes.data(), obj->x_tgl_notes + 12, 244 * sizeof(int));
        }

        auto const numOctaves = getValue<int>(octaves) * 12;
        auto const lowest = getValue<int>(lowC) * 12;

        for (int i = lowest; i <= lowest + numOctaves; i++) {
            if (notes[i] && !heldKeys.contains(i)) {
                heldKeys.insert(i);
                repaint();
            }

            bool keyIsPressed = false;
            for (auto const& [_, key] : clickedKeys) {
                if (key == i) {
                    keyIsPressed = true;
                    break;
                }
            }

            if (!notes[i] && heldKeys.contains(i) && !keyIsPressed) {
                heldKeys.erase(i);
                repaint();
            }
        }
    }

    void receiveNoteOn(int const midiNoteNumber, bool const isOn)
    {
        if (isOn)
            heldKeys.insert(midiNoteNumber - 12);
        else
            heldKeys.erase(midiNoteNumber - 12);

        repaint();
    }

    static bool getNoteFromAtom(pd::Atom const& atom, int& note)
    {
        auto const value = atom.getFloat();
        if (!(value > -1.0f && value < 255.0f))
            return false;

        note = static_cast<int>(value);
        return true;
    }

    void receiveNotesOn(SmallArray<pd::Atom> const& atoms, bool const isOn)
    {
        for (int at = 0; at < atoms.size(); at++) {
            int note = 0;
            if (!getNoteFromAtom(atoms[at], note))
                continue;

            if (isOn)
                heldKeys.insert(note - 12);
            else
                heldKeys.erase(note - 12);
        }
        repaint();
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("float"): {
            int note = 0;
            if (atoms.empty() || !getNoteFromAtom(atoms[0], note))
                break;

            if (auto elseKeyboard = ptr.get<t_fake_keyboard>())
                receiveNoteOn(note, elseKeyboard->x_tgl_notes[note]);
            break;
        }
        case hash("list"): {
            int note = 0;
            if (atoms.size() == 2 && atoms[0].isFloat() && atoms[1].isFloat() && getNoteFromAtom(atoms[0], note)) {
                receiveNoteOn(note, atoms[1].getFloat() > 0);
            }
            break;
        }
        case hash("set"): {
            // not implemented yet
            break;
        }
        case hash("on"): {
            receiveNotesOn(atoms, true);
            break;
        }
        case hash("off"): {
            receiveNotesOn(atoms, false);
            break;
        }
        case hash("lowc"):
        case hash("width"):
        case hash("height"):
        case hash("oct"):
        case hash("8ves"):
        case hash("send"):
        case hash("receive"):
        case hash("toggle"):
        case hash("norm"): {
            updateProperties();
            object->updateIolets();
            repaint();
            break;
        }
        case hash("flush"): {
            // ELSE only flushes notes up to 127
            for (auto const key : toggledKeys) {
                if (key + 12 > 127)
                    sendNoteOff(key);
            }
            toggledKeys.clear();
            repaint();
            break;
        }
        default:
            break;
        }
    }

    std::unique_ptr<ComponentBoundsConstrainer> createConstrainer() override
    {
        // Custom constrainer because a regular ComponentBoundsConstrainer will mess up the aspect ratio
        class KeyboardBoundsConstrainer : public ComponentBoundsConstrainer {
            KeyboardObject* parent;

        public:
            explicit KeyboardBoundsConstrainer(KeyboardObject* parent)
                : parent(parent)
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
                if (isStretchingLeft)
                    bounds.setLeft(jlimit(old.getRight() - getMaximumWidth(), old.getRight() - getMinimumWidth(), bounds.getX()));
                else
                    bounds.setWidth(jlimit(getMinimumWidth(), getMaximumWidth(), bounds.getWidth()));

                if (isStretchingTop)
                    bounds.setTop(jlimit(old.getBottom() - getMaximumHeight(), old.getBottom() - getMinimumHeight(), bounds.getY()));
                else
                    bounds.setHeight(jlimit(getMinimumHeight(), getMaximumHeight(), bounds.getHeight()));

                if (bounds.isEmpty())
                    return;

                auto const numWhiteKeys = parent->getNumWhiteKeys();
                auto const newKeyWidth = roundToInt(static_cast<float>(bounds.getWidth() - Object::doubleMargin) / numWhiteKeys);

                if (newKeyWidth > 7.0f) {
                    parent->keyWidth.setValue(newKeyWidth);
                    bounds.setWidth(numWhiteKeys * newKeyWidth + Object::doubleMargin);
                }

                if ((isStretchingTop || isStretchingBottom) && !(isStretchingLeft || isStretchingRight)) {
                    bounds.setX(old.getX() + (old.getWidth() - bounds.getWidth()) / 2);
                } else if ((isStretchingLeft || isStretchingRight) && !(isStretchingTop || isStretchingBottom)) {
                    bounds.setY(old.getY() + (old.getHeight() - bounds.getHeight()) / 2);
                } else {
                    if (isStretchingLeft)
                        bounds.setX(old.getRight() - bounds.getWidth());

                    if (isStretchingTop)
                        bounds.setY(old.getBottom() - bounds.getHeight());
                }
            }
        };

        return std::make_unique<KeyboardBoundsConstrainer>(this);
    }

    void updateMinimumSize()
    {
        if (auto* constrainer = getConstrainer()) {
            constrainer->setMinimumSize(8 * getNumWhiteKeys(), 10);
        }
    }

    bool hideInlet() override
    {
        auto const rSymbol = receiveSymbol.toString();
        return rSymbol.isNotEmpty() && rSymbol != "empty";
    }

    bool hideOutlet() override
    {
        auto const sSymbol = sendSymbol.toString();
        return sSymbol.isNotEmpty() && sSymbol != "empty";
    }

    void timerCallback() override
    {
        updateValue();
    }

    float getWhiteKeyWidth() const
    {
        return getValue<int>(keyWidth);
    }

    float getNumWhiteKeys() const
    {
        return getValue<int>(octaves) * 7;
    }

    float getNumBlackKeys() const
    {
        return getValue<int>(octaves) * 5;
    }

    Range<float> getKeyPosition(int const midiNoteNumber, bool const isBlackNote) const
    {
        constexpr auto ratio = 0.7f;
        auto const targetKeyWidth = getWhiteKeyWidth();

        static constexpr float notePos[] = { 0.0f, 1 - ratio * 0.6f,
            1.0f, 2 - ratio * 0.4f,
            2.0f,
            3.0f, 4 - ratio * 0.7f,
            4.0f, 5 - ratio * 0.5f,
            5.0f, 6 - ratio * 0.3f,
            6.0f };

        auto const octave = midiNoteNumber / 12;
        auto const note = midiNoteNumber % 12;

        auto start = static_cast<float>(octave) * 7.0f * targetKeyWidth + notePos[note] * targetKeyWidth;
        auto const width = isBlackNote ? ratio * targetKeyWidth : targetKeyWidth;

        return { start, start + width };
    }

    std::pair<int, int> positionToNoteAndVelocity(Point<float> const pos) const
    {
        auto const velocityAt = [fixed = getValue<bool>(fixedVelocity) ? getValue<int>(velocity) : 0](float const depth) {
            return fixed > 0 ? fixed : static_cast<int>(jmax(0.0f, depth) * 127);
        };
        auto constexpr rangeStart = 0;
        auto const rangeEnd = getValue<int>(octaves) * 12;
        auto const whiteNoteLength = getHeight();
        auto const blackNoteLength = 0.7f * whiteNoteLength;

        if (pos.getY() < blackNoteLength) {
            for (int octaveStart = 12 * (rangeStart / 12); octaveStart <= rangeEnd; octaveStart += 12) {
                for (int i = 0; i < 5; ++i) {
                    auto note = octaveStart + blackNotes[i];

                    if (rangeStart <= note && note <= rangeEnd) {
                        if (getKeyPosition(note, true).contains(pos.x)) {
                            return { note, velocityAt(pos.y / blackNoteLength) };
                        }
                    }
                }
            }
        }

        for (int octaveStart = 12 * (rangeStart / 12); octaveStart <= rangeEnd; octaveStart += 12) {
            for (int i = 0; i < 7; ++i) {
                auto note = octaveStart + whiteNotes[i];

                if (note >= rangeStart && note <= rangeEnd) {
                    if (getKeyPosition(note, false).contains(pos.x)) {
                        return { note, velocityAt(pos.y / static_cast<float>(whiteNoteLength)) };
                    }
                }
            }
        }

        return { -1, 0 };
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        auto touchIndex = e.source.getIndex();

        auto [midiNoteNumber, midiNoteVelocity] = positionToNoteAndVelocity(e.position);
        midiNoteNumber += getValue<int>(lowC) * 12;

        clickedKeys[touchIndex] = midiNoteNumber;

        if (e.mods.isShiftDown()) {
            if (toggledKeys.count(midiNoteNumber)) {
                toggledKeys.erase(midiNoteNumber);
                sendNoteOff(midiNoteNumber);
            } else {
                toggledKeys.insert(midiNoteNumber);
                sendNoteOn(midiNoteNumber, midiNoteVelocity);
            }
        } else if (getValue<bool>(toggleMode)) {
            if (heldKeys.count(midiNoteNumber)) {
                heldKeys.erase(midiNoteNumber);
                sendNoteOff(midiNoteNumber);
            } else {
                heldKeys.insert(midiNoteNumber);
                lastKeys[touchIndex] = midiNoteNumber;
                sendNoteOn(midiNoteNumber, midiNoteVelocity);
            }
        } else {
            heldKeys.insert(midiNoteNumber);
            lastKeys[touchIndex] = midiNoteNumber;

            sendNoteOn(midiNoteNumber, midiNoteVelocity);
        }

        repaint();
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        auto touchIndex = e.source.getIndex();

        auto [midiNoteNumber, midiNoteVelocity] = positionToNoteAndVelocity(e.position);
        midiNoteNumber += getValue<int>(lowC) * 12;

        clickedKeys[touchIndex] = midiNoteNumber;

        if (!getValue<bool>(toggleMode) && !e.mods.isShiftDown() && !heldKeys.count(midiNoteNumber)) {
            for (auto& note : heldKeys) {
                sendNoteOff(note);
            }
            if (lastKeys[touchIndex] != midiNoteNumber) {
                heldKeys.erase(lastKeys[touchIndex]);
            }

            lastKeys[touchIndex] = midiNoteNumber;

            heldKeys.insert(midiNoteNumber);
            sendNoteOn(midiNoteNumber, midiNoteVelocity);

            repaint();
        }
    }

    // When dragging over the keyboard, the cursor may leave the keyboard object.
    // If the user ends the drag action (mouse up) when not over the keyboard object,
    // the keyboard will not register the mouse up, and the key will be stuck on.
    // This could possibly be a bug in juce.
    // So we completely replace mouseUpOnKey functionality here, mouseUp() will stop mouseUpOnKey() being called.
    void mouseUp(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        auto touchIndex = e.source.getIndex();
        clickedKeys.erase(touchIndex);

        if (!getValue<bool>(toggleMode) && !e.mods.isShiftDown()) {
            heldKeys.erase(lastKeys[touchIndex]);
            sendNoteOff(lastKeys[touchIndex]);
        }
        repaint();
    }

    void sendNoteOn(int note, int const velocity) const
    {
        note = std::clamp(note + 12, 0, 255);

        StackArray<t_atom, 2> at;
        SETFLOAT(&at[0], note);
        SETFLOAT(&at[1], velocity);

        if (auto obj = this->ptr.get<t_fake_keyboard>()) {
            obj->x_tgl_notes[note] = 1;
            outlet_list(obj->x_out, gensym("list"), 2, at.data());
            // The outlet may have deleted the keyboard
            if (obj.get() && obj->x_send != gensym("") && obj->x_send->s_thing)
                pd_list(obj->x_send->s_thing, gensym("list"), 2, at.data());
        }
    }

    void sendNoteOff(int note) const
    {
        note = std::clamp(note + 12, 0, 255);
        StackArray<t_atom, 2> at;
        SETFLOAT(&at[0], note);
        SETFLOAT(&at[1], 0);

        if (auto obj = this->ptr.get<t_fake_keyboard>()) {
            obj->x_tgl_notes[note] = 0;
            outlet_list(obj->x_out, gensym("list"), 2, at.data());
            if (obj.get() && obj->x_send != gensym("") && obj->x_send->s_thing)
                pd_list(obj->x_send->s_thing, gensym("list"), 2, at.data());
        }
    }
};
