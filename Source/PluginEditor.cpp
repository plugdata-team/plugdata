/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
*/

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_animation/juce_animation.h>

#include "Utility/Config.h"
#include "Utility/Fonts.h"
#include "Utility/OSUtils.h"

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include "Pd/Patch.h"

#include "LookAndFeel.h"
#include "Sidebar/Palettes.h"
#include "Utility/Autosave.h"

#include "Utility/RateReducer.h"
#include "Utility/StackShadow.h"

#include "Canvas.h"
#include "Connection.h"
#include "Components/ConnectionMessageDisplay.h"
#include "Components/ObjectDragAndDrop.h"
#include "Dialogs/Dialogs.h"
#include "Statusbar.h"
#include "Toolbar.h"
#include "Components/WelcomePanel.h"
#include "Sidebar/Sidebar.h"
#include "Object.h"
#include "PluginMode.h"
#include "NVGSurface.h"
#include "Utility/NVGGraphicsContext.h"

#include "Sidebar/Console.h"
#include "Sidebar/Inspector.h"
#include "Sidebar/CommandInput.h"
#include "Sidebar/DocumentationBrowser.h"
#include "Sidebar/AutomationPanel.h"
#include "Sidebar/SearchPanel.h"
#include "Sidebar/Palettes.h"
#include "Sidebar/ReferencePanel.h"

#if ENABLE_TESTING
void runTests(PluginEditor* editor);
#endif

#include <juce_opengl/juce_opengl.h>
using namespace juce::gl;

#include <nanovg_async.h>

class CalloutArea final : public Component
    , public Timer {
public:
    explicit CalloutArea(Component* parent)
        : target(parent)
        , tooltipWindow(this)
    {
        setVisible(true);
        setAlwaysOnTop(true);
        setInterceptsMouseClicks(false, true);
        startTimerHz(3);
    }

    ~CalloutArea() override = default;

    void timerCallback() override
    {
#if JUCE_WINDOWS || JUCE_LINUX || JUCE_BSD
        setBounds(target->getScreenBounds() / getApproximateScaleFactorForComponent(target));
#else
        setBounds(target->getScreenBounds());
#endif
    }

    void paint(Graphics& g) override
    {
        if (!ProjectInfo::canUseSemiTransparentWindows()) {
            g.fillAll(getThemeColours(*this).popupMenuBackgroundColour);
        }
    }

#if JUCE_WINDOWS || JUCE_LINUX || JUCE_BSD
    float getDesktopScaleFactor() const override
    {
        return getApproximateScaleFactorForComponent(target) * Desktop::getInstance().getGlobalScaleFactor();
    };
#endif

private:
    WeakReference<Component> target;
    TooltipWindow tooltipWindow;
};

PluginEditor::PluginEditor(PluginProcessor& p)
    : AudioProcessorEditor(&p)
    , pd(&p)
    , statusbar(std::make_unique<Statusbar>(this))
    , nvgSurface(this)
    , openedDialog(nullptr)
    , pluginConstrainer(*getConstrainer())
    , tooltipWindow([this] { return std::sqrt(std::abs(getTransform().getDeterminant())) * SettingsFile::getInstance()->getProperty<float>("global_scale"); }, [](Component const* c) {
        if (auto const* cnv = c->findParentComponentOfClass<Canvas>()) {
            return !getValue<bool>(cnv->locked);
        }

        return true; })
    , tabComponent(this)
    , pluginMode(nullptr)
    , recentlyOpenedPanelSelector(Icons::Home, "Home")
    , libraryPanelSelector(Icons::ItemGrid, "Library")
{
    editorLookAndFeel.setTheme(SettingsFile::getInstance()->getTheme(p.currentThemeName));
    setLookAndFeel(&editorLookAndFeel);
    auto const& colours = getThemeColours(*this);

    keyboardLayout = OSUtils::getKeyboardLayout();

    setCachedComponentImage(new NVGSurface::InvalidationListener(nvgSurface, this));

#if !JUCE_IOS
    // if we are inside a DAW / host set up the border resizer now
    if (!ProjectInfo::isStandalone) {
        // NEVER touch pluginConstrainer outside of plugin mode!
        pluginConstrainer.setMinimumSize(minimumWidth, minimumHeight);
        setUseBorderResizer(true);
    } else {
        constrainer.setMinimumSize(minimumWidth, minimumHeight);
    }
#endif

    mainMenuButton.setButtonText(Icons::Menu);
    undoButton.setButtonText(Icons::Undo);
    redoButton.setButtonText(Icons::Redo);
    welcomePanelSearchButton.setButtonText(Icons::SearchFilled);

    addKeyListener(commandManager.getKeyMappings());

    welcomePanel = std::make_unique<WelcomePanel>(this);
    addChildComponent(*welcomePanel);
    welcomePanel->setAlwaysOnTop(true);

    welcomePanelSearchButton.setClickingTogglesState(true);
    welcomePanelSearchButton.onClick = [this] {
        if (welcomePanelSearchButton.getToggleState()) {
            welcomePanelSearchInput.setVisible(true);
            welcomePanelSearchInput.grabKeyboardFocus();
            welcomePanel->setSearchQuery("");

        } else {
            welcomePanelSearchInput.setVisible(false);
        }
    };

    welcomePanelSearchInput.onTextChange = [this] {
        welcomePanel->setSearchQuery(welcomePanelSearchInput.getText());
    };

    // Hide the search input bar if the text is empty and focus is lost
    welcomePanelSearchInput.onFocusLost = [this] {
        if (welcomePanelSearchButton.isMouseOver()) {
            return;
        }

        if (welcomePanelSearchInput.getText().isEmpty()) {
            welcomePanelSearchButton.setToggleState(false, dontSendNotification);
            welcomePanelSearchInput.setVisible(false);
        }
    };

    welcomePanelSearchInput.setTextToShowWhenEmpty("Type to search patches", colours.panelTextColour.withAlpha(0.5f));
    welcomePanelSearchInput.setBorder({ 1, 3, 5, 1 });
    welcomePanelSearchInput.setJustification(Justification::centredLeft);
    welcomePanelSearchInput.setAlwaysOnTop(true);
    addChildComponent(welcomePanelSearchInput);

    setWantsKeyboardFocus(true);
    commandManager.registerAllCommandsForTarget(this);

    auto* settingsFile = SettingsFile::getInstance();
    PlugDataLook::setDefaultFont(settingsFile->getProperty<String>("default_font"));
    updateDefaultFont();

    if (auto const elt = XmlDocument(settingsFile->getKeyMap()).getDocumentElement()) {
        commandManager.getKeyMappings()->restoreFromXml(*elt);
    }

    autoconnect.referTo(settingsFile->getPropertyAsValue("autoconnect"));

    addAndMakeVisible(tabComponent);

    calloutArea = std::make_unique<CalloutArea>(this);
    calloutArea->setVisible(true);
    calloutArea->setAlwaysOnTop(true);
    calloutArea->setInterceptsMouseClicks(true, true);

    setOpaque(false);

    // Show settings
    mainMenuButton.setTooltip("Main menu");
    mainMenuButton.onClick = [this] {
        Dialogs::showMainMenu(this, &mainMenuButton);
    };

    addAndMakeVisible(mainMenuButton);

    //  Undo button
    undoButton.isUndo = true;
    undoButton.onClick = [this] { getCurrentCanvas()->undo(); };
    addChildComponent(undoButton);

    // Redo button
    redoButton.isRedo = true;
    redoButton.onClick = [this] { getCurrentCanvas()->redo(); };
    addChildComponent(redoButton);

    // New object button
    addObjectMenuButton.setButtonText(Icons::AddObject);
    addObjectMenuButton.setTooltip("Add object");
    addObjectMenuButton.onClick = [this] { Dialogs::showObjectMenu(this, &addObjectMenuButton); };
    addChildComponent(addObjectMenuButton);

    sidebarToggleButton.setClickingTogglesState(true);
    sidebarToggleButton.setButtonText(Icons::PanelRight);
    sidebarToggleButton.setTooltip("Toggle sidebar");
    sidebarToggleButton.onClick = [this] {
        if (rightSidebar) {
            rightSidebar->setVisible(sidebarToggleButton.getToggleState());
            rightSidebar->showSidebar(true);
            resized();
        }
    };

    recentlyOpenedPanelSelector.setClickingTogglesState(true);
    libraryPanelSelector.setClickingTogglesState(true);
    recentlyOpenedPanelSelector.setRadioGroupId(hash("welcome_panel_selectors"));
    libraryPanelSelector.setRadioGroupId(hash("welcome_panel_selectors"));
    addChildComponent(recentlyOpenedPanelSelector);
    addChildComponent(libraryPanelSelector);

    recentlyOpenedPanelSelector.onClick = [this, settingsFile] {
        settingsFile->setProperty("last_welcome_panel", var(0));
        welcomePanel->setShownTab(WelcomePanel::Home);
    };
    libraryPanelSelector.onClick = [this, settingsFile] {
        settingsFile->setProperty("last_welcome_panel", var(1));
        welcomePanel->setShownTab(WelcomePanel::Library);
    };

    auto const lastWelcomePanel = settingsFile->getProperty<int>("last_welcome_panel");
    recentlyOpenedPanelSelector.setToggleState(!lastWelcomePanel, sendNotification);
    libraryPanelSelector.setToggleState(lastWelcomePanel, sendNotification);

    consolePanel = std::make_unique<Console>(&p);
    browserPanel = std::make_unique<DocumentationBrowser>(&p);
    automationPanel = std::make_unique<AutomationPanel>(&p);
    searchPanel = std::make_unique<SearchPanel>(this);
    palettePanel = std::make_unique<Palettes>(this);
    referencePanel = std::make_unique<ReferencePanel>(this);
    inspectorPanel = std::make_unique<Inspector>();
    commandInput = std::make_unique<CommandInput>(this);

    auto makeSidebar = [&](Sidebar::Side s) {
        return std::make_unique<Sidebar>(s, &p, this,
            consolePanel.get(), browserPanel.get(), automationPanel.get(),
            searchPanel.get(), palettePanel.get(), referencePanel.get(),
            inspectorPanel.get(), commandInput.get());
    };
    leftSidebar = makeSidebar(Sidebar::Side::Left);
    rightSidebar = makeSidebar(Sidebar::Side::Right);

    addChildComponent(*leftSidebar);
    addChildComponent(*rightSidebar);

    auto* settings = SettingsFile::getInstance();

    // Default: everything on the right (preserves existing behaviour).
    auto loadAssignment = [&](Sidebar::SidePanel id, Sidebar::Side defaultSide) {
        auto const key = "sidebar_panel_" + Sidebar::panelIdToString(id);
        auto sideStr = settings->getProperty<String>(key);
        auto side = Sidebar::sideFromString(sideStr, defaultSide);
        (side == Sidebar::Side::Left ? leftSidebar : rightSidebar)->addPanel(id);
    };

    loadAssignment(Sidebar::ConsolePanel, Sidebar::Side::Right);
    loadAssignment(Sidebar::DocPanel, Sidebar::Side::Right);
    loadAssignment(Sidebar::ParamPanel, Sidebar::Side::Right);
    loadAssignment(Sidebar::PatchSearchPanel, Sidebar::Side::Right);
    loadAssignment(Sidebar::PalettePanel, Sidebar::Side::Right);
    loadAssignment(Sidebar::ObjectReferencePanel, Sidebar::Side::Right);
    loadAssignment(Sidebar::InspectorPanel, Sidebar::Side::Right);

    int const leftW = settings->getProperty<int> ("left_sidebar_width");
    int const rightW = settings->getProperty<int> ("right_sidebar_width");
    leftSidebar->setSize(leftW > 0 ? leftW : 250, pd->lastUIHeight);
    rightSidebar->setSize(rightW > 0 ? rightW : 250, pd->lastUIHeight);

    // If a sidebar has no panels (everything moved to the other side), keep it hidden.
    if (!leftSidebar->hasAnyPanel())
        leftSidebar->setVisible(false);
    if (!rightSidebar->hasAnyPanel())
        rightSidebar->setVisible(false);

    // Make sure existing console messages are processed
    if (auto* s = getSidebarForPanel(Sidebar::ConsolePanel))
        s->updateConsole(0, false);
    updateCommandStatus();

    addModifierKeyListener(this);

    connectionMessageDisplay = std::make_unique<ConnectionMessageDisplay>(this);

    ObjectThemeManager::get()->updateTheme(pd, colours);

    addChildComponent(nvgSurface);
    nvgSurface.toBehind(&tabComponent);

    editorIndex = ProjectInfo::isStandalone ? numEditors++ : 0;

    statusbar->setAlwaysOnTop(true);
    addAndMakeVisible(statusbar.get());

    audioToolbar = std::make_unique<AudioToolbar>(pd, this);
    audioToolbar->setAlwaysOnTop(true);
    addAndMakeVisible(audioToolbar.get());

#if JUCE_WINDOWS || JUCE_LINUX || JUCE_BSD
    if (ProjectInfo::isStandalone) {
        standaloneWindowMinimiseButton.reset(getLookAndFeel().createDocumentWindowButton(DocumentWindow::minimiseButton));
        standaloneWindowMaximiseButton.reset(getLookAndFeel().createDocumentWindowButton(DocumentWindow::maximiseButton));
        standaloneWindowCloseButton.reset(getLookAndFeel().createDocumentWindowButton(DocumentWindow::closeButton));

        if (standaloneWindowMinimiseButton) {
            standaloneWindowMinimiseButton->onClick = [this] {
                if (auto* window = findParentComponentOfClass<PlugDataWindow>())
                    window->minimiseButtonPressed();
            };
        }

        if (standaloneWindowMaximiseButton) {
            standaloneWindowMaximiseButton->onClick = [this] {
                if (auto* window = findParentComponentOfClass<PlugDataWindow>())
                    window->maximiseButtonPressed();
            };
        }

        if (standaloneWindowCloseButton) {
            standaloneWindowCloseButton->addShortcut(KeyPress(KeyPress::F4Key, ModifierKeys::altModifier, 0));
            standaloneWindowCloseButton->onClick = [this] {
                if (auto* window = findParentComponentOfClass<PlugDataWindow>())
                    window->closeButtonPressed();
            };
        }

        for (auto* button : { standaloneWindowMinimiseButton.get(), standaloneWindowMaximiseButton.get(), standaloneWindowCloseButton.get() }) {
            if (button) {
                button->setAlwaysOnTop(true);
                button->setWantsKeyboardFocus(false);
                button->setVisible(false);
                addChildComponent(button);
            }
        }
    }
#endif

    for (auto* button : SmallArray<MainToolbarButton*> {
             &mainMenuButton,
             &undoButton,
             &redoButton,
             &addObjectMenuButton,
             &welcomePanelSearchButton,
             &sidebarToggleButton }) {
        addChildComponent(button);
    }
    setSize(pd->lastUIWidth, pd->lastUIHeight);

#if ENABLE_TESTING
    // Call after window is ready
    ::Timer::callAfterDelay(200, [_this = SafePointer(this)]() {
        if (_this)
            runTests(_this.getComponent());
    });
#endif

    pd->messageDispatcher->setBlockMessages(false);

    lookAndFeelChanged();

    ::Timer::callAfterDelay(100, [this, settingsFile] {
        if (settingsFile->getSettingsState() != SettingsFile::SettingsState::UserSettings) {

            String errorText = "Corrupt settings detected and fixed\n";

            if (settingsFile->getSettingsState() == SettingsFile::SettingsState::DefaultSettings) {
                errorText += "plugdata will use default settings.\n\n";
            } else {
                errorText += "plugdata will use last good settings.\n\n";
            }

            auto corruptedSettingsLocation = settingsFile->getCorruptBackupSettingsLocation();
            errorText += " Previous settings backed up to:\n\n" + settingsFile->getCorruptBackupSettingsLocation();

            Dialogs::showMultiChoiceDialog(&openedDialog, this, errorText, [corruptedSettingsLocation](int const result) {
                if (result) {
                    File(corruptedSettingsLocation).revealToUser();
                }
            },
                { "Dismiss", "Reveal corrupted file" });

            settingsFile->resetSettingsState();
        }
    });

#if JUCE_IOS
    editorLookAndFeel.setMainComponent(this);
#else
    // Show the onboarding dialog
    // Skip this on iOS since most settings here are irrelevant to it
    MessageManager::callAsync([_this = SafePointer(this)](){
      if(_this && !_this->pd->findPatchInPluginMode(_this->editorIndex)) {
          if (!SettingsFile::getInstance()->getProperty<bool>("onboarding_completed") || SystemStats::getEnvironmentVariable("PLUGDATA_ONBOARDING", {}).isNotEmpty())
              Dialogs::showOnboardingDialog(&_this->openedDialog, _this.get());
      }
    });
#endif



    addModifierKeyListener(&pd->keyHandler);
    startTimerHz(90);
}

PluginEditor::~PluginEditor()
{
    setCachedComponentImage(nullptr);

    ObjectDragAndDrop::dismiss(this);

    removeModifierKeyListener(&pd->keyHandler);

    nvgSurface.detachContext();
    if (auto* window = dynamic_cast<PlugDataWindow*>(getTopLevelComponent())) {
        SettingsFile::getInstance()->setProperty("window_size", Array<var> { window->getWidth(), window->getHeight() });
        SettingsFile::getInstance()->saveSettings();

        ProjectInfo::closeWindow(window); // Make sure plugdatawindow gets cleaned up
    }

    if (!ProjectInfo::isStandalone) {
        // Block incoming gui messages from pd if there is no active editor
        pd->messageDispatcher->setBlockMessages(true);
    }
    stopTimer();
    setLookAndFeel(nullptr);
}

void PluginEditor::setTheme(DynamicObject::Ptr themeTree)
{
    editorLookAndFeel.setTheme(themeTree);
}

void PluginEditor::updateDefaultFont()
{
    editorLookAndFeel.applyDefaultFont();

    auto& activeLookAndFeel = ::getPlugDataLook(*this);
    if (&activeLookAndFeel != &editorLookAndFeel)
        activeLookAndFeel.applyDefaultFont();
}

void PluginEditor::setUseBorderResizer(bool const shouldUse)
{
    if (shouldUse) {
        if (ProjectInfo::isStandalone) {
            if (!borderResizer) {
                borderResizer = std::make_unique<MouseRateReducedComponent<ResizableBorderComponent>>(getTopLevelComponent(), &constrainer);
                borderResizer->setAlwaysOnTop(true);
                addAndMakeVisible(borderResizer.get());
            }
            borderResizer->setVisible(true);
            resized(); // Makes sure resizer gets resized

            if (isInPluginMode()) {
                borderResizer->toBehind(pluginMode.get());
            }
        } else {
            if (!cornerResizer) {
                cornerResizer = std::make_unique<MouseRateReducedComponent<ResizableCornerComponent>>(this, &pluginConstrainer);
                cornerResizer->setAlwaysOnTop(true);
            }
            addAndMakeVisible(cornerResizer.get());
        }
    } else {
        if (ProjectInfo::isStandalone && borderResizer) {
            borderResizer->setVisible(false);
        }
    }
}

void PluginEditor::updateStandaloneWindowControls()
{
#if JUCE_WINDOWS || JUCE_LINUX || JUCE_BSD
    if (!ProjectInfo::isStandalone)
        return;

    auto const enabled = !SettingsFile::getInstance()->getProperty<bool>("native_window") && !pluginMode;
    auto* window = dynamic_cast<PlugDataWindow*>(getTopLevelComponent());
    for (auto* button : { standaloneWindowMinimiseButton.get(), standaloneWindowMaximiseButton.get(), standaloneWindowCloseButton.get() }) {
        button->setVisible(enabled);
        button->toFront(false);
    }

    if (standaloneWindowMaximiseButton && window)
        standaloneWindowMaximiseButton->setToggleState(window->isMaximised(), dontSendNotification);

    auto const titleBarArea = Rectangle<int>(0, 7, getWidth() - 6, 23);
    getLookAndFeel().positionDocumentWindowButtons(*window, titleBarArea.getX(), titleBarArea.getY(), titleBarArea.getWidth(), titleBarArea.getHeight(), standaloneWindowMinimiseButton.get(), standaloneWindowMaximiseButton.get(), standaloneWindowCloseButton.get(), false);
#endif
}

void PluginEditor::paint(Graphics& g)
{
    auto baseColour = getThemeColours(*this).toolbarBackgroundColour;

    if (ProjectInfo::isStandalone && !isActiveWindow()) {
        baseColour = baseColour.brighter(baseColour.getBrightness() / 2.5f);
    }

#if JUCE_LINUX || JUCE_BSD
    if (wantsRoundedCorners()) {
        g.setColour(baseColour);
        g.fillRoundedRectangle(getLocalBounds().toFloat(), Corners::windowCornerRadius);
    } else {
        g.fillAll(baseColour);
    }
#else
    g.fillAll(baseColour);
#endif
}

// Paint file drop outline
void PluginEditor::paintOverChildren(Graphics& g)
{
    auto const& colours = getThemeColours(*this);

    // Never want to be drawing over a dialog window
    if (openedDialog || pluginMode)
        return;

    auto const welcomePanelVisible = !getCurrentCanvas();
    auto const tabbarDepth = welcomePanelVisible ? toolbarHeight + 5.5f : toolbarHeight + 30.0f;
    auto const leftSidebarCollapsed = leftSidebar && leftSidebar->isVisible() && leftSidebar->isHidden();
    auto const rightSidebarCollapsed = rightSidebar && rightSidebar->isVisible() && rightSidebar->isHidden();
    auto const drawToolbarOutlineAcrossDockedSidebars = leftSidebarCollapsed || rightSidebarCollapsed;

    auto const sidebarLeft = drawToolbarOutlineAcrossDockedSidebars && rightSidebarCollapsed ? static_cast<float>(rightSidebar->getX()) : (rightSidebar && rightSidebar->isVisible()) ? rightSidebar->getX() + 1.0f : static_cast<float>(getWidth());
    auto const sidebarRight = drawToolbarOutlineAcrossDockedSidebars && leftSidebarCollapsed ? static_cast<float>(leftSidebar->getRight()) : (leftSidebar && leftSidebar->isVisible()) ? leftSidebar->getWidth() + 1.0f : 0.0f;

    g.setColour(colours.toolbarOutlineColour);
    g.drawLine(sidebarRight, tabbarDepth, sidebarLeft, tabbarDepth);

    if (isDraggingFile) {
        g.setColour(colours.dataColour);
        g.drawRoundedRectangle(getLocalBounds().reduced(1).toFloat(), Corners::windowCornerRadius - 1, 2.0f);
    }
}


NVGGraphicsContext& PluginEditor::getOrCreateNanoLLGC(NVGcontext* nvg, float const renderScale)
{
    if (!nvgCtx || nvgCtx->getContext() != nvg || !approximatelyEqual(nvgCtx->getPhysicalPixelScaleFactor(), renderScale)) {
        nvgCtx = std::make_unique<NVGGraphicsContext>(nvg);
        nvgCtx->setPhysicalPixelScaleFactor(renderScale);
    }

    return *nvgCtx;
}

CallOutBox& PluginEditor::showCalloutBox(std::unique_ptr<Component> content, Rectangle<int> const screenBounds)
{
    class CalloutDeletionListener : public ComponentListener {
        SafePointer<PluginEditor> editor;

    public:
        explicit CalloutDeletionListener(PluginEditor* e)
            : editor(e)
        {
        }

        void componentBeingDeleted(Component& c) override
        {
            c.removeComponentListener(this);
            if (editor)
                editor->calloutArea->removeFromDesktop();
            delete this;
        }
    };

    if (ProjectInfo::canUseSemiTransparentWindows()) {
        content->addComponentListener(new CalloutDeletionListener(this));
        calloutArea->addToDesktop(ComponentPeer::windowIsTemporary, OSUtils::getDesktopParentPeer(this));
        calloutArea->toFront(true);
        auto const bounds = calloutArea->getLocalArea(nullptr, screenBounds);
        return CallOutBox::launchAsynchronously(std::move(content), bounds, calloutArea.get());
    }
    return CallOutBox::launchAsynchronously(std::move(content), screenBounds, nullptr);
}

void PluginEditor::showWelcomePanel(bool const shouldShow)
{
    addObjectMenuButton.setVisible(!shouldShow);
    undoButton.setVisible(!shouldShow);
    redoButton.setVisible(!shouldShow);
    leftSidebar->setVisible(!shouldShow && leftSidebar->hasAnyPanel());
    rightSidebar->setVisible(!shouldShow && rightSidebar->hasAnyPanel());
    statusbar->setVisible(!shouldShow);

    sidebarToggleButton.setVisible(shouldShow);
    welcomePanelSearchButton.setVisible(shouldShow);
    recentlyOpenedPanelSelector.setVisible(shouldShow);
    libraryPanelSelector.setVisible(shouldShow);

    if (shouldShow) {
        welcomePanel->show();
        if (leftSidebar && leftSidebar->hasAnyPanel())
            leftSidebar->showSidebar(true);
        if (rightSidebar && rightSidebar->hasAnyPanel())
            rightSidebar->showSidebar(true);
    } else {
        welcomePanel->hide();
        welcomePanelSearchButton.setToggleState(false, sendNotification);
        welcomePanel->setSearchQuery("");
    }
}

void PluginEditor::dragOperationEnded(DragAndDropTarget::SourceDetails const& details)
{
    if (!ProjectInfo::isStandalone)
        return;

    auto wasDroppedOnTarget = static_cast<bool>(details.description.getDynamicObject()->getProperty("dropped"));
    if (!wasDroppedOnTarget) {
        tabComponent.createNewWindowFromTab(details.sourceComponent);
    }
}

void PluginEditor::resized()
{
#if JUCE_IOS
    static bool alreadyResized = false;
    if (auto* window = dynamic_cast<PlugDataWindow*>(getTopLevelComponent())) {
        if (!alreadyResized) {
            ScopedValueSetter recursionBlock(alreadyResized, true);

            auto totalArea = Desktop::getInstance().getDisplays().getPrimaryDisplay()->logicalBounds.getSmallestIntegerContainer();
            totalArea = OSUtils::getSafeAreaInsets().subtractedFrom(totalArea);
            setBounds(totalArea);
            window->setFullScreen(true);
        }
    }
#endif

    pd->lastUIWidth = getWidth();
    pd->lastUIHeight = getHeight();

    if (isInPluginMode()) {
        nvgSurface.updateBounds(getLocalBounds());
        updateStandaloneWindowControls();
        return;
    }

    auto const leftHasSelectors = leftSidebar && leftSidebar->isVisible() && leftSidebar->hasAnyPanel();
    auto const rightHasSelectors = rightSidebar && rightSidebar->isVisible() && rightSidebar->hasAnyPanel();
    auto const leftExpanded = leftHasSelectors && !leftSidebar->isHidden();
    auto const rightExpanded = rightHasSelectors && !rightSidebar->isHidden();

    auto bounds = getLocalBounds();
    auto toolbarBounds = bounds.removeFromTop(toolbarHeight);

    {
        if (leftHasSelectors) {
            if (leftExpanded) {
                leftSidebar->setBounds(bounds.removeFromLeft(leftSidebar->getWidth()));
            } else {
                leftSidebar->setBounds(0, toolbarHeight, 34, bounds.getHeight());
                bounds.removeFromLeft(34);
            }
        }
        if (rightHasSelectors) {
            if (rightExpanded) {
                rightSidebar->setBounds(bounds.removeFromRight(rightSidebar->getWidth()));
            } else {
                rightSidebar->setBounds(getWidth() - 34, toolbarHeight, 34, bounds.getHeight());
                bounds.removeFromRight(34);
            }
        }

        if(!welcomePanel->isVisible()) {
            statusbar->setBounds(bounds.removeFromBottom(Statusbar::getStatusbarHeight()));
        }
    }

    nvgSurface.updateBounds(getLocalBounds());
    welcomePanel->setBounds(bounds.withTrimmedTop(6));
    tabComponent.setBounds(bounds);

#if JUCE_MAC
    auto useLeftButtons = true;
#else
    auto useLeftButtons = false;
#endif

    auto const useNonNativeTitlebar = ProjectInfo::isStandalone && !SettingsFile::getInstance()->getProperty<bool>("native_window");
    auto offset = useLeftButtons && useNonNativeTitlebar ? 80 : 15;
#if JUCE_MAC
    if (auto const standalone = ProjectInfo::isStandalone ? dynamic_cast<DocumentWindow*>(getTopLevelComponent()) : nullptr)
        offset = standalone->isFullScreen() ? 20 : offset;
#endif

    toolbarBounds = toolbarBounds.withTrimmedLeft(offset).translated(0, 2);

    constexpr auto buttonDistance = 38;
    auto const buttonSize = toolbarHeight + 5;

    auto nextButtonBounds = [&toolbarBounds](){ return toolbarBounds.removeFromLeft(buttonDistance).withSizeKeepingCentre(buttonSize, buttonSize); };
    mainMenuButton.setBounds(nextButtonBounds());
    undoButton.setBounds(nextButtonBounds());
    redoButton.setBounds(nextButtonBounds());
    addObjectMenuButton.setBounds(nextButtonBounds());

#if JUCE_IOS
    auto windowControlsOffset = 0.f;
#else
    auto windowControlsOffset = useNonNativeTitlebar && !useLeftButtons ? 90.f : 0.f;
#endif

    auto audioToolbarWidth = welcomePanelSearchButton.isVisible() ? 210 : getWidth() - addObjectMenuButton.getRight();
    if (audioToolbar)
        audioToolbar->setBounds(toolbarBounds.removeFromRight(audioToolbarWidth).translated(-windowControlsOffset, 0));

    auto enoughSpaceForExtraWelcomeButtons = toolbarBounds.getWidth() > 200;
    sidebarToggleButton.setVisible(enoughSpaceForExtraWelcomeButtons);
    welcomePanelSearchButton.setVisible(enoughSpaceForExtraWelcomeButtons);

    sidebarToggleButton.setBounds(toolbarBounds.removeFromRight(buttonDistance).withSizeKeepingCentre(buttonSize, buttonSize));
    welcomePanelSearchButton.setBounds(toolbarBounds.removeFromRight(buttonDistance).withSizeKeepingCentre(buttonSize, buttonSize));

    auto welcomeSelectorBounds = toolbarBounds.withSizeKeepingCentre(200, toolbarHeight + 2);
    recentlyOpenedPanelSelector.setBounds(welcomeSelectorBounds.removeFromLeft(100));
    libraryPanelSelector.setBounds(welcomeSelectorBounds.removeFromLeft(100));

    if (borderResizer && ProjectInfo::isStandalone) {
        borderResizer->setBounds(getLocalBounds());
    } else if (cornerResizer) {
        constexpr int resizerSize = 18;
        cornerResizer->setBounds(getWidth() - resizerSize + 1,
            getHeight() - resizerSize + 1,
            resizerSize, resizerSize);
    }

    auto welcomePanelSearchBounds = Rectangle<int>(libraryPanelSelector.getRight() + 10, 4, welcomePanelSearchButton.getX() - libraryPanelSelector.getRight() - 20, toolbarHeight - 4);

    if(welcomePanelSearchBounds.getWidth() < 120)
        welcomePanelSearchBounds.setLeft(recentlyOpenedPanelSelector.getX());
    welcomePanelSearchInput.setBounds(welcomePanelSearchBounds);

    updateStandaloneWindowControls();
    repaint(); // Some outlines are dependent on whether or not the sidebars are expanded, or whether or not a patch is opened
}

bool PluginEditor::isInPluginMode() const
{
    return static_cast<bool>(pluginMode);
}

Canvas* PluginEditor::getPluginModeCanvas() const
{
    if (isInPluginMode())
        return pluginMode->getCanvas();

    return nullptr;
}

void PluginEditor::parentSizeChanged()
{
    if (!ProjectInfo::isStandalone)
        return;

#if JUCE_MAC
    auto* standalone = dynamic_cast<PlugDataWindow*>(getTopLevelComponent());
    // Hide TitleBar Buttons in Plugin Mode
    bool visible = !isInPluginMode();
    if (!standalone->useNativeTitlebar() && !visible && !standalone->isFullScreen()) {
        // Hide TitleBar Buttons in Plugin Mode if using native title bar
        if (ComponentPeer* peer = standalone->getPeer())
            OSUtils::hideTitlebarButtons(peer, true, true, true);
    } else {
        // Show TitleBar Buttons
        if (ComponentPeer* peer = standalone->getPeer())
            OSUtils::hideTitlebarButtons(peer, false, false, false);
    }
#else
    updateStandaloneWindowControls();
#endif

    resized();
}

void PluginEditor::updateIoletGeometryForAllObjects(PluginProcessor const* pd)
{
    // update all object's iolet position
    for (auto const& editor : pd->getEditors()) {
        for (auto const& cnv : editor->getCanvases()) {
            for (auto const& obj : cnv->objects) {
                obj->updateIoletGeometry();
            }
        }
    }
    // update all connections to make sure they attach to the correct iolet positions
    for (auto const& editor : pd->getEditors()) {
        for (auto const& cnv : editor->getCanvases()) {
            for (auto const& con : cnv->connections) {
                con->forceUpdate();
            }
        }
    }
}

Sidebar* PluginEditor::getSidebarForPanel(Sidebar::SidePanel panel) const
{
    if (leftSidebar && leftSidebar->hasPanel(panel))
        return leftSidebar.get();
    if (rightSidebar && rightSidebar->hasPanel(panel))
        return rightSidebar.get();
    return nullptr;
}

void PluginEditor::movePanelToSide(Sidebar::SidePanel panel, Sidebar::Side targetSide)
{
    auto* target = targetSide == Sidebar::Side::Left ? leftSidebar.get() : rightSidebar.get();
    auto* source = targetSide == Sidebar::Side::Left ? rightSidebar.get() : leftSidebar.get();

    if (!target || !source)
        return;
    if (target->hasPanel(panel))
        return; // already there

    source->removePanel(panel);
    target->addPanel(panel);

    // Persist
    SettingsFile::getInstance()->setProperty(
        "sidebar_panel_" + Sidebar::panelIdToString(panel),
        Sidebar::sideToString(targetSide));

    // The target sidebar may have been invisible (no panels). Re-evaluate.
    leftSidebar->setVisible(leftSidebar->hasAnyPanel());
    rightSidebar->setVisible(rightSidebar->hasAnyPanel());

    resized();
    repaint();
}

void PluginEditor::mouseDown(MouseEvent const& e)
{
    // no window dragging by toolbar in plugin!
    if (!ProjectInfo::isStandalone || !e.mods.isLeftButtonDown())
        return;

    if (e.getNumberOfClicks() >= 2) {

#if JUCE_MAC
        if (isMaximised) {
            getPeer()->setBounds(unmaximisedSize, false);
        } else {
            unmaximisedSize = getTopLevelComponent()->getBounds();
            auto const userArea = Desktop::getInstance().getDisplays().getPrimaryDisplay()->userBounds.getSmallestIntegerContainer();
            getPeer()->setBounds(userArea, false);
        }

        isMaximised = !isMaximised;

#else
        findParentComponentOfClass<DocumentWindow>()->maximiseButtonPressed();
#    if JUCE_LINUX || JUCE_BSD
        // The second click must not also start dragging the window: on Wayland the compositor would
        // start moving the window while it is being maximised or restored, and it ends up displaced
        return;
#    endif
#endif
    }

#if !JUCE_MAC && !JUCE_IOS
    if (e.getPosition().getY() < toolbarHeight) {
        if (auto* window = findParentComponentOfClass<PlugDataWindow>()) {
            if (!window->useNativeTitlebar())
                windowDragger.startDraggingWindow(window, e.getEventRelativeTo(window));
        }
    }
#endif
}

void PluginEditor::mouseDrag(MouseEvent const& e)
{
    if (!ProjectInfo::isStandalone)
        return;
#if !JUCE_MAC && !JUCE_IOS
    if (!isMaximised) {
        if (auto* window = findParentComponentOfClass<PlugDataWindow>()) {
            if (!window->useNativeTitlebar())
                windowDragger.dragWindow(window, e.getEventRelativeTo(window));
        }
    }
#endif
}

bool PluginEditor::isInterestedInFileDrag(StringArray const& files)
{
    if (openedDialog)
        return false;

    for (auto& path : files) {
        auto file = File(path);
        if (file.exists()) {
            return true;
        }
    }

    return false;
}

void PluginEditor::fileDragMove(StringArray const& files, int const x, int const y)
{
    for (auto& path : files) {
        auto file = File(path);
        if (file.exists() && file.hasFileExtension("pd") && !isDraggingFile) {
            isDraggingFile = true;
            repaint();
            nvgSurface.invalidateAll();
            return;
        }
    }

    bool const wasDraggingFile = isDraggingFile;
    if (auto* cnv = tabComponent.getCanvasAtScreenPosition(localPointToGlobal(Point<int>(x, y)))) {
        if (wasDraggingFile) {
            isDraggingFile = false;
            repaint();
            nvgSurface.invalidateAll();
        }

        tabComponent.setActiveSplit(cnv);
        return;
    }
    if (!wasDraggingFile) {
        isDraggingFile = true;
    }
    repaint();
    nvgSurface.invalidateAll();
}

void PluginEditor::filesDropped(StringArray const& files, int const x, int const y)
{
    // First check for .pd files
    bool openedPdFiles = false;
    for (auto& path : files) {
        auto file = File(path);
        if (file.exists() && file.hasFileExtension("pd")) {
            openedPdFiles = true;
            tabComponent.openPatch(URL(file));
        }
        if (file.exists() && file.hasFileExtension("plugdata")) {
            installPackage(file);
        }
    }

    if (auto* cnv = tabComponent.getCanvasAtScreenPosition(localPointToGlobal(Point<int>(x, y)))) {
        for (auto& path : files) {
            auto file = File(path);
            if (file.exists() && !openedPdFiles) {
                auto position = cnv->getLocalPoint(this, Point<int>(x, y));
                auto filePath = file.getFullPathName().replaceCharacter('\\', '/').replace(" ", "\\ ");

                auto* object = cnv->objects.add(cnv, "msg " + filePath, position);
                object->hideEditor();
            }
        }
    }

    isDraggingFile = false;
    repaint();
    nvgSurface.invalidateAll();
}
void PluginEditor::fileDragEnter(StringArray const&, int, int)
{
    isDraggingFile = true;
    repaint();
    nvgSurface.invalidateAll();
}

void PluginEditor::fileDragExit(StringArray const&)
{
    isDraggingFile = false;
    repaint();
    nvgSurface.invalidateAll();
}

void PluginEditor::installPackage(File const& file)
{
    auto install = [this, file] {
        auto zip = ZipFile(file);
        auto patchesDir = ProjectInfo::appDataDir.getChildFile("Patches");
        auto extractedDir = File::createTempFile("");
        auto const result = zip.uncompressTo(extractedDir, false);
        if (result.wasOk()) {
            auto const macOSTrash = ProjectInfo::appDataDir.getChildFile("Patches").getChildFile("__MACOSX");
            if (macOSTrash.isDirectory()) {
                macOSTrash.deleteRecursively();
            }

            for (auto extractedLocation : OSUtils::iterateDirectory(extractedDir, false, false)) {
                if (!extractedLocation.isDirectory() || extractedLocation.getFileName() == "__MACOSX")
                    continue;

                auto const metaFile = extractedLocation.getChildFile("meta.json");
                if (!metaFile.existsAsFile()) {
                    PatchInfo info;
                    info.title = file.getFileNameWithoutExtension();
                    auto json = info.json;
                    metaFile.replaceWithText(info.json);
                } else {
                    auto info = PatchInfo(JSON::fromString(metaFile.loadFileAsString()));
                    auto json = info.json;
                    metaFile.replaceWithText(info.json);
                    OSUtils::moveFileTo(extractedLocation, patchesDir.getChildFile(info.getNameInPatchFolder()));
                }
            }

            MessageManager::callAsync([this, file] {
                Dialogs::showMultiChoiceDialog(&openedDialog, this, "Successfully installed " + file.getFileNameWithoutExtension(), [](int) { }, { "Dismiss" }, Icons::Checkmark);
            });

        } else {
            MessageManager::callAsync([this, file] {
                Dialogs::showMultiChoiceDialog(&openedDialog, this, "Failed to install " + file.getFileNameWithoutExtension(), [](int) { }, { "Dismiss" });
            });
        }
    };

    if (OSUtils::isFileQuarantined(file)) {
        Dialogs::showMultiChoiceDialog(&openedDialog, this, "This patch was downloaded from the internet. Installing patches from untrusted sources may pose security risks. Do you want to proceed?", [install, file](int const choice) {
                if (choice == 0) {
                    OSUtils::removeFromQuarantine(file);
                    install();
                } }, { "Trust and Install", "Cancel" }, Icons::Warning);
    } else {
        install();
    }
}

void PluginEditor::updateConsole(SmallString const& message, bool messageIsWarning, int numMessages, bool newWarning)
{
    if (auto* s = getSidebarForPanel(Sidebar::ConsolePanel)) {
        s->updateConsole(numMessages, newWarning);
    }
}

TabComponent& PluginEditor::getTabComponent()
{
    return tabComponent;
}

bool PluginEditor::isActiveWindow()
{
    bool const isDraggingTab = DragAndDropContainer::isDragAndDropActive();
    return !ProjectInfo::isStandalone || isDraggingTab || TopLevelWindow::getActiveTopLevelWindow() == getTopLevelComponent();
}

SmallArray<Canvas*> PluginEditor::getCanvases()
{
    return tabComponent.getCanvases();
}

Canvas* PluginEditor::getCurrentCanvas()
{
    return tabComponent.getCurrentCanvas();
}

float PluginEditor::getRenderScale() const
{
    return nvgSurface.getRenderScale();
}

void PluginEditor::settingsChanged(String const& name, var const& value)
{
    if (name == "touch_mode") {
        // The statusbar owns the touch selection helper; refresh its visibility
        triggerAsyncUpdate();
        resized();
    }
    else if (name == "last_welcome_panel") {
        if(static_cast<int>(value) == 0)
        {
            recentlyOpenedPanelSelector.setToggleState(true, sendNotification);
        }
        else {
            libraryPanelSelector.setToggleState(true, sendNotification);
        }
    }
}

void PluginEditor::modifierKeysChanged(ModifierKeys const& modifiers)
{
    setModifierKeys(modifiers);
}

// Updates command status asynchronously
void PluginEditor::handleAsyncUpdate()
{
    tabComponent.repaint(); // So tab dirty titles can be reflected

    bool const touchMode = SettingsFile::getInstance()->isUsingTouchMode();

    if (auto const* cnv = getCurrentCanvas()) {
        bool locked = getValue<bool>(cnv->locked);
        bool const commandLocked = getValue<bool>(cnv->commandLocked);
        bool const isDragging = cnv->dragState.didStartDragging && !cnv->isDraggingLasso && cnv->locked == var(false);

        if (getValue<bool>(cnv->presentationMode)) {
            statusbar->setEditButtonState(true, true);
        } else if (locked || commandLocked) {
            statusbar->setEditButtonState(true);
        } else {
            statusbar->setEditButtonState(false);
        }

        auto const currentUndoState = cnv->patch.canUndo() && !isDragging && !locked;
        auto const currentRedoState = cnv->patch.canRedo() && !isDragging && !locked;

        undoButton.setEnabled(currentUndoState);
        redoButton.setEnabled(currentRedoState);

        // Application commands need to be updated when undo state changes
        commandManager.commandStatusChanged();
        addObjectMenuButton.setEnabled(true);

        statusbar->showTouchSelectionHelper(touchMode && !locked);
    } else {
        undoButton.setEnabled(false);
        redoButton.setEnabled(false);
        addObjectMenuButton.setEnabled(false);
        statusbar->showTouchSelectionHelper(false);
    }
}

void PluginEditor::updateSelection(Canvas* cnv)
{
    if (auto* s = getSidebarForPanel(Sidebar::PatchSearchPanel); s && s->isShowingSearch())
        s->updateSearch();

    // Selection changes arrive asynchronously, possibly from a canvas that is no longer
    // the active one: the command target must always follow the active tab
    if (auto* current = getCurrentCanvas())
        cnv = current;

    auto name = String("empty");
    if (cnv) {
        auto objects = cnv->getSelectionOfType<Object>();
        if (objects.size() == 1) {
            name = objects[0]->getType(false).toString();
        } else if (objects.size() > 1) {
            name = "(" + String(objects.size()) + " selected)";
        }
        if (auto* s = getSidebarForPanel(Sidebar::InspectorPanel))
            s->setCommandTarget(name);
    }
}

void PluginEditor::showCalloutArea(bool const shouldBeVisible)
{
    if (shouldBeVisible) {
        calloutArea->addToDesktop(ComponentPeer::windowIsTemporary, OSUtils::getDesktopParentPeer(this));

    } else {
        calloutArea->removeFromDesktop();
    }
}

Component* PluginEditor::getCalloutAreaComponent()
{
    return calloutArea.get();
}

void PluginEditor::setCommandButtonObject(Object const* obj)
{
    auto name = String("empty");
    if (obj->cnv) {
        name = obj->getType(false).toString();
        if (auto* s = getSidebarForPanel(Sidebar::InspectorPanel))
            s->setCommandTarget(name);
    }
}

void PluginEditor::updateCommandStatus()
{
    statusbar->updateZoomLevel();

    AsyncUpdater::triggerAsyncUpdate();
}

ApplicationCommandTarget* PluginEditor::getNextCommandTarget()
{
    return nullptr;
}

void PluginEditor::getAllCommands(Array<CommandID>& commands)
{
    // Add all command IDs
    for (int n = NewProject; n < NumItems; n++) {
        commands.add(n);
    }

    // Add all object IDs
    for (int n = NewObject; n < NumObjects; n++) {
        commands.add(n);
    }

    commands.add(StandardApplicationCommandIDs::quit);
}

void PluginEditor::getCommandInfo(CommandID const commandID, ApplicationCommandInfo& result)
{

    if (commandID == StandardApplicationCommandIDs::quit) {
        result.setInfo("Quit",
            "Quits the application",
            "Application", 0);

        result.defaultKeypresses.add(KeyPress('q', ModifierKeys::commandModifier, 0));
        return;
    }

    bool hasObjectSelection = false;
    bool hasConnectionSelection = false;
    bool hasSelection = false;
    bool isDragging = false;
    bool hasCanvas = false;
    bool locked = true;
    bool canUndo = false;
    bool canRedo = false;
    bool canZoomIn = false;
    bool canZoomOut = false;

    if (auto* cnv = getCurrentCanvas()) {
        auto const selectedObjects = cnv->getSelectionOfType<Object>();
        auto const selectedConnections = cnv->getSelectionOfType<Connection>();

        hasObjectSelection = selectedObjects.not_empty();
        hasConnectionSelection = selectedConnections.not_empty();

        hasSelection = hasObjectSelection || hasConnectionSelection;
        isDragging = cnv->dragState.didStartDragging && !cnv->isDraggingLasso && cnv->locked == var(false);
        hasCanvas = true;

        canUndo = cnv->patch.canUndo() && !isDragging;
        canRedo = cnv->patch.canRedo() && !isDragging;

        canZoomOut = cnv && getValue<float>(cnv->zoomScale) > 0.25f;
        canZoomIn = cnv && getValue<float>(cnv->zoomScale) < 3.f;

        locked = getValue<bool>(cnv->locked);
    }

    switch (commandID) {
    case CommandIDs::NewProject: {
        result.setInfo("New patch", "Create a new patch", "General", 0);
        result.addDefaultKeypress(78, ModifierKeys::commandModifier);
        break;
    }
    case CommandIDs::OpenProject: {
        result.setInfo("Open patch...", "Open a patch", "General", 0);
        result.addDefaultKeypress(79, ModifierKeys::commandModifier);
        break;
    }
    case CommandIDs::SaveProject: {
        result.setInfo("Save patch", "Save patch at current location", "General", 0);
        result.addDefaultKeypress(83, ModifierKeys::commandModifier);
        result.setActive(hasCanvas);
        break;
    }
    case CommandIDs::SaveProjectAs: {
        result.setInfo("Save patch as...", "Save patch in chosen location", "General", 0);
        result.addDefaultKeypress(83, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
        result.setActive(hasCanvas);
        break;
    }
    case CommandIDs::CloseTab: {
        result.setInfo("Close tab", "Close currently opened tab", "General", 0);
        result.addDefaultKeypress(87, ModifierKeys::commandModifier);
        result.setActive(hasCanvas || openedDialog);
        break;
    }
    case CommandIDs::Undo: {
        result.setInfo("Undo", "Undo action", "General", 0);
        result.addDefaultKeypress(90, ModifierKeys::commandModifier);
        result.setActive(canUndo);
        break;
    }
    case CommandIDs::Redo: {
        result.setInfo("Redo", "Redo action", "General", 0);
        result.addDefaultKeypress(90, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
        result.setActive(canRedo);
        break;
    }
    case CommandIDs::Lock: {
        result.setInfo("Run mode", "Run Mode", "Edit", 0);
        result.addDefaultKeypress(69, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !isDragging);
        break;
    }
    case CommandIDs::ConnectionPathfind: {
        result.setInfo("Tidy connection", "Find best path for connection", "Edit", 0);
        result.addDefaultKeypress(89, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
        result.setActive(hasCanvas && !isDragging && hasConnectionSelection);
        break;
    }
    case CommandIDs::ConnectionStyle: {
        result.setInfo("Connection style", "Set connection style", "Edit", 0);
        result.addDefaultKeypress(76, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !isDragging && hasConnectionSelection);
        break;
    }
    case CommandIDs::PanDragKey: {
        result.setInfo("Pan drag key", "Pan drag key", "View", ApplicationCommandInfo::dontTriggerAlertSound);
        result.addDefaultKeypress(KeyPress::spaceKey, ModifierKeys::noModifiers);
        result.setActive(hasCanvas && !isDragging);
        break;
    }
    case CommandIDs::ZoomIn: {
        result.setInfo("Zoom in", "Zoom in", "View", 0);
        result.addDefaultKeypress(61, ModifierKeys::commandModifier);
        result.setActive(canZoomIn && !isDragging);
        break;
    }
    case CommandIDs::ZoomOut: {
        result.setInfo("Zoom out", "Zoom out", "View", 0);
        result.addDefaultKeypress(45, ModifierKeys::commandModifier);
        result.setActive(canZoomOut && !isDragging);
        break;
    }
    case CommandIDs::ZoomNormal: {
        result.setInfo("Zoom 100%", "Revert zoom to 100%", "View", 0);
        result.addDefaultKeypress(48, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !isDragging);
        break;
    }
    case CommandIDs::ZoomToFitAll: {
        result.setInfo("Zoom to fit all", "Fit all objects in the viewport", "View", 0);
        result.addDefaultKeypress(41, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
        result.setActive(hasCanvas && !isDragging);
        break;
    }
    case CommandIDs::GoToOrigin: {
        result.setInfo("Go to origin", "Jump to canvas origin", "View", 0);
        result.addDefaultKeypress(57, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !isDragging);
        break;
    }
    case CommandIDs::Copy: {
        result.setInfo("Copy", "Copy", "Edit", 0);
        result.addDefaultKeypress(67, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !locked && hasObjectSelection && !isDragging);
        break;
    }
    case CommandIDs::Cut: {
        result.setInfo("Cut", "Cut selection", "Edit", 0);
        result.addDefaultKeypress(88, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !locked && hasSelection && !isDragging);
        break;
    }
    case CommandIDs::Paste: {
        result.setInfo("Paste", "Paste", "Edit", 0);
        result.addDefaultKeypress(86, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !locked && !isDragging);
        break;
    }
    case CommandIDs::Delete: {
        result.setInfo("Delete", "Delete selection", "Edit", 0);
        result.addDefaultKeypress(KeyPress::backspaceKey, ModifierKeys::noModifiers);
        result.addDefaultKeypress(KeyPress::deleteKey, ModifierKeys::noModifiers);

        result.setActive(hasCanvas && !isDragging && !locked && hasSelection);
        break;
    }
    case CommandIDs::Encapsulate: {
        result.setInfo("Encapsulate", "Encapsulate objects", "Edit", 0);
        result.addDefaultKeypress(69, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
        result.setActive(hasCanvas && !isDragging && !locked && hasSelection);
        break;
    }
    case CommandIDs::Tidy: {
        result.setInfo("Tidy", "Tidy objects", "Edit", 0);
        result.addDefaultKeypress(82, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
        result.setActive(hasCanvas && !isDragging && !locked && hasSelection);
        break;
    }
    case CommandIDs::Triggerize: {
        result.setInfo("Triggerize", "Triggerize objects", "Edit", 0);
        result.addDefaultKeypress(84, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !isDragging && !locked && hasSelection);
        break;
    }
    case CommandIDs::Duplicate: {
        result.setInfo("Duplicate", "Duplicate selection", "Edit", 0);
        result.addDefaultKeypress(68, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !isDragging && !locked && hasSelection);
        break;
    }
    case CommandIDs::CreateConnection: {
        result.setInfo("Create connection", "Create a connection between selected objects", "Edit", 0);
        result.addDefaultKeypress(75, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !isDragging && !locked && hasSelection);
        break;
    }
    case CommandIDs::RemoveConnections: {
        result.setInfo("Remove Connections", "Delete all connections from selection", "Edit", 0);
        result.addDefaultKeypress(75, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
        result.setActive(hasCanvas && !isDragging && !locked && hasSelection);
        break;
    }
    case CommandIDs::SelectAll: {
        result.setInfo("Select all", "Select all objects and connections", "Edit", 0);
        result.addDefaultKeypress(65, ModifierKeys::commandModifier);
        result.setActive(hasCanvas && !isDragging && !locked);
        break;
    }
    case CommandIDs::ShowBrowser: {
        result.setInfo("Show Browser", "Open documentation browser panel", "View", 0);
        result.addDefaultKeypress(66, ModifierKeys::commandModifier);
        result.setActive(true);
        break;
    }
    case CommandIDs::ToggleLeftSidebar: {
        result.setInfo("Toggle Left Sidebar", "Show or hide the left sidebar", "View", 0);
        result.addDefaultKeypress(91, ModifierKeys::commandModifier);
        result.setActive(true);
        break;
    }
    case CommandIDs::ToggleRightSidebar: {
        result.setInfo("Toggle Right Sidebar", "Show or hide the right sidebar", "View", 0);
        result.addDefaultKeypress(93, ModifierKeys::commandModifier);
        result.setActive(true);
        break;
    }
    case CommandIDs::Search: {
        result.setInfo("Search Current Patch", "Search for objects in current patch", "View", 0);
        result.addDefaultKeypress(70, ModifierKeys::commandModifier);
        result.setActive(true);
        break;
    }
    case CommandIDs::NextTab: {
        result.setInfo("Next Tab", "Show the next tab", "View", 0);
        result.setActive(true);
#if JUCE_MAC
        result.addDefaultKeypress(125, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
#else
        result.addDefaultKeypress(KeyPress::pageDownKey, ModifierKeys::commandModifier);
#endif

        break;
    }
    case CommandIDs::PreviousTab: {
        result.setInfo("Previous Tab", "Show the previous tab", "View", 0);
        result.setActive(true);
#if JUCE_MAC
        result.addDefaultKeypress(123, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
#else
        result.addDefaultKeypress(KeyPress::pageUpKey, ModifierKeys::commandModifier);
#endif
        break;
    }
    case CommandIDs::ToggleSnapping: {
        result.setInfo("Toggle Snapping", "Toggle object snapping", "Edit", 0);
        result.addDefaultKeypress(103, ModifierKeys::commandModifier);
        result.setActive(true);
        break;
    }
    case CommandIDs::ClearConsole: {
        result.setInfo("Clear Console", "Clear the console", "Edit", 0);
        result.addDefaultKeypress(76, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
        result.setActive(true);
        break;
    }
    case CommandIDs::ShowSettings: {
        result.setInfo("Open Settings", "Open settings panel", "View", 0);
        result.addDefaultKeypress(44, ModifierKeys::commandModifier); // Cmd + , to open settings
        result.setActive(true);
        break;
    }
    case CommandIDs::ShowReference: {
        result.setInfo("Open Reference", "Open reference panel", "View", 0);
        result.addDefaultKeypress(KeyPress::F1Key, ModifierKeys::noModifiers); // f1 to open reference

        if (auto* cnv = getCurrentCanvas()) {
            auto selection = cnv->getSelectionOfType<Object>();
            bool const enabled = selection.size() == 1 && !selection[0]->getType().isEmpty();
            result.setActive(enabled);
        } else {
            result.setActive(false);
        }
        break;
    }
    case CommandIDs::ShowHelp: {
        result.setInfo("Open Help", "Open help file", "View", 0);
        result.addDefaultKeypress(KeyPress::F2Key, ModifierKeys::noModifiers); // f1 to open reference

        if (auto* cnv = getCurrentCanvas()) {
            auto selection = cnv->getSelectionOfType<Object>();
            bool const enabled = selection.size() == 1 && !selection[0]->getType().isEmpty();
            result.setActive(enabled);
        } else {
            result.setActive(false);
        }
        break;
    }
    case CommandIDs::OpenObjectBrowser: {
        result.setInfo("Open Object Browser", "Open object browser dialog", "View", 0);
        result.addDefaultKeypress(63, ModifierKeys::shiftModifier); // shift + ? to open object browser
        result.setActive(true);
        break;
    }
    case CommandIDs::ToggleDSP: {
        result.setInfo("Toggle DSP", "Enables or disables audio DSP", "Edit", 0);
        result.addDefaultKeypress(46, ModifierKeys::commandModifier); // cmd + . to toggle DSP
        result.setActive(true);
        break;
    }
    case CommandIDs::TogglePresentationMode: {
        result.setInfo("Presentation Mode", "Toggle presentation mode", "Edit", 0);
        result.addDefaultKeypress(80, ModifierKeys::commandModifier); // cmd + p to toggle presentation mode
        result.setActive(true);
        break;
    }
    case CommandIDs::TogglePluginMode: {
        result.setInfo("Plugin mode", "Toggle plugin mode", "Edit", 0);
        result.addDefaultKeypress(80, ModifierKeys::commandModifier | ModifierKeys::shiftModifier); // cmd + shift + p to toggle plugin mode
        result.setActive(true);
        break;
    }
    case CommandIDs::Compile: {
        result.setInfo("Compile...", "Open Heavy export dialog", "General", 0);
        result.addDefaultKeypress(67, ModifierKeys::commandModifier | ModifierKeys::shiftModifier);
        result.setActive(true);
        break;
    }
    default:
        break;
    }

    if (commandID >= ObjectIDs::NewObject) {
        static constexpr auto cmdMod = ModifierKeys::commandModifier;
        static constexpr auto shiftMod = ModifierKeys::shiftModifier;

        UnorderedMap<ObjectIDs, std::pair<int, int>> defaultShortcuts;

        switch (keyboardLayout) {
        case OSUtils::KeyboardLayout::QWERTY:
            defaultShortcuts = {
                { NewObject, { 49, cmdMod } },
                { NewComment, { 53, cmdMod } },
                { NewBang, { 66, cmdMod | shiftMod } },
                { NewMessage, { 50, cmdMod } },
                { NewToggle, { 84, cmdMod | shiftMod } },
                { NewNumbox, { 78, cmdMod | shiftMod } },
                { NewVerticalSlider, { 86, cmdMod | shiftMod } },
                { NewHorizontalSlider, { 74, cmdMod | shiftMod } },
                { NewVerticalRadio, { 68, cmdMod | shiftMod } },
                { NewHorizontalRadio, { 73, cmdMod | shiftMod } },
                { NewFloatAtom, { 51, cmdMod } },
                { NewListAtom, { 52, cmdMod } },
                { NewArray, { 65, cmdMod | shiftMod } },
                { NewGraphOnParent, { 71, cmdMod | shiftMod } },
                { NewCanvas, { 67, cmdMod | shiftMod } },
                { NewVUMeter, { 85, cmdMod | shiftMod } }
            };
            break;
        case OSUtils::KeyboardLayout::AZERTY:
            defaultShortcuts = {
                { NewObject, { 38, cmdMod } },
                { NewComment, { 40, cmdMod } },
                { NewBang, { 66, cmdMod | shiftMod } },
                { NewMessage, { 233, cmdMod } },
                { NewToggle, { 84, cmdMod | shiftMod } },
                { NewNumbox, { 73, cmdMod | shiftMod } },
                { NewVerticalSlider, { 86, cmdMod | shiftMod } },
                { NewHorizontalSlider, { 74, cmdMod | shiftMod } },
                { NewVerticalRadio, { 68, cmdMod | shiftMod } },
                { NewHorizontalRadio, { 73, cmdMod | shiftMod } },
                { NewFloatAtom, { 34, cmdMod } },
                { NewListAtom, { 39, cmdMod } },
                { NewArray, { 65, cmdMod | shiftMod } },
                { NewGraphOnParent, { 71, cmdMod | shiftMod } },
                { NewCanvas, { 67, cmdMod | shiftMod } },
                { NewVUMeter, { 85, cmdMod | shiftMod } }
            };
            break;

        default:
            break;
        }

        auto name = objectNames.at(static_cast<ObjectIDs>(commandID));

        if (name.isEmpty())
            name = "object";

        result.setInfo("New " + name, "Create new " + name, "Objects", 0);
        result.setActive(openedDialog == nullptr && hasCanvas && !isDragging && !locked);

        if (defaultShortcuts.count(static_cast<ObjectIDs>(commandID))) {
            auto [key, mods] = defaultShortcuts.at(static_cast<ObjectIDs>(commandID));
            result.addDefaultKeypress(key, mods);
        }
    }

    if (pluginMode && commandID != TogglePluginMode) {
        result.setActive(false); // Disable all shortcuts in pluginmode
    }
}

bool PluginEditor::perform(InvocationInfo const& info)
{
    switch (info.commandID) {
    case StandardApplicationCommandIDs::quit: {
        if (ProjectInfo::isStandalone) {
            quit(true);
            return true;
        }

        return false;
    }
    case CommandIDs::NewProject: {
        tabComponent.newPatch();
        return true;
    }
    case CommandIDs::OpenProject: {
        tabComponent.openPatch();
        return true;
    }
    case CommandIDs::ShowBrowser: {
        auto* s = getSidebarForPanel(Sidebar::DocPanel);
        if (s)
            s->showPanel(s->isShowingBrowser() ? Sidebar::ConsolePanel : Sidebar::DocPanel);
        return true;
    }
    case CommandIDs::ToggleLeftSidebar: {
        if (leftSidebar)
            leftSidebar->showSidebar(leftSidebar->isHidden());
        return true;
    }
    case CommandIDs::ToggleRightSidebar: {
        if (rightSidebar)
            rightSidebar->showSidebar(rightSidebar->isHidden());
        return true;
    }
    case CommandIDs::Search: {
        if (auto* s = getSidebarForPanel(Sidebar::PatchSearchPanel))
            s->showPanel(Sidebar::PatchSearchPanel);
        return true;
    }
    case CommandIDs::ClearConsole: {
        if (auto* s = getSidebarForPanel(Sidebar::ConsolePanel))
            s->clearConsole();
        return true;
    }
    case CommandIDs::ToggleSnapping: {
        auto const value = SettingsFile::getInstance()->getProperty<int>("grid_enabled");
        SettingsFile::getInstance()->setProperty("grid_enabled", !value);

        return true;
    }
    case CommandIDs::ShowSettings: {
        if (openedDialog) {
            openedDialog.reset(nullptr);
        } else {
            Dialogs::showSettingsDialog(this);
        }

        return true;
    }
    case CommandIDs::CloseTab: {
        if (openedDialog) {
            openedDialog.reset(nullptr);
            return true;
        }

        if (auto* cnv = getCurrentCanvas()) {
            MessageManager::callAsync([this, cnv = SafePointer(cnv)]() mutable {
                if (cnv && cnv->patch.isDirty()) {
                    Dialogs::showAskToSaveDialog(
                        &openedDialog, this, cnv->patch.getTitle(),
                        [this, cnv](int const result) mutable {
                            if (!cnv)
                                return;
                            if (result == 2)
                                cnv->save([this, cnv]() mutable { tabComponent.closeTab(cnv); });
                            else if (result == 1)
                                tabComponent.closeTab(cnv);
                        },
                        0, true);
                } else {
                    tabComponent.closeTab(cnv);
                }
            });
            return true;
        }

        return false;
    }
    default:
        break;
    }

    auto* cnv = getCurrentCanvas();

    if (!cnv)
        return false;

    switch (info.commandID) {
    case CommandIDs::SaveProject: {
        cnv->save();
        return true;
    }
    case CommandIDs::SaveProjectAs: {
        cnv->saveAs();
        return true;
    }
    case CommandIDs::Copy: {
        cnv = getCurrentCanvas();
        cnv->copySelection();
        return true;
    }
    case CommandIDs::Paste: {
        cnv = getCurrentCanvas();
        cnv->pasteSelection();
        return true;
    }
    case CommandIDs::Cut: {
        cnv = getCurrentCanvas();
        cnv->cancelConnectionCreation();
        cnv->copySelection();
        cnv->removeSelection();
        return true;
    }
    case CommandIDs::Delete: {
        cnv = getCurrentCanvas();
        cnv->cancelConnectionCreation();
        cnv->removeSelection();
        return true;
    }
    case CommandIDs::Duplicate: {
        cnv = getCurrentCanvas();
        cnv->duplicateSelection();
        return true;
    }
    case CommandIDs::Encapsulate: {
        cnv = getCurrentCanvas();
        cnv->encapsulateSelection();
        return true;
    }
    case CommandIDs::Tidy: {
        cnv = getCurrentCanvas();
        cnv->tidySelection();
        return true;
    }
    case CommandIDs::Triggerize: {
        cnv = getCurrentCanvas();
        cnv->triggerizeSelection();
        return true;
    }
    case CommandIDs::CreateConnection: {
        cnv = getCurrentCanvas();
        cnv->connectSelection();
        return true;
    }
    case CommandIDs::RemoveConnections: {
        cnv = getCurrentCanvas();
        cnv->removeSelectedConnections();
        return true;
    }
    case CommandIDs::SelectAll: {
        cnv = getCurrentCanvas();
        for (auto* object : cnv->objects) {
            cnv->setSelected(object, true, false);
        }
        for (auto* con : cnv->connections) {
            cnv->setSelected(con, true, false);
        }
        updateCommandStatus();
        cnv->updateSidebarSelection();
        return true;
    }
    case CommandIDs::Lock: {
        cnv->locked = !getValue<bool>(cnv->locked);
        cnv->presentationMode = false;
        return true;
    }
    case CommandIDs::ConnectionStyle: {
        bool noneSegmented = true;
        for (auto const* con : cnv->getSelectionOfType<Connection>()) {
            if (con->isSegmented())
                noneSegmented = false;
        }

        for (auto* con : cnv->getSelectionOfType<Connection>()) {
            con->setSegmented(noneSegmented);
        }

        return true;
    }
    case CommandIDs::ConnectionPathfind: {
        cnv = getCurrentCanvas();
        cnv->patch.startUndoSequence("ConnectionPathFind");

        for (auto* con : cnv->getSelectionOfType<Connection>()) {
            con->applyBestPath();
        }

        cnv->patch.endUndoSequence("ConnectionPathFind");
        return true;
    }
    case CommandIDs::ZoomIn: {
        auto current = getValue<float>(getCurrentCanvas()->zoomScale);
        auto factor = 1.25f;
        if (current >= 2.0f)
            factor = 1.5f;
        if (current <= 0.5f)
            factor = 2.0f;
        auto newScale = std::clamp(std::round(current * factor * 4.0f) / 4.0f, 0.25f, 3.0f);
        cnv->viewport->magnify(newScale);
        return true;
    }
    case CommandIDs::ZoomOut: {
        auto current = getValue<float>(getCurrentCanvas()->zoomScale);
        auto factor = 0.8f;
        if (current >= 2.0f)
            factor = 0.7f;
        if (current <= 0.5f)
            factor = 0.5f;
        auto newScale = std::clamp(std::round(current * factor * 4.0f) / 4.0f, 0.25f, 3.0f);
        cnv->viewport->magnify(newScale);
        return true;
    }
    case CommandIDs::ZoomNormal: {
        cnv->viewport->magnify(1.0f);
        return true;
    }
    case CommandIDs::ZoomToFitAll: {
        cnv = getCurrentCanvas();
        cnv->zoomToFitAll();
        return true;
    }
    case CommandIDs::GoToOrigin: {
        cnv = getCurrentCanvas();
        cnv->jumpToOrigin();
        return true;
    }
    case CommandIDs::PanDragKey: {
        return true;
    }
    case CommandIDs::Undo: {
        cnv->undo();
        return true;
    }
    case CommandIDs::Redo: {
        cnv->redo();
        return true;
    }
    case CommandIDs::NextTab: {
        tabComponent.nextTab();
        return true;
    }
    case CommandIDs::PreviousTab: {
        tabComponent.previousTab();
        return true;
    }
    case CommandIDs::ShowReference: {
        if (auto* cnv = getCurrentCanvas()) {
            auto selection = cnv->getSelectionOfType<Object>();
            if (selection.size() != 1 || selection[0]->getType().isEmpty()) {
                return false;
            }

            Dialogs::showObjectReferenceDialog(&openedDialog, this, selection[0]->getType().toString());

            return true;
        }

        return false;
    }
    case CommandIDs::ShowHelp: {
        if (auto* cnv = getCurrentCanvas()) {
            auto selection = cnv->getSelectionOfType<Object>();
            if (selection.size() != 1 || selection[0]->getType().isEmpty()) {
                return false;
            }
            selection[0]->openHelpPatch();
            return true;
        }

        return false;
    }
    case CommandIDs::OpenObjectBrowser: {
        Dialogs::showObjectBrowserDialog(&openedDialog, this);
        return true;
    }
    case CommandIDs::ToggleDSP: {
        if (pd_getdspstate()) {
            pd->releaseDSP();
        } else {
            pd->startDSP();
        }

        return true;
    }
    case CommandIDs::TogglePresentationMode: {
        if (auto* cnv = getCurrentCanvas()) {
            if (getValue<bool>(cnv->presentationMode)) {
                cnv->locked = false;
                cnv->presentationMode = false;
            } else {
                cnv->locked = true;
                cnv->presentationMode = true;
            }
        }
        return true;
    }
    case CommandIDs::TogglePluginMode: {
        if (isInPluginMode()) {
            pluginMode->closePluginMode();
        } else {
            getTabComponent().openInPluginMode(getCurrentCanvas()->refCountedPatch);
        }
        return true;
    }
    case CommandIDs::Compile: {
        Dialogs::showHeavyExportDialog(&openedDialog, this);
        return true;
    }
    default: {
        cnv = getCurrentCanvas();
        if (!cnv->viewport)
            return false;

        // This should close any opened editors before creating a new object
        cnv->grabKeyboardFocus();

        auto const viewArea = cnv->viewport->getViewArea().getSmallestIntegerContainer();
        auto lastPosition = cnv->getMouseXYRelative() - Point<int>(Object::margin, Object::margin);
        if (!viewArea.contains(lastPosition))
            lastPosition = viewArea.getCentre();

        auto const ID = static_cast<ObjectIDs>(info.commandID);

        if (objectNames.count(ID)) {
            if (cnv->getSelectionOfType<Object>().size() == 1) {
                // if 1 object is selected, create new object beneath selected
                auto const obj = cnv->getSelectionOfType<Object>()[0];
                obj->hideEditor(); // If it's still open, it might overwrite lastSelectedObject
                cnv->lastSelectedObject = obj;
                if (obj) {
                    auto pos = Point<int>(
                        // place beneath object + Object::margin
                        obj->getX() + Object::margin,
                        obj->getY() + obj->getHeight());
                    cnv->objects.add(cnv, objectNames.at(ID), pos);
                }
            } else if (cnv->getSelectionOfType<Object>().size() == 0 && cnv->getSelectionOfType<Connection>().size() == 1) { // Autopatching: insert object in connection. Should document this better!
                // if 1 connection is selected, create new object in the middle of connection
                cnv->patch.startUndoSequence("ObjectInConnection");
                cnv->lastSelectedConnection = cnv->getSelectionOfType<Connection>().front();
                auto outobj = cnv->getSelectionOfType<Connection>().front()->outobj;
                auto pos = Point<int>(
                    // place beneath outlet object + Object::margin
                    cnv->lastSelectedConnection->getX() + cnv->lastSelectedConnection->Component::getWidth() / 2 - 12,
                    cnv->lastSelectedConnection->getY() + cnv->lastSelectedConnection->Component::getHeight() / 2 - 12);
                cnv->objects.add(cnv, objectNames.at(ID), pos);
                cnv->patch.endUndoSequence("ObjectInConnection");
            } else {
                // if 0 or several objects are selected, create new object at mouse position
                cnv->objects.add(cnv, objectNames.at(ID), lastPosition);

                if (auto* obj = cnv->objects.back()) {
                    cnv->objectGrid.positionNewObject(obj, lastPosition - cnv->canvasOrigin);
                    obj->moved();
                }
            }
            cnv->deselectAll();
            if (auto* obj = cnv->objects.back())
                cnv->setSelected(obj, true); // Select newly created object

            return true;
        }

        return false;
    }
    }
}

bool PluginEditor::wantsRoundedCorners() const
{
    if (!ProjectInfo::isStandalone)
        return false;

    // Since this is called in a paint routine, use reinterpret_cast instead of dynamic_cast for efficiency
    // For the standalone, the top-level component should always be DocumentWindow derived!
    if (auto const* window = reinterpret_cast<PlugDataWindow*>(getTopLevelComponent())) {
        return !window->useNativeTitlebar() && !window->isMaximisedOrTiled() && ProjectInfo::canUseSemiTransparentWindows();
    }
    return true;
}

// At the top-level, always catch all keypresses
// This makes sure you can't accidentally do a DAW keyboard shortcut with plugdata open
// Since objects like "keyname" need to be able to respond to any key as well,
// it would be annoying to hear the bloop sound for every key that isn't a valid command
bool PluginEditor::keyPressed(KeyPress const& key)
{
    if (!getCurrentCanvas())
        return false;
    if (isInPluginMode())
        pd->keyHandler.sendKeyPress(key);

    // Claim tab keys on canvas to prevent cycling selection
    // The user might want to catch the tab key with an object, this behaviour just gets in the way
    // We do still want to allow tab cycling on other components, so if canvas doesn't have focus, don't grab the tab key
    return getCurrentCanvas()->hasKeyboardFocus(true) || (key.getKeyCode() != KeyPress::tabKey && key.getKeyCode() != KeyPress::spaceKey);
}

void PluginEditor::parentHierarchyChanged()
{
    if (isShowing() || isOnDesktop())
        grabKeyboardFocus();
}

void PluginEditor::broughtToFront()
{
    if (isShowing() || isOnDesktop())
        grabKeyboardFocus();

    if (openedDialog)
        openedDialog->toFront(true);
}

void PluginEditor::timerCallback()
{
    pd->flushMessageQueue();
}

void PluginEditor::lookAndFeelChanged()
{
    ObjectThemeManager::get()->updateTheme(pd, getThemeColours(*this));
}

void PluginEditor::commandKeyChanged(bool const isHeld)
{
    if (auto const* cnv = getCurrentCanvas()) {
        if (!getValue<bool>(cnv->presentationMode)) {
            statusbar->setEditButtonState(isHeld || getValue<bool>(cnv->locked));
        }
    }
}

void PluginEditor::quit(bool const askToSave)
{
    jassert(ProjectInfo::isStandalone);

    if (askToSave) {
        auto* window = dynamic_cast<DocumentWindow*>(getTopLevelComponent());
        window->closeButtonPressed();
    } else {
        nvgSurface.detachContext();
        JUCEApplication::quit();
    }
}

// Finds an object, then centres and selects it, to indicate it's the target of a search action
// If you set "openNewTabIfNeeded" to true, it will open a new tab if the object you're trying to highlight is not currently visible
// Returns true if successful. If "openNewTabIfNeeded" it should always return true as long as target is valid
Object* PluginEditor::highlightSearchTarget(void* target, bool const openNewTabIfNeeded)
{
    std::function<t_glist*(t_glist*, void*)> findSearchTargetRecursively;
    findSearchTargetRecursively = [&findSearchTargetRecursively](t_glist* glist, void* target) -> t_glist* {
        for (auto* y = glist->gl_list; y; y = y->g_next) {
            if (pd_class(&y->g_pd) == canvas_class) {
                if (auto* subpatch = findSearchTargetRecursively(reinterpret_cast<t_glist*>(y), target)) {
                    return subpatch;
                }
            }
            if (y == target) {
                return glist;
            }
        }

        return nullptr;
    };

    pd->lockAudioThread();

    t_glist* targetCanvas = nullptr;
    for (auto* glist = pd_getcanvaslist(); glist; glist = glist->gl_next) {
        if (auto* found = findSearchTargetRecursively(glist, target)) {
            targetCanvas = found;
            break;
        }
    }

    pd->unlockAudioThread();

    if (!targetCanvas) {
        return nullptr;
    }

    Object* found = nullptr;
    Canvas* cnv = nullptr;

    for (auto* openCanvas : getCanvases()) {
        if (openCanvas->patch.getRawPointer() == targetCanvas) {
            for (auto* object : openCanvas->objects) {
                if (object->getPointer() == target) {
                    found = object;
                    cnv = openCanvas;
                    break;
                }
            }
        }
    }

    if (cnv) {
        if (cnv != getCurrentCanvas()) {
            // Switch to the existing canvas if it's not already the current one
            tabComponent.showTab(cnv);
        }
        // Do nothing, the current canvas is already active
    } else if (openNewTabIfNeeded) {
        pd::Patch::Ptr const patch = new pd::Patch(pd::WeakReference(targetCanvas, pd), pd, false);
        if (auto p = patch->getPointer(); p && canvas_isabstraction(p.get()))
            patch->setCurrentFile(URL(patch->getPatchFile()));
        cnv = tabComponent.openPatch(patch);

        for (auto* object : cnv->objects) {
            if (object->getPointer() == target) {
                found = object;
                break;
            }
        }
    }

    if (cnv && found) {
        cnv->deselectAll(false);
        cnv->setSelected(found, true, true, false);

        auto* viewport = cnv->viewport.get();

        if (!viewport) {
            return nullptr;
        }

        auto calculateDimensionsAndProcess = [_cnv = Component::SafePointer<Canvas>(cnv), _found = Component::SafePointer<Object>(found)] {
            auto* cnv = _cnv.getComponent();
            auto* found = _found.getComponent();
            if (!cnv || !found)
                return;

            auto* viewport = cnv->viewport.get();
            if (!viewport)
                return;

            auto const scale = getValue<float>(cnv->zoomScale);

            if (!viewport->getBoundsInParent().contains(found->getBounds())) {
                // Get the bounds of the found component relative to the viewport's content component
                auto const extraMargin = 10 / scale;
                auto const foundBounds = found->getBounds().expanded(extraMargin, extraMargin) * scale;

                // Get the current view position of the viewport
                auto viewPos = viewport->getViewPosition();

                // Adjust the x-position to make the found component fully visible
                if (foundBounds.getX() < viewPos.x) {
                    viewPos.x = foundBounds.getX(); // Align left if found is off the left edge
                } else if (foundBounds.getRight() > viewPos.x + viewport->getWidth()) {
                    viewPos.x = foundBounds.getRight() - viewport->getWidth(); // Align right if off right edge
                }

                // Adjust the y-position to make the found component fully visible
                if (foundBounds.getY() < viewPos.y) {
                    viewPos.y = foundBounds.getY(); // Align top if found is off the top edge
                } else if (foundBounds.getBottom() > viewPos.y + viewport->getHeight()) {
                    viewPos.y = foundBounds.getBottom() - viewport->getHeight(); // Align bottom if off bottom edge
                }

                // Set the new view position so the found component is visible within the viewport
                cnv->activateCanvasSearchHighlight(viewPos, found);
            }
        };

        if (viewport->getBoundsInParent().isEmpty())
            MessageManager::callAsync(calculateDimensionsAndProcess);
        else
            calculateDimensionsAndProcess();

        return found;
    }
    return nullptr;
}
