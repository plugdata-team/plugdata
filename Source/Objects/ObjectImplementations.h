/*
 // Copyright (c) 2023 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once
#include "AllGuis.h"
#include "Utility/GlobalMouseListener.h"
#include <raw_keyboard_input/raw_keyboard_input.h>
#include <Objects/ImplementationBase.h>

class CanvasMouseObject final : public ImplementationBase
    , public pd::MessageListener
    , public MouseListener {

    AtomicValue<bool> zero = false;
    Point<int> lastPosition;
    Point<int> zeroPosition;
    Component::SafePointer<Canvas> cnv;
    Component::SafePointer<Canvas> parentCanvas;

public:
    CanvasMouseObject(t_gobj* ptr, t_canvas const* parent, PluginProcessor* pd)
        : ImplementationBase(ptr, parent, pd)
    {
        pd->registerMessageListener(this->ptr.getRawUnchecked<void>(), this);
    }

    ~CanvasMouseObject() override
    {
        pd->unregisterMessageListener(this);

        if (!cnv)
            return;

        cnv->removeMouseListener(this);
    }

    void update() override
    {
        if (pd->isPerformingGlobalSync)
            return;

        if (cnv) {
            cnv->removeMouseListener(this);
        }

        char* text;
        int size;

        t_glist* canvasToFind;
        if (auto mouse = ptr.get<t_fake_canvas_mouse>()) {
            binbuf_gettext(mouse->x_obj.te_binbuf, &text, &size);

            int depth = 0;

            auto const tokens = StringArray::fromTokens(String::fromUTF8(text, size), false);
            if (tokens.size() > 1 && tokens[1].containsOnly("0123456789")) {
                depth = tokens[1].getIntValue();
            }

            if (depth > 0) {
                canvasToFind = mouse->x_canvas->gl_owner;
            } else {
                canvasToFind = mouse->x_canvas;
            }
        } else {
            return;
        }

        cnv = getMainCanvas(canvasToFind);

        freebytes(text, static_cast<size_t>(size) * sizeof(char));

        if (!cnv)
            return;

        cnv->addMouseListener(this, true);
    }

    bool getMousePos(MouseEvent const& e, Point<int>& pos)
    {
        auto relativeEvent = e.getEventRelativeTo(cnv);

        pos = cnv->getLocalPoint(e.originalComponent, e.getPosition()) - cnv->canvasOrigin;
        bool const positionChanged = lastPosition != pos;
        lastPosition = pos;

        if (auto mouse = ptr.get<t_fake_canvas_mouse>()) {
            auto const* x = mouse->x_canvas;

            if (mouse->x_pos) {
                pos -= Point<int>(x->gl_obj.te_xpix, x->gl_obj.te_ypix);
            }
        }

        return positionChanged;
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        if (pd->isPerformingGlobalSync)
            return;

        if (auto mouse = ptr.get<t_fake_canvas_mouse>()) {
            if (!cnv || (mouse->x_enable_edit_mode || !getValue<bool>(cnv->locked))) {
                outlet_float(mouse->x_obj.ob_outlet, 1.0);
            }
        }
    }

    void mouseUp(MouseEvent const& e) override
    {
        if (pd->isPerformingGlobalSync)
            return;

        if (auto mouse = ptr.get<t_fake_canvas_mouse>()) {
            if (!cnv || (mouse->x_enable_edit_mode || getValue<bool>(cnv->locked))) {
                outlet_float(mouse->x_obj.ob_outlet, 0.0f);
            }
        }
    }

    void mouseMove(MouseEvent const& e) override
    {
        if (pd->isPerformingGlobalSync)
            return;

        Point<int> pos;
        bool const positionChanged = getMousePos(e, pos);

        if (zero) {
            zeroPosition = pos;
            zero = false;
        }

        pos -= zeroPosition;

        if (positionChanged) {
            if (auto mouse = ptr.get<t_fake_canvas_mouse>()) {
                if (!cnv || (mouse->x_enable_edit_mode || getValue<bool>(cnv->locked))) {
                    outlet_float(mouse->x_outlet_y, static_cast<float>(pos.y));
                    outlet_float(mouse->x_outlet_x, static_cast<float>(pos.x));
                }
            }
        }
    }

    void mouseDrag(MouseEvent const& e) override
    {
        mouseMove(e);
    }

    void receiveMessage(t_symbol* symbol, SmallArray<pd::Atom> const& atoms) override
    {
        if (!cnv || pd->isPerformingGlobalSync)
            return;

        if (hash(symbol->s_name) == hash("zero")) {
            zero = true;
        }
    }
};

class CanvasVisibleObject final : public ImplementationBase
    , public ComponentListener
    , public Timer {

    std::optional<bool> lastShown;
    uint32 hiddenSince = 0;
    Component::SafePointer<Canvas> cnv;

    static inline SpinLock shownLock;
    static inline UnorderedSet<void const*> shownObjects;

    // Replaces ELSE's bang, which outputs glist_isvisible(). In plugdata that's true for every loaded
    // patch, even in a plugin instance whose editor was never opened
    static void bang(t_object* x)
    {
        bool shown;
        {
            SpinLock::ScopedLockType lock(shownLock);
            shown = shownObjects.contains(x);
        }
        outlet_float(x->ob_outlet, shown);
    }

    void setShown(bool const shown) const
    {
        SpinLock::ScopedLockType lock(shownLock);
        if (shown)
            shownObjects.insert(ptr.getRawUnchecked<void>());
        else
            shownObjects.erase(ptr.getRawUnchecked<void>());
    }

public:
    CanvasVisibleObject(t_gobj* obj, t_canvas const* parent, PluginProcessor* pd)
        : ImplementationBase(obj, parent, pd)
    {
        static bool bangReplaced = false;
        if (!bangReplaced) {
            pd->lockAudioThread();
            class_addbang(pd_class(&obj->g_pd), bang);
            pd->unlockAudioThread();
            bangReplaced = true;
        }
    }

    ~CanvasVisibleObject() override
    {
        setShown(false);

        if (!cnv)
            return;

        cnv->removeComponentListener(this);
    }

    void update() override
    {
        if (auto canvas_vis = ptr.get<t_fake_canvas_vis>()) {
            cnv = getMainCanvas(canvas_vis->x_canvas);
        }

        if (cnv)
            cnv->addComponentListener(this);

        startTimer(100);

        // Report the first state even when it's 0: a bang during loadbang may have run ELSE's version
        updateVisibility();
    }

    void updateVisibility()
    {
        if (pd->isPerformingGlobalSync)
            return;

        bool const showing = cnv != nullptr && cnv->isShowing();
        if (lastShown == showing)
            return;

        // The canvas usually appears just after loading, so hold back an initial 0 to avoid a 0 -> 1 blip
        if (!lastShown && !showing) {
            auto const now = Time::getMillisecondCounter();
            if (!hiddenSince)
                hiddenSince = now;
            if (now - hiddenSince < 300)
                return;
        }

        lastShown = showing;
        setShown(showing);
        if (auto vis = ptr.get<t_fake_canvas_vis>()) {
            outlet_float(vis->x_obj.ob_outlet, showing);
        }
    }

    void componentBroughtToFront(Component& component) override
    {
        updateVisibility();
    }

    void componentVisibilityChanged(Component& component) override
    {
        updateVisibility();
    }

    void timerCallback() override
    {
        updateVisibility();
    }
};

class CanvasEditObject final : public ImplementationBase
    , public Value::Listener {

    bool wasLocked;
    Value isLocked = SynchronousValue();

    Component::SafePointer<Canvas> cnv;

public:
    using ImplementationBase::ImplementationBase;

    void update() override
    {
        if (pd->isPerformingGlobalSync)
            return;

        if (cnv) {
            cnv->locked.removeListener(this);
        }

        if (auto canvasEdit = ptr.get<t_fake_edit>()) {
            cnv = getMainCanvas(canvasEdit->x_canvas);
        }

        if (!cnv)
            return;

        isLocked.referTo(cnv->locked);
        isLocked.addListener(this);
        wasLocked = getValue<float>(isLocked);
    }

    void valueChanged(Value&) override
    {
        if (pd->isPerformingGlobalSync)
            return;

        auto const locked = getValue<float>(isLocked);
        if (wasLocked != locked) {
            if (auto edit = ptr.get<t_fake_edit>()) {
                outlet_float(edit->x_obj.ob_outlet, !locked);
            }
            wasLocked = locked;
        }
    }
};

class CanvasSelectedObject final : public ImplementationBase
    , public ChangeListener {

    t_gobj const* subpatch = nullptr;
    Component::SafePointer<Canvas> parentCanvas;

    static inline SpinLock selectedLock;
    static inline UnorderedSet<void const*> selectedObjects;

    // Replaces ELSE's bang, which reads Pd's selection. plugdata keeps the selection in the parent Canvas instead
    static void bang(t_object* x)
    {
        bool selected;
        {
            SpinLock::ScopedLockType lock(selectedLock);
            selected = selectedObjects.contains(x);
        }
        outlet_float(x->ob_outlet, selected);
    }

    void setSelected(bool const selected) const
    {
        SpinLock::ScopedLockType lock(selectedLock);
        if (selected)
            selectedObjects.insert(ptr.getRawUnchecked<void>());
        else
            selectedObjects.erase(ptr.getRawUnchecked<void>());
    }

public:
    CanvasSelectedObject(t_gobj* obj, t_canvas const* parent, PluginProcessor* pd)
        : ImplementationBase(obj, parent, pd)
    {
        static bool bangReplaced = false;
        if (!bangReplaced) {
            pd->lockAudioThread();
            class_addbang(pd_class(&obj->g_pd), bang);
            pd->unlockAudioThread();
            bangReplaced = true;
        }
    }

    ~CanvasSelectedObject() override
    {
        setSelected(false);
        if (parentCanvas)
            parentCanvas->selectedComponents.removeChangeListener(this);
    }

    void update() override
    {
        if (parentCanvas)
            parentCanvas->selectedComponents.removeChangeListener(this);

        t_canvas const* owner = nullptr;
        if (auto selected = ptr.get<t_fake_canvas_selected>(); selected && selected->x_canvas) {
            subpatch = &selected->x_canvas->gl_gobj;
            owner = selected->x_canvas->gl_owner;
        }

        parentCanvas = owner ? getMainCanvas(owner) : nullptr;
        if (parentCanvas)
            parentCanvas->selectedComponents.addChangeListener(this);

        changeListenerCallback(nullptr);
    }

    void changeListenerCallback(ChangeBroadcaster*) override
    {
        bool selected = false;
        if (parentCanvas) {
            for (auto const* object : parentCanvas->getSelectionOfType<Object>())
                selected |= object->getPointer() == subpatch;
        }
        setSelected(selected);
    }
};

// Else "mouse" component
class MouseObject final : public ImplementationBase
    , public Timer {

public:
    MouseObject(t_gobj* ptr, t_canvas const* parent, PluginProcessor* pd)
        : ImplementationBase(ptr, parent, pd)
        , mouseSource(Desktop::getInstance().getMainMouseSource())
    {
        lastPosition = mouseSource.getScreenPosition();
        lastMouseDownTime = mouseSource.getLastMouseDownTime();
        startTimer(timerInterval);

        globalMouseListener.globalMouseWheel = [this](MouseEvent const& e, MouseWheelDetails const& details) {
            if (auto obj = this->ptr.get<void>()) {
                if (details.deltaY != 0.0f)
                    this->pd->sendDirectMessage(obj.get(), "_wheel", { details.deltaY * 50.f, 0.f });
                if (details.deltaX != 0.0f)
                    this->pd->sendDirectMessage(obj.get(), "_wheel", { details.deltaX * 50.f, 1.f });
            }
        };
    }

    void timerCallback() override
    {
        if (pd->isPerformingGlobalSync)
            return;

        if (lastPosition != mouseSource.getScreenPosition()) {

            auto pos = mouseSource.getScreenPosition();
            if (auto obj = ptr.get<void>()) {
                pd->sendDirectMessage(obj.get(), "_getscreen", { pos.x, pos.y });
            }

            lastPosition = pos;
        }
        if (mouseSource.isDragging()) {
            if (!isDown) {
                if (auto obj = ptr.get<void>()) {
                    pd->sendDirectMessage(obj.get(), "_up", { 0.0f });
                }
            }
            isDown = true;
            lastMouseDownTime = mouseSource.getLastMouseDownTime();
        } else if (mouseSource.getLastMouseDownTime() > lastMouseDownTime) {
            if (!isDown) {
                if (auto obj = ptr.get<void>()) {
                    pd->sendDirectMessage(obj.get(), "_up", { 0.0f });
                }
            }
            isDown = true;
            lastMouseDownTime = mouseSource.getLastMouseDownTime();
        } else if (isDown) {
            if (auto obj = ptr.get<void>()) {
                pd->sendDirectMessage(obj.get(), "_up", { 1.0f });
            }
            isDown = false;
        }
    }

    MouseInputSource mouseSource;
    GlobalMouseListener globalMouseListener;

    Time lastMouseDownTime;
    Point<float> lastPosition;
    bool isDown = false;
    int const timerInterval = 30;
};

class MouseStateObject final : public ImplementationBase
    , public pd::MessageListener
    , public MouseListener
    , public Timer {

    Point<int> lastPosition;
    Point<int> currentPosition;

    GlobalMouseListener mouseListener;

public:
    MouseStateObject(t_gobj* object, t_canvas const* parent, PluginProcessor* pd)
        : ImplementationBase(object, parent, pd)
    {
        pd->registerMessageListener(ptr.getRawUnchecked<void>(), this);

        mouseListener.globalMouseDown = [this](MouseEvent const&) {
            if (auto obj = this->ptr.get<t_object>()) {
                outlet_float(obj->ob_outlet, 1.0f);
            }
        };
        mouseListener.globalMouseUp = [this](MouseEvent const&) {
            if (auto obj = this->ptr.get<t_object>()) {
                outlet_float(obj->ob_outlet, 0.0f);
            }
        };
    }

    ~MouseStateObject() override
    {
        pd->unregisterMessageListener(this);
    }

    void receiveMessage(t_symbol* symbol, SmallArray<pd::Atom> const& atoms) override
    {
        if (pd->isPerformingGlobalSync)
            return;

        switch (hash(symbol->s_name)) {
        case hash("poll"):
            startTimer(50);
            sendPosition();
            break;
        case hash("nopoll"):
            stopTimer();
            break;
        case hash("bang"):
        case hash("zero"):
        case hash("reset"):
            sendPosition();
            break;
        default:
            break;
        }
    }

    void timerCallback() override
    {
        sendPosition(true);
    }

    // The object applies its own mode, zero point and deltas
    void sendPosition(bool const onlyIfMoved = false)
    {
        auto const position = Desktop::getMousePosition();
        if (onlyIfMoved && position == lastPosition)
            return;

        lastPosition = position;
        auto const mouse = position.toFloat();
        auto const* window = TopLevelWindow::getActiveTopLevelWindow();
        auto const origin = window ? window->getScreenPosition().toFloat() : Point<float>();

        if (auto obj = ptr.get<void>())
            pd->sendDirectMessage(obj.get(), "_getscreenfocused", { mouse.x, mouse.y, origin.x, origin.y });
    }
};

class KeycodeObject final : public ImplementationBase
    , public ModifierKeyListener {

public:
    std::unique_ptr<Keyboard> keyboard;
    Component::SafePointer<PluginEditor> attachedEditor = nullptr;

    KeycodeObject(t_gobj* ptr, t_canvas const* parent, PluginProcessor* pd)
        : ImplementationBase(ptr, parent, pd)
    {
    }

    ~KeycodeObject() override
    {
        if (attachedEditor) {
            attachedEditor->removeModifierKeyListener(this);
            // attachedEditor->removeKeyListener(this);
        }
    }
#if !JUCE_IOS
    void update() override
    {
        auto const* canvas = getMainCanvas(cnv, true);
        if (!canvas)
            return;

        auto* editor = canvas->editor;
        if (keyboard && attachedEditor == editor && (!keyboard->peer || keyboard->peer == editor->getPeer()))
            return;

        if (attachedEditor)
            attachedEditor->removeModifierKeyListener(this);
        attachedEditor = editor;
        attachedEditor->addModifierKeyListener(this);
        // attachedEditor->addKeyListener(this);
        keyboard.reset(nullptr);
        keyboard = std::unique_ptr<Keyboard>(KeyboardFactory::instance(attachedEditor));

        keyboard->onKeyDownFn = [this](int const keynum) {
            sendKey(keynum, true);
        };
        keyboard->onKeyUpFn = [this](int const keynum) {
            sendKey(keynum, false);
        };
    }

    // On Linux the keyboard calls this from its input thread, so enqueue an async function
    void sendKey(int const keynum, bool const isDown)
    {
        auto const hid = OSUtils::keycodeToHID(keynum);
        pd->enqueueFunctionAsync<t_fake_keycode>(ptr, [hid, isDown](t_fake_keycode* obj) {
            outlet_float(obj->x_outlet2, hid);
            outlet_float(obj->x_outlet1, isDown ? 1.0f : 0.0f);
        });
    }
#endif
};

class MouseFilterObject final : public ImplementationBase
    , public GlobalMouseListener {

    class MouseFilterProxy {
    public:
        MouseFilterProxy()
            : pd(nullptr)
        {
        }

        explicit MouseFilterProxy(pd::Instance* instance)
            : pd(instance)
        {
        }

        void setState(bool const newState)
        {
            if (newState != state) {
                state = newState;
                pd->setThis();
                pd->lockAudioThread();
                pd->sendMessage("#hammergui", "_up", { pd::Atom(!state) });
                pd->unlockAudioThread();
            }
        }

    private:
        pd::Instance* pd;
        bool state = false;
    };

    static inline UnorderedMap<pd::Instance*, MouseFilterProxy> proxy;

public:
    MouseFilterObject(t_gobj* object, t_canvas const* parent, PluginProcessor* pd)
        : ImplementationBase(object, parent, pd)
    {
        if (!proxy.count(pd)) {
            proxy[pd] = MouseFilterProxy(pd);

            globalMouseDown = [pd](MouseEvent const&) {
                proxy[pd].setState(true);
            };

            globalMouseUp = [pd](MouseEvent const&) {
                proxy[pd].setState(false);
            };
        }
    }
};
