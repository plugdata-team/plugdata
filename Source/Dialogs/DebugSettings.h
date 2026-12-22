#pragma once

#include "Components/PropertiesPanel.h"
#include "DetectiveMode.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"

// Buttons that pause Detective mode and step through its messages. The statusbar leaves out their labels
class PlaybackControls final : public Component {
    struct PlaybackButton final : TextButton {
        bool const isNext, showLabel;

        PlaybackButton(bool const isNext, bool const showLabel)
            : TextButton(isNext ? "Next message" : "Pause playback")
            , isNext(isNext)
            , showLabel(showLabel)
        {
        }

        String getLabel() const { return !isNext && getToggleState() ? "Resume playback" : getButtonText(); }

        String getTooltip() override { return isNext ? "Finish the current message and pause at the start of the next one" : getLabel(); }

        void paintButton(Graphics& g, bool hovered, bool down) override
        {
            auto const& colours = getThemeColours(*this);
            auto const paused = getToggleState();
            auto x = getWidth() / 2 - 5;
            auto const y = getHeight() / 2 - 5;

            if (showLabel) {
                if (isEnabled() && (hovered || down)) {
                    g.setColour(down ? colours.toolbarHoverColour.darker(0.025f) : colours.toolbarHoverColour);
                    g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(3), Corners::defaultCornerRadius);
                }

                auto const font = Fonts::getSemiBoldFont().withHeight(13.5f);
                x = (getWidth() - Fonts::getStringWidthInt(getLabel(), font) - 16) / 2;
                g.setColour(colours.popupMenuTextColour.withMultipliedAlpha(isEnabled() ? 1.0f : 0.5f));
                g.setFont(font);
                g.drawText(getLabel(), getLocalBounds().withTrimmedLeft(x + 16), Justification::centredLeft);
            } else {
                g.setColour(paused ? colours.toolbarActiveColour : hovered ? colours.toolbarTextColour.brighter(0.8f) : colours.toolbarTextColour);
            }

            if (!isNext && !paused) {
                g.fillRoundedRectangle(x + 1, y, 3, 10, 1);
                g.fillRoundedRectangle(x + 7, y, 3, 10, 1);
            } else {
                Path triangle;
                triangle.addTriangle(x, y, x + 8, y + 5, x, y + 10);
                g.fillPath(triangle.createPathWithRoundedCorners(1.0f));
                if (isNext)
                    g.fillRoundedRectangle(x + 9, y, 2, 10, 1);
            }
        }
    };

public:
    PlaybackControls(DetectiveMode& detective, bool const showLabels)
        : pause(false, showLabels)
        , next(true, showLabels)
    {
        pause.setClickingTogglesState(true);
        pause.getToggleStateValue().referTo(detective.paused);
        next.onClick = [&detective] { detective.step(); };
        addAndMakeVisible(pause);
        addAndMakeVisible(next);
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        pause.setBounds(bounds.removeFromLeft(getWidth() / 2));
        next.setBounds(bounds);
    }

private:
    PlaybackButton pause, next;
};

class DebugSettings final : public Component
    , public SettingsFileListener {
public:
    explicit DebugSettings(PluginEditor* editor)
        : detective(*editor->pd->detectiveMode)
        , playback(detective, true)
    {
        auto* settings = SettingsFile::getInstance();
        auto addOption = [this, settings](String const& label, String const& key) {
            auto* option = options.add(new PropertiesPanel::BoolComponent(label, settings->getPropertyAsValue(key), { "Off", "On" }));
            option->setHideLabel(true);
            addAndMakeVisible(option);
            return option;
        };

        addOption("Debug", "debug_enabled")->setTooltip("Enable debugging in Edit and Run modes");
        addOption("Show connection tooltips", "debug_connections");
        addOption("Show connection activity", "connection_activity");
        addOption("Show object activity", "object_activity");
        addOption("Detective mode", "message_animation")->setTooltip("Follow messages along connections in execution order");

        speed.setRange(0.1, 5.0, 0.1);
        speed.setSkewFactorFromMidPoint(1.0);
        speed.setTextBoxStyle(Slider::NoTextBox, false, 0, 0);
        speed.setDoubleClickReturnValue(true, 1.0);
        speed.getValueObject().referTo(settings->getPropertyAsValue("detective_speed"));
        speed.setTooltip("Message playback speed. Double-click to reset.");
        speed.onValueChange = [this] { repaint(); };
        addAndMakeVisible(speed);

        addAndMakeVisible(playback);
        updateControls();
        setSize(268, headerHeight + rowHeight * 6 + 16);
    }

    void settingsChanged(String const& name, var const&) override
    {
        if (name == "debug_enabled" || name == "message_animation")
            updateControls();
    }

    void resized() override
    {
        auto bounds = getLocalBounds().reduced(4, 0);
        for (auto* option : options) {
            if (option == options.getLast())
                bounds.removeFromTop(8);
            option->setBounds(bounds.removeFromTop(option == options.getFirst() ? headerHeight : rowHeight).removeFromRight(86));
        }
        speed.setBounds(bounds.removeFromTop(rowHeight).reduced(0, 3).withTrimmedLeft(108).withTrimmedRight(42));
        playback.setBounds(bounds.removeFromTop(rowHeight));
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);
        auto const bounds = getLocalBounds().reduced(4, 0);
        auto drawGroup = [&](Rectangle<int> group) {
            g.setColour(colours.popupMenuBackgroundColour.contrasting(0.035f));
            g.fillRoundedRectangle(group.toFloat(), Corners::largeCornerRadius);
            g.setColour(colours.toolbarOutlineColour);
            g.drawRoundedRectangle(group.toFloat(), Corners::largeCornerRadius, 1.0f);
        };
        drawGroup(bounds.withTrimmedTop(headerHeight).withHeight(3 * rowHeight));
        drawGroup(bounds.withTop(options.getLast()->getY()).withTrimmedBottom(8));

        auto const content = bounds.reduced(10, 0);
        auto drawSeparator = [&](int y) {
            g.setColour(colours.toolbarOutlineColour);
            g.drawHorizontalLine(y, content.getX(), content.getRight());
        };
        for (auto* option : options) {
            auto const master = option == options.getFirst();
            auto const heading = master || option == options.getLast();
            if (!heading && option != options[1])
                drawSeparator(option->getY());
            g.setFont(heading ? Fonts::getBoldFont().withHeight(15) : Fonts::getDefaultFont().withHeight(14));
            g.setColour(colours.popupMenuTextColour.withMultipliedAlpha(option->isEnabled() ? 1.0f : 0.5f));
            auto const labelWidth = option->getX() - content.getX();
            g.drawText(option->getName(), content.getX(), option->getY(), labelWidth, master ? 28 : rowHeight, Justification::centredLeft);
            if (master) {
                g.setFont(Fonts::getDefaultFont().withHeight(12));
                g.setColour(colours.popupMenuTextColour.withMultipliedAlpha(0.7f));
                g.drawText("Slows message processing.", content.getX(), 22, labelWidth, 18, Justification::centredLeft);
            }
        }

        drawSeparator(options.getLast()->getBottom());
        drawSeparator(playback.getY());
        g.drawVerticalLine(playback.getBounds().getCentreX(), playback.getY() + 8, playback.getBottom() - 8);
        g.setColour(colours.popupMenuTextColour.withMultipliedAlpha(speed.isEnabled() ? 1.0f : 0.5f));
        g.setFont(Fonts::getDefaultFont().withHeight(14));
        g.drawText("Playback speed", content.getX(), speed.getY(), 98, speed.getHeight(), Justification::centredLeft);
        g.drawText(String(speed.getValue(), 1) + "x", bounds.getRight() - 42, speed.getY(), 34, speed.getHeight(), Justification::centredRight);
    }

    static void show(PluginEditor* editor, Rectangle<int> const bounds)
    {
        if (isShowing)
            return;

        isShowing = true;
        editor->showCalloutBox(std::make_unique<DebugSettings>(editor), bounds);
    }

    ~DebugSettings() override
    {
        isShowing = false;
    }

private:
    void updateControls()
    {
        auto const enabled = SettingsFile::getInstance()->getProperty<bool>("debug_enabled");
        for (auto* option : options)
            option->setEnabled(option == options.getFirst() || enabled);

        speed.setEnabled(detective.isEnabled());
        speed.setAlpha(detective.isEnabled() ? 1.0f : 0.45f);
        playback.setEnabled(detective.isEnabled());
        repaint();
    }

    static constexpr int rowHeight = PropertiesPanelProperty::defaultHeight;
    static constexpr int headerHeight = 46;
    static inline bool isShowing = false;
    DetectiveMode& detective;
    OwnedArray<PropertiesPanel::BoolComponent> options;
    Slider speed;
    PlaybackControls playback;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DebugSettings)
};
