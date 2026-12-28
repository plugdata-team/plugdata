/*
 // Copyright (c) 2026 Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
*/

#include <juce_gui_basics/juce_gui_basics.h>
#include "Utility/Config.h"
#include "Utility/Fonts.h"
#include "Utility/CircularBuffer.h"

#include "Toolbar.h"
#include "LookAndFeel.h"

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Canvas.h"
#include "Object.h"
#include "Connection.h"

#include "Components/BouncingViewport.h"
#include "Components/DraggableNumber.h"
#include "Dialogs/Dialogs.h"
#include "Heavy/HeavyExportDialog.h"
#include "Pd/Profiler.h"
#include "Utility/MidiDeviceManager.h"

class IconTextButton final : public TextButton {
public:
    IconTextButton(String const& icon, String const& text)
        : icon(icon)
    {
        setButtonText(text);
    }

    void setActiveColour(Colour const& background, Colour const& text)
    {
        activeBackground = background;
        activeText = text;
        repaint();
    }

private:
    void paintButton(Graphics& g, bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override
    {
        auto const& colours = getThemeColours(*this);

        auto bounds = getLocalBounds().reduced(4, 0);
        bool const on = getToggleState();

        // Background
        Colour background = on && activeBackground.has_value() ? *activeBackground : colours.popupMenuBackgroundColour.contrasting(0.04f);

        if (shouldDrawButtonAsDown || shouldDrawButtonAsHighlighted)
            background = background.contrasting(0.04f);

        g.setColour(background);
        g.fillRoundedRectangle(bounds.toFloat(), 4.0f);

        // Text + icon colour
        Colour const foreground = on && activeBackground.has_value() ? activeText : colours.popupMenuTextColour;

        g.setColour(foreground);

        g.setFont(Fonts::getDefaultFont(14.f));
        g.drawText(getButtonText(), bounds, Justification::centred, true);

        // Icon on the left
        auto iconBounds = bounds.removeFromLeft(getHeight());
        Fonts::drawIcon(g, icon, iconBounds, foreground, 14);
    }

    String icon;
    std::optional<Colour> activeBackground;
    Colour activeText;
};

class VolumeComponent final : public Slider
    , public Slider::Listener
    , public ToolbarSource::Listener
    , public MultiTimer {
    float audioLevel[2] = { 0.0f, 0.0f };
    float peakLevel[2] = { 0.0f, 0.0f };

    int numChannels = 2;

    bool clipping[2] = { false, false };

    bool peakBarsFade[2] = { true, true };

    float fadeFactor = 0.98f;

    float lastPeak[2] = { 0.0f };
    float lastLevel[2] = { 0.0f };
    float repaintTheshold = 0.01f;

    class VolumeSliderDecibelPopup final : public Component {
    public:
        VolumeSliderDecibelPopup()
        {
            setAlwaysOnTop(true);
        }

        void paint(Graphics& g) override
        {
            auto const& colours = getThemeColours(*this);

            g.fillAll(colours.toolbarHoverColour);
            g.setColour(colours.toolbarTextColour.withAlpha(0.666f));
            g.setFont(Fonts::getDefaultFont(13.5f));
            g.drawText(String(decibelValue) + "dB", getLocalBounds(), textJustification);
        }

        void setValue(float const newValue)
        {
            float realGain;
            if (newValue <= 0.8f)
                realGain = pow(jmap(newValue, 0.0f, 0.8f, 0.0f, 1.0f), 2.5f);
            else
                realGain = jmap(newValue, 0.8f, 1.0f, 1.0f, 2.0f);

            decibelValue = std::clamp<int>(Decibels::gainToDecibels(realGain), -96, 6);
            repaint();
        }

        void setJustification(Justification const justification)
        {
            textJustification = justification;
        }

        int decibelValue = 0;
        Justification textJustification = Justification::left;
    };

public:
    VolumeComponent()
        : Slider(Slider::LinearHorizontal, Slider::NoTextBox)
    {
        setSliderSnapsToMousePosition(false);
        addListener(this);
        decibelPopup.setAlpha(0.0f);
        addChildComponent(decibelPopup);
        updater.addAnimator(animator, [this]() {
            decibelPopup.setVisible(animationFadeIn);
        });
    }
    void audioLevelChanged(SmallArray<float> peak) override
    {
        bool needsRepaint = false;
        for (int i = 0; i < std::min<int>(peak.size(), 2); i++) {
            audioLevel[i] *= fadeFactor;
            if (peakBarsFade[i])
                peakLevel[i] *= fadeFactor;

            if (peak[i] > audioLevel[i]) {
                audioLevel[i] = peak[i];
                if (peak[i] >= 1.0f)
                    clipping[i] = true;
                else
                    clipping[i] = false;
            }
            if (peak[i] > peakLevel[i]) {
                peakLevel[i] = peak[i];
                peakBarsFade[i] = false;
                startTimer(i, 1700);
            }

            if (std::abs(peakLevel[i] - lastPeak[i]) > repaintTheshold
                || std::abs(audioLevel[i] - lastLevel[i]) > repaintTheshold
                || (peakLevel[i] == 0.0f && lastPeak[i] != 0.0f)
                || (audioLevel[i] == 0.0f && lastLevel[i] != 0.0f)) {
                lastPeak[i] = peakLevel[i];
                lastLevel[i] = audioLevel[i];

                needsRepaint = true;
            }
        }

        if (needsRepaint)
            repaint();
    }

    void timerCallback(int const timerID) override
    {
        peakBarsFade[timerID] = true;
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        auto const height = getHeight() / 4.0f;
        auto const barHeight = height * 0.5f;
        auto const halfBarHeight = barHeight * 0.5f;
        auto const width = getWidth() - 4.0f;
        constexpr auto x = 2.0f;

        constexpr auto outerBorderWidth = 2.5f;
        auto constexpr doubleOuterBorderWidth = 2.0f * outerBorderWidth;
        auto const bgHeight = getHeight() - doubleOuterBorderWidth;
        auto const meterWidth = width - 16;
        auto const leftOffset = x + 10;

        g.setColour(colours.toolbarHoverColour);
        auto const bgLeft = x + outerBorderWidth;
        Path trackBg;
        trackBg.addRoundedRectangle(bgLeft, outerBorderWidth, getWidth() - bgLeft, bgHeight,
            Corners::defaultCornerRadius, Corners::defaultCornerRadius, true, false, true, false);
        g.fillPath(trackBg);

        for (int ch = 0; ch < numChannels; ch++) {
            auto const barYPos = outerBorderWidth + (ch + 1) * (bgHeight / 3.0f) - halfBarHeight;
            auto const barLength = jmin(audioLevel[ch] * meterWidth, meterWidth);
            auto const peekPos = jmin(peakLevel[ch] * meterWidth, meterWidth);

            g.setColour(colours.toolbarHoverColour.contrasting(0.08f));
            g.fillRoundedRectangle(leftOffset, barYPos, meterWidth, barHeight, barHeight / 2);

            if (peekPos > 1) {
                g.setColour(clipping[ch] ? Colours::red : colours.toolbarActiveColour);
                g.fillRoundedRectangle(leftOffset, barYPos, barLength, barHeight, barHeight / 2);
                g.fillRect(leftOffset + peekPos - barHeight, barYPos, 1.0f, barHeight);
            }
        }

        auto const backgroundColour = colours.toolbarHoverColour.contrasting(0.5f);

        auto const value = getValue();
        auto const thumbSize = getHeight() * 0.6f;
        auto const position = Point<float>(margin + value * (getWidth() - margin * 2), getHeight() * 0.5f);
        auto thumb = Rectangle<float>(thumbSize, thumbSize).withCentre(position);
        thumb = thumb.withSizeKeepingCentre(thumb.getWidth() - 12, thumb.getHeight());
        g.setColour(backgroundColour.darker(thumb.contains(getMouseXYRelative().toFloat()) ? 0.3f : 0.0f).withAlpha(0.9f));
        g.fillRoundedRectangle(thumb, thumb.getWidth() * 0.5f);
    }

    void resized() override
    {
        setMouseDragSensitivity(getWidth() - margin * 2);
    }

    void sliderValueChanged(Slider*) override
    {
        updatePopup(getMouseXYRelative(), isMouseButtonDown());
    }

    void updatePopup(Point<int> const mousePosition, bool isDragging)
    {
        auto const value = getValue();
        auto const thumbSize = getHeight() * 0.7f;
        auto const sliderPosition = Point<int>(margin + value * (getWidth() - margin * 2), getHeight() * 0.5f);
        auto const thumb = Rectangle<int>(thumbSize, thumbSize).withCentre(sliderPosition);

        decibelPopup.setValue(value);

        if (auto const shouldBeVisible = (thumb.contains(mousePosition) || isDragging)) {
            if (value > 0.5f) {
                decibelPopup.setBounds(Rectangle<int>(12, 2, 40, getHeight() - 4));
                decibelPopup.setJustification(Justification::left);
            } else {
                decibelPopup.setBounds(Rectangle<int>(getWidth() - 50, 2, 40, getHeight() - 4));
                decibelPopup.setJustification(Justification::right);
            }

            if (shouldBeVisible != decibelPopup.isVisible()) {
                animationFadeIn = true;
                decibelPopup.setVisible(true);
                animator.start();
            }
        } else {
            if (shouldBeVisible != decibelPopup.isVisible()) {
                animationFadeIn = false;
                animator.start();
            }
        }
    }

    void mouseEnter(MouseEvent const& e) override
    {
        repaint();
        Slider::mouseEnter(e);
        updatePopup(e.getPosition(), false);
    }

    void mouseExit(MouseEvent const& e) override
    {
        repaint();
        Slider::mouseExit(e);
        updatePopup(e.getPosition(), false);
    }

    void mouseMove(MouseEvent const& e) override
    {
        repaint();
        Slider::mouseMove(e);
        updatePopup(e.getPosition(), false);
    }

    void mouseUp(MouseEvent const& e) override
    {
        repaint();
        Slider::mouseUp(e);
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;
        repaint();
        Slider::mouseDown(e);
    }

private:
    VolumeSliderDecibelPopup decibelPopup;
    int margin = 14;

    bool animationFadeIn = false;
    VBlankAnimatorUpdater updater { this };
    Animator animator = ValueAnimatorBuilder { }
                            .withDurationMs(270)
                            .withEasing(Easings::createEaseInOutCubic())
                            .withValueChangedCallback([this](float v) {
                                decibelPopup.setAlpha(animationFadeIn ? v : (1.0f - v));
                            })
                            .build();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(VolumeComponent)
};

// Stores the last N messages. Safe to access from the message thread only.
class MIDIListModel {
public:
    void addMessage(MidiMessage const& message, bool isInput)
    {
        messages.add({ isInput, message });

        if (messages.size() > 1000) {
            messages.erase(messages.begin(), messages.begin() + (messages.size() - 1000));
        }

        NullCheckedInvocation::invoke(onChange);
    }

    void clear()
    {
        messages.clear();

        NullCheckedInvocation::invoke(onChange);
    }

    std::pair<bool, MidiMessage> const& operator[](size_t const ind) const { return messages[messages.size() - ind - 1]; }

    size_t size() const { return messages.size(); }

    std::function<void()> onChange;

private:
    static constexpr auto numToStore = 1000;
    HeapArray<std::pair<bool, MidiMessage>> messages;
};

class MIDIHistory final : public Component
    , private TableListBoxModel {
    enum {
        messageColumn = 1,
        channelColumn,
        dataColumn
    };

public:
    explicit MIDIHistory(PluginEditor* editor, MIDIListModel& model)
        : messages(model)
        , bouncer(table.getViewport())
    {
        addAndMakeVisible(table);
        table.setColour(ListBox::backgroundColourId, Colours::transparentBlack);
        table.setModel(this);
        table.setClickingTogglesRowSelection(false);
        table.setHeader([&] {
            auto header = std::make_unique<TableHeaderComponent>();
            header->addColumn("Type", messageColumn, 110, 30, -1, TableHeaderComponent::visible | TableHeaderComponent::appearsOnColumnMenu);
            header->addColumn("Ch.", channelColumn, 45, 30, -1, TableHeaderComponent::visible | TableHeaderComponent::appearsOnColumnMenu);
            header->addColumn("Message", dataColumn, 125, 30, -1, TableHeaderComponent::visible | TableHeaderComponent::appearsOnColumnMenu);
            return header;
        }());
        table.getViewport()->setScrollBarsShown(true, false, false, false);
        table.getViewport()->setViewPositionProportionately(0.0f, 1.0f);

        midiHistoryTitle.setText("MIDI history", dontSendNotification);
        midiHistoryTitle.setFont(Fonts::getBoldFont(14.0f));
        midiHistoryTitle.setJustificationType(Justification::centred);
        addAndMakeVisible(midiHistoryTitle);

        midiSettingsButton.onClick = [this, editor] {
            Dialogs::showSettingsDialog(editor, 1);
            closeCalloutBox();
        };
        addAndMakeVisible(midiSettingsButton);

        messages.onChange = [_this = SafePointer(this)] {
            if (_this)
                _this->table.updateContent();
        };
        setSize(278, 200);
    }

    void closeCalloutBox()
    {
        MessageManager::callAsync([_callout = SafePointer(findParentComponentOfClass<CallOutBox>())]() {
            if (_callout)
                _callout->dismiss();
        });
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        g.setColour(colours.toolbarHoverColour);
        g.fillRoundedRectangle(getLocalBounds().reduced(6, 32).toFloat(), Corners::defaultCornerRadius);

        g.setColour(colours.outlineColour);
        g.drawLine(6, 58, getWidth() - 6, 58);
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        midiHistoryTitle.setBounds(0, 6, getWidth(), 20);

        midiSettingsButton.setBounds(bounds.removeFromBottom(32).reduced(2, 4).withTrimmedTop(1));
        table.setBounds(bounds.withTrimmedTop(32).reduced(6, 0));
    }

private:
    int getNumRows() override { return static_cast<int>(messages.size()); }

    void paintRowBackground(Graphics&, int, int, int, bool) override { }
    void paintCell(Graphics&, int, int, int, int, bool) override { }

    Component* refreshComponentForCell(int const rowNumber,
        int const columnId,
        bool,
        Component* existingComponentToUpdate) override
    {
        delete existingComponentToUpdate;

        auto const index = static_cast<int>(messages.size()) - 1 - rowNumber;
        auto const message = messages[static_cast<size_t>(index)];

        auto* label = new Label({ }, [&] {
            auto const direction = message.first ? "In: " : "Out: ";
            switch (columnId) {
            case messageColumn:
                return direction + getEventString(message.second);
            // case timeColumn:    return String (message.getTimeStamp());
            case channelColumn:
                return String(message.second.getChannel());
            case dataColumn:
                return getDataString(message.second);
            default:
                break;
            }

            jassertfalse;
            return String();
        }());

        label->setFont(Fonts::getDefaultFont(14.0f));
        return label;
    }

    static String getEventString(MidiMessage const& m)
    {
        if (m.isNoteOn())
            return "Note on";
        if (m.isNoteOff())
            return "Note off";
        if (m.isProgramChange())
            return "Pgm. change";
        if (m.isPitchWheel())
            return "Pitch wheel";
        if (m.isAftertouch())
            return "Aftertouch";
        if (m.isChannelPressure())
            return "Ch. pressure";
        if (m.isAllNotesOff())
            return "All notes off";
        if (m.isAllSoundOff())
            return "All sound off";
        if (m.isMetaEvent())
            return "Meta event";

        if (m.isController()) {
            return "Ctl. " + String(m.getControllerNumber());
        }

        return String::toHexString(m.getRawData(), m.getRawDataSize());
    }

    static String getDataString(MidiMessage const& m)
    {
        if (m.isNoteOn())
            return MidiMessage::getMidiNoteName(m.getNoteNumber(), true, true, 3) + " Velocity " + String(m.getVelocity());
        if (m.isNoteOff())
            return MidiMessage::getMidiNoteName(m.getNoteNumber(), true, true, 3) + " Velocity " + String(m.getVelocity());
        if (m.isProgramChange())
            return String(m.getProgramChangeNumber());
        if (m.isPitchWheel())
            return String(m.getPitchWheelValue());
        if (m.isAftertouch())
            return MidiMessage::getMidiNoteName(m.getNoteNumber(), true, true, 3) + ": " + String(m.getAfterTouchValue());
        if (m.isChannelPressure())
            return String(m.getChannelPressureValue());
        if (m.isController())
            return String(m.getControllerValue());

        return { };
    }

    MIDIListModel& messages;
    TableListBox table;
    Label midiHistoryTitle;
    BouncingViewportAttachment bouncer;
    IconTextButton midiSettingsButton = IconTextButton(Icons::MIDI, "MIDI Settings...");
    ;
};

class MIDIBlinker final : public Component
    , public ToolbarSource::Listener
    , public SettableTooltipClient {

public:
    MIDIBlinker()
    {
        setTooltip("MIDI activity");
        setRepaintsOnMouseActivity(true);
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        if(isMouseOver())
        {
            g.setColour(colours.toolbarHoverColour);
            g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1, 3.5f), Corners::defaultCornerRadius);
        }

        auto b = getLocalBounds().reduced(7.f);
        Fonts::drawIcon(g, Icons::MIDI, b.removeFromLeft(18.f), colours.toolbarTextColour, 14);

        auto const idleColour = colours.toolbarTextColour.withAlpha(0.33f);

        b.removeFromLeft(1);
        
        auto top = b.removeFromTop(b.proportionOfHeight(0.5f)).toFloat();
        auto bottom = b.toFloat();

        g.setColour(blinkMidiIn ? colours.toolbarActiveColour : idleColour);
        g.fillEllipse(top.withSizeKeepingCentre(4.5f, 4.5f));

        g.setColour(blinkMidiOut ? colours.toolbarActiveColour : idleColour);
        g.fillEllipse(bottom.withSizeKeepingCentre(4.5f, 4.5f));
    }

    void midiReceivedChanged(bool const midiReceived) override
    {
        blinkMidiIn = midiReceived;
        repaint();
    }

    void midiSentChanged(bool const midiSent) override
    {
        blinkMidiOut = midiSent;
        repaint();
    }

    void midiMessageReceived(MidiMessage const& midiReceived) override
    {
        messages.addMessage(midiReceived, true);
    }

    void midiMessageSent(MidiMessage const& midiSent) override
    {
        messages.addMessage(midiSent, false);
    }

    // Repaint the parent so the pill's hover-highlight follows the mouse
    void mouseEnter(MouseEvent const&) override
    {
        if (auto* p = getParentComponent())
            p->repaint();
    }

    void mouseExit(MouseEvent const&) override
    {
        if (auto* p = getParentComponent())
            p->repaint();
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;
        // check if the callout is active, otherwise mouse down / up will trigger callout box again
        if (isCallOutBoxActive) {
            isCallOutBoxActive = false;
        }
    }

    void mouseUp(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        if (!isCallOutBoxActive) {
            auto* editor = findParentComponentOfClass<PluginEditor>();
            auto midiLogger = std::make_unique<MIDIHistory>(editor, messages);
            currentCalloutBox = &editor->showCalloutBox(std::move(midiLogger), getScreenBounds());
            isCallOutBoxActive = true;
        } else {
            isCallOutBoxActive = false;
        }
    }

    bool blinkMidiIn:1 = false;
    bool blinkMidiOut:1 = false;
    bool isCallOutBoxActive:1 = false;
    MIDIListModel messages;

    static inline SafePointer<CallOutBox> currentCalloutBox = nullptr;
};

class CPUHistoryGraph final : public Component {
public:
    CPUHistoryGraph(CircularBuffer<float>& history, int const length)
        : historyLength(length)
        , historyGraph(history)
    {
        mappingMode = SettingsFile::getInstance()->getPropertyAsValue("cpu_meter_mapping_mode").getValue();
    }

    void resized() override
    {
        bounds = getLocalBounds();
        roundedClip.addRoundedRectangle(bounds, Corners::defaultCornerRadius * 0.75f);
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        // clip the rectangle to rounded corners
        g.saveState();
        g.reduceClipRegion(roundedClip);

        g.setColour(colours.toolbarHoverColour);
        g.fillRect(bounds);

        auto bottom = bounds.getBottom();
        auto height = bounds.getHeight();
        auto const points = historyLength;
        auto const distribute = static_cast<float>(bounds.getWidth()) / points;
        Path graphTopLine;

        auto getCPUScaledY = [this, bottom, height](float const value) -> float {
            float graphValue;
            switch (mappingMode) {
            case 1:
                graphValue = pow(value, 1.0f / 1.5f);
                break;
            case 2:
                graphValue = pow(value, 1.0f / 3.5f);
                break;
            default:
                graphValue = value;
                break;
            }
            return bottom - height * graphValue;
        };

        auto const startPoint = Point<float>(bounds.getTopLeft().getX(), getCPUScaledY(0));
        graphTopLine.startNewSubPath(startPoint);

        auto lastValues = historyGraph.last(points);

        for (int i = 0; i < points; i++) {
            auto const xPos = i * distribute + bounds.getTopLeft().getX() + distribute;
            auto const newPoint = Point<float>(xPos, getCPUScaledY(lastValues[i] * 0.01f));
            graphTopLine.lineTo(newPoint);
        }
        Path graphFilled = graphTopLine;

        graphFilled.lineTo(bounds.getBottomRight().toFloat());
        graphFilled.lineTo(bounds.getBottomLeft().toFloat());
        graphFilled.closeSubPath();
        g.setColour(colours.toolbarActiveColour.withAlpha(0.3f));
        g.fillPath(graphFilled);

        g.setColour(colours.toolbarActiveColour);
        g.strokePath(graphTopLine, PathStrokeType(1.0f));

        g.restoreState();
    }

    void updateMapping(int const mapping)
    {
        if (mappingMode != mapping) {
            mappingMode = mapping;
            repaint();
        }
    }

private:
    int historyLength;
    CircularBuffer<float>& historyGraph;
    Rectangle<int> bounds;
    Path roundedClip;
    int mappingMode;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CPUHistoryGraph);
};

// Buttons next to each other, of which one is selected
class SegmentedControl final : public Component {
    class Segment final : public Button {
    public:
        explicit Segment(String const& name)
            : Button(name)
        {
        }

        void paintButton(Graphics& g, bool const isHighlighted, bool) override
        {
            auto const& colours = getThemeColours(*this);
            auto const textColour = colours.popupMenuTextColour;
            auto const bounds = getLocalBounds().reduced(2);
            constexpr auto cornerRadius = Corners::defaultCornerRadius - 2.0f;

            if (getToggleState()) {
                StackShadow::drawShadowForRect(g, bounds, cornerRadius, StackShadow::Control, 0.5f);
                g.setColour(textColour.getPerceivedBrightness() < 0.5f ? Colours::white : colours.popupMenuBackgroundColour.overlaidWith(textColour.withAlpha(0.2f)));
                g.fillRoundedRectangle(bounds.toFloat(), cornerRadius);
                g.setColour(textColour.withAlpha(0.12f));
                g.drawRoundedRectangle(bounds.toFloat(), cornerRadius, 0.5f);
            }

            auto const alpha = getToggleState() ? 1.0f : isHighlighted ? 0.85f : 0.65f;
            Fonts::drawText(g, getName(), bounds, textColour.withAlpha(alpha), 12, Justification::centred);
        }
    };

public:
    SegmentedControl(StringArray const& names, int const selectedIndex, std::function<void(int)> const& onChange)
    {
        for (int i = 0; i < names.size(); i++) {
            auto* segment = segments.add(new Segment(names[i]));
            segment->setRadioGroupId(1);
            segment->setClickingTogglesState(true);
            segment->setToggleState(i == selectedIndex, dontSendNotification);
            segment->onClick = [onChange, segment, i] {
                if (segment->getToggleState())
                    onChange(i);
            };
            addAndMakeVisible(segment);
        }
    }

    void paint(Graphics& g) override
    {
        g.setColour(getThemeColours(*this).popupMenuTextColour.withAlpha(0.07f));
        g.fillRoundedRectangle(getLocalBounds().toFloat(), Corners::defaultCornerRadius);
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        for (int i = 0; i < segments.size(); i++)
            segments[i]->setBounds(bounds.removeFromLeft(bounds.getWidth() / (segments.size() - i)));
    }

private:
    OwnedArray<Segment> segments;
};

class CPUMeterPopup final : public Component {

    class ProfilerList final : public Component
        , public TooltipClient {
    public:
        explicit ProfilerList(PluginEditor* pluginEditor)
            : editor(pluginEditor)
        {
            setRepaintsOnMouseActivity(true);
            updater.addAnimator(barAnimator);
        }

        void setRows(HeapArray<pd::Profiler::Entry> const& newRows)
        {
            rows = newRows;
            bars.resize(rows.size());
            barStarts = bars;
            barAnimator.start();
            setSize(getWidth(), static_cast<int>(rows.size()) * rowHeight);
            repaint();
        }

        bool isEmpty() const { return rows.empty(); }

        void paint(Graphics& g) override
        {
            auto const& colours = getThemeColours(*this);
            auto const textColour = colours.popupMenuTextColour;
            auto const font = Fonts::getDefaultFont(13.5f);
            auto const numberFont = Fonts::getTabularNumbersFont(13.5f);
            auto const numberWidth = Fonts::getStringWidthInt("00.0%", numberFont) + 8;
            auto const badgeFont = Fonts::getTabularNumbersFont(11.0f);

            for (int i = 0; i < rows.size(); i++) {
                auto const& row = rows[i];
                auto bounds = getLocalBounds().withHeight(rowHeight).translated(0, i * rowHeight);
                if (!g.clipRegionIntersects(bounds))
                    continue;

                if (i == getHoveredRow()) {
                    g.setColour(textColour.withAlpha(0.06f));
                    g.fillRoundedRectangle(bounds.toFloat(), 4.0f);
                }

                bounds = bounds.withTrimmedLeft(6).withTrimmedRight(5);
                g.setColour(textColour);
                g.setFont(numberFont);
                auto const load = row.load * 100.0;
                auto const number = load < 0.05 ? "<0.1" : load < 99.95 ? String(load, 1) : String(roundToInt(load));
                g.drawText(number + "%", bounds.removeFromRight(numberWidth), Justification::centredRight);

                auto const bar = bounds.removeFromRight(64).withSizeKeepingCentre(64, 4).toFloat();
                g.setColour(textColour.withAlpha(0.1f));
                g.fillRoundedRectangle(bar, 2.0f);
                g.setColour(row.count ? colours.toolbarActiveColour : textColour.withAlpha(0.6f));
                g.fillRoundedRectangle(bar.withWidth(jmap(bars[i], 4.0f, bar.getWidth())), 2.0f);

                auto const badge = String::fromUTF8("×") + String(row.count);
                auto const badgeWidth = row.count > 1 ? Fonts::getStringWidthInt(badge, badgeFont) + 8 : 0;
                bounds.removeFromRight(badgeWidth ? badgeWidth + 13 : 8);

                auto const name = row.name.upToFirstOccurrenceOf(" ", false, false);
                g.setColour(textColour);
                g.setFont(font);
                g.drawText(name, bounds, Justification::centredLeft);
                g.setColour(textColour.withAlpha(0.65f));
                g.drawText(row.name.substring(name.length()), bounds.withTrimmedLeft(Fonts::getStringWidthInt(name, font)), Justification::centredLeft);

                if (badgeWidth) {
                    auto const nameEnd = bounds.getX() + std::min(Fonts::getStringWidthInt(row.name, font) + 1, bounds.getWidth());
                    auto const badgeBounds = Rectangle<int>(nameEnd + 5, bounds.getCentreY() - 7, badgeWidth, 14);
                    g.setColour(textColour.withAlpha(0.1f));
                    g.fillRoundedRectangle(badgeBounds.toFloat(), 4.0f);
                    g.setColour(textColour);
                    g.setFont(badgeFont);
                    g.drawText(badge, badgeBounds, Justification::centred);
                }
            }
        }

        void mouseMove(MouseEvent const&) override { repaint(); }

        void mouseDown(MouseEvent const& e) override
        {
            // The rows can change places before the second click
            if (e.getNumberOfClicks() == 1)
                clickedHierarchy = rows[e.y / rowHeight].hierarchy;
        }

        void mouseUp(MouseEvent const& e) override
        {
            if (!isRealClickEvent(e) || clickedHierarchy.empty())
                return;

            if (e.getNumberOfClicks() > 1) {
                editor->highlightSearchTarget(clickedHierarchy.front(), true);
            } else if (auto* cnv = editor->getCurrentCanvas()) {
                for (auto* object : cnv->objects) {
                    if (clickedHierarchy.contains(object->getPointer())) {
                        editor->highlightSearchTarget(object->getPointer(), false);
                        break;
                    }
                }
            }
        }

        void moved() override { lastScrollTime = Time::getMillisecondCounter(); }

        String getTooltip() override
        {
            auto const row = getHoveredRow();
            bool const isScrolling = Time::getMillisecondCounter() < lastScrollTime + 500;
            return row < 0 || isScrolling ? String() : rows[row].locations.joinIntoString("\n");
        }

    private:
        int getHoveredRow() const
        {
            auto const position = getMouseXYRelative();
            return isMouseOver() && getLocalBounds().contains(position) ? position.y / rowHeight : -1;
        }

        static constexpr int rowHeight = 21;
        PluginEditor* editor;
        HeapArray<pd::Profiler::Entry> rows;
        SmallArray<void*> clickedHierarchy;
        uint32 lastScrollTime = 0;

        // Bars belong to a position in the list, so they don't jump when objects change places
        HeapArray<float> bars, barStarts;
        VBlankAnimatorUpdater updater { this };
        Animator barAnimator = ValueAnimatorBuilder { }
                                   .withDurationMs(500)
                                   .withEasing(Easings::createEaseInOut())
                                   .withValueChangedCallback([this](float const v) {
                                       for (int i = 0; i < rows.size(); i++)
                                           bars[i] = jmap(v, barStarts[i], static_cast<float>(rows[i].load / std::max(rows[0].load, 0.0001)));
                                       repaint();
                                   })
                                   .build();
    };

public:
    CPUMeterPopup(PluginEditor* editor, CircularBuffer<float>& history, CircularBuffer<float>& longHistory)
        : profiler(*editor->pd->profiler)
        , cpuHistory(history)
        , cpuLongHistory(longHistory)
        , cpuGraph(history, 200)
        , cpuGraphLongHistory(longHistory, 300)
        , list(editor)
    {
        viewport.setViewedComponent(&list, false);
        viewport.setScrollBarsShown(true, false);
        viewport.setScrollBarThickness(6);

        for (auto* component : std::initializer_list<Component*> { &cpuGraph, &cpuGraphLongHistory, &mappingControl, &groupingControl, &viewport })
            addAndMakeVisible(component);

        setSize(474, 206);
        viewport.setVisible(profiler.measure());
    }

    ~CPUMeterPopup() override
    {
        onClose();
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);
        auto const textColour = colours.popupMenuTextColour;

        auto drawTitle = [&](String const& title, String const& value, Rectangle<int> const area) {
            auto bounds = area.withTop(area.getY() - 22).withHeight(16);
            auto const valueFont = Fonts::getTabularNumbersFont(12.0f);
            g.setFont(valueFont);
            g.setColour(textColour.withAlpha(0.7f));
            g.drawText(value, bounds.removeFromRight(Fonts::getStringWidthInt(value, valueFont) + 4), Justification::centredRight);
            Fonts::drawStyledText(g, title, bounds, textColour, Bold, 14);
        };
        auto const longHistory = cpuLongHistory.last(300);
        drawTitle("CPU usage recent", String(roundToInt(cpuHistory.last())) + "%", cpuGraph.getBounds());
        drawTitle("CPU usage last 5 minutes", "max " + String(roundToInt(*std::ranges::max_element(longHistory))) + "%", cpuGraphLongHistory.getBounds());
        drawTitle("Performance profiler", {}, listArea);

        g.setColour(colours.toolbarHoverColour);
        g.fillRoundedRectangle(listArea.toFloat(), 5.0f);
        if (!viewport.isVisible())
            Fonts::drawFittedText(g, "Turn on DSP to see how much\nCPU each object uses", listArea, textColour.withAlpha(0.7f), 2, 1.0f, 13.0f, Justification::centred);
    }

    void resized() override
    {
        auto bounds = getLocalBounds().reduced(7, 5);
        auto left = bounds.removeFromLeft(200);
        bounds.removeFromLeft(14);

        mappingControl.setBounds(left.removeFromBottom(20));
        cpuGraph.setBounds(left.withTrimmedTop(22).withHeight(56));
        cpuGraphLongHistory.setBounds(cpuGraph.getBounds().translated(0, 88));

        groupingControl.setBounds(bounds.removeFromBottom(20));
        listArea = bounds.withTrimmedTop(22).withTrimmedBottom(10);
        viewport.setBounds(listArea.reduced(3).withTrimmedRight(-1));
        list.setSize(viewport.getWidth() - 10, list.getHeight());
    }

    std::function<void()> getUpdateFunc()
    {
        return [this] {
            cpuGraph.repaint();
            if (++numUpdates == minUpdates && list.isEmpty())
                measure();
        };
    }

    std::function<void()> getUpdateFuncLongHistory()
    {
        return [this] {
            if (numUpdates >= minUpdates)
                measure();
            repaint();
        };
    }

    std::function<void()> onClose = [] { };

private:
    void measure()
    {
        auto const usage = cpuHistory.last(numUpdates);
        totalLoad = std::accumulate(usage.begin(), usage.end(), 0.0) / (numUpdates * 100.0);
        numUpdates = 0;

        viewport.setVisible(profiler.measure());
        updateList();
    }

    void updateList()
    {
        auto rows = SettingsFile::getInstance()->getProperty<int>("cpu_meter_grouping") ? profiler.types : profiler.objects;
        auto other = totalLoad;
        for (auto const& row : rows)
            other -= row.load;
        rows.add({ "Other", 0, std::max(0.0, other), { "Messages, signal routing and the rest of the audio callback" } });

        // Sort by the numbers that we show, so that equal ones don't keep changing places
        std::ranges::stable_sort(rows, std::greater(), [](auto const& row) { return roundToInt(row.load * 1000.0); });
        list.setRows(rows);
    }

    pd::Profiler& profiler;
    CircularBuffer<float>& cpuHistory;
    CircularBuffer<float>& cpuLongHistory;
    double totalLoad = 0.0;

    static constexpr int minUpdates = 6; // For a reliable measurement
    int numUpdates = 0;

    CPUHistoryGraph cpuGraph;
    CPUHistoryGraph cpuGraphLongHistory;
    ProfilerList list;
    BouncingViewport viewport;
    Rectangle<int> listArea;

    SegmentedControl mappingControl { { "Linear", "Log A", "Log B" }, SettingsFile::getInstance()->getProperty<int>("cpu_meter_mapping_mode"), [this](int const mode) {
                                         SettingsFile::getInstance()->setProperty("cpu_meter_mapping_mode", mode);
                                         cpuGraph.updateMapping(mode);
                                         cpuGraphLongHistory.updateMapping(mode);
                                     } };
    SegmentedControl groupingControl { { "By object", "By type" }, SettingsFile::getInstance()->getProperty<int>("cpu_meter_grouping"), [this](int const grouping) {
                                          SettingsFile::getInstance()->setProperty("cpu_meter_grouping", grouping);
                                          viewport.setViewPosition(0, 0);
                                          updateList();
                                      } };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CPUMeterPopup);
};

class CPUMeter final : public Component
    , public ToolbarSource::Listener
    , public Timer
    , public SettableTooltipClient {

public:
    explicit CPUMeter(pd::Profiler& profilerToUse)
        : profiler(profilerToUse)
    {
        startTimer(1000);
        setTooltip("CPU usage");
        setRepaintsOnMouseActivity(true);
    }

    ~CPUMeter() override
    {
        profiler.stop();
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        if(isMouseOver())
        {
            g.setColour(colours.toolbarHoverColour);
            g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1, 3.5f), Corners::defaultCornerRadius);
        }

        auto const txt = String(cpuUsageToDraw) + "%";
        auto const font = Fonts::getDefaultFont(13.5f);
        auto const textW = Fonts::getStringWidth(txt, font);
        constexpr float iconW = 15.0f;
        constexpr float gap = 3.0f;
        auto const startX = std::max(0.0f, (getWidth() - (iconW + gap + textW)) * 0.5f);

        Fonts::drawIcon(g, Icons::CPU, Rectangle<int>(roundToInt(startX), 0, roundToInt(iconW), getHeight()), colours.toolbarTextColour, 14);
        g.setColour(colours.toolbarTextColour);
        g.setFont(font);
        g.drawText(txt, Rectangle<float>(startX + iconW + gap, 0.0f, textW + 2.0f, static_cast<float>(getHeight())), Justification::centredLeft);
    }

    void timerCallback() override
    {
        auto const lastCpuUsage = cpuUsage.last();
        auto const oldCpuUsage = cpuUsageToDraw;
        cpuUsageToDraw = round(lastCpuUsage);
        cpuUsageLongHistory.push(lastCpuUsage);
        updateCPUGraphLong();
        if (oldCpuUsage != cpuUsageToDraw)
            repaint();
    }

    // Repaint the parent so the pill's hover-highlight follows the mouse
    void mouseEnter(MouseEvent const&) override
    {
        if (auto* p = getParentComponent())
            p->repaint();
    }

    void mouseExit(MouseEvent const&) override
    {
        if (auto* p = getParentComponent())
            p->repaint();
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;
        // check if the callout is active, otherwise mouse down / up will trigger callout box again
        if (isCallOutBoxActive) {
            isCallOutBoxActive = false;
        }
    }

    void mouseUp(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        if (!isCallOutBoxActive) {
            auto* editor = findParentComponentOfClass<PluginEditor>();
            auto cpuHistory = std::make_unique<CPUMeterPopup>(editor, cpuUsage, cpuUsageLongHistory);
            updateCPUGraph = cpuHistory->getUpdateFunc();
            updateCPUGraphLong = cpuHistory->getUpdateFuncLongHistory();

            cpuHistory->onClose = [_this = SafePointer(this)] {
                if (!_this)
                    return;
                _this->updateCPUGraph = [] { };
                _this->updateCPUGraphLong = [] { };
                _this->profiler.stop();
                _this->repaint();
            };

            currentCalloutBox = &editor->showCalloutBox(std::move(cpuHistory), getScreenBounds());
            isCallOutBoxActive = true;
        } else {
            isCallOutBoxActive = false;
        }
    }

    void cpuUsageChanged(float const newCpuUsage) override
    {
        cpuUsage.push(newCpuUsage);
        updateCPUGraph();
    }

    std::function<void()> updateCPUGraph = [] { };
    std::function<void()> updateCPUGraphLong = [] { };

    static inline SafePointer<CallOutBox> currentCalloutBox = nullptr;
    bool isCallOutBoxActive = false;

    pd::Profiler& profiler;
    CircularBuffer<float> cpuUsage = CircularBuffer<float>(256);
    CircularBuffer<float> cpuUsageLongHistory = CircularBuffer<float>(512);
    int cpuUsageToDraw = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CPUMeter);
};

ToolbarSource::ToolbarSource()
{
    startTimerHz(30);
}

void ToolbarSource::process(MidiBuffer const& midiInput, MidiBuffer const& midiOutput, bool const processedAudio)
{
    for (auto event : midiOutput)
        lastMidiSent.enqueue(event.getMessage());
    for (auto event : midiInput)
        lastMidiReceived.enqueue(event.getMessage());

    auto hasRealEvents = [](MidiBuffer const& buffer) {
        return std::ranges::any_of(buffer,
            [](auto const& event) {
                return !event.getMessage().isSysEx();
            });
    };

    auto const nowInMs = Time::getMillisecondCounter();
    if (hasRealEvents(midiOutput))
        lastMidiSentTime.store(nowInMs);
    if (hasRealEvents(midiInput))
        lastMidiReceivedTime.store(nowInMs);
    if (processedAudio)
        lastAudioProcessedTime.store(nowInMs);
}

void ToolbarSource::timerCallback()
{
    auto const currentTime = Time::getMillisecondCounter();

    auto const hasReceivedMidi = currentTime - lastMidiReceivedTime.load() < 700;
    auto const hasSentMidi = currentTime - lastMidiSentTime.load() < 700;
    auto const hasProcessedAudio = currentTime - lastAudioProcessedTime.load() < 700;

    if (hasReceivedMidi != midiReceivedState) {
        midiReceivedState = hasReceivedMidi;
        for (auto* listener : listeners)
            listener->midiReceivedChanged(hasReceivedMidi);
    }
    if (hasSentMidi != midiSentState) {
        midiSentState = hasSentMidi;
        for (auto* listener : listeners)
            listener->midiSentChanged(hasSentMidi);
    }

    MidiMessage message;
    while (lastMidiSent.try_dequeue(message)) {
        for (auto* listener : listeners)
            listener->midiMessageSent(message);
    }
    while (lastMidiReceived.try_dequeue(message)) {
        for (auto* listener : listeners)
            listener->midiMessageReceived(message);
    }

    if (hasProcessedAudio != audioProcessedState) {
        audioProcessedState = hasProcessedAudio;
        for (auto* listener : listeners)
            listener->audioProcessedChanged(hasProcessedAudio);
    }

    auto const peak = peakBuffer.getPeak();

    for (auto* listener : listeners) {
        listener->audioLevelChanged(peak);
        listener->cpuUsageChanged(cpuUsage.load());
        listener->recordingTimeChanged(recorderTime.load());
    }
}

void ToolbarSource::addListener(Listener* l)
{
    listeners.add(l);
    l->audioProcessedChanged(audioProcessedState);
}

void ToolbarSource::removeListener(Listener* l)
{
    listeners.remove_one(l);
}

void ToolbarSource::setCPUUsage(float const cpu)
{
    cpuUsage.store(cpu);
}

void ToolbarSource::setRecorderTime(float const time)
{
    recorderTime.store(time);
}

// Used to display status icons for DAW latency, oversampling, recording
class StatusBadge final : public Component {
public:
    StatusBadge()
    {
        updater.addAnimator(animator);
        setVisible(false);
    }

    void setBadgeColour(Colour const badge, Colour const text)
    {
        badgeColour = badge;
        textColour = text;
        repaint();
    }

    void setIcon(String const& iconChar) { icon = iconChar; }
    void setHoverText(String const& text)
    {
        hoverText = text;
        hoverWidth = calcWidth(hoverText);
    }

    void setText(String const& text)
    {
        if (text == idleText)
            return;
        idleText = text;
        idleWidth = calcWidth(idleText);
        if (!showingHover)
            animateToWidth(idleText.isEmpty() ? 0 : idleWidth);
    }

    int getDesiredWidth() const { return currentWidth; }

    void mouseEnter(MouseEvent const&) override
    {
        if (idleText.isEmpty() || hoverText.isEmpty())
            return;
        showingHover = true;
        animateToWidth(calcWidth(hoverText));
        repaint();
    }

    void mouseExit(MouseEvent const&) override
    {
        if (!showingHover)
            return;
        showingHover = false;
        animateToWidth(idleText.isEmpty() ? 0 : calcWidth(idleText));
        repaint();
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;
        if (showingHover && onClick)
            onClick();
    }

    void paint(Graphics& g) override
    {
        auto const bounds = getLocalBounds().toFloat().reduced(0, 4);
        if (bounds.getWidth() < 4)
            return;

        g.setColour(badgeColour);
        g.fillRoundedRectangle(bounds, Corners::defaultCornerRadius);

        auto hover = isMouseOver() ? hoverText : idleText;
        auto const longerFits = getWidth() >= std::max(idleWidth, hoverWidth);
        auto const& text = longerFits ? (idleWidth >= hoverWidth ? idleText : hover)
                                      : (idleWidth < hoverWidth ? idleText : hover);

        TextLayout layout;
        layout.createLayout(makeAttributedString(text), 10000, 23);
        layout.draw(g, bounds.reduced(4, 0));
    }

    std::function<void()> onClick;

private:
    AttributedString makeAttributedString(String const& text) const
    {
        AttributedString attr;
        attr.setJustification(Justification::centred);

        if (icon.isNotEmpty()) {
            attr.append(icon, Fonts::getIconFont(11.0f), textColour);
        }

        attr.append(icon.isNotEmpty() ? " " + text : text, Fonts::getSemiBoldFont(12.0f), textColour);

        return attr;
    }

    int calcWidth(String const& text) const
    {
        auto const attr = makeAttributedString(text);
        TextLayout layout;
        layout.createLayout(attr, 10000.0f);
        return static_cast<int>(std::ceil(layout.getWidth())) + 16;
    }

    void animateToWidth(int const target)
    {
        animator.complete();
        startWidth = currentWidth;
        endWidth = target;
        animator.start();
    }

    Colour badgeColour, textColour;
    String idleText;
    String hoverText;
    String icon;
    bool showingHover = false;
    int startWidth = 0;
    int endWidth = 0;
    int currentWidth = 0;
    int hoverWidth = 0;
    int idleWidth = 0;

    VBlankAnimatorUpdater updater { this };
    Animator animator = ValueAnimatorBuilder { }
                            .withDurationMs(320)
                            .withEasing(Easings::createEaseInOut())
                            .withValueChangedCallback([this](float const v) {
                                currentWidth = makeAnimationLimits(startWidth, endWidth).lerp(v);
                                if (v >= 0.999f && endWidth == 0)
                                    setVisible(false);
                                if (auto* parent = getParentComponent())
                                    parent->resized();
                                repaint();
                            })
                            .build();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StatusBadge)
};

class LimiterButton final : public TextButton {
public:
    LimiterButton() = default;

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        auto const isMonochrome = colours.dataColour == colours.toolbarTextColour;
        auto const inactiveColour = isMonochrome ? colours.toolbarBackgroundColour : colours.toolbarHoverColour;
        auto const activeColour = colours.dataColour.interpolatedWith(colours.toolbarBackgroundColour, 0.86f);

        constexpr float cornerRadius = Corners::defaultCornerRadius;

        auto const textSegment = getLocalBounds().withWidth(getWidth());
        auto const iconSegment = getLocalBounds().withLeft(getWidth());

        auto buttonColour = getToggleState() ? activeColour : inactiveColour;
        if (isMouseOver() && !iconSegment.contains(getMouseXYRelative())) {
            buttonColour = buttonColour.contrasting(0.05f);
        }

        g.setColour(buttonColour);
        Path textPath;
        textPath.addRoundedRectangle(0.0f, textSegment.getY() + 0.5f, textSegment.getWidth(), textSegment.getHeight() - 1.0f, cornerRadius, cornerRadius, false, true, false, true);
        g.fillPath(textPath);

        if (!getToggleState()) {
            g.setColour(colours.toolbarHoverColour.contrasting(0.12f));
            g.drawLine(0.5f, 3.5f, 0.5f, getHeight() - 3.5f, 1.0f);
        }

        auto iconColour = inactiveColour;
        if (isMouseOver() && iconSegment.contains(getMouseXYRelative())) {
            iconColour = iconColour.contrasting(0.05f);
        }

        auto textColour = getToggleState() ? colours.dataColour : colours.toolbarTextColour.withAlpha(isMonochrome ? 0.6f : 0.8f);
        g.setColour(textColour);
        g.setFont(Fonts::getSemiBoldFont(13.5f));
        g.drawText(getButtonText(), 0, 0, getWidth(), getHeight(), Justification::centred);
    }
};

class OversampleSettings final : public Component {
public:
    std::function<void(int)> onChange = [](int) { };

    explicit OversampleSettings(int const currentSelection)
    {
        auto const& colours = getThemeColours(*this);

        one.setConnectedEdges(Button::ConnectedOnRight);
        two.setConnectedEdges(Button::ConnectedOnLeft | Button::ConnectedOnRight);
        four.setConnectedEdges(Button::ConnectedOnLeft | Button::ConnectedOnRight);
        eight.setConnectedEdges(Button::ConnectedOnLeft);

        auto buttons = Array<TextButton*> { &one, &two, &four, &eight };

        int i = 0;
        for (auto* button : buttons) {
            button->setRadioGroupId(hash("oversampling_selector"));
            button->setClickingTogglesState(true);
            button->onClick = [this, i] {
                onChange(i);
            };

            button->setColour(TextButton::textColourOffId, colours.popupMenuTextColour);
            button->setColour(TextButton::textColourOnId, colours.popupMenuTextColour);
            button->setColour(TextButton::buttonColourId, colours.popupMenuBackgroundColour.contrasting(0.04f));
            button->setColour(TextButton::buttonOnColourId, colours.popupMenuBackgroundColour.contrasting(0.075f));
            button->setColour(ComboBox::outlineColourId, Colours::transparentBlack);

            addAndMakeVisible(button);
            i++;
        }

        buttons[currentSelection]->setToggleState(true, dontSendNotification);

        setSize(180, 50);
    }

private:
    void resized() override
    {
        auto b = getLocalBounds().reduced(4, 4);
        auto const buttonWidth = b.getWidth() / 4;

        one.setBounds(b.removeFromLeft(buttonWidth));
        two.setBounds(b.removeFromLeft(buttonWidth).expanded(1, 0));
        four.setBounds(b.removeFromLeft(buttonWidth).expanded(1, 0));
        eight.setBounds(b.removeFromLeft(buttonWidth).expanded(1, 0));
    }

    TextButton one = TextButton("1x");
    TextButton two = TextButton("2x");
    TextButton four = TextButton("4x");
    TextButton eight = TextButton("8x");
};

class LimiterSettings final : public Component {
public:
    std::function<void(int)> onChange = [](int) { };

    explicit LimiterSettings(int const currentSelection)
    {
        auto const& colours = getThemeColours(*this);

        one.setConnectedEdges(Button::ConnectedOnRight);
        two.setConnectedEdges(Button::ConnectedOnLeft | Button::ConnectedOnRight);
        three.setConnectedEdges(Button::ConnectedOnLeft | Button::ConnectedOnRight);
        four.setConnectedEdges(Button::ConnectedOnLeft);

        auto buttons = SmallArray<TextButton*> { &one, &two, &three, &four };

        int i = 0;
        for (auto* button : buttons) {
            button->setRadioGroupId(hash("oversampling_selector"));
            button->setClickingTogglesState(true);
            button->onClick = [this, i] {
                onChange(i);
            };

            button->setColour(TextButton::textColourOffId, colours.popupMenuTextColour);
            button->setColour(TextButton::textColourOnId, colours.popupMenuTextColour);
            button->setColour(TextButton::buttonColourId, colours.popupMenuBackgroundColour.contrasting(0.04f));
            button->setColour(TextButton::buttonOnColourId, colours.popupMenuBackgroundColour.contrasting(0.075f));
            button->setColour(ComboBox::outlineColourId, Colours::transparentBlack);

            addAndMakeVisible(button);
            i++;
        }

        buttons[currentSelection]->setToggleState(true, dontSendNotification);

        setSize(180, 50);
    }

private:
    void resized() override
    {
        auto b = getLocalBounds().reduced(4, 4);
        auto const buttonWidth = b.getWidth() / 4;

        one.setBounds(b.removeFromLeft(buttonWidth));
        two.setBounds(b.removeFromLeft(buttonWidth).expanded(1, 0));
        three.setBounds(b.removeFromLeft(buttonWidth).expanded(1, 0));
        four.setBounds(b.removeFromLeft(buttonWidth).expanded(1, 0));
    }

    TextButton one = TextButton("-12db");
    TextButton two = TextButton("-6db");
    TextButton three = TextButton("0db");
    TextButton four = TextButton("3db");
};

class AudioSettingsCallout final : public Component
    , public ToolbarSource::Listener
    , public Value::Listener {
public:
    explicit AudioSettingsCallout(PluginEditor* editor)
        : pd(editor->pd)
        , processorAlive(editor->pd)
        , limiterSettings(SettingsFile::getInstance()->getProperty<int>("limiter_threshold"))
        , oversampleSettings(std::clamp(SettingsFile::getInstance()->getProperty<int>("oversampling"), 0, 3))
    {
        limiterLabel.setText("Limiter", dontSendNotification);
        limiterLabel.setFont(Fonts::getSemiBoldFont(13.5f));
        addAndMakeVisible(limiterLabel);
        limiterSettings.onChange = [this](int const value) {
            pd->setLimiterThreshold(value);
        };
        addAndMakeVisible(limiterSettings);

        oversamplingLabel.setText("Oversampling", dontSendNotification);
        oversamplingLabel.setFont(Fonts::getSemiBoldFont(13.5f));
        addAndMakeVisible(oversamplingLabel);
        oversampleSettings.onChange = [this, editor](int const value) {
            pd->setOversampling(value);
            editor->audioToolbar->updateOversampling();
        };
        addAndMakeVisible(oversampleSettings);

        recordButton.setActiveColour(Colour(245, 62, 62), Colours::white);
        recordButton.onClick = [this, editor]() {
            bool recording = editor->pd->toggleRecording(editor);
            if (!recording)
                closeCalloutBox();
        };
        addAndMakeVisible(recordButton);

        audioSettingsButton.onClick = [this, editor] {
            Dialogs::showSettingsDialog(editor, 0);
            closeCalloutBox();
        };
        addAndMakeVisible(audioSettingsButton);

        pd->toolbarSource->addListener(this);

        if (ProjectInfo::isStandalone) {
            setSize(200, 180);
        } else {
            latencyLabel.setText("Latency compensation (samples)", dontSendNotification);
            latencyLabel.setFont(Fonts::getSemiBoldFont(13.5f));
            addAndMakeVisible(latencyLabel);

            latencyValue.addListener(this);
            latencyValue = pd->getLatencySamples() - pd::Instance::getBlockSize();

            latencyNumber.setEditableOnClick(true);
            latencyNumber.setMinimum(0);
            latencyNumber.setMaximum(1 << 30);
            latencyNumber.setText(latencyValue.toString(), dontSendNotification);
            latencyNumber.onValueChange = [this](double const v) {
                latencyValue = static_cast<int>(v);
            };
            latencyNumber.onReturnKey = [this](double const v) {
                latencyValue = static_cast<int>(v);
            };
            addAndMakeVisible(latencyNumber);

            // Tail length (float seconds)
            tailLengthLabel.setText("Tail length (seconds)", dontSendNotification);
            tailLengthLabel.setFont(Fonts::getSemiBoldFont(13.5f));
            addAndMakeVisible(tailLengthLabel);

            tailLengthValue.referTo(pd->tailLength);

            tailLengthNumber.setEditableOnClick(true);
            tailLengthNumber.setPrecision(3);
            tailLengthNumber.setText(tailLengthValue.toString(), dontSendNotification);
            tailLengthNumber.onValueChange = [this](double const v) {
                tailLengthValue = static_cast<float>(v);
            };
            tailLengthNumber.onReturnKey = [this](double const v) {
                tailLengthValue = static_cast<float>(v);
            };
            addAndMakeVisible(tailLengthNumber);

            setSize(200, 290);
        }
    }

    ~AudioSettingsCallout() override
    {
        // A callout that is still open at shutdown is deleted after the processor
        if (processorAlive)
            pd->toolbarSource->removeListener(this);
    }

    void paint(Graphics& g) override
    {
        if (!ProjectInfo::isStandalone) {
            g.setColour(getThemeColours(*this).popupMenuBackgroundColour.contrasting(0.04f));
            g.fillRoundedRectangle(tailLengthNumber.getBounds().reduced(0, 2).toFloat(), Corners::defaultCornerRadius);
            g.fillRoundedRectangle(latencyNumber.getBounds().reduced(0, 2).toFloat(), Corners::defaultCornerRadius);
        }
    }

    void recordingTimeChanged(float const time) override
    {
        if (time > 0) {
            int const secs = static_cast<int>(time);
            recordButton.setButtonText(String::formatted("Record (%d:%02d)", secs / 60, secs % 60));
            recordButton.setToggleState(true, dontSendNotification);
        } else {
            recordButton.setButtonText("Record");
            recordButton.setToggleState(false, dontSendNotification);
        }
    }

    void valueChanged(Value& v) override
    {
        if (v.refersToSameSourceAs(latencyValue)) {
            pd->performLatencyCompensationChange(getValue<int>(latencyValue));
            latencyNumber.setValue(getValue<int>(latencyValue), dontSendNotification);
        }
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced(8);
        constexpr int labelHeight = 18;
        constexpr int selectorHeight = 28;
        constexpr int gap = 8;

        limiterLabel.setBounds(b.removeFromTop(labelHeight));
        limiterSettings.setBounds(b.removeFromTop(selectorHeight));
        b.removeFromTop(gap);

        oversamplingLabel.setBounds(b.removeFromTop(labelHeight));
        oversampleSettings.setBounds(b.removeFromTop(selectorHeight));
        b.removeFromTop(gap);

        if (!ProjectInfo::isStandalone) {
            latencyLabel.setBounds(b.removeFromTop(labelHeight));
            latencyNumber.setBounds(b.removeFromTop(selectorHeight));
            b.removeFromTop(gap);

            tailLengthLabel.setBounds(b.removeFromTop(labelHeight));
            tailLengthNumber.setBounds(b.removeFromTop(selectorHeight));
            b.removeFromTop(gap + 2);
        }

        recordButton.setBounds(b.removeFromTop(selectorHeight - 4));
        b.removeFromTop(gap);
        audioSettingsButton.setBounds(b.removeFromTop(selectorHeight - 4));
    }

    void closeCalloutBox()
    {
        MessageManager::callAsync([_callout = SafePointer(findParentComponentOfClass<CallOutBox>())]() {
            if (_callout)
                _callout->dismiss();
        });
    }

private:
    PluginProcessor* pd;
    juce::WeakReference<pd::Instance> processorAlive;

    Label limiterLabel;
    LimiterSettings limiterSettings;

    Label oversamplingLabel;
    OversampleSettings oversampleSettings;

    Label latencyLabel;
    Value latencyValue;
    DraggableNumber latencyNumber { true };

    Label tailLengthLabel;
    Value tailLengthValue;
    DraggableNumber tailLengthNumber { false };

    IconTextButton recordButton = IconTextButton(Icons::Record, "Record");
    IconTextButton audioSettingsButton = IconTextButton(Icons::AudioSettings, "Audio Settings...");

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioSettingsCallout)
};

class PowerButton final : public Component
    , public ToolbarSource::Listener {
public:
    explicit PowerButton(PluginProcessor* processor)
        : pd(processor)
    {
        toggle.setButtonText(Icons::Power);
        toggle.setTooltip("Enable/disable DSP");
        toggle.setClickingTogglesState(true);
        toggle.setToggleState(pd_getdspstate(), dontSendNotification);
        toggle.onClick = [this] {
            toggle.getToggleState() ? pd->startDSP() : pd->releaseDSP();
            repaint();
        };

        chevron.setTooltip("DSP options");
        chevron.setButtonText(Icons::ChrevronDownFilled);
        chevron.onClick = [this] {
            showCallout();
            repaint();
        };

        toggle.addMouseListener(this, false);
        chevron.addMouseListener(this, false);

        toggle.setIconFontSize(14);

        addAndMakeVisible(toggle);
        addAndMakeVisible(chevron);
        setRepaintsOnMouseActivity(true);
        lookAndFeelChanged();
    }

    ~PowerButton() override
    {
        toggle.removeMouseListener(this);
        chevron.removeMouseListener(this);
    }

    void resized() override
    {
        auto b = getLocalBounds();
        chevron.setBounds(b.removeFromRight(15));
        toggle.setBounds(b);

    }

    void showDSPState(bool const dspState)
    {
        toggle.setToggleState(dspState, dontSendNotification);
        repaint();
    }

    void lookAndFeelChanged() override
    {
        auto const& colours = getThemeColours(*this);
        auto const isMonochrome = colours.dataColour == colours.toolbarTextColour;
        toggle.setColour(TextButton::textColourOffId, colours.toolbarTextColour.withAlpha(isMonochrome ? 0.6f : 1.0f));
        toggle.setColour(TextButton::textColourOnId, audioProcessed ? colours.dataColour : colours.signalColour);
        repaint();
    }

    void audioProcessedChanged(bool const processed) override
    {
        audioProcessed = processed;
        lookAndFeelChanged();
    }

    void mouseEnter(MouseEvent const& e) override { updateHover(); }
    void mouseExit(MouseEvent const& e) override { updateHover(); }
    void mouseMove(MouseEvent const& e) override { updateHover(); }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        auto const bounds = getLocalBounds().toFloat().reduced(0, 3.5f);
        constexpr float cornerRadius = Corners::defaultCornerRadius;
        auto const chevronWidth = 14.0f;

        auto const buttonColour = toggle.getToggleState() ? toggle.findColour(TextButton::textColourOnId).interpolatedWith(colours.toolbarBackgroundColour, 0.86f) : colours.toolbarBackgroundColour;

        auto const togglePart = bounds.withWidth(bounds.getWidth() - chevronWidth);
        auto const chevronPart = bounds.withLeft(bounds.getRight() - chevronWidth);

        {
            Path p;
            p.addRoundedRectangle(togglePart.getX(), togglePart.getY(),
                                  togglePart.getWidth(), togglePart.getHeight(),
                                  cornerRadius, cornerRadius,
                                  true, false, true, false);
            g.setColour(buttonColour.contrasting(toggleHovered ? 0.05f : 0.0f));
            g.fillPath(p);
        }
        {
            Path p;
            p.addRoundedRectangle(chevronPart.getX(), chevronPart.getY(),
                                  chevronPart.getWidth(), chevronPart.getHeight(),
                                  cornerRadius, cornerRadius,
                                  false, true, false, true);
            g.setColour(buttonColour.contrasting(chevronHovered ? 0.05f : 0.0f));
            g.fillPath(p);
        }
    }

private:
    void updateHover()
    {
        // After a touch ends, the mouse position stays where the finger was lifted
        bool const hovered = isMouseOver(true);
        auto const mousePos = getMouseXYRelative();
        bool const inToggle = hovered && toggle.getBounds().contains(mousePos);
        bool const inChevron = hovered && chevron.getBounds().contains(mousePos);

        if (inToggle != toggleHovered || inChevron != chevronHovered) {
            toggleHovered = inToggle;
            chevronHovered = inChevron;
            repaint();
        }
    }

    void showCallout()
    {
        auto* editor = findParentComponentOfClass<PluginEditor>();
        auto content = std::make_unique<AudioSettingsCallout>(editor);
        editor->showCalloutBox(std::move(content), chevron.getScreenBounds().translated(-26, 0));
        chevronHovered = false;
        repaint();
    }

    PluginProcessor* pd;
    SmallIconButton toggle;
    SmallIconButton chevron;
    bool toggleHovered = false;
    bool chevronHovered = false;
    bool audioProcessed = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PowerButton)
};

AudioToolbar::AudioToolbar(PluginProcessor* processor, PluginEditor* editor)
    : pd(processor)
{
    cpuMeter = std::make_unique<CPUMeter>(*pd->profiler);
    midiBlinker = std::make_unique<MIDIBlinker>();
    volumeComponent = std::make_unique<VolumeComponent>();
    powerButton = std::make_unique<PowerButton>(processor);

    pd->toolbarSource->addListener(cpuMeter.get());
    pd->toolbarSource->addListener(midiBlinker.get());
    pd->toolbarSource->addListener(volumeComponent.get());
    pd->toolbarSource->addListener(powerButton.get());
    pd->toolbarSource->addListener(this);

    volumeComponent->setRange(0.0f, 1.0f);
    volumeComponent->setValue(0.8f);
    volumeComponent->setDoubleClickReturnValue(true, 0.8f);

    if (ProjectInfo::isStandalone) {
        volumeComponent->onValueChange = [this] {
            pd->volume->store(volumeComponent->getValue());
        };
    } else {
        volumeAttachment = std::make_unique<SliderParameterAttachment>(
            *dynamic_cast<RangedAudioParameter*>(pd->getParameters()[0]),
            *volumeComponent, nullptr);
    }

    limiterButton = std::make_unique<LimiterButton>();
    limiterButton->setButtonText("Limit");
    limiterButton->setToggleState(pd->getEnableLimiter(), dontSendNotification);
    limiterButton->setClickingTogglesState(true);

    limiterButton->onStateChange = [this] {
        limiterButton->setTooltip(limiterButton->getToggleState() ? "Disable limiter" : "Enable limiter");
    };

    limiterButton->onClick = [this] {
        auto const state = limiterButton->getToggleState();
        pd->setEnableLimiter(state);
        SettingsFile::getInstance()->setProperty("protected", state);
    };

    dawLatencyBadge = std::make_unique<StatusBadge>();
    dawLatencyBadge->setIcon(Icons::GlyphDelay);
    dawLatencyBadge->setHoverText("Reset latency");
    addChildComponent(dawLatencyBadge.get());
    dawLatencyBadge->onClick = [this] {
        pd->performLatencyCompensationChange(0);
    };

    oversamplingBadge = std::make_unique<StatusBadge>();
    oversamplingBadge->setHoverText("Reset oversampling");

    addChildComponent(oversamplingBadge.get());
    oversamplingBadge->onClick = [this] {
        pd->setOversampling(0);
        updateOversampling();
    };

    recordingBadge = std::make_unique<StatusBadge>();
    recordingBadge->setIcon(Icons::Record);
    recordingBadge->setHoverText("Stop recording");
    addChildComponent(recordingBadge.get());
    recordingBadge->onClick = [this, editor] {
        pd->toggleRecording(editor);
    };

    updateOversampling();

    setLatencyDisplay(pd->getLatencySamples() - pd::Instance::getBlockSize());

    heavyToolbar = HeavyExportDialog::createHeavyToolbar(editor);
    addChildComponent(heavyToolbar.get());

    addAndMakeVisible(*limiterButton);

    addAndMakeVisible(*cpuMeter);
    addAndMakeVisible(*midiBlinker);
    addAndMakeVisible(*volumeComponent);
    addAndMakeVisible(*powerButton);

    setInterceptsMouseClicks(false, true);

    lookAndFeelChanged();
}

AudioToolbar::~AudioToolbar()
{
    pd->toolbarSource->removeListener(cpuMeter.get());
    pd->toolbarSource->removeListener(midiBlinker.get());
    pd->toolbarSource->removeListener(volumeComponent.get());
    pd->toolbarSource->removeListener(powerButton.get());
    pd->toolbarSource->removeListener(this);
}

void AudioToolbar::showDSPState(bool const dspState)
{
    powerButton->showDSPState(dspState);
}

void AudioToolbar::recordingTimeChanged(float const time)
{
    bool wasVisible = recordingBadge->isVisible();
    recordingBadge->setVisible(time > 0);
    int const secs = static_cast<int>(time);
    recordingBadge->setText(String::formatted("Recording (%d:%02d)", secs / 60, secs % 60));
    if (wasVisible != recordingBadge->isVisible())
        resized();
}

void AudioToolbar::updateOversampling()
{
    int const oversampling = std::clamp(SettingsFile::getInstance()->getProperty<int>("oversampling"), 0, 3);

    SmallArray<String, 4> const factors = { "1x", "2x", "4x", "8x" };
    oversamplingBadge->setText(factors[oversampling]);
    oversamplingBadge->setVisible(oversampling);
}

void AudioToolbar::lookAndFeelChanged()
{
    auto const& colours = getThemeColours(*this);

    oversamplingBadge->setBadgeColour(colours.toolbarActiveColour, colours.toolbarActiveColour.contrasting());
    dawLatencyBadge->setBadgeColour(colours.toolbarActiveColour, colours.toolbarActiveColour.contrasting());
    recordingBadge->setBadgeColour(Colour(245, 62, 62), Colours::white);
}

void AudioToolbar::resized()
{
    auto b = getLocalBounds().reduced(4, 0);

    b.removeFromRight(2);

    auto powerBounds = b.removeFromRight(40);
    powerButton->setBounds(powerBounds);

    b.removeFromRight(6);
    auto limiterBounds = b.removeFromRight(46).reduced(0, 3);
    limiterButton->setBounds(limiterBounds);

    volumeComponent->setBounds(b.removeFromRight(110).reduced(0, 1));

    b.removeFromRight(1);

    midiBlinker->setBounds(b.removeFromRight(44));

    b.removeFromRight(1);

    cpuMeter->setBounds(b.removeFromRight(48));

    b.removeFromRight(8);

    if (dawLatencyBadge->isVisible()) {
        dawLatencyBadge->setBounds(b.removeFromRight(dawLatencyBadge->getDesiredWidth()));
        b.removeFromRight(8);
    }
    if (oversamplingBadge->isVisible()) {
        oversamplingBadge->setBounds(b.removeFromRight(oversamplingBadge->getDesiredWidth()));
        b.removeFromRight(8);
    }
    if (recordingBadge->isVisible()) {
        recordingBadge->setBounds(b.removeFromRight(recordingBadge->getDesiredWidth()));
    }

    if (!heavyToolbar)
        return;

    // Whatever the badges leave over is where the quick export toolbar goes
    auto const width = heavyToolbar->getWidth();
    heavyToolbar->setVisible(SettingsFile::getInstance()->getProperty<bool>("hvcc_mode") && b.getWidth() >= width);

    if (heavyToolbar->isVisible()) {
        // Centred in the window, until the badges or the window edge push it aside
        auto const centre = getParentWidth() / 2 - getX();
        heavyToolbar->setBounds(std::clamp(centre - width / 2, b.getX(), b.getRight() - width), b.getY(), width, b.getHeight());
    }
}

void AudioToolbar::settingsChanged(String const& name, var const& value)
{
    if (name == "hvcc_mode")
        resized();
}


void AudioToolbar::showLimiterState(bool enabled)
{
    limiterButton->setToggleState(enabled, dontSendNotification);
}

void AudioToolbar::setLatencyDisplay(int samples)
{
    if (!ProjectInfo::isStandalone) {
        dawLatencyBadge->setVisible(samples);
        dawLatencyBadge->setText("Latency: " + String(samples));
    }
}

#if JUCE_MAC
static void setWindowMovable(Component* parent, bool movable)
{
    if (auto const* topLevel = parent->getTopLevelComponent()) {
        if (auto* peer = topLevel->getPeer()) {
            OSUtils::setWindowMovable(peer, movable);
        }
    }
}

void AudioToolbar::ToolbarDragListener::mouseEnter(MouseEvent const& e)
{
    setWindowMovable(parent, false);
}

void AudioToolbar::ToolbarDragListener::mouseExit(MouseEvent const& e)
{
    setWindowMovable(parent, true);
}
#endif
