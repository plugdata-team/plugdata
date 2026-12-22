/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#include <clocale>
#include <memory>
#include <fstream>

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include "PluginProcessor.h"
#include "Pd/Library.h"

#include "Utility/Config.h"
#include "Utility/Fonts.h"
#include "Utility/SettingsFile.h"
#include "Utility/PluginParameter.h"
#include "Utility/OSUtils.h"
#include "Utility/MidiDeviceManager.h"
#include "Utility/Autosave.h"
#include "Utility/Decompress.h"
#include "Standalone/InternalSynth.h"

#include "Utility/Presets.h"
#include "Canvas.h"
#include "DetectiveMode.h"
#include "PluginMode.h"
#include "PluginEditor.h"
#include "LookAndFeel.h"
#include "Object.h"
#include "Statusbar.h"
#include "Toolbar.h"

#include "Dialogs/Dialogs.h"
#include "Components/ConnectionMessageDisplay.h"
#include "Utility/Recorder.h"

#include "Sidebar/Sidebar.h"

#include "Object.h"

extern "C" {
#include <pd-cyclone/shared/common/file.h>
EXTERN char* pd_version;
EXTERN int gem_is_global;
}

AudioProcessor::BusesProperties PluginProcessor::buildBusesProperties()
{
#if JUCE_IOS

    if (ProjectInfo::isStandalone) {
        return BusesProperties().withOutput("Output", AudioChannelSet::stereo(), true).withInput("Input", AudioChannelSet::mono(), true);
    }
    // If you intend to build AUv3 on macOS, you'll also need these
    if (ProjectInfo::isFx) {
        return BusesProperties().withOutput("Output", AudioChannelSet::stereo(), true).withInput("Input", AudioChannelSet::stereo(), true);
    } else {
        return BusesProperties().withOutput("Output", AudioChannelSet::stereo(), true);
    }
#else
    AudioProcessor::BusesProperties busesProperties;

    if (ProjectInfo::isStandalone) {
        busesProperties.addBus(true, "Main Input", AudioChannelSet::stereo(), true);
        busesProperties.addBus(false, "Main Output", AudioChannelSet::stereo(), true);
    } else {
        busesProperties.addBus(true, "Main Input", AudioChannelSet::stereo(), true);

        for (int i = 1; i < numInputBuses; i++)
            busesProperties.addBus(true, "Aux Input " + String(i), AudioChannelSet::stereo(), false);

        busesProperties.addBus(false, "Main Output", AudioChannelSet::stereo(), true);

        for (int i = 1; i < numOutputBuses; i++)
            busesProperties.addBus(false, "Aux Output" + String(i), AudioChannelSet::stereo(), false);
    }

    return busesProperties;
#endif
}

// ag: Note that this is just a fallback, we update this with live version
// data from the external if we have it.
String PluginProcessor::pdlua_version = "pdlua 0.12.0 (lua 5.4)";

PluginProcessor::PluginProcessor()
    : AudioProcessor(buildBusesProperties())
    , internalSynth(std::make_unique<InternalSynth>())
    , hostInfoUpdater(this)
{
#if PERFETTO
    MelatoninPerfetto::get().beginSession();
#endif

    // Make sure to use dots for decimal numbers, pd requires that
    std::setlocale(LC_NUMERIC, "C");

    {
        MessageManagerLock const mmLock; // Do we need this? Isn't this already on the messageManager?

        LookAndFeel::setDefaultLookAndFeel(&lnf.get());

        // Initialise directory structure and settings file, do this only once if we're inside the DAW
        static bool filesystemInitialised = false;
        if (!filesystemInitialised) {
            auto const errors = initialiseFilesystem();
            if (errors.isNotEmpty()) {
                logError("Failed to initialise " + ProjectInfo::appDataDir.getFullPathName() + ". Check that plugdata (or your DAW) has permission to access this folder, and that the disk isn't full.");
                logError(errors);
            }
            filesystemInitialised = true;
        }
        settingsFile = SettingsFile::getInstance()->initialise();
    }

    toolbarSource = std::make_unique<ToolbarSource>();

    auto* volumeParameter = new PlugDataParameter(this, "volume", 0.8f, true, 0, 0.0f, 1.0f);
    addParameter(volumeParameter);
    volume = volumeParameter->getValuePointer();

    // XML tree for storing additional data in DAW session
    extraData = std::make_unique<XmlElement>("ExtraData");

    // General purpose automation parameters you can get by using "receive param1" etc.
    for (int n = 0; n < numParameters; n++) {
        auto* parameter = new PlugDataParameter(this, "param" + String(n + 1), 0.0f, false, n + 1, 0.0f, 1.0f);
        addParameter(parameter);
    }

    // Make sure that the parameter valuetree has a name, to prevent assertion failures
    // parameters.replaceState(ValueTree("plugdata"));

    logMessage("plugdata v" + String(ProjectInfo::versionString));
    auto const gitHash = String(PLUGDATA_GIT_HASH);
    if (gitHash.isNotEmpty()) {
#if !JUCE_IOS
        logMessage("Nightly build: " + gitHash);
#endif
    }
    logMessage("Based on " + String(pd_version).upToFirstOccurrenceOf("(", false, false));
    logMessage("Libraries:");
    logMessage(else_version);
    logMessage(cyclone_version);
#if ENABLE_GEM
    logMessage(gem_version);
#endif
    logMessage(heavylib_version);

    // Set up midi buffers
    midiBufferInternalSynth.ensureSize(2048);

    atoms_playhead.reserve(3);
    atoms_playhead.resize(1);

    autosave = std::make_unique<Autosave>(this);

    auto themeName = settingsFile->getProperty<String>("theme");

    // Make sure theme exists
    if (!settingsFile->getTheme(themeName)) {

        settingsFile->setProperty("theme", PlugDataLook::selectedThemes[0]);
        themeName = PlugDataLook::selectedThemes[0];
    }

    setTheme(themeName, true);
    settingsFile->saveSettings();

    oversampling = std::clamp(settingsFile->getProperty<int>("oversampling"), 0, 3);

    setEnableLimiter(settingsFile->getProperty<int>("protected"));
    setLimiterThreshold(settingsFile->getProperty<int>("limiter_threshold"));

    if (ProjectInfo::isStandalone) {
        midiDeviceManager.setInternalSynthPort(settingsFile->getProperty<int>("internal_synth"));
    } else {
        midiDeviceManager.setInternalSynthPort(0);
    }

    recorder = std::make_unique<Recorder>();

    auto currentThemeTree = settingsFile->getCurrentTheme();

    // ag: This needs to be done *after* the library data has been unpacked on
    // first launch.
    initialisePd(pdlua_version);
    detectiveMode = std::make_unique<DetectiveMode>(this);
    logMessage(pdlua_version);

    updateSearchPaths();

    objectLibrary = std::make_unique<pd::Library>(this);

    setLatencySamples(pd::Instance::getBlockSize());
    settingsFile->startChangeListener();

    midiDeviceManager.loadMidiSettings();

    sendMessagesFromQueue();
    startDSP();

    // Some hosts never prepare us, for example when they have no audio device
    if (!ProjectInfo::isStandalone)
        backupRunLoop.startTimer(backupRunLoopInterval);
}

PluginProcessor::~PluginProcessor()
{
    openedEditors.clear();
    // Deleting the pd instance in ~PdInstance() will also free all the Pd patches
    patches.clear();

#if PERFETTO
    MelatoninPerfetto::get().endSession();
#endif
}

void PluginProcessor::flushMessageQueue()
{
    setThis();
    messageDispatcher->dequeueMessages();
}

#if JUCE_IOS
void PluginProcessor::syncDirectoryFiles(File const& sourceDir, File const& targetDir, Time lastInitTime, bool deleteIfNotExists)
{
    if (!sourceDir.exists() || !targetDir.exists()) {
        return;
    }

    // Cache frequently used values
    bool const hasValidLastInitTime = lastInitTime.toMilliseconds() > 0;
    String const deleteFlag = deleteIfNotExists ? "true" : "false";

    // Get all source files once and build a lookup map for efficiency
    auto sourceFiles = sourceDir.findChildFiles(File::TypesOfFileToFind::findFiles, true);
    std::unordered_set<String> sourceFileSet;
    sourceFileSet.reserve(sourceFiles.size());

    // Phase 1: Copy files from source to target (update newer files)
    for (auto const& sourceFile : sourceFiles) {
        auto const relativePath = sourceFile.getRelativePathFrom(sourceDir);
        sourceFileSet.insert(relativePath.toStdString());

        auto const targetFile = targetDir.getChildFile(relativePath);

        // Create directory structure if needed
        auto const parentDir = targetFile.getParentDirectory();
        if (!parentDir.exists()) {
            parentDir.createDirectory();
        }

        // Copy if target doesn't exist or source is newer
        if (!targetFile.exists()) {
            sourceFile.copyFileTo(targetFile);
        } else {
            auto const sourceModTime = sourceFile.getLastModificationTime();
            auto const targetModTime = targetFile.getLastModificationTime();
            if (sourceModTime > targetModTime) {
                sourceFile.copyFileTo(targetFile);
            }
        }
    }

    // Phase 2: Delete files in target that don't exist in source (only if deleteIfNotExists is true)
    if (deleteIfNotExists) {
        auto targetFiles = targetDir.findChildFiles(File::TypesOfFileToFind::findFiles, true);

        // Pre-cache directory modification times to prevent updates during deletion
        HashMap<String, Time> directoryModTimes;
        std::unordered_set<String> uniqueDirPaths;

        for (auto const& targetFile : targetFiles) {
            auto const parentPath = targetFile.getParentDirectory().getFullPathName();
            if (uniqueDirPaths.find(parentPath.toStdString()) == uniqueDirPaths.end()) {
                uniqueDirPaths.insert(parentPath.toStdString());
                directoryModTimes.set(parentPath, targetFile.getParentDirectory().getLastModificationTime());
            }
        }

        SmallArray<File> directoriesToCleanup;
        std::unordered_set<String> cleanupDirPaths; // Prevent duplicates

        for (auto const& targetFile : targetFiles) {
            auto const relativePath = targetFile.getRelativePathFrom(targetDir);

            // Check if file exists in source using our pre-built set
            if (sourceFileSet.find(relativePath.toStdString()) == sourceFileSet.end()) {
                // File doesn't exist in source - candidate for deletion
                bool shouldDelete = true;

                if (hasValidLastInitTime) {
                    auto const parentPath = targetFile.getParentDirectory().getFullPathName();
                    auto const dirModTime = directoryModTimes[parentPath];
                    auto const fileModTime = targetFile.getLastModificationTime();

                    // Don't delete if either the directory OR the file was modified after last init
                    // This handles both renamed files (dir mod time) and copied files (file mod time)
                    if (dirModTime > lastInitTime || fileModTime > lastInitTime) {
                        shouldDelete = false;
                    }
                }

                if (shouldDelete) {
                    auto const parentDir = targetFile.getParentDirectory();
                    auto const parentPath = parentDir.getFullPathName();

                    targetFile.deleteFile();

                    // Add parent directory to cleanup list (avoid duplicates)
                    if (cleanupDirPaths.find(parentPath.toStdString()) == cleanupDirPaths.end()) {
                        cleanupDirPaths.insert(parentPath.toStdString());
                        directoriesToCleanup.add(parentDir);
                    }
                }
            }
        }

        // Clean up empty directories (process from deepest to shallowest)
        for (auto const& parentDir : directoriesToCleanup) {
            auto currentDir = parentDir;
            while (currentDir != targetDir) {
                // Check if directory is empty (ignoring hidden files)
                auto const filesInDir = currentDir.findChildFiles(File::TypesOfFileToFind::findFiles, false);
                bool isEmpty = true;
                for (auto const& file : filesInDir) {
                    if (!file.isHidden()) {
                        isEmpty = false;
                        break;
                    }
                }

                if (isEmpty) {
                    auto const parentRelativePath = currentDir.getRelativePathFrom(targetDir);
                    if (!sourceDir.getChildFile(parentRelativePath).exists()) {
                        auto const nextParent = currentDir.getParentDirectory();
                        currentDir.deleteRecursively();
                        currentDir = nextParent;
                    } else {
                        break; // Directory exists in source, keep it
                    }
                } else {
                    break; // Directory is not empty, stop
                }
            }
        }
    }
}
#endif

void PluginProcessor::createLink(File const& linkPath, File const& targetPath, String& errors)
{
    // A real folder in place of the link (e.g. from a sync tool that resolved it) may hold user files, so keep it
    if (linkPath.exists() && !linkPath.isSymbolicLink()) {
        auto const oldPath = linkPath.getSiblingFile(linkPath.getFileName() + " (old)").getNonexistentSibling();
        if (!linkPath.moveFileTo(oldPath)) {
            errors << "Failed to move " << linkPath.getFullPathName() << " to " << oldPath.getFullPathName() << "\n";
            return;
        }
    }
#if !JUCE_WINDOWS
    if (linkPath.isSymbolicLink() && linkPath.getNativeLinkedTarget() == targetPath.getFullPathName())
        return;
    auto const tempLink = linkPath.getSiblingFile("." + linkPath.getFileName() + ".tmp");
#endif
    int constexpr maxRetries = 3;
    for (int retry = 0; retry < maxRetries; retry++) {
#if JUCE_WINDOWS
        // Clean up existing link
        if (linkPath.isSymbolicLink()) {
            linkPath.deleteRecursively();
        }

        if (OSUtils::createJunction(linkPath.getFullPathName().replaceCharacters("/", "\\").toStdString(), targetPath.getFullPathName().toStdString()))
            return;
#else
        // Replace the link in one step, so running instances never see it missing
        tempLink.deleteFile();
        if (targetPath.createSymbolicLink(tempLink, false) && std::rename(tempLink.getFullPathName().toRawUTF8(), linkPath.getFullPathName().toRawUTF8()) == 0)
            return;
#endif

        if (retry < maxRetries - 1) {
            Thread::sleep(100);
        }
    }
    errors << "Failed to link " << linkPath.getFullPathName() << " to " << targetPath.getFullPathName() << "\n";
}

String PluginProcessor::initialiseFilesystem()
{
    String errors;
    auto const& homeDir = ProjectInfo::appDataDir;
    auto const& versionDataDir = ProjectInfo::versionDataDir;
    auto const dekenDir = homeDir.getChildFile("Externals");
    auto const patchesDir = homeDir.getChildFile("Patches");

    FileSystemWatcher::addGlobalIgnorePath(homeDir.getChildFile("Toolchain"));

#if !JUCE_WINDOWS
    if (!homeDir.exists())
        homeDir.createDirectory();
#endif

    auto const initMutex = homeDir.getChildFile(".initialising");

    // If this is true, another instance of plugdata is already initialising
    // We wait a maximum of 10 seconds before we continue initialising, to prevent problems
    // A mutex older than that was left behind by a crashed instance
    int wait = 0;
    while (initMutex.exists() && initMutex.getLastModificationTime() > Time::getCurrentTime() - RelativeTime::seconds(10) && wait < 20) {
        Time::waitForMillisecondCounter(Time::getMillisecondCounter() + 500);
        wait++;
    }

    initMutex.create();
    initMutex.setLastModificationTime(Time::getCurrentTime()); // A leftover mutex still has its old time

    bool extractionCompleted = true;

    // Check if the abstractions directory exists, if not, unzip it from binaryData
    if (!versionDataDir.exists()) {
        extractionCompleted = false;
        auto filesystem = BinaryData::getResource(BinaryData::Filesystem);

        versionDataDir.getParentDirectory().createDirectory();
        int constexpr maxRetries = 3;
        int retryCount = 0;
        auto const tempVersionDataDir = versionDataDir.getSiblingFile("plugdata_version");

        while (!extractionCompleted && retryCount < maxRetries) {
            tempVersionDataDir.deleteRecursively();

            if (auto const result = tempVersionDataDir.getParentDirectory().createDirectory(); result.failed()) {
                errors << "Failed to create " << tempVersionDataDir.getParentDirectory().getFullPathName() << ": " << result.getErrorMessage() << "\n";
                retryCount++;
                continue;
            }

            if (!Decompress::extractTarXz((uint8_t*)filesystem.data(), filesystem.size(), tempVersionDataDir.getParentDirectory())) {
                errors << "Failed to extract filesystem archive to " << tempVersionDataDir.getParentDirectory().getFullPathName() << "\n";
                retryCount++;
                continue;
            }

            extractionCompleted = OSUtils::moveFileTo(tempVersionDataDir, versionDataDir);
            if (!extractionCompleted) {
                errors << "Failed to move " << tempVersionDataDir.getFullPathName() << " to " << versionDataDir.getFullPathName() << "\n";
                retryCount++;
                Thread::sleep(100);
            }
        }
        if (!extractionCompleted)
            tempVersionDataDir.deleteRecursively(); // Don't leave a partial extraction behind on a full disk
        else
            errors.clear(); // Failed attempts before a successful retry don't count
    }
    if (!dekenDir.exists()) {
        dekenDir.createDirectory();
    }
#if !JUCE_IOS
    if (!patchesDir.exists()) {
        patchesDir.createDirectory();
    }
#endif

    auto const testTonePatch = homeDir.getChildFile("testtone.pd");
    auto const cpuTestPatch = homeDir.getChildFile("load-meter.pd");

    if (testTonePatch.exists())
        testTonePatch.deleteFile();
    if (cpuTestPatch.exists())
        cpuTestPatch.deleteFile();

    File(versionDataDir.getChildFile("./Documentation/7.stuff/tools/testtone.pd")).copyFileTo(testTonePatch);
    File(versionDataDir.getChildFile("./Documentation/7.stuff/tools/load-meter.pd")).copyFileTo(cpuTestPatch);

    // Point the links at this version, in case another version of plugdata was used
#if JUCE_WINDOWS
    // Get paths that need symlinks
    auto abstractionsPath = versionDataDir.getChildFile("Abstractions").getFullPathName().replaceCharacters("/", "\\");
    auto documentationPath = versionDataDir.getChildFile("Documentation").getFullPathName().replaceCharacters("/", "\\");
    auto extraPath = versionDataDir.getChildFile("Extra").getFullPathName().replaceCharacters("/", "\\");

    createLink(homeDir.getChildFile("Abstractions"), versionDataDir.getChildFile("Abstractions"), errors);
    createLink(homeDir.getChildFile("Documentation"), versionDataDir.getChildFile("Documentation"), errors);
    createLink(homeDir.getChildFile("Extra"), versionDataDir.getChildFile("Extra"), errors);

    auto shortcut = File::getSpecialLocation(File::SpecialLocationType::userDocumentsDirectory).getChildFile("plugdata.LNK");
    ProjectInfo::appDataDir.createShortcut("plugdata", shortcut);
#elif JUCE_IOS
    createLink(homeDir.getChildFile("Abstractions"), versionDataDir.getChildFile("Abstractions"), errors);
    createLink(homeDir.getChildFile("Documentation"), versionDataDir.getChildFile("Documentation"), errors);
    createLink(homeDir.getChildFile("Extra"), versionDataDir.getChildFile("Extra"), errors);

    auto docsPatchesDir = File::getSpecialLocation(File::SpecialLocationType::userDocumentsDirectory).getChildFile("Patches");
    if (patchesDir.isSymbolicLink()) {
        patchesDir.deleteRecursively();
    }
    if (docsPatchesDir.isSymbolicLink()) {
        docsPatchesDir.deleteRecursively();
    }
    patchesDir.createDirectory();
    docsPatchesDir.createDirectory();

    // On iOS, only the standalone can actually access the "patches" folder through the file manager. So we have to do this copying step to make sure it gets synced with our shared "Patches" folder
    // Thanks to Reinissance for figuring out the copying logic!
    if (ProjectInfo::isStandalone) {
        // Read last standalone initialization time
        auto timestampFile = homeDir.getChildFile(".standalone_last_init");
        Time lastInitTime;
        if (timestampFile.existsAsFile()) {
            auto timestampString = timestampFile.loadFileAsString().trim();
            if (timestampString.isNotEmpty()) {
                lastInitTime = Time(timestampString.getLargeIntValue());
            }
        } else {
            // If the file doesn't exist, we assume this is the first run
            lastInitTime = Time::getCurrentTime();
            // Create the file to store the current time
            timestampFile.create();
        }

        // Sync files both ways: documents -> shared and shared -> documents
        // Pass the last init time to prevent deletion of files created by AUv3 apps after standalone was last initialized
        syncDirectoryFiles(patchesDir, docsPatchesDir, lastInitTime, true); // Copy newer files from shared to documents and delete files that don't exist there in shared
        syncDirectoryFiles(docsPatchesDir, patchesDir, lastInitTime);       // Copy newer files from documents to shared

        // Store current time as the last initialization time for next run...
        auto currentTime = Time::getCurrentTime();
        timestampFile.replaceWithText(String(currentTime.toMilliseconds()));
    }
#else
    createLink(homeDir.getChildFile("Abstractions"), versionDataDir.getChildFile("Abstractions"), errors);
    createLink(homeDir.getChildFile("Documentation"), versionDataDir.getChildFile("Documentation"), errors);
    createLink(homeDir.getChildFile("Extra"), versionDataDir.getChildFile("Extra"), errors);
#endif

    initMutex.deleteFile();
    return errors.trim();
}

void PluginProcessor::updateSearchPaths()
{
    // Reload pd search paths from settings
    auto const& pathTree = settingsFile->getProperty<VarArray>("paths");

    setThis();

    lockAudioThread();

    libpd_clear_search_path();

    auto paths = SmallArray<File, 12>(pd::Library::defaultPaths.begin(), pd::Library::defaultPaths.end());

    for (auto child : pathTree) {
        auto path = child.toString().replace("\\", "/");
        paths.add_unique(path);
    }

    for (auto const& path : paths) {
        libpd_add_to_search_path(path.getFullPathName().toRawUTF8());
    }

    for (auto const& path : DekenInterface::getExternalPaths()) {
        libpd_add_to_search_path(path.replace("\\", "/").toRawUTF8());
    }

    auto librariesTree = settingsFile->getProperty<VarArray>("libraries");

    // Load startup libraries that the user defined in settings
    for (auto library : librariesTree) {
        auto const libName = library.toString();
        if (libName.isEmpty())
            continue;
        // Load the library: this must be done after updating paths
        // If the library is already loaded, it will return true
        // This will load the libraries directly instead of on restart, not sure if Pd does that but it's actually nice
        if (!loadLibrary(libName)) {
            logError("Failed to load library: " + libName);
        }
    }

    // Also restores the Gem abstraction path after a patch declared Gem
    if (SettingsFile::getInstance()->getProperty<bool>("enable_gem") || gem_is_global)
        loadLibrary("Gem");

    unlockAudioThread();
}

String const PluginProcessor::getName() const
{
    return ProjectInfo::projectName;
}

bool PluginProcessor::acceptsMidi() const
{
    return true;
}

bool PluginProcessor::producesMidi() const
{
#if JUCE_IOS
    return ProjectInfo::isStandalone;
#endif

    return true;
}

bool PluginProcessor::isMidiEffect() const
{
    return ProjectInfo::isMidiEffect();
}

double PluginProcessor::getTailLengthSeconds() const
{
    return getValue<float>(tailLength);
}

int PluginProcessor::getNumPrograms()
{
    return Presets::presets.size();
}

int PluginProcessor::getCurrentProgram()
{
    return lastSetProgram;
}

void PluginProcessor::setCurrentProgram(int const index)
{
    if (isPositiveAndBelow(index, Presets::presets.size())) {
        MemoryOutputStream data;
        Base64::convertFromBase64(data, Presets::presets[index].second);
        if (data.getDataSize() > 0) {
            setStateInformation(data.getData(), static_cast<int>(data.getDataSize()));
            lastSetProgram = index;
        }
    }
}

String const PluginProcessor::getProgramName(int const index)
{
    if (isPositiveAndBelow(index, Presets::presets.size())) {
        return Presets::presets[index].first;
    }

    return "Init preset";
}

void PluginProcessor::changeProgramName(int index, String const& newName)
{
}

void PluginProcessor::setOversampling(int const amount)
{
    settingsFile->setProperty("oversampling", var(amount));

    if (oversampling == amount)
        return;

    oversampling = amount;
    auto const blockSize = AudioProcessor::getBlockSize();
    auto const sampleRate = AudioProcessor::getSampleRate();

    suspendProcessing(true);
    prepareToPlay(sampleRate, blockSize);
    suspendProcessing(false);
}

void PluginProcessor::setLimiterThreshold(int const amount)
{
    auto const threshold = StackArray<float, 4> { -12.f, -6.f, 0.f, 3.f }[amount];
    limiter.setThreshold(threshold);

    settingsFile->setProperty("limiter_threshold", var(amount));
}

void PluginProcessor::setEnableLimiter(bool const enabled)
{
    enableLimiter = enabled;
}

bool PluginProcessor::getEnableLimiter()
{
    return enableLimiter;
}

void PluginProcessor::numChannelsChanged()
{
    auto const blockSize = AudioProcessor::getBlockSize();
    auto const sampleRate = AudioProcessor::getSampleRate();

    suspendProcessing(true);
    prepareToPlay(sampleRate, blockSize);
    suspendProcessing(false);
}

void PluginProcessor::prepareToPlay(double const sampleRate, int const samplesPerBlock)
{
    if (approximatelyEqual(sampleRate, 0.0))
        return;

    float const oversampleFactor = 1 << oversampling;
    auto maxChannels = std::max(getTotalNumInputChannels(), getTotalNumOutputChannels());

    prepareDSP(getTotalNumInputChannels(), getTotalNumOutputChannels(), sampleRate * oversampleFactor);

    oversampler = std::make_unique<dsp::Oversampling<float>>(std::max(1, maxChannels), oversampling, dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, false);

    oversampler->initProcessing(samplesPerBlock);

    auto const internalSynthPort = midiDeviceManager.getInternalSynthPort();
    if (internalSynthPort >= 0 && ProjectInfo::isStandalone) {
        internalSynth->prepare(sampleRate, samplesPerBlock);
    }

    recorder->prepare(sampleRate, getTotalNumOutputChannels());

    audioAdvancement = 0;
    auto const pdBlockSize = static_cast<size_t>(Instance::getBlockSize());
    audioBufferIn.setSize(maxChannels, pdBlockSize);
    audioBufferOut.setSize(maxChannels, pdBlockSize);

    audioVectorIn.resize(maxChannels * pdBlockSize, 0.0f);
    audioVectorOut.resize(maxChannels * pdBlockSize, 0.0f);

    // If the block size is a multiple of 64 and we are not a plugin, we can optimise the process loop
    // Audio plugins can choose to send in a smaller block size when automation is happening, and iOS doesn't always deliver the size it announced
#if JUCE_IOS
    variableBlockSize = true;
#else
    variableBlockSize = !ProjectInfo::isStandalone || samplesPerBlock < pdBlockSize || samplesPerBlock % pdBlockSize != 0;
#endif

    if (variableBlockSize) {
        inputFifo = std::make_unique<AudioMidiFifo>(maxChannels, std::max<int>(pdBlockSize, samplesPerBlock * oversampleFactor) * 3);
        outputFifo = std::make_unique<AudioMidiFifo>(maxChannels, std::max<int>(pdBlockSize, samplesPerBlock * oversampleFactor) * 3);
        outputFifo->writeSilence(Instance::getBlockSize());
    }

    midiByteIndex = 0;
    midiByteBuffer[0] = 0;
    midiByteBuffer[1] = 0;
    midiByteBuffer[2] = 0;

    midiBufferInternalSynth.ensureSize(2048);

    midiDeviceManager.prepareToPlay(sampleRate * oversampleFactor);

    cpuLoadMeasurer.reset(sampleRate, samplesPerBlock);

    limiter.prepare({ sampleRate, static_cast<uint32>(samplesPerBlock), std::max(1u, static_cast<uint32>(maxChannels)) });

    smoothedGain.reset(AudioProcessor::getSampleRate(), 0.02);

    if (!ProjectInfo::isStandalone) {
        backupRunLoopInterval = static_cast<int>(samplesPerBlock / sampleRate * 2000.0);
        backupRunLoopInterval = jmax(24, backupRunLoopInterval);
        backupRunLoop.startTimer(backupRunLoopInterval * 32);
    }
}

bool PluginProcessor::isBusesLayoutSupported(BusesLayout const& layouts) const
{
#if JUCE_IOS
    return (layouts.getMainOutputChannels() <= 2) && (layouts.getMainInputChannels() <= 2);
#endif

#if JucePlugin_IsMidiEffect
    ignoreUnused(layouts);
    return true;
#endif

    int ninch = 0;
    int noutch = 0;
    for (int bus = 0; bus < layouts.outputBuses.size(); bus++) {
        int const nchb = layouts.getNumChannels(false, bus);

        if (layouts.outputBuses[bus].isDisabled())
            continue;

        if (nchb == 0)
            return false;

        noutch += nchb;
    }

    for (int bus = 0; bus < layouts.inputBuses.size(); bus++) {
        int const nchb = layouts.getNumChannels(true, bus);

        if (layouts.inputBuses[bus].isDisabled())
            continue;

        if (nchb == 0)
            return false;

        ninch += nchb;
    }

    return ninch <= 32 && noutch <= 32;
}

void PluginProcessor::setDebugEditor(PluginEditor* editor, bool available)
{
    if (available ? debugEditors.add_unique(editor) : debugEditors.remove_one(editor)) {
        numDebugEditors += available ? 1 : -1;
        updateDebugSettings();
    }
}

void PluginProcessor::updateDebugSettings()
{
    // Pd's switches are shared by all instances. Only normal editors need debug messages.
    auto const global = numDebugEditors > 0 && settingsFile->getProperty<bool>("debug_enabled");
    auto const enabled = global && debugEditors.not_empty();
    auto const activity = settingsFile->getProperty<bool>("connection_activity");
    auto const objects = settingsFile->getProperty<bool>("object_activity");
    auto const animation = settingsFile->getProperty<bool>("message_animation");
    auto const tooltips = settingsFile->getProperty<bool>("debug_connections");
    showConnectionActivity = enabled && activity;
    showObjectActivity = enabled && objects;
    detectiveMode->setEnabled(enabled && animation);
    messageDispatcher->setDebugMessagesEnabled(enabled);
    // Animation needs data messages even when signal inspection is off.
    set_plugdata_activity_enabled(global && (activity || objects || animation));
    set_plugdata_debugging_enabled(global && tooltips);

    if (debugConnections == (enabled && tooltips))
        return;

    debugConnections = enabled && tooltips;
    if (!debugConnections) {
        auto const editors = getEditors();
        ScopedLock const lock(audioLock);
        for (auto* editor : editors)
            if (editor->connectionMessageDisplay)
                editor->connectionMessageDisplay->setConnection(nullptr);
    }

    // Pd retains or releases the signal buffers used by tooltips when it builds the graph.
    lockAudioThread();
    canvas_update_dsp();
    unlockAudioThread();
}

void PluginProcessor::settingsChanged(String const& name, var const& value)
{
    if (settingsFile) {
        if (name == "theme") {
            setTheme(value.toString());
            return;
        }
        if (name == "themes") {
            // The selection's Value notification may still be pending when a theme is edited.
            setTheme(settingsFile->getProperty<String>("theme"), true);
            return;
        }
        if (name == "default_font") {
            PlugDataLook::setDefaultFont(value.toString());
            CachedStringWidth<14>::clearCache();
            CachedStringWidth<15>::clearCache();
            for (auto* editor : getEditors())
                editor->updateDefaultFont();
            updateAllEditorsLNF();
            return;
        }
    }

    if (!ProjectInfo::isStandalone && !instance) return;
    if (name == "debug_enabled" || name == "debug_connections" || name == "connection_activity" || name == "object_activity" || name == "message_animation")
        updateDebugSettings();
    if (name == "paths" || name == "libraries" || name == "enable_gem") {
        updateSearchPaths();
    }
}

void PluginProcessor::settingsFileReloaded()
{
    setTheme(settingsFile->getProperty<String>("theme"), true);

    updateSearchPaths();
    if (objectLibrary)
        objectLibrary->updateLibrary();
}

void PluginProcessor::processBlockBypassed(AudioBuffer<float>& buffer, MidiBuffer& midiBuffer)
{
    bypassBuffer.makeCopyOf(buffer);

    // It's better to keep sending blocks into Pd, so messaging can still work and there are no gaps in the users' audio stream
    processBlock(bypassBuffer, midiBuffer);
}

void PluginProcessor::processBlock(AudioBuffer<float>& buffer, MidiBuffer& midiBuffer)
{
    isProcessingAudio = true;

    ScopedNoDenormals noDenormals;
    AudioProcessLoadMeasurer::ScopedTimer cpuTimer(cpuLoadMeasurer, buffer.getNumSamples());

    auto const totalNumInputChannels = getTotalNumInputChannels();
    auto const totalNumOutputChannels = getTotalNumOutputChannels();
    auto midiInputHistory = midiBuffer;

    setThis();

    if (!ProjectInfo::isStandalone) {
        backupLoopLock.enter();
        backupRunLoop.stopTimer();
        backupLoopLock.exit();
    }

    sendPlayhead();

    for (int i = totalNumInputChannels; i < totalNumOutputChannels; ++i) {
        buffer.clear(i, 0, buffer.getNumSamples());
    }

    auto targetBlock = dsp::AudioBlock<float>(buffer);
    auto const blockOut = oversampling > 0 ? oversampler->processSamplesUp(targetBlock) : targetBlock;

    if (variableBlockSize) {
        processVariable(blockOut, midiBuffer);
    } else {
        midiBuffer.clear();
        processConstant(blockOut);
    }

    if (oversampling > 0) {
        oversampler->processSamplesDown(targetBlock);
    }

    auto const targetGain = volume->load();
    float mappedTargetGain = 0.0f;

    //    Slider value 0.8 is default unity
    //    The top part of the slider 0.8 - 1.0 is mapped to linear gain 1.0 - 2.0
    //    The lower part of the slider 0.0 - 0.8 is mapped to a power function that approximates a log curve between 0.0 - 1.0
    //
    //    +---------+-----------------+-------+--------------+
    //    | Dynamic |        a        |   b   | Approximation|
    //    |  range  |                 |       |  |
    //    +---------+-----------------+-------+--------------+
    //    |  50 dB  |  3.1623e-3      | 5.757 |      x^3     |
    //    |  60 dB  |     1e-3        | 6.908 |      x^4     |
    //    |  70 dB  |  3.1623e-4      | 8.059 |      x^5     |
    //    |  80 dB  |     1e-4        | 9.210 |      x^6     |
    //    |  90 dB  |  3.1623e-5      | 10.36 |      x^6     |
    //    | 100 dB  |     1e-5        | 11.51 |      x^7     |
    //    +---------+-----------------+-------+--------------+
    //    Table 1: Values for a and b in the equation a·exp(b·x)
    //
    //    https://www.dr-lex.be/info-stuff/volumecontrols.html

    if (targetGain <= 0.8f)
        mappedTargetGain = pow(jmap(targetGain, 0.0f, 0.8f, 0.0f, 1.0f), 2.5f);
    else
        mappedTargetGain = jmap(targetGain, 0.8f, 1.0f, 1.0f, 2.0f);

    // apply smoothing to the main volume control
    smoothedGain.setTargetValue(mappedTargetGain);
    smoothedGain.applyGain(buffer, buffer.getNumSamples());

    // Note-offs the DAW missed while the backup loop ran go before this block's MIDI, so its notes don't hang
    for (int channel = 1; channel <= 16; channel++) {
        auto& noteOffs = backupLoopNoteOffs[channel - 1];
        for (int note = 0; note < 128 && noteOffs.any(); note++) {
            if (noteOffs.test(note)) {
                midiBuffer.addEvent(MidiMessage::noteOff(channel, note), 0);
                noteOffs.reset(note);
            }
        }
    }
    midiDeviceManager.sendAndCollectMidiOutput(midiBuffer);
    auto const internalSynthPort = midiDeviceManager.getInternalSynthPort();

    // If the internalSynth is enabled and loaded, let it process the midi
    if (internalSynthPort >= 0 && internalSynth->isReady()) {
        midiBufferInternalSynth.clear();
        midiDeviceManager.dequeueMidiOutput(internalSynthPort, midiBufferInternalSynth, blockOut.getNumSamples());
        internalSynth->process(buffer, midiBufferInternalSynth);
    } else if (internalSynthPort < 0 && internalSynth->isReady()) {
        internalSynth->unprepare();
    } else if (internalSynthPort >= 0 && !internalSynth->isReady()) {
        internalSynth->prepare(getSampleRate(), AudioProcessor::getBlockSize());
    }
    midiBufferInternalSynth.clear();

    midiInputHistory.addEvents(midiDeviceManager.getInputHistory(), 0, buffer.getNumSamples(), 0);
    toolbarSource->process(midiInputHistory, midiDeviceManager.getOutputHistory(), true);
    midiDeviceManager.clearMidiOutputBuffers(blockOut.getNumSamples());

    toolbarSource->setCPUUsage(cpuLoadMeasurer.getLoadAsPercentage());
    toolbarSource->peakBuffer.write(buffer);

    // Record before limiter
    if (recorder->isRecording()) {
        recorder->write(buffer);
        toolbarSource->setRecorderTime(recorder->getElapsedSeconds());
    }

    if (enableLimiter && buffer.getNumChannels() > 0) {
        // Take out inf and NaN values
        auto* const* writePtr = buffer.getArrayOfWritePointers();
        for (int ch = 0; ch < buffer.getNumChannels(); ch++) {
            for (int n = 0; n < buffer.getNumSamples(); n++) {
                if (!std::isfinite(writePtr[ch][n])) {
                    writePtr[ch][n] = 0.0f;
                }
            }
        }

        auto block = dsp::AudioBlock<float>(buffer);
        limiter.process(block);
    }

    // If we miss 4 audio blocks, start the backup scheduler
    if (!ProjectInfo::isStandalone) {
        backupLoopLock.enter();
        backupLoopClock = Time::getMillisecondCounterHiRes();
        backupRunLoop.startTimer(backupRunLoopInterval * 4);
        backupLoopLock.exit();
    }

    isProcessingAudio = false;
#if ENABLE_TESTING
    buffer.clear();
#endif
}

// only used for standalone, and if blocksize if a multiple of 64
void PluginProcessor::processConstant(dsp::AudioBlock<float> buffer)
{
    int const pdBlockSize = Instance::getBlockSize();
    int const numBlocks = buffer.getNumSamples() / pdBlockSize;

    for (int block = 0; block < numBlocks; block++) {
        if (producesMidi()) {
            midiByteIndex = 0;
            midiByteBuffer[0] = 0;
            midiByteBuffer[1] = 0;
            midiByteBuffer[2] = 0;
        }

        midiDeviceManager.dequeueMidiInput(pdBlockSize, [this](int const port, MidiBuffer const& buffer) {
            sendMidiBuffer(port, buffer);
        });

        for (int ch = 0; ch < buffer.getNumChannels(); ch++) {
            // Copy the channel data into the vector
            FloatVectorOperations::copy(
                audioVectorIn.data() + ch * pdBlockSize,
                buffer.getChannelPointer(ch) + audioAdvancement,
                pdBlockSize);
        }
        setThis();

        sendParameters();
        sendMessagesFromQueue();

        // Process audio
        performDSP(audioVectorIn.data(), audioVectorOut.data());

        if (auto* listener = connectionListener.load(); listener && plugdata_debugging_enabled())
            listener->updateSignalData();

        for (int ch = 0; ch < buffer.getNumChannels(); ch++) {
            // Use FloatVectorOperations to copy the vector data into the audioBuffer
            FloatVectorOperations::copy(
                buffer.getChannelPointer(ch) + audioAdvancement,
                audioVectorOut.data() + ch * pdBlockSize,
                pdBlockSize);
        }

        audioAdvancement += pdBlockSize;
    }

    audioAdvancement = 0;
}

void PluginProcessor::processVariable(dsp::AudioBlock<float> buffer, MidiBuffer& midiBuffer)
{
    auto const pdBlockSize = Instance::getBlockSize();
    auto const numChannels = buffer.getNumChannels();

    inputFifo->writeAudioAndMidi(buffer, midiBuffer);

    audioAdvancement = 0; // Always has to be 0 if we use the AudioMidiFifo!

    while (outputFifo->getNumSamplesAvailable() < buffer.getNumSamples()) {
        if (producesMidi()) {
            midiByteIndex = 0;
            midiByteBuffer[0] = 0;
            midiByteBuffer[1] = 0;
            midiByteBuffer[2] = 0;
        }

        blockMidiBuffer.clear();
        inputFifo->readAudioAndMidi(audioBufferIn, blockMidiBuffer);

        if (!ProjectInfo::isStandalone) {
            sendMidiBuffer(0, blockMidiBuffer);
        }

        midiDeviceManager.dequeueMidiInput(pdBlockSize, [this](int const port, MidiBuffer const& buffer) {
            sendMidiBuffer(port, buffer);
        });

        for (int channel = 0; channel < audioBufferIn.getNumChannels(); channel++) {
            // Copy the channel data into the vector
            FloatVectorOperations::copy(
                audioVectorIn.data() + channel * pdBlockSize,
                audioBufferIn.getReadPointer(channel),
                pdBlockSize);
        }

        setThis();

        sendParameters();
        sendMessagesFromQueue();

        // Process audio
        performDSP(audioVectorIn.data(), audioVectorOut.data());

        if (auto* listener = connectionListener.load(); listener && plugdata_debugging_enabled())
            listener->updateSignalData();

        for (int channel = 0; channel < numChannels; channel++) {
            // Use FloatVectorOperations to copy the vector data into the audioBuffer
            FloatVectorOperations::copy(
                audioBufferOut.getWritePointer(channel),
                audioVectorOut.data() + channel * pdBlockSize,
                pdBlockSize);
        }

        blockMidiBuffer.clear();
        outputFifo->writeAudioAndMidi(audioBufferOut, blockMidiBuffer);
    }

    midiBuffer.clear();
    outputFifo->readAudioAndMidi(buffer, midiBuffer);
}

void PluginProcessor::sendPlayhead()
{
    AudioPlayHead const* playhead = getPlayHead();

    if (!playhead)
        return;

    auto infos = playhead->getPosition();

    lockAudioThread();
    setThis();
    if (infos.hasValue()) {
        atoms_playhead[0] = infos->getIsPlaying();
        sendMessage("__playhead", "playing", atoms_playhead);

        atoms_playhead[0] = infos->getIsRecording();
        sendMessage("__playhead", "recording", atoms_playhead);

        atoms_playhead[0] = infos->getIsLooping();

        auto loopPoints = infos->getLoopPoints();
        if (loopPoints.hasValue()) {
            atoms_playhead.emplace_back(static_cast<float>(loopPoints->ppqStart));
            atoms_playhead.emplace_back(static_cast<float>(loopPoints->ppqEnd));
        } else {
            atoms_playhead.emplace_back(0.0f);
            atoms_playhead.emplace_back(0.0f);
        }
        sendMessage("__playhead", "looping", atoms_playhead);

        if (infos->getEditOriginTime().hasValue()) {
            atoms_playhead.resize(1);
            atoms_playhead[0] = static_cast<float>(*infos->getEditOriginTime());
            sendMessage("__playhead", "edittime", atoms_playhead);
        }

        if (infos->getFrameRate().hasValue()) {
            atoms_playhead.resize(1);
            atoms_playhead[0] = static_cast<float>(infos->getFrameRate()->getEffectiveRate());
            sendMessage("__playhead", "framerate", atoms_playhead);
        }

        if (infos->getBpm().hasValue()) {
            atoms_playhead.resize(1);
            atoms_playhead[0] = static_cast<float>(*infos->getBpm());
            sendMessage("__playhead", "bpm", atoms_playhead);
        }

        if (infos->getPpqPositionOfLastBarStart().hasValue()) {
            atoms_playhead.resize(1);
            atoms_playhead[0] = static_cast<float>(*infos->getPpqPositionOfLastBarStart());
            sendMessage("__playhead", "lastbar", atoms_playhead);
        }

        if (infos->getTimeSignature().hasValue()) {
            atoms_playhead.resize(1);
            atoms_playhead[0] = static_cast<float>(infos->getTimeSignature()->numerator);
            atoms_playhead.emplace_back(static_cast<float>(infos->getTimeSignature()->denominator));
            sendMessage("__playhead", "timesig", atoms_playhead);
        }

        auto ppq = infos->getPpqPosition();
        auto samplesTime = infos->getTimeInSamples();
        auto secondsTime = infos->getTimeInSeconds();
        if (ppq.hasValue() || samplesTime.hasValue() || secondsTime.hasValue()) {
            atoms_playhead.resize(3);
            atoms_playhead[0] = ppq.hasValue() ? static_cast<float>(*ppq) : 0.0f;
            atoms_playhead[1] = samplesTime.hasValue() ? static_cast<float>(*samplesTime) : 0.0f;
            atoms_playhead[2] = secondsTime.hasValue() ? static_cast<float>(*secondsTime) : 0.0f;
            sendMessage("__playhead", "position", atoms_playhead);
        }
        atoms_playhead.resize(1);
    }
    unlockAudioThread();
}

SmallArray<PlugDataParameter*> PluginProcessor::getEnabledParameters()
{
    return enabledParameters;
}

void PluginProcessor::updateEnabledParameters()
{
    ScopedLock lock(audioLock);
    enabledParameters.clear();

    for (auto* param : getParameters()) {
        if (auto* p = dynamic_cast<PlugDataParameter*>(param)) {
            if (p->isEnabled()) {
                enabledParameters.add(p);
            }
        }
    }
}

void PluginProcessor::sendParameters()
{
    ScopedLock lock(audioLock);
    for (auto* param : enabledParameters) {
        if (EXPECT_UNLIKELY(param->consumeChanged())) {
            auto title = param->getTitle();
            sendFloat(title.data(), param->getUnscaledValue());
        }
    }
}

MidiDeviceManager& PluginProcessor::getMidiDeviceManager()
{
    return midiDeviceManager;
}

void PluginProcessor::sendMidiBuffer(int const device, MidiBuffer const& buffer)
{
    if (acceptsMidi()) {
        for (auto event : buffer) {
            auto message = event.getMessage();
            auto const channel = message.getChannel() + (device << 4);

            if (message.getRawDataSize() == 1 && message.getRawData()[0] >= 0xf8) {
                sendSysRealTime(device, message.getRawData()[0]);
                continue;
            }

            if (message.isNoteOn()) {
                sendNoteOn(channel, message.getNoteNumber(), message.getVelocity());
            } else if (message.isNoteOff()) {
                sendNoteOn(channel, message.getNoteNumber(), 0);
            } else if (message.isController()) {
                sendControlChange(channel, message.getControllerNumber(), message.getControllerValue());
            } else if (message.isPitchWheel()) {
                sendPitchBend(channel, message.getPitchWheelValue() - 8192);
            } else if (message.isChannelPressure()) {
                sendAfterTouch(channel, message.getChannelPressureValue());
            } else if (message.isAftertouch()) {
                sendPolyAfterTouch(channel, message.getNoteNumber(), message.getAfterTouchValue());
            } else if (message.isProgramChange()) {
                sendProgramChange(channel, message.getProgramChangeNumber());
            } else if (message.isSysEx()) {
                for (int i = 0; i < message.getRawDataSize(); ++i) {
                    sendSysEx(device, message.getRawData()[i]);
                }
            }

            for (int i = 0; i < message.getRawDataSize(); i++) {
                sendMidiByte(device, message.getRawData()[i]);
            }
        }
    }
}

bool PluginProcessor::hasEditor() const
{
    return true; // (change this to false if you choose to not supply an editor)
}

AudioProcessorEditor* PluginProcessor::createEditor()
{
    auto* editor = new PluginEditor(*this);
    setThis();

    // If standalone, add to ownedArray of opened editor
    // In plugin, the deletion of PluginEditor is handled automatically
    if (ProjectInfo::isStandalone) {
        openedEditors.add(editor);
    }

    editor->resized();
    return editor;
}

void PluginProcessor::getStateInformation(MemoryBlock& destData)
{
    setThis();

    struct PatchState {
        t_binbuf* content;
        String location;
        int splitIndex;
        bool pluginMode;
        int pluginModeScale;
        bool presentationMode;
    };
    SmallArray<PatchState, 16> patchesToSave;

    // Don't keep Patch::Ptr copies past the lock: the last reference could then be released on this thread
    lockAudioThread();
    for (auto const& patch : patches) {
        // Only top-level patches, don't save subpatches/abstractions
        if (auto* cnv = patch->getRawPointer(); cnv && !cnv->gl_owner)
            patchesToSave.add({ pd::Interface::getCanvasBinbuf(cnv), patch->getCurrentFile().getFullPathName(), patch->splitViewIndex, patch->openInPluginMode, patch->pluginModeScale, patch->presentationMode });
    }
    unlockAudioThread();

    // Store pure-data and parameter state
    MemoryOutputStream ostream(destData, false);

    ostream.writeInt(patchesToSave.size());

    auto const patchesDir = ProjectInfo::appDataDir.getChildFile("Patches");

    auto const patchesTree = new XmlElement("Patches");

    // Save path and content for patch
    for (auto const& patch : patchesToSave) {
        auto content = pd::Interface::getBinbufText(patch.content);
        auto patchFile = patch.location;

        if (patchFile.startsWith(patchesDir.getFullPathName())) {
            patchFile = patchFile.replace(patchesDir.getFullPathName(), "${PATCHES_DIR}");
        }
        // Write legacy format
        ostream.writeString(content);
        ostream.writeString(patchFile);

        auto* patchTree = new XmlElement("Patch");
        // Write new format
        patchTree->setAttribute("Content", content);
        patchTree->setAttribute("Location", patchFile);
        patchTree->setAttribute("SplitIndex", patch.splitIndex);
        patchTree->setAttribute("PluginMode", patch.pluginMode);
        patchTree->setAttribute("PluginModeScale", patch.pluginModeScale);
        patchTree->setAttribute("PresentationMode", patch.presentationMode);

        patchesTree->addChildElement(patchTree);
    }

    ostream.writeInt(getLatencySamples() - Instance::getBlockSize());
    ostream.writeInt(oversampling);
    ostream.writeFloat(getValue<float>(tailLength));

    auto xml = XmlElement("plugdata_save");
    xml.setAttribute("Version", PLUGDATA_VERSION);

    // In the future, we're gonna load everything from xml, to make it easier to add new properties
    // By putting this here, we can prepare for making this change without breaking existing DAW saves
    xml.setAttribute("Oversampling", oversampling);
    xml.setAttribute("Latency", getLatencySamples() - Instance::getBlockSize());
    xml.setAttribute("TailLength", getValue<float>(tailLength));
    xml.setAttribute("Legacy", false);

    // Don't query the editor here: the host can call this from any thread, and
    // PluginEditor::resized() already keeps these up to date for us
    xml.setAttribute("Width", lastUIWidth.load());
    xml.setAttribute("Height", lastUIHeight.load());

    xml.addChildElement(patchesTree);

    PlugDataParameter::saveStateInformation(xml, getParameters());

    // store additional extra-data in DAW session if they exist.
    bool extraDataStored = false;
    if (extraData) {
        if (extraData->getNumChildElements() > 0) {
            xml.addChildElement(extraData.get());
            extraDataStored = true;
        }
    }

    MemoryBlock xmlBlock;
    copyXmlToBinary(xml, xmlBlock);

    ostream.writeInt(static_cast<int>(xmlBlock.getSize()));
    ostream.write(xmlBlock.getData(), xmlBlock.getSize());

    // then detach extraData XmlElement from temporary tree xml for later re-use
    if (extraDataStored) {
        xml.removeChildElement(extraData.get(), false);
    }
}

String PluginProcessor::findLostPatch(String const& patchPath) const
{
    auto patchesDir = ProjectInfo::appDataDir.getChildFile("Patches");

    auto trashLocation = File(patchPath.replace("${PATCHES_DIR}", patchesDir.getChildFile(".trash").getFullPathName()));
    if (trashLocation.existsAsFile()) {
        return trashLocation.getFullPathName();
    }

    SmallArray<std::pair<File, var>> libraryMetaFiles;
    SmallArray<std::pair<String, File>> candidates;

    for (auto dir : OSUtils::iterateDirectory(patchesDir, false, false)) {
        auto meta = dir.getChildFile("meta.json");
        if (meta.existsAsFile())
            libraryMetaFiles.add({ dir, JSON::fromString(meta.loadFileAsString()) });
    }

    auto path = File(patchPath);
    auto dirName = path.getParentDirectory().getFileName();
    auto hashedDirName = dirName.toLowerCase().replace(" ", "-").upToLastOccurrenceOf("-", false, false);
    auto patchName = path.getFileName();

    for (auto [dir, meta] : libraryMetaFiles) {
        if (meta["Title"].toString().toLowerCase().replace(" ", "-") == hashedDirName)
            candidates.add({ meta["Version"].toString(), dir.getChildFile(meta["Patch"].toString()) });

        if (meta["Title"].toString() == dirName)
            candidates.add({ meta["Version"].toString(), dir.getChildFile(meta["Patch"].toString()) });
    }

    // Last resort, find a patch with a matching name
    for (auto [dir, meta] : libraryMetaFiles) {
        if (meta["Patch"].toString() == patchName)
            candidates.add({ meta["Version"].toString(), dir.getChildFile(meta["Patch"].toString()).getFullPathName() });
    }

    if (candidates.size()) {
        candidates.sort([](std::pair<String, File> const& versionA, std::pair<String, File> const& versionB) -> bool {
            auto versionTokensA = StringArray::fromTokens(versionA.first, ".", "");
            auto versionTokensB = StringArray::fromTokens(versionB.first, ".", "");

            for (int i = 0; i < std::max(versionTokensA.size(), versionTokensB.size()); i++) {
                int v1 = i < versionTokensA.size() && versionTokensA[i].containsOnly("0123456789") ? versionTokensA[i].getIntValue() : 0;
                int v2 = i < versionTokensB.size() && versionTokensB[i].containsOnly("0123456789") ? versionTokensB[i].getIntValue() : 0;

                if (v1 != v2)
                    return v1 < v2;
            }

            return false;
        });

        return candidates[0].second.getFullPathName();
    }

    return patchPath.replace("${PATCHES_DIR}", patchesDir.getFullPathName());
}

void PluginProcessor::setStateInformation(void const* data, int const sizeInBytes)
{
    if (sizeInBytes == 0)
        return;

    MemoryInputStream istream(data, sizeInBytes, false);

    audioLock.enter(); // Enter audio lock without global readlock

    setThis();

    // Close all top-level patches. Only our own: Pd's canvas list also holds its built-in template canvases
    SmallArray<pd::WeakReference> openedPatches;
    for (auto const& patch : patches) {
        if (auto* cnv = patch->getRawPointer(); cnv && !cnv->gl_owner)
            openedPatches.emplace_back(cnv, this);
    }
    patches.clear();
    for (auto const& patch : openedPatches) {
        if (auto cnv = patch.get<t_glist*>()) {
            libpd_closefile(cnv.get());
        }
    }

    int const numPatches = istream.readInt();

    SmallArray<std::pair<String, File>> newPatches;

    for (int i = 0; i < numPatches; i++) {
        auto state = istream.readString();
        auto path = istream.readString();

        auto presetDir = ProjectInfo::appDataDir.getChildFile("Extra").getChildFile("Presets");
        path = path.replace("${PRESET_DIR}", presetDir.getFullPathName());

        auto patchesDir = ProjectInfo::appDataDir.getChildFile("Patches");
        path = path.replace("${PATCHES_DIR}", patchesDir.getFullPathName());

        // In case we try to load a DAW preset saved from Windows on any other OS
#if !JUCE_WINDOWS
        path = path.replaceCharacter('\\', '/');
#endif
        newPatches.emplace_back(state, File(path));
    }

    auto const legacyLatency = istream.readInt();
    auto const legacyOversampling = istream.readInt();
    auto const legacyTail = istream.readFloat();

    auto const xmlSize = istream.readInt();

    auto* xmlData = new char[xmlSize];
    istream.read(xmlData, xmlSize);

    std::unique_ptr<XmlElement> const xmlState(getXmlFromBinary(xmlData, xmlSize));

    jassert(xmlState);

    auto openPatch = [this](String const& content, File const& location, bool const pluginMode = false, int const pluginModeScale = 100, int const splitIndex = 0, bool const presentationMode = false) {
        // CHANGED IN v0.9.0:
        // We now prefer loading the patch content over the patch file, if possible
        if (content.isNotEmpty()) {
            auto const locationIsValid = location.getParentDirectory().exists() && location.getFullPathName().isNotEmpty() && !location.isRoot();
            // Force pd to use this path for the next opened patch
            // This makes sure the patch can find abstractions/resources, even though it's loading a patch from state
            if (locationIsValid) {
                glob_forcefilename(generateSymbol(location.getFileName().toRawUTF8()), generateSymbol(location.getParentDirectory().getFullPathName().replaceCharacter('\\', '/').toRawUTF8()));
            }

            auto const patchPtr = loadPatch(content);
            if (!patchPtr)
                return;
            patchPtr->splitViewIndex = splitIndex;
            patchPtr->openInPluginMode = pluginMode;
            patchPtr->pluginModeScale = pluginModeScale;
            patchPtr->presentationMode = presentationMode;
            if (!locationIsValid || location.getParentDirectory() == File::getSpecialLocation(File::tempDirectory)) {
                patchPtr->setUntitled();
            } else {
                patchPtr->setCurrentFile(URL(location));
                patchPtr->setTitle(location.getFileName());
            }
        } else {
            auto const patchPtr = loadPatch(URL(location));
            if (!patchPtr)
                return;
            patchPtr->splitViewIndex = splitIndex;
            patchPtr->openInPluginMode = pluginMode;
            patchPtr->pluginModeScale = pluginModeScale;
            patchPtr->presentationMode = presentationMode;
        }
    };

    if (xmlState) {
        PlugDataParameter::loadStateInformation(*xmlState, getParameters());

        // If xmltree contains new patch format, use that
        if (auto const* patchTree = xmlState->getChildByName("Patches")) {
            for (auto const p : patchTree->getChildWithTagNameIterator("Patch")) {
                auto content = p->getStringAttribute("Content");
                auto location = p->getStringAttribute("Location");
                auto const pluginMode = p->getBoolAttribute("PluginMode");
                auto const pluginModeScale = p->getIntAttribute("PluginModeScale", 100);
                auto const presentationMode = p->getBoolAttribute("PresentationMode");

                int splitIndex = 0;
                if (p->hasAttribute("SplitIndex")) {
                    splitIndex = p->getIntAttribute("SplitIndex");
                }

                auto presetDir = ProjectInfo::versionDataDir.getChildFile("Extra").getChildFile("Presets");
                location = location.replace("${PRESET_DIR}", presetDir.getFullPathName());

                auto patchesDir = ProjectInfo::appDataDir.getChildFile("Patches");
#if !JUCE_WINDOWS
                location = location.replaceCharacter('\\', '/');
#endif

                if (location.contains("${PATCHES_DIR}")) {
                    auto newLocation = location.replace("${PATCHES_DIR}", patchesDir.getFullPathName());
                    if (File(newLocation).existsAsFile()) {
                        location = newLocation;
                    } else {
                        location = findLostPatch(location);
                    }
                }

                openPatch(content, location, pluginMode, pluginModeScale, splitIndex, presentationMode);
            }
        }
        // Otherwise, load from legacy format
        else {
            for (auto& [content, location] : newPatches) {
                openPatch(content, location);
            }
        }

        updateEnabledParameters();

        if (!xmlState->hasAttribute("Legacy") || xmlState->getBoolAttribute("Legacy")) {
            setLatencySamples(legacyLatency + Instance::getBlockSize());
            setOversampling(legacyOversampling);
            tailLength = legacyTail;
        } else {
            setOversampling(xmlState->getDoubleAttribute("Oversampling"));
            setLatencySamples(xmlState->getDoubleAttribute("Latency") + Instance::getBlockSize());
            tailLength = xmlState->getDoubleAttribute("TailLength");
        }

        if (xmlState->hasAttribute("Height") && xmlState->hasAttribute("Width")) {
            int windowWidth = xmlState->getIntAttribute("Width", 1000);
            int windowHeight = xmlState->getIntAttribute("Height", 660);
            lastUIWidth = windowWidth;
            lastUIHeight = windowHeight;
            if (auto* editor = dynamic_cast<PluginEditor*>(getActiveEditor())) {
                MessageManager::callAsync([editor = Component::SafePointer(editor), windowWidth, windowHeight] {
                    if (!editor || editor->pluginMode)
                        return;
#if !JUCE_IOS
                    editor->setSize(windowWidth, windowHeight);
#endif
                });
            }
        }

        // Retrieve additional extra-data from DAW
        parseDataBuffer(*xmlState);
    }

    audioLock.exit();

    delete[] xmlData;

    // Apply the [param] messages the patches sent on load now
    if (MessageManager::existsAndIsCurrentThread())
        handleUpdateNowIfNeeded();

    if (auto* editor = dynamic_cast<PluginEditor*>(getActiveEditor())) {
        editor->getTabComponent().triggerAsyncUpdate();
        if (auto* s = editor->getSidebarForPanel(Sidebar::ParamPanel))
            s->updateAutomationParameters();
    }

    // Let host know our parameter layout (likely) changed
    hostInfoUpdater.update();
}

pd::Patch::Ptr PluginProcessor::loadPatch(URL const& patchURL)
{
    auto patchFile = patchURL.getLocalFile();

#if JUCE_IOS
    OSUtils::startAccessingSecurityScopedURL(patchURL);
#endif

    auto newPatch = openPatch(patchFile);
    if (initialiseIntoPluginmode) {
        newPatch->openInPluginMode = true;
        initialiseIntoPluginmode = false;
    }

    if (!newPatch->getPointer()) {
        logError("Couldn't open patch");
        return nullptr;
    }

    lockAudioThread();
    patches.add(newPatch);
    unlockAudioThread();
    auto* patch = newPatch.get();

    patch->setCurrentFile(URL(patchFile));

    return patch;
}

pd::Patch::Ptr PluginProcessor::loadPatch(String patchText)
{
    if (patchText.isEmpty())
        patchText = pd::Instance::defaultPatch;

    auto const patchFile = File::createTempFile(".pd");
    patchFile.replaceWithText(patchText);

    auto patch = loadPatch(URL(patchFile));

    // Set to unknown file when loading temp patch
    if (patch)
        patch->setCurrentFile(URL("file://"));

    return patch;
}

void PluginProcessor::setTheme(String themeToUse, bool const force)
{
    // Hosts may construct processors off the message thread. Apply the shared look-and-feel
    // and the editors together; a queued editor-only update can replay an obsolete theme.
    MessageManagerLock const messageLock;
    if (!messageLock.lockWasGained())
        return;

    auto themeTree = settingsFile->getTheme(themeToUse);
    // Check if theme name is valid
    if (!themeTree) {
        themeToUse = "light";
        themeTree = settingsFile->getTheme(themeToUse);
        SettingsFile::getInstance()->setProperty("theme", themeToUse);

        // Nothing we can do if even the default theme is missing
        if (!themeTree)
            return;
    }

    // Only update iolet geometry if we need to. Themes get edited in place, so the old and new tree
    // can be the same object: compare against the value we last applied instead. Use the same
    // conversion PlugDataLook does, so we stay in sync with what actually gets drawn
    bool const ioletSpacingEdge = themeTree->getProperty("iolet_spacing_edge").toString().getIntValue();
    bool const ioletGeometryChanged = ioletSpacingEdge != appliedIoletSpacingEdge;

    // Unless we're forced, there's nothing to do if this theme is already applied
    if (!force && themeToUse == currentThemeName && !ioletGeometryChanged)
        return;

    lnf->setTheme(themeTree);

    currentThemeName = themeToUse;
    appliedIoletSpacingEdge = ioletSpacingEdge;

    for (auto* editor : getEditors())
        editor->setTheme(themeTree);

    updateAllEditorsLNF();

    if (ioletGeometryChanged)
        PluginEditor::updateIoletGeometryForAllObjects(this);
}

void PluginProcessor::runBackupLoop()
{
    if (ProjectInfo::isStandalone)
        return;

    // Only run backup timer if GUI is visible
    if (!getActiveEditor()) {
        backupLoopClock = Time::getMillisecondCounterHiRes();
        return;
    }

    ScopedTryLock const scopedTimerLock(backupLoopLock);
    if (!scopedTimerLock.isLocked())
        return;

    if (isProcessingAudio)
        return;

    backupRunLoop.startTimer(backupRunLoopInterval);

    auto const now = Time::getMillisecondCounterHiRes();

    setThis();
    lockAudioThread();

    // Catch Pd's clock up with the wall clock before new messages arrive, but don't burst after a long stall
    auto const tickMs = 1000.0 * Instance::getBlockSize() / sys_getsr();
    auto const behindMs = jlimit(0.0, 1000.0, now - backupLoopClock.load());
    auto const ticks = static_cast<int>(behindMs / tickMs);
    backupLoopClock = now - (behindMs - ticks * tickMs);
    for (int i = 0; i < ticks && !isProcessingAudio; i++) {
        sys_pollgui();
        sched_tick_nodsp();
    }

    // MIDI from devices would otherwise queue up until audio resumes
    midiDeviceManager.dequeueMidiInput(Instance::getBlockSize(), [this](int const port, MidiBuffer const& buffer) {
        sendMidiBuffer(port, buffer);
    });

    sendMessagesFromQueue();
    sendParameters();
    unlockAudioThread();

    // The DAW isn't listening: don't let MIDI for it pile up until audio resumes, but remember its note-offs for processBlock
    MidiBuffer dawMidiOutput;
    midiDeviceManager.sendAndCollectMidiOutput(dawMidiOutput);
    toolbarSource->process(midiDeviceManager.getInputHistory(), midiDeviceManager.getOutputHistory());
    midiDeviceManager.clearMidiOutputBuffers(std::numeric_limits<int>::max());
    for (auto const metadata : dawMidiOutput) {
        auto const message = metadata.getMessage();
        if (message.isNoteOff())
            backupLoopNoteOffs[message.getChannel() - 1].set(message.getNoteNumber());
        else if (message.isAllNotesOff() || message.isAllSoundOff())
            backupLoopNoteOffs[message.getChannel() - 1].set();
    }
}

bool PluginProcessor::toggleRecording(PluginEditor* editor)
{
    recorder->toggleRecording(editor);
    toolbarSource->setRecorderTime(recorder->isRecording() ? 0.01f : 0.0f);
    return recorder->isRecording();
}

void PluginProcessor::updateAllEditorsLNF()
{
    for (auto* editor : getEditors()) {
        // Standalone window decorations are above the editor in the component tree.
        auto* root = ProjectInfo::isStandalone ? editor->getTopLevelComponent() : editor;
        root->sendLookAndFeelChange();
    }
}

void PluginProcessor::receiveNoteOn(int const channel, int const pitch, int const velocity)
{
    auto const port = channel >> 4;
    auto const deviceChannel = channel - port * 16;

    if (velocity == 0) {
        midiDeviceManager.enqueueMidiOutput(port, MidiMessage::noteOff(deviceChannel + 1, pitch, static_cast<uint8>(0)), audioAdvancement);
    } else {
        midiDeviceManager.enqueueMidiOutput(port, MidiMessage::noteOn(deviceChannel + 1, pitch, static_cast<uint8>(velocity)), audioAdvancement);
    }
}

// Return the patch that belongs to this editor that will be in plugin mode
// At this point the editor is NOT in plugin mode yet
pd::Patch::Ptr PluginProcessor::findPatchInPluginMode(int const editorIndex)
{
    for (auto& patch : patches) {
        if (editorIndex == patch->windowIndex && patch->openInPluginMode) {
            return patch;
        }
    }
    return nullptr;
}

void PluginProcessor::receiveControlChange(int const channel, int const controller, int const value)
{
    auto const port = channel >> 4;
    auto const deviceChannel = channel - port * 16;

    midiDeviceManager.enqueueMidiOutput(port, MidiMessage::controllerEvent(deviceChannel + 1, controller, value), audioAdvancement);
}

void PluginProcessor::receiveProgramChange(int const channel, int const value)
{
    auto const port = channel >> 4;
    auto const deviceChannel = channel - port * 16;

    midiDeviceManager.enqueueMidiOutput(port, MidiMessage::programChange(deviceChannel + 1, value), audioAdvancement);
}

void PluginProcessor::receivePitchBend(int const channel, int const value)
{
    auto const port = channel >> 4;
    auto const deviceChannel = channel - port * 16;

    midiDeviceManager.enqueueMidiOutput(port, MidiMessage::pitchWheel(deviceChannel + 1, value + 8192), audioAdvancement);
}

void PluginProcessor::receiveAftertouch(int const channel, int const value)
{
    auto const port = channel >> 4;
    auto const deviceChannel = channel - port * 16;

    midiDeviceManager.enqueueMidiOutput(port, MidiMessage::channelPressureChange(deviceChannel + 1, value), audioAdvancement);
}

void PluginProcessor::receivePolyAftertouch(int const channel, int const pitch, int const value)
{
    auto const port = channel >> 4;
    auto const deviceChannel = channel - port * 16;

    midiDeviceManager.enqueueMidiOutput(port, MidiMessage::aftertouchChange(deviceChannel + 1, pitch, value), audioAdvancement);
}

void PluginProcessor::receiveMidiByte(int const port, int const byte)
{
    // Realtime messages are a single byte, and can arrive in the middle of another message
    if (byte >= 0xf8) {
        midiDeviceManager.enqueueMidiOutput(port, MidiMessage(byte), audioAdvancement);
        return;
    }

    auto getMidiMessageLength = [](uint8 statusByte) {
        // Strip channel nibble for channel messages
        auto const type = statusByte & 0xF0;
        switch (type) {
        case 0xC0: // Program Change
        case 0xD0: // Channel Pressure
            return 2;
        case 0x80: // Note Off
        case 0x90: // Note On
        case 0xA0: // Poly Aftertouch
        case 0xB0: // Control Change
        case 0xE0: // Pitch Bend
            return 3;
        case 0xF0: // System common: only timecode, song position and song select carry data
            return statusByte == 0xF2 ? 3 : statusByte == 0xF1 || statusByte == 0xF3 ? 2 : 1;
        default:
            return 3; // fallback
        }
    };

    if (midiByteIsSysex) {
        if (byte == 0xf7) {
            midiDeviceManager.enqueueMidiOutput(port, MidiMessage::createSysExMessage(midiByteBuffer, static_cast<int>(midiByteIndex)), audioAdvancement);
            midiByteIndex = 0;
            midiByteIsSysex = false;
        } else {
            midiByteBuffer[midiByteIndex++] = static_cast<uint8>(byte);
            if (midiByteIndex == 512) {
                midiByteIndex = 511;
            }
        }
    } else if (midiByteIndex == 0 && byte == 0xf0) {
        midiByteIsSysex = true;
    } else {
        midiByteBuffer[midiByteIndex++] = static_cast<uint8>(byte);

        // Determine expected length from the status byte (always first byte)
        auto const expectedLength = getMidiMessageLength(midiByteBuffer[0]);

        if (midiByteIndex >= expectedLength) {
            midiDeviceManager.enqueueMidiOutput(port, MidiMessage(midiByteBuffer, expectedLength), audioAdvancement);
            midiByteIndex = 0;
        }
    }
}

void PluginProcessor::receiveSysMessage(SmallString const& selector, SmallArray<pd::Atom> const& list)
{
    switch (hash(selector)) {
    case hash("open"): {
        if (list.size() >= 2) {
            auto filename = list[0].toString();
            auto directory = list[1].toString();
            auto editors = getEditors();

            auto patch = URL(File(directory).getChildFile(filename));

            if (patch.getLocalFile().existsAsFile()) {
                if (!editors.empty()) {
                    editors[0]->getTabComponent().openPatch(patch);
                } else {
                    loadPatch(patch);
                }
            }
        }
        break;
    }
    case hash("menunew"): {
        if (list.size() >= 2) {
            auto filename = list[0].toString();
            auto directory = list[1].toString();
            auto editors = getEditors();

            auto patchPtr = loadPatch(defaultPatch);
            patchPtr->setCurrentFile(File(directory).getChildFile(filename).getFullPathName());
            patchPtr->setTitle(filename);
            if (!editors.empty())
                editors[0]->getTabComponent().triggerAsyncUpdate();
        }
        break;
    }
    case hash("dsp"): {
        if (list.size() >= 1) {
            bool dsp = list[0].getFloat();
            for (auto* editor : getEditors()) {
                editor->audioToolbar->showDSPState(dsp);
            }
        }
        break;
    }
    case hash("limit"): {
        if (list.size() >= 1) {
            bool limit = list[0].getFloat();
            setEnableLimiter(limit);
            for (auto* editor : getEditors()) {
                editor->audioToolbar->showLimiterState(limit);
            }
        }
        break;
    }
    case hash("oversample"): {
        if (list.size() >= 1) {
            setOversampling(std::clamp<int>(list[0].getFloat(), 0, 3));
            for (auto* editor : getEditors()) {
                editor->audioToolbar->updateOversampling();
            }
        }
        break;
    }
    case hash("pluginmode"): {
        // TODO: it would be nicer if we could specifically target the correct editor here, instead of picking the first one and praying
        auto editors = getEditors();
        {
            if (patches.not_empty()) {
                float pluginModeFloatArgument = 1.0;
                if (list.size() >= 1) {
                    if (list[0].isFloat()) {
                        pluginModeFloatArgument = list[0].getFloat();
                    } else {
                        auto pluginModeThemeOrPath = list[0].toString();
                        if (pluginModeThemeOrPath.endsWith(".plugdatatheme")) {
                            File themeFile;

                            if (!editors.empty()) {
                                if (auto* currentCanvas = editors[0]->getCurrentCanvas())
                                    themeFile = currentCanvas->patch.getPatchFile().getParentDirectory().getChildFile(pluginModeThemeOrPath);
                            }

                            if (!themeFile.existsAsFile()) {
                                for (auto const& patch : patches) {
                                    auto const candidate = patch->getPatchFile().getParentDirectory().getChildFile(pluginModeThemeOrPath);
                                    if (candidate.existsAsFile()) {
                                        themeFile = candidate;
                                        break;
                                    }
                                }
                            }

                            if (themeFile.existsAsFile()) {
                                auto themeJson = JSON::parse(themeFile.loadFileAsString());
                                if (themeJson.isObject()) {
                                    pluginModeTheme = themeJson.getDynamicObject();
                                } else {
                                    auto themeXml = ValueTree::fromXml(themeFile.loadFileAsString());
                                    pluginModeTheme = SettingsFile::xmlThemeToJson(themeXml);
                                }
                            }
                        } else {
                            if (auto theme = SettingsFile::getInstance()->getTheme(pluginModeThemeOrPath)) {
                                pluginModeTheme = theme;
                            }
                        }
                    }
                }

                if (!editors.empty()) {
                    auto* editor = editors[0];
                    if (auto* cnv = editor->getCurrentCanvas()) {
                        if (pluginModeFloatArgument && !findPatchInPluginMode(0))
                            editor->getTabComponent().openInPluginMode(cnv->patch);
                        else if (editor->isInPluginMode())
                            editor->pluginMode->closePluginMode();
                    }
                } else {
                    if (pluginModeFloatArgument)
                        patches[0]->openInPluginMode = true;
                    else
                        patches[0]->openInPluginMode = false;
                }
            }
        }
        break;
    }
    case hash("quit"):
    case hash("verifyquit"): {
#if ENABLE_TESTING
        break; // The helpfile fuzzer clicks [; pd quit( message boxes, which would end the test run
#endif
        if (ProjectInfo::isStandalone) {
            bool askToSave = hash(selector) == hash("verifyquit");
            for (auto* editor : getEditors()) {
                editor->quit(askToSave);
            }
        } else {
            logWarning("Quitting Pd not supported in plugin");
        }
        break;
    }
    default:
        break;
    }
}

void PluginProcessor::addTextToTextEditor(uint64_t const ptr, SmallString const& text)
{
    MessageManager::callAsync([_this = juce::WeakReference<pd::Instance>(this), this, ptr, editorText = text.toString()] {
        if (_this && textEditorDialogs.contains(ptr)) {
            Dialogs::appendTextToTextEditorDialog(textEditorDialogs[ptr].get(), editorText);
        }
    });
}

void PluginProcessor::clearTextEditor(uint64_t const ptr)
{
    MessageManager::callAsync([_this = juce::WeakReference<pd::Instance>(this), this, ptr] {
        if (_this && textEditorDialogs.contains(ptr)) {
            Dialogs::clearTextEditorDialog(textEditorDialogs[ptr].get());
        }
    });
}

bool PluginProcessor::isTextEditorDialogShown(uint64_t const ptr)
{
    // Closing a dialog leaves a null entry behind
    auto const it = textEditorDialogs.find(ptr);
    return it != textEditorDialogs.end() && it->second && it->second->isVisible();
}

void PluginProcessor::hideTextEditorDialog(uint64_t ptr)
{
    MessageManager::callAsync([_this = juce::WeakReference<pd::Instance>(this), this, ptr]() {
        if (_this)
            textEditorDialogs.erase(ptr);
    });
}

void PluginProcessor::raiseTextEditorDialog(uint64_t const ptr)
{
    MessageManager::callAsync([_this = juce::WeakReference<pd::Instance>(this), this, ptr] {
        if (!_this)
            return;

        auto const it = textEditorDialogs.find(ptr);
        if (it != textEditorDialogs.end() && it->second) {
            it->second->toFront(true);
        }
    });
}

void PluginProcessor::showTextEditorDialog(uint64_t const ptr, SmallString const& title, std::function<void(String, uint64_t)> save, std::function<void(uint64_t)> close)
{
    MessageManager::callAsync([_this = juce::WeakReference<pd::Instance>(this), this, ptr, weakRef = pd::WeakReference(reinterpret_cast<t_pd*>(ptr), this), title, save, close]() {
        if (!_this)
            return;

        static std::unique_ptr<Dialog> saveDialog = nullptr;

        auto onClose = [this, save, weakRef, title, ptr, close](String const& lastText, bool const hasChanged) {
            if (!hasChanged) {
                if (auto lock = weakRef.get<t_pd>()) {
                    close(ptr);
                }
                textEditorDialogs[ptr].reset(nullptr);
                return;
            }

            Dialogs::showAskToSaveDialog(
                &saveDialog, textEditorDialogs[ptr].get(), "", [this, save, close, ptr, title, weakRef, text = lastText](int const result) mutable {
                    if (result == 2) {

                        if (auto lock = weakRef.get<t_pd>()) {
                            save(text, ptr);
                            close(ptr);
                        }
                        textEditorDialogs[ptr].reset(nullptr);
                    }
                    if (result == 1) {
                        if (auto lock = weakRef.get<t_pd>()) {
                            close(ptr);
                        }
                        textEditorDialogs[ptr].reset(nullptr);
                    }
                },
                15, false);
        };

        auto onSave = [save, ptr, weakRef](String const& lastText) {
            if (auto lock = weakRef.get<t_pd>()) {
                save(lastText, ptr);
            }
        };

        auto const scaleFactor = getActiveEditor() ? Component::getApproximateScaleFactorForComponent(getActiveEditor()) : 1.0f;
        if (auto* textEditor = Dialogs::showTextEditorDialog("", title.toString(), onClose, onSave, scaleFactor)) {
            textEditorDialogs[ptr].reset(textEditor);
        }
    });
}

// set custom plugin latency
void PluginProcessor::performLatencyCompensationChange(float const value)
{
    if (!approximatelyEqual<int>(customLatencySamples, value)) {
        customLatencySamples = value;

        for (auto const& editor : getEditors()) {
            editor->audioToolbar->setLatencyDisplay(customLatencySamples);
        }

        setLatencySamples(customLatencySamples + Instance::getBlockSize());
    }
}

void PluginProcessor::sendParameterInfoChangeMessage()
{
    hostInfoUpdater.triggerAsyncUpdate();
}

void PluginProcessor::handleParameterMessage(SmallArray<pd::Atom> const& atoms)
{
    auto getEnabledParameter = [this](SmallString const& name) -> PlugDataParameter* {
        for (auto* p : getParameters()) {
            auto* param = dynamic_cast<PlugDataParameter*>(p);
            if (param->isEnabled() && param->getTitle() == name) {
                return param;
            }
        }
        return nullptr;
    };

    if (atoms.size() >= 2) {
        auto const name = atoms[0].toSmallString();
        auto const selector = hash(atoms[1].toSmallString());
        switch (selector) {
        case hash("create"): {
            enableAudioParameter(name);
            // Set default value with first create argument
            if (atoms.size() >= 3 && atoms[2].isFloat()) {
                if (auto* param = getEnabledParameter(name)) {
                    auto defaultValue = atoms[2].getFloat();
                    if (atoms.size() >= 5 && atoms[3].isFloat() && atoms[4].isFloat()) {
                        param->setRange(atoms[3].getFloat(), atoms[4].getFloat());
                        defaultValue = jmap(defaultValue, atoms[3].getFloat(), atoms[4].getFloat(), 0.0f, 1.0f);
                    } else if (atoms.size() >= 4) { // Either not float, or not enough args
                        logWarning("[param]: incomplete args for create message (invalid range)");
                    }

                    param->setDefaultValue(defaultValue);
                    if (ProjectInfo::isStandalone) {
                        for (auto const* editor : getEditors()) {
                            if (auto* s = editor->getSidebarForPanel(Sidebar::ParamPanel)) {
                                s->updateAutomationParameterValue(param);
                            }
                        }
                    }
                }
            }
            // Publish the complete command, including re-creates of enabled parameters.
            if (auto* param = getEnabledParameter(name)) {
                param->notifyDAW();
            }
            break;
        }
        case hash("destroy"): {
            disableAudioParameter(name);
            break;
        }
        case hash("float"): {
            if (atoms.size() > 2 && atoms[2].isFloat()) {
                if (auto* param = getEnabledParameter(name)) {
                    float const value = atoms[2].getFloat();
                    param->setUnscaledValueNotifyingHost(value);

                    if (ProjectInfo::isStandalone) {
                        for (auto const* editor : getEditors()) {
                            if (auto* s = editor->getSidebarForPanel(Sidebar::ParamPanel)) {
                                s->updateAutomationParameterValue(param);
                            }
                        }
                    }
                }
            }
            break;
        }
        case hash("range"): {
            if (atoms.size() > 3 && atoms[2].isFloat() && atoms[3].isFloat()) {
                if (auto* param = getEnabledParameter(name)) {
                    float const min = atoms[2].getFloat();
                    float max = atoms[3].getFloat();
                    max = std::max(max, min + 0.000001f);
                    param->setRange(min, max);
                    param->notifyDAW();
                }
            }
            break;
        }
        case hash("mode"): {
            if (atoms.size() > 2 && atoms[2].isFloat()) {
                if (auto* param = getEnabledParameter(name)) {
                    float const mode = atoms[2].getFloat();
                    param->setMode(static_cast<PlugDataParameter::Mode>(std::clamp<int>(mode, 1, 4)));
                }
            }
            break;
        }
        case hash("change"): {
            if (atoms.size() > 2 && atoms[2].isFloat()) {
                if (auto* param = getEnabledParameter(name)) {
                    int const state = atoms[2].getFloat() != 0;
                    param->setGestureState(state);
                }
            }
            break;
        }
        default:
            break;
        }
    }
}

void PluginProcessor::enableAudioParameter(SmallString const& name)
{
    int numEnabled = 0;
    for (auto* p : getParameters()) {
        auto const* param = dynamic_cast<PlugDataParameter*>(p);
        numEnabled += param->isEnabled();
        if (param->isEnabled() && param->getTitle() == name) {
            return;
        }
    }

    for (auto* p : getParameters()) {
        auto* param = dynamic_cast<PlugDataParameter*>(p);
        if (!param->isEnabled()) {
            param->setEnabled(true);
            param->setName(name);
            param->setIndex(numEnabled + 1);
            break;
        }
    }

    updateEnabledParameters();

    for (auto const* editor : getEditors()) {
        if (auto* s = editor->getSidebarForPanel(Sidebar::ParamPanel))
            s->updateAutomationParameters();
    }
}

void PluginProcessor::disableAudioParameter(SmallString const& name)
{
    for (auto* p : getParameters()) {
        auto* param = dynamic_cast<PlugDataParameter*>(p);
        if (param->isEnabled() && param->getTitle() == name) {
            param->setEnabled(false);
            param->setDefaultValue(0.0f);
            param->setValue(0.0f);
            param->setRange(0.0f, 1.0f);
            param->setMode(PlugDataParameter::Float);
            param->clearLoadedFromDAWFlag();
            param->setUnchanged();
            param->notifyDAW();
            break;
        }
    }

    updateEnabledParameters();

    for (auto const* editor : getEditors()) {
        if (auto* s = editor->getSidebarForPanel(Sidebar::ParamPanel))
            s->updateAutomationParameters();
    }
}

void PluginProcessor::fillDataBuffer(SmallArray<pd::Atom> const& vec)
{
    if (!vec[0].isSymbol()) {
        logWarning("[daw_storage]: accepts only lists beginning with a Symbol atom");
        return;
    }
    auto const childName = String(vec[0].toString());

    if (!XmlElement::isValidXmlName(childName)) {
        logWarning("[daw_storage]: name must start with alphabetical character");
        return;
    }

    if (extraData) {
        int const numChildren = extraData->getNumChildElements();
        if (numChildren > 0) {
            // Searching if a previously created child element exists, with same name as vec[0]. If true, delete it.
            if (auto* list = extraData->getChildByName(childName))
                extraData->removeChildElement(list, true);
        }
        if (auto* list = extraData->createNewChildElement(childName)) {
            for (size_t i = 0; i < vec.size(); ++i) {
                if (vec[i].isFloat()) {
                    list->setAttribute(String("float") + String(i + 1), vec[i].getFloat());
                } else if (vec[i].isSymbol()) {
                    list->setAttribute(String("string") + String(i + 1), String(vec[i].toString()));
                } else {
                    list->setAttribute(String("atom") + String(i + 1), String("unknown"));
                }
            }
        } else {
            logMessage("Error: can't allocate memory for saving plugin databuffer.");
        }
    } else {
        logMessage("Error, databuffer extraData has not been allocated.");
    }
}

void PluginProcessor::parseDataBuffer(XmlElement const& xml)
{
    bool loaded = false;
    if (auto const* extra_data = xml.getChildByName(StringRef("ExtraData"))) {
        int const nlists = extra_data->getNumChildElements();
        SmallArray<pd::Atom> vec;
        for (int i = 0; i < nlists; ++i) {
            if (auto const* list = extra_data->getChildElement(i)) {
                int const natoms = list->getNumAttributes();
                vec.resize(natoms);

                for (int j = 0; j < natoms; ++j) {
                    String const& name = list->getAttributeName(j);
                    if (name.startsWith("float")) {
                        vec[j] = static_cast<float>(list->getDoubleAttribute(name));
                    } else if (name.startsWith("string")) {
                        vec[j] = generateSymbol(list->getStringAttribute(name));
                    } else {
                        vec[j] = generateSymbol(String("unknown"));
                    }
                }

                sendList("__from_daw_databuffer", vec);
                loaded = true;
            }
        }
    }

    if (!loaded) {
        sendBang("__from_daw_databuffer");
    }
}

void PluginProcessor::updateConsole(SmallString const& message, bool isWarning, int const numMessages, bool const newWarning)
{
    for (auto* editor : getEditors()) {
        editor->updateConsole(message, isWarning, numMessages, newWarning);
    }
}

SmallArray<PluginEditor*> PluginProcessor::getEditors() const
{
    SmallArray<PluginEditor*> editors;
    if (ProjectInfo::isStandalone) {
        editors.reserve(openedEditors.size());
        for (auto* editor : openedEditors) {
            editors.add(editor);
        }
    } else {
        if (auto* editor = dynamic_cast<PluginEditor*>(getActiveEditor())) {
            editors.add(editor);
        }
    }

    return editors;
}

void PluginProcessor::reloadAbstractions(File const changedPatch, pd::WeakReference const& except)
{
    setThis();

    // Ensure that all messages are dequeued before we start deleting objects
    sendMessagesFromQueue();

    isPerformingGlobalSync = true;

    if (auto patch = except.get<t_glist>())
        pd::Patch::reloadPatch(changedPatch, patch.get());

    for (auto* editor : getEditors()) {
        // Synchronising can potentially delete some other canvases, so make sure we use a safepointer
        SmallArray<Component::SafePointer<Canvas>> canvases;
        for (auto* canvas : editor->getCanvases()) {
            canvases.add(canvas);
        }

        // Deal with closed patches now instead of waiting for an async callback
        for (auto& cnv : canvases) {
            if (cnv.getComponent() && !cnv->patch.getPointer()) {
                editor->getTabComponent().closeTab(cnv.getComponent(), false);
            }
        }

        for (auto& cnv : canvases) {
            if (cnv.getComponent()) {
                cnv->synchronise();
                cnv->handleUpdateNowIfNeeded();
            }
        }
        editor->updateCommandStatus();
    }

    isPerformingGlobalSync = false;
}

void PluginProcessor::titleChanged()
{
    for (auto* editor : getEditors()) {
        editor->getTabComponent().repaint();
    }
}

// This creates new instances of the plugin..
AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PluginProcessor();
}
