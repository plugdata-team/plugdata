/*
 // Copyright (c) 2015-2022 Pierre Guillot and Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#include <juce_gui_basics/juce_gui_basics.h>

#include "Utility/Config.h"
#include "Utility/Fonts.h"

#include "Patch.h"
#include "Instance.h"
#include "Interface.h"
#include "Objects/ObjectBase.h"
#include "PluginEditor.h"

extern "C" {
#include <m_pd.h>
#include <g_canvas.h>
#include <m_imp.h>
#include <g_undo.h>

extern void canvas_reload(t_symbol* name, t_symbol* dir, t_glist* except);
}

namespace pd {

Patch::Patch(pd::WeakReference patchPtr, Instance* parentInstance, bool const ownsPatch, File patchFile)
    : instance(parentInstance)
    , closePatchOnDelete(ownsPatch)
    , lastViewportScale(SettingsFile::getInstance()->getProperty<float>("default_zoom") / 100.0f)
    , canPatchUndo(false)
    , canPatchRedo(false)
    , isPatchDirty(false)
    , currentFile(std::move(patchFile))
    , ptr(std::move(patchPtr))
{
    jassert(parentInstance);
    updateTitle();

    // Otherwise object implementations only get created once an editor shows the patch
    if (ownsPatch)
        instance->updateObjectImplementations();
}

Patch::~Patch()
{
    // Only close the patch if this is a top-level patch
    // Otherwise, this is a subpatcher and it will get cleaned up by Pd
    // when the object is deleted
    if (closePatchOnDelete && instance) {
        if (auto patch = ptr.get<void>()) {
            instance->clearObjectImplementationsForPatch(this); // Make sure that there are no object implementations running in the background!
            libpd_closefile(patch.get());
        }
    }
}

Rectangle<int> Patch::getGraphBounds() const
{
    if (auto cnv = ptr.get<t_canvas>()) {
        ScopedCurrentCanvas scopedCurrent(cnv.get());
        if (cnv->gl_isgraph) {
            cnv->gl_pixwidth = std::max(10, cnv->gl_pixwidth);
            cnv->gl_pixheight = std::max(10, cnv->gl_pixheight);
            return { cnv->gl_xmargin, cnv->gl_ymargin, cnv->gl_pixwidth, cnv->gl_pixheight };
        }
    }
    return { 0, 0, 0, 0 };
}

Rectangle<int> Patch::getBounds() const
{
    if (auto cnv = ptr.get<t_canvas>()) {
        auto width = cnv->gl_screenx2 - cnv->gl_screenx1;
        auto height = cnv->gl_screeny2 - cnv->gl_screeny1;
        return { cnv->gl_screenx1, cnv->gl_screeny1, width, height };
    }
    return { 0, 0, 0, 0 };
}

bool Patch::isDirty() const
{
    return isPatchDirty;
}

bool Patch::canUndo() const
{
    return canPatchUndo;
}

bool Patch::canRedo() const
{
    return canPatchRedo;
}

void Patch::savePatch(URL const& locationURL)
{
    auto location = locationURL.getLocalFile();
    auto url = locationURL;

#if !JUCE_IOS
    // The save dialog doesn't always add the extension for us (on Linux, or with JUCE's own file browser)
    // Remember the file that actually gets written, otherwise the next save can't find it and asks for a location again
    if (!location.hasFileExtension("pd")) {
        location = location.getSiblingFile(location.getFileName() + ".pd");
        url = URL(location);
    }
#endif

    String const fullPathname = location.getParentDirectory().getFullPathName();
    String const filename = location.getFileName();

    auto* dir = instance->generateSymbol(fullPathname.replace("\\", "/"));
    auto* file = instance->generateSymbol(filename);

    if (auto patch = ptr.get<t_glist>()) {
        setTitle(filename);
        untitledPatchNum = 0;
        canvas_dirty(patch.get(), 0);

#if JUCE_IOS
        // on iOS, saving with pd's normal method doesn't work
        // we need to use an outputstream on a URL
        auto const patchText = getCanvasContent();
        auto const outputStream = locationURL.createOutputStream();
        auto* fileStream = dynamic_cast<FileOutputStream*>(outputStream.get());

        // The stream opens an existing file for appending
        bool saved = fileStream && fileStream->openedOk() && fileStream->setPosition(0) && fileStream->truncate().wasOk()
            && fileStream->write(patchText.toRawUTF8(), patchText.getNumBytesAsUTF8());
        if (saved) {
            fileStream->flush();
            saved = fileStream->getStatus().wasOk();
        }

        if (saved) {
            instance->logMessage("saved to: " + location.getFullPathName());
        } else {
            canvas_dirty(patch.get(), 1);
            instance->logError("Couldn't save patch to: " + location.getFullPathName());
        }
        canvas_rename(patch.get(), file, dir);
#else
        pd::Interface::saveToFile(patch.get(), file, dir);
#endif

        currentFile = location;
        currentURL = url;
        instance->reloadAbstractions(location, patch.get());
    }
}

t_glist* Patch::getRoot() const
{
    if (auto patch = ptr.get<t_canvas>()) {
        return canvas_getrootfor(patch.get());
    }

    return nullptr;
}

bool Patch::isSubpatch() const
{
    if (auto patch = ptr.get<t_canvas>()) {
        return getRoot() != patch.get() && !canvas_isabstraction(patch.get());
    }

    return false;
}

void Patch::updateUndoRedoState(SmallString undoName, SmallString redoName)
{
    if (undoName == "props")
        undoName = "Change property";
    if (redoName == "props")
        redoName = "Change property";

    canPatchUndo = undoName != "no";
    canPatchRedo = redoName != "no";
    lastUndoSequence = undoName.substring(0, 1).toUpperCase() + undoName.substring(1);
    lastRedoSequence = redoName.substring(0, 1).toUpperCase() + redoName.substring(1);
}

void Patch::savePatch()
{
    String const fullPathname = currentFile.getParentDirectory().getFullPathName();
    String const filename = currentFile.hasFileExtension("pd") ? currentFile.getFileName() : currentFile.getFileName() + ".pd";

    auto* dir = instance->generateSymbol(fullPathname.replace("\\", "/"));
    auto* file = instance->generateSymbol(filename);

    if (auto patch = ptr.get<t_glist>()) {

        setTitle(filename);
        untitledPatchNum = 0;
        canvas_dirty(patch.get(), 0);

        pd::Interface::saveToFile(patch.get(), file, dir);
    }

    MessageManager::callAsync([instance = juce::WeakReference(this->instance), file = this->currentFile, ptr = this->ptr] {
        if (instance) {
            if (auto patch = ptr.get<t_glist>()) {
                instance->reloadAbstractions(file, patch.get());
            }
        }
    });
}

void Patch::setVisible(bool const shouldVis)
{
    if (auto patch = ptr.get<t_glist>()) {
        if (shouldVis != patch->gl_havewindow) {
            t_atom vis { A_FLOAT, { .w_float = static_cast<float>(shouldVis) } };
            pd_typedmess(patch.cast<t_pd>(), instance->generateSymbol("vis"), 1, &vis);
            if (shouldVis) {
                pd_typedmess(patch.cast<t_pd>(), instance->generateSymbol("map"), 1, &vis);
            }
        }
    }
}

Connections Patch::getConnections() const
{
    Connections connections;

    if (auto patch = ptr.get<t_glist>()) {
        t_linetraverser t;
        t_outconnect* oc;
        // Get connections from pd
        linetraverser_start(&t, patch.get());

        while ((oc = linetraverser_next_nosize(&t))) {
            connections.emplace_back(WeakReference(oc, instance), t.tr_inno, t.tr_ob2, t.tr_outno, t.tr_ob);
        }
    }

    return connections;
}

HeapArray<pd::WeakReference> Patch::getObjects()
{
    HeapArray<pd::WeakReference> objects;
    if (auto patch = ptr.get<t_glist>()) {
        for (t_gobj* y = patch->gl_list; y; y = y->g_next) {
            objects.emplace_back(y, instance);
        }
    }

    return objects;
}

t_gobj* Patch::createObject(int const x, int const y, String const& name)
{

    StringArray tokens;
    tokens.addTokens(name.replace("\\ ", "__%SPACE%__"), true); // Prevent "/ " from being tokenised

    ObjectThemeManager::get()->formatObject(tokens);

    // Make sure empty arguments don't get removed, causing argument order to shift
    if (tokens.contains("\\")) {
        auto const protectedText = tokens.joinIntoString(" ").replace("\\ ", "__%SPACE%__");
        tokens.clear();
        tokens.addTokens(protectedText, true);
    }

    if (tokens[0] == "garray") {
        if (auto patch = ptr.get<t_glist>()) {
            auto arrayPasta = "#N canvas 0 0 450 250 (subpatch) 0;\n#X array @arrName 100 float 2;\n#X coords 0 1 100 -1 200 140 1;\n#X restore " + String(x) + " " + String(y) + " graph;";

            instance->setThis();
            auto const* newArraySymbol = pd::Interface::getUnusedArrayName();
            arrayPasta = arrayPasta.replace("@arrName", String::fromUTF8(newArraySymbol->s_name));

            pd::Interface::paste(patch.get(), arrayPasta.toRawUTF8());
            return pd::Interface::getNewest(patch.get());
        }
    } else if (tokens[0] == "graph") {
        if (auto patch = ptr.get<t_glist>()) {
            auto const graphPasta = "#N canvas 0 0 450 250 (subpatch) 1;\n#X coords 0 1 100 -1 200 140 1 0 0;\n#X restore " + String(x) + " " + String(y) + " graph;";
            pd::Interface::paste(patch.get(), graphPasta.toRawUTF8());
            return pd::Interface::getNewest(patch.get());
        }
    }

    t_symbol* typesymbol = instance->generateSymbol("obj");

    if (tokens[0] == "msg") {
        typesymbol = instance->generateSymbol("msg");
        tokens.remove(0);
    }
    if (tokens[0] == "comment") {
        typesymbol = instance->generateSymbol("text");
        tokens.remove(0);
    }
    if (tokens[0] == "floatbox") {
        typesymbol = instance->generateSymbol("floatatom");
        tokens.remove(0);
    }
    if (tokens[0] == "listbox") {
        typesymbol = instance->generateSymbol("listbox");
        tokens.remove(0);
    }
    if (tokens[0] == "symbolbox") {
        typesymbol = instance->generateSymbol("symbolatom");
        tokens.remove(0);
    }
    if (tokens[0] == "+") {
        tokens.set(0, "\\+");
    }

    tokens.removeEmptyStrings();

    int const argc = tokens.size() + 2;

    auto argv = SmallArray<t_atom>(argc);

    // Set position
    SETFLOAT(argv.data(), static_cast<float>(x));
    SETFLOAT(argv.data() + 1, static_cast<float>(y));

    for (int i = 0; i < tokens.size(); i++) {
        // check if string is a valid number
        auto token = tokens[i].replace("__%SPACE%__", "\\ ");
        auto charptr = token.getCharPointer();
        auto ptr = charptr;
        CharacterFunctions::readDoubleValue(ptr); // This will read the number and increment the pointer to be past the number
        if (ptr - charptr == token.getNumBytesAsUTF8()) {
            SETFLOAT(argv.data() + i + 2, token.getFloatValue());
        } else {
            SETSYMBOL(argv.data() + i + 2, instance->generateSymbol(token));
        }
    }

    if (auto patch = ptr.get<t_glist>()) {
        return pd::Interface::createObject(patch.get(), typesymbol, argc, argv.data());
    }

    return nullptr;
}

t_gobj* Patch::renameObject(t_object* obj, String const& name)
{
    StringArray tokens;
    tokens.addTokens(name, false);

    // These names make another kind of box, which Pd can't do by retyping an object
    if (StringArray { "msg", "comment", "floatbox", "symbolbox", "listbox", "garray", "graph" }.contains(tokens[0])) {
        int const x = obj->te_xpix, y = obj->te_ypix;
        startUndoSequence("Retype");
        removeObjects({ &obj->te_g });
        finishRemove();
        auto* newObject = createObject(x, y, name);
        endUndoSequence("Retype");
        return newObject;
    }

    ObjectThemeManager::get()->formatObject(tokens);
    String const newName = tokens.joinIntoString(" ");

    if (auto patch = ptr.get<t_glist>()) {
        pd::Interface::renameObject(patch.get(), &obj->te_g, newName.toRawUTF8(), newName.getNumBytesAsUTF8());
        return pd::Interface::getNewest(patch.get());
    }

    return nullptr;
}

void Patch::copy(SmallArray<t_gobj*> const& objects)
{
    if (auto patch = ptr.get<t_glist>()) {
        int size;
        char const* text = pd::Interface::copy(patch.get(), &size, objects);
        auto copied = String::fromUTF8(text, size);
        MessageManager::callAsync([copied]() mutable { SystemClipboard::copyTextToClipboard(copied); });
    }
}

String Patch::translatePatchAsString(String const& patchAsString, Point<int> const position)
{
    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();

    int canvasDepth = 0;

    auto isObject = [](StringArray const& tokens) {
        return tokens[0] == "#X" && tokens[1] != "connect" && tokens[1] != "f" && tokens[2].containsOnly("-0123456789") && tokens[3].containsOnly("-0123456789");
    };

    // blank message objects have a comma after their position: "#X msg 0 0, f 9;"
    // this normally isn't an issue, but because they are blank, the comma is next to the number token and doesn't get parsed correctly
    auto isMsg = [](StringArray const& tokens) {
        return tokens[0] == "#X" && tokens[1] == "msg";
    };

    auto isStartingCanvas = [](StringArray const& tokens) {
        return tokens[0] == "#N" && tokens[1] == "canvas" && tokens[2].containsOnly("-0123456789") && tokens[3].containsOnly("-0123456789") && tokens[4].containsOnly("-0123456789") && tokens[5].containsOnly("-0123456789");
    };

    auto isEndingCanvas = [](StringArray const& tokens) {
        return tokens[0] == "#X" && tokens[1] == "restore" && tokens[2].containsOnly("-0123456789") && tokens[3].containsOnly("-0123456789");
    };

    for (auto& line : StringArray::fromLines(patchAsString)) {

        line = line.upToLastOccurrenceOf(";", false, false);

        auto tokens = StringArray::fromTokens(line, true);

        if (isStartingCanvas(tokens)) {
            canvasDepth++;
        }

        if (canvasDepth == 0) {
            if (isObject(tokens)) {
                minX = std::min(minX, tokens[2].getIntValue());
                minY = std::min(minY, tokens[3].getIntValue());
            } else if (isMsg(tokens)) {
                minX = std::min(minX, tokens[2].getIntValue());
                minY = std::min(minY, tokens[3].removeCharacters(",").getIntValue());
            }
        }

        if (isEndingCanvas(tokens)) {
            if (canvasDepth == 1) {
                minX = std::min(minX, tokens[2].getIntValue());
                minY = std::min(minY, tokens[3].getIntValue());
            }
            canvasDepth--;
        }
    }

    canvasDepth = 0;
    auto toPaste = StringArray::fromLines(patchAsString);
    for (auto& line : toPaste) {
        line = line.upToLastOccurrenceOf(";", false, false);
        auto tokens = StringArray::fromTokens(line, true);
        if (isStartingCanvas(tokens)) {
            canvasDepth++;
        }

        if (canvasDepth == 0) {
            if (isObject(tokens)) {
                tokens.set(2, String(tokens[2].getIntValue() - minX + position.x));
                tokens.set(3, String(tokens[3].getIntValue() - minY + position.y));
                line = tokens.joinIntoString(" ");
            } else if (isMsg(tokens)) {
                tokens.set(2, String(tokens[2].getIntValue() - minX + position.x));
                tokens.set(3, String(tokens[3].removeCharacters(",").getIntValue() - minY + position.y) + ",");
                line = tokens.joinIntoString(" ");
            }
        }

        if (isEndingCanvas(tokens)) {
            if (canvasDepth == 1) {
                tokens.set(2, String(tokens[2].getIntValue() - minX + position.x));
                tokens.set(3, String(tokens[3].getIntValue() - minY + position.y));
            }

            line = tokens.joinIntoString(" ");

            canvasDepth--;
        }

        line += ";";
    }

    return toPaste.joinIntoString("\n");
}

void Patch::paste(Point<int> const position)
{
    auto const text = SystemClipboard::getTextFromClipboard();

    auto const translatedObjects = translatePatchAsString(text, position);

    if (auto patch = ptr.get<t_glist>()) {
        pd::Interface::paste(patch.get(), translatedObjects.toRawUTF8());
    }
}

void Patch::duplicate(SmallArray<t_gobj*> const& objects, t_outconnect const* connection)
{
    if (auto patch = ptr.get<t_glist>()) {
        pd::Interface::duplicateSelection(patch.get(), objects, connection);
    }
}

void Patch::deselectAll()
{
    if (auto patch = ptr.get<t_glist>()) {
        glist_noselect(patch.get());
    }
}

bool Patch::hasConnection(t_object* src, int const nout, t_object* sink, int const nin) const
{
    if (auto patch = ptr.get<t_glist>()) {
        return pd::Interface::hasConnection(patch.get(), src, nout, sink, nin);
    }

    return false;
}

bool Patch::canConnect(t_object* src, int const nout, t_object* sink, int const nin) const
{
    if (auto patch = ptr.get<t_glist>()) {

        return pd::Interface::canConnect(patch.get(), src, nout, sink, nin);
    }

    return false;
}

void Patch::createConnection(t_object* src, int const nout, t_object* sink, int const nin)
{
    if (auto patch = ptr.get<t_glist>()) {
        pd::Interface::createConnection(patch.get(), src, nout, sink, nin);
    }
}

WeakReference Patch::createAndReturnConnection(t_object* src, int const nout, t_object* sink, int const nin)
{
    if (auto patch = ptr.get<t_glist>()) {
        if (auto* oc = pd::Interface::createConnection(patch.get(), src, nout, sink, nin))
            return WeakReference(oc, instance);
    }

    return nullptr;
}

void Patch::removeConnection(t_object* src, int const nout, t_object* sink, int const nin, t_symbol* connectionPath)
{
    if (auto patch = ptr.get<t_glist>()) {
        pd::Interface::removeConnection(patch.get(), src, nout, sink, nin, connectionPath);
    }
}

t_outconnect* Patch::setConnctionPath(t_object* src, int const nout, t_object* sink, int const nin, t_symbol* oldConnectionPath, t_symbol* newConnectionPath)
{
    if (auto patch = ptr.get<t_glist>()) {
        return pd::Interface::setConnectionPath(patch.get(), src, nout, sink, nin, oldConnectionPath, newConnectionPath);
    }

    return nullptr;
}

void Patch::moveObjects(SmallArray<t_gobj*> const& objects, int const dx, int const dy)
{
    if (auto patch = ptr.get<t_glist>()) {
        pd::Interface::moveObjects(patch.get(), dx, dy, objects);
    }
}

void Patch::moveObjectTo(t_gobj* object, int const x, int const y)
{
    if (auto patch = ptr.get<t_glist>()) {
        // Originally this was +1544, but caused issues with alignment tools being off-by xy +2px.
        // FIXME: why do we have to do this at all?
        pd::Interface::moveObject(patch.get(), object, x + 1542, y + 1542);
    }
}

void Patch::finishRemove()
{
    if (auto patch = ptr.get<t_glist>()) {
        pd::Interface::finishRemove(patch.get());
    }
}

void Patch::removeObjects(SmallArray<t_gobj*> const& objects)
{
    if (auto patch = ptr.get<t_glist>()) {
        pd::Interface::removeObjects(patch.get(), objects);
    }
}

void Patch::startUndoSequence(String const& name)
{
    if (auto patch = ptr.get<t_glist>()) {
        canvas_undo_add(patch.get(), UNDO_SEQUENCE_START, instance->generateSymbol(name)->s_name, nullptr);
    }
}

void Patch::endUndoSequence(String const& name)
{
    if (auto patch = ptr.get<t_glist>()) {
        canvas_undo_add(patch.get(), UNDO_SEQUENCE_END, instance->generateSymbol(name)->s_name, nullptr);
    }
}

void Patch::undo()
{
    if (auto patch = ptr.get<t_glist>()) {
        auto const x = patch.get();
        glist_noselect(x);

        pd::Interface::undo(patch.get());
    }
}

void Patch::redo()
{
    if (auto patch = ptr.get<t_glist>()) {
        auto const x = patch.get();
        glist_noselect(x);

        pd::Interface::redo(patch.get());
    }
}

void Patch::updateTitle(SmallString const& newTitle, bool const dirty)
{
    title = newTitle;
    isPatchDirty = dirty;
}

void Patch::updateTitle()
{
    if (auto patch = ptr.get<t_glist>()) {
        String name = String::fromUTF8(patch->gl_name->s_name);

        int argc = 0;
        t_atom* argv = nullptr;

        canvas_setcurrent(patch.get());
        canvas_getargs(&argc, &argv);
        canvas_unsetcurrent(patch.get());

        if (argc) {
            name += " (";
            for (int i = 0; i < argc; i++) {
                char namebuf[MAXPDSTRING];
                atom_string(&argv[i], namebuf, MAXPDSTRING);
                name += String::fromUTF8(namebuf);
                if (i != argc - 1)
                    name += " ";
            }
            name += ")";
        }

        title = name.isEmpty() ? "Untitled Patcher" : name;
    } else {
        title = "Untitled Patcher";
    }
}

String Patch::getTitle() const
{
    return title.toString();
}

void Patch::setTitle(String const& newTitle)
{
    if (newTitle.isEmpty()) {
        title = "Untitled Patcher";
    } else {
        title = newTitle;
    }

    auto* pathSym = instance->generateSymbol(getCurrentFile().getFullPathName());

    StackArray<t_atom, 2> args;
    SETSYMBOL(&args[0], instance->generateSymbol(title));
    SETSYMBOL(&args[1], pathSym);

    if (auto patch = ptr.get<t_glist>()) {
        pd_typedmess(patch.cast<t_pd>(), instance->generateSymbol("rename"), 2, args.data());
    }

    MessageManager::callAsync([instance = juce::WeakReference(this->instance)] {
        if (instance)
            instance->titleChanged();
    });
}

void Patch::setUntitled()
{
    // find the lowest `Untitled-N` number, for the new patch title
    int lowestNumber = 0;
    for (auto const& patch : instance->patches) {
        lowestNumber = std::max(lowestNumber, patch->untitledPatchNum);
    }
    lowestNumber += 1;

    untitledPatchNum = lowestNumber;
    setTitle("Untitled-" + String(lowestNumber));
}

URL Patch::getCurrentURL() const
{
    return currentURL;
}

File Patch::getCurrentFile() const
{
    return currentFile;
}

// This gets the raw patch path from Pd instead of our own stored path
// We should probably move over to using this everywhere eventually
File Patch::getPatchFile() const
{
    if (auto patch = ptr.get<t_glist>()) {
        auto* dir = canvas_getdir(patch.get())->s_name;
        auto* name = patch->gl_name->s_name;
        return File(String::fromUTF8(dir)).getChildFile(String::fromUTF8(name)).getFullPathName();
    }

    return File();
}

void Patch::setCurrentFile(URL const& newURL)
{
    currentFile = newURL.getLocalFile();
    currentURL = newURL;
}

String Patch::getCanvasContent() const
{
    t_binbuf* binbuf;
    if (auto patch = ptr.get<t_canvas>()) {
        binbuf = pd::Interface::getCanvasBinbuf(patch.get());
    } else {
        return { };
    }

    return pd::Interface::getBinbufText(binbuf);
}

void Patch::reloadPatch(File const& changedPatch, t_glist* except)
{
    sys_lock();
    auto* dir = gensym(changedPatch.getParentDirectory().getFullPathName().replace("\\", "/").toRawUTF8());
    auto* file = gensym(changedPatch.getFileName().toRawUTF8());
    canvas_reload(file, dir, except);
    sys_unlock();
}

} // namespace pd
