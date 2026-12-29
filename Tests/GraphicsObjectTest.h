#pragma once
#include "Objects/GraphicsObject.h"

// Tests plugdata_graphics.h with a Pd class that's written like a C external
class GraphicsObjectTest : public PlugDataUnitTest {
public:
    GraphicsObjectTest(PluginEditor* editor) : PlugDataUnitTest(editor, "Graphics Object Test")
    {
    }

private:
    struct External {
        t_object object;
        int width, height;
        int paints;
        bool repaintWhilePainting;
        t_plugdata_event lastEvent;

        static inline t_class* externalClass = nullptr;
        static inline t_plugdata_graphics const* graphics = nullptr;
        static inline External* last = nullptr;

        static void* create()
        {
            auto* x = reinterpret_cast<External*>(pd_new(externalClass));
            x->width = 60;
            x->height = 40;
            x->paints = 0;
            x->repaintWhilePainting = false;
            x->lastEvent = { };
            return last = x;
        }

        static int paint(External* x, t_plugdata_graphics const* g, int const layer)
        {
            if (layer > 2)
                return 0;

            graphics = g;
            if (layer == 2) {
                g->fill_rect(0, 0, 22, 22);
                return 1;
            }

            x->paints++;
            if (x->repaintWhilePainting)
                g->repaint(x, 0);

            g->set_color(20, 40, 60, 1);
            g->fill_all();
            g->fill_rect(0, 0, x->paints, 11);
            t_float const curve[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
            g->fill_path("MQCZ", curve, 6);
            g->stroke_path("MCC", curve, 6, 1); // Too few points for the last curve
            g->stroke_path(nullptr, nullptr, 0, 1);
            g->draw_text(nullptr, 0, 0, 10, 10, 0);
            return 1;
        }

        static int event(External* x, t_plugdata_event const* event)
        {
            x->lastEvent = *event;
            if (event->type == PLUGDATA_RESIZE) {
                x->width = event->x;
                x->height = std::min<int>(event->y, 50);
            }
            return event->type == PLUGDATA_MOUSE_WHEEL && event->modifiers & PLUGDATA_SHIFT;
        }

        static void getBounds(t_gobj* object, t_glist* glist, int* x1, int* y1, int* x2, int* y2)
        {
            auto const* x = reinterpret_cast<External*>(object);
            *x1 = text_xpix(&reinterpret_cast<External*>(object)->object, glist);
            *y1 = text_ypix(&reinterpret_cast<External*>(object)->object, glist);
            *x2 = *x1 + x->width;
            *y2 = *y1 + x->height;
        }

        static void setup()
        {
            static t_widgetbehavior widget = text_widgetbehavior;
            widget.w_getrectfn = getBounds;

            externalClass = class_new(gensym("plugdata_test_graphics"), reinterpret_cast<t_newmethod>(create), nullptr, sizeof(External), CLASS_DEFAULT, A_NULL);
            class_addmethod(externalClass, reinterpret_cast<t_method>(paint), gensym("__paint__"), A_CANT, A_NULL);
            class_addmethod(externalClass, reinterpret_cast<t_method>(event), gensym("__event__"), A_CANT, A_NULL);
            class_setwidget(externalClass, &widget);
        }
    };

    void perform() override
    {
        beginTest("An external draws itself and receives input");

        auto* pd = editor->pd;
        pd->lockAudioThread();
        if (!External::externalClass)
            External::setup();
        pd->unlockAudioThread();

        file.getFile().replaceWithText("#N canvas 100 100 500 400 12;\n#X obj 40 40 plugdata_test_graphics;\n");
        auto* cnv = editor->getTabComponent().openPatch(pd->loadPatch(URL(file.getFile())));
        cnv->performSynchronise();
        cnv->locked = true;

        auto* object = cnv->objects[0];
        auto* gui = object->gui.get();
        auto* x = External::last;
        expect(dynamic_cast<GraphicsObject*>(gui) != nullptr, "a class that paints itself must get a graphics object");

        // Draw until there is nothing left to paint
        for (int i = 0; i < 3; i++) {
            pd->sendMessagesFromQueue();
            draw(gui);
        }
        auto drawing = draw(gui);
        expect(drawing.contains("width=\"" + String(x->paints) + "\" height=\"11\"") && drawing.contains("width=\"22\" height=\"22\""), "both layers must be drawn");
        expect(drawing.contains("Q") && drawing.contains("C"), "curves must stay curves");

        auto const paints = x->paints;
        x->repaintWhilePainting = true;
        repaint(x);
        expectEquals(x->paints, paints + 1, "a repaint while painting may not paint right away");
        x->repaintWhilePainting = false;
        draw(gui);
        pd->sendMessagesFromQueue();
        expectEquals(x->paints, paints + 2, "a repaint while painting must paint the next frame");

        drawing = draw(gui);
        External::graphics->fill_rect(0, 0, 33, 33);
        expectEquals(draw(gui), drawing, "drawing outside of the paint method must be ignored");

        cnv->setSelected(object, true);
        expect(draw(gui) != drawing, "a selected object must have a different outline");
        cnv->setSelected(object, false);

        auto const modifiers = ModifierKeys(ModifierKeys::rightButtonModifier | ModifierKeys::shiftModifier);
        auto const now = Time::getCurrentTime();
        auto const mouse = MouseEvent(Desktop::getInstance().getMainMouseSource(), { 12, 34 }, modifiers, 0, 0, 0, 0, 0, gui, gui, now, { 12, 34 }, now, 2, false);
        gui->mouseDown(mouse);
        pd->sendMessagesFromQueue();
        auto const& event = x->lastEvent;
        expect(event.type == PLUGDATA_MOUSE_DOWN && event.x == 12 && event.y == 34 && event.clicks == 2, "mouse events must have the position and number of clicks");
        expectEquals(event.modifiers, PLUGDATA_RIGHT_BUTTON | PLUGDATA_SHIFT);

        gui->mouseWheelMove(mouse, { 0, 0.5f, false, false, false });
        expect(event.type == PLUGDATA_MOUSE_WHEEL && event.y == 0.5f, "wheel events must arrive right away");

        expect(!gui->keyPressed(KeyPress('a', ModifierKeys(), 'a')), "keys that the object doesn't use must reach the patch");
        expect(event.type == PLUGDATA_KEY && event.key == 'a' && event.keyname == pd->generateSymbol("a"), "keys must have the same number and name as in Pd");
        cnv->locked = false;
        x->lastEvent = { };
        gui->keyPressed(KeyPress('a', ModifierKeys(), 'a'));
        expect(event.type != PLUGDATA_KEY, "an unlocked object may not receive keys");

        gui->setPdBounds({ 40, 40, 101, 101 });
        x->paints = 0;
        Timer::callAfterDelay(200, [this, cnv = Component::SafePointer(cnv), object = Component::SafePointer(object), x] {
            expect(object->getObjectBounds() == Rectangle<int>(40, 40, 101, 51), "the object must decide its own size when it's resized");

            editor->pd->lockAudioThread();
            x->width = 80;
            External::graphics->resized(x);
            editor->pd->unlockAudioThread();
            Timer::callAfterDelay(200, [this, cnv, object] {
                expect(object->getObjectBounds() == Rectangle<int>(40, 40, 81, 51), "the object must be able to resize itself");
                editor->getTabComponent().closeTab(cnv.getComponent());
                signalDone(true);
            });
        });
    }

    void repaint(External* x)
    {
        editor->pd->lockAudioThread();
        External::graphics->repaint(x, 0);
        editor->pd->unlockAudioThread();
    }

    static String draw(ObjectBase* gui)
    {
        return VZGraphics::createSVG(gui->getLocalBounds(), [gui](VZGraphics& g) { gui->render(g); });
    }

    TemporaryFile file { ".pd" };
};
