/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once
#include "Utility/Fonts.h"

extern "C" {
void note_initialize(t_fake_note* x);
}

class NoteObject final : public ObjectBase
    , public AsyncUpdater {
    String currentNoteText;
    TextEditor noteEditor;

    Value primaryColour = SynchronousValue();
    Value secondaryColour = SynchronousValue();
    Value useTheme = SynchronousValue();
    Value font = SynchronousValue();
    Value fontSize = SynchronousValue();
    Value bold = SynchronousValue();
    Value italic = SynchronousValue();
    Value underline = SynchronousValue();
    Value fillBackground = SynchronousValue();
    Value justification = SynchronousValue();
    Value outline = SynchronousValue();
    Value receiveSymbol = SynchronousValue();
    Value width = SynchronousValue();

    bool locked : 1;
    bool wasSelectedOnMouseDown : 1 = false;
    bool needsRepaint : 1 = false;

public:
    NoteObject(pd::WeakReference const& obj, Object* object)
        : ObjectBase(obj, object)
    {
        auto const& colours = getThemeColours();

        locked = getValue<bool>(object->locked);

        if (auto note = ptr.get<t_fake_note>()) {
            if (!note->x_init)
                note_initialize(note.get());
        }

        addAndMakeVisible(noteEditor);

        setViewportIgnoreDragFlag(false);

        noteEditor.getProperties().set("NoBackground", true);
        noteEditor.getProperties().set("NoOutline", true);
        noteEditor.setColour(TextEditor::textColourId, colours.canvasTextColour);
        noteEditor.setColour(ScrollBar::thumbColourId, colours.scrollbarThumbColour);

        noteEditor.setAlwaysOnTop(true);
        noteEditor.setMultiLine(true);
        noteEditor.setReturnKeyStartsNewLine(true);
        noteEditor.setScrollbarsShown(false);
        noteEditor.setScrollToShowCursor(true);

        noteEditor.addMouseListener(this, true);
        noteEditor.setReadOnly(true);

        noteEditor.onFocusLost = [this] {
            noteEditor.setText(noteEditor.getText().trim());
            noteEditor.setReadOnly(true);
        };

        noteEditor.onTextChange = [this, object] {
            SmallArray<t_atom> atoms;

            auto words = StringArray::fromTokens(noteEditor.getText(), " ", "\"");
            for (auto const& word : words) {
                atoms.emplace_back();
                SETSYMBOL(&atoms.back(), pd->generateSymbol(word));
            }
            if (noteEditor.getText().endsWith(" ")) {
                atoms.emplace_back();
                SETSYMBOL(&atoms.back(), pd->generateSymbol(" "));
            }

            if (auto note = ptr.get<t_fake_note>()) {
                binbuf_clear(note->x_binbuf);
                binbuf_restore(note->x_binbuf, atoms.size(), atoms.data());
                if (note->x_buf)
                    freebytes(note->x_buf, note->x_bufsize);

                binbuf_gettext(note->x_binbuf, &note->x_buf, &note->x_bufsize);
            }

            object->updateBounds();
            needsRepaint = true;
        };

        objectParameters.addParamInt("Width", cDimensions, &width, var(), true, 1);
        objectParameters.addParamBool("Use theme", cAppearance, &useTheme, { "No", "Yes" }, 0);
        objectParameters.addParamColour("Text", cAppearance, &primaryColour, PlugDataColour::canvasTextColourId);
        objectParameters.addParamBool("Fill background", cAppearance, &fillBackground, { "No", "Yes" }, 0);
        objectParameters.addParamColourBG(&secondaryColour);
        objectParameters.addParamFont("Font", cAppearance, &font, "Inter");
        objectParameters.addParamInt("Font size", cAppearance, &fontSize, 14, true, 1);
        objectParameters.addParamBool("Outline", cAppearance, &outline, { "No", "Yes" }, 0);
        objectParameters.addParamBool("Bold", cAppearance, &bold, { "No", "Yes" }, 0);
        objectParameters.addParamBool("Italic", cAppearance, &italic, { "No", "Yes" }, 0);
        objectParameters.addParamBool("Underline", cAppearance, &underline, { "No", "Yes" }, 0);
        objectParameters.enableWhen(&secondaryColour, &fillBackground);
        objectParameters.disableWhen(&primaryColour, &useTheme);
        objectParameters.disableWhen(&secondaryColour, &useTheme);
        objectParameters.addParamCombo("Justification", cAppearance, &justification, { "Left", "Centered", "Right" }, 1);
        objectParameters.addParamReceiveSymbol(&receiveSymbol);
    }

    bool isTransparent() override
    {
        return true;
    }

    bool hideInlet() override
    {
        // we want to hide the note inlet regardless if it's symbol or not in locked mode
        auto const receiveSym = receiveSymbol.toString();
        if (receiveSym.isEmpty() || receiveSym == "empty")
            return locked;

        return true;
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();

        if (getValue<bool>(fillBackground) || getValue<bool>(outline)) {
            auto const backgroundColour = getValue<bool>(useTheme) ? colours.canvasBackgroundColour : getValue<Colour>(secondaryColour);
            auto const fillColour = getValue<bool>(fillBackground) ? nvgColour(backgroundColour) : nanovg::nvgRGBA(0, 0, 0, 0);
            auto outlineColour = nanovg::nvgRGBA(0, 0, 0, 0);
            if (getValue<bool>(outline)) {
                bool const selected = object->isSelected() && !cnv->isGraph;
                outlineColour = nvgColour(selected ? colours.objectSelectedOutlineColour : colours.objectOutlineColour);
            }
            nanovg::nvgDrawRoundedRect(nvg, 0, 0, getWidth(), getHeight(), fillColour, outlineColour, getPlugDataLook(*this).getObjectCornerRadius());
        }

        cnv->editor->getNanoLLGC()->renderComponent(noteEditor);
    }

    void paint(Graphics& g) override { }

    void update() override
    {
        auto const fontState = [this] { return VarArray { font.getValue(), fontSize.getValue(), bold.getValue(), italic.getValue(), underline.getValue() }; };
        auto const oldFontState = fontState();

        if (auto note = ptr.get<t_fake_note>()) {
            currentNoteText = getNote();
            primaryColour = colourToVar(Colour(note->x_red, note->x_green, note->x_blue));
            secondaryColour = colourToVar(Colour(note->x_bg[0], note->x_bg[1], note->x_bg[2]));
            useTheme = note->x_theme;
            fontSize = note->x_fontsize;

            bold = note->x_bold;
            italic = note->x_italic;
            underline = note->x_underline;
            fillBackground = !note->x_transparent;
            justification = note->x_textjust + 1;
            outline = note->x_outline;
            width = note->x_max_pixwidth;

            if (note->x_fontname && String::fromUTF8(note->x_fontname->s_name).isNotEmpty()) {
                font = String::fromUTF8(note->x_fontname->s_name);
            } else {
                font = "Inter Variable";
            }

            auto const receiveSym = String::fromUTF8(note->x_rcv_raw->s_name);
            receiveSymbol = receiveSym == "empty" ? "" : note->x_rcv_raw->s_name;
        }

        updateJustification();
        if (fontState() != oldFontState)
            updateFont();

        triggerAsyncUpdate();
    }

    void handleAsyncUpdate() override
    {
        auto const newFont = getFont();

        noteEditor.setIndents(0, 2);
        noteEditor.setFont(newFont);
        noteEditor.setText(currentNoteText);
        noteEditor.applyColourToAllText(getTextColour());
        noteEditor.repaint();

        needsRepaint = true;
    }

    Colour getTextColour() const
    {
        return getValue<bool>(useTheme) ? getThemeColours().canvasTextColour : getValue<Colour>(primaryColour);
    }

    void setUseTheme(bool const theme)
    {
        if (auto note = ptr.get<t_fake_note>())
            note->x_theme = theme;
        setParameterExcludingListener(useTheme, theme);
        noteEditor.applyColourToAllText(getTextColour());
        needsRepaint = true;
        repaint();
    }

    void lookAndFeelChanged() override
    {
        noteEditor.applyColourToAllText(getTextColour());
    }

    void updateJustification()
    {
        switch (getValue<int>(justification)) {
        case 2:
            noteEditor.setJustification(Justification::centredTop);
            noteEditor.setBorder({ 1, 3, 1, 7 });
            break;
        case 3:
            noteEditor.setJustification(Justification::topRight);
            noteEditor.setBorder({ 1, 0, 1, 9 });
            break;
        default:
            noteEditor.setJustification(Justification::topLeft);
            noteEditor.setBorder({ 1, 7, 1, 0 });
            break;
        }
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());

        if (auto note = ptr.get<t_fake_note>()) {
            setParameterExcludingListener(width, var(note->x_max_pixwidth));
        }
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        wasSelectedOnMouseDown = object->isSelected();
    }

    void mouseUp(MouseEvent const& e) override
    {
        if (!locked && wasSelectedOnMouseDown && !e.mouseWasDraggedSinceMouseDown()) {
            noteEditor.setReadOnly(false);
            noteEditor.grabKeyboardFocus();
        }
    }

    void lock(bool const isLocked) override
    {
        locked = isLocked;
        needsRepaint = true;

        noteEditor.setInterceptsMouseClicks(!isLocked, !isLocked);
        object->updateIolets();
    }

    void resized() override
    {
        noteEditor.setBounds(getLocalBounds().withTrimmedRight(-6));
    }

    void mouseEnter(MouseEvent const& e) override
    {
        needsRepaint = true;
        repaint();
    }

    void mouseExit(MouseEvent const& e) override
    {
        needsRepaint = true;
        repaint();
    }

    bool canReceiveMouseEvent(int x, int y) override
    {
        return !locked;
    }

    bool isEditorShown() override
    {
        return !noteEditor.isReadOnly();
    }

    int getTextHeightForWidth(int const width)
    {
        auto const editorBounds = noteEditor.getBounds();
        noteEditor.setBounds(editorBounds.getX(), editorBounds.getY(), width + 6, 1);
        auto const textHeight = noteEditor.getTextHeight();
        noteEditor.setBounds(editorBounds);

        return textHeight;
    }

    Rectangle<int> getPdBounds() override
    {
        auto const stringWidth = CachedFontStringWidth::get()->calculateStringWidth(getFont(), getNote()) + 12;

        if (auto note = ptr.get<t_fake_note>()) {
            int const width = note->x_resized ? note->x_max_pixwidth : stringWidth;

            return { note->x_obj.te_xpix, note->x_obj.te_ypix, width, getTextHeightForWidth(width) + 2 };
        }

        return { };
    }

    std::unique_ptr<ComponentBoundsConstrainer> createConstrainer() override
    {
        class NoteObjectBoundsConstrainer : public ComponentBoundsConstrainer {
        public:
            NoteObject* noteObject;
            Object* object;

            NoteObjectBoundsConstrainer(Object* obj, NoteObject* parent)
                : noteObject(parent)
                , object(obj)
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
                bool isStretchingTop,
                bool isStretchingLeft,
                bool isStretchingBottom,
                bool isStretchingRight) override
            {
                if (auto note = noteObject->ptr.get<t_fake_note>()) {
                    note->x_resized = 1;
                    note->x_max_pixwidth = bounds.getWidth() - Object::doubleMargin;
                }

                // getPdBounds() measures the text at the new width for us
                bounds = object->gui->getPdBounds().expanded(Object::margin) + object->cnv->canvasOrigin;
            }
        };

        return std::make_unique<NoteObjectBoundsConstrainer>(object, this);
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto note = ptr.get<t_fake_note>()) {
            auto* patch = cnv->patch.getRawPointer();

            note->x_max_pixwidth = b.getWidth();
            note->x_height = b.getHeight();
            pd::Interface::moveObject(patch, note.cast<t_gobj>(), b.getX(), b.getY());
        }
    }

    String getNote() const
    {
        if (auto note = ptr.get<t_fake_note>()) {
            // Get string and unescape characters
            return String::fromUTF8(note->x_buf, note->x_bufsize).trim().replace("\\ ", " ").replace("\\,", ",").replace("\\;", ";");
        }

        return { };
    }

    void propertyChanged(Value& v) override
    {
        if (v.refersToSameSourceAs(width)) {
            auto const* constrainer = getConstrainer();
            auto const newWidth = std::max(getValue<int>(width), constrainer->getMinimumWidth());

            setParameterExcludingListener(width, var(newWidth));

            if (auto note = ptr.get<t_fake_note>()) {
                note->x_max_pixwidth = newWidth;
                note->x_resized = 1;
            }

            object->updateBounds();
        } else if (v.refersToSameSourceAs(primaryColour)) {
            if (auto note = ptr.get<t_fake_note>())
                colourToHexArray(getValue<Colour>(primaryColour), &note->x_red);
            setUseTheme(false); // like ELSE's colour messages, picking a colour switches the theme off
        } else if (v.refersToSameSourceAs(secondaryColour)) {
            if (auto note = ptr.get<t_fake_note>())
                colourToHexArray(getValue<Colour>(secondaryColour), note->x_bg);
            setUseTheme(false);
        } else if (v.refersToSameSourceAs(useTheme)) {
            setUseTheme(getValue<bool>(useTheme));
        } else if (v.refersToSameSourceAs(fontSize)) {
            if (auto note = ptr.get<t_fake_note>())
                note->x_fontsize = getValue<int>(fontSize);
            updateFont();
        } else if (v.refersToSameSourceAs(bold)) {
            if (auto note = ptr.get<t_fake_note>()) {
                note->x_bold = getValue<int>(bold);
                note->x_fontface = note->x_bold + 2 * note->x_italic + 4 * note->x_outline;
            }
            updateFont();
        } else if (v.refersToSameSourceAs(italic)) {
            if (auto note = ptr.get<t_fake_note>()) {
                note->x_italic = getValue<int>(italic);
                note->x_fontface = note->x_bold + 2 * note->x_italic + 4 * note->x_outline;
            }
            updateFont();
        } else if (v.refersToSameSourceAs(underline)) {
            if (auto note = ptr.get<t_fake_note>()) {
                note->x_underline = getValue<int>(underline);
                note->x_fontface = note->x_bold + 2 * note->x_italic + 4 * note->x_outline;
            }
            updateFont();
        } else if (v.refersToSameSourceAs(fillBackground)) {
            if (auto note = ptr.get<t_fake_note>())
                note->x_transparent = !getValue<int>(fillBackground);
            needsRepaint = true;
            repaint();
        } else if (v.refersToSameSourceAs(receiveSymbol)) {
            auto const receive = receiveSymbol.toString();
            sendMessage("receive", { pd->generateSymbol(receive) });
        } else if (v.refersToSameSourceAs(justification)) {
            if (auto note = ptr.get<t_fake_note>())
                note->x_textjust = getValue<int>(justification) - 1;
            updateJustification();
            updateFont();
        } else if (v.refersToSameSourceAs(outline)) {
            if (auto note = ptr.get<t_fake_note>()) {
                note->x_outline = getValue<int>(outline);
                note->x_fontface = note->x_bold + 2 * note->x_italic + 4 * note->x_outline;
            }
            updateFont();
        } else if (v.refersToSameSourceAs(font)) {
            auto const fontName = font.toString();
            if (auto note = ptr.get<t_fake_note>())
                note->x_fontname = gensym(fontName.toRawUTF8());
            updateFont();
        }
    }

    Font getFont() const
    {
        auto const isBold = getValue<bool>(bold);
        auto const isItalic = getValue<bool>(italic);
        auto const isUnderlined = getValue<bool>(underline);
        auto const fontHeight = getValue<int>(fontSize);

        auto const style = isBold * Font::bold | isItalic * Font::italic | isUnderlined * Font::underlined;
        auto const typefaceName = font.toString();

        if (typefaceName.isEmpty() || typefaceName == "Inter") {
            return Fonts::getDefaultFont().withStyle(style).withHeight(fontHeight);
        }

        // Check if a system typeface exists, before we start searching for a font file
        // We do this because it's the most common case, and finding font files is slow
        auto typeface = Font(FontOptions(typefaceName, static_cast<float>(fontHeight), style));
        if (typeface.getTypefacePtr() != nullptr) {
            return typeface;
        }

        auto currentFile = cnv->patch.getCurrentFile();
        if (currentFile.exists() && !currentFile.isRoot()) {
            // Check if there is a patch font loaded via the patch loading
            if (auto const patchFont = Fonts::findFont(currentFile, typefaceName); patchFont.has_value())
                return patchFont->withStyle(style).withHeight(fontHeight);
        }

        return typeface;
    }

    void updateFont()
    {
        noteEditor.applyFontToAllText(getFont());
        object->updateBounds();
        needsRepaint = true;
        repaint();
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("font"): {
            if (auto note = ptr.get<t_fake_note>()) {
                setParameterExcludingListener(font, String::fromUTF8(note->x_fontname->s_name));
            }

            updateFont();
            break;
        }
        case hash("italic"): {
            if (auto note = ptr.get<t_fake_note>()) {
                setParameterExcludingListener(italic, note->x_italic);
            }
            updateFont();
            break;
        }
        case hash("size"): {
            if (auto note = ptr.get<t_fake_note>()) {
                setParameterExcludingListener(fontSize, note->x_fontsize);
            }
            updateFont();
            break;
        }
        case hash("underline"): {
            if (auto note = ptr.get<t_fake_note>()) {
                setParameterExcludingListener(underline, note->x_underline);
            }
            updateFont();
            break;
        }
        case hash("bold"): {
            if (auto note = ptr.get<t_fake_note>()) {
                setParameterExcludingListener(bold, note->x_bold);
            }
            updateFont();
            break;
        }
        case hash("prepend"):
        case hash("append"):
        case hash("set"): {
            noteEditor.setText(getNote());
            object->updateBounds();
            needsRepaint = true;
            break;
        }
        case hash("colors"):
        case hash("bgcolor"):
            if (auto note = ptr.get<t_fake_note>()) {
                setParameterExcludingListener(secondaryColour, colourToVar(Colour(note->x_bg[0], note->x_bg[1], note->x_bg[2])));
                setParameterExcludingListener(fillBackground, !note->x_transparent);
            }
            [[fallthrough]];
        case hash("textcolor"):
        case hash("color"):
        case hash("theme"): {
            if (auto note = ptr.get<t_fake_note>()) {
                setParameterExcludingListener(primaryColour, colourToVar(Colour(note->x_red, note->x_green, note->x_blue)));
                setParameterExcludingListener(useTheme, note->x_theme);
            }
            noteEditor.applyColourToAllText(getTextColour());
            repaint();
            break;
        }
        case hash("just"): {
            if (auto note = ptr.get<t_fake_note>()) {
                setParameterExcludingListener(justification, note->x_textjust + 1);
            }
            updateJustification();
            updateFont();
            break;
        }
        case hash("width"): {
            object->updateBounds();
            break;
        }
        case hash("outline"): {
            if (auto note = ptr.get<t_fake_note>()) {
                setParameterExcludingListener(outline, note->x_outline);
            }
            repaint();
            break;
        }
        case hash("receive"): {
            if (atoms.size() >= 1 && atoms[0].isSymbol())
                setParameterExcludingListener(receiveSymbol, atoms[0].toString());
            break;
        }
        case hash("transparent"): {
            if (auto note = ptr.get<t_fake_note>())
                setParameterExcludingListener(fillBackground, !note->x_transparent);
            repaint();
            break;
        }
        default:
            break;
        }
    }
};
