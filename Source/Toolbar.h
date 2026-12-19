/*
 // Copyright (c) 2026 Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
*/
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <readerwriterqueue.h>

#include "LookAndFeel.h"
#include "Utility/SettingsFile.h"
#include "Components/Buttons.h"

class Canvas;
class VolumeComponent;
class MIDIBlinker;
class CPUMeter;
class PluginProcessor;
class LatencyDisplayButton;
class LimiterButton;
class StatusBadge;
class PowerButton;

class ToolbarSource final : public Timer {

public:
    struct Listener {
        virtual ~Listener() = default;
        virtual void midiReceivedChanged(bool midiReceived) { ignoreUnused(midiReceived); }
        virtual void midiSentChanged(bool midiSent) { ignoreUnused(midiSent); }
        virtual void midiMessageReceived(MidiMessage const& message) { ignoreUnused(message); }
        virtual void midiMessageSent(MidiMessage const& message) { ignoreUnused(message); }
        virtual void audioProcessedChanged(bool audioProcessed) { ignoreUnused(audioProcessed); }
        virtual void audioLevelChanged(SmallArray<float> peak) { ignoreUnused(peak); }
        virtual void cpuUsageChanged(float newCpuUsage) { ignoreUnused(newCpuUsage); }
        virtual void recordingTimeChanged(float newRecordingTime) { ignoreUnused(newRecordingTime); }
        virtual void timerCallback() { }
    };

    ToolbarSource();

    void process(MidiBuffer const& midiInput, MidiBuffer const& midiOutput, bool processedAudio = false);

    void timerCallback() override;

    void addListener(Listener* l);
    void removeListener(Listener* l);

    void setCPUUsage(float cpuUsage);

    void setRecorderTime(float time);

    class AudioPeakMeter {
    public:
        void write(AudioBuffer<float> const& samples)
        {
            for (int ch = 0; ch < numChannels; ch++) {
                auto const magnitude = ch < samples.getNumChannels() ? samples.getMagnitude(ch, 0, samples.getNumSamples()) : 0.0f;
                // NaN becomes 0, and +6dB is the limit because the meter could never decay from inf
                auto const peak = std::min(std::max(0.0f, magnitude), 2.0f);
                peaks[ch].store(std::max(peaks[ch].load(std::memory_order_relaxed), peak), std::memory_order_relaxed);
            }
        }

        SmallArray<float> getPeak()
        {
            SmallArray<float> result;
            for (int ch = 0; ch < numChannels; ch++) {
                // Large blocks can take longer than a frame, hold the last peak until the next one arrives
                if (auto const peak = peaks[ch].exchange(noData, std::memory_order_relaxed); peak != noData)
                    lastPeak[ch] = peak;
                result.add(lastPeak[ch]);
            }
            return result;
        }

    private:
        // The toolbar only shows the main stereo pair
        static constexpr int numChannels = 2;
        static constexpr float noData = -1.0f;
        std::atomic<float> peaks[numChannels] = { noData, noData };
        float lastPeak[numChannels] = { 0.0f, 0.0f };
    };

    AudioPeakMeter peakBuffer;

private:
    AtomicValue<int, Relaxed> lastMidiReceivedTime = 0;
    AtomicValue<int, Relaxed> lastMidiSentTime = 0;
    AtomicValue<int, Relaxed> lastAudioProcessedTime = 0;
    AtomicValue<float, Relaxed> cpuUsage;
    AtomicValue<float, Relaxed> recorderTime;

    moodycamel::ReaderWriterQueue<MidiMessage> lastMidiSent;
    moodycamel::ReaderWriterQueue<MidiMessage> lastMidiReceived;

    bool midiReceivedState = false;
    bool midiSentState = false;
    bool audioProcessedState = false;
    HeapArray<Listener*> listeners;
};

class VolumeSlider;
class AudioToolbar final : public Component
    , public ToolbarSource::Listener
    , public SettingsFileListener {
public:
    AudioToolbar(PluginProcessor* processor, PluginEditor* editor);

    ~AudioToolbar() override;

    void showDSPState(bool const dspState);
    void showLimiterState(bool enabled);
    void updateOversampling();
    void setLatencyDisplay(int samples);

    void recordingTimeChanged(float time) override;

    void lookAndFeelChanged() override;
    void resized() override;

    void settingsChanged(String const& name, var const& value) override;

private:
    PluginProcessor* pd;

    std::unique_ptr<CPUMeter> cpuMeter;
    std::unique_ptr<MIDIBlinker> midiBlinker;
    std::unique_ptr<VolumeComponent> volumeComponent;
    std::unique_ptr<PowerButton> powerButton;
    std::unique_ptr<LimiterButton> limiterButton;

    std::unique_ptr<SliderParameterAttachment> volumeAttachment;
    std::unique_ptr<StatusBadge> oversamplingBadge, dawLatencyBadge, recordingBadge;
    std::unique_ptr<Component> heavyToolbar;

#if JUCE_MAC
    struct ToolbarDragListener : public MouseListener {
        ToolbarDragListener(Component* parent)
            : parent(parent)
        {
            parent->addMouseListener(this, true);
        }

        void mouseEnter(MouseEvent const& e) override;
        void mouseExit(MouseEvent const& e) override;
        Component* parent;
    };
    ToolbarDragListener toolbarDragListener = ToolbarDragListener(this);
#endif

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AudioToolbar)
};
