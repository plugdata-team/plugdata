/*
 // Copyright (c) 2026 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

class Recorder {
public:
    ~Recorder() { stopWriting(); }

    void prepare(double const sampleRateToUse, int const numChannelsToUse)
    {
        sampleRate = sampleRateToUse;
        numChannels = numChannelsToUse;
    }

    // Real-time safe. Call from the end of processBlock().
    void write(AudioBuffer<float> const& buffer)
    {
        ScopedLock const sl(writerLock);
        if (activeWriter != nullptr) {
            activeWriter->write(buffer.getArrayOfReadPointers(), buffer.getNumSamples());
            samplesRecorded += static_cast<int64>(buffer.getNumSamples());
        }
    }

    void toggleRecording(PluginEditor* editor)
    {
        if (editor && isRecording()) {
            stopWriting();
            showExportDialog(editor);
        } else {
            startRecordingToTemp();
        }
    }

    bool isRecording() const noexcept { return activeWriter != nullptr; }
    double getElapsedSeconds() const noexcept { return sampleRate > 0 ? samplesRecorded / sampleRate : 0.0; }

private:
    void startRecordingToTemp()
    {
        stopWriting();

        if (sampleRate <= 0 || numChannels <= 0)
            return;

        // Record to a temp WAV; on stop we re-encode to the user's chosen format.
        tempFile = std::make_unique<TemporaryFile>(".wav");
        std::unique_ptr<OutputStream> fileStream = tempFile->getFile().createOutputStream();
        if (fileStream == nullptr)
            return;

        auto const options = AudioFormatWriterOptions { }
                                 .withSampleRate(sampleRate)
                                 .withNumChannels(numChannels)
                                 .withBitsPerSample(24);

        if (auto writer = WavAudioFormat().createWriterFor(fileStream, options)) {
            if (!backgroundThread.isThreadRunning() && !backgroundThread.startThread())
                return;
            threadedWriter.reset(new AudioFormatWriter::ThreadedWriter(
                writer.release(), backgroundThread, 32768));

            samplesRecorded = 0;
            ScopedLock const sl(writerLock);
            activeWriter = threadedWriter.get();
        }
    }

    void stopWriting()
    {
        {
            ScopedLock const sl(writerLock);
            activeWriter = nullptr;
        }
        threadedWriter.reset(); // flushes FIFO and finalises file
    }

    void showExportDialog(PluginEditor* editor)
    {
        if (tempFile == nullptr)
            return;

        auto recordingFile = tempFile->getFile();
        tempFile.release(); // don't let ~TemporaryFile delete it out from under the dialog

        Dialogs::showAudioExportDialog(&editor->openedDialog, editor, recordingFile);
    }

    TimeSliceThread backgroundThread { "Audio Recorder Thread" };
    std::unique_ptr<AudioFormatWriter::ThreadedWriter> threadedWriter;

    CriticalSection writerLock;
    AudioFormatWriter::ThreadedWriter* activeWriter = nullptr; // guarded by writerLock

    double sampleRate = 0.0;
    int numChannels = 0;
    AtomicValue<int64> samplesRecorded { 0 };

    std::unique_ptr<TemporaryFile> tempFile;
};
