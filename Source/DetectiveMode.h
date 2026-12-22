/*
 // Copyright (c) 2026 Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Utility/Config.h"
#include "Pd/MessageListener.h"

class PluginProcessor;
class Canvas;
class Connection;
struct NVGcontext;

// Plays the messages that go through visible connections one by one, in the order Pd sent them.
// A busy patch sends more than we can play: messages are then kept in consecutive runs, with a gap after each run.
class DetectiveMode final : private pd::RawMessageListener
    , private Timer {
public:
    explicit DetectiveMode(PluginProcessor* processor);
    ~DetectiveMode() override;

    void setEnabled(bool shouldBeEnabled);
    bool isEnabled() const { return enabled; }
    bool isPaused() const { return getValue<bool>(paused); }
    void step();
    void render(Canvas const* cnv, NVGcontext* nvg, Rectangle<int> invalidRegion) const;

    Value paused = Value(var(false));

private:
    struct Message {
        // The same patch can be visible in multiple windows.
        SmallArray<Component::SafePointer<Connection>, 2> connections;
        String text;
        float durationMs = minDurationMs;
    };

    struct Bubble {
        Component::SafePointer<Canvas> canvas;
        Component::SafePointer<Connection> connection;

        // What the bubble was last placed for
        float progress = -1.0f;
        Path path;
        Rectangle<float> visibleArea, sender, receiver;
        Colour textColour;

        TextLayout layout;
        Point<float> dot;
        float scale = 1.0f;
        Rectangle<float> box; // In screen pixels, relative to the dot
        Rectangle<int> area;
    };

    void receiveRawMessage(t_symbol* symbol, int argc, t_atom const* argv, SmallArray<juce::WeakReference<pd::MessageListener>> const& listeners) override;
    void timerCallback() override;
    void startNextMessage();
    void stopMessage();
    bool showMessage();
    bool updateBubble(Bubble& bubble) const;
    static void placeBubble(Bubble& bubble);

    PluginProcessor* pd;
    bool enabled = false;
    SmallArray<Message, 8> pending;
    float pendingMs = 0.0f;

    Message current;
    SmallArray<Bubble, 2> bubbles;
    float progress = 0.0f;
    bool stepping = false;
    double lastTickMs = 0.0;
    Value speed;

    static constexpr float minDurationMs = 400.0f;
    static constexpr float maxDurationMs = 1200.0f;
    static constexpr float durationPerPixelMs = 2.5f;

    // At normal speed, so slower playback doesn't leave out more messages
    static constexpr float maxPendingMs = 15000.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DetectiveMode)
};
