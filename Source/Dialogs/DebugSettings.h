#pragma once

#include "Components/PropertiesPanel.h"
#include "PluginEditor.h"

class DebugSettings final : public Component
    , public SettingsFileListener {
public:
    DebugSettings()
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

        updateControls();
        setSize(268, headerHeight + rowHeight * 3 + 8);
    }

    void settingsChanged(String const& name, var const&) override
    {
        if (name == "debug_enabled")
            updateControls();
    }

    void resized() override
    {
        auto bounds = getLocalBounds().reduced(4, 0);
        for (auto* option : options)
            option->setBounds(bounds.removeFromTop(option == options.getFirst() ? headerHeight : rowHeight).removeFromRight(86));
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);
        auto const bounds = getLocalBounds().reduced(4, 0);
        auto const group = bounds.withTrimmedTop(headerHeight).withHeight(3 * rowHeight).toFloat();
        g.setColour(colours.popupMenuBackgroundColour.contrasting(0.035f));
        g.fillRoundedRectangle(group, Corners::largeCornerRadius);
        g.setColour(colours.toolbarOutlineColour);
        g.drawRoundedRectangle(group, Corners::largeCornerRadius, 1.0f);

        auto const content = bounds.reduced(10, 0);
        for (auto* option : options) {
            auto const master = option == options.getFirst();
            if (!master && option != options[1]) {
                g.setColour(colours.toolbarOutlineColour);
                g.drawHorizontalLine(option->getY(), content.getX(), content.getRight());
            }
            g.setFont(master ? Fonts::getBoldFont().withHeight(15) : Fonts::getDefaultFont().withHeight(14));
            g.setColour(colours.popupMenuTextColour.withMultipliedAlpha(option->isEnabled() ? 1.0f : 0.5f));
            auto const labelWidth = option->getX() - content.getX();
            g.drawText(option->getName(), content.getX(), option->getY(), labelWidth, master ? 28 : rowHeight, Justification::centredLeft);
            if (master) {
                g.setFont(Fonts::getDefaultFont().withHeight(12));
                g.setColour(colours.popupMenuTextColour.withMultipliedAlpha(0.7f));
                g.drawText("Slows message processing.", content.getX(), 22, labelWidth, 18, Justification::centredLeft);
            }
        }
    }

    static void show(PluginEditor* editor, Rectangle<int> const bounds)
    {
        if (isShowing)
            return;

        isShowing = true;
        editor->showCalloutBox(std::make_unique<DebugSettings>(), bounds);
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

        repaint();
    }

    static constexpr int rowHeight = PropertiesPanelProperty::defaultHeight;
    static constexpr int headerHeight = 46;
    static inline bool isShowing = false;
    OwnedArray<PropertiesPanel::BoolComponent> options;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DebugSettings)
};
