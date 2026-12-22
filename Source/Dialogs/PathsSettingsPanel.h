/*
// Copyright (c) 2021-2023 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

// Draws a trigger button in the style of the PropertiesPanel, though it's meant to be used outside PropertiesPanel itself
class ActionButton final : public Component {

    bool mouseIsOver = false;
    bool roundTop;

public:
    ActionButton(String iconToShow, String textToShow, bool const roundOnTop = false)
        : roundTop(roundOnTop)
        , icon(std::move(iconToShow))
        , text(std::move(textToShow))
    {
    }

    std::function<void()> onClick = [] { };

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        auto const bounds = getLocalBounds();
        auto textBounds = bounds;
        auto const iconBounds = textBounds.removeFromLeft(textBounds.getHeight());

        auto const colour = colours.panelTextColour;
        if (mouseIsOver) {
            g.setColour(colours.panelActiveBackgroundColour);

            Path p;
            p.addRoundedRectangle(bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight(), Corners::largeCornerRadius, Corners::largeCornerRadius, roundTop, roundTop, true, true);
            g.fillPath(p);
        }

        Fonts::drawIcon(g, icon, iconBounds, colour, 12);
        Fonts::drawText(g, text, textBounds, colour, 15);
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
        if (!isRealClickEvent(e))
            return;

        onClick();
    }

    String icon;
    String text;
};

class SearchPathPanel final : public Component
    , public TextEditor::Listener
    , public FileDragAndDropTarget
    , private ListBoxModel {
public:
    static constexpr int rowHeight = PropertiesPanelProperty::defaultHeight;
    static constexpr int listY = 94;

    std::unique_ptr<Dialog> confirmationDialog;

    std::function<void()> onChange = [] { };

    /** Creates an empty FileSearchPathListObject. */
    SearchPathPanel()
    {
        listBox.setOutlineThickness(0);
        listBox.setRowHeight(rowHeight);

        listBox.setModel(this);
        addAndMakeVisible(listBox);
        listBox.setColour(ListBox::backgroundColourId, Colours::transparentBlack);
        listBox.setColour(ListBox::outlineColourId, Colours::transparentBlack);

        addAndMakeVisible(addButton);
        addButton.onClick = [this] { addPath(); };

        removeButton.setTooltip("Remove search path");
        addAndMakeVisible(removeButton);
        removeButton.onClick = [this] { deleteSelected(); };
        removeButton.setConnectedEdges(12);

        changeButton.setTooltip("Edit search path");
        addAndMakeVisible(changeButton);
        changeButton.setConnectedEdges(12);
        changeButton.onClick = [this] { editSelected(); };

        upButton.setTooltip("Move selection up");
        addAndMakeVisible(upButton);
        upButton.setConnectedEdges(12);
        upButton.onClick = [this] { moveSelection(-1); };

        downButton.setTooltip("Move selection down");
        addAndMakeVisible(downButton);
        downButton.setConnectedEdges(12);
        downButton.onClick = [this] { moveSelection(1); };

        addChildComponent(editor);
        editor.addListener(this);

        editor.setColour(TextEditor::backgroundColourId, getThemeColours(*this).panelActiveBackgroundColour);
        editor.setColour(TextEditor::focusedOutlineColourId, Colours::transparentBlack);
        editor.setColour(TextEditor::outlineColourId, Colours::transparentBlack);

        editor.setFont(Fonts::getDefaultFont(15));

        addAndMakeVisible(resetButton);
        resetButton.onClick = [this] {
            Dialogs::showMultiChoiceDialog(&confirmationDialog, findParentComponentOfClass<Dialog>(), "Are you sure you want to reset all the search paths?",
                [this](int const result) {
                    if (result == 1)
                        return;

                    paths.clear();

                    for (auto const& dir : pd::Library::defaultPaths) {
                        paths.add(dir.getFullPathName());
                    }

                    internalChange();
                }, { "Reset", "Cancel" }, Icons::Warning, 0);
        };

        listBox.getViewport()->setScrollBarsShown(false, false, false, false);

        // Load state from settings file
        externalChange();
    }

    int getNumRows() override
    {
        return paths.size();
    }

    std::pair<int, int> getContentXAndWidth() const
    {
        auto desiredContentWidth = 600;
        auto marginWidth = (getWidth() - desiredContentWidth) / 2;
        return { marginWidth, desiredContentWidth };
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        auto [x, width] = getContentXAndWidth();
        int const height = (getNumRows() + 1) * rowHeight;

        // Draw area behind reset button
        auto const resetButtonBounds = resetButton.getBounds();

        StackShadow::drawShadowForRect(g, resetButtonBounds, Corners::largeCornerRadius, StackShadow::Card);

        g.setColour(colours.panelForegroundColour);
        g.fillRoundedRectangle(resetButtonBounds.toFloat(), Corners::largeCornerRadius);

        g.setColour(colours.toolbarOutlineColour);
        g.drawRoundedRectangle(resetButtonBounds.toFloat(), Corners::largeCornerRadius, 1.0f);

        // Draw area behind properties
        auto const propertyBounds = Rectangle<int>(x, listY, width, height);

        StackShadow::drawShadowForRect(g, propertyBounds, Corners::largeCornerRadius, StackShadow::Card);

        g.setColour(colours.panelForegroundColour);
        g.fillRoundedRectangle(propertyBounds.toFloat(), Corners::largeCornerRadius);

        g.setColour(colours.toolbarOutlineColour);
        g.drawRoundedRectangle(propertyBounds.toFloat(), Corners::largeCornerRadius, 1.0f);

        Fonts::drawStyledText(g, "Search paths", x, 0, width - 4, 36.0f, findColour(PropertyComponent::labelTextColourId), Semibold, 15.0f);
    }

    void paintListBoxItem(int const rowNumber, Graphics& g, int const width, int const height, bool const rowIsSelected) override
    {
        auto const& colours = getThemeColours(*this);

        auto [x, newWidth] = getContentXAndWidth();

        if (rowIsSelected) {

            bool const roundTop = rowNumber == 0;
            Path p;
            p.addRoundedRectangle(x, 0.0f, newWidth, height, Corners::largeCornerRadius, Corners::largeCornerRadius, roundTop, roundTop, false, false);

            g.setColour(colours.panelActiveBackgroundColour);
            g.fillPath(p);
        }

        g.setColour(colours.toolbarOutlineColour.withAlpha(0.5f));
        g.drawHorizontalLine(height - 1.0f, x, x + newWidth);

        Fonts::drawText(g, paths[rowNumber], x + 12, 0, width - 9, height, colours.panelTextColour, 15);
    }

    void deleteKeyPressed(int const row) override
    {
        if (isPositiveAndBelow(row, paths.size())) {
            paths.remove(row);
            internalChange();
        }
    }

    void returnKeyPressed(int const row) override
    {
        if (!changeButton.isEnabled())
            return;

        editor.setVisible(true);
        editor.grabKeyboardFocus();
        editor.setText(paths[listBox.getSelectedRow()]);
        editor.selectAll();

        rowBeingEdited = row;

        resized();
        repaint();
    }

    void listBoxItemDoubleClicked(int const row, MouseEvent const&) override
    {
        returnKeyPressed(row);
    }

    void selectedRowsChanged(int lastRowSelected) override
    {
        updateButtons();
    }

    void resized() override
    {
        listBox.setBounds(0, listY, getWidth(), getHeight() - listY);

        auto [x, width] = getContentXAndWidth();
        resetButton.setBounds(x, 39, width, rowHeight);

        if (editor.isVisible()) {
            auto const selectionBounds = listBox.getRowPosition(listBox.getSelectedRow(), true) + listBox.getPosition();
            editor.setBounds(x + 6, selectionBounds.getY() + 2, width - 12, selectionBounds.getHeight() - 2);
        }

        updateButtons();
    }

    bool isInterestedInFileDrag(StringArray const&) override
    {
        return true;
    }

    void filesDropped(StringArray const& filenames, int x, int y) override
    {
        for (int i = filenames.size(); --i >= 0;) {
            File const f(filenames[i]);
            if (f.isDirectory()) {
                paths.add(f.getFullPathName());
                internalChange();
            }
        }
    }

private:
    void externalChange()
    {
        paths.clear();

        for (auto& child : SettingsFile::getInstance()->getProperty<VarArray>("paths")) {
            auto path = child.toString();
            if (path.isNotEmpty())
                paths.add(path);
        }

        listBox.updateContent();
        listBox.repaint();
        updateButtons();
        onChange();
    }
    void internalChange()
    {
        auto& pathsTree = SettingsFile::getInstance()->getProperty<VarArray>("paths");
        pathsTree.clear();

        for (auto const& path : paths) {
            auto dir = File(path);
            if (dir.isDirectory()) {
                pathsTree.add(dir.getFullPathName());
            }
        }

        listBox.updateContent();
        listBox.repaint();
        updateButtons();
        onChange();
    }

    void updateButtons()
    {
        bool const anythingSelected = listBox.getNumSelectedRows() > 0;

        bool const readOnlyPath = pd::Library::defaultPaths.contains(paths[listBox.getSelectedRow()]);

        removeButton.setVisible(anythingSelected);
        changeButton.setVisible(anythingSelected);
        upButton.setVisible(anythingSelected);
        downButton.setVisible(anythingSelected);

        removeButton.setEnabled(!readOnlyPath);
        changeButton.setEnabled(!readOnlyPath);

        if (anythingSelected) {
            auto selectionBounds = listBox.getRowPosition(listBox.getSelectedRow(), false) + listBox.getPosition();
            selectionBounds = selectionBounds.reduced(0, 2);
            auto const buttonHeight = selectionBounds.getHeight();

            selectionBounds.removeFromRight(50);

            removeButton.setBounds(selectionBounds.removeFromRight(buttonHeight));
            changeButton.setBounds(selectionBounds.removeFromRight(buttonHeight));

            downButton.setBounds(selectionBounds.removeFromRight(buttonHeight));
            upButton.setBounds(selectionBounds.removeFromRight(buttonHeight));
        }

        auto [x, width] = getContentXAndWidth();

        auto const addButtonBounds = Rectangle<int>(x, listY + getNumRows() * rowHeight, width, rowHeight);
        addButton.setBounds(addButtonBounds);
    }

    void addPath()
    {
        Dialogs::showOpenDialog([this](URL const& url) {
            auto const result = url.getLocalFile();
            if (result.exists()) {
                paths.addIfNotAlreadyThere(result.getFullPathName(), listBox.getSelectedRow());
                internalChange();
            }
        },
            false, true, "", "PathBrowser", getTopLevelComponent());
    }

    void deleteSelected()
    {
        deleteKeyPressed(listBox.getSelectedRow());
        internalChange();
    }

    void editSelected()
    {
        if (!changeButton.isEnabled())
            return;

        auto row = listBox.getSelectedRow();

        Dialogs::showOpenDialog([this, row](URL const& url) {
            auto const result = url.getLocalFile();
            if (result.exists()) {
                paths.remove(row);
                paths.addIfNotAlreadyThere(result.getFullPathName(), row);
                internalChange();
            }
        },
            false, true, "", "PathBrowser", getTopLevelComponent());

        internalChange();
    }

    void moveSelection(int const delta)
    {
        jassert(delta == -1 || delta == 1);
        auto const currentRow = listBox.getSelectedRow();

        if (isPositiveAndBelow(currentRow, paths.size())) {
            auto const newRow = jlimit(0, paths.size() - 1, currentRow + delta);
            if (currentRow != newRow) {
                paths.move(currentRow, newRow);
                listBox.selectRow(newRow);
                internalChange();
            }
        }
    }

    void textEditorReturnKeyPressed(TextEditor& ed) override
    {
        if (isPositiveAndBelow(rowBeingEdited, paths.size())) {
            paths.set(rowBeingEdited, editor.getText());
            editor.setVisible(false);
            internalChange();
            rowBeingEdited = -1;
        }
    }

    void textEditorFocusLost(TextEditor& ed) override
    {
        if (isPositiveAndBelow(rowBeingEdited, paths.size())) {
            paths.set(rowBeingEdited, editor.getText());
            editor.setVisible(false);
            internalChange();
            rowBeingEdited = -1;
        }
    }

    TextEditor editor;
    int rowBeingEdited = -1;

    StringArray paths;
    File defaultBrowseTarget;

    ListBox listBox;

    SmallIconButton upButton = SmallIconButton(Icons::Up);
    SmallIconButton downButton = SmallIconButton(Icons::Down);

    ActionButton addButton = ActionButton(Icons::Add, "Add search path");
    ActionButton resetButton = ActionButton(Icons::Reset, "Reset to default search paths", true);
    SmallIconButton removeButton = SmallIconButton(Icons::Clear);
    SmallIconButton changeButton = SmallIconButton(Icons::Edit);

    ValueTree tree;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SearchPathPanel)
};

class LibraryLoadPanel final : public Component
    , public TextEditor::Listener
    , private ListBoxModel {

public:
    static constexpr int rowHeight = PropertiesPanelProperty::defaultHeight;

    std::unique_ptr<Dialog> confirmationDialog;
    std::function<void()> onChange = [] { };

    LibraryLoadPanel()
    {
        listBox.setOutlineThickness(0);
        listBox.setRowHeight(rowHeight);

        listBox.setModel(this);
        addAndMakeVisible(listBox);
        listBox.setColour(ListBox::backgroundColourId, Colours::transparentBlack);
        listBox.setColour(ListBox::outlineColourId, Colours::transparentBlack);

        addAndMakeVisible(addButton);
        addButton.onClick = [this] { addLibrary(); };

        removeButton.setTooltip("Remove library");
        addAndMakeVisible(removeButton);
        removeButton.onClick = [this] { deleteSelected(); };
        removeButton.setConnectedEdges(12);

        changeButton.setTooltip("Edit library");
        addAndMakeVisible(changeButton);
        changeButton.setConnectedEdges(12);
        changeButton.onClick = [this] { editSelected(); };

        addChildComponent(editor);
        editor.addListener(this);

        editor.setColour(TextEditor::backgroundColourId, getThemeColours(*this).panelActiveBackgroundColour);
        editor.setColour(TextEditor::focusedOutlineColourId, Colours::transparentBlack);
        editor.setColour(TextEditor::outlineColourId, Colours::transparentBlack);

        editor.setFont(Fonts::getDefaultFont(15));

        listBox.getViewport()->setScrollBarsShown(false, false, false, false);

        // Load state from settings file
        externalChange();
    }

    int getNumRows() override
    {
        return librariesToLoad.size();
    }

    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        auto [x, width] = getContentXAndWidth();
        int const height = (getNumRows() + 1) * rowHeight;

        auto const propertyBounds = Rectangle<int>(x, 40.0f, width, height);

        StackShadow::drawShadowForRect(g, propertyBounds, Corners::largeCornerRadius, StackShadow::Card);

        g.setColour(colours.panelForegroundColour);
        g.fillRoundedRectangle(propertyBounds.toFloat(), Corners::largeCornerRadius);

        g.setColour(colours.toolbarOutlineColour);
        g.drawRoundedRectangle(propertyBounds.toFloat(), Corners::largeCornerRadius, 1.0f);

        Fonts::drawStyledText(g, "Libraries to load", x, 0, width - 4, 36.0f, findColour(PropertyComponent::labelTextColourId), Semibold, 15.0f);
    }

    std::pair<int, int> getContentXAndWidth() const
    {
        auto desiredContentWidth = 600;
        auto marginWidth = (getWidth() - desiredContentWidth) / 2;
        return { marginWidth, desiredContentWidth };
    }

    void paintListBoxItem(int const rowNumber, Graphics& g, int const width, int const height, bool const rowIsSelected) override
    {
        auto const& colours = getThemeColours(*this);

        auto [x, newWidth] = getContentXAndWidth();

        if (rowIsSelected) {
            bool const roundTop = rowNumber == 0;
            Path p;
            p.addRoundedRectangle(x, 0.0f, newWidth, height, Corners::largeCornerRadius, Corners::largeCornerRadius, roundTop, roundTop, false, false);

            g.setColour(colours.panelActiveBackgroundColour);
            g.fillPath(p);
        }

        g.setColour(colours.toolbarOutlineColour.withAlpha(0.5f));
        g.drawHorizontalLine(height - 1.0f, x, x + newWidth);

        Fonts::drawText(g, librariesToLoad[rowNumber], x + 12, 0, width - 9, height, colours.panelTextColour, 15);
    }

    void deleteKeyPressed(int const row) override
    {
        if (isPositiveAndBelow(row, librariesToLoad.size())) {
            librariesToLoad.remove(row);
            internalChange();
        }
    }

    void returnKeyPressed(int const row) override
    {
        editor.setVisible(true);
        editor.grabKeyboardFocus();
        editor.setText(librariesToLoad[listBox.getSelectedRow()]);
        editor.selectAll();

        rowBeingEdited = row;

        resized();
        repaint();
    }

    void listBoxItemDoubleClicked(int const row, MouseEvent const&) override
    {

        returnKeyPressed(row);
    }

    void selectedRowsChanged(int lastRowSelected) override
    {
        updateButtons();
    }

    void resized() override
    {
        constexpr int titleHeight = 40;
        listBox.setBounds(0, titleHeight, getWidth(), getHeight());

        if (editor.isVisible()) {
            auto [x, width] = getContentXAndWidth();
            auto const selectionBounds = listBox.getRowPosition(listBox.getSelectedRow(), true) + listBox.getPosition();
            editor.setBounds(x + 6, selectionBounds.getY() + 2, width - 12, selectionBounds.getHeight() - 2);
        }

        updateButtons();
    }

    void externalChange()
    {
        librariesToLoad.clear();

        for (auto& child : SettingsFile::getInstance()->getProperty<VarArray>("libraries")) {
            auto library = child.toString();
            if (library.isNotEmpty())
                librariesToLoad.add(library);
        }

        listBox.updateContent();
        listBox.repaint();
        updateButtons();
        onChange();
    }
    void internalChange()
    {
        auto& librariesTree = SettingsFile::getInstance()->getProperty<VarArray>("libraries");
        librariesTree.clear();

        for (auto const& name : librariesToLoad) {
            if (name.isNotEmpty()) {
                librariesTree.add(name);
            }
        }

        listBox.updateContent();
        listBox.repaint();
        updateButtons();
        onChange();
    }

    void updateButtons()
    {
        bool const anythingSelected = listBox.getNumSelectedRows() > 0;

        removeButton.setVisible(anythingSelected);
        changeButton.setVisible(anythingSelected);

        if (anythingSelected) {
            auto selectionBounds = listBox.getRowPosition(listBox.getSelectedRow(), false) + listBox.getPosition();
            selectionBounds = selectionBounds.reduced(0, 2);
            auto const buttonHeight = selectionBounds.getHeight();

            selectionBounds.removeFromRight(50);

            removeButton.setBounds(selectionBounds.removeFromRight(buttonHeight));
            changeButton.setBounds(selectionBounds.removeFromRight(buttonHeight));
        }

        auto [x, width] = getContentXAndWidth();

        auto const addButtonBounds = Rectangle<int>(x, 40 + getNumRows() * rowHeight, width, rowHeight);

        addButton.setBounds(addButtonBounds);
    }

    void addLibrary()
    {
        librariesToLoad.add("");
        internalChange();
        listBox.selectRow(librariesToLoad.size() - 1, true);
        returnKeyPressed(librariesToLoad.size() - 1);
    }

    void deleteSelected()
    {
        deleteKeyPressed(listBox.getSelectedRow());
        internalChange();
    }

    void editSelected()
    {
        returnKeyPressed(listBox.getSelectedRow());
        internalChange();
    }

    void textEditorReturnKeyPressed(TextEditor& ed) override
    {
        if (isPositiveAndBelow(rowBeingEdited, librariesToLoad.size())) {
            librariesToLoad.set(rowBeingEdited, editor.getText());
            editor.setVisible(false);
            internalChange();
            rowBeingEdited = -1;
        }
    }

    void textEditorFocusLost(TextEditor& ed) override
    {
        if (isPositiveAndBelow(rowBeingEdited, librariesToLoad.size())) {
            librariesToLoad.set(rowBeingEdited, editor.getText());
            editor.setVisible(false);
            internalChange();
            rowBeingEdited = -1;
        }
    }

private:
    StringArray librariesToLoad;

    ListBox listBox;

    ActionButton addButton = ActionButton(Icons::Add, "Add library to load on startup");
    SmallIconButton removeButton = SmallIconButton(Icons::Clear);
    SmallIconButton changeButton = SmallIconButton(Icons::Edit);

    ValueTree tree;

    TextEditor editor;
    int rowBeingEdited = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LibraryLoadPanel)
};

class EnableGemToggle : public Component {
public:
    EnableGemToggle()
        : boolComponent("Enable GEM", SettingsFile::getInstance()->getPropertyAsValue("enable_gem"), { "No", "Yes" })
    {
        addAndMakeVisible(boolComponent);
    }

private:
    void paint(Graphics& g) override
    {
        auto const& colours = getThemeColours(*this);

        Fonts::drawStyledText(g, "GEM", 4, 0, getWidth() - 4, 26, colours.panelTextColour, Semibold, 14.5f);

        auto b = getCardBounds();
        StackShadow::drawShadowForRect(g, b, Corners::largeCornerRadius, StackShadow::Card);

        g.setColour(colours.panelForegroundColour);
        g.fillRoundedRectangle(b.toFloat(), Corners::largeCornerRadius);

        g.setColour(colours.toolbarOutlineColour);
        g.drawRoundedRectangle(b.toFloat(), Corners::largeCornerRadius, 1.0f);
    }

    void resized() override
    {
        boolComponent.setBounds(getCardBounds());
    }

    // Leaves room below the card for its shadow
    Rectangle<int> getCardBounds() const
    {
        return getLocalBounds().withTrimmedTop(30).withTrimmedBottom(8).reduced(4, 0);
    }

    PropertiesPanel::BoolComponent boolComponent;
};

class PathsSettingsPanel final : public SettingsDialogPanel
    , public ComponentListener {
public:
    PathsSettingsPanel()
    {
        container.addAndMakeVisible(searchPathsPanel);
        container.addAndMakeVisible(libraryLoadPanel);
#if ENABLE_GEM
        container.addAndMakeVisible(enableGemToggle);
#endif

        searchPathsPanel.onChange = [this] {
            updateBounds();
            SettingsFile::getInstance()->triggerSettingsChange("paths");
        };

        libraryLoadPanel.onChange = [this] {
            updateBounds();
            SettingsFile::getInstance()->triggerSettingsChange("libraries");
        };

        container.setVisible(true);
        viewport.setViewedComponent(&container, false);

        addAndMakeVisible(viewport);
        resized();

        viewport.setScrollBarsShown(true, false, false, false);
    }

private:
    void updateBounds()
    {
        int topY = 0;

    #if ENABLE_GEM
        auto toggleArea = getLocalBounds().withTrimmedTop(4).removeFromTop(86);
        enableGemToggle.setBounds(toggleArea.reduced(41, 6));
        topY = toggleArea.getBottom() - 12; // preserves the 78px offset when enabled (90 - 12 = 78)
    #endif

        const int searchPathsHeight = SearchPathPanel::listY + 10
            + (searchPathsPanel.getNumRows() + 1) * SearchPathPanel::rowHeight;
        searchPathsPanel.setBounds(0, topY, getWidth(), searchPathsHeight);

        const int libraryLoadHeight = 52
            + (libraryLoadPanel.getNumRows() + 1) * LibraryLoadPanel::rowHeight;
        libraryLoadPanel.setBounds(libraryLoadPanel.getX(), searchPathsPanel.getBottom(), getWidth(), libraryLoadHeight);

        container.setBounds(getLocalBounds()
            .getUnion(searchPathsPanel.getBounds())
            .getUnion(libraryLoadPanel.getBounds()));
    }

    void resized() override
    {
        viewport.setBounds(getLocalBounds());
        updateBounds();
    }
#if ENABLE_GEM
    EnableGemToggle enableGemToggle;
#endif

    SearchPathPanel searchPathsPanel;
    LibraryLoadPanel libraryLoadPanel;

    Component container;
    BouncingViewport viewport;
};
