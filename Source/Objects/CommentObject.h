/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class CommentObject final : public ObjectBase
    , public KeyListener
    , public TextEditor::Listener {

    bool locked;

    Value sizeProperty = SynchronousValue();

    std::unique_ptr<TextEditor> editor;
    BorderSize<int> border = BorderSize<int>(1, 0, 1, 0);
    String objectText;

    CachedTextLayout layout;

public:
    CommentObject(pd::WeakReference const& obj, Object* object)
        : ObjectBase(obj, object)
    {
        objectParameters.addParamInt("Width (chars)", cDimensions, &sizeProperty, 0, true, 0);
        locked = getValue<bool>(object->locked);

        setViewportIgnoreDragFlag(false);
        updateTextLayout();
    }

    bool isTransparent() override
    {
        return true;
    }

    void update() override
    {
        objectText = getText().toString().trimEnd();

        if (auto obj = ptr.get<t_text>()) {
            sizeProperty = TextObjectHelper::getWidthInChars(obj.get());
        }

        updateTextLayout();
    }

    void render(NVGcontext* nvg) override
    {
        auto const bounds = getLocalBounds();

        auto& llgc = *cnv->editor->getNanoLLGC();
        if (editor) {
            llgc.renderComponent(*editor);
        } else {
            Graphics g(llgc);
            auto const textBounds = border.subtractedFrom(bounds).toFloat();
            NVGGraphicsContext::ScopedAnchoredDraw anchor(llgc, textBounds);
            layout.draw(g, textBounds);
        }
    }

    void mouseEnter(MouseEvent const&) override
    {
        repaint();
    }

    void mouseExit(MouseEvent const&) override
    {
        repaint();
    }

    void hideEditor() override
    {
        if (editor != nullptr) {
            std::unique_ptr<TextEditor> outgoingEditor;
            std::swap(outgoingEditor, editor);

            auto newText = outgoingEditor->getText();

            newText = TextObjectHelper::fixNewlines(newText);

            if (objectText != newText) {
                objectText = newText;
                object->updateBounds(); // Recalculate bounds
                setPdBounds(object->getObjectBounds());
                setSymbol(objectText);
                cnv->synchronise();
            }
            outgoingEditor.reset();
            repaint();
        }
    }

    bool isEditorShown() override
    {
        return editor != nullptr;
    }

    void showEditor() override
    {
        if (editor == nullptr) {
            editor.reset(TextObjectHelper::createTextEditor(object, Fonts::getPatchFont(14.5f, cnv->getPatchFontScale()).withHorizontalScale(calculateHorizontalScale()), objectText));
            editor->setColour(TextEditor::textColourId, getThemeColours().commentTextColour);

            editor->setBorder(border);
            editor->setBounds(getLocalBounds().withTrimmedRight(-2));
            editor->addListener(this);
            editor->addKeyListener(this);
            editor->selectAll();
            editor->setJustification(Justification::centredLeft);

            addAndMakeVisible(editor.get());
            editor->grabKeyboardFocus();

            editor->onFocusLost = [this] {
                hideEditor();
            };

            object->updateBounds();
            repaint();
        }
    }

    Rectangle<int> getPdBounds() override
    {
        updateTextLayout(); // make sure layout height is updated

        auto const textBounds = getTextSize();

        int x = 0, y = 0, w, h;
        if (auto obj = ptr.get<t_gobj>()) {
            auto* cnvPtr = cnv->patch.getRawPointer();
            pd::Interface::getObjectBounds(cnvPtr, obj.get(), &x, &y, &w, &h);
        }

        return { x, y, textBounds.getWidth(), std::max<int>(textBounds.getHeight(), 15 * cnv->getPatchFontScale()) + 4 };
    }

    // Gives monospaced fonts the character width that Pd uses
    float calculateHorizontalScale() const
    {
        auto const font = Fonts::getPatchFont(14.5f, cnv->getPatchFontScale());
        auto const charWidth = CachedStringWidth::calculateSingleLineWidth(font, "M");
        auto const isMonospaced = approximatelyEqual(charWidth, CachedStringWidth::calculateSingleLineWidth(font, "i"));

        auto glist = cnv->patch.getPointer();
        return glist && isMonospaced ? std::clamp(glist_fontwidth(glist.get()) / charWidth, 0.94f, 1.06f) : 1.0f;
    }

    Rectangle<int> getTextSize()
    {
        auto const objText = editor ? editor->getText() : objectText;

        int fontWidth = 7;
        int charWidth = 0;
        if (auto obj = ptr.get<t_text>()) {
            charWidth = TextObjectHelper::getWidthInChars(obj.get());
            fontWidth = glist_fontwidth(cnv->patch.getRawPointer());
        }

        int const idealWidth = CachedStringWidth::calculateStringWidth(Fonts::getPatchFont(14.5f, cnv->getPatchFontScale()).withHorizontalScale(calculateHorizontalScale()), objText) + 2;

        // We want to adjust the width so ideal text with aligns with fontWidth
        int const offset = idealWidth % fontWidth;

        int textWidth;
        if (objText.isEmpty()) { // If text is empty, set to minimum width
            textWidth = std::max(charWidth, 6) * fontWidth;
        } else if (charWidth == 0) { // If width is set to automatic, calculate based on text width
            textWidth = std::clamp(idealWidth, 2 * fontWidth, fontWidth * 60);
        } else { // If width was set manually, calculate what the width is
            textWidth = std::max(charWidth, 2) * fontWidth + offset;
        }

        return { textWidth, layout.getHeight() };
    }

    void lookAndFeelChanged() override
    {
        updateTextLayout();
    }

    void updateTextLayout()
    {
        auto const objText = editor ? editor->getText() : objectText;
        auto const colour = getThemeColours().commentTextColour;
        int const textWidth = getTextSize().getWidth();

        AttributedString attributedText(objText);
        attributedText.setColour(colour);
        attributedText.setFont(Fonts::getPatchFont(14.5f, cnv->getPatchFontScale()).withHorizontalScale(calculateHorizontalScale()));
        attributedText.setJustification(Justification::centredLeft);
        attributedText.setWordWrap(AttributedString::byChar);
        if (layout.update(attributedText, textWidth))
            repaint();
    }

    std::unique_ptr<ComponentBoundsConstrainer> createConstrainer() override
    {
        return TextObjectHelper::createConstrainer(object);
    }

    ResizeDirection getAllowedResizeDirections() const override
    {
        return ResizeDirection::HorizontalOnly;
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = cnv->patch.getRawPointer();
            pd::Interface::moveObject(patch, gobj.get(), b.getX(), b.getY());

            if (TextObjectHelper::getWidthInChars(gobj.cast<t_text>())) {
                TextObjectHelper::setWidthInChars(gobj.get(), b.getWidth() / glist_fontwidth(patch));
            }
        }
    }

    void updateSizeProperty() override
    {
        setPdBounds(object->getObjectBounds());

        if (auto text = ptr.get<t_text>()) {
            setParameterExcludingListener(sizeProperty, TextObjectHelper::getWidthInChars(text.get()));
        }
    }

    void propertyChanged(Value& v) override
    {
        if (v.refersToSameSourceAs(sizeProperty)) {
            auto const width = getValue<int>(sizeProperty);

            setParameterExcludingListener(sizeProperty, width);

            if (auto text = ptr.get<t_text>()) {
                TextObjectHelper::setWidthInChars(text.get(), width);
            }

            object->updateBounds();
        }
    }

    void setSymbol(String const& value)
    {
        if (auto comment = ptr.get<t_text>()) {
            auto* cstr = value.toRawUTF8();
            auto* canvas = cnv->patch.getRawPointer();
            pd::Interface::renameObject(canvas, comment.cast<t_gobj>(), cstr, value.getNumBytesAsUTF8());
        }
    }

    void lock(bool const isLocked) override
    {
        locked = isLocked;
        repaint();
    }

    bool canReceiveMouseEvent(int, int) override
    {
        return !locked;
    }

    bool keyPressed(KeyPress const& key, Component*) override
    {
        if (key.getKeyCode() == KeyPress::returnKey && editor && key.getModifiers().isShiftDown()) {
            int caretPosition = editor->getCaretPosition();
            auto text = editor->getText();

            if (!editor->getHighlightedRegion().isEmpty())
                return false;

            if (text[caretPosition - 1] == ';') {
                text = text.substring(0, caretPosition) + "\n" + text.substring(caretPosition);
                caretPosition += 1;
            } else {
                text = text.substring(0, caretPosition) + ";\n" + text.substring(caretPosition);
                caretPosition += 2;
            }

            editor->setText(text);
            editor->setCaretPosition(caretPosition);
            return true;
        }
        return false;
    }

    void resized() override
    {
        updateTextLayout();

        if (editor) {
            editor->setBounds(getLocalBounds().withTrimmedRight(-2));
        }
    }

    void textEditorReturnKeyPressed(TextEditor&) override
    {
        cnv->grabKeyboardFocus();
    }

    // For resize-while-typing behaviour
    void textEditorTextChanged(TextEditor&) override
    {
        object->updateBounds();
    }
};
