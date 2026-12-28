#include "Connection.h"
#include "Iolet.h"

// Simulates the direct mouse interactions a user performs on canvas content:
// dragging objects (with grid snapping enabled), resizing GUI objects by
// their corner, making connections both by clicking and by dragging between
// iolets, manipulating a segmented connection, and opening/closing the object
// text editor.
//
// These paths are unreachable from the other tests (which create objects and
// connections through the patch API), so ObjectGrid::performMove/performResize,
// Object::mouseDown/mouseDrag/mouseUp, Iolet's connect-by-click and
// connect-by-drag state machines and Connection's mouse handling otherwise
// never run. Synthetic MouseEvents are delivered directly to the components,
// with event times set so length-of-press checks behave like a real drag.

class ObjectInteractionTest : public PlugDataUnitTest
{
public:
    ObjectInteractionTest(PluginEditor* editor) : PlugDataUnitTest(editor, "Object Interaction Test")
    {
    }

private:
    void perform() override
    {
        auto* settings = SettingsFile::getInstance();
        previousGridEnabled = settings->getProperty<int>("grid_enabled");
        previousGridType = settings->getProperty<int>("grid_type");
        // Enable every grid mode, so both absolute-grid and relative
        // object-edge snapping run during the drag
        settings->setProperty("grid_enabled", 1);
        settings->setProperty("grid_type", 3);

        cnv = editor->getTabComponent().openPatch(String(
            "#N canvas 100 100 700 500 12;\n"
            "#X obj 50 50 f;\n"
            "#X obj 300 60 f;\n"
            "#X obj 50 150 osc~ 440;\n"
            "#X obj 300 150 dac~;\n"
            "#X obj 50 250 cnv 15 100 80 empty empty empty 20 12 0 14 #e0e0e0 #404040 0;\n"
            "#X obj 300 250 +~;\n"));

        if (!cnv || cnv->objects.size() != 6) {
            signalDone(false);
            return;
        }

        // Patches opened from existing content start locked (run mode); all the
        // interactions below need edit mode. Objects cache the lock state via a
        // listener callback, so give it a tick to propagate before dragging.
        cnv->locked.setValue(false);

        int i = 0;
        for (auto* obj : cnv->objects) {
            objects[i++] = obj;
        }

        buildSteps();
        Timer::callAfterDelay(50, [this] { runNextStep(0); });
    }

    static MouseEvent makeEvent(Component* c, Point<float> const pos, Point<float> const downPos, bool const dragged, int const clicks = 1, int const extraModifiers = 0)
    {
        auto const now = Time::getCurrentTime();
        return MouseEvent(Desktop::getInstance().getMainMouseSource(),
                          pos, ModifierKeys::leftButtonModifier | extraModifiers,
                          0.0f, 0.0f, 0.0f, 0.0f, 0.0f, c, c,
                          now, downPos, now - RelativeTime::milliseconds(300), clicks, dragged);
    }

    // The outlet row starts after the inlets in Object::iolets
    static Iolet* getOutlet(Object* obj, int const idx) { return obj->iolets[obj->numInputs + idx]; }
    static Iolet* getInlet(Object* obj, int const idx) { return obj->iolets[idx]; }

    void buildSteps()
    {
        steps.clear();

        // --- Drag object 0 towards near-alignment with object 1, so the
        //     object-edge snap (tolerance 6px) engages alongside the grid ---
        steps.add([this] {
            beginTest("Drag an object with grid snapping enabled");
            cnv->deselectAll();
            auto* obj = objects[0].getComponent();
            positionBeforeDrag = obj->getPosition();
            dragStart = obj->getLocalBounds().getCentre().toFloat();
            auto const dragEnd = dragStart + Point<float>(80.0f, 8.0f);
            obj->mouseDown(makeEvent(obj, dragStart, dragStart, false));
            obj->mouseDrag(makeEvent(obj, dragEnd, dragStart, true));
            obj->mouseUp(makeEvent(obj, dragEnd, dragStart, true));
            expect(obj->getPosition() != positionBeforeDrag, "the drag must have moved the object");
        });

        // --- Resize the [cnv] object by its bottom-right corner ---
        steps.add([this] {
            beginTest("Resize a GUI object by its corner");
            cnv->deselectAll();
            cnv->setSelected(objects[4].getComponent(), true);
            // Objects cache their selected state via an async change broadcast,
            // which mouseMove needs to arm the resize zone. Flush it synchronously
            // so the zone arms deterministically on the next step.
            cnv->selectedComponents.sendSynchronousChangeMessage();
        });
        steps.add([this] {
            auto* obj = objects[4].getComponent();
            expect(obj->isSelected(), "the object must be selected before resizing");
            widthBeforeResize = obj->getWidth();
            // mouseMove sets the resize zone; only works on selected objects
            dragStart = Point<float>(obj->getWidth() - Object::margin, obj->getHeight() - Object::margin);
            auto const dragEnd = dragStart + Point<float>(30.0f, 21.0f);
            obj->mouseMove(makeEvent(obj, dragStart, dragStart, false));
            obj->mouseDown(makeEvent(obj, dragStart, dragStart, false));
            obj->mouseDrag(makeEvent(obj, dragEnd, dragStart, true));
            obj->mouseUp(makeEvent(obj, dragEnd, dragStart, true));
            expect(obj->getWidth() > widthBeforeResize, "the resize must have grown the object");
        });

        // --- Connect [osc~] to [dac~] by clicking outlet, then inlet ---
        steps.add([this] {
            beginTest("Connect by clicking an outlet, then an inlet");
            expect(!getValue<bool>(cnv->locked), "canvas must be unlocked");
            clickIolet(getOutlet(objects[2].getComponent(), 0));
            expect(!cnv->connectionsBeingCreated.empty(), "pending connection must exist right after the outlet click");
        });
        steps.add([this] {
            expect(!cnv->connectionsBeingCreated.empty(), "clicking an outlet must start a pending connection");
            clickIolet(getInlet(objects[3].getComponent(), 0));
        });

        // --- Connect [osc~] to [+~] by dragging from outlet to inlet ---
        steps.add([this] {
            beginTest("Connect by dragging from an outlet to an inlet");
            // The connection exists on the pd side; sync the components now
            // so we can assert on it
            cnv->performSynchronise();
            expect(cnv->connections.size() == 1, "connect-by-click must have created a connection, have " + String(static_cast<int>(cnv->connections.size())));
            auto* outlet = getOutlet(objects[2].getComponent(), 0);
            auto const centre = outlet->getLocalBounds().getCentre().toFloat();
            dragStart = centre;
            // A drag with >100ms of mouse press queues the connection start
            outlet->mouseDrag(makeEvent(outlet, centre + Point<float>(5.0f, 5.0f), centre, true));
            dragStartDeadline = Time::getMillisecondCounterHiRes() + 5000.0;
        });
        steps.add([this] {
            // runNextStep waits for the asynchronous connection start before
            // delivering the rest of the drag.
            auto* outlet = getOutlet(objects[2].getComponent(), 0);
            auto* target = getInlet(objects[5].getComponent(), 0);
            expect(cnv->connectionsBeingCreated.size() == 1
                    && cnv->connectionsBeingCreated[0]->getIolet() == outlet,
                "the pending drag must start at the osc~ outlet");
            auto const targetPos = outlet->getLocalPoint(target, target->getLocalBounds().getCentre().toFloat());
            outlet->mouseDrag(makeEvent(outlet, targetPos, dragStart, true));
            expect(cnv->nearestIolet == target, "the drag must target the +~ inlet before release");
            outlet->mouseUp(makeEvent(outlet, targetPos, dragStart, true));

            // Creating the Pd connection queues a canvas update. Flush that
            // update before counting components, as we do for connect-by-click.
            cnv->performSynchronise();
            expect(cnv->connections.size() == 2, "connect-by-drag must have created a second connection, have " + String(static_cast<int>(cnv->connections.size())));
        });

        // --- Select a connection, make it segmented and drag a segment ---
        steps.add([this] {
            beginTest("Manipulate a segmented connection");
            if (cnv->connections.size()) {
                auto* connection = *cnv->connections.begin();
                cnv->deselectAll();
                cnv->setSelected(connection, true);
                connection->setSegmented(true);

                auto const middle = connection->getLocalBounds().getCentre().toFloat();
                dragStart = middle;
                connection->mouseDown(makeEvent(connection, middle, middle, false));
                connection->mouseDrag(makeEvent(connection, middle + Point<float>(0.0f, 15.0f), middle, true));
                connection->mouseUp(makeEvent(connection, middle + Point<float>(0.0f, 15.0f), middle, true));
            }
        });

        // --- Open and close the object text editor ---
        steps.add([this] {
            beginTest("Open and close the object text editor");
            cnv->deselectAll();
            if (auto* obj = objects[0].getComponent()) {
                obj->showEditor();
            }
        });
        steps.add([this] {
            cnv->hideAllActiveEditors();
        });

        // --- On the absolute grid, objects go to the grid position nearest to the mouse ---
        steps.add([] {
            SettingsFile::getInstance()->setProperty("grid_type", 1);
        });
        steps.add([this] {
            beginTest("Drag on the absolute grid");
            dragObject({ 10.0f, 300.0f });
        });
        steps.add([this] {
            auto const gridSize = cnv->objectGrid.gridSize;
            positionBeforeDrag = objects[0]->getPosition();
            dragObject({ gridSize + 2.0f, -2.0f });
            expect(objects[0]->getPosition() == positionBeforeDrag + Point<int>(gridSize, 0), "a small upward movement must not move the object up a cell");
        });

        steps.add([this] {
            beginTest("Resize on the absolute grid");
            cnv->deselectAll();
            cnv->setSelected(objects[4].getComponent(), true);
            cnv->selectedComponents.sendSynchronousChangeMessage();
        });
        // For both corners, the first resize puts the edges on the grid
        steps.add([this] { resizeObject(true, { 10.0f, 10.0f }); });
        steps.add([this] {
            auto const gridSize = cnv->objectGrid.gridSize;
            auto const before = objects[4]->getBounds();
            resizeObject(true, { gridSize + 2.0f, -2.0f });
            expect(objects[4]->getBounds() == before.withWidth(before.getWidth() + gridSize), "the bottom-right corner must go to the nearest grid position");
        });
        steps.add([this] { resizeObject(false, { -10.0f, -10.0f }); });
        steps.add([this] {
            auto const gridSize = cnv->objectGrid.gridSize;
            auto const before = objects[4]->getBounds();
            resizeObject(false, { 2.0f - gridSize, -2.0f });
            expect(objects[4]->getBounds() == before.withLeft(before.getX() - gridSize), "the top-left corner must go to the nearest grid position");
            auto const moved = objects[0]->getPosition() - objects[4]->getPosition();
            expect(moved.x % gridSize == 0 && moved.y % gridSize == 0, "resized edges must line up with moved objects");
            expect((objects[4]->getWidth() - Object::doubleMargin) % gridSize == 0, "opposite edges must be whole cells apart");
        });

        steps.add([this] {
            beginTest("Alt-drag on the absolute grid");
            positionBeforeDrag = objects[0]->getPosition();
            dragObject({ 6.0f, -2.0f }, ModifierKeys::altModifier, false);
        });
        steps.add([this] {
            auto const gridSize = cnv->objectGrid.gridSize;
            auto* obj = objects[0].getComponent();
            auto const dragEnd = dragStart + Point<float>(gridSize + 2.0f, -2.0f);
            obj->mouseDrag(makeEvent(obj, dragEnd, dragStart, true, 1, ModifierKeys::altModifier));
            obj->mouseUp(makeEvent(obj, dragEnd, dragStart, true, 1, ModifierKeys::altModifier));
            expect(obj->getPosition() == positionBeforeDrag, "the original must stay in place");
            expectSelectionAt(positionBeforeDrag + Point<int>(gridSize, 0), "the duplicate must stay under the mouse");
            cnv->duplicateSelection();
            expectSelectionAt(positionBeforeDrag + Point<int>(gridSize * 2, 0), "duplicating again must repeat the dragged distance");
        });
    }

    void dragObject(Point<float> const distance, int const modifiers = 0, bool const release = true)
    {
        cnv->deselectAll();
        auto* obj = objects[0].getComponent();
        dragStart = obj->getLocalBounds().getCentre().toFloat();
        obj->mouseDown(makeEvent(obj, dragStart, dragStart, false, 1, modifiers));
        obj->mouseDrag(makeEvent(obj, dragStart + distance, dragStart, true, 1, modifiers));
        if (release)
            obj->mouseUp(makeEvent(obj, dragStart + distance, dragStart, true, 1, modifiers));
    }

    // Resizes the [cnv] object by its bottom-right or top-left corner
    void resizeObject(bool const bottomRight, Point<float> const distance)
    {
        auto* obj = objects[4].getComponent();
        auto const corners = obj->getLocalBounds().reduced(Object::margin).toFloat();
        dragStart = bottomRight ? corners.getBottomRight() : corners.getTopLeft();
        obj->mouseMove(makeEvent(obj, dragStart, dragStart, false));
        obj->mouseDown(makeEvent(obj, dragStart, dragStart, false));
        obj->mouseDrag(makeEvent(obj, dragStart + distance, dragStart, true));
        obj->mouseUp(makeEvent(obj, dragStart + distance, dragStart, true));
    }

    void expectSelectionAt(Point<int> const position, String const& message)
    {
        auto const selection = cnv->getSelectionOfType<Object>();
        expect(selection.size() == 1 && selection.front()->getPosition() == position, message);
    }

    void clickIolet(Iolet* iolet)
    {
        auto const centre = iolet->getLocalBounds().getCentre().toFloat();
        iolet->mouseEnter(makeEvent(iolet, centre, centre, false));
        iolet->mouseUp(makeEvent(iolet, centre, centre, false));
        iolet->mouseExit(makeEvent(iolet, centre, centre, false));
    }

    void runNextStep(int const stepIndex)
    {
        if (!cnv) {
            signalDone(false);
            return;
        }
        if (dragStartDeadline != 0.0) {
            if (cnv->connectingWithDrag && !cnv->connectionsBeingCreated.empty()) {
                dragStartDeadline = 0.0;
            } else if (Time::getMillisecondCounterHiRes() >= dragStartDeadline) {
                expect(false, "timed out waiting for the pending drag connection");
                finish();
                return;
            } else {
                // Yield to the message loop instead of assuming callAsync has
                // completed by the next fixed-delay step.
                Timer::callAfterDelay(10, [this, stepIndex] { runNextStep(stepIndex); });
                return;
            }
        }
        if (stepIndex >= steps.size()) {
            finish();
            return;
        }

        steps[stepIndex]();

        Timer::callAfterDelay(30, [this, stepIndex] {
            runNextStep(stepIndex + 1);
        });
    }

    void finish()
    {
        auto* settings = SettingsFile::getInstance();
        settings->setProperty("grid_enabled", previousGridEnabled);
        settings->setProperty("grid_type", previousGridType);

        auto& tabbar = editor->getTabComponent();
        while (auto* c = tabbar.getCurrentCanvas())
            tabbar.closeTab(c);

        signalDone(true);
    }

    HeapArray<std::function<void()>> steps;
    Component::SafePointer<Canvas> cnv;
    Component::SafePointer<Object> objects[6];
    Point<float> dragStart;
    Point<int> positionBeforeDrag;
    double dragStartDeadline = 0.0;
    int widthBeforeResize = 0;
    int previousGridEnabled = 0, previousGridType = 0;
};
