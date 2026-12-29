import shutil
import os
import re
import glob
import sys
import platform
import lzma
import zipfile
import tarfile

import convert_merda

# Parse arguments
value_mappings = {
    "0": False,
    "1": True,
    "ON": True,
    "OFF": False,
    "TRUE": True,
    "FALSE": False
}

package_gem = value_mappings[sys.argv[1].upper()]
output_dir = sys.argv[2]

# Utility filesystem functions


def removeFile(path):
    os.remove(path)


def removeDir(path):
    shutil.rmtree(path)


def makeDir(path):
    os.mkdir(path)


def changeWorkingDir(path):
    os.chdir(path)


def copyFile(src, dst):
    shutil.copy(src, dst)


def moveFile(src, dst):
    shutil.copy(src, dst)


def copyDir(src, dst):
    # Prepend paths with \\?\ to deal with file names >260 chars in ELSE and DOS
    if (platform.system().lower() == "windows"):
        src = '\\\\?\\' + os.path.abspath(src)
        dst = '\\\\?\\' + os.path.abspath(dst)
    shutil.copytree(src, dst)


def globCopy(srcs, dst):
    for src in glob.glob(srcs):
        shutil.copy(src, dst)


def globMove(srcs, dst):
    for src in glob.glob(srcs):
        shutil.move(src, dst)


def existsAsFile(path):
    return os.path.isfile(path)


def existsAsDir(path):
    return os.path.isdir(path)

def makeArchive(name, root_dir, base_dir):
    archive_path = os.path.abspath(name)
    preset = 9 | lzma.PRESET_EXTREME  # max compression
    with lzma.open(archive_path, "wb", preset=preset) as xz_out:
        with tarfile.open(fileobj=xz_out, mode="w|") as tar:
            full_path = os.path.join(root_dir, base_dir)
            tar.add(full_path, arcname=base_dir)

def replaceTextInFile(file_path, old_string, new_string):
    with open(file_path, 'r', encoding='utf-8') as file:
        content = file.read()

    content_new = re.sub(re.escape(old_string), new_string, content)

    with open(file_path, 'w', encoding='utf-8') as file:
        file.write(content_new)


def replaceTextInFolder(folder_path, old_string, new_string):
    for root, dirs, files in os.walk(folder_path):
        for file_name in files:
            if file_name.endswith('.pd'):
                file_path = os.path.join(root, file_name)
                replaceTextInFile(file_path, old_string, new_string)
        for dir_name in dirs:
            replaceTextInFolder(os.path.join(
                root, dir_name), old_string, new_string)

if existsAsFile("../Filesystem"):
    removeFile("../Filesystem")

if existsAsDir(output_dir + "/plugdata_version"):
    removeDir(output_dir + "/plugdata_version")

project_root = os.path.dirname(os.path.realpath(os.getcwd() + "/.."))
makeDir(output_dir + "/plugdata_version")
changeWorkingDir(output_dir + "/plugdata_version")

makeDir("Abstractions")
makeDir("Abstractions/else")
makeDir("Abstractions/cyclone")

copyDir(project_root + "/Libraries/pure-data/doc", "./Documentation")
globCopy(project_root + "/Libraries/pure-data/extra/*.pd", "./Abstractions")
globCopy(project_root + "/Libraries/pure-data/extra/**/*-help.pd", "./Abstractions")

globCopy(project_root + "/Libraries/pd-else/Abstractions/Control/*.pd", "./Abstractions/else")
globCopy(project_root + "/Libraries/pd-else/Abstractions/Audio/*.pd", "./Abstractions/else")
globCopy(project_root + "/Libraries/pd-else/Abstractions/Extra/*.pd", "./Abstractions/else")
globCopy(project_root + "/Libraries/pd-else/Source/Extra/luadeps/*.lua", "./Abstractions/else")
globCopy(project_root + "/Libraries/pd-else/Source/Control/*.pd_luajit", "./Abstractions/else")
globCopy(project_root + "/Libraries/pd-else/Source/Audio/*.pd_luajit", "./Abstractions/else")
copyFile(project_root + "/Resources/Patches/lua.pd_luajit", "./Abstractions/else")
copyFile(project_root + "/Libraries/pd-lua/pdlua/hello.pd_lua", "./Abstractions/else")  # used in [lua] help
copyFile(project_root + "/Resources/Patches/playhead.pd", "./Abstractions")
copyFile(project_root + "/Resources/Patches/param.pd", "./Abstractions")
copyFile(project_root + "/Resources/Patches/daw_storage.pd", "./Abstractions")
copyFile(project_root + "/Resources/Patches/plugin_latency.pd", "./Abstractions")
# copyFile("../../Patches/beat.pd", "./Abstractions")

globMove("Abstractions/*-help.pd", "./Documentation/5.reference")
copyDir(project_root + "/Libraries/pd-else/Documentation/Help-files/", "./Documentation/9.else")
copyFile(project_root + "/Libraries/pd-else/Documentation/Extra-files/f2s~-help.pd", "./Documentation/9.else")

# copyFile("../../Patches/beat-help.pd", "./Documentation/5.reference")
copyFile(project_root + "/Resources/Patches/param-help.pd", "./Documentation/5.reference")
copyFile(project_root + "/Resources/Patches/playhead-help.pd", "./Documentation/5.reference")
copyFile(project_root + "/Resources/Patches/daw_storage-help.pd", "./Documentation/5.reference")
copyFile(project_root + "/Resources/Patches/plugin_latency-help.pd", "./Documentation/5.reference")

globCopy(project_root + "/Libraries/pd-cyclone/cyclone_objects/abstractions/*.pd", "./Abstractions/cyclone")
copyDir(project_root + "/Libraries/pd-cyclone/documentation/help_files", "./Documentation/10.cyclone")
globCopy(project_root + "/Libraries/pd-cyclone/documentation/extra_files/*", "./Documentation/10.cyclone/")
moveFile(project_root + "/Libraries/pd-cyclone/documentation/extra_files/All_about_cyclone.pd", "./Abstractions/cyclone/")  # help files want to find this here
moveFile("./Documentation/10.cyclone/dsponoff~.pd", "./Abstractions/cyclone/dsponoff~.pd")
copyDir(project_root + "/Libraries/pd-else/Documentation/Live-Electronics-Tutorial/", "./Documentation/12.live-electronics-tutorial")

makeDir("Documentation/11.heavylib")
copyDir(project_root + "/Libraries/heavylib", "./Abstractions/heavylib")
globMove("./Abstractions/heavylib/*-help.pd", "./Documentation/11.heavylib")

removeFile("Documentation/Makefile.am")

makeDir("Extra")
copyDir(project_root + "/Libraries/pd-else/Documentation/Extra-files", "Extra/else")
globCopy("Extra/else/audio/*", "Extra/else")
removeDir("Extra/else/audio")

copyFile(project_root + "/Libraries/pd-else/Documentation/README.pdf", "Extra/else")
copyDir(project_root + "/Libraries/pd-else/Source/Audio/sfz~/sfz", "Extra/else/sfz")
copyDir(project_root + "/Resources/Patches/Presets", "./Extra/Presets")

convert_merda.process(project_root + "/Libraries/pd-else/Abstractions/Merda/Modules", output_dir + "/Merda_temp")

globCopy(output_dir + "/Merda_temp/*", "./Extra/else")
copyDir(project_root + "/Libraries/pd-else/Abstractions/Merda/Modules/brane-presets", "./Extra/else/brane-presets")
removeDir(output_dir + "/Merda_temp")

globCopy(project_root + "/Libraries/pure-data/doc/sound/*", "Extra/else")

# Our folder is called "Documentation" instead of "doc", which makes some file paths in default helpfiles invalid
replaceTextInFolder("Documentation/5.reference", "../doc/5.reference/", "../Documentation/5.reference/")
replaceTextInFolder("Documentation/5.reference", "../doc/sound/", "../Documentation/sound/")
replaceTextInFolder("Abstractions/cyclone", "All_objects", "All_cyclone_objects")

# pd-lua
makeDir("Extra/pdlua")

pdlua_srcdir = project_root + "/Libraries/pd-lua/"
for src in ["pd.lua", "COPYING", "README", "pdlua/tutorial/examples/pdx.lua"]:
    copyFile(pdlua_srcdir+src, "./Extra/pdlua")
# These are developer docs, we don't need them.
# copyDir(pdlua_srcdir+"doc", "./Extra/pdlua/doc")
makeDir("Documentation/13.pdlua")
for src in ["pdlua*-help.pd"]:
    globCopy(pdlua_srcdir+src, "./Documentation/13.pdlua")
for src in ["pdlua"]:
    copyDir(pdlua_srcdir+src, "./Documentation/13.pdlua/"+src)

# The Lua 'complex' and 'sqlite3' modules these examples need aren't available
for file in ["complex-help.pd", "complex.pd_lua", "complex.pd_luax"]:
    removeFile("Documentation/13.pdlua/pdlua/examples/" + file)
for line in ["#X obj 144 159 requirer complex;\n", "#X obj 146 214 requirer sqlite3;\n",
             "#X text 57 68 This should find the package next to the .pd_lua?;\n",
             "#X text 57 95 Or should it look next to the containing .pd patch?;\n",
             "#X text 56 183 This only \"works\" because of a dirty dirty hack...;\n"]:
    replaceTextInFile("Documentation/13.pdlua/pdlua/examples/requirer-help.pd", line, "")

if package_gem:
    makeDir("Abstractions/Gem")

    copyDir(project_root + "/Libraries/Gem/help", "Documentation/14.gem")
    copyDir(project_root + "/Libraries/Gem/examples", "Documentation/14.gem/examples")
    copyDir(project_root + "/Libraries/Gem/doc", "Documentation/14.gem/examples/Documentation")
    globCopy(project_root + "/Libraries/Gem/abstractions/*.pd", "Abstractions/Gem/")
    globMove("Abstractions/Gem/*-help.pd", "Documentation/14.gem/")

    # Helper abstractions like _gemwin live in Gem's help folder, but the examples and help files
    # in subfolders expect them on the search path (in vanilla Gem, help files are installed flat)
    for src in glob.glob(project_root + "/Libraries/Gem/help/_*.pd"):
        if not src.endswith("-help.pd"):
            copyFile(src, "Abstractions/Gem/")

    # Gem classes only exist as [Gem/name] until a patch declares -lib Gem, so the abstractions must use that prefix
    gem_objects = [f[:-5] for f in os.listdir(project_root + "/Resources/Manual/reference/Gem") if f.endswith(".json")]
    gem_object_regex = re.compile(r"^(#X obj -?\d+ -?\d+ )(" + "|".join(map(re.escape, gem_objects)) + r")(?=[\s;,])", re.M)
    for file_path in glob.glob("Abstractions/Gem/*.pd"):
        with open(file_path, 'r', encoding='utf-8') as file:
            content = gem_object_regex.sub(r"\1Gem/\2", file.read())
        with open(file_path, 'w', encoding='utf-8') as file:
            file.write(content)
    replaceTextInFile("Abstractions/Gem/_glsl.compile.pd", " glsl_", " Gem/glsl_")

    # Not available in plugdata: the window is provided by [gemwin], and these objects are obsolete or need hardware
    for file in [
        "Documentation/14.gem/gemcocoawindow-help.pd",
        "Documentation/14.gem/gemglfw2window-help.pd",
        "Documentation/14.gem/gemglfw3window-help.pd",
        "Documentation/14.gem/gemglutwindow-help.pd",
        "Documentation/14.gem/gemglxwindow-help.pd",
        "Documentation/14.gem/gemmacwindow-help.pd",
        "Documentation/14.gem/gemmacoswindow-help.pd",
        "Documentation/14.gem/gemsdlwindow-help.pd",
        "Documentation/14.gem/gemsdl2window-help.pd",
        "Documentation/14.gem/gemw32window-help.pd",
        "Documentation/14.gem/gemorb-help.pd",
        "Documentation/14.gem/gemtablet-help.pd",
        "Documentation/14.gem/pix_indycam-help.pd",
        "Documentation/14.gem/part_velsphere-help.pd",
        "Documentation/14.gem/part_velcone-help.pd",
        "Documentation/14.gem/examples/08.io/02.Tablet.pd",
        "Documentation/14.gem/examples/08.io/03.Orb.pd",
        "Documentation/14.gem/examples/08.io/04.UseOrb.pd",
        "Documentation/14.gem/_textbbox.pd",  # helper abstraction, already copied to Abstractions/Gem
    ]:
        removeFile(file)

    # Text objects look for vera.ttf in the search path
    copyFile(project_root + "/Libraries/Gem/examples/data/vera.ttf", "Abstractions/Gem/")

    makeDir("Extra/Gem")  # user can put plugins and resources in here

    # extract precompiled Gem plugins for our architecture
    system = platform.system().lower()
    architecture = platform.architecture()
    machine = platform.machine()

changeWorkingDir("../")

makeArchive("Filesystem", "./", "./plugdata_version")

removeDir(output_dir + "/plugdata_version")

def generateBinaryDataArchive(output_dir, file_list):
    os.makedirs(output_dir, exist_ok=True)

    archive_data = bytearray()
    file_index = []

    for filepath in file_list:
        if os.path.isfile(filepath):
            var_name = os.path.basename(filepath).replace('.', '_').replace('-', '_')
            with open(filepath, "rb") as f:
                content = f.read()
            offset = len(archive_data)
            size = len(content)
            archive_data.extend(content)
            file_index.append({'var_name': var_name, 'offset': offset, 'size': size})

    with open(os.path.join(output_dir, "plugdata-resources.bin"), "wb") as f:
        f.write(archive_data)

    enum_values = ",\n    ".join(d['var_name'] for d in file_index)
    resource_table = "\n".join(f"    {{ {d['offset']}, {d['size']} }}," for d in file_index)

    header_content = f"""#pragma once

#include <cstdint>
#include <vector>
#include <cstring>
#include <juce_core/juce_core.h>
#include <juce_audio_processors/juce_audio_processors.h>

namespace BinaryData {{

enum Resource {{
    {enum_values}
}};

constexpr int namedResourceListSize = {len(file_index)};

struct ResourceInfo {{
    uint32_t offset;
    uint32_t size;
}};

static constexpr ResourceInfo resources[] = {{
{resource_table}
}};

inline juce::File getResourceFile() {{
#if JUCE_IOS
    static juce::File const resourceFile = [] {{
        auto const executableDir = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
        auto const sharedFile = juce::File::getContainerForSecurityApplicationGroupIdentifier("group.com.plugdata.plugdata").getChildFile("plugdata-resources.bin");

        if (juce::PluginHostType::getPluginLoadedAs() != juce::AudioProcessor::wrapperType_AudioUnitv3) {{
            auto const bundledFile = executableDir.getChildFile("plugdata-resources.bin");
            if (bundledFile.existsAsFile() && (sharedFile.getSize() != bundledFile.getSize() || sharedFile.getLastModificationTime() != bundledFile.getLastModificationTime()))
                bundledFile.copyFileTo(sharedFile);
            return bundledFile;
        }}

        auto const appBundleFile = executableDir.getParentDirectory().getParentDirectory().getChildFile("plugdata-resources.bin");
        return appBundleFile.createInputStream() != nullptr ? appBundleFile : sharedFile;
    }}();
    return resourceFile;
#else
#if JUCE_MAC
    // Inside a .lproj folder, because codesign seals files in there as optional (see package-macOS.sh)
    if (juce::PluginHostType::getPluginLoadedAs() != juce::AudioProcessor::wrapperType_LV2)
        return juce::File::getSpecialLocation(juce::File::currentExecutableFile)
            .getParentDirectory().getParentDirectory()
            .getChildFile("Resources/plugdata.lproj/plugdata-resources.bin");
#endif
    // JUCE resolves a relative executable path against the current working directory on every call
    static auto const resourceFile = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
        .getParentDirectory()
        .getChildFile("plugdata-resources.bin");
    return resourceFile;
#endif
}}

inline std::vector<char> getResource(Resource resource) {{
    auto resourceFile = getResourceFile();
    if (!resourceFile.existsAsFile()) {{
        jassertfalse; // could not load resource file!
        return {{}};
    }}

    const auto& r = resources[resource];
    std::vector<char> data(r.size);

    juce::FileInputStream stream(resourceFile);
    if (stream.openedOk()) {{
        stream.setPosition(r.offset);
        stream.read(data.data(), r.size);
    }}

    return data;
}}

inline int getResourceSize(Resource resource) {{
    return resources[resource].size;
}}

inline std::unique_ptr<juce::FileInputStream> createInputStream(Resource resource) {{
    auto resourceFile = getResourceFile();
    if (!resourceFile.existsAsFile())
        return nullptr;

    auto stream = std::make_unique<juce::FileInputStream>(resourceFile);
    if (!stream->openedOk())
        return nullptr;

    const auto& r = resources[resource];
    stream->setPosition(r.offset);
    // Note: caller should only read up to r.size bytes
    return stream;
}}

inline unsigned char* getResourceCopy(Resource resource) {{
    auto data = getResource(resource);
    if (data.empty())
        return nullptr;
    auto* copy = (unsigned char*)malloc(data.size());
    std::memcpy(copy, data.data(), data.size());
    return copy;
}}

inline juce::Image loadImage(Resource resource) {{
    auto image = getResource(resource);
    return juce::ImageFileFormat::loadFrom(image.data(), image.size());
}}

inline juce::Typeface::Ptr loadFont(Resource resource) {{
    auto font = getResource(resource);
    auto typeface = juce::Typeface::createSystemTypefaceFor(font.data(), font.size());
#if JUCE_WINDOWS
    // Direct2D uses the thinnest weight of a variable font, unless we ask for the default settings
    if (auto defaultTypeface = typeface->cloneWithVariableSettings({{}}))
        return defaultTypeface;
#endif
    return typeface;
}}

}} // namespace BinaryData
"""
    with open(os.path.join(output_dir, "BinaryData.h"), "w") as f:
        f.write(header_content)

resources = [
    project_root + "/Resources/Fonts/IconFont.ttf",
    project_root + "/Resources/Fonts/InterVariable.ttf",
    project_root + "/Resources/Fonts/NotoEmoji.ttf",
    project_root + "/Resources/Fonts/RobotoMonoVariable.ttf",
    project_root + "/Resources/Icons/plugdata_large_logo.png",
    project_root + "/Resources/Icons/plugdata_logo.png",
    "Documentation.bin",
    "Filesystem"
]

# Font for the classic themes, macOS and iOS use Menlo instead
if platform.system() != "Darwin":
    resources.append(project_root + "/Libraries/pure-data/font/DejaVuSansMono-Bold.ttf")

generateBinaryDataArchive("../BinaryData", resources)
