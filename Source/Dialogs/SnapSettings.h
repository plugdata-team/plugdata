#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Components/PropertiesPanel.h"
#include "Constants.h"
#include "LookAndFeel.h"
#include "PluginEditor.h"

class SnapSettings final : public Component
    , public SettingsFileListener {

    class SnapButton final : public Component
        , public SettableTooltipClient {
        String const icon;
        int const snapBit;

    public:
        SnapButton(String const& iconText, String const& name, int const bit)
            : icon(iconText)
            , snapBit(bit)
        {
            setName(name);
            setTooltip("Snap to " + (name == "Grid" ? "canvas grid" : name.toLowerCase() + " of objects"));
            setRepaintsOnMouseActivity(true);
        }

        bool getToggleState() const
        {
            return SettingsFile::getInstance()->getProperty<int>("grid_type") & snapBit;
        }

        void setToggleState(bool const state)
        {
            auto const type = SettingsFile::getInstance()->getProperty<int>("grid_type");
            SettingsFile::getInstance()->setProperty("grid_type", state ? type | snapBit : type & ~snapBit);
            repaint();
        }

        void paint(Graphics& g) override
        {
            auto const& colours = getThemeColours(*this);
            auto const alpha = isEnabled() ? 1.0f : 0.5f;
            auto const hovered = isEnabled() && isMouseOver();
            auto const accent = colours.objectSelectedOutlineColour;
            auto textColour = colours.panelTextColour;

            if (getToggleState()) {
                g.setColour((hovered ? accent.contrasting(0.1f) : accent).withMultipliedAlpha(alpha));
                textColour = accent.getPerceivedBrightness() > 0.7f ? Colours::black : Colours::white;
            } else {
                g.setColour(textColour.withAlpha((hovered ? 0.12f : 0.07f) * alpha));
            }
            g.fillRoundedRectangle(getLocalBounds().toFloat(), Corners::defaultCornerRadius);

            textColour = textColour.withMultipliedAlpha(alpha);
            auto const textWidth = std::min(Fonts::getStringWidthInt(getName(), 13.0f) + 1, getWidth() - 24);
            auto content = getLocalBounds().withSizeKeepingCentre(textWidth + 18, getHeight());
            Fonts::drawIcon(g, icon, content.removeFromLeft(14), textColour, 13);
            Fonts::drawFittedText(g, getName(), content.withTrimmedLeft(4), textColour, 1, 0.8f, 13.0f);
        }
    };

    class GridSizeSelector final : public Component {
        static constexpr int step = 5, numSizes = 6;

        Rectangle<float> getSegment(int const index) const
        {
            auto const track = getLocalBounds().toFloat().reduced(2.0f);
            auto const width = track.getWidth() / numSizes;
            return track.withWidth(width).translated(index * width, 0.0f);
        }

        int getIndexAt(int const x) const { return std::clamp(x * numSizes / getWidth(), 0, numSizes - 1); }

    public:
        GridSizeSelector() { setRepaintsOnMouseActivity(true); }

        void paint(Graphics& g) override
        {
            auto const& colours = getThemeColours(*this);
            auto const textColour = colours.panelTextColour;
            auto const selected = SettingsFile::getInstance()->getProperty<int>("grid_size") / step - 1;
            auto const hovered = isMouseOver() ? getIndexAt(getMouseXYRelative().x) : -1;

            g.setColour(textColour.withAlpha(0.07f));
            g.fillRoundedRectangle(getLocalBounds().toFloat(), Corners::defaultCornerRadius);

            for (int i = 0; i < numSizes; i++) {
                auto const segment = getSegment(i);
                if (i == selected) {
                    g.setColour(textColour.getPerceivedBrightness() < 0.5f ? Colours::white : textColour.withAlpha(0.2f));
                    g.fillRoundedRectangle(segment, Corners::defaultCornerRadius - 2.0f);
                    g.setColour(textColour.withAlpha(0.12f));
                    g.drawRoundedRectangle(segment, Corners::defaultCornerRadius - 2.0f, 0.5f);
                } else if (i == hovered) {
                    g.setColour(textColour.withAlpha(0.05f));
                    g.fillRoundedRectangle(segment, Corners::defaultCornerRadius - 2.0f);
                }
                Fonts::drawFittedText(g, String((i + 1) * step), segment.toNearestInt(), textColour.withAlpha(i == selected ? 1.0f : 0.55f), 1, 0.8f, 13.0f, Justification::centred);
            }
        }

        void mouseDown(MouseEvent const& e) override
        {
            SettingsFile::getInstance()->setProperty("grid_size", (getIndexAt(e.x) + 1) * step);
            repaint();
        }

        void mouseDrag(MouseEvent const& e) override { mouseDown(e); }
        void mouseMove(MouseEvent const&) override { repaint(); }
    };

public:
    SnapSettings()
    {
        snapping.setHideLabel(true);
        snapping.setTooltip("Snap objects while moving them");
        addAndMakeVisible(snapping);

        for (auto* button : buttons) {
            addAndMakeVisible(button);
            button->addMouseListener(this, false);
        }

        addAndMakeVisible(gridSize);
        updateButtons();
        setSize(240, headerHeight + rowHeight * 2 + 8);
    }

    ~SnapSettings() override
    {
        isShowing = false;
    }

    static void show(PluginEditor* editor, Rectangle<int> const bounds)
    {
        if (isShowing)
            return;

        isShowing = true;
        editor->showCalloutBox(std::make_unique<SnapSettings>(), bounds);
    }

    void settingsChanged(String const& name, var const&) override
    {
        if (name == "grid_enabled")
            updateButtons();
        else if (name == "grid_type" || name == "grid_size")
            repaint();
    }

    void resized() override
    {
        auto bounds = getLocalBounds().reduced(4, 0);
        snapping.setBounds(bounds.removeFromTop(headerHeight).removeFromRight(86));

        auto row = bounds.removeFromTop(rowHeight).reduced(6);
        auto const buttonWidth = (row.getWidth() - 6) / buttons.size();
        for (auto* button : buttons) {
            button->setBounds(row.removeFromLeft(buttonWidth));
            row.removeFromLeft(3);
        }

        gridSize.setBounds(bounds.removeFromTop(rowHeight).reduced(6).withTrimmedLeft(72));
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);
        auto const group = getLocalBounds().reduced(4, 0).withTrimmedTop(headerHeight).withTrimmedBottom(8);

        g.setColour(colours.popupMenuBackgroundColour.contrasting(0.035f));
        g.fillRoundedRectangle(group.toFloat(), Corners::largeCornerRadius);
        g.setColour(colours.toolbarOutlineColour);
        g.drawRoundedRectangle(group.toFloat(), Corners::largeCornerRadius, 1.0f);

        auto const content = group.reduced(10, 0);
        g.drawHorizontalLine(group.getCentreY(), content.getX(), content.getRight());

        g.setColour(colours.popupMenuTextColour);
        g.setFont(Fonts::getBoldFont(15));
        g.drawText("Snapping", content.getX(), 0, 130, 28, Justification::centredLeft);
        g.setFont(Fonts::getDefaultFont(14));
        g.drawText("Grid size", content.withTop(group.getCentreY()), Justification::centredLeft);
        g.setFont(Fonts::getDefaultFont(12));
        g.setColour(colours.popupMenuTextColour.withMultipliedAlpha(0.7f));
        g.drawFittedText("Hold Shift to move freely.", content.getX(), 22, snapping.getX() - content.getX(), 18, Justification::centredLeft, 1, 0.8f);
    }

    // Dragging across the buttons gives them all the state of the first one
    void mouseDown(MouseEvent const& e) override
    {
        if (auto const* button = dynamic_cast<SnapButton*>(e.eventComponent)) {
            dragState = !button->getToggleState();
            mouseDrag(e);
        }
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (e.eventComponent == this)
            return;

        for (auto* button : buttons) {
            if (button->isEnabled() && button->getScreenBounds().contains(e.getScreenPosition()))
                button->setToggleState(dragState);
        }
    }

private:
    void updateButtons()
    {
        for (auto* button : buttons)
            button->setEnabled(SettingsFile::getInstance()->getProperty<bool>("grid_enabled"));
        repaint();
    }

    static constexpr int rowHeight = PropertiesPanelProperty::defaultHeight;
    static constexpr int headerHeight = 46;
    static inline bool isShowing = false;
    bool dragState = false;

    PropertiesPanel::BoolComponent snapping { "Snapping", SettingsFile::getInstance()->getPropertyAsValue("grid_enabled"), { "Off", "On" } };
    OwnedArray<SnapButton> buttons = {
        new SnapButton(Icons::SnapEdges, "Edges", 2),
        new SnapButton(Icons::SnapCenters, "Centers", 4),
        new SnapButton(Icons::Grid, "Grid", 1)
    };
    GridSizeSelector gridSize;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SnapSettings)
};
