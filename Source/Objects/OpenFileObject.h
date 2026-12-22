/*
 // Copyright (c) 2023 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once
#include "Utility/MidiDeviceManager.h"

class OpenFileObject final : public TextObjectBase {
public:
    bool mouseWasOver = false;

    TextLayout textLayout;
    hash32 layoutTextHash = 0;
    int lastTextWidth = 0;
    int32 lastColourARGB = 0;

    OpenFileObject(pd::WeakReference const& ptr, Object* object)
        : TextObjectBase(ptr, object)
    {
    }

    bool hideInlet() override
    {
        return true;
    }

    void showEditor() override
    {
        if (editor == nullptr) {
            editor.reset(TextObjectHelper::createTextEditor(object, Fonts::getPatchFont(15, cnv->getPatchFontScale()), objectText));

            auto const font = editor->getFont();
            auto const textWidth = Fonts::getStringWidth(objectText, font) + 20;
            editor->setBorder(border);
            editor->setBounds(getLocalBounds().withWidth(textWidth));
            editor->getProperties().set("NoBackground", true);
            editor->getProperties().set("NoOutline", true);
            object->setSize(textWidth + Object::doubleMargin, getHeight() + Object::doubleMargin);
            setSize(textWidth, getHeight());

            editor->addListener(this);
            editor->selectAll();

            addAndMakeVisible(editor.get());
            editor->grabKeyboardFocus();

            editor->onFocusLost = [this] {
                object->updateBounds();
                hideEditor();
            };

            resized();
            repaint();
        }
    }

    int getTextObjectWidth() const
    {
        auto objText = getLinkText();
        if (editor && cnv->suggestor && cnv->suggestor->getText().isNotEmpty()) {
            objText = cnv->suggestor->getText();
        }

        int fontWidth = 7;
        int charWidth = 0;
        if (auto obj = ptr.get<t_text>()) {
            charWidth = TextObjectHelper::getWidthInChars(obj.get());
            fontWidth = glist_fontwidth(cnv->patch.getRawPointer());
        }

        // Calculating string width is expensive, so we cache all the strings that we already calculated the width for
        int const idealWidth = CachedStringWidth::calculateStringWidth(Fonts::getPatchFont(15, cnv->getPatchFontScale()), objText) + 14;

        // We want to adjust the width so ideal text with aligns with fontWidth
        int const offset = idealWidth % fontWidth;

        int textWidth;
        if (objText.isEmpty()) { // If text is empty, set to minimum width
            textWidth = std::max(charWidth, 1) * fontWidth;
        } else if (charWidth == 0) { // If width is set to automatic, calculate based on text width
            textWidth = std::clamp(idealWidth, fontWidth, fontWidth * 60);
        } else { // If width was set manually, calculate what the width is
            textWidth = std::max(charWidth, 1) * fontWidth + offset;
        }

        auto const maxIolets = std::max(object->numInputs, object->numOutputs);
        textWidth = std::max(textWidth, maxIolets * 18);

        return textWidth;
    }

    void updateTextLayout() override
    {
        auto const& colours = getThemeColours();

        auto const objText = getLinkText();
        auto const mouseIsOver = isMouseOver();
        bool const locked = getValue<bool>(object->locked) || getValue<bool>(object->commandLocked);
        auto colour = colours.objectSelectedOutlineColour;
        if (locked && mouseIsOver)
            colour = colour.withRotatedHue(0.5f);

        int const textWidth = getTextSize().getWidth() - 11;

        // Rebuild only when the inputs change: this is called every frame from render().
        auto const textHash = hash(objText);
        if (textHash == layoutTextHash && textWidth == lastTextWidth && static_cast<int32>(colour.getARGB()) == lastColourARGB)
            return;

        layoutTextHash = textHash;
        lastTextWidth = textWidth;
        lastColourARGB = static_cast<int32>(colour.getARGB());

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
        textLayout.createLayout(attributedText, textWidth);
        repaint();
    }

    String getLinkText() const
    {
        auto tokens = StringArray::fromTokens(editor ? editor->getText() : objectText, true);
        tokens.removeRange(0, tokens.indexOf("-h") + 1);
        if (tokens.size() > 1)
            tokens.removeRange(0, 1);

        return tokens.joinIntoString(" ");
    }

    void render(NVGcontext* nvg) override
    {
        updateTextLayout();

        auto const b = getLocalBounds();

        nanovg::nvgDrawRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), nvgColour(getThemeColours().textObjectBackgroundColour), nanovg::nvgRGBA(0, 0, 0, 0), getPlugDataLook(*this).getObjectCornerRadius());

        auto& llgc = *cnv->editor->getNanoLLGC();
        if (editor && editor->isVisible()) {
            llgc.renderComponent(*editor);
        } else {
            Graphics g(llgc);
            auto const textBounds = border.subtractedFrom(b).toFloat();
            NVGGraphicsContext::ScopedAnchoredDraw anchor(llgc, textBounds);
            textLayout.draw(g, textBounds);
        }
    }

    Rectangle<int> getPdBounds() override
    {
        updateTextLayout(); // make sure layout height is updated

        int x = 0, y = 0, w, h;
        if (auto obj = ptr.get<t_gobj>()) {
            auto* cnvPtr = cnv->patch.getRawPointer();
            if (!cnvPtr)
                return { x, y, getTextObjectWidth(), std::max<int>(roundToInt(textLayout.getHeight()), 15 * cnv->getPatchFontScale()) + 6 };

            pd::Interface::getObjectBounds(cnvPtr, obj.get(), &x, &y, &w, &h);
        }

        return { x, y, getTextObjectWidth(), std::max<int>(roundToInt(textLayout.getHeight()), 15 * cnv->getPatchFontScale()) + 6 };
    }

    void setPdBounds(Rectangle<int> b) override
    {
    }

    std::unique_ptr<ComponentBoundsConstrainer> createConstrainer() override
    {
        class LinkObjectBoundsConstrainer : public ComponentBoundsConstrainer {
        public:
            Object* object;

            explicit LinkObjectBoundsConstrainer(Object* parent)
                : object(parent)
            {
            }

            void checkBounds(Rectangle<int>& bounds,
                Rectangle<int> const& old,
                Rectangle<int> const& limits,
                bool isStretchingTop,
                bool isStretchingLeft,
                bool isStretchingBottom,
                bool isStretchingRight) override
            {
                bounds = old;
            }
        };

        return std::make_unique<LinkObjectBoundsConstrainer>(object);
    }

    void mouseEnter(MouseEvent const& e) override
    {
        updateTextLayout();
        repaint();
    }

    void mouseExit(MouseEvent const& e) override
    {
        updateTextLayout();
        repaint();
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!getValue<bool>(object->locked) && !getValue<bool>(object->commandLocked))
            return;

        sendMessage("bang");
    }
};
