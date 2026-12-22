/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

// Text shaping is expensive and objects ask for their layout on every sync, so only redo it when the input changes
struct CachedTextLayout {
    // Returns false if the text and width are the same as last time
    bool update(AttributedString const& text, float const width)
    {
        if (width == lastWidth && isSameText(text, lastText))
            return false;

        lastText = text;
        lastWidth = width;
        layout.createLayout(text, width);
        return true;
    }

    void draw(Graphics& g, Rectangle<float> const area) const { layout.draw(g, area); }
    int getHeight() const
    {
        // The layout ignores lines without glyphs, so a trailing line break doesn't add a line
        auto height = layout.getHeight();
        if (layout.getNumLines() == 0)
            return static_cast<int>(height);

        auto const text = lastText.getText();
        int trailingBreaks = 0;
        for (int i = text.length(); --i >= 0 && text[i] == '\n';)
            trailingBreaks++;

        auto const& line = layout.getLine(0);
        return static_cast<int>(height + trailingBreaks * (line.ascent + line.descent) + 0.01f); // whole pixels can add up to slightly less
    }

private:
    static bool isSameText(AttributedString const& a, AttributedString const& b)
    {
        if (a.getText() != b.getText() || a.getNumAttributes() != b.getNumAttributes() || a.getJustification() != b.getJustification()
            || a.getWordWrap() != b.getWordWrap() || a.getLineSpacing() != b.getLineSpacing() || a.getReadingDirection() != b.getReadingDirection())
            return false;

        for (int i = 0; i < a.getNumAttributes(); i++) {
            auto const& x = a.getAttribute(i);
            auto const& y = b.getAttribute(i);
            if (x.range != y.range || x.font != y.font || x.colour != y.colour)
                return false;
        }
        return true;
    }

    TextLayout layout;
    AttributedString lastText;
    float lastWidth = -1.0f;
};

struct TextObjectHelper {

    static int getWidthInChars(t_text* ptr)
    {
        return ptr->te_width;
    }

    static int setWidthInChars(void* ptr, int const newWidth)
    {
        return static_cast<t_text*>(ptr)->te_width = newWidth;
    }

    static std::unique_ptr<ComponentBoundsConstrainer> createConstrainer(Object* object)
    {
        class TextObjectBoundsConstrainer : public ComponentBoundsConstrainer {
        public:
            Object* object;

            explicit TextObjectBoundsConstrainer(Object* parent)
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
                bool isStretchingTop,
                bool const isStretchingLeft,
                bool isStretchingBottom,
                bool isStretchingRight) override
            {
                // Remove margin
                auto const newBounds = bounds.reduced(Object::margin);
                auto const oldBounds = old.reduced(Object::margin);
                auto const maxIolets = std::max<int>({ 1, object->numInputs, object->numOutputs });

                // Set new width
                if (auto ptr = object->gui->ptr.get<t_gobj>()) {
                    auto* patch = object->cnv->patch.getRawPointer();
                    auto const fontWidth = glist_fontwidth(patch);
                    auto const minimumWidth = std::max(1, maxIolets * 18 / fontWidth);
                    TextObjectHelper::setWidthInChars(object->getPointer(), std::max(minimumWidth, newBounds.getWidth() / fontWidth));
                }

                bounds = object->gui->getPdBounds().expanded(Object::margin) + object->cnv->canvasOrigin;

                // If we're resizing the left edge, move the object left
                if (isStretchingLeft) {
                    auto const x = oldBounds.getRight() - (bounds.getWidth() - Object::doubleMargin);
                    auto const y = oldBounds.getY(); // don't allow y resize

                    if (auto ptr = object->gui->ptr.get<t_gobj>()) {
                        auto* patch = object->cnv->patch.getRawPointer();
                        pd::Interface::moveObject(patch, ptr.get(), x - object->cnv->canvasOrigin.x, y - object->cnv->canvasOrigin.y);
                    }

                    bounds = object->gui->getPdBounds().expanded(Object::margin) + object->cnv->canvasOrigin;
                }
            }
        };

        return std::make_unique<TextObjectBoundsConstrainer>(object);
    }

    static String trimEndKeepingEscapes(String const& text)
    {
        auto trimmed = text.trimEnd();

        int slashes = 0;
        for (int i = trimmed.length() - 1; i >= 0 && trimmed[i] == '\\'; --i)
            slashes++;
        if (slashes % 2 == 1 && trimmed.length() < text.length())
            trimmed += text[trimmed.length()];

        return trimmed;
    }

    // Pd puts a line break after every semicolon, any other line break is just a separator
    static String fixNewlines(String const& text)
    {
        String result;
        bool escaped = false, afterSemicolon = false;
        for (auto c : text) {
            if (c == '\r')
                continue;
            if (c == '\n')
                c = ' ';
            if (c == ' ' && afterSemicolon)
                continue;

            afterSemicolon = !escaped && c == ';';
            escaped = !escaped && c == '\\';
            result += c;
            if (afterSemicolon)
                result += '\n';
        }

        return trimEndKeepingEscapes(result);
    }

    static String fixMissingSpace(String text)
    {
        static String const operatorChars = "+-*/% <=>!|&~";
        auto toCheck = text.upToFirstOccurrenceOf(" ", false, false);

        int opEnd = 0;
        while (opEnd < toCheck.length() && operatorChars.containsChar(toCheck[opEnd]))
            opEnd++;

        if (opEnd > 0 && opEnd < toCheck.length() && toCheck.substring(opEnd).containsOnly("0123456789"))
            return toCheck.substring(0, opEnd) + " " + text.substring(opEnd);

        return text;
    }

    static TextEditor* createTextEditor(Object* object, Font const& f, String const& text)
    {
        auto* editor = new TextEditor;
        editor->applyFontToAllText(f);

        object->copyAllExplicitColoursTo(*editor);
        editor->setColour(TextEditor::textColourId, getThemeColours(*object).canvasTextColour);
        editor->setColour(TextEditor::backgroundColourId, Colours::transparentBlack);
        editor->setColour(TextEditor::focusedOutlineColourId, Colours::transparentBlack);

        editor->setAlwaysOnTop(true);
        editor->setMultiLine(true);
        editor->setReturnKeyStartsNewLine(false);
        editor->setScrollbarsShown(false);
        editor->setIndents(0, 0);
        editor->setScrollToShowCursor(false);
        editor->setTrailingWhitespacesShouldFit(false); // wrap like the TextLayout that draws the box
        editor->setJustification(Justification::centredLeft);
        editor->getProperties().set("NoOutline", true);
        editor->setText(text, false);
        editor->onEscapeKey = [editor, object, text] {
            auto* target = object; // closing the editor destroys this lambda
            editor->setText(text, false);
            target->cnv->grabKeyboardFocus();
            target->updateBounds();
        };

        return editor;
    }
};

// Text base class that text objects with special implementation details can derive from
class TextObjectBase : public ObjectBase
    , public TextEditor::Listener
    , public KeyListener {

protected:
    std::unique_ptr<TextEditor> editor;
    BorderSize<int> border = BorderSize<int>(1, 6, 1, 4);

    CachedTextLayout layout;

    Value sizeProperty = SynchronousValue();
    String objectText;
    bool canBeClicked = false;
    bool isValid = true;
    bool isLocked;

public:
    TextObjectBase(pd::WeakReference const& obj, Object* parent, bool const valid = true)
        : ObjectBase(obj, parent)
        , isValid(valid)
    {
        objectText = TextObjectHelper::trimEndKeepingEscapes(getText().toString());

        isLocked = getValue<bool>(cnv->locked);

        objectParameters.addParamInt("Width (chars)", cDimensions, &sizeProperty, var(), true, 0);

        setViewportIgnoreDragFlag(false);
        lookAndFeelChanged();
    }

    ~TextObjectBase() override = default;

    void update() override
    {
        if (auto obj = ptr.get<t_text>()) {
            sizeProperty = TextObjectHelper::getWidthInChars(obj.get());
            canBeClicked = zgetfn(&obj->te_g.g_pd, gensym("click")) != nullptr;
        }
        setRepaintsOnMouseActivity(canBeClicked);
    }

    void lookAndFeelChanged() override
    {
        updateTextLayout();
    }

    void render(NVGcontext* nvg) override
    {
        auto const& colours = getThemeColours();

        auto const b = getLocalBounds();
        auto const bg = colours.textObjectBackgroundColour;

        auto finalOutlineColour = nvgColour(object->isSelected() ? colours.objectSelectedOutlineColour : colours.objectOutlineColour);
        auto finalBackgroundColour = nvgColour(colours.textObjectBackgroundColour);
        auto const outlineCol = object->isSelected() ? nvgColour(colours.objectSelectedOutlineColour) : finalOutlineColour;

        // render invalid text objects with red outline & semi-transparent background
        if (!isValid) {
            finalOutlineColour = nvgColour(object->isSelected() ? Colours::red.brighter(1.5f) : Colours::red);
            finalBackgroundColour = nvgColour(colours.objectOutlineColour.withMultipliedAlpha(0.2f));
        } else if ((canBeClicked || getPatch()) && isMouseOver() && getValue<bool>(cnv->locked)) {
            finalBackgroundColour = nvgColour(bg.contrasting(bg.getBrightness() > 0.5f ? 0.03f : 0.05f));
        }

        nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), finalBackgroundColour, finalOutlineColour, getPlugDataLook(*this).getObjectCornerRadius());

        // if the object is valid & iolet area colour is differnet from background colour
        // draw two non-rounded rectangles at top / bottom
        // scissor with rounded rectangle
        //   ┌──────────────────┐
        //   │┼┼┼┼┼┼┼┼┼┼┼┼┼┼┼┼┼┼│
        //   ├──────────────────┤
        //   │                  │
        //   │      object      │
        //   │                  │
        //   ├──────────────────┤
        //   │┼┼┼┼┼┼┼┼┼┼┼┼┼┼┼┼┼┼│
        //   └──────────────────┘

        auto ioletAreaColour = nvgColour(colours.ioletAreaColour);
        bool const hasIoletArea = ioletAreaColour.r != bg.getRed() || ioletAreaColour.g != bg.getGreen() || ioletAreaColour.b != bg.getBlue() || ioletAreaColour.a != bg.getAlpha();

        if (isValid && hasIoletArea) {
            nanovg::nvgFillColor(nvg, ioletAreaColour);
            nanovg::nvgBeginPath(nvg);
            nanovg::nvgRoundedRectVarying(nvg, 0, 0, getWidth(), 3.5f, Corners::defaultCornerRadius, Corners::defaultCornerRadius, 0.0f, 0.0f);
            nanovg::nvgFill(nvg);

            nanovg::nvgBeginPath(nvg);
            nanovg::nvgRoundedRectVarying(nvg, 0, getHeight() - 3.5f, getWidth(), 3.5f, 0.0f, 0.0f, Corners::defaultCornerRadius, Corners::defaultCornerRadius);
            nanovg::nvgFill(nvg);

            nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), nanovg::nvgRGBA(0, 0, 0, 0), outlineCol, getPlugDataLook(*this).getObjectCornerRadius());
        }

        auto& llgc = *cnv->editor->getNanoLLGC();

        if (editor && editor->isVisible()) {
            llgc.renderComponent(*editor);
        } else {
            Graphics g(llgc);
            auto const textBounds = getLocalBounds().reduced(6, 0).toFloat();
            NVGGraphicsContext::ScopedAnchoredDraw anchor(llgc, textBounds);
            layout.draw(g, textBounds);
        }
    }

    // Override to cancel default behaviour
    void lock(bool const locked) override
    {
        isLocked = locked;
    }

    void textEditorReturnKeyPressed(TextEditor& ed) override
    {
        if (editor != nullptr) {
            cnv->grabKeyboardFocus();
        }
    }

    void textEditorTextChanged(TextEditor& ed) override
    {
        object->updateBounds();
    }

    Rectangle<int> getPdBounds() override
    {
        updateTextLayout(); // make sure layout height is updated

        auto const textBounds = getTextSize();

        int x = 0, y = 0, w, h;
        if (auto obj = ptr.get<t_gobj>()) {
            auto* cnvPtr = cnv->patch.getRawPointer();
            if (!cnvPtr)
                return { x, y, textBounds.getWidth(), std::max<int>(textBounds.getHeight(), 15 * cnv->getPatchFontScale()) + 5 };

            pd::Interface::getObjectBounds(cnvPtr, obj.get(), &x, &y, &w, &h);
        }

        return { x, y, textBounds.getWidth(), std::max<int>(textBounds.getHeight(), 15 * cnv->getPatchFontScale()) + 5 };
    }

    virtual Rectangle<int> getTextSize()
    {
        auto objText = editor ? editor->getText() : objectText;

        if (editor && cnv->suggestor) {
            cnv->suggestor->updateSuggestions(objText);
            if (cnv->suggestor->getText().isNotEmpty()) {
                objText = cnv->suggestor->getText();
            }
        }

        int fontWidth = 7;
        int charWidth = 0;
        if (auto obj = ptr.get<t_text>()) {
            charWidth = TextObjectHelper::getWidthInChars(obj.get());
            fontWidth = glist_fontwidth(cnv->patch.getRawPointer());
        }

        // Calculating string width is expensive, so we cache all the strings that we already calculated the width for
        int const idealWidth = CachedStringWidth::calculateStringWidth(Fonts::getPatchFont(15, cnv->getPatchFontScale()), objText) + 13;

        int textWidth;
        if (objText.isEmpty()) { // If text is empty, set to minimum width
            textWidth = std::max(charWidth, 6) * fontWidth;
        } else if (charWidth == 0) { // If width is set to automatic, calculate based on text width
            textWidth = std::clamp(idealWidth, fontWidth, fontWidth * 60);
        } else { // If width was set manually, calculate what the width is
            // We want to adjust the width so ideal text with aligns with fontWidth
            int const offset = (idealWidth - 5) % fontWidth;
            textWidth = charWidth * fontWidth + offset + 5;
        }

        auto const maxIolets = std::max(object->numInputs, object->numOutputs);
        textWidth = std::max(textWidth, maxIolets * 18);

        return { textWidth, layout.getHeight() };
    }

    // Builds an AttributedString that colours the tokens of a Pd object's text like the editor does
    // (object name, flags, math-expression arguments). Shared by text-based objects so they can build
    // their TextLayout directly.
    static AttributedString getSyntaxHighlightedString(Component const& context, String const& text, Font const& font, Colour const& colour, Colour const& nameColour)
    {
        auto attributedText = AttributedString();
        auto lines = StringArray::fromLines(text);

        auto const flagColour = colour.interpolatedWith(::getThemeColours(context).signalColour, 0.7f);
        auto const mathColour = colour.interpolatedWith(Colours::purple, 0.5f);

        bool firstToken = true;
        bool hadFlag = false;
        bool mathExpression = false;
        for (int i = 0; i < lines.size(); i++) {
            auto& line = lines[i];
            auto tokens = StringArray::fromTokens(line, true);
            for (int j = 0; j < tokens.size(); j++) {
                auto token = tokens[j];
                if (j != tokens.size() - 1)
                    token += " ";
                if (firstToken) {
                    attributedText.append(token, font, nameColour);
                    if (token == "expr " || token == "expr~ " || token == "fexpr~ " || token == "op " || token == "op~ ") {
                        mathExpression = true;
                    }
                    firstToken = false;
                } else if (mathExpression) {
                    attributedText.append(token, font, mathColour);
                } else if (token.startsWith("-") && !token.containsOnly("e.-0123456789 ")) {
                    attributedText.append(token, font, flagColour);
                    hadFlag = true;
                } else if (hadFlag) {
                    attributedText.append(token, font, nameColour);
                } else {
                    attributedText.append(token, font, colour);
                }
            }
            if (i != lines.size() - 1)
                attributedText.append("\n", font, colour);
        }

        return attributedText;
    }

    virtual void updateTextLayout()
    {
        auto const& colours = getThemeColours();

        if (cnv->isGraph)
            return; // Text layouting is expensive, so skip if it's not necessary

        auto objText = editor ? editor->getText() : objectText;
        if (editor && cnv->suggestor && cnv->suggestor->getText().isNotEmpty()) {
            objText = cnv->suggestor->getText();
        }

        auto const colour = colours.canvasTextColour;
        auto const font = Fonts::getPatchFont(15, cnv->getPatchFontScale());
        bool const highlightObjectSyntax = getPlugDataLook(*this).getUseSyntaxHighlighting() && isValid;

        AttributedString attributedText;
        if (highlightObjectSyntax) {
            auto const nameColour = colour.interpolatedWith(colours.dataColour, 0.7f);
            attributedText = getSyntaxHighlightedString(*this, objText, font, colour, nameColour);
        } else {
            attributedText = AttributedString(objText);
            attributedText.setColour(colour);
            attributedText.setFont(font);
        }
        attributedText.setJustification(Justification::centredLeft);
        attributedText.setWordWrap(AttributedString::byChar);
        layout.update(attributedText, getTextSize().getWidth() - 12);
    }

    void setPdBounds(Rectangle<int> const b) override
    {
        if (auto gobj = ptr.get<t_gobj>()) {
            auto* patch = cnv->patch.getRawPointer();

            pd::Interface::moveObject(patch, gobj.get(), b.getX(), b.getY());

            if (TextObjectHelper::getWidthInChars(gobj.cast<t_text>())) {
                TextObjectHelper::setWidthInChars(gobj.get(), (b.getWidth() - 5) / glist_fontwidth(patch));
            }

            auto const type = hash(getText().toString().upToFirstOccurrenceOf(" ", false, false));

            if (type == hash("inlet") || type == hash("inlet~")) {
                canvas_resortinlets(patch);
            } else if (type == hash("outlet") || type == hash("outlet~")) {
                canvas_resortoutlets(patch);
            }
        }

        updateTextLayout();
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        if (isLocked) {
            click(e.getPosition(), e.mods.isShiftDown(), e.mods.isAltDown());
        }
    }

    bool showParametersWhenSelected() override
    {
        return false;
    }

    void hideEditor() override
    {
        if (editor != nullptr) {
            std::unique_ptr<TextEditor> outgoingEditor;
            std::swap(outgoingEditor, editor);

            cnv->hideSuggestions();

            auto newText = outgoingEditor->getText();

            newText = TextObjectHelper::fixNewlines(newText);
            newText = TextObjectHelper::fixMissingSpace(newText);

            bool changed;
            if (objectText != newText) {
                objectText = newText;
                updateTextLayout();
                repaint();
                changed = true;
            } else {
                changed = false;
            }

            outgoingEditor.reset();

            repaint();

            // update if the name has changed, or if pdobject is unassigned
            if (changed) {
                object->setType(newText);
            }
        }
    }

    bool isEditorShown() override
    {
        return editor != nullptr;
    }

    void showEditor() override
    {
        if (editor == nullptr) {
            editor.reset(TextObjectHelper::createTextEditor(object, Fonts::getPatchFont(15, cnv->getPatchFontScale()), objectText));
            editor->setBorder(border);
            editor->setBounds(getLocalBounds());
            editor->addListener(this);
            editor->addKeyListener(this);
            editor->selectAll();

            addAndMakeVisible(editor.get());
            editor->grabKeyboardFocus();

            editor->onFocusLost = [this] {
                cnv->suggestor->checkEditorFocusLoss(object, editor.get());
            };

            cnv->showSuggestions(object, editor.get());

            object->updateBounds();
            repaint();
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

    bool keyPressed(KeyPress const& key, Component* component) override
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
            editor->setBounds(getLocalBounds());
        }
    }

    /** Returns the currently-visible text editor, or nullptr if none is open. */
    TextEditor* getCurrentTextEditor() const
    {
        return editor.get();
    }

    bool hideInGraph() override
    {
        return true;
    }

    std::unique_ptr<ComponentBoundsConstrainer> createConstrainer() override
    {
        return TextObjectHelper::createConstrainer(object);
    }

    ResizeDirection getAllowedResizeDirections() const override
    {
        return HorizontalOnly;
    }
};

// Actual text object, marked final for optimisation
class TextObject final : public TextObjectBase {

public:
    TextObject(pd::WeakReference const& obj, Object* parent, bool const isValid = true)
        : TextObjectBase(obj, parent, isValid)
    {
    }
};
