/*
 // Copyright (c) 2021-2025 Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Canvas.h"
#include "Connection.h"
#include "Dialogs/Dialogs.h"
#include "Object.h"
#include "Sidebar/Sidebar.h"
#include "Pd/Instance.h"
#include "Pd/Patch.h"

#include "Components/BouncingViewport.h"

#include "PluginEditor.h"
#include "Sidebar/PaletteItem.h"
#include "Utility/OfflineObjectRenderer.h"
#include "Utility/CachedStringWidth.h"
#include "Utility/RateReducer.h"
#include "Components/Buttons.h"
#include "Components/ArrowPopupMenu.h"

class AddItemButton final : public Component {

    bool mouseIsOver = false;

public:
    std::function<void()> onClick = [] { };

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        auto const bounds = getLocalBounds().reduced(5, 2);
        auto textBounds = bounds;
        auto const iconBounds = textBounds.removeFromLeft(textBounds.getHeight());

        auto const colour = colours.sidebarTextColour;
        if (mouseIsOver) {
            g.setColour(colours.sidebarActiveBackgroundColour);
            g.fillRoundedRectangle(bounds.toFloat(), Corners::defaultCornerRadius);
        }

        Fonts::drawIcon(g, Icons::Add, iconBounds, colour, 12);
        Fonts::drawText(g, "Add from clipboard", textBounds, colour, 14);
    }

    void mouseEnter(MouseEvent const& e) override
    {
        mouseIsOver = true;
        repaint();
    }

    void mouseExit(MouseEvent const& e) override
    {
        mouseIsOver = false;
        repaint();
    }

    void mouseUp(MouseEvent const& e) override
    {
        onClick();
    }
};

class PaletteList final : public Component
    , public ValueTree::Listener {
public:
    PaletteList(PluginEditor* e, ValueTree tree)
        : editor(e)
        , paletteTree(tree)
    {
        updateItems();

        paletteTree.addListener(this);

        setSize(1, items.size() * 40 + 40);

        pasteButton.onClick = [this] {
            auto const clipboardText = SystemClipboard::getTextFromClipboard();
            if (!OfflineObjectRenderer::checkIfPatchIsValid(clipboardText)) {
                Dialogs::showMultiChoiceDialog(&editor->openedDialog, editor, "Clipboard contents not valid PD patch", [](int) { }, { "Dismiss" });
                return;
            }
            ValueTree itemTree("Item");

            String name;
            if (clipboardText.startsWith("#N canvas")) {
                auto const lines = StringArray::fromLines(clipboardText);
                for (int i = lines.size() - 1; i >= 0; i--) {
                    if (lines[i].startsWith("#X restore")) {
                        auto tokens = StringArray::fromTokens(lines[i], true);
                        tokens.removeRange(0, 4);
                        name = tokens.joinIntoString(" ").trimCharactersAtEnd(";");
                    }
                }
            }

            // if plugdata didn't assign a name automatically from the copied patch, assign it untitled
            auto gainEditorFocus = false;
            if (name.isEmpty()) {
                name = "Untitled item";
                gainEditorFocus = true;
            }

            itemTree.setProperty("Name", name, nullptr);
            itemTree.setProperty("Patch", clipboardText, nullptr);
            paletteTree.appendChild(itemTree, nullptr);

            // make a new paletteItem,
            auto const paletteItem = new PaletteItem(editor, this, itemTree);
            addAndMakeVisible(items.add(paletteItem));

            if (gainEditorFocus)
                MessageManager::callAsync([_paletteItem = SafePointer(paletteItem)] {
                    if (_paletteItem)
                        _paletteItem->nameLabel.showEditor();
                });

            resized();
        };

        addAndMakeVisible(pasteButton);
    }

    void resized() override
    {
        constexpr auto height = 40;
        auto const itemsBounds = getLocalBounds().withHeight(height);
        auto totalHeight = 0;

        Rectangle<int> bounds;
        for (auto* item : items) {
            bounds = itemsBounds.withPosition(0, totalHeight);
            if (item != draggedItem && bounds != item->getTargetBounds()) {
                if (shouldAnimate) {
                    item->animateToPosition(bounds);
                } else {
                    item->cancelAnimation(bounds);
                }
            }
            totalHeight += height;
        }
        bounds = itemsBounds.withPosition(0, totalHeight + 5).withHeight(30);
        pasteButton.setBounds(bounds.reduced(12, 0));
        // we set the bounds to the size of the component, but if we grow larger,
        // we want to make it larger so the viewport can scroll the component
        setBounds(getLocalBounds().withHeight(jmax(getHeight(), totalHeight + 35)));
        shouldAnimate = false;

        auto const viewport = findParentComponentOfClass<BouncingViewport>();
        if (viewport && viewport->getViewPositionY() != viewportPosHackY)
            viewport->setViewPosition(Point<int>(0, viewportPosHackY));
    }

    void updateItems()
    {
        if (isDragging)
            return;

        items.clear();

        for (auto const item : paletteTree) {
            auto const paletteItem = new PaletteItem(editor, this, item);
            addAndMakeVisible(items.add(paletteItem));
        }

        resized();
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (std::abs(e.getDistanceFromDragStart()) < 5 && !isDragging)
            return;

        isDragging = true;

        if (!draggedItem) {
            if (auto const* reorderButton = dynamic_cast<ReorderButton*>(e.originalComponent)) {
                draggedItem = static_cast<PaletteItem*>(reorderButton->getParentComponent());
                draggedItem->toFront(false);
                mouseDownPos = draggedItem->getPosition();
                draggedItem->reorderButton->setVisible(false);
                draggedItem->deleteButton.setVisible(false);
            }
        } else {
            // autoscroll the viewport when we are close. to. the. edge.
            auto const viewport = findParentComponentOfClass<BouncingViewport>();
            if (viewport->autoScroll(0, viewport->getLocalPoint(nullptr, e.getScreenPosition()).getY(), 0, 5)) {
                beginDragAutoRepeat(20);
            }

            auto const dragPos = mouseDownPos.translated(0, e.getDistanceFromDragStartY());
            auto const autoScrollOffset = Point<int>(0, viewportPosHackY - viewport->getViewPositionY());
            accumulatedOffsetY += autoScrollOffset;
            draggedItem->setTopLeftPosition(dragPos - accumulatedOffsetY);
            viewportPosHackY -= autoScrollOffset.getY();

            int const idx = items.indexOf(draggedItem);
            if (idx > 0 && draggedItem->getBounds().getCentreY() < items[idx - 1]->getBounds().getCentreY()) {
                items.swap(idx, idx - 1);
                paletteTree.moveChild(idx, idx - 1, nullptr);
                shouldAnimate = true;
                resized();
            } else if (idx < items.size() - 1 && draggedItem->getBounds().getCentreY() > items[idx + 1]->getBounds().getCentreY()) {
                items.swap(idx, idx + 1);
                paletteTree.moveChild(idx, idx + 1, nullptr);
                shouldAnimate = true;
                resized();
            }
        }
    }

    void mouseUp(MouseEvent const& e) override
    {
        if (draggedItem) {
            isDragging = false;
            draggedItem->deleteButton.setVisible(true);
            draggedItem = nullptr;
            shouldAnimate = true;
            resized();
        }
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (isItemShowingMenu || !isRealClickEvent(e))
            return;

        auto const viewport = findParentComponentOfClass<BouncingViewport>();
        viewportPosHackY = viewport->getViewPositionY();
        accumulatedOffsetY = { 0, 0 };
    }

    void showPasteButton(bool show)
    {
        pasteButton.setVisible(show);
    }

    AddItemButton pasteButton;

    PluginEditor* editor;
    ValueTree paletteTree;

    OwnedArray<PaletteItem> items;

    SafePointer<PaletteItem> draggedItem;
    Point<int> mouseDownPos;
    bool isDragging = false;
    bool isItemShowingMenu = false;

    bool shouldAnimate = false;

    int viewportPosHackY;
    Point<int> accumulatedOffsetY;
};

class PaletteSelector final : public TextButton {
public:
    PaletteSelector(String const& textToShow, ValueTree palette)
        : palette(palette)
    {
        setRadioGroupId(hash("palette"));
        setButtonText(textToShow);

        nameLabel.setText(textToShow, dontSendNotification);
        nameLabel.setJustificationType(Justification::centred);
        nameLabel.setFont(Fonts::getDefaultFont().withHeight(13.5f));
        nameLabel.setInterceptsMouseClicks(false, false);
        nameLabel.setColour(Label::backgroundColourId, Colours::transparentBlack);
        nameLabel.setColour(Label::outlineColourId, Colours::transparentBlack);
        nameLabel.setColour(Label::textWhenEditingColourId, findColour(TextButton::textColourOnId));
        nameLabel.setColour(Label::backgroundWhenEditingColourId, Colours::transparentBlack);
        nameLabel.setColour(TextEditor::focusedOutlineColourId, Colours::transparentBlack);
        nameLabel.setEditable(false, false, false);

        nameLabel.onEditorShow = [this] {
            if (auto* editor = nameLabel.getCurrentTextEditor()) {
                editor->setJustification(Justification::centred);
                editor->setColour(TextEditor::outlineColourId, Colours::transparentBlack);
                editor->setColour(TextEditor::focusedOutlineColourId, Colours::transparentBlack);
                editor->onTextChange = [this, editor]() {
                    auto const newText = editor->getText();
                    updateSize(newText);
                    onResize();
                };
            }
        };
        nameLabel.onEditorHide = [this] {
            auto const newText = nameLabel.getText();
            setButtonText(newText);
            updateSize(newText);
            onRename(newText);
        };

        addAndMakeVisible(nameLabel);

        updateSize(textToShow);
        updater.addAnimator(animator);
        setViewportIgnoreDragFlag(true);
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (e.mods.isRightButtonDown()) {
            PopupMenu menu;
            menu.addItem("Rename palette", [this] { showEditor(); });
            menu.addItem("Export palette", exportClicked);
            menu.addItem("Delete palette", deleteClicked);
            auto const position = e.getScreenPosition();
            menu.showMenuAsync(PopupMenu::Options().withTargetComponent(this).withTargetScreenArea(Rectangle<int>(position, position.translated(1, 1))));
            return;
        }
        TextButton::mouseDown(e);
    }

    void mouseDoubleClick(MouseEvent const& e) override
    {
        if (e.mods.isLeftButtonDown())
            showEditor();
    }

    void showEditor()
    {
        nameLabel.showEditor();
    }

    void setTextToShow(String const& text)
    {
        setButtonText(text);
        nameLabel.setText(text, dontSendNotification);
        updateSize(text);
    }

    void lookAndFeelChanged() override
    {
        nameLabel.setFont(Fonts::getDefaultFont().withHeight(13.5f));
        repaint();
    }

    void paint(Graphics& g) override
    {
        if (getToggleState() || isMouseOver()) {
            g.setColour(getThemeColours(*this).toolbarHoverColour);
            g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(2.0f), Corners::defaultCornerRadius);
        }

        auto const colour = findColour(getToggleState() ? TextButton::textColourOnId
                                                        : TextButton::textColourOffId)
                                .withMultipliedAlpha(isEnabled() ? 1.0f : 0.5f);
        nameLabel.setColour(Label::textColourId, colour);
    }

    void resized() override
    {
        nameLabel.setBounds(getLocalBounds());
    }

    ValueTree getTree() { return palette; }

    void animateToPosition(Rectangle<int> targetBounds)
    {
        animationStartBounds = getBounds();
        animationEndBounds = targetBounds;
        animator.start();
    }

    void cancelAnimation(Rectangle<int> targetBounds)
    {
        animator.complete();
        setBounds(targetBounds);
    }

    Rectangle<int> getTargetBounds()
    {
        return animator.isComplete() ? getBounds() : animationEndBounds;
    }

    std::function<void()> exportClicked = [] { };
    std::function<void()> deleteClicked = [] { };
    std::function<void(String const&)> onRename = [](String const&) { };
    std::function<void()> onResize = []() { };

private:
    void updateSize(String const& text)
    {
        setSize(CachedStringWidth<14>::calculateStringWidth(text) + 20, 26);
    }

    ValueTree palette;
    Label nameLabel;
    Rectangle<int> animationStartBounds, animationEndBounds;
    VBlankAnimatorUpdater updater { this };
    Animator animator = ValueAnimatorBuilder { }
                            .withEasing(Easings::createEaseInOut())
                            .withDurationMs(260)
                            .withValueChangedCallback([this](float v) {
                                auto start = std::make_tuple(animationStartBounds.getX(), animationStartBounds.getY(), animationStartBounds.getWidth(), animationStartBounds.getHeight());
                                auto end = std::make_tuple(animationEndBounds.getX(), animationEndBounds.getY(), animationEndBounds.getWidth(), animationEndBounds.getHeight());
                                auto const [x, y, w, h] = makeAnimationLimits(start, end).lerp(v);
                                setBounds(x, y, w, h);
                            })
                            .build();
};

class Palettes final : public Component
    , public ValueTree::Listener {
public:
    explicit Palettes(PluginEditor* e)
        : editor(e)
    {
        auto* settings = SettingsFile::getInstance();
        auto& state = settings->getProperty<VarArray>("palettes");
        bool const outdated = settings->getProperty<int>("palettes_version") < paletteVersion;

        // Back up palettes from older versions as importable files, then reset to the new defaults
        if (outdated && !state.isEmpty()) {
            auto const backupDir = ProjectInfo::appDataDir.getChildFile("Palettes Backup").getNonexistentSibling();
            backupDir.createDirectory();
            for (auto const& palette : state)
                backupDir.getChildFile(File::createLegalFileName(palette["name"].toString()) + ".pdpalette").getNonexistentSibling().replaceWithText(JSON::toString(palette));
            state.clear();
        }

        if (state.isEmpty()) {
            initialisePalettes(state);
        }

        populateValueTree(state);
        if (outdated)
            savePalettes();

        palettesTree.addListener(this);

        addButton.onClick = [this] {
            auto menu = new PopupMenu();
            menu->addItem(1, "New palette");
            menu->addItem(2, "Import palette");

            PopupMenu defaultPalettesMenu;

            for (auto& [name, palette] : defaultPalettes) {
                defaultPalettesMenu.addItem(name, [this, name = name, palette = palette] {
                    auto const existingTree = palettesTree.getChildWithProperty("Name", name);
                    if (existingTree.isValid()) {
                        showPalette(existingTree);
                    } else {
                        auto categoryTree = ValueTree("Category");
                        categoryTree.setProperty("Name", name, nullptr);

                        for (auto& [paletteName, patch] : palette) {
                            ValueTree paletteTree("Item");
                            paletteTree.setProperty("Name", paletteName, nullptr);
                            paletteTree.setProperty("Patch", patch, nullptr);
                            categoryTree.appendChild(paletteTree, nullptr);
                        }

                        // palettesTree.appendChild(categoryTree, nullptr);
                        newPalette(categoryTree);
                    }
                });
            }

            menu->addSubMenu("Add default palette", defaultPalettesMenu);

            auto* parent = ProjectInfo::canUseSemiTransparentWindows() ? editor->getCalloutAreaComponent() : nullptr;

            ArrowPopupMenu::showMenuAsync(menu, PopupMenu::Options().withMinimumWidth(100).withMaximumNumColumns(1).withTargetComponent(&addButton).withParentComponent(parent), [this, menu](int const result) {
                if (result == 1) {
                    auto newUntitledPalette = ValueTree("Palette");
                    newUntitledPalette.setProperty("Name", var("Untitled palette"), nullptr);
                    newPalette(newUntitledPalette);
                } else if (result == 2) {
                    Dialogs::showMultiOpenDialog([this](Array<URL> const& urls) {
                        for (auto const& url : urls) {
                            auto const result = url.getLocalFile();
                            if (!result.exists())
                                continue;

                            auto const paletteText = result.loadFileAsString();
                            ValueTree importedPalette;

                            var paletteContent = JSON::fromString(paletteText);
                            if(paletteContent.isObject())
                            {
                                importedPalette = paletteFromJSON(paletteContent);
                            }
                            else {
                                importedPalette = ValueTree::fromXml(paletteText);
                            }

                            if (!importedPalette.isValid())
                                continue;

                            importedPalette.setProperty("Name", var(result.getFileNameWithoutExtension()), nullptr);
                            newPalette(importedPalette);
                        }
                    },
                        true, false, "*.pdpalette", "PaletteLocation", getTopLevelComponent());
                }

                MessageManager::callAsync([menu, this] {
                    editor->showCalloutArea(false);
                    delete menu;
                }); }, ArrowPopupMenu::ArrowDirection::LeftRight);

            if (ProjectInfo::canUseSemiTransparentWindows()) {
                editor->showCalloutArea(true);
            }
        };

        currentPaletteList = std::make_unique<PaletteList>(e, palettesTree);
        viewport.setViewedComponent(currentPaletteList.get(), false);
        viewport.setScrollBarsShown(true, false, false, false);
        addAndMakeVisible(viewport);

        paletteBar.setVisible(true);
        addAndMakeVisible(paletteBar);

        addAndMakeVisible(searchInput);
        searchInput.setBackgroundColour(PlugDataColour::sidebarActiveBackgroundColourId);
        searchInput.setTextToShowWhenEmpty("Type to search palettes", getThemeColours(*this).sidebarTextColour.withAlpha(0.5f));
        searchInput.setJustification(Justification::centredLeft);
        searchInput.setBorder({ 1, 23, 5, 1 });
        searchInput.onTextChange = [this] {
            updateSearch(searchInput.getText());
        };

        paletteBar.addAndMakeVisible(addButton);

        setSize(300, 0);

        generatePalettes();
        if (paletteSelectors.size()) {
            paletteSelectors[0]->triggerClick();
        } else {
            showPalette(ValueTree());
        }
    }

    ~Palettes() override
    {
        savePalettes();
    }

    void updateSearch(String const& searchText)
    {
        if (searchText.isEmpty()) {
            paletteBar.setVisible(true);
            if (paletteSelectors.size()) {
                paletteSelectors[0]->triggerClick();
            } else {
                showPalette(ValueTree());
            }
            return;
        }

        paletteBar.setVisible(false);

        ValueTree searchResult = ValueTree("Search");
        for (auto category : palettesTree) {
            for (auto item : category) {
                if (item.getProperty("Name").toString().containsIgnoreCase(searchText)) {
                    searchResult.appendChild(item.createCopy(), nullptr);
                }
            }
        }
        showPalette(searchResult);
    }

    void populateValueTree(Array<var>& state)
    {
        palettesTree = ValueTree("Palettes");
        for (auto const& categoryVar : state) {
            palettesTree.appendChild(paletteFromJSON(categoryVar), nullptr);
        }
    }

    void initialisePalettes(Array<var>& state)
    {
        for (auto const& [name, palette] : defaultPalettes) {
            DynamicObject::Ptr categoryObj = new DynamicObject();
            categoryObj->setProperty("name", name);

            Array<var> items;
            for (auto const& [paletteName, patch] : palette) {
                DynamicObject::Ptr itemObj = new DynamicObject();
                itemObj->setProperty("name", paletteName);
                itemObj->setProperty("patch", patch);

                items.add(var(itemObj.get()));
            }

            categoryObj->setProperty("items", items);

            state.add(var(categoryObj.get()));
        }
    }

private:

    bool hitTest(int const x, int y) override
    {
        return x > 3;
    }

    void lookAndFeelChanged() override
    {
        resized();
    }

    void paintOverChildren(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        auto const backgroundColour = colours.sidebarBackgroundColour;
        auto const transparentColour = backgroundColour.withAlpha(0.0f);

        // Draw a gradient to fade the content out underneath the search input
        if (currentPaletteList) {
            auto const scrollOffset = viewport.canScrollVertically();
            g.setGradientFill(ColourGradient(backgroundColour, 0.0f, 26.0f, transparentColour, 0.0f, 42.0f, false));
            g.fillRect(Rectangle<int>(0, searchInput.getBottom(), getWidth() - scrollOffset, 12));
        }

        Fonts::drawIcon(g, Icons::Search, 2, 1, 32, colours.sidebarTextColour, 12);
    }

    void resized() override
    {
        constexpr int rowHeight = 26;
        constexpr int rowGap = 4;
        constexpr int tabSpacing = 4;
        constexpr int sidePadding = 5;
        constexpr int verticalPadding = 30;
        constexpr int addButtonWidth = 26;

        int const rightEdge = getWidth() - sidePadding;

        searchInput.setBounds(sidePadding, verticalPadding - 26, getWidth() - sidePadding * 2, 26);

        int categoriesHeight = verticalPadding;
        if (paletteBar.isVisible()) {
            int x = sidePadding;
            int y = verticalPadding + rowGap;
            int rows = 1;

            auto wrapIfNeeded = [&](int const w) {
                if (x > sidePadding && x + w > rightEdge) {
                    x = sidePadding;
                    y += rowHeight + rowGap;
                    rows++;
                }
            };

            for (auto* button : paletteSelectors) {
                auto const w = button->getWidth();
                wrapIfNeeded(w);
                auto bounds = Rectangle<int>(x, y, w, rowHeight);
                if (button != draggedTab && bounds != button->getTargetBounds()) {
                    if (shouldAnimate)
                        button->animateToPosition(bounds);
                    else
                        button->cancelAnimation(bounds);
                }
                x += w + tabSpacing;
            }

            wrapIfNeeded(addButtonWidth);
            addButton.toFront(false);
            addButton.setBounds(x, y, addButtonWidth, rowHeight);

            categoriesHeight = verticalPadding + rows * rowHeight + (rows - 1) * rowGap;
            paletteBar.setBounds(0, 0, getWidth(), categoriesHeight);
        }

        shouldAnimate = false;

        repaint();
        paletteBar.addMouseListener(this, true);

        if (currentPaletteList)
            currentPaletteList->setBounds(getLocalBounds().withHeight(currentPaletteList->getHeight()));
        viewport.setBounds(getLocalBounds().withTrimmedTop(categoriesHeight + rowGap));
    }

    void mouseUp(MouseEvent const& e) override
    {
        if (draggedTab) {
            draggedTab = nullptr;
            shouldAnimate = true;
            resized();
        }
    }

    void mouseDrag(MouseEvent const& e) override
    {
        if (e.getDistanceFromDragStart() < 5)
            return;

        if (!draggedTab) {
            if (auto* paletteSelector = dynamic_cast<PaletteSelector*>(e.originalComponent)) {
                draggedTab = paletteSelector;
                draggedTab->toFront(false);
                mouseDownPos = draggedTab->getPosition();
            }
            return;
        }

        auto newPosition = mouseDownPos.translated(e.getDistanceFromDragStartX(), e.getDistanceFromDragStartY());
        newPosition.y = std::max(30, static_cast<int>(newPosition.y / 30) * 30) + 4; // snap to rows
        newPosition.x = std::clamp(newPosition.x, draggedTab->getWidth() / -2, (getWidth() - draggedTab->getWidth()) + 1);
        draggedTab->setTopLeftPosition(newPosition);

        auto const dragCentre = draggedTab->getBounds().getCentre();
        int const idx = paletteSelectors.indexOf(draggedTab);

        // Check previous neighbour
        if (idx > 0) {
            auto const& prev = paletteSelectors[idx - 1]->getBounds();
            bool const shouldSwap = dragCentre.y < prev.getY()
                || (dragCentre.y < prev.getBottom() && dragCentre.x < prev.getCentreX());
            if (shouldSwap) {
                paletteSelectors.swap(idx, idx - 1);
                palettesTree.moveChild(idx, idx - 1, nullptr);
                shouldAnimate = true;
                resized();
                return;
            }
        }

        // Check next neighbour
        if (idx < paletteSelectors.size() - 1) {
            auto const& next = paletteSelectors[idx + 1]->getBounds();
            bool const shouldSwap = dragCentre.y > next.getBottom()
                || (dragCentre.y > next.getY() && dragCentre.x > next.getCentreX());
            if (shouldSwap) {
                paletteSelectors.swap(idx, idx + 1);
                palettesTree.moveChild(idx, idx + 1, nullptr);
                shouldAnimate = true;
                resized();
            }
        }
    }

    void showPalette(ValueTree paletteToShow)
    {
        if (!paletteToShow.isValid()) {
            for (auto* button : paletteSelectors) {
                button->setToggleState(false, dontSendNotification);
            }

            viewport.setViewedComponent(nullptr, false);
            currentPaletteList.reset();
        } else {
            currentPaletteList = std::make_unique<PaletteList>(editor, paletteToShow);
            currentPaletteList->showPasteButton(paletteToShow.getType() != Identifier("Search"));
            viewport.setViewedComponent(currentPaletteList.get(), false);
        }

        resized();

        if (auto* parent = getParentComponent())
            parent->resized();
    }

    ValueTree paletteFromJSON(var palette)
    {
        if (auto* categoryObj = palette.getDynamicObject()) {
            ValueTree result("Category");
            result.setProperty("Name", categoryObj->getProperty("name"), nullptr);
            auto itemsVar = categoryObj->getProperty("items");

            if (auto* itemsArray = itemsVar.getArray()) {
                for (auto const& itemVar : *itemsArray) {
                    if (auto* itemObj = itemVar.getDynamicObject()) {
                        ValueTree itemTree("Item");
                        itemTree.setProperty("Name", itemObj->getProperty("name"), nullptr);
                        itemTree.setProperty("Patch", itemObj->getProperty("patch"), nullptr);
                        if (itemObj->hasProperty("bg_color")) {
                            auto colourString = itemObj->getProperty("bg_color").toString();
                            if (colourString.startsWithChar('#')) {
                                colourString = colourString.substring(1);
                                if (colourString.length() == 6)
                                    colourString = "ff" + colourString;
                            }
                            itemTree.setProperty("BgColor", Colour::fromString(colourString).toString(), nullptr);
                        }

                        result.appendChild(itemTree, nullptr);
                    }
                }
            }

            return result;
        }

        return ValueTree();
    }

    var paletteToJSON(ValueTree palette)
    {
        DynamicObject::Ptr paletteObject = new DynamicObject();
        paletteObject->setProperty("name", palette.getProperty("Name"));

        Array<var> items;
        for (auto item : palette) {
            DynamicObject::Ptr itemObj = new DynamicObject();
            itemObj->setProperty("name", item.getProperty("Name"));
            itemObj->setProperty("patch", item.getProperty("Patch"));
            if (item.hasProperty("BgColor"))
                itemObj->setProperty("bg_color", "#" + Colour::fromString(item.getProperty("BgColor").toString()).toDisplayString(false));

            items.add(var(itemObj.get()));
        }

        paletteObject->setProperty("items", items);
        return var(paletteObject.get());
    }

    void savePalettes()
    {
        Array<var> categories;
        for (auto category : palettesTree) {
            categories.add(paletteToJSON(category));
        }

        SettingsFile::getInstance()->setProperty("palettes", var(categories));
        SettingsFile::getInstance()->setProperty("palettes_version", var(paletteVersion));
    }

    void generatePalettes()
    {
        for (auto const palette : palettesTree) {
            newPalette(palette, true);
        }
        resized();
    }

    void valueTreePropertyChanged(ValueTree& treeWhosePropertyHasChanged, Identifier const& property) override
    {
        savePalettes();
        if (property == Identifier("Name")) {
            for (auto const paletteSelector : paletteSelectors) {
                if (paletteSelector->getTree() == treeWhosePropertyHasChanged) {
                    paletteSelector->setTextToShow(treeWhosePropertyHasChanged.getPropertyAsValue("Name", nullptr).toString());
                    resized();
                }
            }
        }
    }

    void valueTreeChildAdded(ValueTree& parentTree, ValueTree& childWhichHasBeenAdded) override
    {
        savePalettes();
    }

    void valueTreeChildRemoved(ValueTree& parentTree, ValueTree& childWhichHasBeenRemoved, int indexFromWhichChildWasRemoved) override
    {
        savePalettes();
    }

    void valueTreeChildOrderChanged(ValueTree&, int, int) override
    {
        savePalettes();
    }

    void valueTreeParentChanged(ValueTree&) override
    {
        savePalettes();
    }

    void newPalette(ValueTree newPaletteTree, bool const construct = false)
    {
        palettesTree.appendChild(newPaletteTree, nullptr);
        auto const title = newPaletteTree.getPropertyAsValue("Name", nullptr).toString();
        auto* button = paletteSelectors.add(new PaletteSelector(title, newPaletteTree));
        button->onClick = [this, button, newPaletteTree] {
            button->setToggleState(true, dontSendNotification);
            savePalettes();
            showPalette(newPaletteTree);
        };

        button->exportClicked = [this, newPaletteTree] {
            auto paletteContent = JSON::toString(paletteToJSON(newPaletteTree));
            Dialogs::showSaveDialog([paletteContent](URL const& url) {
                auto result = url.getLocalFile();
                if (result.getParentDirectory().exists()) {
                    result = result.withFileExtension(".pdpalette");
                    result.replaceWithText(paletteContent);
                }
            },
                "*.pdpalette", "PaletteLocation", getTopLevelComponent());
        };

        button->deleteClicked = [this, newPaletteTree] {
            for (int i = 0; i < paletteSelectors.size(); i++) {
                auto* paletteSelector = paletteSelectors[i];
                if (paletteSelector->getTree() == newPaletteTree) {
                    paletteSelector->setVisible(false);
                    if (i > 0) {
                        showPalette(paletteSelectors[i - 1]->getTree());
                        paletteSelectors[i - 1]->setToggleState(true, dontSendNotification);
                    } else if (i == 0 && paletteSelectors.size() > 1) {
                        showPalette(paletteSelectors[i + 1]->getTree());
                        paletteSelectors[i + 1]->setToggleState(true, dontSendNotification);
                    } else
                        showPalette(ValueTree());
                    paletteSelectors.removeObject(paletteSelector);
                }
            }
            palettesTree.removeChild(newPaletteTree, nullptr);
            resized();
        };

        button->onRename = [this, newPaletteTree](String const& newName) mutable {
            newPaletteTree.setProperty("Name", newName, nullptr);
            resized();
        };

        button->onResize = [this]() mutable {
            resized();
        };

        paletteBar.addAndMakeVisible(button);

        if (!construct) {
            paletteSelectors.getLast()->triggerClick();
            resized();
        }
    }

    PluginEditor* editor;

    ValueTree objectTree;
    ValueTree palettesTree;

    Point<int> mouseDownPos;
    SafePointer<PaletteSelector> draggedTab = nullptr;

    std::unique_ptr<PaletteList> currentPaletteList;
    ValueTree paletteTree;
    BouncingViewport viewport;

    SearchEditor searchInput;
    Component paletteBar;

    MainToolbarButton addButton = MainToolbarButton(Icons::Add);

    OwnedArray<PaletteSelector> paletteSelectors;

    bool shouldAnimate = false;

    UnorderedMap<String, UnorderedMap<String, String>> defaultPalettes = {
        { "Generators",
            {
                { "vco", "#X obj 0 0 vco.m~" },
                { "super osc", "#X obj 0 0 superosc.m~" },
                { "lfo", "#X obj 0 0 lfo.m~" },
                { "noise", "#X obj 0 0 noise.m~" },
                { "plaits", "#X obj 0 0 plaits.m~" },
                { "6 operator FM", "#X obj 0 0 pm6.m~" },
                { "signal generator", "#X obj 0 0 sig.m~" },
                { "gendyn osc", "#X obj 0 0 gendyn.m~" },
                { "pluck", "#X obj 0 0 pluck.m~" },
                { "brane", "#X obj 0 0 brane.m~" },
                { "sfont", "#X obj 0 0 sfont.m~" },
                { "adsr", "#X obj 0 0 adsr.m~" },
            } },
        { "Filters",
            {
                { "vcf", "#X obj 0 0 vcf.m~" },
            } },
        { "Effects",
            {
                { "delay", "#X obj 0 0 delay.m~" },
                { "chorus", "#X obj 0 0 chorus.m~" },
                { "phaser", "#X obj 0 0 phaser.m~" },
                { "flanger", "#X obj 0 0 flanger.m~" },
                { "drive", "#X obj 0 0 drive.m~" },
                { "bitcrusher", "#X obj 0 0 crush.m~" },
                { "reverb", "#X obj 0 0 plate.rev.m~" },
                { "vca", "#X obj 0 0 vca.m~" },
                { "vca2", "#X obj 0 0 vca2.m~" },
                { "ringmod", "#X obj 0 0 rm.m~" },
                { "level", "#X obj 0 0 level.m~" },
            } },
        { "Sequencers",
            {
                { "sequencer", "#X obj 0 0 seq.m~" },
                { "8-step sequencer", "#X obj 0 0 seq8.m" },
            } },
        { "Extra",
            {
                { "presets", "#X obj 0 0 presets.m" },
            } }
    };

    static constexpr int paletteVersion = 2;
};
