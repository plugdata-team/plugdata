#include "Components/ColourPicker.h"
#include "DetectiveMode.h"
#include "Dialogs/SnapSettings.h"
#include "Dialogs/DebugSettings.h"
#include "Dialogs/Dialogs.h"

// Covers the small, previously-untouched UI panels:
//
//  - ColourPicker: shown as a callout, driven through its hue/saturation
//    space, brightness selector, sliders and hex field by clicking children
//  - SnapSettings and DebugSettings: the statusbar callouts; every
//    toggle in them is clicked (settings writes go to the isolated test
//    settings copy, never the user's settings.json)
//  - AudioExportDialog: fed a freshly generated wav "recording", its
//    destination redirected to a temp file through the same label binding
//    the browse button uses, exported, then cancelled
//
// All callouts are modal, so each section dismisses them before moving on.

class SmallUITest : public PlugDataUnitTest
{
public:
    SmallUITest(PluginEditor* editor) : PlugDataUnitTest(editor, "Small UI Test")
    {
    }

private:
    void perform() override
    {
        beginTest("Colour picker");

        colourCallbacks = 0;
        auto const screenBounds = editor->getScreenBounds().withSizeKeepingCentre(10, 10);
        ColourPicker::getInstance()->show(editor, editor->getTopLevelComponent(), false, Colours::red, screenBounds, [this](Colour const c) {
            pickedColour = c;
            ++colourCallbacks;
        });
        // Showing the picker can itself notify. Count only the interactions below.
        colourCallbacks = 0;

        Timer::callAfterDelay(100, [this] {
            auto* picker = ColourPicker::getInstance();
            TestHelpers::clickThrough(picker);
            picker->createComponentSnapshot(picker->getLocalBounds());
            if (colourCallbacks > 0)
                expect(pickedColour == picker->getCurrentColour(), "the callback must report the selected colour");

            ModalComponentManager::getInstance()->cancelAllModalComponents();
            ColourPicker::getInstance()->hideEyedropper();
            // Black is a valid result (in particular from the eyedropper).
            expect(colourCallbacks > 0, "interacting with the picker must produce colour callbacks");

            showSnapSettings();
        });
    }

    void showSnapSettings()
    {
        beginTest("Snap settings");
        auto const screenBounds = editor->getScreenBounds().withSizeKeepingCentre(10, 10);
        SnapSettings::show(editor, screenBounds);

        Timer::callAfterDelay(100, [this] {
            clickModalCalloutChildren();
            ModalComponentManager::getInstance()->cancelAllModalComponents();
            showDebugSettings();
        });
    }

    void showDebugSettings()
    {
        beginTest("Debug settings");
        auto* settings = SettingsFile::getInstance();
        auto const savedMaster = settings->getProperty<bool>("debug_enabled");
        auto const savedTips = settings->getProperty<bool>("debug_connections");
        auto const savedCables = settings->getProperty<bool>("connection_activity");
        auto const savedObjects = settings->getProperty<bool>("object_activity");
        auto const savedAnimation = settings->getProperty<bool>("message_animation");

        auto checkDebug = [this, settings](bool master, bool tips, bool cables, bool objects, bool animation) {
            settings->setProperty("debug_enabled", master);
            settings->setProperty("debug_connections", tips);
            settings->setProperty("connection_activity", cables);
            settings->setProperty("object_activity", objects);
            settings->setProperty("message_animation", animation);
            settings->triggerSettingsChange("debug_enabled");
            expect(plugdata_debugging_enabled() == (master && tips));
            expect(plugdata_activity_enabled() == (master && (cables || objects || animation)));
            expect(editor->pd->showConnectionActivity == (master && cables));
            expect(editor->pd->showObjectActivity == (master && objects));
            expect(editor->pd->detectiveMode->isEnabled() == (master && animation));
        };
        for (int mask = 0; mask < 32; ++mask)
            checkDebug(mask & 16, mask & 8, mask & 4, mask & 2, mask & 1);
        editor->pd->detectiveMode->step();
        expect(!editor->pd->detectiveMode->isPaused(), "stepping without a message must not pause playback");
        editor->pd->detectiveMode->paused = true;
        expect(editor->pd->detectiveMode->isPaused());
        checkDebug(false, false, false, false, false);
        expect(!editor->pd->detectiveMode->isPaused(), "disabling Debug must reset playback");

        auto const screenBounds = editor->getScreenBounds().withSizeKeepingCentre(10, 10);
        DebugSettings::show(editor, screenBounds);

        Timer::callAfterDelay(100, [=, this] {
            auto* callout = TestHelpers::findChildOfType<DebugSettings>(Component::getCurrentlyModalComponent());
            expect(callout != nullptr);
            auto enable = [callout](String const& label) {
                if (callout) {
                    for (auto* control : callout->getChildren())
                        if (control->getName() == label && control->isEnabled())
                            TestHelpers::simulateClick(control);
                }
            };
            enable("Debug");
            expect(settings->getProperty<bool>("debug_enabled"), "the callout must turn on global debugging");
            settings->triggerSettingsChange("debug_enabled");
            enable("Detective mode");
            settings->triggerSettingsChange("message_animation");
            expect(editor->pd->detectiveMode->isEnabled(), "the callout must enable message animation");
            clickModalCalloutChildren();
            ModalComponentManager::getInstance()->cancelAllModalComponents();

            beginTest("Plugin mode suspends debugging");
            checkDebug(true, true, true, true, true);
            auto& tabs = editor->getTabComponent();
            if (auto* canvas = tabs.newPatch()) {
                tabs.openInPluginMode(canvas->refCountedPatch);
                tabs.updateNow();
                expect(editor->isInPluginMode());
                expect(!plugdata_debugging_enabled() && !plugdata_activity_enabled());
                expect(!editor->pd->showConnectionActivity && !editor->pd->showObjectActivity);
                expect(!editor->pd->detectiveMode->isEnabled());
                expect(settings->getProperty<bool>("debug_enabled"));

                settings->setProperty("connection_activity", false);
                settings->triggerSettingsChange("connection_activity");
                expect(!plugdata_debugging_enabled() && !plugdata_activity_enabled());
                expect(!editor->pd->detectiveMode->isEnabled());
                editor->invokeDirectly(CommandIDs::TogglePluginMode, false);
                expect(!editor->isInPluginMode());
                expect(plugdata_debugging_enabled() && plugdata_activity_enabled());
                expect(!editor->pd->showConnectionActivity && editor->pd->showObjectActivity);
                expect(editor->pd->detectiveMode->isEnabled());
                if (auto* restored = tabs.getCurrentCanvas())
                    tabs.closeTab(restored);
            } else {
                expect(false, "creating the plugin mode test patch failed");
            }
            checkDebug(savedMaster, savedTips, savedCables, savedObjects, savedAnimation);
            showAudioExport();
        });
    }

    void showAudioExport()
    {
        beginTest("Audio export dialog");

        // Generate a short wav "recording" like the one plugdata's recorder produces
        recordingFile = File::getSpecialLocation(File::tempDirectory).getChildFile("plugdata_test_recording.wav");
        recordingFile.deleteFile();
        {
            WavAudioFormat format;
            FileOutputStream* stream = new FileOutputStream(recordingFile);
            std::unique_ptr<AudioFormatWriter> writer(format.createWriterFor(stream, 44100.0, 2, 16, {}, 0));
            AudioBuffer<float> buffer(2, 4410);
            for (int i = 0; i < buffer.getNumSamples(); i++) {
                auto const sample = std::sin(i * 0.05f) * 0.5f;
                buffer.setSample(0, i, sample);
                buffer.setSample(1, i, sample);
            }
            writer->writeFromAudioSampleBuffer(buffer, 0, buffer.getNumSamples());
        }

        exportedFile = File::getSpecialLocation(File::tempDirectory).getChildFile("plugdata_test_export.wav");
        exportedFile.deleteFile();

        Dialogs::showAudioExportDialog(&editor->openedDialog, editor, recordingFile);

        Timer::callAfterDelay(100, [this] {
            auto* dialog = editor->openedDialog.get();
            if (!dialog) {
                expect(false, "audio export dialog must open");
                signalDone(false);
                return;
            }

            // Redirect the destination the way choosing a file in the browser does
            auto* pathComponent = TestHelpers::findChildOfType<PropertiesPanel::PathComponent>(dialog);
            expect(pathComponent != nullptr, "the destination path component must be found");
            if (pathComponent)
                pathComponent->setPath(exportedFile.getFullPathName());

            auto* exportButton = TestHelpers::findButtonWithText(dialog, "Export");
            expect(exportButton != nullptr, "the export button must be found");
            if (pathComponent && exportButton)
                exportButton->onClick();

            // The export runs on a thread; give it time, then verify and cancel
            Timer::callAfterDelay(800, [this] {
                expect(exportedFile.existsAsFile() && exportedFile.getSize() > 0, "the export must write the destination file");

                if (auto* dialog = editor->openedDialog.get()) {
                    if (auto* cancelButton = TestHelpers::findButtonWithText(dialog, "Cancel"))
                        cancelButton->onClick();
                }

                Timer::callAfterDelay(100, [this] {
                    editor->openedDialog.reset(nullptr);
                    expect(!recordingFile.existsAsFile(), "cancelling must delete the temporary recording");
                    exportedFile.deleteFile();
                    signalDone(true);
                });
            });
        });
    }

    // Clicks everything inside the currently active modal component (the callout)
    static void clickModalCalloutChildren()
    {
        if (auto* modal = Component::getCurrentlyModalComponent()) {
            TestHelpers::clickThrough(modal);
            modal->createComponentSnapshot(modal->getLocalBounds());
        }
    }

    Colour pickedColour;
    int colourCallbacks = 0;
    File recordingFile, exportedFile;
};
