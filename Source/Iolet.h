// Copyright (c) 2021-2025 Timothy Schoen
// For information on usage and redistribution, and for a DISCLAIMER OF ALL
// WARRANTIES, see the file, "LICENSE.txt," in this distribution.

#pragma once

class VZGraphics;
class Connection;
class Object;
class Canvas;

class Iolet final : public Component
    , public SettableTooltipClient
    , public Value::Listener
    , public SettingsFileListener {
public:
    enum IoletType {
        Data,
        Signal,
        GemState
    };

    Iolet(Object* parent, bool isInlet, uint16 index);
    ~Iolet() override;

    void mouseDown(MouseEvent const& e) override;
    void mouseDrag(MouseEvent const& e) override;
    void mouseUp(MouseEvent const& e) override;

    void mouseEnter(MouseEvent const& e) override;
    void mouseExit(MouseEvent const& e) override;

    Iolet* getNextIolet();

    bool hitTest(int x, int y) override;

    // Draws it in the coordinates of the object
    void render(VZGraphics& g);

    void valueChanged(Value& v) override;
    void settingsChanged(String const& name, var const& value) override;

    static void targetNearestIolet(Canvas* cnv, Point<int> position);
    static Iolet* findNearestIolet(Canvas* cnv, Point<int> position, bool inlet, Object const* boxToExclude = nullptr);

    void createConnection();

    void setHidden(bool hidden);

    SmallArray<Connection*> getConnections() const;

    Rectangle<int> getCanvasBounds() const;

    void setType(IoletType type);

    uint16 getIndex() const;
    bool isInlet() const;
    bool isSignal() const;
    bool isGemState() const;

    void setTargeted(bool targeted);
    bool isTargeted() const;
    bool isHovered() const { return hovered && !locked && !commandLocked; }

    Object* getObject() const;

private:
    void setHovered(bool shouldBeHovered);

    Object* object;

    uint16 ioletIdx;
    bool inlet : 1;
    IoletType type : 2;
    bool targeted : 1 = false;
    bool hovered : 1 = false;
    bool const insideGraph : 1;
    bool isSymbolIolet : 1 = false;
    bool locked : 1 = false;
    bool commandLocked : 1 = false;
    bool presentationMode : 1 = false;
    bool patchDownwardsOnly : 1 = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Iolet)
    JUCE_DECLARE_WEAK_REFERENCEABLE(Iolet)
};
