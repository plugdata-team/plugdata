/*
 // Copyright (c) 2022 Timothy Schoen and Wasted Audio
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "Pd/Patch.h"

struct ExporterBase : public Component
    , public Value::Listener
    , public ThreadPool {

    // What the export button does: write to a folder the user picks, or run straight onto the device
    enum ExportAction {
        Export,
        Flash,
        FlashBootloader
    };

    ChildProcess process;
    TextButton exportButton = TextButton("Export");

    Value inputPatchValue = SynchronousValue();
    Value projectNameValue;
    Value projectCopyrightValue;
    Value exportTypeValue = SynchronousValue(var(1));

    // Set for a single run from the quick export menu, leaving the stored setting alone
    int exportTypeOverride = 0;

    bool blockDialog = false;

    std::function<void()> onSettingsChanged;

#if JUCE_WINDOWS
    static inline File const toolchainDir = ProjectInfo::appDataDir.getChildFile("Toolchain").getChildFile("usr");
    static inline String const exeSuffix = ".exe";
#else
    static inline File const toolchainDir = ProjectInfo::appDataDir.getChildFile("Toolchain");
    static inline String const exeSuffix = "";
#endif

    static inline File heavyExecutable = toolchainDir.getChildFile("bin").getChildFile("Heavy").getChildFile("Heavy" + exeSuffix);
    static inline SmallArray<File> tempFilesToDelete;

    bool validPatchSelected = false;
    bool canvasDirty = false;
    bool isTempFile = false;

    File patchFile;
    File openedPatchFile;
    File realPatchFile;

    PropertiesPanel panel;

    ExportingProgressView* exportingView;

    // Stops the export where it is: set when the exporter goes away, or when the user cancels
    AtomicValue<bool> shouldQuit = false;
    AtomicValue<bool> cancelled = false;

    // Keeps a cancel from killing the process while the export thread swaps in the next one
    CriticalSection processLock;

    Label unsavedLabel = Label("", "Warning: patch has unsaved changes");
    PluginEditor* editor;

    ExporterBase(PluginEditor* pluginEditor, ExportingProgressView* exportView)
        : ThreadPool(1, Thread::osDefaultStackSize, Thread::Priority::highest)
        , exportingView(exportView)
        , editor(pluginEditor)
    {
        addAndMakeVisible(exportButton);

        auto const backgroundColour = getThemeColours(*this).panelBackgroundColour;
        exportButton.setColour(TextButton::buttonColourId, backgroundColour.contrasting(0.05f));
        exportButton.setColour(TextButton::buttonOnColourId, backgroundColour.contrasting(0.1f));
        exportButton.setColour(ComboBox::outlineColourId, Colours::transparentBlack);

        PropertiesArray properties;

        auto* patchChooser = new PropertiesPanel::ComboComponent("Patch to export", inputPatchValue, { "Currently opened patch", "Other patch (browse)" });
        patchChooser->comboBox.setTextWhenNothingSelected("Choose a patch to export...");
        patchChooser->comboBox.setSelectedId(-1);
        properties.add(patchChooser);

        auto* nameProperty = new PropertiesPanel::EditableComponent<String>("Project Name (optional)", projectNameValue);
        nameProperty->setInputRestrictions("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
        properties.add(nameProperty);

        properties.add(new PropertiesPanel::EditableComponent<String>("Project Copyright (optional)", projectCopyrightValue));

        for (auto* property : properties) {
            property->setPreferredHeight(28);
        }

        panel.addSection("General", properties);

        panel.setContentWidth(400);

        addAndMakeVisible(panel);
        inputPatchValue.addListener(this);
        projectNameValue.addListener(this);
        projectCopyrightValue.addListener(this);

        if (auto const* cnv = editor->getCurrentCanvas()) {
            openedPatchFile = File::createTempFile(".pd");
            deleteTempFileLater(openedPatchFile);
            patchFile = cnv->patch.getCurrentFile();
            if (!patchFile.existsAsFile()) {
                openedPatchFile.replaceWithText(cnv->patch.getCanvasContent(), false, false, "\n");
                patchChooser->comboBox.setItemEnabled(1, true);
                patchChooser->comboBox.setSelectedId(1);
                realPatchFile = patchFile;
                patchFile = openedPatchFile;
                canvasDirty = false;
                isTempFile = true;
            } else {
                canvasDirty = cnv->patch.isDirty();
                openedPatchFile = patchFile;
                realPatchFile = patchFile;
            }

            if (realPatchFile.existsAsFile()) {
                projectNameValue = realPatchFile.getFileNameWithoutExtension();
            }
        } else {
            patchChooser->comboBox.setItemEnabled(1, false);
            patchChooser->comboBox.setSelectedId(0);
            validPatchSelected = false;
            canvasDirty = false;
        }

        exportButton.onClick = [this] { triggerExport(); };

        unsavedLabel.setColour(Label::textColourId, Colours::orange);
        addChildComponent(unsavedLabel);
    }

    ~ExporterBase() override
    {
        if (openedPatchFile.existsAsFile() && isTempFile) {
            openedPatchFile.deleteFile();
        }

        {
            ScopedLock lock(processLock);
            shouldQuit = true;
            if (process.isRunning())
                process.kill();
        }

        removeAllJobs(true, -1);
    }

    // The export finishes as soon as the step it's on is killed, and doesn't start another
    void cancelExport()
    {
        ScopedLock lock(processLock);
        cancelled = true;
        shouldQuit = true;
        if (process.isRunning())
            process.kill();
    }

    void startProcess(String const& command)
    {
        process.start(command);
    }

    uint32 getExitCode() const
    {
        return process.getExitCode();
    }

    ChildProcess* getProcess()
    {
        return &process;
    }

    bool waitForProcessToFinish(int timeoutMs)
    {
        return process.waitForProcessToFinish(timeoutMs);
    }

    virtual void getState(DynamicObject::Ptr state) = 0;
    virtual void setState(DynamicObject::Ptr state) = 0;

    // Options of the "Export type" property, empty if the exporter has only one
    virtual StringArray getExportTypes() const { return {}; }

    // What this run exports as, which isn't always what the settings say
    int getExportType() const { return exportTypeOverride ? exportTypeOverride : getValue<int>(exportTypeValue); }

    virtual ExportAction getExportAction() const { return Export; }

    // Everything the exporter needs before it can run
    virtual bool canPerformExport() const { return validPatchSelected && panel.isValid(); }

    // Hands the chosen patch over to another exporter
    void copyPatchSelectionTo(ExporterBase& other) const
    {
        other.patchFile = patchFile;
        other.realPatchFile = realPatchFile;
        other.projectNameValue = projectNameValue.getValue();
        other.projectCopyrightValue = projectCopyrightValue.getValue();

        other.blockDialog = true;
        other.inputPatchValue = inputPatchValue.getValue();
        other.blockDialog = false;
    }

    String getExportActionName() const
    {
        switch (getExportAction()) {
        case Flash:
            return "Flash";
        case FlashBootloader:
            return "Bootloader";
        default:
            return "Export";
        }
    }

    // Runs the export: flashing goes into a temp folder, everything else into a folder the user picks.
    // An exportType other than 0 applies to this run only.
    void triggerExport(int const exportType = 0)
    {
        exportTypeOverride = exportType;

        if (getExportAction() == Export) {
            Dialogs::showSaveDialog([_this = SafePointer(this)](URL const& url) {
                if (!_this)
                    return;

                auto const result = url.getLocalFile();
                if (result.getParentDirectory().exists()) {
                    _this->startExport(result);
                } else {
                    _this->exportTypeOverride = 0;
                }
            },
                "", "HeavyExport", nullptr, true);
        } else {
            auto const tempFolder = File::getSpecialLocation(File::tempDirectory).getChildFile("Heavy-" + Uuid().toString().substring(10));
            deleteTempFileLater(tempFolder);
            startExport(tempFolder);
        }
    }

    String pathToString(File const& file)
    {
#if JUCE_WINDOWS
        return file.getFullPathName().replaceCharacter('\\', '/');
#else
        return file.getFullPathName();
#endif
    }

    static void deleteTempFileLater(File const& script)
    {
        tempFilesToDelete.add(script);
    }

    static void deleteTempFiles()
    {
        for (auto& file : tempFilesToDelete) {
            if (file.existsAsFile())
                file.deleteFile();
            if (file.isDirectory())
                file.deleteRecursively();
        }
    }

    String startShellScriptWithOutput(String const& scriptText)
    {
        if (shouldQuit)
            return {};

        exportingView->logToConsole("\n\x1b[1;34m> " + scriptText + " \x1b[0m \n\n");

        File scriptFile = File::createTempFile(".sh");
        deleteTempFileLater(scriptFile);

        auto const bash = String("#!/bin/bash\n");
        scriptFile.replaceWithText(bash + scriptText, false, false, "\n");

        ChildProcess process;

#if JUCE_WINDOWS
        auto sh = toolchainDir.getChildFile("bin").getChildFile("sh.exe");
        auto arguments = StringArray { sh.getFullPathName(), "--login", scriptFile.getFullPathName().replaceCharacter('\\', '/') };
#else
        scriptFile.setExecutePermission(true);
        auto arguments = scriptFile.getFullPathName();
#endif
        process.start(arguments, ChildProcess::wantStdOut | ChildProcess::wantStdErr);
        return process.readAllProcessOutput();
    }

    void startShellScript(String const& scriptText)
    {
        exportingView->logToConsole("\n\x1b[1;92m> " + scriptText + " \x1b[0m \n\n");

        File scriptFile = File::createTempFile(".sh");
        deleteTempFileLater(scriptFile);

#if JUCE_WINDOWS
        auto const gccColourFlags = String("export CFLAGS=\"-fdiagnostics-color=always\"\nexport CXXFLAGS=\"-fdiagnostics-color=always\"\n ");
#else
        auto const gccColourFlags = String("export TERM=xterm-256color\nexport GCC_URLS=no\n");
#endif
        auto const bash = String("#!/bin/bash\n");
        scriptFile.replaceWithText(bash + gccColourFlags + scriptText, false, false, "\n");

        ScopedLock lock(processLock);
        if (shouldQuit)
            return;

#if JUCE_WINDOWS
        auto sh = toolchainDir.getChildFile("bin").getChildFile("sh.exe");
        process.start(StringArray { sh.getFullPathName(), "--login", scriptFile.getFullPathName().replaceCharacter('\\', '/') });
#else
        // The pty makes the script a session leader, so killing it hangs up on whatever it started too
        scriptFile.setExecutePermission(true);
        process.start(scriptFile.getFullPathName(), ChildProcess::wantStdOut | ChildProcess::wantStdErr | ChildProcess::wantTtyOut);
#endif
    }

    void startExport(File const& outDir)
    {
        auto patchPath = pathToString(patchFile);
        auto const& outPath = pathToString(outDir);

        auto projectTitle = projectNameValue.toString();
        auto projectCopyright = projectCopyrightValue.toString();

        if (!projectTitle.unquoted().containsNonWhitespaceChars()) {
            if (!realPatchFile.getFileNameWithoutExtension().isEmpty())
                projectTitle = realPatchFile.getFileNameWithoutExtension();
            else
                projectTitle = "Untitled";
        }
        // Replace dash and space with underscore
        projectTitle = projectTitle.replaceCharacter('-', '_').replaceCharacter(' ', '_');

        // Add original file location to search paths
        auto searchPaths = StringArray {};
        if (realPatchFile.existsAsFile() && !realPatchFile.isRoot()) // Make sure file actually exists
        {
            searchPaths.add(pathToString(realPatchFile.getParentDirectory()).quoted());
        }
        editor->pd->setThis();

        // Get pd's search paths
        char* paths[1024];
        int numItems;
        pd::Interface::getSearchPaths(paths, &numItems);

        for (int i = 0; i < numItems; i++) {
            searchPaths.add(String(paths[i]).quoted());
        }

        // Make sure we don't add the file location twice
        searchPaths.removeDuplicates(false);
        auto const action = getExportAction();

        shouldQuit = false;
        cancelled = false;

        addJob([this, action, patchPath, outDir, outPath, projectTitle, projectCopyright, searchPaths]() mutable {
            exportingView->monitorProcessOutput(getProcess());
            exportingView->showState(action == Export ? ExportingProgressView::Exporting : ExportingProgressView::Flashing);
            exportingView->reportStatus("Generating code");

            FileSystemWatcher::addGlobalIgnorePath(outPath);

            // Exporters delete folders like bin and Source when they're done, so keep them away from existing files
            bool const hasExistingFiles = outDir.getNumberOfChildFiles(File::findFilesAndDirectories) > 0;
            auto const exportDir = hasExistingFiles ? outDir.getNonexistentChildFile("heavy-export", "", false) : outDir;

            bool result = performExport(patchPath, pathToString(exportDir), projectTitle, projectCopyright, searchPaths);

            if (hasExistingFiles) {
                if (!result) {
                    for (auto const& file : exportDir.findChildFiles(File::findFilesAndDirectories, false)) {
                        auto const target = outDir.getChildFile(file.getFileName());
                        if (!file.moveFileTo(target) && !file.copyDirectoryTo(target))
                            result = true;
                    }
                }
                exportDir.deleteRecursively();
            }

            // The exporter is going away, so there's no one left to tell
            if (shouldQuit && !cancelled)
                return;

            if (cancelled)
                exportingView->showState(ExportingProgressView::NotExporting);
            else if (action == FlashBootloader)
                exportingView->showState(result ? ExportingProgressView::BootloaderFlashFailure : ExportingProgressView::BootloaderFlashSuccess);
            else
                exportingView->showState(result ? ExportingProgressView::Failure : ExportingProgressView::Success);

            exportingView->stopMonitoring();

            MessageManager::callAsync([_this = SafePointer(this)] {
                if (!_this)
                    return;

                _this->exportTypeOverride = 0;
                _this->repaint();
            });

            FileSystemWatcher::removeGlobalIgnorePath(outPath);
        });
    }

    void valueChanged(Value& v) override
    {
        if (v.refersToSameSourceAs(inputPatchValue)) {
            int const idx = getValue<int>(v);

            if (idx == 1) {
                patchFile = openedPatchFile;
                validPatchSelected = true;
                unsavedLabel.setVisible(canvasDirty);
            } else if (idx == 2 && !blockDialog) {
                Dialogs::showOpenDialog([this, _this = SafePointer(this)](URL const& url) {
                    if (!_this)
                        return;

                    auto const result = url.getLocalFile();
                    if (result.existsAsFile()) {
                        patchFile = result;
                        validPatchSelected = true;
                    } else {
                        inputPatchValue = -1;
                        patchFile = "";
                        validPatchSelected = false;
                    }
                    unsavedLabel.setVisible(false);
                    NullCheckedInvocation::invoke(onSettingsChanged);
                },
                    true, false, "*.pd", "HeavyPatchLocation", nullptr);
            }
        }

        updateExportButton();
        NullCheckedInvocation::invoke(onSettingsChanged);
    }

    // Not safe to call from the constructor: the export action is decided by the derived exporter
    void updateExportButton()
    {
        exportButton.setEnabled(canPerformExport());
        exportButton.setButtonText(getExportActionName());
    }

    void resized() override
    {
        auto const bottomStrip = exportButton.isVisible() || unsavedLabel.isVisible() ? 50 : 0;

        unsavedLabel.setBounds(10, getHeight() - 42, getWidth(), 42);
        panel.setBounds(0, 0, getWidth(), getHeight() - bottomStrip);
        exportButton.setBounds(getLocalBounds().removeFromBottom(23).removeFromRight(80).translated(-10, -10));
    }

    static File createMetaJson(DynamicObject::Ptr const& metaJson)
    {
        auto const metadata = File::createTempFile(".json");
        deleteTempFileLater(metadata);
        String const metaString = JSON::toString(var(metaJson.get()));
        metadata.replaceWithText(metaString, false, false, "\n");
        return metadata;
    }

private:
    virtual bool performExport(String const& pdPatch, String const& outdir, String const& name, String const& copyright, StringArray const& searchPaths) = 0;
};
