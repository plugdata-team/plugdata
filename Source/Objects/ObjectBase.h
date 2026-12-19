/*
 // Copyright (c) 2021-2025 Timothy Schoen and Pierre Guillot
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#pragma once

#include "Pd/Instance.h"
#include "Pd/MessageListener.h"
#include "Constants.h"
#include "ObjectParameters.h"
#include "LookAndFeel.h"
#include "Utility/SynchronousValue.h"
#include "NVGSurface.h"
#include "Utility/NVGUtils.h"
#include "Utility/NVGGraphicsContext.h"
#include "Object.h"
#include "Canvas.h"

class PluginProcessor;
class Canvas;

namespace pd {
class Patch;
}

class Object;

class ObjectLabel : public Label
    , public NVGComponent {

public:
    explicit ObjectLabel()
        : NVGComponent(this)
    {
        setJustificationType(Justification::centredLeft);
        setBorderSize(BorderSize<int>(0, 0, 0, 0));
        setMinimumHorizontalScale(0.2f);
        setEditable(false, false);
        setInterceptsMouseClicks(false, false);
        setColour(Label::textColourId, Colours::white);

        setCachedComponentImage(new NVGSurface::InvalidationChecker([this](){
            commandBufferDirty = true;
        }));
    }

    void setLabelColour(Colour c)
    {
        setColour(Label::textColourId, c);
        repaint();
    }

    void render(NVGGraphicsContext& llgc)
    {
        auto* nvg = llgc.getContext();

        if(commandBufferDirty) {
            commandBuffer.clear();
            nanovg::ScopedCommandRecorder recorder(nvg, commandBuffer);
            renderLabel(llgc);
            commandBufferDirty = false;
        }

        nanovg::replay(nvg, commandBuffer);
    }

    virtual void renderLabel(NVGGraphicsContext& llgc)
    {
        llgc.renderComponent(*this);
    }

    bool commandBufferDirty : 1 = true;
    nanovg::CommandBuffer commandBuffer;
};

class ObjectBase : public Component
    , public pd::MessageListener
    , public SettableTooltipClient
    , public NVGComponent {

    struct ObjectSizeListener final : public ComponentListener
        , public Value::Listener {

        explicit ObjectSizeListener(Object* obj);

        void componentMovedOrResized(Component& component, bool moved, bool resized) override;

        void valueChanged(Value& v) override;

        Object* object;
        uint32 lastChange;
    };

    struct PropertyListener final : public Value::Listener {
        explicit PropertyListener(ObjectBase* parent);

        void valueChanged(Value& v) override;

        Value lastValue;
        uint32 lastChange;
        ObjectBase* parent;
        bool noCallback;
        std::function<void()> onChange = [] { };
    };

public:
    ObjectBase(pd::WeakReference const& obj, Object* parent);

    ~ObjectBase() override;

    void initialise();

    // Functions to show and hide a text editor
    // Used internally, or to trigger a text editor when creating a new object (comment, message, new text object etc.)
    virtual bool isEditorShown() { return false; }
    virtual void showEditor() { }
    virtual void hideEditor() { }

    virtual bool isTransparent() { return false; }

    // Some objects need to show/hide iolets when send/receive symbols are set
    virtual bool hideInlet() { return false; }
    virtual bool hideOutlet() { return false; }

    // Gets position from pd and applies it to Object
    virtual Rectangle<int> getPdBounds() = 0;

    // Gets position from pd and applies it to Object
    virtual Rectangle<int> getSelectableBounds();

    // Push current object bounds into pd
    virtual void setPdBounds(Rectangle<int> newBounds) = 0;

    // Called whenever a drawable changes
    virtual void updateDrawables() { }

    virtual void tabChanged() { }

    virtual void selectionChanged(bool selected) { }

    virtual void getMenuOptions(PopupMenu& menu);

    // Flag to make object visible or hidden inside a GraphOnParent
    virtual bool hideInGraph();

    // Most objects ignore mouseclicks when locked
    // Objects can override this to do custom locking behaviour
    virtual void lock(bool isLocked);

    // Returns the Pd class name of the object
    SmallString getType() const;

    // Returns the Pd class name of the object with the library prefix in front of it, eg "else"
    SmallString getTypeWithOriginPrefix() const;

    enum MessageCallbackType {
        Sync,
        Async
    };

    void sendMessage(SmallString const& message, SmallArray<pd::Atom> const& args = { }, MessageCallbackType callbackType = MessageCallbackType::Sync);

    void moveToFront();
    void moveForward();
    void moveBackward();
    void moveToBack();

    virtual pd::Patch::Ptr getPatch();

    // Override if you want a part of your object to ignore mouse clicks
    virtual bool canReceiveMouseEvent(int x, int y);

    // Wheel and pinch events of children also arrive as mouse listener, only the ones for the object itself are passed on
    void mouseWheelMove(MouseEvent const& e, MouseWheelDetails const& wheel) override;
    void mouseMagnify(MouseEvent const& e, float scaleFactor) override;

    virtual void onConstrainerCreate() { }

    // Called whenever the object receives a pd message
    virtual void receiveObjectMessage(hash32 symbol, SmallArray<pd::Atom> const& atoms) { }

    // Close any tabs with opened subpatchers
    void closeOpenedSubpatchers();
    void openSubpatch();

    // Attempt to send "click" message to object. Returns false if the object has no such method
    bool click(Point<int> position, bool shift, bool alt);

    void receiveMessage(t_symbol* symbol, SmallArray<pd::Atom> const& atoms) override;

    static ObjectBase* createGui(pd::WeakReference const& ptr, Object* parent);

    void updateProperties();

    // Override this to return parameters that will be shown in the inspector
    virtual ObjectParameters getParameters();
    virtual bool showParametersWhenSelected();

    virtual void objectMovedOrResized(bool resized);
    virtual void updateSizeProperty() { }

    virtual void updateLabel() { }

    // Implement this if you want to allow toggling an object by dragging over it in run mode
    virtual void toggleObject(Point<int> position) { }
    virtual void untoggleObject() { }

    virtual ObjectLabel* getLabel(int idx = 0);

    virtual SmallString getText();

    virtual bool checkHvccCompatibility();

    virtual bool canEdgeOverrideAspectRatio() { return false; }

    // Global flag to find out if any GUI object is currently being interacted with
    static bool isBeingEdited();

    PlugDataColours const& getThemeColours() const;

    ComponentBoundsConstrainer* getConstrainer() const;

    enum ResizeDirection {
        None,
        HorizontalOnly,
        VerticalOnly,
        DiagonalOnly,
        Any
    };

    virtual ResizeDirection getAllowedResizeDirections() const;

protected:
    // Set parameter without triggering valueChanged
    void setParameterExcludingListener(Value& parameter, var const& value);
    void setParameterExcludingListener(Value& parameter, var const& value, Value::Listener* otherListener);

    // Call when you start/stop editing a gui object
    void startEdition();
    void stopEdition();

    // Returns pair of {name, isSubpatchOrAbstraction}
    static std::pair<SmallString, bool> getTypeFromClass(pd::WeakReference const& classPtr);

    void setType();

    String getBinbufSymbol(int argIndex) const;

    virtual void propertyChanged(Value& v) { }

    virtual void update() { }

    // Send a float value to Pd
    void sendFloatValue(float value);

    static bool recurseHvccCompatibility(SmallString const& objectText, pd::Patch::Ptr patch, String const& prefix = "");

    // Used by various ELSE objects, though sometimes with char*, sometimes with unsigned char*
    template<typename T>
    static void colourToHexArray(Colour const colour, T* hex)
    {
        hex[0] = colour.getRed();
        hex[1] = colour.getGreen();
        hex[2] = colour.getBlue();
    }

public:
    pd::WeakReference ptr;
    Object* object;
    Canvas* cnv;
    PluginProcessor* pd;

    OwnedArray<ObjectLabel> labels;
    ObjectParameters objectParameters;

protected:
    SmallString type;
    PropertyListener propertyListener;

    virtual std::unique_ptr<ComponentBoundsConstrainer> createConstrainer();

    static constexpr int maxSize = 1000000;
    static inline AtomicValue<bool> edited = false;
    std::unique_ptr<ComponentBoundsConstrainer> constrainer;

    ObjectSizeListener objectSizeListener;
    Value positionParameter = SynchronousValue();

    friend class IEMHelper;
    friend class AtomHelper;
};
