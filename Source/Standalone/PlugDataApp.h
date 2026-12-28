/*
   This file is part of the JUCE library.
   Copyright (c) 2020 - Raw Material Software Limited

   JUCE is an open source library subject to commercial or open-source
   licensing.

   By using JUCE, you agree to the terms of both the JUCE 6 End-User License
   Agreement and JUCE Privacy Policy (both effective as of the 16th June 2020).

   End User License Agreement: www.juce.com/juce-6-licence
   Privacy Policy: www.juce.com/juce-privacy-policy

   Or: You may also use this code under the terms of the GPL v3 (see
   www.gnu.org/licenses).

   JUCE IS PROVIDED "AS IS" WITHOUT ANY WARRANTY, AND ALL WARRANTIES, WHETHER
   EXPRESSED OR IMPLIED, INCLUDING MERCHANTABILITY AND FITNESS FOR PURPOSE, ARE
   DISCLAIMED.
*/
#include <juce_gui_basics/juce_gui_basics.h>

#include "Utility/Config.h"
#include "Utility/Fonts.h"
#include "Utility/OSUtils.h"
#include "Utility/PatchInfo.h"
#include "Pd/Setup.h"

#include "PlugDataWindow.h"
#include "Canvas.h"
#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "Dialogs/Dialogs.h"

#if JUCE_WINDOWS
#    include <filesystem>
#endif

#ifdef _WIN32
#    include <io.h>
#    include <windows.h>
#    include <winbase.h>
#endif
#ifdef _MSC_VER /* This is only for Microsoft's compiler, not cygwin, e.g. */
#    define snprintf _snprintf
#endif

class PlugDataApp final : public JUCEApplication {

#if JUCE_IOS
    static void openURL(URL const& url)
    {
        if (auto const* app = dynamic_cast<PlugDataApp*>(JUCEApplication::getInstance()))
            app->fileOpened(url);
    }

    static inline bool hasOpenFunction = OSUtils::addOpenURLMethodToDelegate(openURL);
#endif

#if JUCE_LINUX || JUCE_BSD
    Image logo = BinaryData::loadImage(BinaryData::plugdata_logo_png);
#endif

public:
    PlugDataApp()
    {
        PluginHostType::jucePlugInClientCurrentWrapperType = AudioProcessor::wrapperType_Standalone;
    }

    String const getApplicationName() override
    {
        return "plugdata";
    }
    String const getApplicationVersion() override
    {
        return PLUGDATA_VERSION;
    }
    bool moreThanOneInstanceAllowed() override
    {
#if JUCE_WINDOWS
        // Explorer starts the executable for each file. Let the running editor handle the open.
        return false;
#else
        return true;
#endif
    }

    PlugDataWindow* getFrontWindow() const
    {
        auto& desktop = Desktop::getInstance();
        for (int i = desktop.getNumComponents(); --i >= 0;) {
            if (auto* window = dynamic_cast<PlugDataWindow*>(desktop.getComponent(i)))
                return window;
        }
        return nullptr;
    }

    void fileOpened(URL const& url) const
    {
        auto const file = url.getLocalFile();
        auto* window = getFrontWindow();
        if (!window || !file.existsAsFile())
            return;

        if (auto* editor = dynamic_cast<PluginEditor*>(window->mainComponent->getEditor())) {
            if (file.hasFileExtension("pd"))
                editor->getTabComponent().openPatch(url);
            else if (file.hasFileExtension("plugdata"))
                editor->installPackage(file);
        }
    }

    void openFiles(StringArray const& args) const
    {
        auto const directory = File::getCurrentWorkingDirectory();
        for (auto const& arg : args)
            fileOpened(URL(directory.getChildFile(arg.unquoted())));
    }

    void anotherInstanceStarted(String const& commandLine) override
    {
        if (auto* window = getFrontWindow()) {
            window->setMinimised(false);
            window->toFront(true);
        }
        openFiles(StringArray::fromTokens(commandLine, true));
    }

    void initialise(String const& arguments) override
    {
        LookAndFeel::getDefaultLookAndFeel().setColour(ResizableWindow::backgroundColourId, Colours::transparentBlack);

        auto* settings = SettingsFile::getInstance()->initialise();

        auto const displayArea = Desktop::getInstance().getDisplays().getPrimaryDisplay()->userBounds.getSmallestIntegerContainer();
        auto windowSize = settings->getProperty<VarArray>("window_size");
        auto bounds = displayArea.withSizeKeepingCentre(static_cast<int>(windowSize[0]), static_cast<int>(windowSize[1])).getIntersection(displayArea);

        pluginHolder = std::make_unique<StandalonePluginHolder>();

        auto* pd = dynamic_cast<PluginProcessor*>(pluginHolder->processor.get());
        pd->lastUIWidth = bounds.getWidth();
        pd->lastUIHeight = bounds.getHeight();

        auto* mainWindow = new PlugDataWindow(pluginHolder->processor->createEditorAndMakeActive());
        mainWindow->setBoundsConstrained(bounds);

        mainWindow->setVisible(true);
        if (settings->getProperty<bool>("window_maximised"))
            mainWindow->maximise();
        parseSystemArguments(arguments);

        // Timers started inside initialise() fire early, so start the delay once the message loop runs
        MessageManager::callAsync([this, pd] {
            if (pluginHolder)
                pluginHolder->scheduleAudioStartup(pd->patches.empty());
        });

#if JUCE_LINUX || JUCE_BSD
        mainWindow->getPeer()->setIcon(logo);
#endif
    }

    void shutdown() override
    {
        if (pluginHolder)
            pluginHolder->stopPlaying();
        pluginHolder = nullptr;
    }

    int parseSystemArguments(String const& arguments) const
    {
        auto args = StringArray::fromTokens(arguments, true);
        size_t const argc = args.size();

        auto argv = std::vector<char const*>(argc);

        for (int i = 0; i < args.size(); i++) {
            argv[i] = args.getReference(i).toRawUTF8();
        }

        t_namelist* openlist = nullptr;
        t_namelist* messagelist = nullptr;

        constexpr int retval = 0; // parse_startup_arguments(argv.data(), argc, &openlist, &messagelist);

        StringArray openedPatches;
        // open patches specifies with "-open" args
        for (auto const* nl = openlist; nl; nl = nl->nl_next) {
            auto toOpen = File(String(nl->nl_string).unquoted());
            if (toOpen.existsAsFile() && toOpen.hasFileExtension("pd")) {

                fileOpened(URL(toOpen));
                openedPatches.add(toOpen.getFullPathName());
            }
        }

#if JUCE_LINUX || JUCE_WINDOWS
        openFiles(args);
#endif

        /* send messages specified with "-send" args */
        for (auto const* nl = messagelist; nl; nl = nl->nl_next) {
            t_binbuf* b = binbuf_new();
            binbuf_text(b, nl->nl_string, strlen(nl->nl_string));
            binbuf_eval(b, nullptr, 0, nullptr);
            binbuf_free(b);
        }

        namelist_free(openlist);
        namelist_free(messagelist);
        messagelist = nullptr;

        return retval;
    }

    void systemRequestedQuit() override
    {
        if (ModalComponentManager::getInstance()->cancelAllModalComponents()) {
            Timer::callAfterDelay(100,
                [] {
                    if (auto const app = JUCEApplicationBase::getInstance())
                        app->systemRequestedQuit();
                });
        } else if (auto* window = getFrontWindow()) {
            window->closeButtonPressed();
        } else {
            quit();
        }
    }

    std::unique_ptr<StandalonePluginHolder> pluginHolder;
};

StandalonePluginHolder* StandalonePluginHolder::getInstance()
{
    if (PluginHostType::getPluginLoadedAs() == AudioProcessor::wrapperType_Standalone) {
        return dynamic_cast<PlugDataApp*>(JUCEApplicationBase::getInstance())->pluginHolder.get();
    }

    return nullptr;
}

void StandalonePluginHolder::setupAudioDevices()
{
#if JUCE_IOS
    deviceManager.addAudioCallback(&maxSizeEnforcer);
#else
    deviceManager.addAudioCallback(this);
#endif
    reloadAudioDeviceState();
}

void StandalonePluginHolder::shutDownAudioDevices()
{
    saveAudioDeviceState();

#if JUCE_IOS
    deviceManager.removeAudioCallback(&maxSizeEnforcer);
#else
    deviceManager.removeAudioCallback(this);
#endif
}
