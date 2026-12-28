#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "Canvas.h"
#include "Sidebar/Sidebar.h"
#include "Dialogs/Dialogs.h"
#include "Utility/Autosave.h"
#include "Components/TouchPopupMenu.h"
#include "NVGSurface.h"
#include "PluginMode.h"
#include "Standalone/PlugDataWindow.h"

class TabComponent::TabBarButtonComponent final : public Component {

    class TabDragConstrainer final : public ComponentBoundsConstrainer {
    public:
        explicit TabDragConstrainer(TabComponent* parent)
            : parent(parent)
        {
        }
        void checkBounds(Rectangle<int>& bounds, Rectangle<int> const&, Rectangle<int> const& limits, bool, bool, bool, bool) override
        {
            bounds = bounds.withPosition(std::clamp(bounds.getX(), 0, parent->getWidth() - bounds.getWidth()), 0);
        }

    private:
        TabComponent* parent;
    };

    class CloseTabButton final : public SmallIconButton {

        using SmallIconButton::SmallIconButton;

        void paint(Graphics& g) override
        {
            auto const& colours = getThemeColours(*this);

            // Rounded hover background behind the close icon
            if (isMouseOver() && isEnabled()) {
                g.setColour(colours.toolbarTextColour.withAlpha(0.14f));
                g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1.0f), Corners::defaultCornerRadius);
            }

            Colour colour;
            if (!isEnabled()) {
                colour = Colours::grey;
            } else if (getToggleState()) {
                colour = colours.toolbarActiveColour;
            } else if (isMouseOver()) {
                colour = colours.toolbarTextColour;
            } else {
                colour = colours.toolbarTextColour.withAlpha(0.7f);
            }

            Fonts::drawIcon(g, getButtonText(), getLocalBounds(), colour, 11);
        }
    };

public:
    TabBarButtonComponent(Canvas* cnv, TabComponent* parent)
        : cnv(cnv)
        , parent(parent)
        , tabDragConstrainer(parent)
    {
        closeButton.onClick = [cnv = SafePointer(cnv), parent] {
            if (cnv)
                parent->askToCloseTab(cnv);
        };
        closeButton.addMouseListener(this, false);
        closeButton.setSize(28, 28);
        addAndMakeVisible(closeButton);
        setRepaintsOnMouseActivity(true);

        updater.addAnimator(tabAnimator);
    }

    // Tabs are sized to their content, but shrink to fill the bar once it runs out of space
    int getIdealWidth() const
    {
        if (!cnv)
            return 104;
        auto const font = Fonts::getDefaultFont(14.0f);
        int const textWidth = static_cast<int>(std::ceil(Fonts::getStringWidth(cnv->patch.getTitle(), font)));
        // equal side reserves for the dot / close button + text + pill padding
        return jlimit(104, 248, textWidth + 60);
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        auto const mouseOver = isMouseOver();
        auto const active = isActive();

        // Only the active tab gets a solid pill; inactive tabs get a subtle hover fill
        auto const pill = getLocalBounds().toFloat().reduced(3.0f);
        if (active) {
            // Subtle shadow to lift the active pill off the bar
            StackShadow::drawShadowForRect(g, pill.toNearestInt(), Corners::defaultCornerRadius, StackShadow::Control);
            g.setColour(colours.activeTabBackgroundColour);
            g.fillRoundedRectangle(pill, Corners::defaultCornerRadius);
        } else if (mouseOver) {
            g.setColour(colours.activeTabBackgroundColour.interpolatedWith(colours.toolbarBackgroundColour, 0.5f));
            g.fillRoundedRectangle(pill, Corners::defaultCornerRadius);
        }

        if (!cnv)
            return;

        auto content = getLocalBounds().reduced(4, 1).toFloat();
        constexpr float sideReserve = 22.0f;

        // Unsaved-changes indicator on the left
        if (cnv->patch.isDirty()) {
            constexpr float dotSize = 6.0f;
            g.setColour(colours.dataColour);
            g.fillEllipse(content.getX() + 8.0f, content.getCentreY() - dotSize * 0.5f, dotSize, dotSize);
        }

        g.setColour(active ? colours.toolbarTextColour : colours.toolbarTextColour.withAlpha(0.65f));
        g.setFont(Fonts::getDefaultFont(14.0f));
        g.drawText(cnv->patch.getTitle(), content.reduced(sideReserve, 0), Justification::centred, false);
    }

    void resized() override
    {
        closeButton.setBounds(getLocalBounds().reduced(4, 1).removeFromRight(22).withSizeKeepingCentre(20, 20).translated(-1, 1));
    }

    // Transparent room around the drag image for its Popup shadow
    static constexpr int dragImageMargin = 22;

    ScaledImage generateTabBarButtonImage() const
    {
        auto const& colours = getThemeColours(*this);

        if (!cnv)
            return { };

        constexpr auto scale = 2.0f;
        // we calculate the best size for the tab DnD image
        auto const text = cnv->patch.getTitle();
        Font const font(Fonts::getDefaultFont());
        auto const length = Fonts::getStringWidth(text, font) + 32;
        constexpr auto boundsOffset = dragImageMargin;

        // we need to expand the bounds, but reset the position to top left
        // then we offset the mouse drag by the same amount
        // this is to allow area for the shadow to render correctly
        auto const textBounds = Rectangle<int>(0, 0, length, 28);
        auto const bounds = textBounds.expanded(boundsOffset).withZeroOrigin();
        auto const image = Image(Image::PixelFormat::ARGB, bounds.getWidth() * scale, bounds.getHeight() * scale, true);
        auto g = Graphics(image);
        g.addTransform(AffineTransform::scale(scale));

        auto const pill = textBounds.withPosition(boundsOffset, boundsOffset).reduced(2);
        StackShadow::drawShadowForRect(g, pill, Corners::defaultCornerRadius, StackShadow::Popup);

        g.setColour(colours.activeTabBackgroundColour);
        g.fillRoundedRectangle(pill.toFloat(), Corners::defaultCornerRadius);

        g.setColour(colours.toolbarTextColour);

        g.setFont(font);
        g.drawText(text, pill, Justification::centred, false);

        return { image, scale };
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (e.mods.isPopupMenu() && cnv) {
            PopupMenu tabMenu;

            bool const canReveal = cnv->patch.getCurrentFile().existsAsFile();

            tabMenu.addItem(PlatformStrings::getBrowserTip(), canReveal, false, [this] {
                cnv->patch.getCurrentFile().revealToUser();
            });

            tabMenu.addSeparator();

            PopupMenu parentPatchMenu;

            if (auto patch = cnv->patch.getPointer()) {
                auto* parentPatch = patch.get();
                while ((parentPatch = parentPatch->gl_owner)) {
                    parentPatchMenu.addItem(String::fromUTF8(parentPatch->gl_name->s_name), [this, parentPatch] {
                        auto* pdInstance = dynamic_cast<pd::Instance*>(parent->pd);
                        parent->openPatch(new pd::Patch(pd::WeakReference(parentPatch, pdInstance), pdInstance, false));
                    });
                }
            }

            tabMenu.addSubMenu("Parent patches", parentPatchMenu, parentPatchMenu.getNumItems());

            tabMenu.addSeparator();

            auto const splitIndex = parent->splits[1] && parent->tabbars[1].contains(this);
            auto const canSplitTab = parent->splits[1] || parent->tabbars[splitIndex].size() > 1;
            tabMenu.addItem("Split left", canSplitTab, false, [this] {
                parent->moveToLeftSplit(this);
                parent->closeEmptySplits();
                parent->saveTabPositions();
            });
            tabMenu.addItem("Split right", canSplitTab, false, [this] {
                parent->moveToRightSplit(this);
                parent->closeEmptySplits();
                parent->saveTabPositions();
            });

            tabMenu.addSeparator();

            auto closeItem = PopupMenu::Item("Close patch").setAction([parent = parent, cnv = cnv] {
                if (cnv)
                    parent->askToCloseTab(cnv);
            });
            closeItem.shortcutKeyDescription = parent->editor->commandManager.getKeyMappings()->getKeyPressesAssignedToCommand(CommandIDs::CloseTab).getFirst().getTextDescriptionWithIcons();
            tabMenu.addItem(std::move(closeItem));

            tabMenu.addItem("Close all other patches", true, false, [this] {
                parent->closeAllTabs(false, cnv);
            });

            tabMenu.addItem("Close all patches", true, false, [this] {
                parent->closeAllTabs(false);
            });

            // Show the popup menu at the mouse position
            auto const position = e.getScreenPosition();
            tabMenu.showMenuAsync(PopupMenu::Options().withMinimumWidth(150).withMaximumNumColumns(1).withTargetComponent(this).withTargetScreenArea(Rectangle<int>(position, position.translated(1, 1))));
        } else if (cnv && e.originalComponent == this) {
            toFront(false);
            parent->showTab(cnv, parent->tabbars[1].contains(this));
            dragger.startDraggingComponent(this, e);
        }
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (e.getDistanceFromDragStart() > 10 && !isDragging) {
            isDragging = true;
            auto const dragContainer = DragAndDropContainer::findParentDragContainerFor(this);

            tabImage = generateTabBarButtonImage();
            var description = var(new DynamicObject());
            description.getDynamicObject()->setProperty("dropped", false);

            // Line the image's pill (inset by the margin + 2) up with the tab's own pill (inset by 3)
            auto const imageOffset = -e.getMouseDownPosition() - Point<int>(dragImageMargin - 1, dragImageMargin - 1);
            dragContainer->startDragging(description, this, tabImage, true, &imageOffset);
        } else if (parent->draggingOverTabbar) {
            dragger.dragComponent(this, e, &tabDragConstrainer);
        }
    }

    void mouseUp(MouseEvent const& e) override
    {
        isDragging = false;
        setVisible(true);
        parent->resized(); // call resized so the dropped tab will animate into its correct position
    }

    bool isActive() const
    {
        return cnv && (parent->splits[0] == cnv || parent->splits[1] == cnv);
    }

    void animate(Rectangle<int> targetBounds)
    {
        animationStartBounds = getBounds();
        animationEndBounds = targetBounds;
        tabAnimator.complete();
        tabAnimator.start();
    }

    // close button, etc.
    SafePointer<Canvas> cnv;
    TabComponent* parent;
    ScaledImage tabImage;
    ComponentDragger dragger;
    TabDragConstrainer tabDragConstrainer;

    CloseTabButton closeButton = CloseTabButton(Icons::Clear);
    bool isDragging : 1 = false;

    Rectangle<int> animationStartBounds, animationEndBounds;
    VBlankAnimatorUpdater updater { this };
    Animator tabAnimator = ValueAnimatorBuilder { }
                               .withEasing(Easings::createEaseInOut())
                               .withDurationMs(220)
                               .withValueChangedCallback([this](float v) {
                                   auto start = std::make_tuple(animationStartBounds.getX(), animationStartBounds.getY(), animationStartBounds.getWidth(), animationStartBounds.getHeight());
                                   auto end = std::make_tuple(animationEndBounds.getX(), animationEndBounds.getY(), animationEndBounds.getWidth(), animationEndBounds.getHeight());
                                   auto const [x, y, w, h] = makeAnimationLimits(start, end).lerp(v);
                                   setBounds(x, y, w, h);
                               })
                               .build();
};

class TabComponent::NewTabButton final : public Component {
public:
    NewTabButton()
    {
        addAndMakeVisible(button);
        updater.addAnimator(animator);
    }

    void resized() override
    {
        button.setBounds(getLocalBounds());
    }

    void updateBounds(Rectangle<int> const targetBounds, bool animate)
    {
        if(!animate)
        {
            animator.complete();
            setBounds(targetBounds);
        }

        animationStartBounds = getBounds();
        animationEndBounds = targetBounds;
        animator.complete();
        animator.start();
    }

    MainToolbarButton button = MainToolbarButton(Icons::Add);

private:
    Rectangle<int> animationStartBounds, animationEndBounds;
    VBlankAnimatorUpdater updater { this };
    Animator animator = ValueAnimatorBuilder { }
                            .withEasing(Easings::createEaseInOut())
                            .withDurationMs(220)
                            .withValueChangedCallback([this](float v) {
                                auto start = std::make_tuple(animationStartBounds.getX(), animationStartBounds.getY(), animationStartBounds.getWidth(), animationStartBounds.getHeight());
                                auto end = std::make_tuple(animationEndBounds.getX(), animationEndBounds.getY(), animationEndBounds.getWidth(), animationEndBounds.getHeight());
                                auto const [x, y, w, h] = makeAnimationLimits(start, end).lerp(v);
                                setBounds(x, y, w, h);
                            })
                            .build();
};

TabComponent::TabComponent(PluginEditor* editor)
    : editor(editor)
    , pd(editor->pd)
{
    for (int i = 0; i < tabbars.size(); i++) {
        newTabButtons[i] = std::make_unique<NewTabButton>();
        addChildComponent(*newTabButtons[i]);
        newTabButtons[i]->button.onClick = [this, i] {
            activeSplitIndex = i;
            newPatch();
        };

        addChildComponent(tabOverflowButtons[i]);
        tabOverflowButtons[i].onClick = [this, i] {
            showHiddenTabsMenu(i);
        };
    }

    addMouseListener(this, true);

    // Dequeue messages to "pd" symbol to make sure the "pluginmode" message always arrives earlier than the tab update.
    // Without this, FL Studio (and possibly others) will fail to init the pluginmode theme!
    editor->pd->triggerAsyncUpdate();

    triggerAsyncUpdate();
}

TabComponent::~TabComponent()
{
    pd->setDebugEditor(editor, false);
    sendTabUpdateToVisibleCanvases();
    clearCanvases();
}

Canvas* TabComponent::newPatch()
{
    return openPatch(pd::Instance::defaultPatch);
}

void TabComponent::openHelpPatch(const URL& path)
{
    for (auto* editor : pd->getEditors()) {
        for (auto* cnv : editor->getCanvases()) {
            if (cnv->patch.getCurrentFile() == path.getLocalFile()) {
                pd->logError("Patch is already open");
                editor->getTopLevelComponent()->toFront(true);
                editor->getTabComponent().showTab(cnv, cnv->patch.splitViewIndex);
                editor->getTabComponent().setActiveSplit(cnv);
                return;
            }
        }
    }

    auto const patch = pd->loadPatch(path);

    if (auto p = patch->getPointer()) {
        p->gl_edit = 0;
    }

    openPatch(patch, true);
}

void TabComponent::openPatch(const URL& path)
{
    if (path.getLocalFile().hasFileExtension("plugdata")) {
        editor->installPackage(path.getLocalFile());
        return;
    }

    editor->pd->autosave->checkForMoreRecentAutosave(path, editor, [this](URL const& file, URL const& patchPath) {
        auto checkQuarantine = [this](File const& f, std::function<void()> callback) {
            if (OSUtils::isFileQuarantined(f)) {
                Dialogs::showMultiChoiceDialog(&editor->openedDialog, editor, "This patch was downloaded from the internet. Opening patches from untrusted sources may pose security risks. Do you want to proceed?", [callback, f](int const choice) {
                        if (choice == 0) {
                            OSUtils::removeFromQuarantine(f);
                            callback();
                        } }, { "Trust and Open", "Cancel" }, Icons::Warning, 0);
            } else {
                callback();
            }
        };

        auto const patchFile = file.getLocalFile();

        for (auto* editor : pd->getEditors()) {
            for (auto* cnv : editor->getCanvases()) {
                if (cnv->patch.getCurrentFile() == patchFile) {
                    pd->logError("Patch is already open");
                    editor->getTopLevelComponent()->toFront(true);
                    editor->getTabComponent().showTab(cnv, cnv->patch.splitViewIndex);
                    editor->getTabComponent().setActiveSplit(cnv);
                    return;
                }
            }
        }

        checkQuarantine(patchFile, [this, url = file, patchPath]() mutable {
#if JUCE_IOS
            url.setBookmarkData(patchPath.getBookmarkData());
#endif
            auto const patch = pd->loadPatch(url);
            if (!patch)
                return;

            // If we're opening a temp file, assume it's dirty upon opening
            // This is so that you can recover an autosave without directly overewriting it, but still be prompted to save if you close the autosaved patch
            if (url.getLocalFile().getParentDirectory() == File::getSpecialLocation(File::tempDirectory)) {
                if (auto p = patch->getPointer()) {
                    canvas_dirty(p.get(), 1.0f);
                }
            }

            if (auto* cnv = openPatch(patch, true)) {
                cnv->patch.setCurrentFile(patchPath);
            }
            SettingsFile::getInstance()->addToRecentlyOpened(patchPath);
        });
    });
}

Canvas* TabComponent::openPatch(String const& patchContent)
{
    auto const patch = pd->loadPatch(patchContent);
    if (!patch)
        return nullptr;
    patch->setUntitled();
    return openPatch(patch);
}

Canvas* TabComponent::openPatch(pd::Patch::Ptr existingPatch, bool const warnIfAlreadyOpen, bool const sendVisMessage)
{
    if (!existingPatch)
        return nullptr;

    if (auto* holder = ProjectInfo::getStandalonePluginHolder())
        holder->expediteAudioStartup();

    // Check if subpatch is already opened
    for (auto* editor : pd->getEditors()) {
        for (auto* cnv : editor->getCanvases()) {
            if (cnv->patch == *existingPatch) {
                if (warnIfAlreadyOpen)
                    pd->logError("Patch is already open");
                editor->getTopLevelComponent()->toFront(true);
                editor->getTabComponent().showTab(cnv, cnv->patch.splitViewIndex);
                editor->getTabComponent().setActiveSplit(cnv);
                return cnv;
            }
        }
    }

    pd->lockAudioThread();
    pd->patches.add_unique(existingPatch, [](auto const& ptr1, auto const& ptr2) {
        return *ptr1 == *ptr2;
    });
    pd->unlockAudioThread();

    existingPatch->splitViewIndex = activeSplitIndex;
    existingPatch->windowIndex = editor->editorIndex;
    if (existingPatch->openInPluginMode) {
        triggerAsyncUpdate();
        return nullptr;
    }

    auto* cnv = canvases.add(new Canvas(editor, existingPatch));

    auto const patchTitle = existingPatch->getTitle();
    // Open help files and references in Locked Mode
    auto const isHelpFile = patchTitle.contains("-help") || patchTitle.equalsIgnoreCase("reference");
    if (isHelpFile)
        cnv->locked.setValue(true);

    showTab(cnv, activeSplitIndex);
    cnv->restoreViewportState();

    triggerAsyncUpdate();
    tabVisibilityMessageUpdater.triggerAsyncUpdate();

    static bool alreadyOpeningInNewWindow = false;
    if (canvases.size() > 1 && !alreadyOpeningInNewWindow && ProjectInfo::isStandalone && SettingsFile::getInstance()->getProperty<bool>("open_patches_in_window")) {
        alreadyOpeningInNewWindow = true;
        cnv = createNewWindow(cnv);
        alreadyOpeningInNewWindow = false;
    } else if (isHelpFile && sendVisMessage) {
        // The viewport only gets its size in the tab update that was triggered above
        MessageManager::callAsync([cnv = SafePointer(cnv)] {
            if (cnv)
                cnv->zoomToFitPatchBounds();
        });
    }

    if (sendVisMessage && !cnv->isGraph) {
        cnv->patch.setVisible(true);
    }

    return cnv;
}

void TabComponent::openPatch()
{
    Dialogs::showOpenDialog([tabs = SafePointer(this)](URL const& url) {
        if (tabs && url.getLocalFile().hasFileExtension("pd;plugdata"))
            tabs->openPatch(url);
    },
        true, false, "*.pd;*.plugdata", "Patch", this);
}

#if JUCE_IOS
void TabComponent::openPatchFolder()
{
    Dialogs::showOpenDialog([tabs = SafePointer(this)](URL const& folder) {
        if (!tabs)
            return;

        Array<URL> choices;
        for (auto const& file : OSUtils::iterateDirectory(folder.getLocalFile(), false, true)) {
            if (file.hasFileExtension("pd;plugdata")) {
                auto url = URL(file);
                url.setBookmarkData(folder.getBookmarkData());
                choices.add(url);
            }
        }

        if (choices.size() == 1) {
            tabs->openPatch(choices.getFirst());
        } else if (!choices.isEmpty()) {
            TouchPopupMenu menu;
            for (auto const& url : choices) {
                menu.addItem(url.getFileName(), [tabs, url] {
                    if (tabs)
                        tabs->openPatch(url);
                });
            }
            menu.showMenu(tabs->editor, tabs->editor, "Choose patch or package");
        }
    },
        false, true, "", "PatchFolder", this);
}
#endif

void TabComponent::moveToLeftSplit(TabBarButtonComponent const* tab)
{
    if (tab->parent != this) // Move to another window
    {
        if (tab->parent->tabbars[0].contains(tab)) {
            auto const patch = tab->cnv->refCountedPatch;
            patch->windowIndex = editor->editorIndex;

            auto* oldTabbar = tab->parent;
            oldTabbar->canvases.removeObject(tab->cnv);
            oldTabbar->tabbars[0].removeObject(tab);

            auto* cnv = canvases.add(new Canvas(editor, patch));
            tabbars[0].add(new TabBarButtonComponent(cnv, this));
            showTab(cnv, 0);

            cnv->restoreViewportState();
            triggerAsyncUpdate();
            oldTabbar->triggerAsyncUpdate();
        } else if (tab->parent->tabbars[1].contains(tab)) {
            auto const patch = tab->cnv->refCountedPatch;
            patch->windowIndex = editor->editorIndex;

            auto* oldTabbar = tab->parent;
            oldTabbar->canvases.removeObject(tab->cnv);
            oldTabbar->tabbars[1].removeObject(tab);

            auto* cnv = canvases.add(new Canvas(editor, patch));
            tabbars[0].add(new TabBarButtonComponent(cnv, this));
            showTab(cnv, 0);

            cnv->restoreViewportState();
            triggerAsyncUpdate();
            oldTabbar->triggerAsyncUpdate();
        }
        return;
    }

    if (tabbars[1].size() && splits[1] && tabbars[1].indexOf(tab) >= 0) {
        tabbars[0].add(tabbars[1].removeAndReturn(tabbars[1].indexOf(tab))); // Move tab to left tabbar
        if (tabbars[1].size())
            showTab(tabbars[1][0]->cnv, 1); // Show first tab of right tabbar, if there are any tabs left
        else
            showTab(nullptr, 1); // If no tabs are left on right tabbar

        showTab(tab->cnv, 0);                                                                    // Show moved tab on left split
    } else if (tabbars[0].size() > 1 && splits[0] && !splits[1] && tabbars[0].indexOf(tab) >= 0) // If we try to create a left splits when there are no splits open
    {
        showTab(tab->cnv, 0); // Show dragged tab on left split

        // Move all other tabs to right split
        for (int i = tabbars[0].size() - 1; i >= 0; i--) {
            if (tab != tabbars[0][i]) {
                tabbars[0][i]->cnv->patch.splitViewIndex = 1;        // Save split index
                tabbars[1].insert(0, tabbars[0].removeAndReturn(i)); // Move to other split
            }
        }

        showTab(tabbars[1][0]->cnv, 1); // Show first tab of right split
    }
}

void TabComponent::moveToRightSplit(TabBarButtonComponent const* tab)
{
    if (tab->parent != this) // Move to another window
    {
        if (tab->parent->tabbars[0].contains(tab)) {
            auto const patch = tab->cnv->refCountedPatch;
            patch->windowIndex = editor->editorIndex;

            auto* oldTabbar = tab->parent;
            oldTabbar->canvases.removeObject(tab->cnv);
            oldTabbar->tabbars[0].removeObject(tab);

            auto* cnv = canvases.add(new Canvas(editor, patch));
            cnv->restoreViewportState();
            tabbars[1].add(new TabBarButtonComponent(cnv, this));
            showTab(cnv, 1);

            triggerAsyncUpdate();
            oldTabbar->triggerAsyncUpdate();
        } else if (tab->parent->tabbars[1].contains(tab)) {
            auto const patch = tab->cnv->refCountedPatch;
            patch->windowIndex = editor->editorIndex;

            auto* oldTabbar = tab->parent;
            oldTabbar->canvases.removeObject(tab->cnv);
            oldTabbar->tabbars[1].removeObject(tab);

            auto* cnv = canvases.add(new Canvas(editor, patch));
            cnv->restoreViewportState();
            tabbars[1].add(new TabBarButtonComponent(cnv, this));
            showTab(cnv, 1);

            triggerAsyncUpdate();
            oldTabbar->triggerAsyncUpdate();
        }
        return;
    }

    if ((tabbars[0].size() > 1 || splits[1]) && splits[0] && tabbars[0].indexOf(tab) >= 0) {
        tabbars[1].add(tabbars[0].removeAndReturn(tabbars[0].indexOf(tab))); // Move tab to right tabbar
        if (tabbars[0].size())
            showTab(tabbars[0][0]->cnv, 0); // Show first tab of left tabbar
        showTab(tab->cnv, 1);               // Show the moved tab on right tabbar
    }
}

void TabComponent::nextTab()
{
    auto const splitIndex = activeSplitIndex && splits[1];
    auto const& tabbar = tabbars[splitIndex];
    if(!tabbar.size()) return;
    
    auto oldTabIndex = 0;
    for (int i = 0; i < tabbar.size(); i++) {
        if (tabbar[i]->cnv == splits[splitIndex]) {
            oldTabIndex = i;
        }
    }

    auto const newTabIndex = oldTabIndex + 1;
    showTab(newTabIndex < tabbar.size() ? tabbar[newTabIndex]->cnv : tabbar[0]->cnv, splitIndex);
}

void TabComponent::previousTab()
{
    auto const splitIndex = activeSplitIndex && splits[1];
    auto const& tabbar = tabbars[splitIndex];
    if(!tabbar.size()) return;
    
    auto oldTabIndex = 0;
    for (int i = 0; i < tabbar.size(); i++) {
        if (tabbar[i]->cnv == splits[splitIndex]) {
            oldTabIndex = i;
        }
    }

    auto const newTabIndex = oldTabIndex - 1;
    showTab(newTabIndex >= 0 ? tabbar[newTabIndex]->cnv : tabbar[tabbar.size() - 1]->cnv, splitIndex);
}

void TabComponent::createNewWindowFromTab(Component* draggedTab)
{
    if (auto const* tab = dynamic_cast<TabBarButtonComponent*>(draggedTab)) {
        if (canvases.size() > 1) {
            createNewWindow(tab->cnv);
        }
    }
}

Canvas* TabComponent::createNewWindow(Canvas* cnv)
{
    if (!ProjectInfo::isStandalone)
        return nullptr;

    auto* newEditor = new PluginEditor(*pd);
    auto* newWindow = ProjectInfo::createNewWindow(newEditor);
    auto const* window = dynamic_cast<PlugDataWindow*>(getTopLevelComponent());

    pd->openedEditors.add(newEditor);

    newWindow->addToDesktop(window->getDesktopWindowStyleFlags());
    newWindow->setVisible(true);

    auto const patch = cnv->refCountedPatch;
    closeTab(cnv, false);

    patch->windowIndex = newEditor->editorIndex;

    auto* newCanvas = newEditor->getTabComponent().openPatch(patch, false, false);
    newCanvas->restoreViewportState();

    newWindow->setTopLeftPosition(Desktop::getInstance().getMousePosition() - Point<int>(500, 60));
    newWindow->toFront(true);
    newEditor->nvgSurface.detachContext();

    if (SettingsFile::getInstance()->getProperty<bool>("open_patches_in_window")) {
        auto const patchBounds = newCanvas->patch.getBounds() * (SettingsFile::getInstance()->getProperty<float>("default_zoom") / 100.0f);
        auto const screenBounds = Desktop::getInstance().getDisplays().getPrimaryDisplay()->userBounds.getSmallestIntegerContainer();
        auto const windowBounds = screenBounds.withSizeKeepingCentre(patchBounds.getWidth() + newEditor->rightSidebar->getWidth() + 30, patchBounds.getHeight() + 94);
        newEditor->getTopLevelComponent()->setBounds(windowBounds);
    }

    return newCanvas;
}

void TabComponent::openInPluginMode(pd::Patch::Ptr patch)
{
    patch->openInPluginMode = true;
    triggerAsyncUpdate();
}

// Deleting a canvas can lead to subpatches of that canvas being deleted as well
// This means that clearing all elements from the canvases array by calling 'clear()' is unsafe
// instead, we must check if they still exist before deleting
void TabComponent::clearCanvases()
{
    SmallArray<SafePointer<Canvas>, 16> safeCanvases;
    for (int i = canvases.size() - 1; i >= 0; i--) {
        safeCanvases.add(canvases[i]);
    }

    for (auto safeCnv : safeCanvases) {
        if (safeCnv)
            canvases.removeObject(safeCnv.getComponent());
    }
}

void TabComponent::updateNow()
{
    handleAsyncUpdate();
}

void TabComponent::handleAsyncUpdate()
{
    if (canvases.isEmpty() && pd->getEditors().size() > 1) {
        bool editorHasPatches = false;
        for (auto const& patch : pd->patches) {
            if (patch->windowIndex == editor->editorIndex)
                editorHasPatches = true;
        }

        if (!editorHasPatches) {
            auto* pdInstance = pd; // Copy pd because we might self-destruct
            pdInstance->openedEditors.removeObject(editor);
            auto const* editor = pdInstance->openedEditors.getFirst();
            if (auto* topLevel = editor->getTopLevelComponent())
                topLevel->toFront(true);
            return;
        }
    }

    pd->setThis();

    auto const editorIndex = editor->editorIndex;

    // save the patch from the canvases that were the two splits
    for (int i = 0; i < splits.size(); i++) {
        if (splits[i]) {
            lastSplitPatches[i] = &splits[i]->patch;
        }
    }
    if (getCurrentCanvas())
        lastActiveCanvas = getCurrentCanvas()->patch.getUncheckedPointer();

    for (auto* cnv : getCanvases()) {
        cnv->saveViewportState();
    }

    UnorderedMap<Canvas*, Rectangle<int>> oldTabBounds;
    for (auto& tabbar : tabbars) {
        for (auto* tab : tabbar) {
            oldTabBounds.insert({ tab->cnv, tab->getBounds() });
        }
    }
    animateTabs = oldTabBounds.size() > 0;

    tabbars[0].clear();
    tabbars[1].clear();

    // Check if there is a patch that should be in plugin mode for this tabComponents editor
    // If so, we create a new pluginmode object, and delete all canvases from this editor
    if (auto patchInPluginMode = pd->findPatchInPluginMode(editor->editorIndex)) {
        if (patchInPluginMode->windowIndex == editorIndex) {
            // Initialise plugin mode
            clearCanvases();
            editor->showWelcomePanel(false);
            if (!editor->isInPluginMode() || editor->pluginMode->getPatch()->getPointer().get() != patchInPluginMode->getUncheckedPointer()) {
                editor->pluginMode = std::make_unique<PluginMode>(editor, patchInPluginMode);
                editor->updateStandaloneWindowControls();
            }
            editor->pluginMode->updateSize();
            editor->parentSizeChanged(); // hack to force the window title buttons to hide
            return;
        }
        // if the editor is in pluginmode
    } else if (editor->isInPluginMode()) {
        editor->pluginMode.reset(nullptr);
        editor->updateStandaloneWindowControls();
    }
    pd->setDebugEditor(editor, true);

    // First, remove canvases that no longer exist
    for (int i = canvases.size() - 1; i >= 0; i--) {
        bool exists = false;
        {
            for (auto& patch : pd->patches) {
                if (canvases[i]->patch == *patch && canvases[i]->patch.windowIndex == editorIndex) {
                    exists = true;
                }
            }
        }
        if (!exists) {
            canvases.remove(i);
        }
    }

    for (auto& patch : pd->patches) {
        if (patch->windowIndex != editorIndex)
            continue;

        Canvas* cnv = nullptr;
        for (auto* canvas : canvases) {
            if (canvas->patch == *patch) {
                cnv = canvas;
            }
        }

        if (!cnv) {
            cnv = canvases.add(new Canvas(editor, patch));
            resized();
            cnv->restoreViewportState();
        }

        // Create tab buttons
        auto* newTabButton = new TabBarButtonComponent(cnv, this);
        if (oldTabBounds.contains(cnv)) {
            newTabButton->setBounds(oldTabBounds[cnv]);
        } else {
            auto* lastTab = tabbars[patch->splitViewIndex == 1].getLast();
            newTabButton->setBounds(lastTab ? lastTab->getRight() : 0, 0, 0, 30);
        }

        tabbars[patch->splitViewIndex == 1].add(newTabButton);
        addAndMakeVisible(newTabButton);
    }

    closeEmptySplits();

    // Show welcome panel if there are no tabs
    if (tabbars[0].size() == 0 && tabbars[1].size() == 0) {
        editor->showWelcomePanel(true);
        editor->resized();
        editor->parentSizeChanged();
    } else {
        editor->showWelcomePanel(false);
        editor->resized();
        editor->parentSizeChanged();
    }

    resized(); // Update tab and canvas layout

    for (auto* cnv : getCanvases()) {
        cnv->restoreViewportState();
    }

    // Show plugin mode tab after closing pluginmode
    for (int i = 0; i < tabbars.size(); i++) {
        for (auto* canvas : getCanvases()) {
            if (!tabbars[i].isEmpty() && &canvas->patch == lastSplitPatches[i]) {
                showTab(canvas, i);
                break;
            }
        }
    }
    if (lastActiveCanvas) {
        for (auto* cnv : getCanvases()) {
            if (cnv->patch.getUncheckedPointer() == lastActiveCanvas) {
                setActiveSplit(cnv);
                break;
            }
        }
    }

    editor->updateCommandStatus();
    sendTabUpdateToVisibleCanvases();
    repaint();
}

void TabComponent::closeEmptySplits()
{
    if (!tabbars[0].size() && tabbars[1].size()) // Check if split can be closed
    {
        // Move all tabs to left split
        for (int i = tabbars[1].size() - 1; i >= 0; i--) {
            tabbars[1][i]->cnv->patch.splitViewIndex = 0;        // Save split index
            tabbars[0].insert(0, tabbars[1].removeAndReturn(i)); // Move to other split
        }

        showTab(tabbars[0][0]->cnv, 0);
    }
    if (tabbars[0].size() && !splits[0]) {
        showTab(tabbars[0][0]->cnv, 0);
    }
    if (tabbars[1].size() && !splits[1]) {
        showTab(tabbars[1][0]->cnv, 1);
    }
    if (!tabbars[1].size() && splits[1]) // Check if right split is valid
    {
        showTab(nullptr, 1);
    }
    if (!tabbars[0].size() && splits[0]) // Check if left split is valid
    {
        showTab(nullptr, 0);
    }
    // Check for tabs that are shown inside the wrong split, dragging tabs can cause that
    for (int i = 0; i < tabbars.size(); i++) {
        for (auto const* tab : tabbars[i]) {
            if (tab->cnv == splits[!i] && tabbars[!i].size()) {
                showTab(tabbars[!i][0]->cnv, !i);
                break;
            }
        }
    }
}

void TabComponent::showTab(Canvas* cnv, int const splitIndex)
{
    if (cnv == splits[splitIndex] && cnv && cnv->getParentComponent()) {
        return;
    }

    if (cnv && cnv != getCurrentCanvas()) {
        cnv->deselectAll();
        if (auto* s = editor->getSidebarForPanel(Sidebar::PatchSearchPanel))
            s->updateSearch(true);
    }

    if (splits[splitIndex] && splits[splitIndex] != splits[!splitIndex]) {
        splits[splitIndex]->saveViewportState();
        removeChildComponent(splits[splitIndex]->viewport.get());
    }

    splits[splitIndex] = cnv;

    if (cnv) {
        editor->showWelcomePanel(false);
        addAndMakeVisible(cnv->viewport.get());
        cnv->setVisible(true);
        cnv->patch.splitViewIndex = splitIndex;
        activeSplitIndex = splitIndex;
    }

    resized();
    repaint();

    tabVisibilityMessageUpdater.triggerAsyncUpdate();

    if (auto* s = editor->getSidebarForPanel(Sidebar::InspectorPanel))
        s->hideParameters();
    if (auto* s = editor->getSidebarForPanel(Sidebar::PatchSearchPanel))
        s->clearSearchOutliner();

    editor->updateSelection(getCurrentCanvas());
    editor->updateCommandStatus();

    addLastShownTab(cnv, splitIndex);
}

void TabComponent::TabVisibilityMessageUpdater::handleAsyncUpdate()
{
    parent->sendTabUpdateToVisibleCanvases();
}

Canvas* TabComponent::getCurrentCanvas()
{
    if (editor->pluginMode) {
        return editor->pluginMode->getCanvas();
    }

    return activeSplitIndex && splits[1] ? splits[1] : splits[0];
}

SmallArray<Canvas*> TabComponent::getCanvases()
{
    SmallArray<Canvas*> allCanvases;
    allCanvases.reserve(canvases.size());
    for (auto& canvas : canvases)
        allCanvases.add(canvas);
    return allCanvases;
}

void TabComponent::paintOverChildren(Graphics& g)
{
    auto const& colours = getThemeColours(*this);

    if (!splitDropBounds.isEmpty()) {
        g.setColour(colours.dataColour.withAlpha(0.1f));
        g.fillRect(splitDropBounds);
    }

    if (splits[1]) {
        g.setColour(colours.canvasBackgroundColour);
        g.fillRect(splitSize - 3, 31, 6, getHeight());

        auto const activeSplitBounds = activeSplitIndex ? Rectangle<int>(splitSize, 31, getWidth() - splitSize, getHeight() - 31)
                                                        : Rectangle<int>(0, 31, splitSize, getHeight() - 31);

        g.setColour(colours.objectSelectedOutlineColour.withAlpha(0.25f));
        g.drawRect(activeSplitBounds, 3);
    }
}

void TabComponent::mouseDown(MouseEvent const& e)
{
    auto const localPos = e.getEventRelativeTo(this).getPosition();
    if (localPos.x > splitSize - 3 && localPos.x < splitSize + 3) {
        draggingSplitResizer = true;
        setMouseCursor(MouseCursor::LeftRightResizeCursor);
    } else if (splits[1] && localPos.x > splitSize) {
        setActiveSplit(splits[1]);
    } else {
        setActiveSplit(splits[0]);
    }
}

void TabComponent::mouseUp(MouseEvent const& e)
{
    draggingSplitResizer = false;
    setMouseCursor(MouseCursor::NormalCursor);
}

void TabComponent::mouseDrag(MouseEvent const& e)
{
    auto const localPos = e.getEventRelativeTo(this).getPosition();
    if (draggingSplitResizer) {
        splitProportion = std::clamp(getWidth() / static_cast<float>(jmax(0, localPos.x)), 1.25f, 5.0f);
        splitSize = getWidth() / splitProportion;
        resized();
    }
}

void TabComponent::mouseMove(MouseEvent const& e)
{
    auto const localPos = e.getEventRelativeTo(this).getPosition();
    if (localPos.x > splitSize - 3 && localPos.x < splitSize + 3) {
        setMouseCursor(MouseCursor::LeftRightResizeCursor);
    }
}

void TabComponent::resized()
{
    auto const isSplit = splits[1] != nullptr;
    auto bounds = getLocalBounds();
    bool boundsChanged = lastBounds != bounds;
    lastBounds = bounds;

    auto tabbarBounds = bounds.removeFromTop(30);

    splitSize = getWidth() / splitProportion;

    for (int i = 0; i < tabbars.size(); i++) {
        auto& tabButtons = tabbars[i];
        auto splitBounds = tabbarBounds.removeFromLeft(isSplit && i == 0 ? splitSize : getWidth()).withTrimmedLeft(6);

        auto const fullWidth = splitBounds.getWidth();
        constexpr int overflowButtonWidth = 30;
        constexpr int newTabButtonWidth = 30;
        constexpr int minTabWidth = 80;

        int const numTabs = tabButtons.size();

        int totalIdeal = 0;
        for (auto const* tabButton : tabButtons)
            totalIdeal += tabButton->getIdealWidth();

        int const availableNoOverflow = fullWidth - newTabButtonWidth;

        bool const fillArea = numTabs > 0 && totalIdeal > availableNoOverflow;
        bool const overflow = fillArea && numTabs * minTabWidth > availableNoOverflow;
        int const available = availableNoOverflow - (overflow ? overflowButtonWidth : 0);
        int const visibleCount = overflow ? jmax(1, available / minTabWidth) : numTabs;

        SmallArray<int> tabWidths;
        tabWidths.reserve(numTabs);
        if (fillArea) {
            int visibleIdealSum = 0;
            for (int t = 0; t < visibleCount; t++)
                visibleIdealSum += tabButtons[t]->getIdealWidth();

            int assigned = 0;
            for (int t = 0; t < visibleCount; t++) {
                int w;
                if (t == visibleCount - 1) {
                    w = jmax(0, available - assigned); // last visible tab fills the remainder exactly
                } else {
                    int const ideal = tabButtons[t]->getIdealWidth();
                    w = jmax(minTabWidth, roundToInt(static_cast<double>(ideal) * available / jmax(1, visibleIdealSum)));
                    // Leave enough room for the remaining tabs to keep their minimum width
                    w = jmin(w, available - assigned - (visibleCount - 1 - t) * minTabWidth);
                }
                tabWidths.add(w);
                assigned += w;
            }
        } else {
            for (int t = 0; t < numTabs; t++)
                tabWidths.add(tabButtons[t]->getIdealWidth());
        }

        for (int t = 0; t < numTabs; t++) {
            auto* tabButton = tabButtons[t];

            if (t >= visibleCount) {
                tabButton->setVisible(false);
                continue;
            }
            tabButton->setVisible(true);

            int const tabWidth = tabWidths[t];
            auto targetBounds = splitBounds.removeFromLeft(tabWidth).translated(0, -1);
            if (tabButton->isDragging) {
                tabButton->setSize(tabWidth, 30);
                if (splits[1]) {
                    tabButton->dragger.updateMouseDownPosition(tabButton->getLocalBounds().getCentre());
                }
                continue; // We reserve space for it, but don't set the bounds to create a ghost tab
            }

            if (boundsChanged || draggingSplitResizer || !animateTabs) {
                tabButton->setBounds(targetBounds);
            } else {
                tabButton->animate(targetBounds);
            }
        }

        tabOverflowButtons[i].setVisible(overflow);
        tabOverflowButtons[i].setBounds(splitBounds.removeFromRight(overflow ? overflowButtonWidth : 0));

        auto const newTabBounds = splitBounds.removeFromLeft(newTabButtonWidth).translated(2, 0);
        newTabButtons[i]->updateBounds(newTabBounds, animateTabs && !boundsChanged && !draggingSplitResizer);
    }

    // go over all canvases in each split (a split is simply a pointer to the active canvas)
    // use the active canvas viewports dimensions (the one that is assigned to the split) for resizing each canvas
    for (int i = 0; i < splits.size(); i++) {
        if (splits[i]) {
            auto const splitBounds = bounds.removeFromLeft(isSplit && splits[i] == splits[0] ? splitSize - 3 : getWidth());
            for (auto const* tab : tabbars[i]) {
                if (auto const canvas = tab->cnv) {
                    canvas->viewport->setBounds(splitBounds);
                }
            }
            bounds.removeFromLeft(6); // For split resizer
        }
    }

    newTabButtons[0]->setVisible(!tabbars[0].isEmpty());
    newTabButtons[1]->setVisible(!tabbars[1].isEmpty());
}

void TabComponent::askToCloseTab(Canvas* cnv)
{
    MessageManager::callAsync([_cnv = SafePointer(cnv), _editor = SafePointer(editor), _this = SafePointer(this)]() mutable {
        // Don't show save dialog, if patch is still open in another view
        if (_editor && _cnv && _cnv->patch.isDirty()) {
            Dialogs::showAskToSaveDialog(
                &_editor->openedDialog, _editor, _cnv->patch.getTitle(),
                [_cnv, _this](int const result) mutable {
                    if (!_cnv || !_this)
                        return;
                    if (result == 2)
                        _cnv->save([_cnv, _this]() mutable { _this->closeTab(_cnv); });
                    else if (result == 1)
                        _this->closeTab(_cnv);
                },
                0, true);
        } else if (_this && _cnv) {
            _this->closeTab(_cnv);
        }
    });
}

void TabComponent::closeTab(Canvas* cnv, bool const sendVisMessage)
{
    auto const patch = cnv->refCountedPatch;

    if (auto* s = editor->getSidebarForPanel(Sidebar::InspectorPanel))
        s->hideParameters();
    if (auto* s = editor->getSidebarForPanel(Sidebar::PatchSearchPanel))
        s->clearSearchOutliner();

    auto const* tab = [this, cnv] {
        for (auto& tabbar : tabbars) {
            for (auto* tab : tabbar) {
                if (tab->cnv == cnv) {
                    return tab;
                }
            }
        }
        return static_cast<TabBarButtonComponent*>(nullptr);
    }();

    cnv->setCachedComponentImage(nullptr); // Clear nanovg invalidation listener, just to be sure

    for (int split = 0; split < 2; split++) {
        if (splits[split] != cnv)
            continue;

        auto const index = tabbars[split].indexOf(tab);
        if (auto* lastCnv = getLastShownTab(cnv, split)) {
            showTab(lastCnv, split);
        } else if (index >= 0 && tabbars[split].size() > 1) {
            if (auto* next = tabbars[split][index > 0 ? index - 1 : 1]->cnv.getComponent(); canvases.contains(next))
                showTab(next, split);
        }
    }

    canvases.removeObject(cnv);
    if(sendVisMessage) patch->setVisible(false);

    pd->lockAudioThread();
    pd->patches.remove_one(patch, [](auto const& ptr1, auto const& ptr2) {
        return *ptr1 == *ptr2;
    });
    pd->unlockAudioThread();

    pd->updateObjectImplementations();

    triggerAsyncUpdate();
}

void TabComponent::addLastShownTab(Canvas* tab, int const split)
{
    if (lastShownTabs[split].contains(tab))
        lastShownTabs[split].remove_one(tab);

    while (lastShownTabs[split].size() >= 12)
        lastShownTabs[split].remove_at(0);

    lastShownTabs[split].add(tab);
}

Canvas* TabComponent::getLastShownTab(Canvas const* current, int const split)
{
    Canvas* lastShownTab = nullptr;
    for (auto it = lastShownTabs[split].rbegin(); it != lastShownTabs[split].rend(); ++it) {
        lastShownTab = *it;
        if (lastShownTab == current)
            continue;

        // Closing a tab can close the tabs inside it, while it is being deleted
        auto const index = std::distance(it, lastShownTabs[split].rend()) - 1;
        if (lastShownTab && canvases.contains(lastShownTab)) {
            lastShownTabs[split].remove_range(index, lastShownTabs[split].size() - 1);
            break;
        }
    }
    return lastShownTab == current || !canvases.contains(lastShownTab) ? nullptr : lastShownTab;
}

void TabComponent::sendTabUpdateToVisibleCanvases() const
{
    for (auto* editorWindow : pd->getEditors()) {
        for (auto* cnv : editorWindow->getTabComponent().getVisibleCanvases()) {
            cnv->tabChanged();
        }
    }
}

void TabComponent::closeAllTabs(bool quitAfterComplete, Canvas* patchToExclude, std::function<void()> afterComplete)
{
    if (!canvases.size()) {
        afterComplete();
        if (quitAfterComplete) {
            JUCEApplication::quit();
        }
        return;
    }
    if (patchToExclude && canvases.size() == 1) {
        afterComplete();
        return;
    }

    auto canvas = SafePointer<Canvas>(canvases.getLast());
    auto patch = canvas->refCountedPatch;

    auto deleteFunc = [this, canvas, quitAfterComplete, patchToExclude, afterComplete] {
        if (canvas && !(patchToExclude && canvas == patchToExclude)) {
            closeTab(canvas);
        } else if (canvas == patchToExclude) {
            canvases.move(canvases.indexOf(patchToExclude), 0);
        }

        closeAllTabs(quitAfterComplete, patchToExclude, afterComplete);
    };

    if (canvas) {
        MessageManager::callAsync([this, canvas, patch, deleteFunc]() mutable {
            if (patch->isDirty()) {
                Dialogs::showAskToSaveDialog(
                    &editor->openedDialog, editor, patch->getTitle(),
                    [canvas, deleteFunc](int const result) mutable {
                        if (!canvas)
                            return;
                        if (result == 2)
                            canvas->save([deleteFunc]() mutable { deleteFunc(); });
                        else if (result == 1)
                            deleteFunc();
                    },
                    0, true);
            } else {
                deleteFunc();
            }
        });
    }
}

void TabComponent::setActiveSplit(Canvas* cnv)
{
    if (cnv != splits[activeSplitIndex]) {
        if (auto const otherCanvas = splits[activeSplitIndex])
            otherCanvas->deselectAll();

        activeSplitIndex = cnv == splits[1] ? 1 : 0;
        editor->nvgSurface.invalidateAll();

        if (auto* s = editor->getSidebarForPanel(Sidebar::PatchSearchPanel))
            s->updateSearch(true);

        editor->updateSelection(getCurrentCanvas());
    }
}

Canvas* TabComponent::getCanvasAtScreenPosition(Point<int> const screenPosition)
{
    auto const localPoint = getLocalPoint(nullptr, screenPosition);
    if (!getLocalBounds().contains(localPoint))
        return nullptr;

    auto const split = localPoint.x < splitSize || !splits[1];
    return split ? splits[0] : splits[1];
}

TabComponent::VisibleCanvasArray TabComponent::getVisibleCanvases()
{
    VisibleCanvasArray result;
    if (auto* split = splits[0].get())
        result.add(reinterpret_cast<Canvas*>(split));
    if (auto* split = splits[1].get())
        result.add(reinterpret_cast<Canvas*>(split));
    return result;
}

bool TabComponent::isInterestedInDragSource(SourceDetails const& dragSourceDetails)
{
    return dynamic_cast<TabBarButtonComponent*>(dragSourceDetails.sourceComponent.get());
}

void TabComponent::itemDropped(SourceDetails const& dragSourceDetails)
{
    if (auto const* tab = dynamic_cast<TabBarButtonComponent*>(dragSourceDetails.sourceComponent.get())) {
        if (getLocalBounds().removeFromRight(getWidth() - splitSize).contains(dragSourceDetails.localPosition) && (dragSourceDetails.localPosition.y > 30 || splits[1])) // Dragging to right split
        {
            moveToRightSplit(tab);
        } else if (dragSourceDetails.localPosition.y > 30) {
            moveToLeftSplit(tab);
        }
    }

    closeEmptySplits();
    saveTabPositions();

    dragSourceDetails.description.getDynamicObject()->setProperty("dropped", true);
    draggingOverTabbar = false;
    splitDropBounds = Rectangle<int>();
    editor->nvgSurface.invalidateAll();
}

void TabComponent::itemDragEnter(SourceDetails const& dragSourceDetails)
{
    itemDragMove(dragSourceDetails);
}

void TabComponent::itemDragExit(SourceDetails const& dragSourceDetails)
{
    if (auto* tab = dynamic_cast<TabBarButtonComponent*>(dragSourceDetails.sourceComponent.get())) {
        tab->setVisible(false);
    }
    splitDropBounds = Rectangle<int>();
    draggingOverTabbar = false;
    editor->nvgSurface.invalidateAll();
}

bool TabComponent::shouldDrawDragImageWhenOver()
{
    if (getMouseXYRelative().y < 0 || getMouseXYRelative().y > 30)
        return true;

    return false;
}

void TabComponent::saveTabPositions()
{
    auto editors = pd->getEditors();

    SmallArray<std::pair<pd::Patch::Ptr, int>> sortedPatches;
    for (auto* editor : pd->getEditors()) {
        auto& tabbar = editor->getTabComponent();
        for (int i = 0; i < tabbar.tabbars.size(); i++) {
            for (int j = 0; j < tabbar.tabbars[i].size(); j++) {
                if (auto* cnv = tabbar.tabbars[i][j]->cnv.getComponent()) {
                    cnv->patch.splitViewIndex = i;
                    cnv->patch.windowIndex = editor->editorIndex;
                    sortedPatches.add({ cnv->refCountedPatch, j });
                }
            }
        }
    }

    sortedPatches.sort([](auto const& a, auto const& b) {
        if (a.first->windowIndex != b.first->windowIndex)
            return a.first->windowIndex < b.first->windowIndex;

        if (a.first->splitViewIndex != b.first->splitViewIndex)
            return a.first->splitViewIndex < b.first->splitViewIndex;

        return a.second < b.second;
    });

    int i = 0;
    for (auto& [patch, tabIdx] : sortedPatches) {

        if (i >= pd->patches.size())
            break;

        pd->patches[i] = patch;
        i++;
    }
}

void TabComponent::itemDragMove(SourceDetails const& dragSourceDetails)
{
    auto* tab = dynamic_cast<TabBarButtonComponent*>(dragSourceDetails.sourceComponent.get());
    if (!tab)
        return;

    Rectangle<int> const oldSplitDropBounds = splitDropBounds;

    if (!splits[1]) {
        splitProportion = 2;
        splitSize = getWidth() / 2;
    }

    if (getLocalBounds().removeFromTop(30).contains(dragSourceDetails.localPosition)) // Dragging over tabbar
    {
        draggingOverTabbar = true;
        splitDropBounds = Rectangle<int>();
        tab->setVisible(true);

        auto const centreX = tab->getBounds().getCentreX();
        int const hoveredSplit = splits[1] && centreX > splitSize;

        auto& targetBar = tabbars[hoveredSplit];
        int tabPos = 0;
        for (auto const* other : targetBar) {
            if (other == tab)
                continue;
            if (centreX <= other->getBounds().getCentreX())
                break; // tabs are ordered left-to-right, so we've found the insertion point
            ++tabPos;
        }

        auto const oldPos = targetBar.indexOf(tab);
        if (oldPos != tabPos) {
            if (oldPos != -1) { // Dragging inside same tabbar
                targetBar.move(oldPos, tabPos);
                resized();
            } else if (splits[1]) { // Dragging to another tabbar
                tabbars[hoveredSplit].insert(tabPos, tabbars[!hoveredSplit].removeAndReturn(tabbars[!hoveredSplit].indexOf(tab)));
                resized();
            }
        }
    } else if (getLocalBounds().removeFromRight(getWidth() - splitSize).contains(dragSourceDetails.localPosition)) // Dragging over right split
    {
        draggingOverTabbar = false;
        splitDropBounds = getLocalBounds().removeFromRight(getWidth() - splitSize);
        tab->setVisible(false);
    } else { // Dragging over left split
        draggingOverTabbar = false;
        splitDropBounds = getLocalBounds().removeFromLeft(splitSize);
        tab->setVisible(false);
    }

    if (splitDropBounds != oldSplitDropBounds) {
        editor->nvgSurface.invalidateAll(); // Repaint for updated split drop bounds
    }
}

void TabComponent::showHiddenTabsMenu(int const splitIndex)
{

    class HiddenTabMenuItem : public PopupMenu::CustomComponent {
        String tabTitle;
        SafePointer<Canvas> cnv;

    public:
        TabComponent& tabbar;

        HiddenTabMenuItem(SafePointer<Canvas> canvas, String const& text, TabComponent& tabs)
            : tabTitle(text)
            , cnv(canvas)
            , tabbar(tabs)
        {
            closeTabButton.setButtonText(Icons::Clear);
            closeTabButton.addMouseListener(this, false);
            closeTabButton.onClick = [this]() mutable {
                tabbar.askToCloseTab(cnv.getComponent());
            };
            addChildComponent(closeTabButton);
        }

        void resized() override
        {
            closeTabButton.setBounds(getWidth() - 26, -2, 26, 26);
        }

        void getIdealSize(int& idealWidth, int& idealHeight) override
        {
            idealWidth = 150;
            idealHeight = 24;
        }

        void mouseDown(MouseEvent const& e) override
        {
            if (!e.mods.isLeftButtonDown())
                return;

            if (e.originalComponent == &closeTabButton)
                return;

            tabbar.showTab(cnv, cnv->patch.splitViewIndex);
            triggerMenuItem();
        }

        void mouseEnter(MouseEvent const& e) override
        {
            closeTabButton.setVisible(true);
        }

        void mouseExit(MouseEvent const& e) override
        {
            closeTabButton.setVisible(false);
        }

        void paint(Graphics& g) override
        {
            auto const& colours = getThemeColours(*this);


            if (tabbar.getVisibleCanvases().contains(cnv)) {
                g.setColour(colours.popupMenuActiveBackgroundColour);
            } else if (isItemHighlighted()) {
                g.setColour(colours.popupMenuActiveBackgroundColour.interpolatedWith(colours.popupMenuBackgroundColour, 0.4f));
            } else {
                g.setColour(colours.popupMenuBackgroundColour);
            }

            g.fillRoundedRectangle(getLocalBounds().reduced(1).toFloat(), Corners::defaultCornerRadius);

            auto const area = getLocalBounds().reduced(4, 1).toFloat();

            auto const font = Fonts::getDefaultFont(14);

            g.setColour(colours.toolbarTextColour);
            g.setFont(font);
            g.drawText(tabTitle.trim(), area.reduced(4, 0), Justification::centred, false);
        }

        SmallIconButton closeTabButton;
    };

    PopupMenu m;
    auto const& tabbar = tabbars[splitIndex];
    for (int i = 0; i < tabbar.size(); ++i) {
        auto* tab = tabbar[i];
        if (!tab->isVisible()) {
            auto title = tab->cnv->patch.getTitle();
            m.addCustomItem(i + 1, std::make_unique<HiddenTabMenuItem>(tab->cnv, title, *this), nullptr, title);
        }
    }

    m.showMenuAsync(PopupMenu::Options()
            .withDeletionCheck(*this)
            .withTargetComponent(&tabOverflowButtons[splitIndex]));
}
