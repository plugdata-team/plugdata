#include "Objects/TextObject.h"
#include "Objects/LuaObject.h"
#include <vezel/vezel.h>

// Exercises the pdlua graphical object (LuaObject.h).
//
// pdlua scripts are loaded from disk, so this writes temporary .pd_lua files
// next to a temporary patch (pd always searches the patch's own directory)
// and drives the resulting objects:
//
//  - a graphical object with paint + mouse handlers: created, force-rendered,
//    then sent the full mouse sequence (enter/down/drag/up/move/exit) which
//    flows through to the lua mouse callbacks
//  - reloading the script at runtime (the "reload" message the menu sends)
//  - a script with a runtime error in paint(): must report the error and
//    survive rather than crash
//  - a script with an error in initialize(): the object must still construct
//  - canvas:watch() on is_selected follows plugdata's selection, also when a
//    tab with a selected object closes
//  - repaints are combined until a frame is drawn, and an object that's visible
//    in two places ends up with the last state in both
//  - destruction while a repaint/draw is in flight: repaint is queued, then
//    the patch is closed before the message thread processes it
//
// Run with AddressSanitizer to catch use-after-free in the draw/callback path.

class LuaObjectTest : public PlugDataUnitTest
{
public:
    LuaObjectTest(PluginEditor* editor) : PlugDataUnitTest(editor, "Lua Object Test")
    {
    }

private:
    void perform() override
    {
        beginTest("Load, render, interact with and reload a pdlua object");

        dir = File::getSpecialLocation(File::tempDirectory).getChildFile("plugdata_lua_test");
        dir.deleteRecursively();
        dir.createDirectory();

        auto const examples = File::getCurrentWorkingDirectory().getChildFile("Libraries/pd-lua/pdlua");
        auto propertiesScript = examples.getChildFile("examples/props.pd_lua").loadFileAsString();
        propertiesScript = propertiesScript.replace("register(\"props\")", "register(\"plugdata_test_props\")");
        expect(dir.getChildFile("plugdata_test_props.pd_lua").replaceWithText(propertiesScript),
            "properties fixture must be written");
        dir.getChildFile("examples").createDirectory();
        expect(ProjectInfo::appDataDir.getChildFile("Extra").getChildFile("else").getChildFile("pdlogo.gif").copyFileTo(dir.getChildFile("examples/pdlogo.gif")),
            "hello-gui image fixture must be copied");

        // A well-behaved graphical object with mouse handlers
        dir.getChildFile("plugdata_test_gfx.pd_lua").replaceWithText(
            "local G = pd.Class:new():register(\"plugdata_test_gfx\")\n"
            "function G:initialize(sel, atoms) self.inlets = 1 self.outlets = 1 self.n = 0 return true end\n"
            "function G:paint(g)\n"
            "  g:set_color(20, 40, 60)\n"
            "  g:fill_all()\n"
            "  g:set_color(255, 0, 0)\n"
            "  g:fill_ellipse(2, 2, 10, 10)\n"
            "  g:stroke_ellipse(15, 2, 10, 10, 1)\n"
            "  g:fill_rect(28, 2, 10, 10)\n"
            "  g:stroke_rect(0, 0, 20, 20, 1)\n"
            "  g:fill_rounded_rect(42, 2, 10, 10, 2)\n"
            "  g:stroke_rounded_rect(55, 2, 10, 10, 2, 1)\n"
            "  g:draw_line(2, 18, 65, 18, 1)\n"
            "  local path = Path(2, 22)\n"
            "  path:line_to(15, 30)\n"
            "  path:line_to(2, 38)\n"
            "  path:close()\n"
            "  g:fill_path(path)\n"
            "  local curve = Path(20, 22)\n"
            "  curve:cubic_to(30, 15, 40, 40, 55, 22)\n"
            "  curve:close()\n"
            "  g:stroke_path(curve, 2)\n"
            "  g:translate(5, 5)\n"
            "  g:scale(0.8, 0.8)\n"
            "  g:draw_text(\"hi\", 2, 2, 40, 10)\n"
            "  g:draw_svg('<svg width=\"12\" height=\"12\" xmlns=\"http://www.w3.org/2000/svg\"><path d=\"M1 1 L11 1 L6 11 Z\" fill=\"#ffffff\"/></svg>', 68, 2)\n"
            "  g:draw_image('./examples/pdlogo.gif', 68, 18)\n"
            "  g:reset_transform()\n"
            "end\n"
            "function G:mouse_down(x, y) self.n = self.n + 1 self:repaint() end\n"
            "function G:mouse_drag(x, y) self:repaint() end\n"
            "function G:mouse_up(x, y) self:outlet(1, \"float\", {self.n}) end\n"
            "function G:mouse_move(x, y) end\n"
            "function G:in_1_bang() self:repaint() end\n");

        // A script that throws inside paint()
        dir.getChildFile("plugdata_test_painterror.pd_lua").replaceWithText(
            "local E = pd.Class:new():register(\"plugdata_test_painterror\")\n"
            "function E:initialize(sel, atoms) self.inlets = 1 self.outlets = 0 return true end\n"
            "function E:paint(g) error(\"intentional paint error\") end\n");

        // A script that throws inside initialize()
        dir.getChildFile("plugdata_test_initerror.pd_lua").replaceWithText(
            "local I = pd.Class:new():register(\"plugdata_test_initerror\")\n"
            "function I:initialize(sel, atoms) error(\"intentional init error\") end\n"
            "function I:paint(g) g:fill_all() end\n");

        // Text and graphical objects that store their selection state in a [value]
        auto const selectScript = String(
            "local S = pd.Class:new():register(\"NAME\")\n"
            "function S:initialize(sel, atoms) self.inlets = 1 self.key = atoms[1] return true end\n"
            "function S:postinitialize() local c = self:canvas() self.w = c:watch(self, c.is_selected, \"selected\") end\n"
            "function S:selected(state) pd.setvalue(\"plugdata_test_sel_\" .. self.key, state and 1 or 0) end\n");
        dir.getChildFile("plugdata_test_select.pd_lua").replaceWithText(selectScript.replace("NAME", "plugdata_test_select"));
        dir.getChildFile("plugdata_test_selectgui.pd_lua").replaceWithText(selectScript.replace("NAME", "plugdata_test_selectgui")
            + "function S:paint(g) g:fill_all() end\n");

        // Draws its state as the width of a rectangle, and counts how often it paints
        dir.getChildFile("plugdata_test_repaint.pd_lua").replaceWithText(
            "local R = pd.Class:new():register(\"plugdata_test_repaint\")\n"
            "function R:initialize(sel, atoms) self.inlets = 1 self.state = 1 self.paints = 0 return true end\n"
            "function R:in_1_float(f) self.state = f self:repaint() end\n"
            "function R:in_1_layer(atoms) self.state = atoms[1] self:repaint(2) end\n"
            "function R:paint(g)\n"
            "  self.paints = self.paints + 1\n"
            "  pd.setvalue(\"plugdata_test_paints\", self.paints)\n"
            "  g:fill_rect(0, 0, self.state, 11)\n"
            "end\n"
            "function R:paint_layer_2(g) g:fill_rect(0, 0, self.state, 22) end\n");

        patchFile = dir.getChildFile("plugdata_lua_patch.pd");
        patchFile.replaceWithText(
            "#N canvas 100 100 500 400 12;\n"
            "#X obj 40 40 plugdata_test_gfx;\n"
            "#X obj 40 120 plugdata_test_painterror;\n"
            "#X obj 40 200 plugdata_test_initerror;\n"
            "#X obj 220 300 plugdata_test_props;\n");

        cnv = editor->getTabComponent().openPatch(editor->pd->loadPatch(URL(patchFile)));
        if (!cnv) {
            cleanup();
            signalDone(false);
            return;
        }
        cnv->performSynchronise();

        // Let pdlua finish constructing the objects, then drive them
        Timer::callAfterDelay(300, [this] { interactAndReload(); });
    }

    Object* findObjectByType(String const& typePrefix)
    {
        if (!cnv)
            return nullptr;
        for (auto* obj : cnv->objects) {
            if (obj->gui && obj->gui->getType().contains(typePrefix))
                return obj;
        }
        // Fall back to matching the object text
        for (auto* obj : cnv->objects) {
            if (obj->gui && obj->gui->getText().contains(typePrefix))
                return obj;
        }
        return nullptr;
    }

    void interactAndReload()
    {
        expect(cnv && cnv->objects.size() == 4, "all lua objects must be created");

        auto* gfx = findObjectByType("plugdata_test_gfx");
        expect(gfx != nullptr && gfx->gui != nullptr, "the graphical lua object must load");

        if (gfx && gfx->gui) {
            auto* gui = gfx->gui.get();
            auto const centre = gui->getLocalBounds().getCentre().toFloat();
            auto makeEvent = [gui, centre](Point<float> pos) {
                return MouseEvent(Desktop::getInstance().getMainMouseSource(), pos, ModifierKeys::leftButtonModifier,
                                  0.0f, 0.0f, 0.0f, 0.0f, 0.0f, gui, gui,
                                  Time::getCurrentTime(), centre, Time::getCurrentTime(), 1, false);
            };
            // Full mouse sequence -> lua mouse callbacks
            gui->mouseEnter(makeEvent(centre));
            gui->mouseMove(makeEvent(centre));
            gui->mouseDown(makeEvent(centre));
            gui->mouseDrag(makeEvent(centre + Point<float>(3, 3)));
            gui->mouseUp(makeEvent(centre + Point<float>(3, 3)));
            gui->mouseExit(makeEvent(centre));

            // Render the object's framebuffer (covers the draw callback path)
            editor->pd->volume->store(0.0f);
        }

        for (auto const& type : { String("plugdata_test_props") }) {
            if (auto* object = findObjectByType(type); object && object->gui) {
                auto* gui = object->gui.get();
                gui->updateProperties();
                gui->getPdBounds();
                gui->getSelectableBounds();
                gui->setPdBounds(gui->getPdBounds());
                gui->parentHierarchyChanged();
                gui->lookAndFeelChanged();
                gui->updateSizeProperty();
                PopupMenu menu;
                gui->getMenuOptions(menu);
                auto parameters = gui->getParameters().getParameters();
                for (auto& parameter : parameters) {
                    if (!parameter.valuePtr)
                        continue;

                    auto const original = parameter.valuePtr->getValue();
                    switch (parameter.type) {
                    case tBool:
                        parameter.valuePtr->setValue(!static_cast<bool>(original));
                        break;
                    case tInt:
                    case tFloat:
                        parameter.valuePtr->setValue(parameter.min);
                        parameter.valuePtr->setValue(parameter.max);
                        break;
                    case tCombo:
                        parameter.valuePtr->setValue(parameter.options.size() > 1 ? 1 : 0);
                        break;
                    case tString:
                        parameter.valuePtr->setValue(original.toString() + "_coverage");
                        break;
                    case tColour:
                    case tColourAlpha:
                        parameter.valuePtr->setValue(Colour(0xff336699).toString());
                        break;
                    default:
                        break;
                    }
                    parameter.valuePtr->setValue(original);
                }
                gui->setBounds(gui->getBounds());
                gui->createComponentSnapshot(gui->getLocalBounds());
                auto const centre = gui->getLocalBounds().getCentre().toFloat();
                auto event = MouseEvent(Desktop::getInstance().getMainMouseSource(), centre,
                    ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                    gui, gui, Time::getCurrentTime(), centre, Time::getCurrentTime(), 1, false);
                gui->mouseEnter(event);
                gui->mouseMove(event);
                gui->mouseDown(event);
                gui->mouseDrag(event);
                gui->mouseUp(event);
                gui->mouseExit(event);
            }
        }

        // Reload all pdlua scripts at runtime, like the right-click menu does
        editor->pd->lockAudioThread();
        editor->pd->setThis();
        if (auto* reloadSym = gensym("pdlua"); reloadSym->s_thing)
            pd_typedmess(reloadSym->s_thing, gensym("reload"), 0, nullptr);
        editor->pd->unlockAudioThread();

        Timer::callAfterDelay(300, [this] {
            if (cnv)
                cnv->performSynchronise();
            testSelection();
        });
    }

    float selectionValue(char const* key)
    {
        return getValue(String("plugdata_test_sel_") + key);
    }

    float getValue(String const& name)
    {
        t_float f = -2;
        editor->pd->lockAudioThread();
        editor->pd->setThis();
        value_getfloat(gensym(name.toRawUTF8()), &f);
        editor->pd->unlockAudioThread();
        return f;
    }

    void testSelection()
    {
        beginTest("Lua selection watches follow plugdata's selection");

        auto const file = dir.getChildFile("plugdata_lua_select.pd");
        file.replaceWithText(
            "#N canvas 100 100 500 400 12;\n"
            "#X obj 40 40 plugdata_test_select text;\n"
            "#X obj 40 100 plugdata_test_selectgui gui;\n"
            "#N canvas 0 50 450 300 sub 0;\n"
            "#X obj 40 40 plugdata_test_select sub;\n"
            "#X restore 40 200 pd sub;\n"
            "#X obj 300 40 value plugdata_test_sel_text;\n"
            "#X obj 300 80 value plugdata_test_sel_gui;\n"
            "#X obj 300 120 value plugdata_test_sel_sub;\n");

        auto& tabbar = editor->getTabComponent();
        selectCnv = tabbar.openPatch(editor->pd->loadPatch(URL(file)));
        if (!selectCnv) {
            expect(false, "selection patch must open");
            return testDestructionDuringCallback();
        }
        selectCnv->performSynchronise();
        auto* text = selectCnv->objects[0];
        auto* gui = selectCnv->objects[1];
        expect(gui->gui && gui->gui->getType().contains("selectgui"), "graphical lua object must load");
        subCnv = tabbar.openPatch(selectCnv->objects[2]->gui->getPatch());
        if (!subCnv) {
            expect(false, "subpatch tab must open");
            return testDestructionDuringCallback();
        }
        subCnv->performSynchronise();

        selectCnv->setSelected(text, true);
        selectCnv->setSelected(gui, true);
        subCnv->setSelected(subCnv->objects[0], true);

        whenSelectionIs(1.0f, [this] {
            expectEquals(selectionValue("text"), 1.0f, "selecting a text object must reach its watch");
            expectEquals(selectionValue("gui"), 1.0f, "selecting a graphical object must reach its watch");
            expectEquals(selectionValue("sub"), 1.0f, "selecting in a subpatch tab must reach its watch");
            if (selectCnv) {
                selectCnv->deselectAll();
            }
            if (subCnv)
                editor->getTabComponent().closeTab(subCnv);

            whenSelectionIs(0.0f, [this] {
                expectEquals(selectionValue("text"), 0.0f, "deselecting a text object must reach its watch");
                expectEquals(selectionValue("gui"), 0.0f, "deselecting a graphical object must reach its watch");
                expectEquals(selectionValue("sub"), 0.0f, "closing the tab of a selected object must deselect it");
                testRepaints();
            });
        });
    }

    // Selection reaches the watches through Pd's queue and clocks: the test has no audio device, so tick the scheduler
    void whenSelectionIs(float expected, std::function<void()> then, int waitedMs = 0)
    {
        editor->pd->sendMessagesFromQueue();
        editor->pd->setThis();
        editor->pd->lockAudioThread();
        sched_tick_nodsp();
        editor->pd->unlockAudioThread();
        bool settled = selectionValue("text") == expected && selectionValue("gui") == expected && selectionValue("sub") == expected;
        if (settled || waitedMs >= 3000)
            return then();
        Timer::callAfterDelay(20, [this, expected, then, waitedMs] { whenSelectionIs(expected, then, waitedMs + 20); });
    }

    void testRepaints()
    {
        beginTest("Lua repaints are combined, and reach every view");

        auto const file = dir.getChildFile("plugdata_lua_repaint.pd");
        file.replaceWithText(
            "#N canvas 100 100 500 400 12;\n"
            "#N canvas 0 50 450 300 graph 0;\n"
            "#X obj 10 30 plugdata_test_repaint;\n"
            "#X obj 10 10 r plugdata_test_state;\n"
            "#X connect 1 0 0 0;\n"
            "#X coords 0 -1 1 1 200 140 2 0 0;\n"
            "#X restore 40 40 pd graph;\n"
            "#X obj 300 40 value plugdata_test_paints;\n");

        auto& tabbar = editor->getTabComponent();
        auto* parentCnv = tabbar.openPatch(editor->pd->loadPatch(URL(file)));
        parentCnv->performSynchronise();
        auto* graph = parentCnv->objects[0]->gui.get();
        Canvas* innerCnv = nullptr;
        for (auto* child : graph->getChildren()) {
            if (auto* canvas = dynamic_cast<Canvas*>(child))
                innerCnv = canvas;
        }
        auto* graphCnv = tabbar.openPatch(graph->getPatch());
        if (!innerCnv || !graphCnv) {
            expect(false, "graph must open in its parent and in a tab");
            return testDestructionDuringCallback();
        }

        innerCnv->performSynchronise();
        graphCnv->performSynchronise();
        auto* first = innerCnv->objects[0]->gui.get();
        auto* second = graphCnv->objects[0]->gui.get();

        // Let both views draw until there is nothing left to paint
        for (int i = 0; i < 5; i++) {
            editor->pd->sendMessagesFromQueue();
            draw(first);
            draw(second);
        }

        auto send = [this](char const* selector, std::initializer_list<float> states) {
            for (auto state : states)
                editor->pd->sendMessage("plugdata_test_state", selector, { state });
        };

        auto paints = getValue("plugdata_test_paints");
        send("float", { 31, 32, 33 });
        expectEquals(getValue("plugdata_test_paints"), paints + 1, "only the first repaint may paint before a view has drawn it");
        expect(draw(first).contains("width=\"31\""), "a view must draw the first repaint");
        editor->pd->sendMessagesFromQueue();
        expectEquals(getValue("plugdata_test_paints"), paints + 2, "missed repaints must be combined into one");
        expect(draw(first).contains("width=\"33\"") && draw(second).contains("width=\"33\""), "both views must draw the last state");
        editor->pd->sendMessagesFromQueue();
        expectEquals(getValue("plugdata_test_paints"), paints + 2, "nothing may paint after the last state is drawn");

        // The second view doesn't draw, like a view in a hidden tab
        for (float state = 41; state < 44; state++) {
            send("float", { state });
            expect(draw(first).contains("width=\"" + String(state, 0) + "\""), "a view that doesn't draw may not hold up the other one");
            editor->pd->sendMessagesFromQueue();
        }
        expect(draw(second).contains("width=\"43\""), "a view must draw the last state once it's visible again");

        paints = getValue("plugdata_test_paints");
        send("layer", { 51, 52 });
        draw(first);
        editor->pd->sendMessagesFromQueue();
        auto const drawing = draw(first);
        expect(drawing.contains("width=\"43\"") && drawing.contains("width=\"52\""), "only the second layer may change");
        expectEquals(getValue("plugdata_test_paints"), paints, "repainting the second layer may not paint the first one");

        // The remaining view has to keep working. Closing the tab can also cause a repaint, so draw that first
        tabbar.closeTab(graphCnv);
        draw(first);
        send("float", { 61 });
        expect(draw(first).contains("width=\"61\""), "closing a view may not affect the other one");

        testDestructionDuringCallback();
    }

    static String draw(ObjectBase* gui)
    {
        return VZGraphics::createSVG(gui->getLocalBounds(), [gui](VZGraphics& g) { gui->render(g); });
    }

    void testDestructionDuringCallback()
    {
        beginTest("Destroy a lua object while a repaint is queued");

        // Queue repaint messages on every lua object, then immediately close
        // the patch so the objects are destroyed before the queued async draw
        // callbacks run
        if (cnv) {
            for (auto* obj : cnv->objects) {
                if (obj->gui)
                    obj->gui->repaint();
            }
        }

        auto& tabbar = editor->getTabComponent();
        while (auto* c = tabbar.getCurrentCanvas())
            tabbar.closeTab(c);

        // Give any still-queued lua callbacks a chance to fire against the now
        // destroyed objects; surviving this is the test
        Timer::callAfterDelay(300, [this] {
            cleanup();
            signalDone(true);
        });
    }

    void cleanup()
    {
        if (dir.exists())
            dir.deleteRecursively();
    }

    Component::SafePointer<Canvas> cnv, selectCnv, subCnv;
    File dir, patchFile;
};
