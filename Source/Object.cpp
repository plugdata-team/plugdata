/*
 // Copyright (c) 2021-2025 Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#include <juce_gui_basics/juce_gui_basics.h>

#include "Utility/Config.h"
#include "Utility/Fonts.h"
#include "Utility/CachedStringWidth.h"

#include "Object.h"

#include "Canvas.h"
#include "Components/SuggestionComponent.h"
#include "Connection.h"
#include "Iolet.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "ObjectGrid.h"
#include "Objects/ObjectBase.h"
#include "Objects/TextObject.h"

#include "Dialogs/Dialogs.h"

#include "Pd/Patch.h"

extern "C" {
#include <m_pd.h>
}

Object::Object(Canvas* parent, String const& name, Point<int> const position)
    : NVGComponent(this)
    , cnv(parent)
    , editor(parent->editor)
    , ds(parent->dragState)
{
    setTopLeftPosition(position - Point<int>(margin, margin));

    initialise();

    // Open editor for undefined objects
    // Delay the setting of the type to prevent creating an invalid object first
    if (name.isEmpty()) {
        setSize(58, static_cast<int>(15 * cnv->getPatchFontScale()) + 5 + doubleMargin);
    } else {
        setType(name);
    }

    if (!getValue<bool>(locked)) {
        showEditor();
    }
}

Object::Object(pd::WeakReference const& object, Canvas* parent)
    : NVGComponent(this)
    , cnv(parent)
    , editor(parent->editor)
    , ds(parent->dragState)
{
    initialise();

    setType("", object);
}

Object::~Object()
{
    hideEditor(); // Make sure the editor is not still open, that could lead to issues with listeners attached to the editor (i.e. suggestioncomponent)
    cnv->objectLayer.setSelected(this, false);
}

Rectangle<int> Object::getObjectBounds() const
{
    return getBounds().reduced(margin) - cnv->canvasOrigin;
}

Rectangle<int> Object::getSelectableBounds() const
{
    if (gui) {
        return gui->getSelectableBounds() + cnv->canvasOrigin;
    }

    return getBounds().reduced(margin);
}

Rectangle<int> Object::getRenderBounds() const
{
    auto bounds = getBounds();
    if (gui) {
        for (auto const* label : gui->labels)
            bounds = bounds.getUnion(label->getBounds());
    }
    return bounds;
}

void Object::setObjectBounds(Rectangle<int> const bounds)
{
    setBounds(bounds.expanded(margin) + cnv->canvasOrigin);
}

void Object::initialise()
{
    setCachedComponentImage(new NVGSurface::InvalidationChecker([this](){
        commandBufferDirty = true;
    }));

    cnv->objectLayer.addAndMakeVisible(this);

    // Updates lock/unlock mode
    locked.referTo(cnv->locked);
    commandLocked.referTo(cnv->pd->commandLocked);
    presentationMode.referTo(cnv->presentationMode);

    hvccMode.referTo(SettingsFile::getInstance()->getPropertyAsValue("hvcc_mode"));
    patchDownwardsOnly.referTo(SettingsFile::getInstance()->getPropertyAsValue("patch_downwards_only"));

    presentationMode.addListener(this);
    locked.addListener(this);
    commandLocked.addListener(this);

    originalBounds.setBounds(0, 0, 0, 0);

    setAccessible(false);
}

void Object::setSelected(bool const shouldBeSelected)
{
    if (selectedFlag != shouldBeSelected) {
        selectedFlag = shouldBeSelected;
        if (gui)
            gui->selectionChanged(shouldBeSelected);
        repaint();
    }
}

bool Object::isSelected() const
{
    return selectedFlag;
}

void Object::settingsChanged(String const& name, var const& value)
{
    if (name == "hvcc_mode") {
        if (gui) {
            if (value)
                isHvccCompatible = gui->checkHvccCompatibility();
            else
                isHvccCompatible = true;
        }
        repaint();
    }
    if (name == "touch_mode") {
        updateIoletGeometry();
        repaint();
    }
    if (name == "debug_enabled" || name == "object_activity") {
        if (!cnv->shouldShowObjectActivity()) {
            updater.reset();
            activityStateFade.reset();
            activeStateAlpha = 0.0f;
        }
        repaint();
    }
}

void Object::valueChanged(Value& v)
{
    if (v.refersToSameSourceAs(cnv->presentationMode)) {
        // else it was a lock/unlock/presentation mode action
        // Hide certain objects in GOP
        setVisible(!((cnv->isGraph || cnv->presentationMode == var(true)) && gui && gui->hideInGraph()));
    } else if (v.refersToSameSourceAs(cnv->locked) || v.refersToSameSourceAs(cnv->commandLocked)) {
        if (gui) {
            gui->lock(cnv->isGraph || locked == var(true) || commandLocked == var(true));
        }
    }
}

bool Object::hitTest(int const x, int const y)
{
    if (::getValue<bool>(presentationMode)) {
        if (cnv->isPointOutsidePluginArea(cnv->getLocalPoint(this, Point<int>(x, y))))
            return false;
    }

    if (cnv->panningModifierDown())
        return false;

    // If the hit-test get's to here, and any of these are still true
    // return! Otherwise it will test non-existent iolets and return true!
    bool const blockIolets = presentationMode.getValue() || locked.getValue() || commandLocked.getValue();
    // Mouse over iolets
    for (auto const* iolet : iolets) {
        if (!blockIolets && iolet->getBounds().contains(x, y))
            return true;
    }

    if (selectedFlag) {
        for (auto& corner : getCorners()) {
            if (corner.contains(x, y))
                return true;
        }
        return getLocalBounds().reduced(margin).contains(x, y);
    }

    if (gui && !gui->canReceiveMouseEvent(x, y)) {
        return false;
    }

    // Mouse over object
    if (getLocalBounds().reduced(margin).contains(x, y)) {
        return true;
    }

    return false;
}

// To make iolets show/hide
void Object::mouseEnter(MouseEvent const& e)
{
    drawIoletExpanded = true;
    if (!getValue<bool>(locked)) {
        repaint();
    }
}

void Object::mouseExit(MouseEvent const& e)
{
    // we need to reset the resizeZone & validResizeZone,
    // otherwise it can have an old zone already selected on re-entry
    resizeZone = ResizableBorderComponent::Zone(ResizableBorderComponent::Zone::centre);
    validResizeZone = false;
    drawIoletExpanded = false;
    if (!getValue<bool>(locked)) {
        repaint();
    }
}

// The GUI's wheel and pinch events also arrive here as mouse listener, it passes them on itself when it doesn't use them
void Object::mouseWheelMove(MouseEvent const& e, MouseWheelDetails const& wheel)
{
    if (e.eventComponent == this)
        Component::mouseWheelMove(e, wheel);
}

void Object::mouseMagnify(MouseEvent const& e, float const scaleFactor)
{
    if (e.eventComponent == this)
        Component::mouseMagnify(e, scaleFactor);
}

void Object::mouseMove(MouseEvent const& e)
{
    using Zone = ResizableBorderComponent::Zone;
    using Direction = ObjectBase::ResizeDirection;

    if (!selectedFlag || locked == var(true) || commandLocked == var(true)) {
        setMouseCursor(MouseCursor::NormalCursor);
        updateMouseCursor();
        return;
    }

    int zone = 0;
    auto const b = getLocalBounds().toFloat().reduced(margin - 2);
    if (b.contains(e.position)
        && !b.reduced(7).contains(e.position)) {
        auto corners = getCorners();
        auto const minW = jmax(b.getWidth() / 10.0f, jmin(10.0f, b.getWidth() / 3.0f));
        auto const minH = jmax(b.getHeight() / 10.0f, jmin(10.0f, b.getHeight() / 3.0f));

        if (corners[0].contains(e.position) || corners[1].contains(e.position) || (e.position.x < jmax(7.0f, minW) && b.getX() > 0.0f))
            zone |= Zone::left;
        else if (corners[2].contains(e.position) || corners[3].contains(e.position) || e.position.x >= b.getWidth() - jmax(7.0f, minW))
            zone |= Zone::right;

        if (corners[0].contains(e.position) || corners[3].contains(e.position) || e.position.y < jmax(7.0f, minH))
            zone |= Zone::top;
        else if (corners[1].contains(e.position) || corners[2].contains(e.position) || e.position.y >= b.getHeight() - jmax(7.0f, minH))
            zone |= Zone::bottom;
    }

    auto allowedDirection = gui ? gui->getAllowedResizeDirections() : Direction::None;
    switch (allowedDirection) {
    case Direction::None: {
        zone = 0;
        break;
    }
    case Direction::HorizontalOnly: {
        zone &= (Zone::left | Zone::right);
        break;
    }
    case Direction::VerticalOnly: {
        zone &= (Zone::top | Zone::bottom);
        break;
    }
    case Direction::DiagonalOnly: {
        bool const hasHorizontal = zone & (Zone::left | Zone::right);
        bool const hasVertical = zone & (Zone::top | Zone::bottom);
        if (!(hasHorizontal && hasVertical))
            zone = 0;
        break;
    }
    default:
        break; // Allow any direction
    }

    resizeZone = static_cast<Zone>(zone);
    validResizeZone = resizeZone.getZoneFlags() != ResizableBorderComponent::Zone::centre && e.originalComponent == this && !(gui && gui->isEditorShown()) && !newObjectEditor;

    setMouseCursor(validResizeZone ? resizeZone.getMouseCursor() : MouseCursor::NormalCursor);
    updateMouseCursor();
}

void Object::applyBounds()
{
    UnorderedMap<Object*, Rectangle<int>> newObjectSizes;
    for (auto* obj : cnv->getSelectionOfType<Object>())
        newObjectSizes[obj] = obj->getObjectBounds();

    auto const positionOffset = gui ? getBounds().reduced(margin).getPosition() - cnv->canvasOrigin - gui->getPdBounds().getPosition() : Point<int>(0, 0);
    auto* patch = &cnv->patch;

    cnv->pd->lockAudioThread();

    if (ds.wasResized || ds.wasDragDuplicated) {
        patch->startUndoSequence("Resize");

        for (auto& [object, bounds] : newObjectSizes) {
            if (object->gui)
                object->gui->setPdBounds(bounds);
        }

        if (auto* patch = cnv->patch.getRawPointer()) {
            canvas_dirty(patch, 1);
        }

        patch->endUndoSequence("Resize");
    } else if (ds.didStartDragging) {
        patch->startUndoSequence("Move");
        SmallArray<t_gobj*> objects;
        for (auto const* obj : cnv->getSelectionOfType<Object>()) {
            if (auto* ptr = obj->getPointer()) {
                objects.add(ptr);
            }
        }

        cnv->patch.moveObjects(objects, positionOffset.x, positionOffset.y);
        patch->endUndoSequence("Move");
    }
    cnv->pd->unlockAudioThread();

    MessageManager::callAsync([editor = SafePointer(this->editor)] {
        if (editor)
            editor->updateCommandStatus();
    });
}
void Object::updateBounds()
{
    if (cnv->isGraph && gui && gui->hideInGraph())
        return;

    // only update if we have a gui and the object isn't been moved by the user
    // otherwise PD hasn't been informed of the new position 'while' we are dragging
    // so we don't need to update the bounds when an object is being interacted with
    if (gui && !isObjectMouseActive) {
        // Get the bounds of the object in Pd
        auto const newBounds = gui->getPdBounds();

        // Objects may return empty bounds if they are not a real object (like scalars)
        if (!newBounds.isEmpty())
            setObjectBounds(newBounds);
        else
            setTopLeftPosition(newBounds.getX() + margin + cnv->canvasOrigin.x, newBounds.getY() + margin + cnv->canvasOrigin.y);
    }

    if (newObjectEditor) {
        textEditorTextChanged(*newObjectEditor);
    }
}

void Object::setType(String const& newType, pd::WeakReference objectPtr)
{
    // Change object type
    String type = newType.upToFirstOccurrenceOf(" ", false, false);

    // use getRawUnchecked instead of isValid because we care about the callers intent: does it want to set from name or from pointer?
    bool const hasExistingObject = objectPtr.getRawUnchecked<void>() != nullptr;
    if (!hasExistingObject) {
        auto* patch = &cnv->patch;
        if (gui) {
            // Clear connections to this object
            // They will be remade by the synchronise call later
            for (auto const* connection : getConnections())
                cnv->connections.remove_one(connection);

            if (auto* checkedObject = pd::Interface::checkObject(getPointer())) {
                auto const renamedObject = patch->renameObject(checkedObject, newType);
                objectPtr = pd::WeakReference(renamedObject, cnv->pd);
            }

            // Synchronise to make sure connections are preserved correctly
            cnv->synchronise();
        } else {
            auto const rect = getObjectBounds();
            auto* newObject = patch->createObject(rect.getX(), rect.getY(), newType);
            objectPtr = pd::WeakReference(newObject, cnv->pd);
        }
    }
    if (!objectPtr.getRaw<t_gobj>()) {
        jassert(hasExistingObject);
        return;
    }

    gui.reset(ObjectBase::createGui(objectPtr, this));
    if (!gui)
        return;

    isGemObject = is_gem_object(gui->getText().toString().toRawUTF8());

    gui->initialise();
    gui->lock(cnv->isGraph || locked == var(true) || commandLocked == var(true));
    gui->addMouseListener(this, true);
    addAndMakeVisible(gui.get());
    if (getValue<bool>(hvccMode))
        isHvccCompatible = gui->checkHvccCompatibility();
    else
        isHvccCompatible = true;

    // Update inlets/outlets
    updateIolets();
    updateBounds();
    resized(); // If bounds haven't changed, we'll still want to update gui and iolets bounds

    // Auto patching
    if (getValue<bool>(editor->autoconnect) && numInputs && cnv->lastSelectedObject && cnv->lastSelectedObject != this && cnv->lastSelectedObject->numOutputs) {
        auto* outlet = cnv->lastSelectedObject->iolets[cnv->lastSelectedObject->numInputs];
        auto* inlet = iolets[0];
        if (outlet->isSignal() == inlet->isSignal()) {
            // Call async to make sure the object is created before the connection
            MessageManager::callAsync([_this = SafePointer(this), outlet = SafePointer(outlet), inlet = SafePointer(inlet)] {
                if (!_this || !outlet || !inlet)
                    return;
                _this->cnv->connections.add(_this->cnv, outlet.getComponent(), inlet.getComponent(), nullptr);
            });
        }
    }

    if (cnv->lastSelectedConnection && numInputs && numOutputs) {
        // if 1 connection is selected, connect the new object in middle of connection
        auto const outobj = cnv->lastSelectedConnection->outobj;
        auto const inobj = cnv->lastSelectedConnection->inobj;
        auto* outlet = outobj->iolets[outobj->numInputs + cnv->lastSelectedConnection->outIdx];
        auto* inlet = inobj->iolets[cnv->lastSelectedConnection->inIdx];

        auto* checkedOut = pd::Interface::checkObject(outobj->getPointer());
        auto* checkedIn = pd::Interface::checkObject(inobj->getPointer());

        if (checkedOut && checkedIn && outlet->isSignal() == iolets[0]->isSignal() && inlet->isSignal() == iolets[this->numInputs]->isSignal()) {
            // Call async to make sure the object is created before the connection
            MessageManager::callAsync([_this = SafePointer(this), this, outlet = SafePointer(outlet), inlet = SafePointer(inlet)] {
                if (!_this || !outlet || !inlet || !numInputs || iolets.size() <= numInputs)
                    return;
                cnv->connections.add(cnv, outlet.getComponent(), iolets[0], nullptr);
                cnv->connections.add(cnv, iolets[this->numInputs], inlet.getComponent(), nullptr);
            });
            // remove the previous connection
            cnv->patch.removeConnection(checkedOut, cnv->lastSelectedConnection->outIdx, checkedIn, cnv->lastSelectedConnection->inIdx, cnv->lastSelectedConnection->getPathState());
            cnv->connections.remove_one(cnv->lastSelectedConnection);
        }
    }
    cnv->lastSelectedObject = nullptr;

    cnv->lastSelectedConnection = nullptr;

    editor->updateCommandStatus();

    if (!hasExistingObject)
        cnv->updateSidebarSelection();

    cnv->synchroniseSplitCanvas();
    cnv->pd->updateObjectImplementations();
}

StackArray<Rectangle<float>, 4> Object::getCorners() const
{
    auto const rect = getLocalBounds().reduced(margin);
    constexpr float offset = 2.0f;

    StackArray<Rectangle<float>, 4> corners = { Rectangle<float>(9.0f, 9.0f).withCentre(rect.getTopLeft().toFloat()).translated(offset, offset), Rectangle<float>(9.0f, 9.0f).withCentre(rect.getBottomLeft().toFloat()).translated(offset, -offset),
        Rectangle<float>(9.0f, 9.0f).withCentre(rect.getBottomRight().toFloat()).translated(-offset, -offset), Rectangle<float>(9.0f, 9.0f).withCentre(rect.getTopRight().toFloat()).translated(-offset, offset) };

    return corners;
}

SmallString Object::getType(bool const withOriginPrefix) const
{
    if (gui && withOriginPrefix)
        return gui->getTypeWithOriginPrefix();
    if (gui)
        return gui->getType();

    return SmallString();
}

void Object::triggerOverlayActiveState()
{
    if (!cnv->shouldShowObjectActivity() || rateReducer.tooFast())
        return;

    // Created on first use, most objects never show activity
    if (!activityStateFade) {
        activityStateFade = ValueAnimatorBuilder {}
                                .withDurationMs(450)
                                .withEasing(Easings::createEaseInOut())
                                .withValueChangedCallback([this](float v) {
                                    activeStateAlpha = 1.0f - v;
                                    repaint();
                                })
                                .build();
        updater = std::make_unique<VBlankAnimatorUpdater>(this);
        updater->addAnimator(*activityStateFade);
    }

    activeStateAlpha = 1.0f;
    activityStateFade->start();
}

void Object::lookAndFeelChanged()
{
    if (gui) {
        updateBounds(); // The font may have changed
        gui->updateLabel();
    }
}

void Object::moved()
{
    if (cnv->suggestor && cnv->suggestor->isVisible()) {
        cnv->suggestor->updateBounds();
    }
}

void Object::resized()
{
    setVisible(!((cnv->isGraph || cnv->presentationMode == var(true)) && gui && gui->hideInGraph()));

    if (gui) {
        gui->setBounds(getLocalBounds().reduced(margin));
    }

    if (newObjectEditor) {
        newObjectEditor->setBounds(getLocalBounds().reduced(margin));
    }

    updateIoletGeometry();
}

void Object::updateIoletGeometry()
{

    int maxIoletWidth = std::min((getWidth() - doubleMargin) / std::max<int>(numInputs, 1) - 4, (getWidth() - doubleMargin) / std::max<int>(numOutputs, 1) - 4);
    int maxIoletHeight = getHeight() / 2.0f - 2;

    int ioletSize = getPlugDataLook(*this).getIoletSize();

    ioletSize = std::max(std::min({ ioletSize, maxIoletWidth, maxIoletHeight }), 10);
    int const borderWidth = jmap<float>(ioletSize, 10, 13, 7, 12);

    // IOLET layout for vanilla style (iolets in corners of objects)
    if (getPlugDataLook(*this).getUseIoletSpacingEdge()) {
        auto vanillaIoletBounds = getLocalBounds();
        auto const marginOffset = (getPlugDataLook(*this).getObjectCornerRadius() == 0.0f) * 2;
        vanillaIoletBounds.removeFromLeft(margin - marginOffset);
        vanillaIoletBounds.removeFromRight(margin - marginOffset);
        auto objectWidth = vanillaIoletBounds.getWidth() + 0.5f; // FIXME: the right most iolet looks not right otherwise

        int inletIndex = 0;
        int outletIndex = 0;
        for (auto const& iolet : iolets) {
            bool const isInlet = iolet->isInlet();
            float const yPosition = (isInlet ? margin + 1 : getHeight() - margin) - ioletSize / 2.0f;

            auto distributeIolets = [ioletSize, objectWidth, vanillaIoletBounds, yPosition](Iolet* iolet, int const ioletIndex, int const totalIolets) {
                auto const allOutLetWidth = totalIolets * ioletSize;
                auto const spacing = ioletIndex != 0 ? (objectWidth - allOutLetWidth) / static_cast<float>(totalIolets - 1) : 0;
                auto const ioletOffset = ioletIndex != 0 ? ioletSize * ioletIndex : 0;
                iolet->setBounds(vanillaIoletBounds.getX() + spacing * ioletIndex + ioletOffset, yPosition, ioletSize, ioletSize);
            };

            if (isInlet) {
                distributeIolets(iolet, inletIndex, numInputs);
                inletIndex++;
            } else {
                distributeIolets(iolet, outletIndex, numOutputs);
                outletIndex++;
            }
        }
        // DEFAULT iolet position style
    } else {
        constexpr int ioletHitBox = 6;
        auto inletBounds = getLocalBounds();
        if (auto const spaceToRemove = jlimit<int>(0, borderWidth, inletBounds.getWidth() - ioletHitBox * numInputs - borderWidth)) {
            inletBounds.removeFromLeft(spaceToRemove);
            inletBounds.removeFromRight(spaceToRemove);
        }

        auto outletBounds = getLocalBounds();
        if (auto const spaceToRemove = jlimit<int>(0, borderWidth, outletBounds.getWidth() - ioletHitBox * numOutputs - borderWidth)) {
            outletBounds.removeFromLeft(spaceToRemove);
            outletBounds.removeFromRight(spaceToRemove);
        }

        int index = 0;
        for (auto const& iolet : iolets) {
            bool const isInlet = iolet->isInlet();
            int const position = index < numInputs ? index : index - numInputs;
            int const total = isInlet ? numInputs : numOutputs;
            float const yPosition = (isInlet ? margin + 1 : getHeight() - margin) - ioletSize / 2.0f;

            auto const bounds = isInlet ? inletBounds : outletBounds;

            if (total == 1 && position == 0) {
                iolet->setBounds(getWidth() < 25 + ioletSize ? getLocalBounds().getCentreX() - (ioletSize - 1) / 2.0f : bounds.getX(),
                    yPosition, ioletSize, ioletSize);
            } else if (total > 1) {
                float const ratio = (bounds.getWidth() - ioletSize) / static_cast<float>(total - 1);
                iolet->setBounds(bounds.getX() + ratio * position, yPosition, ioletSize, ioletSize);
            }

            index++;
        }
    }
}

void Object::updateTooltips()
{
    if (!gui || cnv->isGraph)
        return;

    auto const& objectInfo = cnv->pd->objectLibrary->getObjectInfo(gui->getTypeWithOriginPrefix());

    StackArray<StringArray, 2> ioletTooltips;

    gui->setTooltip(objectInfo.description);
    ioletTooltips = cnv->pd->objectLibrary->parseIoletTooltips(objectInfo.inlets, objectInfo.outlets, gui->getText(), numInputs, numOutputs);

    // First clear all tooltips, so we can see later if it has already been set or not
    for (auto const iolet : iolets) {
        iolet->setTooltip("");
    }

    // Load tooltips from documentation files, these have priority
    for (int i = 0; i < iolets.size(); i++) {
        auto* iolet = iolets[i];

        auto& tooltip = ioletTooltips[!iolet->isInlet()][iolet->isInlet() ? i : i - numInputs];
        if (tooltip.startsWith("(gemlist)")) {
            iolet->setType(Iolet::GemState);
            iolet->setTooltip("(gemlist)");
        } else {
            if (tooltip.isNotEmpty()) { // Don't overwrite custom documentation if there is no md documentation
                iolet->setTooltip(tooltip);
            }
        }
    }

    SmallArray<std::pair<int, SmallString>, 16> inletMessages;
    SmallArray<std::pair<int, SmallString>, 16> outletMessages;

    if (auto const subpatch = gui->getPatch()) {
        cnv->pd->lockAudioThread();
        auto* subpatchPtr = subpatch->getPointer().get();

        // Check child objects of subpatch for inlet/outlet messages
        for (auto const& obj : subpatch->getObjects()) {

            if (!obj.isValid())
                continue;

            auto const name = String::fromUTF8((*obj.getRaw<t_pd>())->c_name->s_name);
            auto const* checkedObject = pd::Interface::checkObject(obj.getRaw<t_pd>());
            if (name == "inlet" || name == "inlet~") {
                auto text = pd::Interface::getObjectText(checkedObject);

                int x, y, w, h;
                pd::Interface::getObjectBounds(subpatchPtr, obj.getRaw<t_gobj>(), &x, &y, &w, &h);

                // Anything after the first space will be the comment
                inletMessages.emplace_back(x, text.fromFirstOccurrenceOf(" "));
            } else if (name == "outlet" || name == "outlet~") {
                auto text = pd::Interface::getObjectText(checkedObject);

                int x, y, w, h;
                pd::Interface::getObjectBounds(subpatchPtr, obj.getRaw<t_gobj>(), &x, &y, &w, &h);
                outletMessages.emplace_back(x, text.fromFirstOccurrenceOf(" "));
            }
        }
        cnv->pd->unlockAudioThread();
    }

    if (inletMessages.empty() && outletMessages.empty())
        return;

    auto sortFunc = [](auto const& a, auto const& b) {
        return a.first < b.first;
    };

    inletMessages.sort(sortFunc);
    outletMessages.sort(sortFunc);

    int numIn = 0;
    int numOut = 0;

    for (auto const iolet : iolets) {
        if (iolet->getTooltip().isNotEmpty())
            continue;

        if ((iolet->isInlet() && numIn >= inletMessages.size()) || (!iolet->isInlet() && numOut >= outletMessages.size()))
            continue;

        auto& [x, message] = iolet->isInlet() ? inletMessages[numIn++] : outletMessages[numOut++];
        iolet->setTooltip(message.toString());
        if (message.startsWith("(gemlist)"))
            iolet->setType(Iolet::GemState);
    }
}

void Object::updateIolets()
{
    if (!getPointer())
        return;

    // update inlets and outlets
    int oldNumInputs = 0;
    int oldNumOutputs = 0;

    for (auto const* iolet : iolets) {
        iolet->isInlet() ? oldNumInputs++ : oldNumOutputs++;
    }

    numInputs = 0;
    numOutputs = 0;

    if (auto ptr = gui->ptr.get<t_pd>()) {
        if(auto* checkedObject = pd::Interface::checkObject(ptr.get())) {
            numInputs = pd::Interface::numInlets(checkedObject);
            numOutputs = pd::Interface::numOutlets(checkedObject);
        }
    }

    // Looking up tooltips takes a bit of time, so we make sure we're not constantly updating them for no reason
    bool const tooltipsNeedUpdate = gui->getPatch() != nullptr || numInputs != oldNumInputs || numOutputs != oldNumOutputs || isGemObject;

    for (auto* iolet : iolets) {
        if (gui && !iolet->isInlet()) {
            iolet->setHidden(gui->hideOutlet());
        } else if (gui && iolet->isInlet()) {
            iolet->setHidden(gui->hideInlet());
        }
    }

    while (numInputs < oldNumInputs)
        iolets.remove_at(--oldNumInputs);
    while (numInputs > oldNumInputs) {
        iolets.insert(oldNumInputs, this, true, oldNumInputs);
        ++oldNumInputs;
    }
    while (numOutputs < oldNumOutputs)
        iolets.remove_at(numInputs + --oldNumOutputs);
    while (numOutputs > oldNumOutputs) {
        iolets.insert(numInputs + oldNumOutputs, this, false, oldNumOutputs);
        ++oldNumOutputs;
    }

    for (int i = 0; i < numInputs + numOutputs; i++) {
        auto* iolet = iolets[i];
        bool isSignal = false;
        if (auto ptr = gui->ptr.get<t_pd>()) {
            auto* checkedObject = pd::Interface::checkObject(ptr.get());
            if (checkedObject && i < numInputs) {
                isSignal = pd::Interface::isSignalInlet(checkedObject, i);
            } else if(checkedObject) {
                isSignal = pd::Interface::isSignalOutlet(checkedObject, i - numInputs);
            }
        }

        iolet->setType(isSignal ? Iolet::Signal : Iolet::Data);
        iolet->repaint();
    }

    if (tooltipsNeedUpdate)
        updateTooltips();
    resized();
}

void Object::mouseDown(MouseEvent const& e)
{
    // Only show right-click menu in locked mode if the object can be opened
    // We don't allow alt+click for popupmenus here, as that will conflict with some object behaviour, like for [range.hsl]
    if (e.mods.isRightButtonDown() && !cnv->isGraph && !(gui && gui->isEditorShown())) {
        PopupMenu::dismissAllActiveMenus();
        if (!getValue<bool>(locked)) {
            if (!selectedFlag && !e.mods.isAnyModifierKeyDown())
                cnv->deselectAll();
            cnv->setSelected(this, true);
        }
        Dialogs::showCanvasRightClickMenu(cnv, this, e.getScreenPosition());
        return;
    }

    if (cnv->isGraph || getValue<bool>(presentationMode) || getValue<bool>(locked) || getValue<bool>(commandLocked)) {
        wasLockedOnMouseDown = true;
        return;
    }

    wasLockedOnMouseDown = false;

    if (e.mods.isShiftDown()) {
        // select multiple objects
        ds.wasSelectedOnMouseDown = selectedFlag;
        ds.duplicateOffset = { 0, 0 };
        ds.lastDuplicateOffset = { 0, 0 };
        ds.wasDuplicated = false;
    } else if (!selectedFlag) {
        cnv->deselectAll();
        ds.duplicateOffset = { 0, 0 };
        ds.lastDuplicateOffset = { 0, 0 };
        ds.wasDuplicated = false;
    }

    if (!selectedFlag)
        selectionStateChanged = true;
    cnv->setSelected(this, true);

    ds.componentBeingDragged = this;

    for (auto* object : cnv->getSelectionOfType<Object>()) {
        object->originalBounds = object->getBounds();
    }

    bool const overEdgeNotCorner = resizeZone.isDraggingTopEdge() + resizeZone.isDraggingLeftEdge() + resizeZone.isDraggingBottomEdge() + resizeZone.isDraggingRightEdge() == 1;

    for (auto toResize = cnv->getSelectionOfType<Object>(); auto const* obj : toResize) {
        if (!obj->gui)
            continue;

        bool isDraggingOneEdge = false;
        if (obj->gui->canEdgeOverrideAspectRatio() && overEdgeNotCorner) {
            isDraggingOneEdge = true;
        }

        if (auto* constrainer = obj->getConstrainer()) {
            if (gui && gui->canEdgeOverrideAspectRatio()) {
                if (isDraggingOneEdge)
                    constrainer->setFixedAspectRatio(0);
                else
                    constrainer->setFixedAspectRatio(static_cast<float>(obj->getObjectBounds().getWidth()) / obj->getObjectBounds().getHeight());
            }
        }
    }

    repaint();

    ds.canvasDragStartPosition = -cnv->viewport->getViewPositionUnscaled().roundToInt();

    cnv->updateSidebarSelection();
}

void Object::mouseUp(MouseEvent const& e)
{
    if (wasLockedOnMouseDown || (gui && gui->isEditorShown()))
        return;

    if (!ds.didStartDragging && !getValue<bool>(locked) && e.mods.isAltDown()) {
        // Show help file on alt+mouseup if object were not draged
        openHelpPatch();
    }

    if (cnv->draggingAcrossBorder)
        cnv->updateDragBorder({});

    auto objects = cnv->getSelectionOfType<Object>();
    for (auto* obj : objects)
        obj->isObjectMouseActive = false;

    if (ds.wasResized) {
        cnv->objectGrid.clearIndicators(false);
        for (auto* connection : getConnections())
            connection->pushPathState(true);

        applyBounds();
        cnv->patch.endUndoSequence("Resize");

        ds.wasResized = false;
        originalBounds.setBounds(0, 0, 0, 0);
    } else {
        if (cnv->isGraph) {
            return;
        }

        if (e.mods.isShiftDown() && ds.wasSelectedOnMouseDown && !ds.didStartDragging) {
            // Unselect object if selected
            cnv->setSelected(this, false);
            repaint();
        } else if (!e.mods.isShiftDown() && !e.mods.isAltDown() && selectedFlag && !ds.didStartDragging && !e.mods.isRightButtonDown()) {

            // Don't run normal deselectAll, that would clear the sidebar inspector as well
            // We'll update sidebar selection later in this function
            for (auto* object : cnv->getSelectionOfType<Object>()) {
                if (object != this)
                    cnv->setSelected(object, false, false);
            }
            cnv->connectionLayer.deselectAll();
            cnv->setSelected(this, true);
        }

        if (ds.didStartDragging) {
            for (auto* connection : getConnections())
                connection->pushPathState(true);

            applyBounds();
            cnv->patch.endUndoSequence("Drag");
            cnv->objectGrid.clearIndicators(false);
            ds.didStartDragging = false;
        }

        cnv->updateSidebarSelection();

        if (ds.objectSnappingInbetween) {
            auto const* c = ds.connectionToSnapInbetween.getComponent();

            cnv->patch.startUndoSequence("Snap inbetween");

            auto* checkedOut = pd::Interface::checkObject(c->outobj->getPointer());
            auto* checkedIn = pd::Interface::checkObject(c->inobj->getPointer());
            auto* checkedSnapped = pd::Interface::checkObject(ds.objectSnappingInbetween->getPointer());

            if (checkedOut && checkedIn && checkedSnapped) {
                cnv->patch.removeConnection(checkedOut, c->outIdx, checkedIn, c->inIdx, c->getPathState());

                cnv->patch.createConnection(checkedOut, c->outIdx, checkedSnapped, 0);
                cnv->patch.createConnection(checkedSnapped, 0, checkedIn, c->inIdx);
            }

            cnv->patch.endUndoSequence("Snap inbetween");

            ds.objectSnappingInbetween->iolets[0]->setTargeted(false);
            ds.objectSnappingInbetween->iolets[ds.objectSnappingInbetween->numInputs]->setTargeted(false);
            ds.objectSnappingInbetween = nullptr;

            cnv->synchronise();
        }

        for (auto* object : cnv->getSelectionOfType<Object>()) {
            object->repaint();
        }

        ds.componentBeingDragged = nullptr;

        repaint();
    }

    if (ds.wasDragDuplicated) {
        cnv->patch.endUndoSequence("Duplicate");
        ds.wasDragDuplicated = false;
    }

    if (gui && selectedFlag && !selectionStateChanged && !e.mouseWasDraggedSinceMouseDown() && !e.mods.isRightButtonDown() && !e.mods.isAnyModifierKeyDown()) {
        gui->showEditor();
    }

    selectionStateChanged = false;
    cnv->needsSearchUpdate = true;
}

void Object::mouseDrag(MouseEvent const& e)
{
    if (wasLockedOnMouseDown || (gui && gui->isEditorShown()))
        return;

    if (cnv->objectRateReducer.tooFast())
        return;

#if JUCE_MAC || JUCE_WINDOWS
    beginDragAutoRepeat(25); // Doing this leads to terrible performance on Linux, unfortunately
#endif

    cnv->cancelConnectionCreation();

    if (e.mods.isMiddleButtonDown())
        return;

    if (validResizeZone && !originalBounds.isEmpty()) {
        auto const draggedBounds = resizeZone.resizeRectangleBy(originalBounds, e.getOffsetFromDragStart());
        auto const dragDistance = cnv->objectGrid.performResize(this, e.getOffsetFromDragStart(), draggedBounds);

        auto toResize = cnv->getSelectionOfType<Object>();

        if (!ds.wasResized) {
            cnv->patch.startUndoSequence("Resize");
        }
        for (auto* obj : toResize) {

            if (!obj->gui)
                continue;

            obj->isObjectMouseActive = true;

            // Create undo step when we start resizing
            if (!ds.wasResized) {
                auto* objPtr = obj->getPointer();
                auto const* cnv = obj->cnv;

                if (auto patchPtr = cnv->patch.getPointer()) {
                    pd::Interface::undoApply(patchPtr.get(), objPtr);
                }
            }

            auto const newBounds = resizeZone.resizeRectangleBy(obj->originalBounds, dragDistance);

            if (auto* constrainer = obj->getConstrainer()) {
                constrainer->setBoundsForComponent(obj, newBounds, resizeZone.isDraggingTopEdge(), resizeZone.isDraggingLeftEdge(), resizeZone.isDraggingBottomEdge(), resizeZone.isDraggingRightEdge());
            }
        }

        cnv->updateDragBorder(toResize);
        ds.wasResized = true;
    } else if (!cnv->isGraph) {
        int constexpr minimumMovementToStartDrag = 5;

        // Ensure tiny movements don't start a drag.
        if (!ds.didStartDragging && e.getDistanceFromDragStart() < minimumMovementToStartDrag)
            return;

        if (!ds.didStartDragging) {
            cnv->patch.startUndoSequence("Drag");
            ds.didStartDragging = true;
        }

        auto const canvasMoveOffset = ds.canvasDragStartPosition + cnv->viewport->getViewPositionUnscaled().roundToInt();
        auto selection = cnv->getSelectionOfType<Object>();
        auto dragDistance = e.getOffsetFromDragStart() + canvasMoveOffset;

        if (ds.componentBeingDragged) {
            dragDistance = cnv->objectGrid.performMove(this, dragDistance);
            ds.duplicateOffset = ds.wasDuplicated ? dragDistance : Point<int>(0, 0);
            ds.wasMovedSinceDuplicate = ds.wasDuplicated;
        }

        // alt+drag will duplicate selection
        if (!ds.wasDragDuplicated && e.mods.isAltDown()) {
            SmallArray<Point<int>> mouseDownObjectPositions; // Stores object positions for alt + drag

            // Single for undo for duplicate + move
            cnv->patch.startUndoSequence("Duplicate");

            // Sort selection indexes to match pd indexes
            selection.sort([this](auto const* a, auto const* b) -> bool {
                return cnv->objects.index_of(a) < cnv->objects.index_of(b);
            });

            int const draggedIdx = selection.index_of(ds.componentBeingDragged.getComponent());

            // On the absolute grid, the duplicates stay under the mouse
            auto const* settings = SettingsFile::getInstance();
            auto const snapToGrid = settings->getProperty<int>("grid_enabled") && settings->getProperty<int>("grid_type") & 1;
            int const offset = snapToGrid ? 0 : 10;

            // Store origin object positions
            for (auto const object : selection) {
                mouseDownObjectPositions.add(object->getPosition().translated(offset, offset));
            }

            // Duplicate once
            ds.wasDragDuplicated = true;
            cnv->duplicateSelection();
            cnv->cancelConnectionCreation();

            // Duplicating again adds 10px to the dragged distance, so subtract what this drag didn't add
            ds.lastDuplicateOffset = { offset - 10, offset - 10 };

            selection = cnv->getSelectionOfType<Object>();

            // Sort selection indexes to match pd indexes
            selection.sort([this](auto* a, auto* b) -> bool {
                return cnv->objects.index_of(a) < cnv->objects.index_of(b);
            });

            int i = 0;
            for (auto* selected : selection) {
                selected->originalBounds = selected->getBounds().withPosition(mouseDownObjectPositions[i]);
                selected->isObjectMouseActive = true;
                i++;
            }

            if (isPositiveAndBelow(draggedIdx, selection.size())) {
                ds.componentBeingDragged = selection[draggedIdx];
            }
        }

        if (ds.componentBeingDragged) {
            for (auto* object : selection) {
                object->isObjectMouseActive = true;
                object->setTopLeftPosition(object->originalBounds.getPosition() + dragDistance);
            }
            cnv->updateDragBorder(selection);

            if (cnv->viewport) {
                cnv->autoscroll(e.getEventRelativeTo(cnv->viewport.get()));
            }
        }

        // This handles the "unsnap" action when you shift-drag a connected object
        if (e.mods.isShiftDown() && selection.size() == 1 && e.getDistanceFromDragStart() > 15) {
            auto* object = selection.front();
            cnv->patch.startUndoSequence("Snap");

            SmallArray<Connection*> inputs, outputs;
            for (auto* connection : cnv->connections) {
                if (object->iolets.size() && connection->inlet == object->iolets[0]) {
                    inputs.add(connection);
                }
                if (object->numOutputs && connection->outlet == object->iolets[object->numInputs]) {
                    outputs.add(connection);
                }
            }

            // Two cases that are allowed: either 1 input and multiple outputs,
            // or 1 output and multiple inputs
            if (inputs.size() == 1 && outputs.size()) {
                auto outlet = inputs[0]->outlet;

                for (auto* c : outputs) {
                    auto* checkedOut = pd::Interface::checkObject(c->outobj->getPointer());
                    auto* checkedIn = pd::Interface::checkObject(c->inobj->getPointer());

                    if (checkedOut && checkedIn) {
                        cnv->patch.removeConnection(checkedOut, c->outIdx, checkedIn, c->inIdx, c->getPathState());
                        cnv->connections.remove_one(c);
                        cnv->connections.add(cnv, outlet, c->inlet, nullptr);
                    }
                }

                auto const* c = inputs[0];
                auto* checkedOut = pd::Interface::checkObject(c->outobj->getPointer());
                auto* checkedIn = pd::Interface::checkObject(c->inobj->getPointer());

                if (checkedOut && checkedIn) {
                    cnv->patch.removeConnection(checkedOut, c->outIdx, checkedIn, c->inIdx, c->getPathState());
                }
                cnv->connections.remove_one(c);

                object->iolets[0]->setTargeted(false);
                object->iolets[object->numInputs]->setTargeted(false);

                ds.objectSnappingInbetween = nullptr;
            } else if (inputs.size() && outputs.size() == 1) {
                auto inlet = outputs[0]->inlet;

                for (auto* c : inputs) {
                    auto* checkedOut = pd::Interface::checkObject(c->outobj->getPointer());
                    auto* checkedIn = pd::Interface::checkObject(c->inobj->getPointer());
                    if (checkedOut && checkedIn) {
                        cnv->patch.removeConnection(checkedOut, c->outIdx, checkedIn, c->inIdx, c->getPathState());
                    }

                    cnv->connections.add(cnv, c->outlet, inlet, nullptr);
                    cnv->connections.remove_one(c);
                }

                auto const* c = outputs[0];
                auto* checkedOut = pd::Interface::checkObject(c->outobj->getPointer());
                auto* checkedIn = pd::Interface::checkObject(c->inobj->getPointer());

                if (checkedOut && checkedIn) {
                    cnv->patch.removeConnection(checkedOut, c->outIdx, checkedIn, c->inIdx, c->getPathState());
                }
                cnv->connections.remove_one(c);

                object->iolets[0]->setTargeted(false);
                object->iolets[object->numInputs]->setTargeted(false);

                ds.objectSnappingInbetween = nullptr;
            }

            cnv->patch.endUndoSequence("Snap");
        }

        // Behaviour for shift-dragging objects over
        if (ds.objectSnappingInbetween && !ds.objectSnappingInbetween->iolets.empty()) {
            if (ds.connectionToSnapInbetween->intersectsRectangle(ds.objectSnappingInbetween->iolets[0]->getCanvasBounds())) {
                return;
            }

            // If we're here, it's not snapping anymore
            ds.objectSnappingInbetween->iolets[0]->setTargeted(false);
            ds.objectSnappingInbetween->iolets[ds.objectSnappingInbetween->numInputs]->setTargeted(false);
            ds.objectSnappingInbetween = nullptr;
        }

        if (e.mods.isShiftDown() && selection.size() == 1) {
            auto* object = selection.front();
            if (object->numInputs && object->numOutputs && !object->iolets.empty()) {
                bool intersected = false;
                for (auto* connection : cnv->connections) {
                    if (connection->intersectsRectangle(object->iolets[0]->getCanvasBounds()) && !iolets.contains(connection->inlet) && !iolets.contains(connection->outlet)) {
                        object->iolets[0]->setTargeted(true);
                        object->iolets[object->numInputs]->setTargeted(true);
                        ds.connectionToSnapInbetween = connection;
                        ds.objectSnappingInbetween = object;
                        intersected = true;
                        break;
                    }
                }
                if (!intersected) {
                    object->iolets[0]->setTargeted(false);
                    object->iolets[object->numInputs]->setTargeted(false);
                }
            }
        }
    }
}

void Object::render(NVGcontext* nvg)
{
    if(commandBufferDirty) {
        commandBuffer.clear();
        nanovg::ScopedCommandRecorder recorder(nvg, commandBuffer);
        performRender(nvg);
        commandBufferDirty = false;
    }

    nanovg::replay(nvg, commandBuffer);
}

void Object::performRender(NVGcontext* nvg)
{
    auto const& colours = getThemeColours(*this);

    auto const lb = getLocalBounds();
    auto const b = lb.reduced(margin);

    if (cnv->shouldShowObjectActivity() && !approximatelyEqual(activeStateAlpha, 0.0f)) {
        auto glowColour = nvgColour(colours.dataColour);
        glowColour.a = static_cast<uint8_t>(activeStateAlpha * 255);
        nanovg::nvgSmoothGlow(nvg, lb.getX(), lb.getY(), lb.getWidth(), lb.getHeight(), glowColour, nanovg::nvgRGBA(0, 0, 0, 0), getPlugDataLook(*this).getObjectCornerRadius(), 1.1f);
    }

    if (selectedFlag && showHandles) {
        cnv->renderResizeHandles(nvg, nvgColour(colours.objectSelectedOutlineColour), b.toFloat().expanded(2.5f));
    }

    if (gui && gui->isTransparent() && !getValue<bool>(locked) && !cnv->isGraph) {
        nanovg::nvgFillColor(nvg, nvgColour(colours.canvasBackgroundColour.contrasting(0.35f).withAlpha(0.1f)));
        nanovg::nvgFillRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), getPlugDataLook(*this).getObjectCornerRadius());
    }

    nanovg::nvgTranslate(nvg, margin, margin);

    if (gui) {
        gui->render(nvg);
    }

    if (newObjectEditor) {
        nanovg::nvgDrawRoundedRect(nvg, 0, 0, b.getWidth(), b.getHeight(), nvgColour(colours.textObjectBackgroundColour), nvgColour(isSelected() ? colours.objectSelectedOutlineColour : colours.objectOutlineColour), getPlugDataLook(*this).getObjectCornerRadius());
        editor->getNanoLLGC()->renderComponent(*newObjectEditor);
    }

    // If autoconnect is about to happen, draw a fake inlet with a dotted outline
    if (isInitialEditorShown() && cnv->lastSelectedObject && cnv->lastSelectedObject != this && cnv->lastSelectedObject->numOutputs && getValue<bool>(editor->autoconnect)) {
        auto const* outlet = cnv->lastSelectedObject->iolets[cnv->lastSelectedObject->numInputs];
        SmallArray fakeInletBounds = getPlugDataLook(*this).getUseIoletSpacingEdge() ? SmallArray { -8.0f, -3.0f, 18.0f, 7.0f } : SmallArray { 8.5f, -3.5f, 8.0f, 8.0f };
        nanovg::nvgBeginPath(nvg);
        if (getPlugDataLook(*this).getUseSquareIolets()) {
            nanovg::nvgRect(nvg, fakeInletBounds[0] + fakeInletBounds[2] * 0.5f, fakeInletBounds[1] + fakeInletBounds[3] * 0.5f, fakeInletBounds[2] * 0.5f, fakeInletBounds[3] * 0.5f);
        } else {
            nanovg::nvgEllipse(nvg, fakeInletBounds[0] + fakeInletBounds[2] * 0.5f, fakeInletBounds[1] + fakeInletBounds[3] * 0.5f, fakeInletBounds[2] * 0.5f, fakeInletBounds[3] * 0.5f);
        }

        nanovg::nvgFillColor(nvg, nvgColour(outlet->isSignal() ? colours.signalColour.brighter() : colours.dataColour.brighter()));
        nanovg::nvgFill(nvg);

        nanovg::nvgStrokeColor(nvg, nvgColour(colours.objectOutlineColour));
        nanovg::nvgStrokeWidth(nvg, 1.0f);
        nanovg::nvgStroke(nvg);
    }

    nanovg::nvgTranslate(nvg, -margin, -margin);

    if (!isHvccCompatible && !editor->pluginMode) {
        NVGScopedState scopedState(nvg);
        nanovg::nvgBeginPath(nvg);
        nanovg::nvgStrokeColor(nvg, nanovg::nvgRGBA(255, 127, 0.0f, 255)); // orange
        nanovg::nvgStrokeWidth(nvg, 1.0f);
        nanovg::nvgRoundedRect(nvg, b.getX(), b.getY(), b.getWidth(), b.getHeight(), getPlugDataLook(*this).getObjectCornerRadius());
        nanovg::nvgStroke(nvg);
    }

    if (cnv->shouldShowIndex()) {
        constexpr int halfHeight = 5;

        auto const text = std::to_string(cnv->objects.index_of(this));
        int const textWidth = 6 + text.length() * 4;
        auto const indexBounds = b.withSizeKeepingCentre(b.getWidth() + doubleMargin, halfHeight * 2).removeFromRight(textWidth);

        auto const fillColour = nvgColour(colours.objectSelectedOutlineColour);
        nanovg::nvgDrawRoundedRect(nvg, indexBounds.getX(), indexBounds.getY(), indexBounds.getWidth(), indexBounds.getHeight(), fillColour, fillColour, 2.0f);

        Fonts::drawText(cnv->editor->getNanoLLGC(), text, indexBounds.toFloat(), Fonts::getDefaultFont(8.0f), colours.objectSelectedOutlineColour.contrasting(), Justification::centred);
    }

    renderIolets(nvg);
}

void Object::renderIolets(NVGcontext* nvg)
{
    if (cnv->isGraph)
        return;

    if (getValue<bool>(locked) || !drawIoletExpanded) {
        auto const clipBounds = getLocalBounds().reduced(Object::margin);
        nanovg::nvgIntersectScissor(nvg, clipBounds.getX(), clipBounds.getY(), clipBounds.getWidth(), clipBounds.getHeight());
    } else if (getValue<bool>(patchDownwardsOnly)) {
        auto const clipBounds = getLocalBounds().reduced(Object::margin);
        nanovg::nvgIntersectScissor(nvg, clipBounds.getX(), clipBounds.getY(), clipBounds.getWidth(), clipBounds.getHeight() + Object::doubleMargin);
    }

    auto lastPosition = Point<int>();
    for (auto* iolet : iolets) {
        nanovg::nvgTranslate(nvg, iolet->getX() - lastPosition.x, iolet->getY() - lastPosition.y);

        if (iolet->isTargeted()) {
            nanovg::nvgSave(nvg);
            nanovg::nvgResetScissor(nvg);
        }

        iolet->render(nvg);
        lastPosition = iolet->getPosition();

        if (iolet->isTargeted()) {
            nanovg::nvgRestore(nvg);
        }
    }
}

void Object::renderLabel(NVGcontext* nvg)
{
    if (gui) {
        auto& llgc = *cnv->editor->getNanoLLGC();
        for (auto* label : gui->labels) {
            NVGScopedState scopedState(nvg);
            nanovg::nvgTranslate(nvg, label->getX(), label->getY());
            if (label->isVisible()) {
                label->render(llgc);
            }
        }
    }
}

// Returns true is the object is showing its initial editor, and doesn't have a GUI yet
bool Object::isInitialEditorShown() const
{
    return newObjectEditor != nullptr;
}

void Object::showEditor()
{
    if (!gui) {
        openNewObjectEditor();
    } else {
        gui->showEditor();
    }
}

void Object::hideEditor()
{
    if (gui) {
        gui->hideEditor();
    } else if (newObjectEditor) {
        std::unique_ptr<TextEditor> outgoingEditor = nullptr;
        std::swap(outgoingEditor, newObjectEditor);

        cnv->hideSuggestions();

        // Get entered text, remove extra spaces at the end
        auto newText = TextObjectHelper::fixNewlines(outgoingEditor->getText());
        newText = TextObjectHelper::fixMissingSpace(newText);

        outgoingEditor.reset();

        repaint();
        setType(newText);
    }
}

SmallArray<Connection*> Object::getConnections() const
{
    SmallArray<Connection*> result;
    for (auto const* iolet : iolets) {
        result.add_array(iolet->getConnections());
    }

    return result;
}

t_gobj* Object::getPointer() const
{
    return gui ? gui->ptr.getRaw<t_gobj>() : nullptr;
}

void Object::openNewObjectEditor()
{
    if (!newObjectEditor) {
        newObjectEditor = std::make_unique<TextEditor>();

        auto* editor = newObjectEditor.get();
        editor->applyFontToAllText(Fonts::getPatchFont(15, cnv->getPatchFontScale()));

        copyAllExplicitColoursTo(*editor);
        editor->setColour(TextEditor::textColourId, getThemeColours(*this).canvasTextColour);
        editor->setColour(TextEditor::backgroundColourId, Colours::transparentBlack);
        editor->setColour(TextEditor::outlineColourId, Colours::transparentBlack);
        editor->setColour(TextEditor::focusedOutlineColourId, Colours::transparentBlack);

        editor->setScrollToShowCursor(false);
        editor->setAlwaysOnTop(true);
        editor->setMultiLine(true);
        editor->setReturnKeyStartsNewLine(false);
        editor->setScrollbarsShown(false);
        editor->setBorder(BorderSize<int>(1, 6, 1, 1));
        editor->setIndents(0, 0);
        editor->setJustification(Justification::centredLeft);

        editor->setBounds(getLocalBounds().reduced(Object::margin));
        editor->addListener(this);
        editor->addKeyListener(this);

        // Allow cancelling object creation with escape
        editor->onEscapeKey = [this] {
            MessageManager::callAsync([_this = SafePointer(this)] {
                if (!_this)
                    return;
                auto* cnv = _this->cnv; // Copy pointer because _this will get deleted
                cnv->hideSuggestions();
                cnv->objects.remove_one(_this.getComponent());
                cnv->lastSelectedObject = nullptr;

                cnv->lastSelectedConnection = nullptr;
            });
        };

        addAndMakeVisible(editor);
        editor->grabKeyboardFocus();

        editor->onFocusLost = [this, editor] {
            cnv->suggestor->checkEditorFocusLoss(this, editor);
        };

        cnv->showSuggestions(this, editor);

        resized();
        repaint();
    }
}

void Object::textEditorReturnKeyPressed(TextEditor& ed)
{
    if (newObjectEditor) {
        cnv->grabKeyboardFocus();
    }
}

bool Object::keyPressed(KeyPress const& key, Component* component)
{
    if (auto* editor = newObjectEditor.get()) {
        if (key.getKeyCode() == KeyPress::returnKey && key.getModifiers().isShiftDown()) {
            int caretPosition = editor->getCaretPosition();
            auto text = editor->getText();

            if (!editor->getHighlightedRegion().isEmpty())
                return false;
            if (text[caretPosition - 1] == ';') {
                text = text.substring(0, caretPosition) + "\n" + text.substring(caretPosition);
                caretPosition += 1;
            } else {
                text = text.substring(0, caretPosition) + ";\n" + text.substring(caretPosition);
                caretPosition += 2;
            }

            editor->setText(text);
            editor->setCaretPosition(caretPosition);
            cnv->hideSuggestions();

            return true;
        }
    }

    return false;
}

// For resize-while-typing behaviour
void Object::textEditorTextChanged(TextEditor& ed)
{
    if (cnv->suggestor)
        cnv->suggestor->updateSuggestions(ed.getText());

    String currentText;
    if (cnv->suggestor && !cnv->suggestor->getText().isEmpty() && !ed.getText().containsChar('\n')) {
        currentText = cnv->suggestor->getText();
    } else {
        currentText = ed.getText();
    }

    // For resize-while-typing behaviour
    auto const fontHeight = 15 * cnv->getPatchFontScale();
    auto const font = Fonts::getPatchFont(15, cnv->getPatchFontScale());
    auto newWidth = CachedStringWidth::calculateStringWidth(font, currentText) + 14.0f;
    newWidth += Object::doubleMargin;

    auto const numLines = StringArray::fromLines(currentText.trimEnd()).size();
    auto const newHeight = std::max<int>(numLines * font.getHeight(), fontHeight) + 5 + Object::doubleMargin;
    setSize(newWidth, newHeight);
}

ComponentBoundsConstrainer* Object::getConstrainer() const
{
    if (gui) {
        return gui->getConstrainer();
    }

    return nullptr;
}

void Object::openHelpPatch() const
{
    cnv->pd->setThis();

    if (auto* ptr = getPointer()) {
        auto const file = pd::Library::findHelpfile(ptr, cnv->patch.getCurrentFile());

        if (!file.existsAsFile()) {
            cnv->pd->logMessage("Couldn't find help file");
            return;
        }

        editor->getTabComponent().openHelpPatch(URL(file));

        return;
    }

    cnv->pd->logMessage("Couldn't find help file");
}
