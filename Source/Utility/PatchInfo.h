/*
 // Copyright (c) 2024 Timothy Schoen and Alex Mitchell
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

class PatchInfo {
public:
    String title;
    String author;
    String releaseDate;
    String download;
    String description;
    String price;
    String thumbnailUrl;
    String size;
    String json;
    String version;
    String folderOverride;

    PatchInfo() = default;

    explicit PatchInfo(var const& jsonData)
    {
        title = jsonData["Title"];
        author = jsonData["Author"];
        releaseDate = jsonData["Release date"];
        download = jsonData["Download"];
        description = jsonData["Description"];
        price = jsonData["Price"];
        thumbnailUrl = jsonData["StoreThumb"];
        version = jsonData["Version"];
        if (jsonData.hasProperty("FolderName")) {
            folderOverride = jsonData["FolderName"];
        }

        json = JSON::toString(jsonData, false);
    }

    bool isPatchArchive() const
    {
        auto const fileName = URL(download).getFileName();
        return fileName.endsWith(".zip") || fileName.endsWith(".plugdata");
    }

    String getNameInPatchFolder() const
    {
        if (folderOverride.isNotEmpty()) {
            return folderOverride;
        }

        return title.toLowerCase().replace(" ", "-") + "-" + String::toHexString(hash(author) + hash(version));
    }

    // Store downloads supply catalog metadata. Local packages use the archive name as their fallback title.
    bool installArchive(ZipFile& zip, File const& patchesDir, bool replaceExisting) const
    {
        TemporaryFile extracted(patchesDir.getSiblingFile("patch-install"));
        if (zip.getNumEntries() == 0 || zip.uncompressTo(extracted.getFile(), false).failed()
            || patchesDir.createDirectory().failed())
            return false;

        auto const& root = extracted.getFile();
        auto const folders = root.getChildFile("meta.json").existsAsFile() || root.getNumberOfChildFiles(File::findFiles, "*.pd") > 0
            ? Array<File> { root } : root.findChildFiles(File::findDirectories, false);

        bool installed = false;
        for (auto const& folder : folders) {
            if (folder.getFileName() == "__MACOSX" || folder.isSymbolicLink())
                continue;

            auto const metaFile = folder.getChildFile("meta.json");
            auto const metadata = JSON::parse(metaFile);
            auto const info = metadata.isObject() ? PatchInfo(metadata) : *this;
            auto const name = info.getNameInPatchFolder();
            if (name.isEmpty() || name.containsAnyOf("/\\") || File::isAbsolutePath(name)
                || name == "." || name == ".." || name.equalsIgnoreCase(".trash"))
                continue;

            if (!metadata.isObject() && !metaFile.replaceWithText(info.json))
                return false;

            static CriticalSection installLock;
            ScopedLock const lock(installLock);
            auto const destination = patchesDir.getChildFile(name);
            if (destination.isSymbolicLink())
                return false;
            if (replaceExisting && destination.exists()) {
                auto const previous = root.getParentDirectory().getNonexistentChildFile("previous-package", "");
                if (!destination.moveFileTo(previous))
                    return false;
                if (!folder.moveFileTo(destination)) {
                    previous.moveFileTo(destination);
                    return false;
                }
                previous.deleteRecursively();
            } else if (!OSUtils::moveFileTo(folder, destination)) {
                return false;
            }

            installed = true;
        }
        return installed;
    }

    bool isPatchInstalled() const
    {
        updateInstalledPatches();

        for (auto& patch : installedPatches)
            if (patch["Title"] == title && patch["Author"] == author)
                return true;

        return false;
    }

    bool updateAvailable() const
    {
        if (!isPatchArchive() || !isPatchInstalled())
            return false;

        for (auto& patch : installedPatches)
            if (patch["Title"] == title && patch["Author"] == author)
                if (patch["Version"].toString() == version)
                    return false;

        return true;
    }

    static void updateInstalledPatches()
    {
        auto patchesFolder = ProjectInfo::appDataDir.getChildFile("Patches");
        auto lastChanged = patchesFolder.getLastModificationTime();

        if (lastChanged != lastUpdate) {
            installedPatches.clear();

            for (auto& file : OSUtils::iterateDirectory(patchesFolder, false, false)) {
                if (OSUtils::isDirectoryFast(file.getFullPathName())) {
                    auto metaFile = file.getChildFile("meta.json");
                    if (metaFile.existsAsFile()) {
                        installedPatches.add(JSON::parse(metaFile));
                    }
                }
            }
            lastUpdate = lastChanged;
        }
    }

    static inline Time lastUpdate;
    static inline SmallArray<var> installedPatches;
};
