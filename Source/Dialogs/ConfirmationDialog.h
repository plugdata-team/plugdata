/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class ConfirmationDialogButton final : public TextButton {
public:
    explicit ConfirmationDialogButton(String const& buttonText, bool const isDestructive = false)
        : TextButton(buttonText)
        , destructive(isDestructive)
    {
    }

private:
    void focusGained(FocusChangeType const cause) override
    {
        showFocusOutline = cause != focusChangedByMouseClick;
        TextButton::focusGained(cause);
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);
        auto const bounds = getLocalBounds().toFloat();

        auto colour = colours.panelTextColour;
        if (destructive)
            colour = Colour(colours.panelBackgroundColour.getPerceivedBrightness() > 0.5f ? 0xffc0271f : 0xffff7d74);

        auto const highlighted = isMouseOver() || isMouseButtonDown();
        g.setColour(colour.withAlpha((destructive ? 0.14f : 0.1f) + (highlighted ? 0.07f : 0.0f)));
        g.fillRoundedRectangle(bounds, Corners::largeCornerRadius);

        if (showFocusOutline && hasKeyboardFocus(false)) {
            g.setColour(colour.withAlpha(0.6f));
            g.drawRoundedRectangle(bounds.reduced(0.75f), Corners::largeCornerRadius - 0.75f, 1.5f);
        }

        Fonts::drawStyledText(g, getButtonText(), getLocalBounds(), colour, Semibold, 15, Justification::centred);
    }

    bool destructive;
    bool showFocusOutline = false;
};

class ConfirmationDialog final : public Component {
public:
    // The first option is selected when the dialog opens, or the last one if the first is destructive
    ConfirmationDialog(Dialog* dialog, AttributedString text, StringArray const& options, int const destructiveOption, std::function<void(int)> const& callback, Image const& logoToShow, String const& iconToShow)
        : logo(logoToShow)
        , icon(iconToShow)
    {
        text.setJustification(Justification::horizontallyCentred);
        text.setLineSpacing(3.0f);
        text.setWordWrap(AttributedString::byChar); // Only splits words that are too long for one line
        layout.createLayout(text, width - 40);

        for (int i = 0; i < options.size(); i++) {
            auto* button = buttons.add(new ConfirmationDialogButton(options[i], i == destructiveOption));
            button->onClick = [dialog = SafePointer(dialog), callback, i] {
                MessageManager::callAsync([dialog, callback, i] {
                    if (!dialog)
                        return;

                    dialog->closeDialog();
                    callback(i);
                });
            };
            addAndMakeVisible(button);
        }

        textY = logo.isValid() || icon.isNotEmpty() ? 101 : 23;
        contentHeight = textY + roundToInt(layout.getHeight()) + 38 * options.size() + (options.size() > 2 ? 6 : 0) + 24;
        setSize(width, contentHeight);

        setTitle(text.getText());
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);

        MessageManager::callAsync([_this = SafePointer(this), destructiveOption] {
            if (_this) {
                // Move window to front when opening dialog
                if (auto* topLevel = _this->getTopLevelComponent())
                    topLevel->toFront(false);

                (destructiveOption == 0 ? _this->buttons.getLast() : _this->buttons.getFirst())->grabKeyboardFocus();
            }
        });
    }

    void paint(Graphics& g) override
    {
        auto const bounds = getContentBounds();
        auto const iconBounds = bounds.withHeight(110);

        if (logo.isValid()) {
            g.setImageResamplingQuality(Graphics::highResamplingQuality);
            g.drawImage(logo, iconBounds.withSizeKeepingCentre(76, 76).toFloat());
            g.setImageResamplingQuality(Graphics::mediumResamplingQuality);
        } else if (icon.isNotEmpty()) {
            Fonts::drawIcon(g, icon, iconBounds, getThemeColours(*this).panelTextColour, 48);
        }

        layout.draw(g, bounds.reduced(20, 0).withTrimmedTop(textY).toFloat());
    }

    void resized() override
    {
        auto bounds = getContentBounds().reduced(20, 17);

        for (int i = buttons.size() - 1; i >= 0; i--) {
            buttons[i]->setBounds(bounds.removeFromBottom(30));
            // With more than two options, the last one is set apart from the others
            bounds.removeFromBottom(buttons.size() > 2 && i == buttons.size() - 1 ? 14 : 8);
        }
    }

    bool keyPressed(KeyPress const& key) override
    {
        auto const next = key == KeyPress::downKey || key == KeyPress::rightKey;
        if (!next && key != KeyPress::upKey && key != KeyPress::leftKey)
            return false;

        if (auto* focused = getCurrentlyFocusedComponent())
            focused->moveKeyboardFocusToSibling(next);

        return true;
    }

    static constexpr int width = 290;

private:
    // On iPhone, dialogs fill the whole screen
    Rectangle<int> getContentBounds() const { return getLocalBounds().withSizeKeepingCentre(width, contentHeight); }

    Image logo;
    String icon;
    TextLayout layout;
    int textY, contentHeight;
    OwnedArray<ConfirmationDialogButton> buttons;
};
