/*
 // Copyright (c) 2024 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
*/

#pragma once
#include "NVGSurface.h"
#include "Utility/Autosave.h"
#include "Utility/Fonts.h"
#include "Utility/NVGGraphicsContext.h"
#include "Utility/NVGUtils.h"
#include "Components/BouncingViewport.h"
#include "Utility/PatchInfo.h"

class WelcomePanel final : public Component
    , public NVGComponent
    , public AsyncUpdater {
    using PatchSilhouette = SmallArray<Rectangle<int>>;

    class ContentComponent final : public Component {
        WelcomePanel& panel;
        Rectangle<int> clearButtonBounds;
        bool isHoveringClearButton = false;

    public:
        explicit ContentComponent(WelcomePanel& panel)
            : panel(panel)
        {
        }

        void paint(Graphics& g) override
        {
            auto const& colours = getThemeColours(*this);

            if (panel.currentTab == Home && panel.searchQuery.isEmpty()) {
                if (panel.recentlyOpenedTiles.isEmpty()) {
                    g.setFont(Fonts::getBoldFont().withPointHeight(34.0f));
                    g.setColour(colours.panelTextColour);
                    g.drawText("Welcome to plugdata", Rectangle<float>(0.0f, getHeight() * 0.5f - 104.0f, static_cast<float>(getWidth()), 48.0f), Justification::centred, false);
                } else {
                    g.setFont(Fonts::getBoldFont().withPointHeight(14.0f));
                    g.setColour(colours.panelTextColour);
                    g.drawText("Recently Opened", Rectangle<float>(0.0f, 128.0f, 192.0f, 20.0f), Justification::centred, false);

                    g.setFont(Fonts::getIconFont().withPointHeight(14.0f));
                    g.setColour(colours.panelTextColour.withAlpha(isHoveringClearButton ? 0.6f : 1.0f));
                    g.drawText(Icons::Clear, clearButtonBounds, Justification::centred, false);
                }
            }
        }

        void resized() override
        {
            clearButtonBounds = Rectangle<int>(getWidth() - 14, 138, 16, 16);
        }

        void mouseMove(MouseEvent const& e) override
        {
            bool const wasHoveringClearButton = isHoveringClearButton;
            isHoveringClearButton = clearButtonBounds.contains(e.getPosition());
            if (wasHoveringClearButton != isHoveringClearButton)
                repaint();
        }

        void mouseExit(MouseEvent const& e) override
        {
            if (isHoveringClearButton) {
                isHoveringClearButton = false;
                repaint();
            }
        }

        void mouseUp(MouseEvent const& e) override
        {
            if (!isRealClickEvent(e))
                return;

            if (clearButtonBounds.contains(e.getPosition())) {
                SettingsFile::getInstance()->getProperty<VarArray>("recently_opened").clear();
                panel.triggerAsyncUpdate();
            }
        }
    };

    class MainActionTile final : public Component {
        bool isHovered = false;

    public:
        std::function<void()> onClick = [] { };
        enum TileType {
            New,
            Open,
            Store
        };
        TileType type;

        explicit MainActionTile(TileType const type)
            : type(type)
        {
        }

        void paint(Graphics& g) override
        {
            auto const& colours = getThemeColours(*this);

            auto const bounds = getLocalBounds().reduced(12);
            auto const width = getWidth();

            StackShadow::drawShadowForRect(g, bounds, Corners::largeCornerRadius, StackShadow::Card);

            auto const lB = bounds.toFloat().expanded(0.5f);
            {
                auto const bgColour = !isHovered ? colours.panelForegroundColour : colours.toolbarBackgroundColour;

                // Draw border around
                g.setColour(bgColour);
                g.fillRoundedRectangle(lB, Corners::largeCornerRadius);
                g.setColour(colours.toolbarOutlineColour);
                g.drawRoundedRectangle(lB, Corners::largeCornerRadius, 1.0f);
            }

            auto const bgColour = colours.panelForegroundColour;
            auto const newOpenIconColour = bgColour.contrasting().withAlpha(0.32f);
            constexpr auto iconSize = 48;
            constexpr auto iconHalf = iconSize * 0.5f;
            auto const circleBounds = Rectangle<float>(lB.getX() + 40.0f - iconHalf, lB.getCentreY() - iconHalf, iconSize, iconSize);

            // Background circle
            g.setColour(newOpenIconColour);
            g.fillRoundedRectangle(circleBounds, iconHalf);
            switch (type) {
            case New: {
                // Draw a cross icon manually
                constexpr auto lineThickness = 4.0f;
                constexpr auto lineRad = lineThickness * 0.5f;
                constexpr auto crossSize = 26.0f;
                constexpr auto halfSize = crossSize * 0.5f;
                g.setColour(bgColour);
                // Horizontal line
                g.fillRoundedRectangle(circleBounds.getCentreX() - halfSize, circleBounds.getCentreY() - lineRad, crossSize, lineThickness, lineRad);
                // Vertical line
                g.fillRoundedRectangle(circleBounds.getCentreX() - lineRad, circleBounds.getCentreY() - halfSize, lineThickness, crossSize, lineRad);

                g.setColour(colours.panelTextColour);
                g.setFont(Fonts::getBoldFont().withPointHeight(12.0f));
                g.drawText("New Patch", Rectangle<int>(92, 30, width - 104, 20), Justification::centredLeft, false);

                g.setFont(Fonts::getDefaultFont().withPointHeight(12.0f));
                g.drawText("Create a new empty patch", Rectangle<int>(92, 48, width - 104, 20), Justification::centredLeft, false);
                break;
            }
            case Open: {
                g.setFont(Fonts::getIconFont().withPointHeight(34.0f));
                g.setColour(bgColour);
                g.drawText(Icons::FolderFilled, circleBounds.toNearestInt(), Justification::centred, false);

                g.setColour(colours.panelTextColour);
                g.setFont(Fonts::getBoldFont().withPointHeight(12.0f));
                g.drawText("Open Patch...", Rectangle<int>(92, 30, width - 104, 20), Justification::centredLeft, false);

                g.setFont(Fonts::getDefaultFont().withPointHeight(12.0f));
                g.drawText("Browse for a patch to open", Rectangle<int>(92, 48, width - 104, 20), Justification::centredLeft, false);
                break;
            }
            case Store: {
                g.setFont(Fonts::getIconFont().withPointHeight(30.0f));
                g.setColour(bgColour);
                g.drawText(Icons::SparkleFilled, circleBounds.toNearestInt(), Justification::centred, false);

                g.setColour(colours.panelTextColour);
                g.setFont(Fonts::getBoldFont().withPointHeight(12.0f));
                g.drawText("Discover...", Rectangle<int>(92, 30, width - 104, 20), Justification::centredLeft, false);

                g.setFont(Fonts::getDefaultFont().withPointHeight(12.0f));
                g.drawText("Browse online patch store", Rectangle<int>(92, 48, width - 104, 20), Justification::centredLeft, false);
            }
            default:
                break;
            }
        }

        bool hitTest(int const x, int const y) override
        {
            return getLocalBounds().reduced(12).contains(Point<int>(x, y));
        }

        void mouseEnter(MouseEvent const& e) override
        {
            isHovered = true;
            repaint();
        }

        void mouseExit(MouseEvent const& e) override
        {
            isHovered = false;
            repaint();
        }

        void mouseUp(MouseEvent const& e) override
        {
            if (!getScreenBounds().reduced(12).contains(e.getScreenPosition()))
                return;

            if (!isRealClickEvent(e))
                return;

            onClick();
        }
    };

    static void paintTileBacking(Graphics& g, Rectangle<int> const tileBounds, PlugDataColours const& colours, bool const isHovered)
    {
        auto const bounds = tileBounds.reduced(12);

        StackShadow::drawShadowForRect(g, bounds, Corners::largeCornerRadius, StackShadow::Card);

        auto const backgroundBounds = bounds.toFloat().expanded(0.5f);
        g.setColour(colours.panelForegroundColour);
        g.fillRoundedRectangle(backgroundBounds, Corners::largeCornerRadius);
        g.setColour(colours.toolbarOutlineColour);
        g.drawRoundedRectangle(backgroundBounds, Corners::largeCornerRadius, 1.0f);

        g.setColour(colours.toolbarOutlineColour);
        g.drawRoundedRectangle(backgroundBounds, Corners::largeCornerRadius, 1.0f);

        auto const hoverColour = colours.toolbarHoverColour.interpolatedWith(colours.toolbarBackgroundColour, 0.5f);

        Path footerPath;
        footerPath.addRoundedRectangle(bounds.getX(), bounds.getHeight() - 32, bounds.getWidth(), 44, Corners::largeCornerRadius, Corners::largeCornerRadius, false, false, true, true);
        g.setColour(isHovered ? hoverColour : colours.toolbarBackgroundColour);
        g.fillPath(footerPath);
        g.setColour(colours.toolbarOutlineColour);
        g.strokePath(footerPath, PathStrokeType(1.0f));
    }

    void updateTileBackgroundCache(NVGGraphicsContext& graphicsContext, Rectangle<int> const tileBounds)
    {
        auto* nvg = graphicsContext.getContext();
        auto const scale = graphicsContext.getPhysicalPixelScaleFactor();
        auto const logicalWidth = tileBounds.getWidth();
        auto const logicalHeight = tileBounds.getHeight();
        auto const logicalSize = Point<int>(logicalWidth, logicalHeight);
        auto const imageWidth = jmax(1, roundToInt(logicalWidth * scale));
        auto const imageHeight = jmax(1, roundToInt(logicalHeight * scale));

        auto const cacheNeedsUpdate = tileBackgroundContext != nvg
            || tileBackgroundSize != logicalSize
            || !approximatelyEqual(tileBackgroundScale, scale)
            || tileBackingImage.needsUpdate(imageWidth, imageHeight)
            || hoveredTileBackingImage.needsUpdate(imageWidth, imageHeight);

        if (!cacheNeedsUpdate)
            return;

        auto const colours = getThemeColours(*this);
        auto const imageBounds = Rectangle<int>(logicalWidth, logicalHeight);

        tileBackingImage = NVGImage(nvg, imageWidth, imageHeight, [imageBounds, scale, colours](Graphics& imageGraphics) {
            imageGraphics.addTransform(AffineTransform::scale(scale));
            paintTileBacking(imageGraphics, imageBounds, colours, false);
        });

        hoveredTileBackingImage = NVGImage(nvg, imageWidth, imageHeight, [imageBounds, scale, colours](Graphics& imageGraphics) {
            imageGraphics.addTransform(AffineTransform::scale(scale));
            paintTileBacking(imageGraphics, imageBounds, colours, true);
        });

        tileBackgroundContext = nvg;
        tileBackgroundSize = logicalSize;
        tileBackgroundScale = scale;
    }

    void drawTileBacking(Graphics& g, Rectangle<int> const tileBounds, bool const isHovered)
    {
        if (auto* graphicsContext = dynamic_cast<NVGGraphicsContext*>(&g.getInternalContext())) {
            updateTileBackgroundCache(*graphicsContext, tileBounds);
            auto& image = isHovered ? hoveredTileBackingImage : tileBackingImage;
            image.render(graphicsContext->getContext(), tileBounds);
            return;
        }

        paintTileBacking(g, tileBounds, getThemeColours(*this), isHovered);
    }

    void invalidateTileBackgroundCache()
    {
        tileBackgroundScale = 0.0f;
        tileBackingImage.setDirty();
        hoveredTileBackingImage.setDirty();
    }

    class WelcomePanelTile final : public Component {
    public:
        bool isFavourited;
        std::function<void()> onClick = [] { };
        std::function<void(bool)> onFavourite = nullptr;
        std::function<void()> onRemove = [] { };

    private:
        WelcomePanel& parent;
        bool isHovered = false;

        String tileName, tileSubtitle;
        WelcomePanel::PatchSilhouette patchSilhouette;
        Image snapshotImage;
        File thumbnailFile;

        int lastWidth = -1;
        int lastHeight = -1;

        String creationTimeDescription = String();
        String modifiedTimeDescription = String();
        String accessedTimeDescription = String();
        String fileSizeDescription = String();

        UnorderedMap<String, File> previousVersions;

        File patchFile;

        enum TileType {
            Patch,
            LibraryPatch
        };
        TileType tileType = Patch;

    public:
        WelcomePanelTile(WelcomePanel& welcomePanel, File const& patchFile, String const& patchAuthor, bool const favourited, File const& thumbnail)
            : isFavourited(favourited)
            , parent(welcomePanel)
            , thumbnailFile(thumbnail)
            , patchFile(patchFile)
        {
            setCachedComponentImage(new NVGSurface::CommandBufferCache(*this));

            tileName = patchFile.getFileNameWithoutExtension();
            tileSubtitle = patchAuthor;
            tileType = LibraryPatch;
            resized();
        }

        void setSilhouette(WelcomePanel::PatchSilhouette const& silhouette)
        {
            patchSilhouette = silhouette;
            repaint();
        }

        WelcomePanelTile(WelcomePanel& welcomePanel, File const& patchFile, int64 lastOpenTime, WelcomePanel::PatchSilhouette const& silhouette, bool const favourited, File const& thumbnail)
            : isFavourited(favourited)
            , parent(welcomePanel)
            , patchSilhouette(silhouette)
            , thumbnailFile(thumbnail)
            , patchFile(patchFile)
        {
            setCachedComponentImage(new NVGSurface::CommandBufferCache(*this));

            tileName = patchFile.getFileNameWithoutExtension();

            auto is24Hour = OSUtils::is24HourTimeFormat();

            auto formatTimeDescription = [is24Hour](Time const& openTime, bool const showDayAndDate = false) {
                auto const now = Time::getCurrentTime();

                // Extract just the date part (YYYY-MM-DD) for comparison
                auto const openDate = openTime.toISO8601(true).substring(0, 10);
                auto const currentDate = now.toISO8601(true).substring(0, 10);
                auto const yesterday = (now - RelativeTime::days(1)).toISO8601(true).substring(0, 10);

                String dateOrDay;
                if (openDate == currentDate) {
                    dateOrDay = "Today";
                } else if (openDate == yesterday) {
                    dateOrDay = "Yesterday";
                }

                String const time = openTime.toString(false, true, false, is24Hour);

                if (showDayAndDate)
                    return (dateOrDay.isNotEmpty() ? dateOrDay + ", " : "") + openTime.toString(true, false) + ", " + time;

                return (dateOrDay.isNotEmpty() ? dateOrDay : openTime.toString(true, false)) + ", " + time;
            };

            auto const accessedInPlugdata = Time(lastOpenTime);
            tileSubtitle = formatTimeDescription(accessedInPlugdata);

            auto const fileSize = patchFile.getSize();

            if (fileSize < 1024) {
                fileSizeDescription = String(fileSize) + " Bytes"; // Less than 1 KiB
            } else if (fileSize < 1024 * 1024) {
                fileSizeDescription = String(fileSize / 1024.0, 2) + " KiB"; // Between 1 KiB and 1 MiB
            } else {
                fileSizeDescription = String(fileSize / (1024.0 * 1024.0), 2) + " MiB"; // 1 MiB or more
            }

            creationTimeDescription = formatTimeDescription(patchFile.getCreationTime(), true);
            modifiedTimeDescription = formatTimeDescription(patchFile.getLastModificationTime(), true);
            // Accessed time will show the last time the file was read, which is when the Home panel has been refreshed.
            // We need to show the time accessed from plugdata, which is saved in the settings XML
            // We want to show this again as well as in the subtile, but format it differently (with both Today/Yesterday and date)
            // because the popup menu may occlude the tile + subtitle
            accessedTimeDescription = formatTimeDescription(accessedInPlugdata, true);
        }

        void setPreviousVersions(HeapArray<std::pair<File, var>> const& versions)
        {
            previousVersions.clear();

            for (auto& [file, json] : versions) {
                if (json.hasProperty("Version")) {
                    previousVersions[json["Version"].toString()] = file;
                } else {
                    previousVersions["Added " + file.getCreationTime().toString(true, false)] = file;
                }
            }
        }

        void mouseDown(MouseEvent const& e) override
        {
            if (!e.mods.isRightButtonDown())
                return;

            PopupMenu tileMenu;

            if (tileType == LibraryPatch) {
                tileMenu.addItem(PlatformStrings::getBrowserTip(), [this] {
                    if (patchFile.existsAsFile())
                        patchFile.revealToUser();
                });

                tileMenu.addSeparator();

                auto metaFile = patchFile.getParentDirectory().getChildFile("meta.json");
                auto currentVersion = String("Latest");
                if (metaFile.existsAsFile()) {
                    auto const json = JSON::fromString(metaFile.loadFileAsString());
                    auto const patchInfo = PatchInfo(json);
                    currentVersion = patchInfo.version;

                    PopupMenu patchInfoSubMenu;
                    patchInfoSubMenu.addItem("Title: " + patchInfo.title, false, false, nullptr);
                    patchInfoSubMenu.addItem("Author: " + patchInfo.author, false, false, nullptr);
                    patchInfoSubMenu.addItem("Released: " + patchInfo.releaseDate, false, false, nullptr);
                    patchInfoSubMenu.addItem("About: " + patchInfo.description, false, false, nullptr);
                    if (patchInfo.version.isNotEmpty()) {
                        patchInfoSubMenu.addItem("Version: " + patchInfo.version, false, false, nullptr);
                    }

                    tileMenu.addSubMenu(String(tileName + " info"), patchInfoSubMenu, true);
                } else {
                    tileMenu.addItem("Patch info not provided", false, false, nullptr);
                }

                if (previousVersions.size()) {
                    PopupMenu versionsSubMenu;
                    for (auto& [name, file] : previousVersions) {
                        versionsSubMenu.addItem(name, [this, file] {
                            parent.editor->getTabComponent().openPatch(URL(file));
                        });
                    }
                    tileMenu.addSubMenu("Other versions", versionsSubMenu, true);
                }

                tileMenu.addSeparator();

                auto allVersions = previousVersions;
                allVersions[currentVersion] = patchFile;

                PopupMenu versionsToDeleteSubMenu;
                versionsToDeleteSubMenu.addItem("Delete All", [this, allVersions]() {
                    Dialogs::showMultiChoiceDialog(&parent.editor->openedDialog, parent.editor, "Are you sure you want to delete all versions?", [this, allVersions](int const choice) {
                        if (choice == 0) {
                            for (auto& [name, patchFile] : allVersions) {
                                auto patchesDir = ProjectInfo::appDataDir.getChildFile("Patches");
                                auto trashDir = ProjectInfo::appDataDir.getChildFile("Patches").getChildFile(".trash");
                                trashDir.createDirectory();
                                auto patchDir = patchFile.getParentDirectory() == patchesDir ? patchFile : patchFile.getParentDirectory();
                                auto targetLocation = trashDir.getChildFile(patchDir.getFileName());
                                if(targetLocation.exists())
                                {
                                    targetLocation.deleteRecursively();
                                }
                                OSUtils::moveFileTo(patchDir, trashDir.getChildFile(patchDir.getFileName()));
                            }
                            parent.triggerAsyncUpdate();
                        } }, { "Yes", "No" }, Icons::Warning);
                });

                versionsToDeleteSubMenu.addSeparator();

                for (auto& [name, file] : allVersions) {
                    versionsToDeleteSubMenu.addItem("Version " + name, [this, patchFile = file] {
                        Dialogs::showMultiChoiceDialog(&parent.editor->openedDialog, parent.editor, "Are you sure you want to delete: " + patchFile.getFileNameWithoutExtension(), [this, patchFile](int const choice) {
                            if (choice == 0) {
                                auto patchesDir = ProjectInfo::appDataDir.getChildFile("Patches");
                                auto trashDir = ProjectInfo::appDataDir.getChildFile("Patches").getChildFile(".trash");
                                trashDir.createDirectory();
                                auto patchDir = patchFile.getParentDirectory() == patchesDir ? patchFile : patchFile.getParentDirectory();
                                auto targetLocation = trashDir.getChildFile(patchDir.getFileName());
                                if(targetLocation.exists())
                                {
                                    targetLocation.deleteRecursively();
                                }
                                OSUtils::moveFileTo(patchDir, trashDir.getChildFile(patchDir.getFileName()));
                                parent.triggerAsyncUpdate();
                            } }, { "Yes", "No" }, Icons::Warning);
                    });
                }
                tileMenu.addSubMenu("Delete from library", versionsToDeleteSubMenu, true);
            } else {
                if (tileType == Patch) {
                    tileMenu.addItem(PlatformStrings::getBrowserTip(), [this] {
                        if (patchFile.existsAsFile())
                            patchFile.revealToUser();
                    });

                    tileMenu.addSeparator();
                    tileMenu.addItem(isFavourited ? "Remove from favourites" : "Add to favourites", [this] {
                        isFavourited = !isFavourited;
                        onFavourite(isFavourited);
                    });

                    tileMenu.addSeparator();
                    PopupMenu patchInfoSubMenu;
                    patchInfoSubMenu.addItem(String("Size: " + fileSizeDescription), false, false, nullptr);
                    patchInfoSubMenu.addSeparator();
                    patchInfoSubMenu.addItem(String("Created: " + creationTimeDescription), false, false, nullptr);
                    patchInfoSubMenu.addItem(String("Modified: " + modifiedTimeDescription), false, false, nullptr);
                    patchInfoSubMenu.addItem(String("Accessed: " + accessedTimeDescription), false, false, nullptr);
                    tileMenu.addSubMenu(String(tileName + ".pd file info"), patchInfoSubMenu, true);
                }
                tileMenu.addSeparator();

                // Put this  at he bottom, so it's not accidentally clicked on
                tileMenu.addItem("Remove from recently opened", onRemove);
            }

            tileMenu.showMenuAsync(PopupMenu::Options().withTargetComponent(this));
        }

        void setSearchQuery(String const& searchQuery)
        {
            setVisible(tileName.containsIgnoreCase(searchQuery));
        }

        void paint(Graphics& g) override
        {
            auto const& colours = getThemeColours(*this);

            auto const tileBounds = getLocalBounds();
            auto bounds = tileBounds.reduced(12);

            parent.drawTileBacking(g, tileBounds, isHovered);

            if (thumbnailFile != File()) {
                if (!snapshotImage.isValid() || lastWidth != bounds.getWidth() || lastHeight != bounds.getHeight()) {
                    lastWidth = bounds.getWidth();
                    lastHeight = bounds.getHeight();
                    auto const imageBounds = bounds.withTrimmedBottom(32);

                    if (imageBounds.getWidth() > 0 && imageBounds.getHeight() > 0) {
                        snapshotImage = Image(Image::ARGB, imageBounds.getWidth(), imageBounds.getHeight(), true);
                        Graphics imageGraphics(snapshotImage);

                        Path thumbnailClip;
                        thumbnailClip.addRoundedRectangle(0.0f, 0.0f, static_cast<float>(imageBounds.getWidth()), static_cast<float>(bounds.getHeight() - 44), Corners::largeCornerRadius, Corners::largeCornerRadius, true, true, false, false);
                        imageGraphics.reduceClipRegion(thumbnailClip);

                        auto thumbnailImageData = ImageFileFormat::loadFrom(thumbnailFile).convertedToFormat(Image::ARGB);
                        if (thumbnailImageData.isValid()) {
                            auto const imageWidth = thumbnailImageData.getWidth();
                            auto const imageHeight = thumbnailImageData.getHeight();
                            auto const componentWidth = bounds.getWidth();
                            auto const componentHeight = bounds.getHeight() - 32;

                            float const imageAspect = static_cast<float>(imageWidth) / imageHeight;
                            float const componentAspect = static_cast<float>(componentWidth) / componentHeight;

                            int drawWidth, drawHeight;
                            int offsetX = 0, offsetY = 0;

                            if (approximatelyEqual(componentAspect, imageAspect)) {
                                drawWidth = componentWidth;
                                drawHeight = componentHeight;
                            } else {
                                if (componentAspect < imageAspect) {
                                    // Component is wider than the image aspect ratio, scale based on height
                                    drawHeight = componentHeight;
                                    drawWidth = static_cast<int>(drawHeight * imageAspect);
                                } else {
                                    // Component is taller than the image aspect ratio, scale based on width
                                    drawWidth = componentWidth;
                                    drawHeight = static_cast<int>(drawWidth / imageAspect);
                                }

                                // Calculate offsets to center the image
                                offsetX = (componentWidth - drawWidth) / 2;
                                offsetY = (componentHeight - drawHeight) / 2;
                            }

                            imageGraphics.drawImage(thumbnailImageData, offsetX, offsetY, drawWidth, drawHeight, 0, 0, imageWidth, imageHeight);
                        }
                    } else {
                        snapshotImage = {};
                    }
                }
            }

            auto const imageBounds = bounds.withTrimmedBottom(32);
            if (thumbnailFile != File()) {
                if (snapshotImage.isValid())
                    g.drawImageAt(snapshotImage, imageBounds.getX(), imageBounds.getY());
            } else if (tileType == Patch) {
                Rectangle<int> silhouetteBounds;
                for (auto const& rect : patchSilhouette)
                    silhouetteBounds = silhouetteBounds.getUnion(rect);

                if (!silhouetteBounds.isEmpty()) {
                    auto const silhouetteArea = bounds.withTrimmedBottom(44).toFloat();
                    auto const transform = RectanglePlacement(RectanglePlacement::centred).getTransformToFit(silhouetteBounds.toFloat(), silhouetteArea);

                    g.saveState();
                    g.addTransform(transform);
                    g.setColour(colours.objectSelectedOutlineColour.withAlpha(0.3f));
                    auto const cornerRadius = getPlugDataLook(*this).getObjectCornerRadius();

                    if (auto* graphicsContext = dynamic_cast<NVGGraphicsContext*>(&g.getInternalContext())) {
                        auto* nvg = graphicsContext->getContext();
                        for (auto const& rect : patchSilhouette)
                            nanovg::nvgFillRoundedRect(nvg, rect.getX(), rect.getY(), rect.getWidth(), rect.getHeight(), cornerRadius);
                    } else {
                        for (auto const& rect : patchSilhouette)
                            g.fillRoundedRectangle(rect.toFloat(), cornerRadius);
                    }
                    g.restoreState();
                }
            } else {
                auto const placeholderIconColour = colours.objectSelectedOutlineColour.withAlpha(0.22f);
                auto const placeholderIconBounds = Rectangle<float>(bounds.getX(), (bounds.getHeight() - 30.0f) * 0.5f - 34.0f, bounds.getWidth(), 68.0f);

                // We draw the plugdata logo if library tiles don't have a thumbnail (patch snapshot is too busy)
                g.setFont(Fonts::getIconFont().withPointHeight(68.0f));
                g.setColour(placeholderIconColour);
                g.drawText(Icons::PlugdataIconStandard, placeholderIconBounds, Justification::centred, false);
            }

            auto textWidth = bounds.getWidth() - 8;
            g.setColour(colours.panelTextColour);
            g.setFont(Fonts::getBoldFont().withHeight(14));
            g.drawText(tileName, Rectangle<int>(22, bounds.getHeight() - 30, textWidth, 24), Justification::centredLeft, true);

            g.setFont(Fonts::getDefaultFont().withHeight(13.5f));
            g.drawText(tileSubtitle, Rectangle<int>(22, bounds.getHeight() - 10, textWidth, 16), Justification::centredLeft, true);

            if (onFavourite) {
                auto const favouriteIconBounds = getHeartIconBounds();

                if (isFavourited) {
                    g.setFont(Fonts::getIconFont().withPointHeight(16.0f));
                    g.setColour(Colour::fromRGBA(250, 50, 40, 200));
                    g.drawText(Icons::HeartFilled, favouriteIconBounds, Justification::centred, false);
                } else if (isMouseOver()) {
                    g.setFont(Fonts::getIconFont().withPointHeight(16.0f));
                    g.setColour(colours.panelTextColour);
                    g.drawText(Icons::HeartStroked, favouriteIconBounds, Justification::centred, false);
                }
            }
        }

        Rectangle<int> getHeartIconBounds() const
        {
            return Rectangle<int>(26, getHeight() - 84, 16, 16);
        }

        bool hitTest(int const x, int const y) override
        {
            return getLocalBounds().reduced(12).contains(Point<int>(x, y));
        }

        void mouseEnter(MouseEvent const& e) override
        {
            isHovered = true;
            repaint();
        }

        void mouseExit(MouseEvent const& e) override
        {
            isHovered = false;
            repaint();
        }

        void mouseUp(MouseEvent const& e) override
        {
            if (!isRealClickEvent(e))
                return;

            // If the cursor is no longer over the tile, don't trigger the tile
            // (Standard behaviour for mouse up on object)
            if (!getLocalBounds().reduced(12).contains(e.getPosition()))
                return;

            if (onFavourite && getHeartIconBounds().contains(e.x, e.y)) {
                isFavourited = !isFavourited;
                onFavourite(isFavourited);
                repaint();
            } else {
                onClick();
            }
        }

        void resized() override
        {
            snapshotImage = {};
            lastWidth = -1;
            lastHeight = -1;
        }
    };

public:
    enum Tab {
        Home,
        Library
    };

    explicit WelcomePanel(PluginEditor* pluginEditor)
        : NVGComponent(this)
        , editor(pluginEditor)
    {
        viewport.setViewedComponent(&contentComponent, false);
        viewport.setScrollBarsShown(true, false, false, false);
        contentComponent.setVisible(true);
        viewport.setVisible(true);

        addChildComponent(viewport);
        
        newPatchTile = std::make_unique<MainActionTile>(MainActionTile::New);
        openPatchTile = std::make_unique<MainActionTile>(MainActionTile::Open);
        storeTile = std::make_unique<MainActionTile>(MainActionTile::Store);

        newPatchTile->onClick = [this] { editor->getTabComponent().newPatch(); };
        openPatchTile->onClick = [this] { editor->getTabComponent().openPatch(); };
        storeTile->onClick = [this] { Dialogs::showStore(editor); };
    }

    void visibilityChanged() override
    {
        if (isVisible()) {
            triggerAsyncUpdate();
        }
    }

    void setSearchQuery(String const& newSearchQuery)
    {
        viewport.setViewPositionProportionately(0.0, 0.0);

        searchQuery = newSearchQuery;
        if (newPatchTile)
            newPatchTile->setVisible(searchQuery.isEmpty());
        if (openPatchTile)
            openPatchTile->setVisible(searchQuery.isEmpty());
        if (storeTile)
            storeTile->setVisible(searchQuery.isEmpty());

        auto& tiles = currentTab == Home ? recentlyOpenedTiles : libraryTiles;
        for (auto* tile : tiles) {
            tile->setSearchQuery(searchQuery);
        }
        resized();
    }

    void resized() override
    {
        auto bounds = getLocalBounds().reduced(24);
        Rectangle<int> rowBounds;

        constexpr int desiredTileWidth = 190;
        constexpr int tileSpacing = 4;

        int const totalWidth = bounds.getWidth();
        // Calculate the number of columns that can fit in the total width
        int const numColumns = std::max(1, totalWidth / (desiredTileWidth + tileSpacing));
        // Adjust the tile width to fit within the available width
        int const actualTileWidth = (totalWidth - (numColumns - 1) * tileSpacing) / numColumns;

        if (searchQuery.isEmpty()) {
            rowBounds = bounds.removeFromTop(100);
            // Position buttons centre if there are no recent items
            if (recentlyOpenedTiles.size() == 0) {
                constexpr int buttonWidth = 300;
                constexpr int totalButtonWidth = buttonWidth * 2;

                // Calculate the starting X position for centering
                int const startX = rowBounds.getX() + (rowBounds.getWidth() - totalButtonWidth) / 2;

                // Position the tiles
                auto const buttonY = getHeight() * 0.5f - 30;
                newPatchTile->setBounds(rowBounds.withX(startX).withWidth(buttonWidth).withY(buttonY));
                openPatchTile->setBounds(rowBounds.withX(startX + buttonWidth + tileSpacing).withWidth(buttonWidth).withY(buttonY));

                auto const firstTileBounds = rowBounds.removeFromLeft(actualTileWidth * 1.5f);
                storeTile->setBounds(firstTileBounds);
            } else {
                auto const firstTileBounds = rowBounds.removeFromLeft(actualTileWidth * 1.5f);
                newPatchTile->setBounds(firstTileBounds);
                storeTile->setBounds(firstTileBounds);
                rowBounds.removeFromLeft(4);
                openPatchTile->setBounds(rowBounds.withWidth(actualTileWidth * 1.5f + 4));
            }
        }

        auto const viewPos = viewport.getViewPosition();
        viewport.setBounds(getLocalBounds());

        auto& tiles = currentTab == Home ? recentlyOpenedTiles : libraryTiles;
        int const numRows = (tiles.size() + numColumns - 1) / numColumns;
        int const totalHeight = numRows * 160 + 200;

        auto tilesBounds = Rectangle<int>(24, searchQuery.isEmpty() ? 146 : 24, totalWidth + 24, totalHeight + 24);

        contentComponent.setBounds(tiles.size() ? tilesBounds : getLocalBounds());

        viewport.setBounce(!tiles.isEmpty());

        // Start positioning the recentlyOpenedTiles
        rowBounds = tilesBounds.removeFromTop(160);
        for (auto* tile : tiles) {
            if (!tile->isVisible())
                continue;
            if (tile->isFavourited) {
                if (rowBounds.getWidth() < actualTileWidth) {
                    rowBounds = tilesBounds.removeFromTop(160);
                }
                tile->setBounds(rowBounds.removeFromLeft(actualTileWidth));
                rowBounds.removeFromLeft(tileSpacing);
            }
        }

        for (auto* tile : tiles) {
            if (!tile->isVisible())
                continue;
            if (!tile->isFavourited) {
                if (rowBounds.getWidth() < actualTileWidth) {
                    rowBounds = tilesBounds.removeFromTop(160);
                }
                tile->setBounds(rowBounds.removeFromLeft(actualTileWidth));
                rowBounds.removeFromLeft(tileSpacing);
            }
        }
        viewport.setViewPosition(viewPos);
    }

    void setShownTab(WelcomePanel::Tab const tab)
    {
        currentTab = tab;
        if (isVisible()) {
            triggerAsyncUpdate();
        }
    }

    void handleAsyncUpdate() override
    {
        if (!isVisible())
            return;

        contentComponent.removeAllChildren();
        recentlyOpenedTiles.clear();
        libraryTiles.clear();

        if (currentTab == Home) {
            contentComponent.addAndMakeVisible(*newPatchTile);
            contentComponent.addAndMakeVisible(*openPatchTile);
            buildRecentTiles();
        } else {
            contentComponent.addAndMakeVisible(*storeTile);
            findLibraryPatches();
        }

        contentComponent.repaint();
        if (searchQuery.isNotEmpty())
            setSearchQuery(searchQuery);
        resized();
    }

    void buildRecentTiles()
    {
        silhouetteLoader.removeAllJobs(false, 0);
        auto& recentlyOpenedTree = SettingsFile::getInstance()->getProperty<VarArray>("recently_opened");
        for (int i = recentlyOpenedTree.size() - 1; i >= 0; i--) {
            auto& subTree = recentlyOpenedTree.getReference(i);
            auto patchFile = File(subTree.getProperty("path", "").toString());
            if (!File(patchFile).existsAsFile() && !subTree.hasProperty("removable")) {
                recentlyOpenedTree.remove(i);
            }
        }

        // Place favourited patches at the top
        for (int i = 0; i < recentlyOpenedTree.size(); i++) {
            auto& subTree = recentlyOpenedTree.getReference(i);
            auto patchFile = File(subTree.getProperty("path", "").toString());

            auto patchThumbnailBase = File(patchFile.getSiblingFile(patchFile.getFileNameWithoutExtension()).getFullPathName() + "_thumb");
            auto const favourited = static_cast<bool>(subTree.getProperty("pinned", false));

            auto thumbnailImage = File();
            for (auto const& ext : StringArray { ".png", ".jpg", ".jpeg", ".gif" }) {
                auto patchThumbnail = patchThumbnailBase.withFileExtension(ext);
                if (patchThumbnail.existsAsFile()) {
                    thumbnailImage = patchThumbnail;
                }
            }

            PatchSilhouette silhouette;
            bool const needsSilhouette = patchFile.existsAsFile() && thumbnailImage == File();
            auto const cachedSilhouette = patchSilhouetteCache.find(patchFile.getFullPathName());
            if (needsSilhouette && cachedSilhouette != patchSilhouetteCache.end())
                silhouette = cachedSilhouette->second;

            auto patch = File(subTree.getProperty("path", ""));
            auto time = static_cast<int64>(subTree.getProperty("time", ""));
            auto* tile = recentlyOpenedTiles.add(new WelcomePanelTile(*this, patch, time, silhouette, favourited, thumbnailImage));

            if (needsSilhouette && cachedSilhouette == patchSilhouetteCache.end()) {
                std::shared_ptr<InputStream> scopedStream;
#if JUCE_IOS
                // Recover file permission bookmark from valuetree if possible
                auto url = URL(patchFile);
                auto bookmarkData = subTree.getProperty("bookmark", "").toString();
                if (bookmarkData.isNotEmpty()) {
                    url.setBookmarkData(bookmarkData);
                    scopedStream = url.createInputStream(URL::InputStreamOptions(URL::ParameterHandling::inAddress));
                }
#endif
                // Reading can block for a long time on cloud-synced files
                silhouetteLoader.addJob([this, patchFile, scopedStream, tile = SafePointer(tile)] {
                    auto silhouette = OfflineObjectRenderer::getObjectBoundsForPatch(patchFile.loadFileAsString(), 1000);
                    MessageManager::callAsync([this, patchFile, silhouette, tile] {
                        if (!tile)
                            return;
                        patchSilhouetteCache[patchFile.getFullPathName()] = silhouette;
                        tile->setSilhouette(silhouette);
                    });
                });
            }

            tile->onClick = [this, patchFile, subTree]() mutable {
                auto patchURL = URL(patchFile);
#if JUCE_IOS
                // Load bookmark to keep file access permissions from last open
                patchURL.setBookmarkData(subTree.getProperty("bookmark", "").toString());
                OSUtils::startAccessingSecurityScopedURL(patchURL);
#endif
                if (patchFile.existsAsFile()) {
                    editor->getTabComponent().openPatch(patchURL);
                } else {
                    editor->pd->logError("Patch not found");
                }
            };
            tile->onFavourite = [this, path = subTree.getProperty("path", "")](bool const shouldBeFavourite) mutable {
                auto& recentlyOpenedTree = SettingsFile::getInstance()->getProperty<VarArray>("recently_opened");
                for (auto& recentPatch : recentlyOpenedTree) {
                    if (recentPatch.getProperty("path", "") == path) {
                        recentPatch.getDynamicObject()->setProperty("pinned", shouldBeFavourite);
                        break;
                    }
                }
                resized();
            };
            tile->onRemove = [this, path = subTree.getProperty("path", "")] {
                auto& recentlyOpenedTree = SettingsFile::getInstance()->getProperty<VarArray>("recently_opened");
                for (auto& recentPatch : recentlyOpenedTree) {
                    if (recentPatch.getProperty("path", "") == path) {
                        recentlyOpenedTree.remove(&recentPatch);
                        break;
                    }
                }

                if (editor->welcomePanel)
                    editor->welcomePanel->triggerAsyncUpdate();
            };

            contentComponent.addAndMakeVisible(tile);
        }

    }

    void findLibraryPatches()
    {
        auto addTile = [this](HeapArray<std::pair<File, var>> patches) {
            patches.sort([](auto const& versionA, auto const& versionB) -> int {
                auto& jsonA = versionA.second;
                auto& jsonB = versionB.second;
                auto versionTokensA = StringArray::fromTokens(jsonA["Version"].toString(), ".", "");
                auto versionTokensB = StringArray::fromTokens(jsonB["Version"].toString(), ".", "");

                for (int i = 0; i < std::max(versionTokensA.size(), versionTokensB.size()); i++) {
                    int v1 = i < versionTokensA.size() && versionTokensA[i].containsOnly("0123456789") ? versionTokensA[i].getIntValue() : 0;
                    int v2 = i < versionTokensB.size() && versionTokensB[i].containsOnly("0123456789") ? versionTokensB[i].getIntValue() : 0;

                    if (v1 != v2)
                        return v1 > v2;
                }

                return false;
            });

            auto patchFile = patches[0].first;
            auto patchThumbnailBase = File(patchFile.getSiblingFile(patchFile.getFileNameWithoutExtension()).getFullPathName() + "_thumb");
            patches.remove_at(0);

            auto thumbnailImage = File();
            for (auto const& ext : StringArray { ".png", ".jpg", ".jpeg", ".gif" }) {
                auto patchThumbnail = patchThumbnailBase.withFileExtension(ext);
                if (patchThumbnail.existsAsFile()) {
                    thumbnailImage = patchThumbnail;
                }
            }

            auto const metaFile = patchFile.getParentDirectory().getChildFile("meta.json");
            String author;
            if (metaFile.existsAsFile()) {
                auto const json = JSON::fromString(metaFile.loadFileAsString());
                author = json["Author"].toString();
            }
            auto* tile = libraryTiles.add(new WelcomePanelTile(*this, patchFile, author, false, thumbnailImage));
            tile->onClick = [this, patchFile]() mutable {
                if (patchFile.existsAsFile()) {
                    editor->getTabComponent().openPatch(URL(patchFile));
                } else {
                    editor->pd->logError("Patch not found");
                }
            };
            tile->setPreviousVersions(patches);
            contentComponent.addAndMakeVisible(tile);
        };

        HeapArray<std::tuple<File, hash32, var>> allPatches;

        auto const patchesFolder = ProjectInfo::appDataDir.getChildFile("Patches");
        for (auto& file : OSUtils::iterateDirectory(patchesFolder, false, false)) {
            if (file.getFileName() == ".trash")
                continue;

            if (OSUtils::isDirectoryFast(file.getFullPathName())) {
                auto const metaFile = file.getChildFile("meta.json");
                auto metaFileExists = metaFile.existsAsFile();
                String author;
                String title;
                if (metaFile.existsAsFile()) {
                    auto const json = JSON::fromString(metaFile.loadFileAsString());
                    if (!json.isVoid()) {
                        author = json["Author"].toString();
                        title = json["Title"].toString();
                        if (json.hasProperty("Patch")) {
                            auto patchName = json["Patch"].toString();
                            auto patchFile = file.getChildFile(patchName);
                            if (patchFile.existsAsFile()) {
                                allPatches.add({ patchFile, hash(title + author), json });
                                continue;
                            }
                        }
                    } else {
                        metaFileExists = false;
                    }
                }
                for (auto& subfile : OSUtils::iterateDirectory(file, false, false)) {
                    if (subfile.hasFileExtension("pd")) {
                        if (!metaFileExists) {
                            title = subfile.getFileNameWithoutExtension();
                        }
                        allPatches.add({ subfile, hash(title + author), var() });
                        break;
                    }
                }
            } else {
                if (file.hasFileExtension("pd")) {
                    allPatches.add({ file, 0, var() });
                }
            }
        }

        // Combine different versions of the same patch into one tile
        UnorderedMap<hash32, HeapArray<std::pair<File, var>>> versions;
        for (auto& [file, hash, json] : allPatches) {
            versions[hash].add({ file, json });
        }
        for (auto& [hash, patches] : versions) {
            addTile(patches);
        }
    }

    void paint(Graphics& g) override
    {
        g.fillAll(getThemeColours(*this).panelBackgroundColour);
    }

    void show()
    {
        triggerAsyncUpdate();
        setVisible(true);
    }

    void hide()
    {
        setVisible(false);
    }

    void lookAndFeelChanged() override
    {
        invalidateTileBackgroundCache();
        if (isVisible()) {
            triggerAsyncUpdate();
        }
    }

    std::unique_ptr<MainActionTile> newPatchTile, openPatchTile, storeTile;
    ContentComponent contentComponent = ContentComponent(*this);
    BouncingViewport viewport;

    OwnedArray<WelcomePanelTile> recentlyOpenedTiles;
    OwnedArray<WelcomePanelTile> libraryTiles;
    PluginEditor* editor;

    String searchQuery;
    Tab currentTab = Home;

    UnorderedMap<String, PatchSilhouette> patchSilhouetteCache;
    ThreadPool silhouetteLoader = ThreadPool(2);

    NVGImage tileBackingImage;
    NVGImage hoveredTileBackingImage;
    NVGcontext* tileBackgroundContext = nullptr;
    Point<int> tileBackgroundSize;
    float tileBackgroundScale = 0.0f;

    // To make the library panel update automatically
    class LibraryFSListener final : public FileSystemWatcher::Listener {
        FileSystemWatcher libraryFsWatcher;
        WelcomePanel& panel;

    public:
        explicit LibraryFSListener(WelcomePanel& panel)
            : panel(panel)
        {
            libraryFsWatcher.addFolder(ProjectInfo::appDataDir.getChildFile("Patches"));
            libraryFsWatcher.addListener(this);
        }

        void filesystemChanged() override
        {
            if (panel.currentTab == Library)
                panel.triggerAsyncUpdate();
        }
    };

    LibraryFSListener libraryFsListener = LibraryFSListener(*this);
};
