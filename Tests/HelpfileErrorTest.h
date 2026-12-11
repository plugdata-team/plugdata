class HelpFileErrorTest : public PlugDataUnitTest
{
public:
    HelpFileErrorTest(PluginEditor* editor) : PlugDataUnitTest(editor, "Helpfile Error Test")
    {
    }

private:
    // Patches that print console errors by design, or that wait for a fix. Paths are relative to Documentation
    static inline StringArray const ignoredPatches = {
        // Abstractions that need arguments
        "7.stuff/synth/preset.pd",
        "12.live-electronics-tutorial/Part.07-Sampling.Delay.Granulation/30-Sampling(buffer)/5.Sample-Synth/sampvoice.pd",

        // Errors on purpose or missing third-party modules
        "13.pdlua/pdlua/examples/list-pak-help.pd", // creates objects with invalid arguments on purpose
        "13.pdlua/pdlua/examples/list-unpack-help.pd",
        "12.live-electronics-tutorial/Part.01-The.Basics/01-Pd.Quickstart/6.Audio.DSP.Pd/5.DSP-Feedback.Loop.pd", // demonstrates a DSP loop
        "9.else/abs.pd~-help.pd", // [pd~] needs a separate Pd installation
        "14.gem/pix_blobtracker-help.pd", // needs iemmatrix
        "14.gem/pix_freeframe-help.pd", // needs the FreeFrame plugin 'WaveVFX'
#ifndef ENABLE_SFIZZ
        "9.else/sfz~-help.pd", // [sfz~] doesn't exist without sfizz
        "9.else/sfont~-help.pd", // embeds [sfz~]
        "12.live-electronics-tutorial/Part.07-Sampling.Delay.Granulation/30-Sampling(buffer)/5.Sample-Synth/3.[sfont~].[sfz~].pd",
#endif
    };

    // The sources of the externals documented here are not compiled
    static constexpr char const* skippedFolder = "6.externs/";

    String relativePath(File const& file) const
    {
        return file.getRelativePathFrom(docsDir).replaceCharacter('\\', '/');
    }

    void perform() override
    {
        HeapArray<File> allHelpfiles;
        loggedErrors.clear();
        docsDir = ProjectInfo::appDataDir.getChildFile("Documentation");
        ignoredWithErrors.clear();

        logMessage("Ignoring " + String(ignoredPatches.size()) + " patches with known console errors:\n" + ignoredPatches.joinIntoString("\n"));
        // Load Gem up front, so clashes with its object names don't depend on the order patches are opened in
        editor->pd->lockAudioThread();
        pd::Instance::loadLibrary("Gem");
        editor->pd->unlockAudioThread();

        auto const filter = StringArray::fromTokens(SystemStats::getEnvironmentVariable("PLUGDATA_HELPFILE_FILTER", {}), ",", "");

        // Open every helpfile, this will make sure it initialises and closes every object at least once (but probasbly a whole bunch of times in different contexts)
        // Run with AddressSanitizer, UBSanitizer or ThreadSanitizer to find all memory, UB and threading problems
        for(auto& file : OSUtils::iterateDirectory(docsDir, true, true))
        {
            if(file.hasFileExtension(".pd") && !relativePath(file).startsWith(skippedFolder))
            {
                allHelpfiles.add(file);
            }
        }

        filtered = !filter.isEmpty();
        if (filtered) {
            allHelpfiles.remove_if([&filter](File const& file) {
                return std::none_of(filter.begin(), filter.end(), [&file](String const& token) {
                    return token.trim().isNotEmpty() && file.getFullPathName().contains(token.trim());
                });
            });
        }

        allHelpfiles.sort();
        openHelpfilesRecursively(editor->getTabComponent(), allHelpfiles);
    }

    void openHelpfilesRecursively(TabComponent& tabbar, HeapArray<File>& helpFiles)
    {
        if(helpFiles.empty())
        {
            ProjectInfo::appDataDir.getChildFile("console-errors.md").replaceWithText(loggedErrors);
            beginTest("Console error summary");
            if (loggedErrors.isNotEmpty())
                logMessage(loggedErrors);
            for (auto const& ignored : ignoredPatches) {
                if (!filtered && !ignoredWithErrors.contains(ignored))
                    logMessage("Ignored patch no longer reports errors, remove it from the ignore list: " + ignored);
            }
            expect(loggedErrors.isEmpty(), "Help patches reported console errors (listed above)");
            signalDone(true);
            return;
        }

        auto helpFile = helpFiles.back();
        helpFiles.remove_at(helpFiles.size() - 1);

        beginTest(String(helpFiles.size()) + " -> " + helpFile.getFullPathName());

        editor->pd->flushConsoleMessages();
        editor->getSidebarForPanel(Sidebar::ConsolePanel)->clearConsole();
        tabbar.openPatch(URL(helpFile));
        auto* cnv = tabbar.getCurrentCanvas();
        auto* pd = cnv->pd;
        auto* editor = cnv->editor;

        // Click everything
        cnv->locked.setValue(true);
        editor->pd->volume->store(0.0f);
        editor->pd->lockAudioThread();
        editor->pd->sendMessage("pd", "dsp", { 1.0f });
        editor->pd->unlockAudioThread();
        
        editor->pd->flushMessageQueue();
        pd->flushConsoleMessages();

        StringArray errors;
        for(auto& [ptr, message, type, length, repeats] : pd->getConsoleMessages())
        {
            // cyclone reports deprecated objects as errors, and [plot] reports docs patches that declare the float template without a [struct]
            if(type == 1 && !(message.startsWith("[cyclone/") && message.contains("] is deprecated")) && !message.endsWith(": no canvas for this template"))
                errors.add(message);
        }

        auto const relative = relativePath(helpFile);
        if (ignoredPatches.contains(relative))
        {
            if (!errors.isEmpty())
                ignoredWithErrors.add(relative);
            errors.clear();
        }

        if(!errors.isEmpty())
        {
            loggedErrors += "\n\n\n" + helpFile.getFullPathName() + "\n--------------------------------------------------------------------------\n";
            for(auto& error : errors)
            {
                loggedErrors += error + "\n";
            }
        }
        while(auto* cnv = tabbar.getCurrentCanvas()) {
            tabbar.closeTab(cnv);
        }
        MessageManager::callAsync([this, &tabbar, helpFiles]() mutable {
            openHelpfilesRecursively(tabbar, helpFiles);
        });
        
        editor->getSidebarForPanel(Sidebar::ConsolePanel)->clearConsole();
    }

    
    String loggedErrors;
    File docsDir;
    StringArray ignoredWithErrors;
    bool filtered = false;
};
