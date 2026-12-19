/*
 // Copyright (c) 2021-2025 Timothy Schoen
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

class SubpatchObject final : public TextObjectBase {

    pd::Patch::Ptr subpatch;
    Value isGraphChild = SynchronousValue(var(false));

public:
    SubpatchObject(pd::WeakReference const& obj, Object* object)
        : TextObjectBase(obj, object)
        , subpatch(new pd::Patch(obj, cnv->pd, false))
    {
        objectParameters.addParamBool("Is graph", cGeneral, &isGraphChild, { "No", "Yes" });

        // There is a possibility that a donecanvasdialog message is sent inbetween the initialisation in pd and the initialisation of the plugdata object, making it possible to miss this message. This especially tends to happen if the messagebox is connected to a loadbang.
        checkGraphState();
    }

    ~SubpatchObject() override
    {
        if (!getValue<bool>(isGraphChild)) {
            closeOpenedSubpatchers();
        }
    }

    void checkGraphState()
    {
        MessageManager::callAsync([_this = SafePointer(this)] {
            if (!_this)
                return;
            if (auto glist = _this->ptr.get<t_canvas>()) {
                if (glist->gl_isgraph) {
                    auto* object = _this->object;
                    _this->setParameterExcludingListener(_this->isGraphChild, true); // for destructor check
                    if (_this->cnv->getLassoSelection().isSelected(object)) {
                        if (auto* s = object->editor->getSidebarForPanel(Sidebar::InspectorPanel))
                            s->hideParameters();
                    }
                    _this->cnv->setSelected(object, false);
                    object->setType(_this->getText().toString(), _this->ptr);
                }
            }
        });
    }

    void update() override
    {
        // Change from subpatch to graph
        checkGraphState();
        TextObjectBase::update();
    }

    void mouseDown(MouseEvent const& e) override
    {
        if (!e.mods.isLeftButtonDown())
            return;

        if (isLocked && click(e.getPosition(), e.mods.isShiftDown(), e.mods.isAltDown())) {
            return;
        }

        //  If locked and it's a left click
        if (isLocked && !e.mods.isRightButtonDown()) {
            openSubpatch();
            return;
        }
        TextObjectBase::mouseDown(e);
    }

    pd::Patch::Ptr getPatch() override
    {
        return subpatch;
    }

    void propertyChanged(Value& v) override
    {
        if (v.refersToSameSourceAs(sizeProperty)) {
            // forward the value change to the text object
            TextObjectBase::propertyChanged(v);
        } else if (v.refersToSameSourceAs(isGraphChild)) {
            int const isGraph = getValue<bool>(isGraphChild);
            if (auto glist = ptr.get<t_glist>()) {
                canvas_setgraph(glist.get(), isGraph + 2 * glist->gl_hidetext, 0);
                // Saved in the abstraction's own file, not with this patch
                if (canvas_isabstraction(glist.get()) && !glist->gl_dirty) {
                    canvas_dirty(glist.get(), 1);
                    pd->logWarning(String::fromUTF8(glist->gl_name->s_name) + ": changed from its parent, open and save it to keep the change");
                }
            }
            checkGraphState();
        }
    }

    void receiveObjectMessage(hash32 const symbol, SmallArray<pd::Atom> const& atoms) override
    {
        switch (symbol) {
        case hash("donecanvasdialog"):
        case hash("coords"): {
            update();
            break;
        }
        default:
            break;
        }
    }

    void getMenuOptions(PopupMenu& menu) override
    {
        menu.addItem("Open", [_this = SafePointer(this)] { if(_this) _this->openSubpatch(); });
    }

    bool showParametersWhenSelected() override
    {
        return cnv->isGraph;
    }

    bool checkHvccCompatibility() override
    {
        return recurseHvccCompatibility(objectText, subpatch.get());
    }
};
